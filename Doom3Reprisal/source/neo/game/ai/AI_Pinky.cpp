// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "idlib/geometry/JointTransform.h"
#include "ai/AI.h"
#include "Player.h"
#include "CorpseGore.h"
#include "WorldSpawn.h"
#include "gamesys/SysCvar.h"

// Keep the hips in phase with the stock run cycle. Apply the shortened
// stride and the sideways slide through normal monster physics.
void idAI::UpdatePinkyGait( const idMat3 &previousAxis, idVec3 &delta ) {
	const jointHandle_t hip = animator.GetJointHandle( "Hips" );
	if ( hip == INVALID_JOINT ) return;
	const int lost = spawnArgs.GetInt( "remake_sever_mask" );
	const float left = lost & 8 ? 1.0f : idMath::ClampFloat(0,.8f, (spawnArgs.GetFloat("remake_wound_8")-24)/90.0f);
	const float right = lost & 16 ? 1.0f : idMath::ClampFloat(0,.8f, (spawnArgs.GetFloat("remake_wound_16")-24)/90.0f);
	const float limp = Max( left, right );
	const idAnimBlend *legs = animator.CurrentAnim( ANIMCHANNEL_LEGS );
	if ( limp <= 0.0f || !CanTakeLimbWound() || !physicsObj.OnGround() || combatReactUntil ||
	     !enemy.GetEntity() || delta.LengthSqr() < .0001f || !legs->AnimNum() ||
	     ( idStr::Icmp( legs->AnimName(), "walk" ) && idStr::Icmp( legs->AnimName(), "run" ) ) ) {
		animator.ClearJoint( hip );
		return;
	}
	const int now = gameLocal.time;
	const float phase = idMath::TWO_PI * legs->GetFrameNumber( now ) / Max( 1, legs->NumFrames()-1 );
	const float weight = .5f + .5f * idMath::Sin( phase );
	const float loaded = left * weight + right * (1-weight);
	const float list = left * weight - right * (1-weight);
	// A scraping hydraulic boot spits once as the weight comes back onto it.
	if ( loaded>.44f && gameLocal.time>=spawnArgs.GetInt("reprisal_scrape_ready") ) {
		const int side=list>0 ? 8:16;
		const jointHandle_t foot=animator.GetJointHandle(side==8?"Lankle_r":"Rankle_r");
		idVec3 sole; idMat3 axis;
		if ( !(lost&side) && foot!=INVALID_JOINT && GetJointWorldTransform(foot,gameLocal.time,sole,axis) ) {
			corpseGore::EmitDrops("reprisal_phase_sparks",sole,-viewAxis[0]+idVec3(0,0,.32f),entityNumber);
		}
		spawnArgs.SetInt("reprisal_scrape_ready",gameLocal.time+390);
	}
	delta *= 1.0f - .12f * limp - .38f * loaded;
	const float turn = previousAxis[0] * viewAxis[1];
	const char *startKey = "reprisal_pinky_oil_slip";
	int start = spawnArgs.GetInt( startKey, "-3000" );
	const idVec3 up = -physicsObj.GetGravityNormal();
	if ( limp >= .5f && now-start >= 2400 && idMath::Fabs(turn) > .012f &&
	     idMath::Fabs( idMath::AngleNormalize180( ideal_yaw - current_yaw ) ) > 45.0f ) {
		// Momentum carries the haunches to the outside of the turn. Never
		// add an untested step into a pit or through a closed door.
		const idVec3 side = viewAxis[1] * ( turn > 0 ? 1.0f : -1.0f );
		const idVec3 edge = physicsObj.GetOrigin() + side * 22.0f + up * 8.0f;
		trace_t ground;
		gameLocal.clip.TracePoint( ground, edge, edge-up*20.0f, MASK_SOLID, this );
		if ( ground.fraction < 1 && ground.c.normal*up > .72f ) {
			start = now;
			spawnArgs.SetInt( startKey, start );
			spawnArgs.SetVector( "reprisal_pinky_oil_slide", side );
			const idVec3 contact = physicsObj.GetOrigin() - viewAxis[0]*22.0f + up*3.0f;
			if ( gameLocal.world && g_decals.GetBool() ) gameLocal.world->PlaceMachineOil( contact, -up, side, true );
			corpseGore::EmitDrops( "reprisal_pinky_metal_hit", contact, up, entityNumber );
			const idDict *rig = gameLocal.FindEntityDefDict( "reprisal_pinky_hydraulics", false );
			if ( rig ) StartSoundShader( declManager->FindSound( rig->GetString("snd_hit") ), SND_CHANNEL_ITEM, 0, false, NULL );
			if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Pinky slip %s at %d\n", GetName(), now );
		}
	}
	float skid = 0.0f, roll = 0.0f;
	if ( now >= start && now-start < 360 ) {
		const idVec3 side = spawnArgs.GetVector( "reprisal_pinky_oil_slide" );
		skid = idMath::Sin( idMath::PI * (now-start)/360.0f );
		roll = skid * (side * viewAxis[1]);
		delta = delta * (1.0f - .8f*skid) + side * (skid * .066f * (now - gameLocal.previousTime));
	}
	animator.SetJointPos( hip, JOINTMOD_WORLD, idVec3( 0, 1.8f*list+2.6f*roll, -4.5f*loaded-5.8f*skid ) );
	animator.SetJointAxis( hip, JOINTMOD_WORLD, idAngles( 1.8f*loaded, -8*roll, -11*list-14*roll ).ToMat3() );
}

namespace {
const int legacyRiseMS = 480;

void IdleChannels( idAI &ai ) {
	ai.SetWaitState( "" );
	ai.SetAnimState( ANIMCHANNEL_TORSO, "Torso_Idle", 3 );
	ai.SetAnimState( ANIMCHANNEL_LEGS, "Legs_Idle", 3 );
}

bool FindStandingRoom( idAI &victim, idPhysics_Monster &standing, idVec3 &spot ) {
	const idVec3 pelvis = victim.GetPhysics()->GetOrigin();
	const idVec3 offsets[] = { vec3_origin, idVec3(22,0,0), idVec3(-22,0,0), idVec3(0,22,0), idVec3(0,-22,0),
		idVec3(32,32,0), idVec3(32,-32,0), idVec3(-32,32,0), idVec3(-32,-32,0),
		idVec3(52,0,0), idVec3(-52,0,0), idVec3(0,52,0), idVec3(0,-52,0) };
	for ( const idVec3 &offset : offsets ) {
		const idVec3 start = pelvis + offset + idVec3(0,0,12);
		trace_t lane, floor;
		gameLocal.clip.TracePoint( lane, pelvis, start, MASK_SOLID, &victim );
		if ( lane.fraction < 1.0f ) continue;
		gameLocal.clip.TracePoint( floor, start, start - idVec3(0,0,110), MASK_SOLID, &victim );
		if ( floor.fraction >= 1.0f || floor.c.normal.z < 0.68f ) continue;
		spot = floor.endpos + idVec3(0,0,1.0f - standing.GetBounds()[0].z);
		if ( !gameLocal.clip.Contents(spot, standing.GetClipModel(), standing.GetAxis(), MASK_MONSTERSOLID, &victim) ) return true;
	}
	return false;
}
}

// Only older saves can contain a locked roar, lunge or wall stun. Release the
// native animation channels and pending root motion without restarting a
// campaign trigger or replacing the actor's current enemy.
void idAI::RestoreRetiredPinkyCharge() {
	const int phase = spawnArgs.GetInt( "reprisal_charge_phase" );
	spawnArgs.Delete( "reprisal_pinky_charge" );
	spawnArgs.Delete( "reprisal_charge_phase" );
	spawnArgs.Delete( "reprisal_charge_ready" );
	spawnArgs.Delete( "reprisal_charge_until" );
	spawnArgs.Delete( "reprisal_charge_dir" );
	if ( !phase ) return;
	physicsObj.SetDelta( vec3_origin );
	if ( phase == 2 ) {
		// Drop lunge momentum, retaining any velocity along gravity on a slope.
		const idVec3 &gravity = physicsObj.GetGravityNormal();
		physicsObj.SetLinearVelocity( gravity * (gravity * physicsObj.GetLinearVelocity()) );
	}
	animator.Clear( ANIMCHANNEL_ALL, gameLocal.time, 110 );
	if ( health > 0 && !AI_DEAD && !IsHidden() && !num_cinematics && move.moveType == MOVETYPE_ANIM ) IdleChannels( *this );
}

// A temporary fall uses the living actor's pose and inventory. Only the
// actual death path may fire targets, count a kill or drop equipment.
bool idAI::BeginImpactFall( const idVec3 &velocity ) {
	if ( !CanTakeLimbWound() || !af.IsLoaded() || af.IsActive() || !animator.GetAnim("af_pose") ||
	     !animator.GetAnim("idle") || spawnArgs.GetInt("reprisal_crawl_stage") ||
	     spawnArgs.GetBool("reprisal_range_disarmed") || physicsObj.GetGravityNormal().z > -.99f ) return false;
	const char *script = spawnArgs.GetString( "scriptobject" );
	if ( idStr::Icmp(script,"monster_zombie") && idStr::Icmp(script,"monster_zombie_security_pistol") &&
	     idStr::Icmp(script,"monster_demon_imp") && idStr::Icmp(script,"monster_demon_maggot") ) return false;
	trace_t floor;
	const idVec3 point = physicsObj.GetOrigin() + idVec3(0,0,10);
	gameLocal.clip.TracePoint( floor, point, point - idVec3(0,0,96), MASK_SOLID, this );
	if ( floor.fraction >= 1.0f || floor.c.normal.z < .68f ) return false;
	StopMove( MOVE_STATUS_DONE );
	EndAttack();
	RemoveProjectile();
	if ( buckleSide ) animator.ClearJoint( animator.GetJointHandle( "Body" ) );
	combatReactUntil = combatBlendOutAt = buckleSide = kickImpactUntil = wallKneelAt = 0;
	spawnArgs.Delete( "reprisal_kick_stagger_at" );
	spawnArgs.Delete( "reprisal_hook_combo_until" );
	spawnArgs.Delete( "reprisal_hook_tug" );
	spawnArgs.SetBool( "reprisal_hook_stop", true );
	spawnArgs.SetInt( "reprisal_trample_down", gameLocal.time + 950 );
	physicsObj.DisableClip();
	af.StartFromCurrentPose( 0 );
	idPhysics_AF *rag = af.GetPhysics();
	for ( int i = 0; i < rag->GetNumBodies(); ++i ) {
		const float height = idMath::ClampFloat(0,1,(rag->GetOrigin(i).z - floor.endpos.z) / 72.0f);
		rag->SetAngularVelocity( vec3_origin, i );
		rag->SetLinearVelocity( velocity * (.40f + .72f * height), i );
	}
	BecomeActive( TH_THINK | TH_PHYSICS );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Impact fall %s at %s\n", GetName(), rag->GetOrigin().ToString(1) );
	return true;
}

// The same recovery also resumes falls saved by older builds.
bool idAI::WakeMarine( idAFEntity_Base &corpse, idPlayer &player ) {
	if ( gameLocal.isMultiplayer || gameLocal.inCinematic || !corpse.IsActiveAF() || corpse.IsHidden() ||
	     corpse.GetBindMaster() || corpse.targets.Num() || corpse.spawnArgs.GetBool("reprisal_resurrected") ||
	     corpse.spawnArgs.GetInt("remake_sever_mask") || corpse.spawnArgs.FindKey("reprisal_rite_caster") ||
	     idStr::Icmpn(corpse.GetEntityDefName(),"env_ragdoll_marine",18) ) return false;
	const idVec3 up(0,0,1);
	const idVec3 center=corpse.GetPhysics()->GetAbsBounds().GetCenter();
	if ( (player.GetPhysics()->GetOrigin()-center).LengthSqr()<Square(78.f) ) return false;
	trace_t tr;
	gameLocal.clip.TracePoint(tr,center+up*8,center-up*56,MASK_SOLID,&corpse);
	if ( tr.fraction>=1 || tr.c.normal.z<.81f || tr.c.entityNum!=ENTITYNUM_WORLD ) return false;
	const idVec3 spot=tr.endpos+up;
	gameLocal.clip.TraceBounds(tr,spot,spot+up,idBounds(idVec3(-22,-22,0),idVec3(22,22,76)),MASK_MONSTERSOLID,&corpse);
	if ( tr.fraction<1 ) return false;
	gameLocal.clip.TracePoint(tr,player.GetEyePosition(),center,MASK_SOLID,&player);
	if ( tr.fraction<1 ) return false;
	idDict args;
	args.Set("classname","monster_zombie_tshirt_bald");
	// Keep the map's head variant on the same marine mesh during the handoff.
	const char *marineHead=corpse.spawnArgs.GetString("def_head");
	if ( *marineHead ) args.Set("def_head",marineHead);
	args.SetBool("reprisal_marine_wake",true);
	args.SetBool("reprisal_resurrected",true);
	args.SetVector("origin",spot);
	args.SetFloat("angle",(player.GetPhysics()->GetOrigin()-spot).ToYaw());
	const int desk=corpse.spawnArgs.GetInt("reprisal_test_desk");
	if ( desk ) args.SetInt("reprisal_test_desk",desk);
	idEntity *e=NULL;
	if ( !gameLocal.SpawnEntityDef(args,&e) || !e || !e->IsType(idAI::Type) ) return false;
	idAI *actor=static_cast<idAI*>(e);
	actor->SetEnemy(&player);
	actor->ActivateSpawn(&player);
	actor->StandFromTrample(spot,&corpse);
	if ( !actor->spawnArgs.FindKey("reprisal_trample_rise") ) {
		actor->Hide(); actor->PostEventMS(&EV_Remove,0); return false;
	}
	corpse.spawnArgs.SetBool("reprisal_resurrected",true);
	corpse.UnlinkCombat();
	corpse.GetPhysics()->PutToRest();
	corpse.GetPhysics()->DisableClip();
	corpse.Hide();
	actor->StartSound("snd_sight",SND_CHANNEL_VOICE,0,false,NULL);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Marine possessed %s at %s\n",actor->GetName(),spot.ToString(1));
	return true;
}

void idAI::StandFromTrample( const idVec3 &spot, idAFEntity_Base *corpse ) {
	// Capture the last simulated pose in the new standing frame. Blending it
	// onto the idle animation avoids snapping the hips and feet upright.
	idAnimator *source = corpse ? corpse->GetAnimator() : &animator;
	if ( !source || !animator.GetAnim("af_pose") || !animator.GetAnim("idle") ) return;
	if ( source->ModelHandle()!=animator.ModelHandle() ) {
		if ( !corpse || !spawnArgs.GetBool("reprisal_marine_wake") || source->NumJoints()!=animator.NumJoints() ) return;
		for ( int i=0;i<animator.NumJoints();++i ) {
			const jointHandle_t id=static_cast<jointHandle_t>(i);
			if ( idStr::Icmp(source->GetJointName(id),animator.GetJointName(id)) ) return;
		}
	}
	if ( !corpse ) {
		af.UpdateAnimation();
		UpdateModelTransform();
	}
	source->CreateFrame( gameLocal.time, true );
	int count;
	idJointMat *joints;
	source->GetJoints( &count, &joints );
	if ( !joints || count < 2 || count!=animator.NumJoints() ) return;
	const renderEntity_t &fallen = corpse ? *corpse->GetRenderEntity() : renderEntity;
	const idVec3 oldPelvis = corpse ? corpse->GetPhysics()->GetOrigin() : af.GetPhysics()->GetOrigin();
	const auto jointPoint = [&](const char *name, const idVec3 &fallback) {
		const jointHandle_t id = animator.GetJointHandle(name);
		return id >= 0 && id < count ? fallen.origin + joints[id].ToVec3() * fallen.axis : fallback;
	};
	const idVec3 hips = jointPoint("Hips",oldPelvis);
	const idVec3 shoulders = jointPoint("Shoulders",jointPoint("Chest",hips));
	const idVec3 across = jointPoint("Lupleg",hips)-jointPoint("Rupleg",hips);
	const idVec3 face = across.Cross(shoulders-hips);
	const bool imp = !idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_imp");
	const bool maggot = !idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_maggot");
	const bool prone = face.z < 0.0f;
	const bool nativeRise=corpse && !imp && !maggot &&
		(idStr::Icmpn(spawnArgs.GetString("scriptobject"),"monster_zombie",14) || animator.GetJointHandle("Hips")<0 ||
		 animator.GetJointHandle("Lhand")<0 || animator.GetJointHandle("Rhand")<0);

	idVec3 forward = shoulders-hips;
	forward.z=0;
	if ( !imp && !maggot && !prone ) forward = -forward;
	// A body lying on its back can point head-first at the wall. Start
	// the roll away from that plane, so the planted claws have room.
	const bool wall = imp && spawnArgs.FindKey("reprisal_imp_rise_away");
	if ( wall ) {
		idVec3 normal = spawnArgs.GetVector("reprisal_imp_rise_away");
		normal.z=0;
		normal.Normalize();
		if ( forward.Normalize()<5.0f || forward*normal<.32f ) {
			forward -= normal*(forward*normal);
			forward += 1.35f*normal;
		}
		forward *= 10.0f;
	}
	if ( !nativeRise && forward.Normalize() > 5.0f ) {
		current_yaw = ideal_yaw = forward.ToYaw();
		viewAxis = idAngles(0,current_yaw,0).ToMat3();
	}
	const char *clip = nativeRise ? "rite_lift" : imp && animator.GetAnim("crawl_idle") ? "crawl_idle" :
		(imp || maggot) ? "jump_end" : prone ? "crawl_n_getup" : across.x * forward.x + across.y * forward.y > 0 ? "getup1" : "getup2";
	if ( corpse ) spawnArgs.SetBool("reprisal_possession_rise",true);
	const int duration = nativeRise ? 1950 : (corpse ? (imp ? 795 : 720) : 0) + (imp ? (wall ? 1340 : 1180) : maggot ? 1040 : prone ? 1540 : 1710) + 35 * (entityNumber % 4);
	spawnArgs.SetInt("reprisal_rise_begin",gameLocal.time);
	spawnArgs.Set("reprisal_rise_clip",clip);
	spawnArgs.SetVector("reprisal_rise_anchor",(hips-spot)*viewAxis.Transpose());
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Getup %s %s duration=%d at %d, face %.1f\n", GetName(),clip,duration,gameLocal.time,face.z);
	// Pin each hand to the ground once, even if the body landed across a step.
	// Use independent contacts so a ledge can leave one hand unsupported.
	const idVec3 localHip = (hips - spot) * viewAxis.Transpose();
	for ( int i=0; !nativeRise && i<2; ++i ) {
		const float side = i ? -1.0f : 1.0f;
		const bool front = prone || imp || maggot;
		const float extent = imp ? 22.0f : maggot ? 20.0f : front ? 17.0f : -4.5f;
		const float spacing = imp ? 14.0f : front ? 11.5f : 13.0f;
		const idVec3 point = spot + idVec3(localHip.x + extent + side*1.35f,localHip.y + side*spacing,0) * viewAxis;
		trace_t floor;
		if ( gameLocal.clip.TracePoint(floor,spot+idVec3(0,0,14),point+idVec3(0,0,12),MASK_SOLID,this) ) continue;
		gameLocal.clip.TracePoint(floor,point + idVec3(0,0,12),point - idVec3(0,0,16),MASK_SOLID,this);
		if ( floor.fraction >= 1.0f || floor.c.normal.z < .65f ) continue;
		spawnArgs.SetVector(i ? "reprisal_rise_right" : "reprisal_rise_left",
			(floor.endpos - spot + idVec3(0,0,2.4f)) * viewAxis.Transpose() - modelOffset);
	}
	// Capture the fallen ankles before replacing the articulated figure. Find
// the two footholds once, in the same model frame as the planted palms.
	const int idle=animator.GetAnim("idle");
	const bool leadRight=jointPoint("Rhand",hips).z<jointPoint("Lhand",hips).z;
	spawnArgs.SetBool("reprisal_rise_right_first",leadRight);
	for ( int i=0; !nativeRise && i<2; ++i ) {
		const char *joint=maggot ? (i ? "Rankle" : "Lankle") : (i ? "Rankle_r" : "Lankle_r");
		const jointHandle_t id=animator.GetJointHandle(joint);
		idVec3 stand;
		idMat3 orient;
		if ( id<0 || id>=count || !idle || !GetJointTransformForAnim(id,idle,0,stand,orient) ) continue;
		const idVec3 ankle=(jointPoint(joint,hips)-spot)*viewAxis.Transpose()-modelOffset;
		idVec3 local=stand+modelOffset;
		local.z=0;
		const idVec3 point=spot+local*viewAxis;
		trace_t floor;
		if ( gameLocal.clip.TracePoint(floor,spot+idVec3(0,0,12),point+idVec3(0,0,12),MASK_SOLID,this) ) continue;
		if ( !gameLocal.clip.TracePoint(floor,point+idVec3(0,0,12),point-idVec3(0,0,16),MASK_SOLID,this) ||
		     floor.c.normal.z<.65f ) continue;
		stand.z=(floor.endpos.z-spot.z)+Max(imp ? 7.3f : 4.4f,stand.z+modelOffset.z)-modelOffset.z;
		spawnArgs.SetVector(i ? "reprisal_rise_ankle_r":"reprisal_rise_ankle_l",ankle);
		spawnArgs.SetVector(i ? "reprisal_rise_foot_r":"reprisal_rise_foot_l",stand);
	}
	const idMat3 standingAxis = viewAxis * physicsObj.GetAxis();
	const idMat3 rotation = fallen.axis * standingAxis.Transpose();
	const idVec3 offset = (fallen.origin - spot) * standingAxis.Transpose() - modelOffset;
	idBounds poseBounds;
	poseBounds.Clear();
	animator.InitAFPose();
	for ( int i = 0; i < count; ++i ) {
		const idVec3 point = offset + joints[i].ToVec3() * rotation;
		animator.SetAFPoseJointMod( static_cast<jointHandle_t>(i), AF_JOINTMOD_BOTH, joints[i].ToMat3()*rotation, point );
		poseBounds.AddPoint( point );
	}
	const int end = gameLocal.time + duration;
	animator.FinishAFPose( animator.GetAnim("af_pose"), poseBounds.Expand(22), end );
	animator.SetAFPoseBlendWeight( 1.0f );
	if ( !corpse ) {
		af.Stop();
		SetPhysics( &physicsObj );
	}
	physicsObj.SetOrigin( spot );
	physicsObj.SetLinearVelocity( vec3_origin );
	physicsObj.EnableClip();
	physicsObj.LinkClip();
	spawnArgs.Delete( "reprisal_trample_down" );
	spawnArgs.SetInt( "reprisal_trample_rise", end );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Impact rise %s at %s\n", GetName(), spot.ToString(1) );
	SetWaitState( "" );
	animator.CycleAnim( ANIMCHANNEL_ALL, animator.GetAnim("idle"), gameLocal.time, 0 );
	if ( enemy.GetEntity() && enemy.GetEntity()->health > 0 ) SetState( "state_Combat" );
	if ( corpse ) {
		animator.ForceUpdate();
		animator.CreateFrame(gameLocal.time,true);
	}
	UpdateVisuals();
}

// The first constrained pose can be very close to a wall or another
// falling actor. Absorb solver rebound without moving the body through
// geometry. This runs only during the short living knockdown.
static void DampenImpactRebound( idPhysics_AF &rag, const idVec3 &contact ) {
	if ( rag.IsAtRest() ) return;
	idVec3 away = rag.GetOrigin() - contact;
	away.z = 0;
	const float travel = away.Normalize();
	const float cap = idMath::ClampFloat(0.0f,136.0f,(48.0f-travel)*4.0f);
	for ( int i=0; i<rag.GetNumBodies(); ++i ) {
		const idVec3 v = rag.GetLinearVelocity(i);
		idVec3 horizontal( v.x, v.y, 0 );
		horizontal.Truncate( i ? 205.0f : 138.0f );
		if ( travel > 8.0f && horizontal * away > cap ) horizontal -= away * (horizontal * away - cap);
		horizontal.z = idMath::ClampFloat( -395.0f, 85.0f, v.z );
		if ( (horizontal - v).LengthSqr() > 0.01f ) rag.SetLinearVelocity( horizontal, i );
		idVec3 spin = rag.GetAngularVelocity(i);
		if ( spin.LengthSqr() > Square(14.0f) ) rag.SetAngularVelocity( spin.Truncate(14.0f), i );
	}
}

void idAI::UpdateTrampledActor() {
	const int now = gameLocal.time;
	if ( spawnArgs.GetInt("reprisal_trample_down") ) {
		if (af.IsActive() && spawnArgs.FindKey("rp_air_by")) {
            idEntityPtr<idAI> ref;ref.SetSpawnId(spawnArgs.GetInt("rp_air_by"));
            idAI *caster=ref.GetEntity();
            idPhysics_AF *rag=af.GetPhysics();
            const int end=spawnArgs.GetInt("rp_thrown");
            if(end>now && caster && !gameLocal.inCinematic) {
                idPlayer *p=gameLocal.GetLocalPlayer();
                const idVec3 pos=rag->GetOrigin();
                if(p && p->health>0 && !p->noclip && !p->fl.notarget && !spawnArgs.GetBool("rp_throw_hit") &&
                   p->GetPhysics()->GetAbsBounds().Expand(24).ContainsPoint(pos)) {
                    trace_t face; const idVec3 center=p->GetPhysics()->GetAbsBounds().GetCenter();
                    gameLocal.clip.TracePoint(face,pos,center,MASK_SOLID,this);
                    if(face.fraction==1 || face.c.entityNum==p->entityNumber) {
                        spawnArgs.SetBool("rp_throw_hit",true);
                        idVec3 dir=center-pos;dir.Normalize();
                        p->DamageWithOrigin(this,caster,dir,"melee_revRightClaw",1.f,INVALID_JOINT,&pos);
                    }
                }
            } else if(!end && caster && caster->health>0 && caster->spawnArgs.GetInt("rp_carried")==gameLocal.GetSpawnId(this) &&
                    now-spawnArgs.GetInt("rp_air_at")<800 && !gameLocal.inCinematic) {
                const float f=idMath::ClampFloat(0,1,(now-spawnArgs.GetInt("rp_air_at"))/495.f);
                const idMat3 &basis=caster->GetRenderEntity()->axis;
                const idVec3 aim=caster->GetPhysics()->GetOrigin()+basis[0]*(77-13*f)-basis[1]*(35+13*f)+idVec3(0,0,35+50*f*f*(3-2*f));
                idVec3 v=(aim-rag->GetOrigin())*16.f;
                v.Truncate(266);
                for(int i=0;i<rag->GetNumBodies();++i) rag->SetLinearVelocity(v*(i?.84f:1.f),i);
            } else {
                spawnArgs.Delete("rp_air_by");spawnArgs.Delete("rp_thrown");spawnArgs.Delete("rp_throw_hit");
            }
        } else if (af.IsActive() && now>=spawnArgs.GetInt("rp_bowled")) DampenImpactRebound( *af.GetPhysics(), physicsObj.GetOrigin() );
		RunPhysics();
		if ( now >= spawnArgs.GetInt("reprisal_trample_down") ) {
			if ( spawnArgs.FindKey("rp_feign_hp") ) {
				idPlayer *p=gameLocal.GetLocalPlayer();
				bool wake=health<spawnArgs.GetInt("rp_feign_hp") || !cvarSystem->GetCVarBool("g_horrorFX");
				if ( !wake && p && p->health>0 && !gameLocal.inCinematic && !p->noclip && !p->fl.notarget ) {
					const idVec3 core=GetPhysics()->GetAbsBounds().GetCenter();
					if ( (p->GetPhysics()->GetOrigin()-core).LengthSqr()<Square(169.f) ) {
						trace_t hit;
						gameLocal.clip.TracePoint(hit,p->GetEyePosition(),core,MASK_SOLID,p);
						wake=hit.fraction>=1.f || hit.c.entityNum==entityNumber;
					}
				}
				if ( !wake ) {
					spawnArgs.SetInt("reprisal_trample_down",now+154);
					return;
				}
				spawnArgs.Delete("rp_feign_hp");
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Feign wake %s\n",GetName());
			}
			idVec3 spot;
			if ( FindStandingRoom(*this,physicsObj,spot) ) StandFromTrample( spot );
			else spawnArgs.SetInt( "reprisal_trample_down", now + 180 );
		}
		return;
	}
	const int end = spawnArgs.GetInt( "reprisal_trample_rise" );
	const int begin = spawnArgs.GetInt("reprisal_rise_begin","-1");
	const float t = RisePhase(spawnArgs,idMath::ClampFloat(0,1,(now-begin)/float(Max(1,end-begin))));
	const bool nativeRise=!idStr::Cmp(spawnArgs.GetString("reprisal_rise_clip"),"rite_lift");
	const float left = nativeRise ? (1.f-t) : begin < 0 ? idMath::ClampFloat(0,1,(end-now)/float(legacyRiseMS)) :
		idMath::ClampFloat(0,1,1.0f-t/(end-begin < 1200 ? .48f : .31f));
	animator.SetAFPoseBlendWeight( left*left*(3.0f-2.0f*left) );
	animator.ForceUpdate();
	RunPhysics();
	if ( now >= end ) {
		animator.ClearAFPose();
		animator.Clear( ANIMCHANNEL_ALL, now, 120 );
		spawnArgs.Delete( "reprisal_trample_rise" );
		spawnArgs.Delete( "reprisal_rise_begin" );
		spawnArgs.Delete( "reprisal_rise_anchor" );
		spawnArgs.Delete( "reprisal_rise_clip" );
		spawnArgs.Delete( "reprisal_rise_left" );
		spawnArgs.Delete( "reprisal_rise_right" );
		spawnArgs.Delete("reprisal_rise_foot_l");
		spawnArgs.Delete("reprisal_rise_foot_r");
		spawnArgs.Delete("reprisal_rise_ankle_l");
		spawnArgs.Delete("reprisal_rise_ankle_r");
		spawnArgs.Delete("reprisal_rise_right_first");
		spawnArgs.Delete("reprisal_possession_rise");
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Impact recovered %s\n", GetName() );
		IdleChannels( *this );
		spawnArgs.Delete("reprisal_imp_rise_away");
		// Use a normal sight clip. Its own sound frame is the only cue.
		// Keep a crowd from roaring in unison after a domino knockdown.
		if ( !idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_imp") &&
		     CanTakeLimbWound() && !cinematic && gameLocal.world && gameLocal.InPlayerPVS(this) &&
		     now >= spawnArgs.GetInt("reprisal_imp_next_roar") &&
		     now >= gameLocal.world->spawnArgs.GetInt("reprisal_imp_roar_gap") &&
		     gameLocal.random.RandomInt(3)==0 ) {
			const char *roar = "sight1";
			if ( !animator.GetAnim(roar) ) roar="sight2";
			const int index=animator.GetAnim(roar);
			if ( index && StartCombatReaction(roar,animator.AnimLength(index)+65) ) {
				animator.CurrentAnim(ANIMCHANNEL_ALL)->AllowFrameCommands(true);
				spawnArgs.SetBool("reprisal_imp_roar",true);
				spawnArgs.SetInt("reprisal_imp_next_roar",now+12000);
				gameLocal.world->spawnArgs.SetInt("reprisal_imp_roar_gap",now+2250);
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Imp recovery roar %s %s\n",GetName(),roar);
			}
		}
	}
}

void idAI::CancelTrample() {
	spawnArgs.Delete("rp_feign_hp");
	spawnArgs.Delete("reprisal_imp_rise_away");
	if ( af.IsActive() ) {
		const idVec3 point = af.GetPhysics()->GetOrigin();
		af.Stop();
		SetPhysics( &physicsObj );
		physicsObj.SetOrigin( point );
		physicsObj.EnableClip();
	}
	animator.ClearAFPose();
	spawnArgs.Delete( "reprisal_trample_down" );
	spawnArgs.Delete( "reprisal_trample_rise" );
	spawnArgs.Delete( "reprisal_rise_begin" );
	spawnArgs.Delete( "reprisal_rise_anchor" );
	spawnArgs.Delete( "reprisal_rise_clip" );
	spawnArgs.Delete( "reprisal_rise_left" );
	spawnArgs.Delete( "reprisal_rise_right" );
	spawnArgs.Delete("reprisal_rise_foot_l");
	spawnArgs.Delete("reprisal_rise_foot_r");
	spawnArgs.Delete("reprisal_rise_ankle_l");
	spawnArgs.Delete("reprisal_rise_ankle_r");
	spawnArgs.Delete("reprisal_rise_right_first");
	spawnArgs.Delete("reprisal_possession_rise");
}
