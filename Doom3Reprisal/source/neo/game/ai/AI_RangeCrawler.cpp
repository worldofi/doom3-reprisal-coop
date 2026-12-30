// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "idlib/geometry/JointTransform.h"
#include "ai/AI.h"
#include "Player.h"
#include "WorldSpawn.h"
#include "Misc.h"
#include "gamesys/SysCvar.h"
#include "CoopScenery.h"

namespace {
enum crawlStage_t { STANDING, FALLING, PURSUING, SWIPING, RECOVERING };
const char *const stageKey = "reprisal_crawl_stage";
const int landingMS = 710;
}

bool idAI::CanCrawl() const {
	return !idStr::Icmp( spawnArgs.GetString("scriptobject"), "monster_zombie" ) &&
	       !spawnArgs.GetInt( stageKey ) && animator.GetAnim( "range_fall_left" ) && animator.GetAnim( "range_fall_right" ) &&
	       animator.GetAnim( "range_pull" ) && animator.GetAnim( "range_swipe" ) && animator.GetAnim( "range_rest" );
}

bool idAI::CanBeStomped() const {
	return health > 0 && fl.takedamage && !IsHidden() && !IsActiveAF() &&
		spawnArgs.GetInt(stageKey) >= PURSUING && spawnArgs.GetBool("reprisal_crawl_grounded") &&
		!idStr::Icmp( spawnArgs.GetString("scriptobject"), "monster_zombie" ) && animator.GetAnim("range_rest");
}

bool idAI::CrawlSwipeActive() const {
	const int stage = spawnArgs.GetInt(stageKey);
	return stage == SWIPING || (stage == RECOVERING && spawnArgs.GetBool("reprisal_crawl_contact"));
}

void idAI::BraceForStomp( int duration ) {
	// Blend out the reaching hand. The existing recovery state times out even
	// if the player is interrupted, killed, or displaced before contact.
	spawnArgs.SetInt( stageKey, RECOVERING );
	spawnArgs.SetInt( "reprisal_crawl_ready", gameLocal.time + duration );
	spawnArgs.Delete( "reprisal_crawl_parried" );
	animator.CycleAnim( ANIMCHANNEL_ALL, animator.GetAnim("range_rest"), gameLocal.time, 114 );
}

void idAI::BeginCrawl( bool left ) {
	if ( health <= 0 || spawnArgs.GetInt( stageKey ) != STANDING ) return;
	BeginWoundedMelee();
	RemoveAttachments();
	animator.PlayAnim( ANIMCHANNEL_ALL, animator.GetAnim( left ? "range_fall_left" : "range_fall_right" ), gameLocal.time, 130 );
	spawnArgs.SetInt( stageKey, FALLING );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Crawl %s fall %s, hp %d\n", GetName(), left ? "left" : "right", health );
}

// A flinch can meet a solid wall only on the far side of the impact.
// Probe once as the accumulated hit crosses the threshold, never per frame.
static void FindWoundSupport( idAI &actor, const idVec3 &incoming, const idMat3 &basis, bool freeLeft, bool freeRight ) {
	idPhysics *body = actor.GetPhysics();
	const idVec3 up = basis[2];
	idVec3 push = incoming - up*(incoming*up);
	if ( push.Normalize() < .55f ) return;
	const float height = idMath::ClampFloat(34.0f,50.0f,body->GetBounds()[1].z*.66f);
	const idVec3 start = body->GetOrigin() + up*height;
	trace_t wall;
	gameLocal.clip.TracePoint(wall,start,start+push*34.0f,CONTENTS_SOLID,&actor);
	if ( wall.fraction >= 1.0f || wall.fraction < .36f || wall.c.normal*push > -.74f ||
	     idMath::Fabs(wall.c.normal*up) > .27f ) return;
	const idEntity *other = gameLocal.entities[wall.c.entityNum];
	if ( other != gameLocal.world && (!other || !other->IsType(idStaticEntity::Type) || other->GetBindMaster()) ) return;
	if ( wall.c.material && (wall.c.material->GetSurfaceType()==SURFTYPE_GLASS ||
	     wall.c.material->GetSurfaceFlags() & SURF_NOIMPACT) ) return;

	idDict &args = actor.spawnArgs;
	const float lateral = -wall.c.normal*basis[1];
	const int hand = lateral > .62f && freeLeft ? 1 : lateral < -.62f && freeRight ? -1 : 0;
	if ( !hand && (wall.endpos-start).LengthSqr()>Square(26.0f) ) return;
	args.SetVector("reprisal_hit_plane",wall.c.normal);
	args.SetVector("reprisal_hit_anchor",wall.endpos+wall.c.normal*2.0f);
	args.SetInt("reprisal_hit_hand",hand);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Wound support %s hand %d at %s\n",actor.GetName(),hand,wall.endpos.ToString(1));
}

void idAI::BeginWoundGuard( int side ) {
	if ( spawnArgs.FindKey("reprisal_wound_side") || !CanTakeLimbWound() || cinematic ||
	     spawnArgs.GetBool("boss") || spawnArgs.GetBool("big_monster") || spawnArgs.FindKey("reprisal_boss_label") ||
	     spawnArgs.GetInt("reprisal_crawl_stage") || spawnArgs.GetBool("reprisal_range_disarmed") ||
	     animator.GetJointHandle("waist")==INVALID_JOINT || animator.GetJointHandle("chest")==INVALID_JOINT ) return;
	const bool zombie=!idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_zombie");
	// A persistent weak side, separate from the one-shot flinch. Do not
	// refresh the trail budget when pellets hit an already wounded actor.
	const int full=spawnArgs.GetInt("health");
	const bool impBody=!idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_imp");
	const bool guardBody=!idStr::Icmpn(GetEntityDefName(),"monster_zsec_",13);
	if ( (zombie || impBody || guardBody) && full>0 && health*100<=full*40 ) {
		const int now=gameLocal.time;
		spawnArgs.SetInt("reprisal_wound_side",side);
		spawnArgs.SetInt("reprisal_wound_at",now);
		spawnArgs.SetBool("reprisal_wound_guard",guardBody);
		spawnArgs.SetVector("reprisal_wound_pos",physicsObj.GetOrigin());
		if ( !spawnArgs.FindKey("reprisal_injury_limp") ) spawnArgs.SetInt("reprisal_injury_limp",side);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Wounded %s side %d hp %d/%d\n",GetName(),side,health,full);
	}
}

// Snapshot the impulse in character space. Group the pellets of one shot and
// let each recoil recover before a sustained burst can start another one.
// This layer does not own the animation channels or restart enemy scripts.
void idAI::RecordWound( const idVec3 &dir, int damage, jointHandle_t joint, int part, const idVec3 &point ) {
	if ( damage <= 0 || !CanTakeLimbWound() || cinematic || spawnArgs.GetInt("reprisal_crawl_stage") ||
	     spawnArgs.GetInt("reprisal_trample_down") || spawnArgs.GetBool("reprisal_range_disarmed") ||
	     spawnArgs.GetBool("boss") || !idStr::Icmpn(GetEntityDefName(),"monster_boss_",13) ||
	     spawnArgs.FindKey("reprisal_boss_label") || spawnArgs.GetBool("reprisal_portal_baron") ) return;
	// Accumulate pellet energy without interrupting an attack script, melee
	// event, foot plant or the trajectory of a rocket already being aimed.
	const char *kind=GetEntityDefName();
	const bool knight=!idStr::Icmp(kind,"monster_demon_hellknight");
	const bool mancu=!idStr::Icmp(kind,"monster_demon_mancubus");
	const bool gunner=!idStr::Icmpn(kind,"monster_zombie_commando",23);
	if ( knight || mancu || gunner || !idStr::Icmp(kind,"monster_demon_revenant") ) {
		const int now=gameLocal.time;
		if ( now<spawnArgs.GetInt("rp_brace_next") || AttackInterrupted() || kickImpactUntil ||
		     !physicsObj.OnGround() || spawnArgs.FindKey("reprisal_daze_kind") ||
		     spawnArgs.FindKey("reprisal_trauma_pose") || spawnArgs.FindKey("reprisal_rise_begin") ) return;
		const int since=now-spawnArgs.GetInt("rp_burst_time","-1000");
		const bool group=since>=0 && since<90;
		const int energy=damage+(group?spawnArgs.GetInt("rp_burst_loss"):0);
		if ( !group ) spawnArgs.SetInt("rp_burst_time",now);
		spawnArgs.SetInt("rp_burst_loss",energy);
		if ( energy<(knight || mancu?58:42) ) return;
		const idMat3 local=(viewAxis*physicsObj.GetGravityAxis()).Transpose();
		idVec3 push=dir*local;
		if ( push.Normalize()<.01f ) return;
		const idVec3 spot=(point-physicsObj.GetOrigin())*local;
		const float height=spot.z/Max(1.f,physicsObj.GetBounds()[1].z);
		const float load=idMath::ClampFloat(.45f,1.18f,height+.25f);
		spawnArgs.SetInt("rp_brace_next",now+890);
		spawnArgs.SetInt("rp_brace_at",now);
		spawnArgs.SetInt("reprisal_injury_span",494);
		spawnArgs.SetInt("reprisal_injury_start",now);
		spawnArgs.SetInt("reprisal_injury_damage",energy);
		spawnArgs.SetVector("reprisal_injury_turn",idVec3(push.x*load,push.y*load,idMath::ClampFloat(-1,1,spot.y*.063f)));
		animator.ForceUpdate();
		return;
	}
	if ( spawnArgs.GetBool("big_monster") ) return;
	const bool zombie = !idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_zombie");
	if ( animator.GetJointHandle("waist")==INVALID_JOINT || animator.GetJointHandle("chest")==INVALID_JOINT ) return;
	const int now=gameLocal.time;
	const idMat3 local = (viewAxis * physicsObj.GetGravityAxis()).Transpose();
	const idVec3 spot = (point-physicsObj.GetOrigin())*local;
	const char *zone = GetDamageGroup(joint);
	const bool leg = part==8 || part==16 || part==(1<<18) || part==(1<<19) ||
		!idStr::Icmp(zone,"legs") || (joint==INVALID_JOINT && spot.z < .46f*physicsObj.GetBounds()[1].z);
	if ( health*100<=spawnArgs.GetInt("health")*40 ) BeginWoundGuard(spot.y>=0 ? 1 : -1);
	if ( leg && (zombie || !idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_imp")) ) {
		if ( !zombie ) spawnArgs.SetBool("reprisal_bad_leg",true);
		const char first = joint>=0 && joint<animator.NumJoints() ? animator.GetJointName(joint)[0] : 0;
		const int side = (part==8 || part==(1<<18)) ? 1 : (part==16 || part==(1<<19)) ? -1 :
		                 (first=='L' || first=='l') ? 1 : (first=='R' || first=='r') ? -1 : spot.y>=0 ? 1 : -1;
		spawnArgs.SetInt("reprisal_injury_limp",side);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Limp %s side %d hp=%d\n",GetName(),side,health);
	}
	if ( AttackInterrupted() || kickImpactUntil ) return;
	const int age = now-spawnArgs.GetInt("reprisal_injury_start","-1000");
	if ( age > 50 && age < spawnArgs.GetInt("reprisal_injury_span","320") ) return;
	const bool burst = age>=0 && age<=50;
	const int amount = damage + (burst ? spawnArgs.GetInt("reprisal_injury_damage") : 0);
	if ( !burst ) {
		const idVec3 incoming = dir * local;
		const float off = idMath::ClampFloat(-1,1,spot.y*.12f);
		const float high = !idStr::Icmp(zone,"head") ? 1.28f : leg ? .60f : 1.0f;
		spawnArgs.SetVector("reprisal_injury_turn",idVec3(incoming.x*high, incoming.y*high, off));
		spawnArgs.SetInt("reprisal_injury_start",now);
		const bool imp = !idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_imp");
		const burnPose_t hands = SelectBurnPose();
		const bool layered = imp || hands==BURN_GUARD || (zombie && hands!=BURN_NONE);
		spawnArgs.SetInt("reprisal_injury_span",layered ? (imp ? 390 : 448) : 320);
		spawnArgs.Delete("reprisal_hit_plane");
		if ( layered ) {
			// Share the free-hand selection with the fire reaction. A guard
			// keeps both hands on the weapon, even when a shoulder is hit.
			const bool left = part==2 || part==(1<<16) || !idStr::Icmp(zone,"left_arm");
			const bool right = part==4 || part==(1<<17) || !idStr::Icmp(zone,"right_arm");
			const bool head = part==1 || !idStr::Icmp(zone,"head");
			const bool gut = !left && !right && !head && !leg && spot.z < .55f*physicsObj.GetBounds()[1].z;
			spawnArgs.SetInt("reprisal_hit_arm",left ? 1 : right ? -1 : 0);
			spawnArgs.SetBool("reprisal_hit_head",head);
			spawnArgs.SetBool("reprisal_hit_fold",gut);
			spawnArgs.SetBool("reprisal_hit_guard",hands==BURN_GUARD);
		}
	}
	const int threshold=13;
	if ( amount>=threshold && amount-damage<threshold && spawnArgs.GetInt("reprisal_injury_span")>320 &&
	     !leg && physicsObj.OnGround() && gameLocal.InPlayerPVS(this) ) {
		const burnPose_t hands=SelectBurnPose();
		const int lost=spawnArgs.GetInt("remake_sever_mask");
		const bool clear = !attack.Length() && !spawnArgs.FindKey("reprisal_dragon_walk");
		FindWoundSupport(*this,dir,local.Transpose(),
			clear && (hands==BURN_LEFT || hands==BURN_BOTH) && !(lost & (2|(1<<16))),
			clear && (hands==BURN_RIGHT || hands==BURN_BOTH) && !(lost & (4|(1<<17))));
	}
	spawnArgs.SetInt("reprisal_injury_damage",amount);
	animator.ForceUpdate();
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Stagger %s damage=%d local=%s\n",GetName(),amount,spawnArgs.GetString("reprisal_injury_turn"));
}

// Only active wounded actors pay for this layer. Keep the attack script
// and locomotion in control. A guard frees his support hand between bursts.
void idAI::UpdateWoundGuard() {
	const int now=gameLocal.time;
	const bool guard=spawnArgs.GetBool("reprisal_wound_guard");
	const bool free=CanTakeLimbWound() && physicsObj.OnGround() && !cinematic && !AttackInterrupted() &&
		!kickImpactUntil && !spawnArgs.FindKey("reprisal_hook_tug") && !spawnArgs.FindKey("reprisal_seat_start") &&
		!spawnArgs.FindKey("reprisal_daze_kind") && !spawnArgs.GetInt("reprisal_crawl_stage") &&
		!spawnArgs.GetBool("reprisal_range_disarmed") && !spawnArgs.GetInt("reprisal_trample_down") &&
		!spawnArgs.FindKey("reprisal_pair_move") && !spawnArgs.FindKey("reprisal_reel_pose") &&
		health*100<=spawnArgs.GetInt("health")*40;
	const idAnimBlend *torso=animator.CurrentAnim(ANIMCHANNEL_TORSO);
	if ( !torso->AnimNum() ) torso=animator.CurrentAnim(ANIMCHANNEL_ALL);
	const char *clip=torso->AnimNum() ? torso->AnimName() : "";
	const bool walking=idStr::FindText(clip,"walk",false)>=0 || idStr::FindText(clip,"run",false)>=0;
	const bool hold=free && !attack.Length() && (walking || idStr::FindText(clip,"idle",false)>=0) &&
		idStr::FindText(clip,"attack",false)<0 && idStr::FindText(clip,"reload",false)<0 &&
		idStr::FindText(clip,"aim",false)<0 &&
		now>spawnArgs.GetInt("reprisal_injury_start","-1000")+315 &&
		(!guard || idStr::FindText(GetEntityDefName(),"shield",false)<0);
	const float was=spawnArgs.GetFloat("reprisal_wound_weight");
	const float grip=idMath::ClampFloat(0,1,was+(hold ? 1.f/290.f : -1.f/110.f)*gameLocal.msec);
	if ( was!=grip ) {
		spawnArgs.SetFloat("reprisal_wound_weight",grip);
		animator.ForceUpdate();
	}
	if ( !free || !gameLocal.world || !g_decals.GetBool() || !g_bloodEffects.GetBool() ||
	     now<spawnArgs.GetInt("reprisal_wound_next") ) return;
	const int count=spawnArgs.GetInt("reprisal_wound_drops");
	if ( count>=26 || now-spawnArgs.GetInt("reprisal_wound_at")>41000 ) return;
	const idVec3 here=physicsObj.GetOrigin();
	idVec3 traveled=here-spawnArgs.GetVector("reprisal_wound_pos");
	spawnArgs.SetInt("reprisal_wound_next",now+94);
	if ( traveled.LengthSqr()<Square(22.f) ) return;
	const float dist=traveled.Normalize();
	if ( dist>190.f ) { spawnArgs.SetVector("reprisal_wound_pos",here); return; }
	spawnArgs.SetInt("reprisal_wound_next",now+(dist>39?238:382)+(entityNumber*37+count*113)%119);
	spawnArgs.SetVector("reprisal_wound_pos",here);
	if ( !gameLocal.InPlayerPVS(this) ) return;
	const float side=spawnArgs.GetInt("reprisal_wound_side");
	const idVec3 down=physicsObj.GetGravityNormal();
	const idVec3 spot=here-down*27.f+(viewAxis[1]*physicsObj.GetGravityAxis())*(side*(count%2 ? 8.f : 4.f));
	gameLocal.world->DropBlood(spot,traveled*(-22.f-count%3*9.f),down,entityNumber*37+count);
	spawnArgs.SetInt("reprisal_wound_drops",count+1);
}

// Slow only the weight-bearing half of the wounded leg's stride. Keep the
// normal locomotion clip, pathing, turning and external impulses in charge.
void idAI::UpdateLimp( idVec3 &delta ) {
	if ( AttackInterrupted() || !CanTakeLimbWound() || cinematic || kickImpactUntil ||
	     !physicsObj.OnGround() || delta.LengthSqr()<.001f || attack.Length() || spawnArgs.GetInt(stageKey) ) return;
	const idAnimBlend *legs=animator.CurrentAnim(ANIMCHANNEL_LEGS);
	if ( !legs->AnimNum() ) legs=animator.CurrentAnim(ANIMCHANNEL_ALL);
	if ( !legs->AnimNum() || legs->Length()<=0 ) return;
	const char *clip = legs->AnimName();
	if ( idStr::FindText(clip,"walk",false)<0 && idStr::FindText(clip,"run",false)<0 ) return;
	const int now=gameLocal.time;
	const int side=spawnArgs.GetInt("reprisal_injury_limp");
	const float cycle=float(legs->AnimTime(now))/legs->Length();
	const float load=.5f+.5f*side*idMath::Sin(cycle*idMath::TWO_PI);
	const bool severe=health*100<=spawnArgs.GetInt("health","80")*40;
	const bool demon=spawnArgs.GetBool("reprisal_bad_leg");
	delta *= demon ? .91f-(severe?.55f:.43f)*load : .96f-(severe ? .53f : .32f)*load;
	// Cache the stride origin and period. The renderer samples this continuously,
	// even on frames between two simulation ticks.
	if ( now >= spawnArgs.GetInt("reprisal_injury_step","-500")+70 ) {
		spawnArgs.SetInt("reprisal_injury_step",now);
		spawnArgs.SetFloat("reprisal_injury_cycle",cycle);
		spawnArgs.SetFloat("reprisal_injury_rate",legs->GetPlaybackRate()/legs->Length());
	}
	if ( spawnArgs.GetBool("reprisal_wound_guard") || !severe || now < spawnArgs.GetInt("reprisal_injury_probe") || !gameLocal.InPlayerPVS(this) ) return;
	spawnArgs.SetInt("reprisal_injury_probe",now+180+entityNumber%41);
	if ( now < spawnArgs.GetInt("reprisal_injury_hold") ) return;
	const int missing=spawnArgs.GetInt("remake_sever_mask");
	const idMat3 basis=viewAxis*physicsObj.GetGravityAxis();
	const idVec3 origin=physicsObj.GetOrigin()+basis[2]*49.0f+basis[0]*9.0f;
	for ( int i=0; i<2; ++i ) {
		const int support=i ? side : -side;
		if ( missing & (support<0 ? (4 | (1<<17)) : (2 | (1<<16))) ) continue;
		const idVec3 reach=basis[1]*float(support);
		trace_t tr;
		gameLocal.clip.TracePoint(tr,origin,origin+reach*27.0f,CONTENTS_SOLID,this);
		if ( tr.fraction>=1 || tr.fraction<.4f || tr.c.normal*reach>-.78f ) continue;
		const idEntity *wall = gameLocal.entities[tr.c.entityNum];
		if ( wall!=gameLocal.world && (!wall || !wall->IsType(idStaticEntity::Type)) ) continue;
		spawnArgs.SetInt("reprisal_injury_hold",now+465);
		spawnArgs.SetInt("reprisal_injury_hand",support);
		spawnArgs.SetVector("reprisal_injury_anchor",tr.endpos+tr.c.normal*1.6f);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Limp brace %s hand %d at %s\n",GetName(),support,tr.endpos.ToString(1));
		break;
	}
}

void idAI::UpdateWoundedHands() {
	const int now = gameLocal.time;
	if ( now < spawnArgs.GetInt("reprisal_palm_next") ) return;
	const int count = spawnArgs.GetInt("reprisal_palm_count");
	if ( now >= spawnArgs.GetInt("reprisal_palm_until") || count >= 4 ) {
		spawnArgs.Delete( "reprisal_palm_until" );
		return;
	}
	// Only probe recently wounded walkers, staggered across frames.
	spawnArgs.SetInt( "reprisal_palm_next", now + 174 + (entityNumber % 7) * 11 );
	if ( gameLocal.isMultiplayer || gameLocal.inCinematic || !g_decals.GetBool() || !g_bloodEffects.GetBool() ||
	     fl.hidden || !fl.takedamage || !gameLocal.world || af.IsActive() || spawnArgs.GetInt(stageKey) != STANDING ) return;
	const idVec3 origin = physicsObj.GetOrigin();
	if ( count && (origin - spawnArgs.GetVector("reprisal_palm_last")).LengthSqr() < Square( 32.0f ) ) return;
	const idVec3 up = -physicsObj.GetGravityNormal();
	const int missing = spawnArgs.GetInt( "remake_sever_mask" );
	for ( int i = 0; i < 2; ++i ) {
		const bool right = (i ^ count ^ entityNumber) & 1;
		if ( missing & (right ? (4 | (1 << 17)) : (2 | (1 << 16))) ) continue;
		idVec3 wrist, knuckle;
		idMat3 jointAxis;
		const jointHandle_t hand = animator.GetJointHandle( right ? "Rhand" : "Lhand" );
		if ( hand == INVALID_JOINT || !GetJointWorldTransform( hand, now, wrist, jointAxis ) ) continue;
		const jointHandle_t index = animator.GetJointHandle( right ? "Rindex1" : "Lindex1" );
		idVec3 palm = wrist;
		if ( index != INVALID_JOINT && GetJointWorldTransform( index, now, knuckle, jointAxis ) ) palm += (knuckle - wrist) * 0.65f;
		const char *key = right ? "reprisal_palm_right" : "reprisal_palm_left";
		idVec3 previous;
		const bool sampled = spawnArgs.GetVector( key, "0 0 0", previous );
		spawnArgs.SetVector( key, palm );
		idVec3 motion = sampled ? palm - previous : vec3_zero;
		// After a pause or teleport there is no continuous stroke to smear.
		if ( motion.LengthSqr() > Square( 32.0f ) ) motion.Zero();
		const idVec3 side = right ? -viewAxis[1] : viewAxis[1];
		idVec3 reach = palm - origin;
		reach -= up * (up * reach);
		if ( reach.Normalize() < 3.0f ) reach = side;
		const int seed = now ^ (entityNumber << 8) ^ i;
		if ( !gameLocal.world->LeaveWallPalm( palm, reach, up, motion, right, seed ) &&
		     (side * reach > 0.87f || !gameLocal.world->LeaveWallPalm( palm, side, up, motion, right, seed )) ) continue;
		spawnArgs.SetInt( "reprisal_palm_count", count + 1 );
		spawnArgs.SetVector( "reprisal_palm_last", origin );
		spawnArgs.SetInt( "reprisal_palm_next", now + 1150 );
		break;
	}
}

void idAI::LeaveCrawlTrail( const idVec3 &previous, const idAnimBlend &stroke ) {
	if ( !physicsObj.OnGround() || !g_decals.GetBool() || !g_bloodEffects.GetBool() || !gameLocal.world ) return;
	const idVec3 gravity = physicsObj.GetGravityNormal();
	idVec3 travel = physicsObj.GetOrigin() - previous;
	travel -= gravity * ( travel * gravity );
	const float distance = travel.Normalize();
	const int count = spawnArgs.GetInt( "reprisal_trail_strokes" );
	if ( distance < .01f || distance > 12 || count >= 64 ) return;
	const int halfStroke = 2 * ( gameLocal.time - stroke.GetStartTime() ) / Max( 1, animator.AnimLength(stroke.AnimNum()) );
	const float carried = spawnArgs.GetFloat( "reprisal_trail_distance" ) + distance;
	if ( carried < 12 || halfStroke == spawnArgs.GetInt( "reprisal_trail_stroke", "-1" ) ) {
		spawnArgs.SetFloat( "reprisal_trail_distance", Min( carried, 16.0f ) );
		return;
	}
	spawnArgs.SetFloat( "reprisal_trail_distance", 0 );
	spawnArgs.SetInt( "reprisal_trail_stroke", halfStroke );
	spawnArgs.SetInt( "reprisal_trail_strokes", count+1 );
	const int mask = spawnArgs.GetInt( "remake_sever_mask" );
	const char *cut = (mask & 8) ? "Lupleg" : (mask & 16) ? "Rupleg" : (mask & (1<<18)) ? "Lloleg" : "Rloleg";
	idVec3 outlet; idMat3 axis;
	if ( GetJointWorldTransform( animator.GetJointHandle( cut ), gameLocal.time, outlet, axis ) )
		gameLocal.world->CrawlMark( outlet, gravity, travel, false, false );
	if ( count % 3 == 1 ) {
		const bool right = (halfStroke & 1) != 0;
		idVec3 palm;
		if ( GetJointWorldTransform( animator.GetJointHandle( right ? "Rhand" : "Lhand" ), gameLocal.time, palm, axis ) )
			gameLocal.world->CrawlMark( palm, gravity, viewAxis[0], true, right );
	}
}

void idAI::UpdateCrawl() {
	const int now = gameLocal.time;
	const int stage = spawnArgs.GetInt( stageKey );
	const idAnimBlend *current = animator.CurrentAnim( ANIMCHANNEL_ALL );
	idVec3 delta = vec3_origin;

	if ( stage == RECOVERING ) {
		// Slot four was the end of the range demo. Resume pursuit in those saves too.
		if ( now >= spawnArgs.GetInt( "reprisal_crawl_ready" ) ) {
			spawnArgs.SetInt( stageKey, PURSUING );
			spawnArgs.Delete( "reprisal_crawl_ready" );
		}
	} else if ( stage == FALLING ) {
		if ( now - current->GetStartTime() >= landingMS && !spawnArgs.GetBool( "reprisal_crawl_grounded" ) ) {
			// Resize the existing linked hull in place so its mask and world transform survive.
			idClipModel *hull = physicsObj.GetClipModel();
			idBounds prone = hull->GetBounds();
			spawnArgs.SetFloat( "reprisal_crawl_height", prone[1].z );
			spawnArgs.SetFloat( "reprisal_crawl_eye", EyeHeight() );
			spawnArgs.SetFloat( "reprisal_crawl_step", physicsObj.GetMaxStepHeight() );
			prone[1].z = prone[0].z + 24.0f;
			hull->LoadModel( idTraceModel( prone ) );
			hull->Link( gameLocal.clip );
			physicsObj.SetMaxStepHeight( 6.0f );
			SetEyeHeight( 15.0f );
			spawnArgs.SetBool( "reprisal_crawl_grounded", true );
			StartSound( "snd_thud", SND_CHANNEL_BODY, 0, CoopScenery::Host(), NULL );
		}
		if ( now >= current->GetEndTime() ) {
			spawnArgs.SetInt( stageKey, PURSUING );
			animator.CycleAnim( ANIMCHANNEL_ALL, animator.GetAnim( "range_rest" ), now, 65 );
		}
	} else if ( stage == PURSUING ) {
		idPlayer *target = NearestMarine( *this );
		if ( target && CoopScenery::Host() && enemy.GetEntity() != target ) SetEnemy( target );
		bool pulling = false;
		if ( target && target->health > 0 && !target->IsHidden() && !target->fl.notarget ) {
			const idVec3 org = physicsObj.GetOrigin();
			const idVec3 dest = target->GetPhysics()->GetOrigin();
			idVec3 forward = dest - org;
			forward.z = 0;
			const float distance = forward.Normalize();
			const idVec3 atHandHeight( 0, 0, 12 );
			trace_t sight;
			gameLocal.clip.TracePoint( sight, org + atHandHeight, dest + atHandHeight, MASK_SHOT_BOUNDINGBOX, this );
			const bool clear = sight.fraction == 1.0f || sight.c.entityNum == target->entityNumber;
			idVec3 waypoint = dest;
			bool route = clear;
			if ( !clear && aas ) {
				aasPath_t path;
				const int fromArea = PointReachableAreaNum( org ), toArea = PointReachableAreaNum( dest );
				if ( fromArea && toArea && PathToGoal( path, fromArea, org, toArea, dest ) ) {
					waypoint = path.moveGoal;
					route = true;
				}
			}
			if ( route ) {
				const idMat3 oldAxis = viewAxis;
				const bool inReach = clear && distance <= 54.0f && idMath::Fabs( dest.z - org.z ) < 22.0f;
				if ( !inReach ) {
					idVec3 adjusted;
					CheckObstacleAvoidance( waypoint, adjusted );
					waypoint = adjusted;
				}
				TurnToward( waypoint );
				Turn();
				if ( inReach && viewAxis[0] * forward > .91f ) {
					StopMove( MOVE_STATUS_DONE );
					spawnArgs.SetInt( stageKey, SWIPING );
					spawnArgs.Delete( "reprisal_crawl_contact" );
					animator.PlayAnim( ANIMCHANNEL_ALL, animator.GetAnim( "range_swipe" ), now, 100 );
					StartSound( "snd_melee_attack_1", SND_CHANNEL_VOICE, 0, CoopScenery::Host(), NULL );
				} else if ( !inReach ) {
					idVec3 step = waypoint - org;
					step.z = 0;
					pulling = step.Normalize() > 2.0f && viewAxis[0] * step > .55f;
					if ( pulling ) GetMoveDelta( oldAxis, viewAxis, delta );
				}
			}
		}
		if ( spawnArgs.GetInt( stageKey ) == PURSUING ) {
			const int next = animator.GetAnim( pulling ? "range_pull" : "range_rest" );
			if ( current->AnimNum() != next ) animator.CycleAnim( ANIMCHANNEL_ALL, next, now, 120 );
		}
	} else if ( stage == SWIPING ) {
		const int elapsed = now - current->GetStartTime();
		// The hand crosses the player's shins during the forward stroke. Test the live
		// pose throughout that short window so a sidestep or intervening solid can win.
		if ( elapsed >= 335 && elapsed <= 545 && !spawnArgs.GetBool( "reprisal_crawl_contact" ) ) {
			idPlayer *target = NearestMarine( *this );
			idVec3 shoulder, claw; idMat3 axis;
			if ( target && target->health > 0 && !target->IsHidden() && !target->fl.notarget &&
			     GetJointWorldTransform( animator.GetJointHandle( "Luparm" ), now, shoulder, axis ) &&
			     GetJointWorldTransform( animator.GetJointHandle( "Lindex2" ), now, claw, axis ) ) {
				trace_t hit;
				const idBounds fingers( idVec3(-3,-3,-3), idVec3(3,3,3) );
				gameLocal.clip.TraceBounds( hit, shoulder, claw, fingers, MASK_SHOT_BOUNDINGBOX, this );
				if ( hit.fraction < 1.0f && hit.c.entityNum == target->entityNumber ) {
					spawnArgs.SetBool( "reprisal_crawl_contact", true );
					if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Crawl %s swipe at %d\n", GetName(), now );
					const char *damage = "melee_zombie_maint_Left";
					const idDict *melee = gameLocal.FindEntityDefDict( damage, false );
					if ( melee ) ApplyMeleeHit( target, damage, *melee );
				}
			}
		}
		if ( health > 0 && now >= current->GetEndTime() ) {
			spawnArgs.SetInt( stageKey, RECOVERING );
			spawnArgs.SetInt( "reprisal_crawl_ready", now + (spawnArgs.GetBool("reprisal_crawl_parried") ? 1180 : 420) );
			spawnArgs.Delete( "reprisal_crawl_parried" );
			animator.CycleAnim( ANIMCHANNEL_ALL, animator.GetAnim( "range_rest" ), now, 105 );
		}
	}
	// A parried swipe can kill the attacker and switch its physics to a ragdoll.
	if ( health <= 0 ) return;
	if ( bootPushUntil ) AddBootMotion( delta );
	const idVec3 previous = physicsObj.GetOrigin();
	physicsObj.SetDelta( delta );
	physicsObj.ForceDeltaMove( false );
	RunPhysics();
	AI_ONGROUND = physicsObj.OnGround();
	if ( previous != physicsObj.GetOrigin() ) TouchTriggers();
	if ( stage == PURSUING && delta.LengthSqr() > .0001f &&
	     current->AnimNum() == animator.GetAnim( "range_pull" ) ) LeaveCrawlTrail( previous, *current );
}
