// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "Game_local.h"
#include "ai/AI.h"
#include "Player.h"
#include "Moveable.h"
#include "CampaignBosses.h"
#include "FX.h"
#include "Sound.h"
#include "Projectile.h"
#include "SmokeParticles.h"
#include "framework/DeclParticle.h"

namespace {
const char *const pulseAnim = "ground_discharge";
const char *const startKey = "reprisal_sabaoth_pulse_start";
const char *const aimKey = "reprisal_sabaoth_wave_aim";
const char *const frontKey = "reprisal_sabaoth_wave_front";
const char *const directionKey = "reprisal_sabaoth_wave_direction";
const char *const stepKey = "reprisal_sabaoth_wave_step";
const char *const flanksKey = "reprisal_sabaoth_wave_flanks";
const char *const soundKey = "reprisal_sabaoth_wave_sound";
const char *const spentKey = "reprisal_sabaoth_discharged";
const char *const nextKey = "reprisal_sabaoth_next_pulse";
const int contactTime = 1625; // Claw contact on frame 40 of the 24 Hz swing.
const int releaseTime = 2570;
const int stepTime = 90;
const int maxSteps = 20;
const float stepLength = 40.0f;
const float hitRadius = 26.0f;
const float flankSpacing = 32.0f;
const int flankPairs = 3;
const int flankCount = flankPairs * 2;

bool FloorAt( const idEntity &ignore, const idVec3 &p, idVec3 &surface ) {
	trace_t trace;
	// A narrow footprint rests on grated walkways and the seams between metal panels.
	const idBounds sole( idVec3( -4, -4, 0 ), idVec3( 4, 4, 2 ) );
	gameLocal.clip.TraceBounds( trace, p + idVec3( 0, 0, 12 ), p - idVec3( 0, 0, 20 ), sole, MASK_SOLID, &ignore );
	if ( trace.fraction >= 1 || trace.c.normal.z < 0.85f ) return false;
	const idEntity *support = gameLocal.entities[trace.c.entityNum];
	if ( !support || support->IsType( idActor::Type ) || support->IsType( idMoveable::Type ) ||
	     support->GetPhysics()->GetLinearVelocity().LengthSqr() > 1 ||
	     support->GetPhysics()->GetAngularVelocity().LengthSqr() > 0.01f ) return false;
	surface = trace.endpos;
	return true;
}

bool PillarHazard( const idVec3 &feet ) {
	// All four retail electrical columns can switch on during the warning.
	for ( int i = 1; i <= 4; ++i ) {
		const idEntity *trigger = gameLocal.FindEntity( va( "ctrigger_hurt_%d", i ) );
		if ( trigger && trigger->GetPhysics()->GetAbsBounds().Expand( 18 ).ContainsPoint( feet + idVec3( 0, 0, 16 ) ) ) return true;
	}
	return false;
}

// Follow the supporting surface in short increments. A bank across a pit is not a continuation.
bool FollowFloor( const idEntity &ignore, const idVec3 &start, const idVec3 &offset, idVec3 &end ) {
	const int samples = Max( 1, idMath::Ftoi( ceilf( offset.LengthFast() / 10.0f ) ) );
	const idVec3 stride = offset / samples;
	const idVec3 lift( 0, 0, 8 );
	const idBounds clearance( idVec3( -2, -2, -2 ), idVec3( 2, 2, 4 ) );
	end = start;
	for ( int i = 0; i < samples; ++i ) {
		const idVec3 next = end + stride;
		trace_t wall;
		gameLocal.clip.TraceBounds( wall, end + lift, next + lift, clearance, MASK_SOLID, &ignore );
		idVec3 floor;
		if ( wall.fraction < 1 || !FloorAt( ignore, next, floor ) || idMath::Fabs( floor.z - end.z ) > 8 ) return false;
		end = floor;
	}
	return true;
}

bool HasSidestep( const idPlayer &player, const idVec3 &feet, const idVec3 &forward ) {
	const idVec3 side( -forward.y, forward.x, 0 );
	const idVec3 lift( 0, 0, 4 );
	// The diagonal exits also cover the narrow walkways between the four pillars.
	const float diagonals[] = { 0, 36, -36 };
	for ( float along : diagonals ) {
		for ( int sign = -1; sign <= 1; sign += 2 ) {
			const idVec3 offset = side * ((hitRadius + flankPairs * flankSpacing + 16) * sign) + forward * along;
			trace_t body;
			gameLocal.clip.TraceBounds( body, feet + lift, feet + lift + offset, player.GetPhysics()->GetBounds(), MASK_PLAYERSOLID, &player );
			if ( body.fraction < 1 ) continue;
			idVec3 floor = feet;
			bool clear = true;
			const int samples = idMath::Ftoi( ceilf( offset.Length() / 15.0f ) );
			const idVec3 stride = offset / samples;
			for ( int i = 0; i < samples; ++i ) {
				const idVec3 next = floor + stride;
				if ( !FloorAt( player, next, floor ) || PillarHazard( floor ) ) {
					clear = false;
					break;
				}
			}
			if ( clear ) return true;
		}
	}
	return false;
}

bool AimWave( const idAI &boss, const idPlayer &player, idVec3 &aim ) {
	const idVec3 feet = player.GetPhysics()->GetOrigin();
	if ( idMath::Fabs( feet.x + 32 ) > 575 || idMath::Fabs( feet.y - 2112 ) > 575 || feet.z < 95 || feet.z > 170 ) return false;
	if ( !FloorAt( player, feet, aim ) || PillarHazard( aim ) ) return false;
	idVec3 forward = aim - boss.GetPhysics()->GetOrigin();
	forward.z = 0;
	const float range = forward.Normalize();
	return range > stepLength && range <= maxSteps * stepLength && HasSidestep( player, aim, forward );
}

bool GroundClaw( idAI &boss, const idVec3 &aim, idVec3 &front, idVec3 &direction ) {
	idVec3 wrist;
	idMat3 jointAxis;
	const jointHandle_t joint = boss.GetAnimator()->GetJointHandle( "mech_wrist" );
	if ( joint == INVALID_JOINT || !boss.GetJointWorldTransform( joint, gameLocal.time, wrist, jointAxis ) ) return false;
	const idVec3 tread = boss.GetPhysics()->GetOrigin();
	const idVec3 belowClaw( wrist.x, wrist.y, tread.z );
	if ( !FloorAt( boss, belowClaw, front ) ) return false;
	trace_t wall;
	gameLocal.clip.TracePoint( wall, tread + idVec3( 0, 0, 48 ), wrist, MASK_SOLID, &boss );
	if ( wall.fraction < 1 ) return false;
	direction = aim - front;
	direction.z = 0;
	return direction.Normalize() > 1.0f;
}

void TouchPlayer( idAI &boss, idPlayer &player, const idVec3 &start, const idVec3 &end, const idVec3 &dir ) {
	if ( boss.spawnArgs.GetBool( spentKey ) ) return;
	const idVec3 feet = player.GetPhysics()->GetOrigin();
	const idVec3 span( end.x - start.x, end.y - start.y, 0 );
	const float along = idMath::ClampFloat( 0, 1, (feet - start) * span / span.LengthSqr() );
	const idVec3 closest = start + (end - start) * along;
	const idVec3 across( feet.x - closest.x, feet.y - closest.y, 0 );
	if ( across.LengthSqr() > hitRadius * hitRadius || feet.z < closest.z - 7 || feet.z > closest.z + 32 ) return;
	idVec3 ground;
	if ( !FollowFloor( boss, closest, across, ground ) || feet.z < ground.z - 7 || feet.z > ground.z + 32 ) return;
	boss.spawnArgs.SetBool( spentKey, true );
	player.Damage( &boss, &boss, dir, "damage_reprisal_sabaoth_floor", 1.0f, INVALID_JOINT );
}

void EmitSpan( idAI &boss, idPlayer &player, const idVec3 &start, const idVec3 &end, const char *fx ) {
	idVec3 tangent = end - start;
	if ( tangent.Normalize() < 1 ) return;
	const idMat3 axis = tangent.ToMat3();
	const idVec3 center = (start + end) * 0.5f + idVec3( 0, 0, 3 );
	idEntityFx::StartFx( fx, &center, &axis, NULL, false );
	TouchPlayer( boss, player, start, end, tangent );
}

int AdvanceFlanks( idAI &boss, idPlayer &player, const idVec3 &floor, const idVec3 &dir, int step, int active ) {
	// Fork from the same contact point. Once a side hits a wall or an unsupported span it ends there.
	const idVec3 lateral( -dir.y, dir.x, 0 );
	const float width = flankSpacing * Min( step, 2 ) * 0.5f;
	const float nextWidth = flankSpacing * Min( step + 1, 2 ) * 0.5f;
	for ( int i = 0; i < flankCount; ++i ) {
		const int bit = 1 << i;
		if ( !(active & bit) ) continue;
		// The first two bits are the original inner pair in saved waves.
		const int lane = ( i / 2 + 1 ) * ( ( i & 1 ) ? 1 : -1 );
		const idVec3 side = lateral * lane;
		const idVec3 previous = floor + side * width;
		idVec3 from, to;
		if ( !FloorAt( boss, previous, from ) || idMath::Fabs( from.z - previous.z ) > 10 ||
		     !FollowFloor( boss, from, dir * stepLength + side * (nextWidth - width), to ) ) {
			active &= ~bit;
			continue;
		}
		EmitSpan( boss, player, from, to, "fx/reprisal_sabaoth_flank" );
	}
	return active;
}

void StartPillarDischarge( idAI &boss, const idVec3 &contact ) {
	idDict args;
	// All four retail columns use the same one-shot with their own attenuation and level.
	const idEntity *pillar = gameLocal.FindEntity( "cspeaker_1" );
	if ( pillar ) {
		const idKeyValue *key = NULL;
		while ( ( key = pillar->spawnArgs.MatchPrefix( "s_", key ) ) != NULL ) {
			args.Set( key->GetKey(), key->GetValue() );
		}
	}
	args.SetVector( "origin", contact );
	args.SetBool( "s_waitfortrigger", true );
	args.SetBool( "s_looping", false );
	idEntity *sound = gameLocal.SpawnEntityType( idSound::Type, &args );
	if ( !sound ) return;
	int duration = 0;
	const char *shader = args.GetString( "s_shader", "sound/xian/actions/cpuboss_discharge.wav" );
	sound->StartSoundShader( declManager->FindSound( shader ), SND_CHANNEL_BODY3, 0, false, &duration );
	boss.spawnArgs.SetInt( soundKey, gameLocal.GetSpawnId( sound ) );
	sound->PostEventMS( &EV_Remove, Max( duration, 1 ) );
}

void AdvanceWave( idAI &boss, idPlayer &player, int age ) {
	int step = boss.spawnArgs.GetInt( stepKey, "-1" );
	const int due = Min( maxSteps, (age - contactTime) / stepTime );
	if ( step >= due ) return;
	idVec3 front, dir;
	if ( step < 0 ) {
		if ( !GroundClaw( boss, boss.spawnArgs.GetVector( aimKey ), front, dir ) ) {
			boss.spawnArgs.SetInt( stepKey, maxSteps );
			return;
		}
		const idVec3 flash = front + idVec3( 0, 0, 4 );
		idEntityFx::StartFx( "fx/reprisal_sabaoth_mark", &flash, &mat3_identity, NULL, false );
		StartPillarDischarge( boss, flash );
		boss.spawnArgs.Set( directionKey, dir.ToString( 6 ) );
		step = 0;
	} else {
		front = boss.spawnArgs.GetVector( frontKey );
		dir = boss.spawnArgs.GetVector( directionKey );
	}
	// The cursor is saved on the actor. Process each due span once, even on a long frame or after a load.
	// Saves predate the second and third flank pairs. Preserve the width of an attack already in flight.
	int flanks = boss.spawnArgs.GetInt( flanksKey, "3" );
	while ( step < due ) {
		idVec3 floor, end;
		if ( !FloorAt( boss, front, floor ) || idMath::Fabs( floor.z - front.z ) > 6 ||
		     !FollowFloor( boss, floor, dir * stepLength, end ) ) {
			step = maxSteps;
			break;
		}
		EmitSpan( boss, player, floor, end, "fx/reprisal_sabaoth_arc" );
		flanks = AdvanceFlanks( boss, player, floor, dir, step, flanks );
		front = end;
		++step;
	}
	int soundId;
	if ( boss.spawnArgs.GetInt( soundKey, "0", soundId ) ) {
		idEntityPtr<idEntity> sound;
		if ( sound.SetSpawnId( soundId ) ) sound.GetEntity()->SetOrigin( front + idVec3( 0, 0, 4 ) );
	}
	boss.spawnArgs.SetInt( flanksKey, flanks );
	boss.spawnArgs.SetVector( frontKey, front );
	boss.spawnArgs.SetInt( stepKey, step );
}

const char *const mountName = "reprisal_sabaoth_shoulder_mount";
const char *const launcherName = "reprisal_sabaoth_shoulder_weapon";
const char *const rocketDef = "projectile_reprisal_sabaoth_rocket";
const char *const nextRocket = "reprisal_sabaoth_rocket_due";

idEntity *AttachLauncherPart( idAI &boss, const char *type, const char *name, const char *joint, const char *model = NULL ) {
	idDict args;
	args.Set( "classname", type );
	args.Set( "name", name );
	args.Set( "joint", joint );
	args.SetBool( "solid", false );
	args.SetBool( "remove", true );
	if ( model ) args.Set( "model", model );
	idEntity *part = NULL;
	if ( !gameLocal.SpawnEntityDef( args, &part ) || !part ) return NULL;
	boss.Attach( part );
	return part;
}

void PoseLauncher( idEntity &gun, const idVec3 &pivot, const idVec3 &tubePivot, const idMat3 &basis,
                   const idAngles &aim, idMat3 &gunAxis, idVec3 &gunOrigin ) {
	// The pickup's bore points along its local -Y. Turn about the trunnion inside the tube.
	static const idMat3 pickupAxis = idAngles( 0, 90, 0 ).ToMat3();
	gunAxis = pickupAxis * aim.ToMat3() * basis;
	gunOrigin = pivot - tubePivot * gunAxis;
	gun.SetAxis( gunAxis );
	gun.SetOrigin( gunOrigin );
}

bool FireShoulderRocket( idAI &boss, idEntity &mount, const idPlayer &player, const idVec3 &pivot,
                         const idVec3 &muzzle, const idVec3 &forward, const idVec3 &aim ) {
	trace_t trace;
	const idBounds rocketHull( idVec3( -4, -4, -4 ), idVec3( 4, 4, 4 ) );
	if ( gameLocal.clip.TraceBounds( trace, pivot, muzzle + 18.0f * forward, rocketHull, MASK_SHOT_BOUNDINGBOX, &boss ) ||
	     ( gameLocal.clip.TracePoint( trace, muzzle, aim, MASK_SHOT_BOUNDINGBOX, &boss ) &&
	       trace.c.entityNum != player.entityNumber ) ) return false;
	idDict args;
	args.Set( "classname", rocketDef );
	idEntity *entity = NULL;
	if ( !gameLocal.SpawnEntityDef( args, &entity ) || !entity ) return false;
	if ( !entity->IsType( idProjectile::Type ) ) {
		entity->PostEventMS( &EV_Remove, 0 );
		return false;
	}
	idProjectile *rocket = static_cast<idProjectile *>( entity );
	rocket->Create( &boss, muzzle, forward );
	rocket->Launch( muzzle, forward, vec3_origin );
	mount.StartSound( "snd_fire", SND_CHANNEL_WEAPON, 0, false, NULL );
	const idDeclParticle *flash = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, "rocketmuzzle.prt", false ) );
	if ( flash ) gameLocal.smokeParticles->EmitSmoke( flash, gameLocal.time, gameLocal.random.RandomFloat(), muzzle, forward.ToMat3() );
	return true;
}

float Ease( int age, int from, int to ) {
	const float t = idMath::ClampFloat( 0, 1, float( age - from ) / ( to - from ) );
	return t * t * ( 3 - 2 * t );
}

void PlantClaw( idAI &boss, int age ) {
	const jointHandle_t upper = boss.GetAnimator()->GetJointHandle( "mech_UpArm" );
	if ( upper == INVALID_JOINT ) return;
	const float weight = Ease( age, 1190, contactTime ) * (1 - Ease( age, 1840, 2460 ));
	if ( weight > 0 ) boss.GetAnimator()->SetJointAxis( upper, JOINTMOD_WORLD, idAngles( 36 * weight, 0, 0 ).ToMat3() );
	else boss.GetAnimator()->ClearJoint( upper );
}
}

bool SabaothArena::IsEncounter( const idEntity &entity ) {
	if ( gameLocal.isMultiplayer || entity.name != "monster_boss_sabaoth_1" ) return false;
	idStr map = gameLocal.GetMapName();
	map.StripFileExtension();
	return !map.Icmp( "maps/game/cpuboss" );
}

void SabaothArena::UpdateLauncher( idAI &boss, bool combat ) {
	const int phase = boss.spawnArgs.GetInt( "reprisal_sabaoth_phase" );
	if ( !phase || boss.health <= 0 || boss.IsHidden() ) return;
	idEntity *mount = gameLocal.FindEntity( mountName );
	if ( !mount ) {
		const idDict *def = gameLocal.FindEntityDefDict( "reprisal_sabaoth_launcher_mount", false );
		if ( !def || boss.GetAnimator()->GetJointHandle( def->GetString( "joint" ) ) == INVALID_JOINT ) return;
		mount = AttachLauncherPart( boss, "reprisal_sabaoth_launcher_mount", mountName, def->GetString( "joint" ) );
		if ( !mount ) return;
		mount->SetAxis( mount->spawnArgs.GetMatrix( "mount_axis" ) );
	}
	idEntity *gun = gameLocal.FindEntity( launcherName );
	idPlayer *player = gameLocal.GetLocalPlayer();
	const bool tracking = phase >= 2 && combat && player && player->health > 0 && !player->noclip &&
	                      !player->spectating && !player->IsHidden() && !player->GetPrivateCameraView() && boss.GetEnemy() == player;
	if ( gun && !tracking ) return;
	const idMat3 basis = mount->spawnArgs.GetMatrix( "mount_axis" );
	const idVec3 pivot = mount->spawnArgs.GetVector( "joint_offset" ) + mount->spawnArgs.GetVector( "pivot" ) * basis;
	const idVec3 tubePivot = mount->spawnArgs.GetVector( "tube_pivot" );
	idMat3 gunLocal;
	idVec3 gunOrigin;
	if ( !gun ) {
		const idDict *weapon = gameLocal.FindEntityDefDict( "weapon_rocketlauncher", false );
		if ( !weapon || !*weapon->GetString( "model" ) ) return;
		gun = AttachLauncherPart( boss, "func_static", launcherName, mount->spawnArgs.GetString( "joint" ), weapon->GetString( "model" ) );
		if ( !gun ) return;
		PoseLauncher( *gun, pivot, tubePivot, basis, ang_zero, gunLocal, gunOrigin );
	}
	if ( !tracking ) return;
	idVec3 shoulder;
	idMat3 jointAxis;
	if ( !boss.GetJointWorldTransform( mount->GetBindJoint(), gameLocal.time, shoulder, jointAxis ) ) return;
	const idMat3 worldBasis = basis * jointAxis;
	const idVec3 pivotWorld = shoulder + pivot * jointAxis;
	const idVec3 aimPoint = player->GetEyePosition() + player->GetPhysics()->GetGravityNormal() * 18.0f;
	idVec3 toward = aimPoint - pivotWorld;
	const float range = toward.Normalize();
	const idAngles desired = (toward * worldBasis.Transpose()).ToAngles();
	idAngles aim = (-gun->GetPhysics()->GetAxis()[1] * worldBasis.Transpose()).ToAngles();
	aim.Normalize180();
	const float step = Max( 0, gameLocal.time - gameLocal.previousTime ) * 0.070f;
	const float yaw = idMath::ClampFloat( -28, 28, idMath::AngleNormalize180( desired.yaw ) );
	const float pitch = idMath::ClampFloat( -24, 21, idMath::AngleNormalize180( desired.pitch ) );
	aim.yaw += idMath::ClampFloat( -step, step, idMath::AngleDelta( yaw, aim.yaw ) );
	aim.pitch += idMath::ClampFloat( -step, step, idMath::AngleDelta( pitch, aim.pitch ) );
	aim.roll = 0;
	PoseLauncher( *gun, pivot, tubePivot, basis, aim, gunLocal, gunOrigin );
	const int due = boss.spawnArgs.GetInt( nextRocket );
	if ( !due ) {
		boss.spawnArgs.SetInt( nextRocket, gameLocal.time + 2700 );
		return;
	}
	if ( gameLocal.time < due ) return;
	const idMat3 gunWorld = gunLocal * jointAxis;
	const idVec3 forward = -gunWorld[1];
	const idVec3 muzzle = shoulder + ( gunOrigin + mount->spawnArgs.GetVector( "muzzle" ) * gunLocal ) * jointAxis;
	const bool ready = range >= 220 && range <= 1300 && forward * toward >= 0.997f;
	const bool fired = ready && FireShoulderRocket( boss, *mount, *player, pivotWorld, muzzle, forward, aimPoint );
	int delay = 200;
	if ( fired ) {
		const char *const salvoKey = "reprisal_sabaoth_rockets_until_pause";
		int left = boss.spawnArgs.GetInt( salvoKey );
		if ( left <= 0 ) left = 2 + gameLocal.random.RandomInt( 2 );
		--left;
		delay = left ? 5200 + gameLocal.random.RandomInt( 1201 ) : 9500 + gameLocal.random.RandomInt( 3501 );
		boss.spawnArgs.SetInt( salvoKey, left );
	}
	boss.spawnArgs.SetInt( nextRocket, gameLocal.time + delay );
}

int SabaothArena::SelectDischarge( idAI &boss, int normalAnim ) {
	if ( !normalAnim || boss.spawnArgs.GetInt( "reprisal_sabaoth_phase" ) != 2 || boss.health <= 0 || boss.IsHidden() || gameLocal.inCinematic ||
	     gameLocal.GetCamera() || boss.spawnArgs.FindKey( startKey ) ) return normalAnim;
	const char *attack = boss.GetAnimator()->AnimName( normalAnim );
	if ( idStr::Icmp( attack, "range_attack" ) && idStr::Icmp( attack, "melee_attack" ) ) return normalAnim;
	const int next = boss.spawnArgs.GetInt( nextKey );
	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( gameLocal.time < next || !player || boss.GetEnemy() != player || player->health <= 0 || player->noclip ||
	     ( next && gameLocal.random.RandomFloat() >= 0.4f ) ) return normalAnim;
	const int pulse = boss.GetAnimator()->GetAnim( pulseAnim );
	idVec3 aim;
	if ( !pulse || !AimWave( boss, *player, aim ) ) return normalAnim;
	boss.spawnArgs.SetInt( startKey, gameLocal.time );
	boss.spawnArgs.SetInt( flanksKey, ( 1 << flankCount ) - 1 );
	boss.spawnArgs.SetVector( aimKey, aim );
	boss.spawnArgs.SetInt( nextKey, gameLocal.time + 11000 );
	idEntityFx::StartFx( "fx/reprisal_sabaoth_claw", NULL, NULL, &boss, false );
	boss.StartSoundShader( declManager->FindSound( "cpu_shields" ), SND_CHANNEL_BODY3, 0, false, NULL );
	return pulse;
}

void SabaothArena::CancelDischarge( idAI &boss ) {
	if ( !boss.spawnArgs.FindKey( startKey ) ) return;
	PlantClaw( boss, releaseTime );
	boss.spawnArgs.Delete( startKey );
	boss.spawnArgs.Delete( aimKey );
	boss.spawnArgs.Delete( frontKey );
	boss.spawnArgs.Delete( directionKey );
	boss.spawnArgs.Delete( stepKey );
	boss.spawnArgs.Delete( flanksKey );
	boss.spawnArgs.Delete( soundKey );
	boss.spawnArgs.Delete( "reprisal_sabaoth_tile" ); // Windup saved by rc.2.
	boss.spawnArgs.Delete( spentKey );
}

bool SabaothArena::UpdateDischarge( idAI &boss ) {
	int start;
	if ( !boss.spawnArgs.GetInt( startKey, "0", start ) ) return false;
	const int age = gameLocal.time - start;
	idPlayer *player = gameLocal.GetLocalPlayer();
	const bool posing = age < releaseTime &&
		!idStr::Icmp( boss.GetAnimator()->CurrentAnim( ANIMCHANNEL_TORSO )->AnimName(), pulseAnim );
	if ( !player || player->health <= 0 || player->noclip || boss.health <= 0 || age < 0 || !boss.spawnArgs.FindKey( aimKey ) ||
	     ( !boss.spawnArgs.FindKey( stepKey ) && ( !posing || boss.GetEnemy() != player ) ) ) {
		CancelDischarge( boss );
		return false;
	}
	PlantClaw( boss, posing ? age : releaseTime );
	if ( age >= contactTime ) AdvanceWave( boss, *player, age );
	if ( !posing && boss.spawnArgs.GetInt( stepKey ) >= maxSteps ) CancelDischarge( boss );
	return posing;
}
