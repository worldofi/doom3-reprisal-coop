// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "ai/AI.h"
#include "CampaignBosses.h"
#include "Player.h"
#include "Projectile.h"
#include "renderer/ModelManager.h"

namespace {
const char *const shotAnim = "charged_cannon";
const char *const shotDef = "projectile_reprisal_cyber_cannon";
const char *const startKey = "reprisal_cannon_start";
const char *const aimKey = "reprisal_cannon_aim";
const char *const nextKey = "reprisal_cannon_ready";
const int lockMS = 1100;
const int shotMS = 1500;
const int recoveryMS = 280;
const char *const firedKey = "reprisal_cannon_fired";

void ClearSights( qhandle_t (&handles)[3] ) {
	for ( qhandle_t &handle : handles ) {
		if ( handle >= 0 ) gameRenderWorld->FreeEntityDef( handle );
		handle = -1;
	}
}

bool Barrel( idAI &boss, idVec3 &muzzle ) {
	const jointHandle_t joint = boss.GetAnimator()->GetJointHandle( "Barrel" );
	idMat3 jointAxis;
	return joint != INVALID_JOINT && boss.GetJointWorldTransform( joint, gameLocal.time, muzzle, jointAxis );
}

idVec3 AimPoint( const idPlayer &player ) {
	return player.GetEyePosition() + 14.0f * player.GetPhysics()->GetGravityNormal();
}

bool SeesTarget( idAI &boss, const idPlayer &player, const idVec3 &muzzle, const idVec3 &aim ) {
	trace_t trace;
	return !gameLocal.clip.TracePoint( trace, muzzle, aim, MASK_SHOT_BOUNDINGBOX, &boss ) || trace.c.entityNum == player.entityNumber;
}

void DrawSights( idAI &boss, qhandle_t (&handles)[3], const idVec3 &muzzle, const idVec3 &aim, int age ) {
	idVec3 forward = aim - muzzle;
	if ( forward.Normalize() < 1.0f ) return;
	const idMat3 axis = forward.ToMat3();
	const idVec3 ring[] = { axis[2], 0.8660254f * axis[1] - 0.5f * axis[2], -0.8660254f * axis[1] - 0.5f * axis[2] };
	const float tracking = idMath::ClampFloat( 0.0f, 1.0f, age / float( lockMS ) );
	const float spread = 26.0f - 15.0f * tracking;
	renderEntity_t beam = {};
	beam.hModel = renderModelManager->FindModel( "_beam" );
	beam.customShader = declManager->FindMaterial( "fx/reprisal_cyber_sight" );
	beam.axis.Identity();
	beam.noShadow = beam.noSelfShadow = true;
	beam.shaderParms[SHADERPARM_RED] = 1.0f;
	beam.shaderParms[SHADERPARM_GREEN] = age >= lockMS ? 0.42f : 0.065f;
	beam.shaderParms[SHADERPARM_BLUE] = age >= lockMS ? 0.34f : 0.055f;
	beam.shaderParms[SHADERPARM_ALPHA] = 1.0f;
	const float width = age >= lockMS ? 2.8f : 2.0f;
	beam.shaderParms[SHADERPARM_BEAM_WIDTH] = width;
	for ( int i = 0; i < 3; ++i ) {
		beam.origin = muzzle + ring[i] * 8.0f;
		trace_t trace;
		const idVec3 end = aim + forward * 28.0f + spread * ring[i];
		gameLocal.clip.TracePoint( trace, beam.origin, end, MASK_SHOT_BOUNDINGBOX, &boss );
		beam.shaderParms[SHADERPARM_BEAM_END_X] = trace.endpos.x;
		beam.shaderParms[SHADERPARM_BEAM_END_Y] = trace.endpos.y;
		beam.shaderParms[SHADERPARM_BEAM_END_Z] = trace.endpos.z;
		beam.bounds.Zero();
		beam.bounds.AddPoint( trace.endpos - beam.origin );
		beam.bounds.ExpandSelf( width );
		if ( handles[i] < 0 ) handles[i] = gameRenderWorld->AddEntityDef( &beam );
		else gameRenderWorld->UpdateEntityDef( handles[i], &beam );
	}
}

void SetCannonRate( idAnimator &animator, float rate ) {
	for ( int i = 0; i < ANIM_NumAnimChannels; ++i ) {
		idAnimBlend *blend = animator.CurrentAnim( i );
		if ( !idStr::Icmp( blend->AnimName(), shotAnim ) ) blend->SetPlaybackRate( gameLocal.time, rate );
	}
}

void ReleaseShot( idAI &boss, const idVec3 &muzzle, const idVec3 &aim ) {
	idVec3 dir = aim - muzzle;
	if ( dir.Normalize() < 1.0f ) return;
	// Never place the projectile on the far side of a wall that overlaps the barrel.
	const idBounds hull( idVec3( -6, -6, -6 ), idVec3( 6, 6, 6 ) );
	trace_t trace;
	gameLocal.clip.TraceBounds( trace, boss.GetEyePosition(), muzzle, hull, MASK_SOLID, &boss );
	idDict args;
	args.Set( "classname", shotDef );
	idEntity *entity = NULL;
	if ( !gameLocal.SpawnEntityDef( args, &entity ) || !entity ) return;
	if ( !entity->IsType( idProjectile::Type ) ) {
		entity->PostEventMS( &EV_Remove, 0 );
		return;
	}
	idProjectile *shot = static_cast<idProjectile *>( entity );
	shot->Create( &boss, trace.endpos, dir );
	shot->Launch( trace.endpos, dir, vec3_origin );
	const char *fire = shot->spawnArgs.GetString( "snd_cannon_fire" );
	if ( *fire ) {
		boss.StartSoundShader( declManager->FindSound( fire ), SND_CHANNEL_WEAPON, 0, false, NULL );
	}
}
}

// Called when the native ranged state actually plays its torso animation.
int idAI::TryCyberCannon() {
	idPlayer *player = gameLocal.GetLocalPlayer();
	const int now = gameLocal.time;
	const int next = spawnArgs.GetInt( nextKey );
	if ( !player || enemy.GetEntity() != player || player->health <= 0 || player->IsHidden() || player->noclip ||
	     !fl.takedamage || IsHidden() || num_cinematics || gameLocal.inCinematic || gameLocal.GetCamera() ||
	     now < next || spawnArgs.FindKey( startKey ) || spawnArgs.FindKey( "reprisal_stomp_start" ) ) return 0;
	const int anim = animator.GetAnim( shotAnim );
	idVec3 muzzle;
	const idVec3 aim = AimPoint( *player );
	if ( !anim || !Barrel( *this, muzzle ) || (aim - muzzle).LengthSqr() < Square( 220.0f ) ||
	     !SeesTarget( *this, *player, muzzle, aim ) || (next && gameLocal.random.RandomFloat() >= 0.35f) ) return 0;
	spawnArgs.SetInt( startKey, now );
	spawnArgs.SetInt( nextKey, now + 11000 + gameLocal.random.RandomInt( 4001 ) );
	spawnArgs.SetVector( aimKey, aim );
	StartSoundShader( declManager->FindSound( "player_bfg_firebegin" ), SND_CHANNEL_BODY2, 0, false, NULL );
	return anim;
}

void idAI::CancelCyberCannon() {
	if ( !spawnArgs.FindKey( startKey ) ) return;
	SetCannonRate( animator, 1.0f );
	ClearSights( cannonSights );
	StopSound( SND_CHANNEL_BODY2, false );
	spawnArgs.Delete( startKey );
	spawnArgs.Delete( aimKey );
	spawnArgs.Delete( firedKey );
}

bool idAI::UpdateCyberCannon() {
	int start;
	if ( !spawnArgs.GetInt( startKey, "0", start ) ) return false;
	const int age = gameLocal.time - start;
	idPlayer *player = gameLocal.GetLocalPlayer();
	idAnimBlend *torso = animator.CurrentAnim( ANIMCHANNEL_TORSO );
	idVec3 muzzle;
	if ( age < 0 || health <= 0 || !fl.takedamage || !player || player != enemy.GetEntity() || player->health <= 0 ||
	     player->IsHidden() || player->noclip || CampaignBosses::CyberPhaseHealth( *this ) <= 0 ||
	     idStr::Icmp( torso->AnimName(), shotAnim ) || !Barrel( *this, muzzle ) ) {
		CancelCyberCannon();
		return false;
	}
	if ( age >= shotMS + recoveryMS && spawnArgs.GetBool( firedKey ) ) {
		CancelCyberCannon();
		return false;
	}
	// Plant the feet while the upper body aims and recoils. Keep the chase goal
	// so the normal leg script can resume it when the attack ends or is interrupted.
	if ( idStr::Icmp( animator.CurrentAnim( ANIMCHANNEL_LEGS )->AnimName(), "idle" ) ) {
		legsAnim.SetState( "Legs_Idle", 3 );
		animator.CycleAnim( ANIMCHANNEL_LEGS, animator.GetAnim( "idle" ), gameLocal.time, FRAME2MS( 3 ) );
	}
	// The native one-shot animation recoils on frame 19 at 24 fps. Stretch its
	// windup to match the sights, then let the recoil and recovery play at full speed.
	if ( age < shotMS && torso->GetPlaybackRate() != 0.5f ) SetCannonRate( animator, 0.5f );
	idVec3 aim = spawnArgs.GetVector( aimKey );
	if ( age < lockMS ) {
		const idVec3 target = AimPoint( *player );
		if ( SeesTarget( *this, *player, muzzle, target ) ) {
			aim = target;
			spawnArgs.SetVector( aimKey, aim );
		}
	}
	if ( age < shotMS ) {
		DrawSights( *this, cannonSights, muzzle, aim, age );
	} else if ( !spawnArgs.GetBool( firedKey ) ) {
		spawnArgs.SetBool( firedKey, true );
		SetCannonRate( animator, 1.0f );
		ClearSights( cannonSights );
		StopSound( SND_CHANNEL_BODY2, false );
		ReleaseShot( *this, muzzle, aim );
	}
	const idVec3 &gravityDir = physicsObj.GetGravityNormal();
	physicsObj.SetLinearVelocity( gravityDir * ( physicsObj.GetLinearVelocity() * gravityDir ) );
	physicsObj.SetDelta( vec3_origin );
	RunPhysics();
	AI_ONGROUND = physicsObj.OnGround();
	return true;
}

