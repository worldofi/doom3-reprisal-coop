// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "ai/AI.h"
#include "FX.h"
#include "Player.h"

namespace {
enum ChargeStage { Ready, Plant, Stride, Stagger, Brake };
const char *const actionKey = "reprisal_guardian_action";
const char *const timeKey = "reprisal_guardian_beat";
const char *const usedKey = "reprisal_guardian_opened";
const char *const readyKey = "reprisal_guardian_ready";
const char *const lockKey = "reprisal_guardian_locked";
const char *const summonDueKey = "reprisal_guardian_summon_due";
const int clawContact = 625; // Fifteenth interval of the 24 Hz left-claw plant.
const int launch = 1340; // A walking strafe needs time to clear the broad shoulders.
const int coreFadeAt = 1100; // The original core takes one second to fade out.
const int recover = 2140;
const float strideRate = 0.82f;

idEntity *ScriptActor( idAI &boss, const char *field ) {
	const int *ref = reinterpret_cast<const int *>( boss.scriptObject.GetVariable( field, ev_object ) );
	// The script VM stores entityNumber + 1 in an object reference.
	return ref && *ref > 0 && *ref <= MAX_GENTITIES ? gameLocal.entities[*ref - 1] : NULL;
}

idAI *CoreOf( idAI &boss ) {
	idEntity *core = ScriptActor( boss, "spawner" );
	if ( !core || !core->IsType( idAI::Type ) || core->GetBindMaster() != &boss ) return NULL;
	return static_cast<idAI *>( core );
}

idAI *LivingSeeker( idAI &boss, idPlayer *mustSee ) {
	const char *const slots[] = { "seeker1", "seeker2", "seeker3" };
	for ( const char *slot : slots ) {
		idEntity *e = ScriptActor( boss, slot );
		if ( !e || !e->IsType( idAI::Type ) || e->IsHidden() ) continue;
		idAI *seeker = static_cast<idAI *>( e );
		if ( seeker->IsDead() ) continue;
		if ( mustSee ) {
			const float *sight = reinterpret_cast<const float *>( seeker->scriptObject.GetVariable( "last_enemy_sight", ev_float ) );
			if ( !sight || *sight < MS2SEC( gameLocal.time ) || !seeker->CanSee( mustSee, true ) ) continue;
		}
		return seeker;
	}
	return NULL;
}

void Play( idAI &boss, const char *name, int blend, float rate = 1.0f, bool loop = false ) {
	idAnimator &a = *boss.GetAnimator();
	const int n = a.GetAnim( name ), now = gameLocal.time;
	if ( loop ) a.CycleAnim( ANIMCHANNEL_LEGS, n, now, blend );
	else a.PlayAnim( ANIMCHANNEL_LEGS, n, now, blend );
	a.CurrentAnim( ANIMCHANNEL_LEGS )->SetPlaybackRate( now, rate );
}

float Ease( int age, int from, int to ) {
	const float t = idMath::ClampFloat( 0, 1, ( age - from ) / float( to - from ) );
	return t * t * ( 3.0f - 2.0f * t );
}

const char *const joints[] = { "spine_2", "neck_1", "luparm", "tail_3" };

void Shape( idAnimator &a, ChargeStage stage, int age, float side ) {
	// Model-space offsets keep the feet on their original stride and let the
	// bound core, head and wrist effects follow the same skeleton as the mesh.
	float load = 0, rake = 0, hit = 0, recoil = 0, list = 0;
	if ( stage == Plant ) {
		load = Ease( age, 50, 490 ) * ( 1 - Ease( age, 565, 820 ) );
		rake = Ease( age, clawContact, 925 ) * ( 1 - Ease( age, 1130, launch ) );
	} else if ( stage == Stagger ) {
		hit = Ease( age, 0, 48 ) * ( 1 - Ease( age, 48, 188 ) );
		recoil = Ease( age, 48, 205 ) * ( 1 - Ease( age, 205, 640 ) );
		list = Ease( age, 240, 560 ) * ( 1 - Ease( age, 1560, recover ) );
	}
	const idAngles turns[] = {
		idAngles( -4*load + 3*rake + 12*hit - 12*recoil + 7*list, -4*load + side*(7*hit - 9*recoil), 3*load + side*8*list ),
		idAngles( 4*load + 13*hit - 12*recoil + 9*list, side*(12*hit - 15*recoil + 6*list), side*5*list ),
		idAngles( 12*rake, -3*load, side*5*recoil ),
		idAngles( -2*rake - 6*hit + 7*recoil, side*(-9*recoil + 4*list), 0 )
	};
	for ( int i = 0; i < 4; ++i ) {
		const jointHandle_t j = a.GetJointHandle( joints[i] );
		if ( j != INVALID_JOINT ) a.SetJointAxis( j, JOINTMOD_WORLD, turns[i].ToMat3() );
	}
}

void ReleasePose( idAnimator &a ) {
	for ( const char *joint : joints ) {
		const jointHandle_t j = a.GetJointHandle( joint );
		if ( j != INVALID_JOINT ) a.ClearJoint( j );
	}
}

const char *const socketKey = "reprisal_guardian_socket";
void LiftCore( idAI &boss, idAI &core, float height ) {
	// The root joint is rotated even on level ground. Keep the original
	// joint-local socket and lift the real, shootable core along world up.
	idVec3 socket;
	if ( !boss.spawnArgs.GetVector( socketKey, "0 0 0", socket ) ) {
		if ( height <= 0 ) return;
		socket = core.GetLocalCoordinates( core.GetPhysics()->GetOrigin() );
		boss.spawnArgs.SetVector( socketKey, socket );
	}
	const idVec3 target = core.GetWorldCoordinates( socket ) + idVec3( 0, 0, height );
	if ( ( target - core.GetPhysics()->GetOrigin() ).LengthSqr() > 0.0001f ) {
		core.SetOrigin( core.GetLocalCoordinates( target ) );
	}
	if ( height <= 0 ) boss.spawnArgs.Delete( socketKey );
}

void Begin( idAI &boss, ChargeStage stage ) {
	boss.spawnArgs.SetInt( actionKey, stage );
	boss.spawnArgs.SetInt( timeKey, gameLocal.time );
}

void PlayAtContact( idAI &boss, const char *fx, const char *shader, const idVec3 &p, const idMat3 &axis ) {
	idEntity *emitter = idEntityFx::StartFx( fx, &p, &axis, NULL, false );
	if ( !emitter ) emitter = &boss; // Keep the cue audible with particle FX disabled.
	emitter->StartSoundShader( declManager->FindSound( shader ), SND_CHANNEL_BODY3, 0, false, NULL );
}

void Rake( idAI &boss ) {
	idVec3 wrist;
	idMat3 jointAxis;
	const jointHandle_t j = boss.GetAnimator()->GetJointHandle( "GflameLhand" );
	if ( j != INVALID_JOINT && boss.GetJointWorldTransform( j, gameLocal.time, wrist, jointAxis ) ) {
		trace_t floor;
		gameLocal.clip.TracePoint( floor, wrist + idVec3( 0, 0, 30 ), wrist - idVec3( 0, 0, 96 ), MASK_SOLID, &boss );
		if ( floor.fraction < 1 ) {
			const idVec3 origin = floor.endpos + floor.c.normal * 2;
			PlayAtContact( boss, "fx/reprisal_guardian_rake", "reprisal_guardian_rake", origin, mat3_identity );
			return;
		}
	}
	boss.StartSoundShader( declManager->FindSound( "reprisal_guardian_rake" ), SND_CHANNEL_BODY3, 0, false, NULL );
}

bool ArenaStoneImpact( const trace_t &hit, const idVec3 &direction ) {
	// Both the outer walls and the pillars can be world brushes or static map models.
	// Keep the same head-on threshold for the charge hull and its brow sweep.
	if ( hit.fraction >= 1.0f || idMath::Fabs( hit.c.normal.z ) > 0.52f || hit.c.normal * direction > -0.40f ) return false;
	if ( hit.c.entityNum == ENTITYNUM_WORLD ) return true;
	const idEntity *obstacle = gameLocal.entities[hit.c.entityNum];
	return obstacle && !idStr::Icmp( obstacle->spawnArgs.GetString( "classname" ), "func_static" );
}

void StoneContact( idAI &boss, const trace_t &hit ) {
	const idVec3 dir = boss.viewAxis[0], up( 0, 0, 1 );
	const idVec3 chest = boss.GetPhysics()->GetOrigin() + up * 80;
	const idVec3 normal = hit.c.normal;
	idVec3 point( hit.c.point.x, hit.c.point.y, chest.z );
	trace_t stone;
	// Monster clip brushes include the broken masonry. Put the effect on the
	// visible face where possible, independently of the broad gameplay hull.
	gameLocal.clip.TracePoint( stone, chest, chest + dir * 240, MASK_SOLID, &boss );
	if ( stone.fraction < 1 && ( stone.endpos - point ).LengthSqr() < Square( 115.0f ) ) {
		point = stone.endpos + stone.c.normal * 3;
	} else {
		gameLocal.clip.TracePoint( stone, point + normal * 28, point - normal * 76, MASK_SOLID, &boss );
		if ( stone.fraction < 1 ) point = stone.endpos + stone.c.normal * 3;
		else point += normal * 3;
	}
	idVec3 tangent = up.Cross( normal );
	tangent.Normalize();
	const idMat3 axis( tangent, normal.Cross( tangent ), normal );
	PlayAtContact( boss, "fx/reprisal_guardian_collision", "reprisal_guardian_stone", point, axis );
}
}

void idAI::EndGuardianCharge( idAI *core, bool resume ) {
	const int stage = spawnArgs.GetInt( actionKey );
	if ( !stage ) return;
	if ( !core ) core = CoreOf( *this );
	if ( stage == Stagger && core && !core->IsDead() ) LiftCore( *this, *core, 0 );
	spawnArgs.Delete( socketKey );
	if ( stage == Stagger && core && !core->IsDead() && core->state == core->scriptObject.GetFunction( "state_Active" ) ) {
		core->SetState( "state_Inactive" );
	}
	ReleasePose( animator );
	const char *const keys[] = { actionKey, timeKey, lockKey, "reprisal_guardian_step", "reprisal_guardian_side" };
	for ( const char *key : keys ) spawnArgs.Delete( key );
	spawnArgs.SetInt( readyKey, gameLocal.time + 5200 + gameLocal.random.RandomInt( 2400 ) );
	if ( resume && !IsDead() && !IsHidden() ) SetAnimState( ANIMCHANNEL_LEGS, "Legs_Idle", 4 );
}

bool idAI::UpdateGuardianCharge() {
	const int now = gameLocal.time;
	const ChargeStage stage = static_cast<ChargeStage>( spawnArgs.GetInt( actionKey ) );
	idPlayer *player = gameLocal.GetLocalPlayer();
	idAI *core = CoreOf( *this );
	if ( !core || core->IsDead() || IsDead() || !player || enemy.GetEntity() != player || player->health <= 0 ||
	     player->IsHidden() || gameLocal.inCinematic || gameLocal.GetCamera() || state != scriptObject.GetFunction( "state_Combat" ) ||
	     idealState != state ) {
		if ( spawnArgs.FindKey( summonDueKey ) ) spawnArgs.Delete( summonDueKey );
		if ( stage != Ready ) EndGuardianCharge( core, false );
		return false;
	}

	// The retail combat thread can wait in combat_charge forever if pain interrupts
	// the run animation that clears its charge flag. Let a normal summon run first.
	// This also repairs a saved fight without changing its script or inventory layout.
	const function_t *summoning = core->scriptObject.GetFunction( "state_Active" );
	if ( !LivingSeeker( *this, NULL ) ) {
		if ( stage != Ready ) {
			spawnArgs.Delete( usedKey );
			EndGuardianCharge( core, true );
		}
		if ( core->state == summoning || core->idealState == summoning ) {
			spawnArgs.Delete( summonDueKey );
			return false;
		}
		const int due = spawnArgs.GetInt( summonDueKey );
		if ( !due ) {
			spawnArgs.SetInt( summonDueKey, now + 2400 );
		} else if ( now >= due ) {
			const char *const attackFlags[] = { "charge", "in_melee" };
			for ( const char *flag : attackFlags ) {
				int *value = reinterpret_cast<int *>( scriptObject.GetVariable( flag, ev_boolean ) );
				if ( value ) *value = 0;
			}
			StopMove( MOVE_STATUS_DONE );
			EndAttack();
			SetAnimState( ANIMCHANNEL_LEGS, "Legs_Idle", 4 );
			SetState( "state_Combat" );
			spawnArgs.Delete( summonDueKey );
		}
		return false;
	}
	if ( spawnArgs.FindKey( summonDueKey ) ) spawnArgs.Delete( summonDueKey );
	if ( spawnArgs.GetInt( "reprisal_guardian_phase" ) < 2 ) return false;

	if ( stage == Ready ) {
		if ( core->state == core->scriptObject.GetFunction( "state_Active" ) ) {
			spawnArgs.Delete( usedKey ); // Stock summon started a new Seeker wave.
			return false;
		}
		if ( !core->IsHidden() || spawnArgs.GetBool( usedKey ) ) return false;
		const int due = spawnArgs.GetInt( readyKey );
		if ( !due ) {
			spawnArgs.SetInt( readyKey, now + 1900 );
			return false;
		}
		if ( now < due || WaitState() || ( legsAnim.state != "Legs_Idle" && legsAnim.state != "Legs_Walk" && legsAnim.state != "Legs_Lost" ) ) return false;
		idVec3 delta = player->GetPhysics()->GetOrigin() - physicsObj.GetOrigin();
		if ( idMath::Fabs( delta.z ) > 80 ) return false;
		delta.z = 0;
		const float range = delta.Normalize();
		if ( range < 310 || range > 960 || delta * viewAxis[0] < 0.73f || !animator.GetAnim( "pillar_plant" ) ) return false;
		idAI *spotter = LivingSeeker( *this, player );
		if ( !spotter ) return false;
		trace_t lane;
		const idVec3 rise( 0, 0, 64 );
		gameLocal.clip.TracePoint( lane, physicsObj.GetOrigin() + rise, player->GetPhysics()->GetOrigin() + rise, MASK_SOLID, this );
		if ( lane.fraction < 1 && lane.c.entityNum != player->entityNumber ) return false;
		StopMove( MOVE_STATUS_DONE );
		EndAttack();
		Begin( *this, Plant );
		Play( *this, "pillar_plant", 130 );
		idEntityFx::StartFx( "fx/reprisal_guardian_mark", NULL, NULL, spotter, false );
		spotter->StartSoundShader( declManager->FindSound( "reprisal_guardian_mark" ), SND_CHANNEL_BODY3, 0, false, NULL );
		return true;
	}

	const int age = now - spawnArgs.GetInt( timeKey );
	idVec3 travel = vec3_origin;
	trace_t hit = {};
	hit.fraction = 1;
	if ( stage == Plant ) {
		if ( !spawnArgs.GetBool( lockKey ) ) {
			const float aim = ( player->GetPhysics()->GetOrigin() - physicsObj.GetOrigin() ).ToYaw();
			const float maxTurn = 160.0f * MS2SEC( gameLocal.msec );
			current_yaw += idMath::ClampFloat( -maxTurn, maxTurn, idMath::AngleNormalize180( aim - current_yaw ) );
			ideal_yaw = current_yaw;
			turnVel = 0;
			viewAxis = idAngles( 0, current_yaw, 0 ).ToMat3();
			if ( age >= clawContact ) {
				spawnArgs.SetBool( lockKey, true );
				Rake( *this );
			}
		}
		Shape( animator, Plant, age, 1 );
		if ( age >= launch ) {
			ReleasePose( animator );
			Begin( *this, Stride );
			Play( *this, "pillar_stride_l", 95, strideRate );
		}
	} else if ( stage == Stride ) {
		// Alternate the original left/right half strides. The sweeps use their
		// actual root translation at the same playback rate as the planted feet.
		idAnimBlend *clip = animator.CurrentAnim( ANIMCHANNEL_LEGS );
		if ( clip->IsDone( now - gameLocal.msec ) ) {
			const bool right = !spawnArgs.GetBool( "reprisal_guardian_step" );
			spawnArgs.SetBool( "reprisal_guardian_step", right );
			Play( *this, right ? "pillar_stride_r" : "pillar_stride_l", 0, strideRate );
		}
		idVec3 root;
		animator.GetDelta( now - gameLocal.msec, now, root );
		const idVec3 dir = viewAxis[0];
		travel = dir * idMath::ClampFloat( 0, 800 * MS2SEC( gameLocal.msec ), root.x );
		const idVec3 origin = physicsObj.GetOrigin();
		gameLocal.clip.Translation( hit, origin, origin + travel, physicsObj.GetClipModel(), physicsObj.GetAxis(), physicsObj.GetClipMask(), this );
		if ( hit.fraction < 1 && hit.c.normal.z > 0.52f ) hit.fraction = 1;
		const idVec3 forehead = origin + dir * 130 + idVec3( 0, 0, 78 );
		const idBounds brow( idVec3( -16, -16, -17 ), idVec3( 16, 16, 17 ) );
		trace_t head;
		gameLocal.clip.TraceBounds( head, forehead, forehead + travel, brow, MASK_SOLID | CONTENTS_BODY | CONTENTS_MONSTERCLIP, this );
		if ( head.fraction < hit.fraction && head.c.normal.z <= 0.52f ) hit = head;
		travel *= hit.fraction;
	} else if ( stage == Stagger ) {
		const float side = spawnArgs.GetFloat( "reprisal_guardian_side", "1" );
		Shape( animator, Stagger, age, side );
		LiftCore( *this, *core, 58.0f * Ease( age, 0, 170 ) * ( 1 - Ease( age, 1660, 2110 ) ) );
		if ( age >= 525 && !spawnArgs.GetBool( "reprisal_guardian_step" ) ) {
			spawnArgs.SetBool( "reprisal_guardian_step", true );
			Play( *this, "pillar_breathe", 180, 0.80f, true );
		}
		if ( age >= coreFadeAt && core->state == core->scriptObject.GetFunction( "state_Active" ) ) core->SetState( "state_Inactive" );
	}
	physicsObj.SetDelta( travel );
	RunPhysics();
	AI_ONGROUND = physicsObj.OnGround();

	if ( stage == Stride && ( hit.fraction < 1 || age >= 1750 ) ) {
		if ( ArenaStoneImpact( hit, viewAxis[0] ) ) {
			const float side = ( hit.c.point - physicsObj.GetOrigin() ) * viewAxis[1] < 0 ? -1.0f : 1.0f;
			spawnArgs.SetFloat( "reprisal_guardian_side", side );
			spawnArgs.Delete( "reprisal_guardian_step" );
			spawnArgs.SetBool( usedKey, true );
			Begin( *this, Stagger );
			Play( *this, "pillar_recoil", 35 );
			StoneContact( *this, hit );
			core->SetState( "state_Active" );
		} else {
			if ( hit.fraction < 1 && hit.c.entityNum == player->entityNumber ) {
				player->Damage( this, this, viewAxis[0], "damage_guardianCharge", 1.0f, INVALID_JOINT );
			}
			Begin( *this, Brake );
			Play( *this, "pillar_breathe", 230, 1, true );
		}
	} else if ( ( stage == Brake && age >= 360 ) || ( stage == Stagger && age >= recover ) ) {
		EndGuardianCharge( core, true );
		return false;
	}
	return true;
}
