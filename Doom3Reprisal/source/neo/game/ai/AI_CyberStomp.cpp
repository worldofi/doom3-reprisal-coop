// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "ai/AI.h"
#include "ai/CyberStompPose.h"
#include "CampaignBosses.h"
#include "CyberStompFx.h"
#include "Player.h"
#include "WorldSpawn.h"
#include "Fx.h"
#include "gamesys/SysCvar.h"

namespace {
const int contactMS = 900;
const int recoverMS = 1510;
const float waveSpeed = 530.0f;
const float waveRange = 590.0f;
const float clearance = 14.0f;

const char *const startKey = "reprisal_stomp_start";
const char *const readyKey = "reprisal_stomp_ready";
const char *const landedKey = "reprisal_stomp_landed";
const char *const waveKey = "reprisal_stomp_wave";
const char *const originKey = "reprisal_stomp_origin";
const char *const pairedKey = "reprisal_stomp_paired";
const char *const secondKey = "reprisal_stomp_second";
const char *const crossedKey = "reprisal_stomp_crossed";

bool StompingFootGround( idAI &boss, idVec3 &ground ) {
	const jointHandle_t marker = boss.GetAnimator()->GetJointHandle( "cyber_lfoot_dust" );
	idVec3 foot;
	idMat3 axis;
	if ( marker == INVALID_JOINT || !boss.GetJointWorldTransform( marker, gameLocal.time, foot, axis ) ) return false;
	const float height = boss.GetPhysics()->GetAbsBounds()[0].z;
	trace_t floor;
	gameLocal.clip.TracePoint( floor, idVec3( foot.x, foot.y, height + 64 ), idVec3( foot.x, foot.y, height - 58 ), MASK_SOLID, &boss );
	if ( floor.fraction >= 1.0f || floor.c.normal.z < 0.6f ) return false;
	ground = floor.endpos;
	return true;
}

void AdvanceWave( idAI &boss, idPlayer &player ) {
	const int impact = boss.spawnArgs.GetInt( waveKey, "-1" );
	if ( impact < 0 ) return;

	const idVec3 origin = boss.spawnArgs.GetVector( originKey );
	const float radius = Min( waveRange, MS2SEC( gameLocal.time - impact ) * waveSpeed );
	CyberStompFx::Wave( boss, origin, radius );

	const idBounds &bounds = player.GetPhysics()->GetAbsBounds();
	idVec3 feet = bounds.GetCenter();
	feet.z = bounds[0].z;
	idVec3 direction = feet - origin;
	direction.z = 0;
	const float distance = direction.LengthFast();
	if ( !boss.spawnArgs.GetBool( crossedKey ) && distance <= radius ) {
		// Resolve the crossing once. A successful jump cannot be hit on landing
		// inside the circle, even if the player saved while the wave was passing.
		boss.spawnArgs.SetBool( crossedKey, true );
		trace_t floor;
		gameLocal.clip.TracePoint( floor, feet + idVec3( 0, 0, 3 ), feet - idVec3( 0, 0, clearance + 1 ), MASK_SOLID, &player );
		if ( floor.fraction < 1.0f && floor.c.normal.z >= 0.55f && feet.z - floor.endpos.z <= clearance &&
			 idMath::Fabs( floor.endpos.z - origin.z ) <= 45.0f && !player.noclip ) {
			trace_t cover;
			const idVec3 rise( 0, 0, 30 );
			gameLocal.clip.TracePoint( cover, origin + rise, floor.endpos + rise, MASK_SOLID, &boss );
			if ( cover.fraction >= 1.0f ) {
				if ( distance < 1.0f ) direction = boss.GetPhysics()->GetAxis()[0];
				direction.Normalize();
				direction.z = 0.14f;
				player.DamageWithOrigin( &boss, &boss, direction, "damage_reprisal_cyber_stomp", 1.0f, INVALID_JOINT, &origin );
			}
		}
	}
	if ( radius >= waveRange ) boss.spawnArgs.Delete( waveKey );
}
}

void idAI::CancelCyberStomp( bool resume ) {
	if ( !spawnArgs.FindKey( startKey ) ) return;
	CyberStompFx::Clear( *this );
	CyberStompPose::Clear( *this, resume );
	const char *keys[] = { startKey, landedKey, waveKey, originKey, pairedKey, secondKey, crossedKey };
	for ( const char *key : keys ) spawnArgs.Delete( key );
	if ( !resume ) return;
	spawnArgs.SetInt( readyKey, gameLocal.time + 6400 + gameLocal.random.RandomInt( 2400 ) );
	if ( health > 0 && !AI_DEAD && !IsHidden() && !num_cinematics && !gameLocal.inCinematic && !gameLocal.GetCamera() ) {
		animator.Clear( ANIMCHANNEL_ALL, gameLocal.time, 120 );
		SetAnimState( ANIMCHANNEL_TORSO, "Torso_Idle", 3 );
		SetAnimState( ANIMCHANNEL_LEGS, "Legs_Idle", 3 );
	}
}

bool idAI::UpdateCyberStomp() {
	idPlayer *player = gameLocal.GetLocalPlayer();
	const int now = gameLocal.time;
	int start = spawnArgs.GetInt( startKey, "-1" );
	if ( !player || enemy.GetEntity() != player || player->health <= 0 ||
		 player->IsHidden() || health <= 0 || !fl.takedamage || gameLocal.inCinematic ||
		 gameLocal.GetCamera() || CampaignBosses::CyberPhaseHealth( *this ) <= 0 ) {
		if ( start >= 0 ) CancelCyberStomp();
		return false;
	}

	if ( start < 0 ) {
		if ( !AI_ENEMY_VISIBLE ) return false;
		const int ready = spawnArgs.GetInt( readyKey, "-1" );
		if ( ready < 0 ) {
			spawnArgs.SetInt( readyKey, now + 3200 );
			return false;
		}
		// Let any scripted rocket salvo or melee already in progress finish.
		if ( now < ready || WaitState() || !CyberStompPose::Supports( *this ) ) return false;
		idVec3 ground;
		if ( !StompingFootGround( *this, ground ) ) return false;
		const idVec3 delta = player->GetPhysics()->GetOrigin() - ground;
		if ( delta.x * delta.x + delta.y * delta.y > Square( waveRange ) || idMath::Fabs( delta.z ) > 96.0f ) return false;
		StopMove( MOVE_STATUS_DONE );
		EndAttack();
		animator.ClearAllAnims( now, 100 );
		animator.CycleAnim( ANIMCHANNEL_ALL, animator.GetAnim( "idle" ), now, 100 );
		start = now;
		spawnArgs.SetInt( startKey, start );
		if ( CampaignBosses::CyberCubeHitsLeft( *this ) <= 3 && gameLocal.random.RandomInt( 3 ) == 0 )
			spawnArgs.SetBool( pairedKey, true );
		CyberStompFx::Windup( *this, ground, false );
	}

	physicsObj.SetDelta( vec3_origin );
	RunPhysics();
	AI_ONGROUND = physicsObj.OnGround();
	const int age = now - start;
	CyberStompPose::Apply( *this, Min( age, recoverMS ) );
	if ( age >= contactMS && !spawnArgs.GetBool( landedKey ) ) {
		idVec3 ground;
		if ( !StompingFootGround( *this, ground ) ) { CancelCyberStomp(); return false; }
		spawnArgs.SetBool( landedKey, true );
		spawnArgs.SetInt( waveKey, now );
		spawnArgs.SetVector( originKey, ground );
		spawnArgs.Delete( crossedKey );
		CyberStompFx::Impact( *this, ground );
	}
	AdvanceWave( *this, *player );
	if ( age >= recoverMS ) {
		if ( spawnArgs.GetBool( pairedKey ) && !spawnArgs.GetBool( secondKey ) && CampaignBosses::CyberCubeHitsLeft( *this ) <= 3 ) {
			spawnArgs.SetBool( secondKey, true );
			spawnArgs.Delete( landedKey );
			spawnArgs.SetInt( startKey, now );
			CyberStompFx::Windup( *this, spawnArgs.GetVector( originKey ), true );
		} else if ( !spawnArgs.FindKey( waveKey ) ) {
			CancelCyberStomp();
			return false;
		}
	}
	return true;
}

// The knight has a single, short, jumpable plasma front. The footprint stays
// where his right hand landed even when the marine moves behind him.
namespace {
const int knightHitMS=950;
const int knightRecoverMS=1680;
const char *const knightStart="reprisal_knight_slam";
const char *const knightGround="reprisal_slam_ground";
const char *const knightReady="reprisal_slam_ready";
const char *const knightCrossed="reprisal_slam_crossed";
}
void idAI::StopKnightSlam() {
	CyberStompFx::Clear(*this);
	spawnArgs.Delete(knightStart);
	spawnArgs.Delete(knightGround);
	spawnArgs.Delete(knightCrossed);
	spawnArgs.SetInt(knightReady,gameLocal.time+7500+(entityNumber%6)*420);
	animator.ForceUpdate();
}

bool idAI::UpdateKnightSlam() {
	const int now=gameLocal.time;
	int start=spawnArgs.GetInt(knightStart,"-1");
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( gameLocal.isMultiplayer || !p || p->health<=0 || p->IsHidden() || p->noclip || p->fl.notarget ||
	     p->objectiveSystemOpen || p->GetInfluenceLevel() || !fl.takedamage || health<=0 || AI_DEAD ||
	     enemy.GetEntity()!=p || team==p->team || kickImpactUntil || bootPushUntil || AttackInterrupted() ||
	     spawnArgs.GetBool("reprisal_portal_baron") || spawnArgs.GetBool("reprisal_ally") ||
	     spawnArgs.GetInt("remake_sever_mask") || spawnArgs.FindKey("reprisal_pair_move") ||
	     cinematic || num_cinematics || gameLocal.inCinematic || gameLocal.GetCamera() ||
	     !state || state!=idealState || !strstr(state->Name(),"state_Combat") ) {
		if ( start>=0 ) StopKnightSlam();
		return false;
	}
	if ( start<0 ) {
		if ( !AI_ENEMY_VISIBLE || !AI_ENEMY_IN_FOV || !physicsObj.OnGround() || AI_PAIN || WaitState() ||
		     now<spawnArgs.GetInt(knightReady) || now<p->spawnArgs.GetInt("reprisal_big_tell_ready") ||
		     projectile.GetEntity() || attack.Length() || spawnArgs.GetBool("reprisal_bench_target") ||
		     spawnArgs.GetBool("reprisal_impact_dummy") || spawnArgs.GetBool("reprisal_lab_wait") ||
		     spawnArgs.GetBool("reprisal_turret") || GetBindMaster() ) return false;
		idVec3 dir=p->GetPhysics()->GetOrigin()-physicsObj.GetOrigin();
		if ( idMath::Fabs(dir.z)>38 ) return false;
		dir.z=0;
		const float dist=dir.Normalize();
		if ( dist<78 || dist>232 || dir*viewAxis[0]<.60f ) return false;
		if ( !spawnArgs.FindKey(knightReady) && !spawnArgs.GetBool("reprisal_response_trial") ) {
			spawnArgs.SetInt(knightReady,now+400+entityNumber%4*83);
			return false;
		}
		const int idle=animator.GetAnim("idle");
		if ( !idle || animator.GetJointHandle("rmiddle1")==INVALID_JOINT || animator.GetJointHandle("rankle")==INVALID_JOINT ) return false;
		const idVec3 src=physicsObj.GetOrigin()+idVec3(0,0,26);
		const idVec3 tip=src+idVec3(44,-17,0)*viewAxis;
		trace_t check;
		gameLocal.clip.TracePoint(check,src,tip,MASK_SOLID,this);
		if ( check.fraction<1 ) return false;
		gameLocal.clip.TracePoint(check,tip,tip-idVec3(0,0,42),MASK_SOLID,this);
		if ( check.fraction>=1 || check.c.normal.z<.7f || idMath::Fabs(check.endpos.z-physicsObj.GetOrigin().z)>9 ) return false;
		start=now;
		spawnArgs.SetInt(knightStart,start);
		p->spawnArgs.SetInt("reprisal_big_tell_ready",now+2450);
		StopMove(MOVE_STATUS_DONE);
		animator.ClearAllAnims(now,145);
		animator.CycleAnim(ANIMCHANNEL_ALL,idle,now,145);
		const idVec3 high=src+idVec3(11,-22,82)*viewAxis;
		idEntityFx *glow=idEntityFx::StartFx("fx/reprisal_knight_charge",&high,&mat3_identity,NULL,false);
		if ( glow ) spawnArgs.SetInt("reprisal_stomp_warning_fx",gameLocal.GetSpawnId(glow));
		StartSound("snd_sight2",SND_CHANNEL_VOICE,0,false,NULL);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Knight slam start %s %d distance %.1f\n",GetName(),now,dist);
	}
	const int age=now-start;
	if ( age<0 || age>=knightRecoverMS ) {
		StopKnightSlam();
		SetAnimState(ANIMCHANNEL_TORSO,"Torso_Idle",3);
		SetAnimState(ANIMCHANNEL_LEGS,"Legs_Idle",3);
		return false;
	}
	physicsObj.SetDelta(vec3_origin);
	physicsObj.ForceDeltaMove(false);
	RunPhysics();
	AI_ONGROUND=physicsObj.OnGround();
	animator.ForceUpdate();
	if ( age<knightHitMS ) return true;
	if ( !spawnArgs.FindKey(knightGround) ) {
		idVec3 hand; idMat3 axis;
		if ( !GetJointWorldTransform(animator.GetJointHandle("rmiddle1"),now,hand,axis) ) { StopKnightSlam(); return false; }
		trace_t floor;
		const idVec3 up(0,0,25),startPos=physicsObj.GetOrigin();
		idVec3 above(hand.x,hand.y,startPos.z+25);
		gameLocal.clip.TracePoint(floor,startPos+up,above,MASK_SOLID,this);
		if ( floor.fraction<1 ) { StopKnightSlam(); return false; }
		gameLocal.clip.TracePoint(floor,above,above-idVec3(0,0,40),MASK_SOLID,this);
		if ( floor.fraction>=1 || floor.c.normal.z<.65f ) { StopKnightSlam(); return false; }
		spawnArgs.SetVector(knightGround,floor.endpos);
		if ( gameLocal.world ) gameLocal.world->DisplaceProps(*this,floor.endpos+idVec3(0,0,13),viewAxis[0],250,false);
		const idVec3 flash=floor.endpos+idVec3(0,0,3);
		idEntityFx::StartFx("fx/reprisal_knight_slam",&flash,&mat3_identity,NULL,false);
		StartSound("snd_deepfs",SND_CHANNEL_BODY,0,false,NULL);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Knight impact %d height %.1f\n",age,hand.z-floor.endpos.z);
	}
	const idVec3 origin=spawnArgs.GetVector(knightGround);
	const float radius=Min(CyberStompFx::knightRange,(age-knightHitMS)*.41f);
	CyberStompFx::Wave(*this,origin,radius,CyberStompFx::KNIGHT_PLASMA);
	const idBounds &bounds=p->GetPhysics()->GetAbsBounds();
	const idVec3 feet(bounds.GetCenter().x,bounds.GetCenter().y,bounds[0].z);
	idVec3 dir=feet-origin; dir.z=0;
	if ( !spawnArgs.GetBool(knightCrossed) && dir.LengthSqr()<=Square(radius) ) {
		// Consume the crossing even on a miss. Landing inside cannot double-hit.
		spawnArgs.SetBool(knightCrossed,true);
		const idVec3 above(0,0,30);
		trace_t floor,wall;
		gameLocal.clip.TracePoint(floor,feet+idVec3(0,0,2),feet-idVec3(0,0,13),MASK_SOLID,p);
		gameLocal.clip.TracePoint(wall,origin+above,feet+above,MASK_SOLID,this);
		const bool hit=floor.fraction<1 && floor.c.normal.z>.55f && idMath::Fabs(floor.endpos.z-origin.z)<39 && wall.fraction>=1;
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Knight crossing at %d radius %.1f contact %d\n",age,radius,int(hit));
		if ( hit ) {
			if ( dir.Normalize()<.1f ) dir=viewAxis[0];
			dir.z=.13f;
			p->DamageWithOrigin(this,this,dir,"damage_reprisal_knight_slam",1.f,INVALID_JOINT,&origin);
		}
	}
	return true;
}
