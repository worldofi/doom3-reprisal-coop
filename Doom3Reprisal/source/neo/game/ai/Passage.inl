// Route information belongs to one map. Only living campaign guards' vitals
// cross a level boundary. No entity numbers, pointers or test actors travel.
#include "EscortHazards.h"
namespace Escort {
static const char *Name(int role) { return role==1?"reprisal_ryan":"reprisal_holmes"; }
static const char *HP(int role) { return role==1?"rp_ryan_hp":"rp_holmes_hp"; }
static const char *Armor(int role) { return role==1?"rp_ryan_armor":"rp_holmes_armor"; }

static idAI *Companion(int role) {
	idEntity *e=gameLocal.FindEntity(Name(role));
	if(!e || !e->IsType(idAI::Type) || !e->spawnArgs.GetBool("reprisal_ally") ||
	   e->spawnArgs.GetInt("rp_escort")!=role || e->spawnArgs.GetInt("reprisal_test_desk"))return NULL;
	return static_cast<idAI*>(e);
}

// Look to either side behind the marine first. Test the floor, sight line,
// swept doorway and full standing hull before spawning. In an elevator or
// inside a scripted arrival, leave the guard pending until there is room.
static bool Arrival(const idPlayer &player,int role,idVec3 &spot) {
	const idVec3 org=player.GetPhysics()->GetOrigin(),up(0,0,1);
	const idBounds box(idVec3(-20,-20,0),idVec3(20,20,76));
	const idClipModel shape{ idTraceModel(box) };
	const idAI *partner=Companion(3-role);
	const float yaw=player.viewAngles.yaw;
	const int side=role==1?1:-1;
	static const float offsets[]={141,-141,96,-96,180,61,-61,32,-32,0};
	for(int ring=0;ring<2;ring++)for(float offset:offsets) {
		const idVec3 candidate=org+idAngles(0,yaw+side*offset,0).ToForward()*(ring?96.f:62.f);
		trace_t tr;
		if(!gameLocal.clip.TracePoint(tr,candidate+up*21,candidate-up*25,MASK_SOLID,NULL) ||
		   tr.c.normal.z<.86f)continue;
		const idVec3 at=tr.endpos+up*.75f;
		if(partner && partner->health>0 &&
		   box.Translate(at).Expand(5.f).IntersectsBounds(partner->GetPhysics()->GetAbsBounds()))continue;
		const int solids=MASK_MONSTERSOLID|CONTENTS_PLAYERCLIP;
		if(gameLocal.clip.TracePoint(tr,org+up*43,at+up*43,solids&~CONTENTS_BODY,NULL) ||
		   gameLocal.clip.Contents(at,&shape,mat3_identity,solids,NULL) ||
		   gameLocal.clip.TraceBounds(tr,at,at+up,box,solids,NULL))continue;
		// Avoid starting on a ledge with only the centre supported.
		bool safe=true;
		for(int j=0;j<4;j++) {
			const idVec3 corner=at+idVec3((j&1)?12.f:-12.f,(j&2)?12.f:-12.f,2);
			if(!gameLocal.clip.TracePoint(tr,corner,corner-up*11,MASK_SOLID,NULL) || tr.c.normal.z<.7f) {safe=false;break;}
		}
		if(safe) {spot=at;return true;}
	}
	return false;
}

// An elevator can carry a separate floor brush bound to its GUI or cage.
// Resolve that hierarchy instead of relying on a particular level or skin.
static idEntity *LiftRoot(idEntity *ground) {
	for(int depth=0;ground && depth<6;depth++,ground=ground->GetBindMaster()) {
		if(ground->IsType(idElevator::Type) || ground->IsType(idPlat::Type))return ground;
	}
	return NULL;
}
static idEntity *PlayerLift(idPlayer &p) {
	return LiftRoot(static_cast<idPhysics_Player*>(p.GetPlayerPhysics())->GetGroundEntity());
}

// Only skip a stale entry point when the two positions really are linked
// by flat, supported ground. In particular do not cut across a shaft,
// through a closed door or into a gap next to the stairs.
static bool WalkAcross(idAI &guard,const idVec3 &to,bool crouch=false) {
	const idVec3 from=guard.GetPhysics()->GetOrigin();
	const float len=(to-from).Length();
	if(len>324.f || idMath::Fabs(from.z-to.z)>12.f)return false;
	const int mask=MASK_MONSTERSOLID&~CONTENTS_BODY;
	trace_t t;
	// Match the player-sized passage hull, not the guard's square
	// broadphase corners that can overlap the edge of a sliding panel.
	const float r=pm_bboxwidth.GetFloat()*.5f;
	const idBounds box(idVec3(-r,-r,10),idVec3(r,r,crouch?pm_crouchheight.GetFloat():pm_normalheight.GetFloat()));
	const idClipModel shape{ idTraceModel(box,8) };
	if(gameLocal.clip.Translation(t,from,to,&shape,mat3_identity,mask,&guard))return false;
	const int samples=1+int(len/18.f);
	for(int i=1;i<=samples;i++){
		const idVec3 q=from+(to-from)*(float(i)/samples);
		if(!gameLocal.clip.TracePoint(t,q+idVec3(0,0,13),q-idVec3(0,0,15),mask,&guard) || t.c.normal.z<.68f)return false;
	}
	return true;
}

// A bounded, saveable breadcrumb ring across the player's actual crossings.
// w=-1 for steps, 0 on level ground, 1 while ducking, 2+yaw on a ladder, 362+yaw
// when ducking on a ladder. The independent cursors keep the pair in file.
static const int MAX_STEPS=192;
static const char *Key(int seq) {return va("rp_trail_%d",seq%MAX_STEPS);}
static idVec4 Node(const idDict &s,int seq) { return s.GetVec4(Key(seq)); }
static bool Rung(float type) {return type>=2;}
static bool Low(float type) {return type==1 || type>=362;}
static void StopRoute(idDict &s) {
	s.Delete("rp_tread_at");s.Delete("rp_tread_due");s.Delete("rp_tread_pos");
	s.Delete("rp_queue_exit");s.Delete("rp_queue_timeout");s.Delete("rp_descend");s.Delete("rp_stair_walk");
	s.Delete("rp_passage");s.Delete("rp_approach");s.Delete("rp_pass_end");s.Delete("rp_last_special");
	s.Delete("rp_in_shaft");s.Delete("rp_on_ladder");s.Delete("rp_ladder_step");s.Delete("rp_trail_still");
	s.Delete("rp_nav_kind");s.Delete("rp_next_step");s.Delete("rp_path_at");
}

// The crane cable and its far ladder are a side trip into Secret Storage.
// A guard stays on the station side, even when the player drops onto the
// lower platform or saves there. Only resume after a grounded return.
static bool CraneWait(const idPhysics_Player &body, bool waiting) {
	const idVec3 p=body.GetOrigin();
	if(p.x<2340 || p.x>3296 || p.y< -2450 || p.y> -1120 || !Underground())return false;
	// Both flights and the landing between them are the normal route.
	// Keep following them until the player actually leaves the walkway.
	const bool cable=p.x>=2736 && p.x<3072 && p.y< -1190 && p.z>355.f;
	const bool crane=p.x>2850 && p.x<3040 && p.y< -1250;
	const bool offDeck=p.y< -1536 || crane || cable;
	return offDeck || (waiting && (body.OnLadder() || !body.HasGroundContacts() || p.z>281.f));
}

// A fire jet is a trigger, not a solid ceiling. Start crouching before
// reaching it and hold the low pose until the trailing shoulder is clear.
static bool NearJet(const idVec3 &p) {
	const char *key=NULL;
	if(p.x>780 && p.x<1100 && p.y>921 && p.y<1170 && p.z>58 && p.z<230)key="trigger_hurt_2";
	else if(p.x>1940 && p.x<2240 && p.y> -1420 && p.y< -1100 && p.z>0 && p.z<210)key="trigger_hurt_8";
	else if(p.x> -356 && p.x<0 && p.y> -3400 && p.y< -3090 && p.z>470 && p.z<710)key="trigger_hurt_7";
	if(!key || !Underground())return false;
	idEntity *jet=gameLocal.FindEntity(key);
	return jet && FireJet(*jet) && jet->GetPhysics()->GetAbsBounds().Expand(51.f).ContainsPoint(p+idVec3(0,0,45));
}

// The demolished flight in Maintenance Area PD1 has a fixed landing.
// The intact flight, catwalks and every other drop still use normal routing.
// Check the actual landing floor and sweep the whole body along the parabola
// before committing. An occupied far end must leave the guard on this side.
static bool ClearJump(idAI &guard,const idVec3 &dest,float duration,idVec3 &velocity) {
	const idPhysics *body=guard.GetPhysics();
	const idVec3 from=body->GetOrigin();
	const idVec3 gravity=body->GetGravity();
	const int mask=body->GetClipMask();
	trace_t tr;
	if(!gameLocal.clip.TracePoint(tr,dest+idVec3(0,0,9),dest-idVec3(0,0,8),mask&~CONTENTS_BODY,&guard) ||
	   tr.c.normal.z<.85f || idMath::Fabs(tr.endpos.z-dest.z)>3.f)return false;
	const idVec3 goal=tr.endpos+idVec3(0,0,.35f);
	velocity=(goal-from)/duration-gravity*(.5f*duration);
	idVec3 last=from;
	for(int i=1;i<=12;i++) {
		const float t=duration*(i/12.f);
		const idVec3 next=from+velocity*t+gravity*(.5f*t*t);
		if(gameLocal.clip.Translation(tr,last,next,body->GetClipModel(),body->GetAxis(),mask,&guard)) {
			if(g_debugDamage.GetBool())gameLocal.Printf("Escort jump blocked %s sample %d at %s by %d\n",
				guard.GetName(),i,tr.endpos.ToString(1),tr.c.entityNum);
			return false;
		}
		last=next;
	}
	// Physics_Monster advances position before applying the frame's gravity.
	velocity+=gravity*(.0005f*gameLocal.msec);
	return true;
}

#include "MaintenanceLeap.inl"

static void Record(idPlayer &player,const idPhysics_Player &body,int mask) {
	idDict &s=player.spawnArgs;
	const int now=gameLocal.time;
	if(now<s.GetInt("rp_trail_sample"))return;
	s.SetInt("rp_trail_sample",now+42);
	const idVec3 org=body.GetOrigin();
	// On the collapsed flight a side contact with the rail can look
	// like a series of steps. Don't feed mid-air coordinates to walkers.
	if(org.x> -220 && org.x< -56 && org.y> -950 && org.y< -837 && org.z<0 && Underground()) {
		idEntity *wreck=gameLocal.FindEntity("postinvasion_steps");
		if(wreck && !wreck->IsHidden())return;
	}
	const int prev=s.GetInt("rp_trail_n");
	const idVec4 last=prev?Node(s,prev):idVec4(org.x,org.y,org.z,0);
	const bool ladder=body.OnLadder();
	const bool crouch=body.IsCrouching();
	const bool active=s.GetBool("rp_trail_active");
	// Keep the first unsupported steps at a ladder lip. Don't turn an
	// ordinary jump or a teleport into a request to climb through the air.
	if(!ladder && !body.HasGroundContacts() && !active)return;
	float type=0;
	if(ladder)type=(crouch?362:2)+idMath::AngleNormalize360((-body.LadderNormal()).ToYaw());
	else if(crouch) {
		trace_t tr;
		const float extra=Max(1.f,pm_normalheight.GetFloat()-body.GetBounds()[1].z);
		if(active || NearJet(org) || gameLocal.clip.Translation(tr,org,org+idVec3(0,0,extra),body.GetClipModel(),
		   body.GetAxis(),MASK_PLAYERSOLID&~CONTENTS_BODY,&player))type=1;
	}
	const float distance=(last.ToVec3()-org).LengthSqr();
	// Vent exits can lead down a shelf to a second landing. Follow the
	// player's actual landings, not the airborne samples in between.
	const float drop=last.z-org.z;
	const bool landing=active && !ladder && !Rung(last.w) && drop>0.f && drop<200.f &&
		(last.ToVec3()-org).ToVec2().LengthSqr()<Square(100.f);
	const bool reset=prev && distance>Square(105.f) && !landing;
	if(!ladder && !body.HasGroundContacts() && (reset || (landing && drop>4.f)))return;
	if(prev && !reset && last.w==type && distance<Square(type || active?8.f:15.f))return;
	// Keep the corner on the approach to a staircase. In Underground the
	// straight line to the player is on the other side of a handrail and
	// spans several treads, even though each rise is individually walkable.
	// Require grounded travel and successive changes in the same direction.
	if(!type && !reset && prev>s.GetInt("rp_trail_base") && last.w<=0 && body.HasGroundContacts() &&
	   idMath::Fabs(drop)>=3.f && idMath::Fabs(drop)<=pm_stepsize.GetFloat()*2+.5f) {
		const float travel=(last.ToVec3()-org).ToVec2().LengthSqr();
		const idVec4 before=Node(s,prev-1);
		const float rise=before.z-last.z;
		if(travel>=Square(3.f) && travel<=Square(38.f) && before.w<=0 &&
		   rise*drop>0 && idMath::Fabs(rise)>=3.f && idMath::Fabs(rise)<=pm_stepsize.GetFloat()*2+.5f &&
		   (before.ToVec3()-org).ToVec2().LengthSqr()<Square(58.f))type=-1;
	}
	const int seq=prev+1;
	if(!prev || reset)s.SetInt("rp_trail_base",seq);
	s.SetInt("rp_trail_n",seq);
	s.SetVec4(Key(seq),idVec4(org.x,org.y,org.z,type));
	const int runout=ladder?4:14;
	if(type) {
		// A quick turn back on a landing starts another flight even if
		// the previous route has not yet run out of samples.
		const bool turn=type<0 && seq>s.GetInt("rp_trail_exit")-runout+5;
		s.SetInt("rp_trail_exit",seq+runout);
		if(!active || reset || turn) {
			s.SetBool("rp_trail_active",true);
			s.SetInt("rp_trail_door",seq);
		}
	} else if(active && (reset || (seq>=s.GetInt("rp_trail_exit") && body.HasGroundContacts()))) {
		s.Delete("rp_trail_active");
	}
	if(!type)return;
	idAI *one=mask==3?Companion(1):NULL;
	idAI *two=mask==3?Companion(2):NULL;
	int rear=0;
	if(one && two && one->health>0 && two->health>0)
		rear=(one->GetPhysics()->GetOrigin()-org).LengthSqr()<=(two->GetPhysics()->GetOrigin()-org).LengthSqr()?2:1;
	for(int role=1;role<=2;role++)if(mask&role) {
		idAI *guard=Companion(role);
		if(!guard || guard->health<=0 || guard->spawnArgs.GetInt("rp_order") || guard->spawnArgs.FindKey("rp_bleed_until") || guard->spawnArgs.FindKey("rp_vault_lane"))continue;
		idDict &g=guard->spawnArgs;
		if(!g.FindKey("rp_passage") || g.GetInt("rp_passage")<s.GetInt("rp_trail_base")) {
			// A second guard catching up mid-crossing must head for the
			// entrance, even if the player has already rounded a bend.
			const int runIn=type<0?10:4;
			const int entry=Max(seq-MAX_STEPS+runIn+1,s.GetInt("rp_trail_door",va("%d",seq)));
			int cursor=Max(s.GetInt("rp_trail_base"),entry-runIn);
			if(type<0)g.SetBool("rp_stair_walk",true);
			else g.Delete("rp_stair_walk");
			// Start at the nearest part of the run-in on this floor.
			float best=1e10f;
			for(int i=cursor;i<=entry;i++) {
				const idVec3 diff=Node(s,i).ToVec3()-guard->GetPhysics()->GetOrigin();
				if(idMath::Fabs(diff.z)>22.f)continue;
				if(diff.LengthSqr()<best){cursor=i;best=diff.LengthSqr();}
			}
			// An older approach to the same landing may still be in the ring.
			// Only use a single, contiguous walkable run into the first riser.
			if(type<0)for(int j=entry-1;j>cursor;j--) {
				const idVec3 segment=Node(s,j).ToVec3()-Node(s,j-1).ToVec3();
				if(segment.LengthSqr()>Square(45.f) || idMath::Fabs(segment.z)>33.f) {cursor=j;break;}
			}
			g.SetInt("rp_passage",cursor);
			if(role==rear) {
				g.SetInt("rp_queue_exit",entry+(ladder?5:type<0?3:1));
				g.SetInt("rp_queue_timeout",now+(ladder?4700:2850));
			}
			g.Delete("rp_next_step");g.Delete("rp_path_at");
			if(g_debugDamage.GetBool())gameLocal.Printf("Escort passage %s entry %d at %s type %.1f\n",
				guard->GetName(),cursor,org.ToString(1),type);
		}
		g.SetInt("rp_last_special",seq);
		g.SetInt("rp_pass_end",seq+runout);
	}
}
}

void idAI::StoreEscorts(const idPlayer &player,idDict &data) {
	using namespace Escort;
	if(gameLocal.isMultiplayer || player.health<=0 || !gameLocal.world)return;
	int mask=0;
	for(int role=1;role<=2;role++) {
		const idAI *guard=Companion(role);
		const int hp=guard?guard->health:player.spawnArgs.GetInt(HP(role));
		if(hp<=0)continue;
		const int armor=guard?guard->spawnArgs.GetInt("rp_escort_armor"):player.spawnArgs.GetInt(Armor(role));
		data.SetInt(HP(role),Min(hp,ESCORT_HEALTH));
		const char *remaining=role==1?"rp_ryan_rescue_ms":"rp_holmes_rescue_ms";
		if(guard && guard->spawnArgs.FindKey("rp_bleed_until"))data.SetInt(remaining,Max(1,guard->spawnArgs.GetInt("rp_bleed_until")-gameLocal.time));
		else if(!guard && player.spawnArgs.FindKey(remaining))data.SetInt(remaining,player.spawnArgs.GetInt(remaining));
		data.SetInt(Armor(role),idMath::ClampInt(0,EscortArmor(role),armor));
		mask|=role;
	}
	if(mask)data.SetInt("rp_squad",mask);
}

void idAI::UpdateEscorts(idPlayer &player) {
	using namespace Escort;
	const int now=gameLocal.time;
	if(!gameLocal.world || gameLocal.isMultiplayer || player.health<=0 || player.spectating ||
	   player.noclip || player.IsHidden() || gameLocal.inCinematic || player.objectiveSystemOpen)return;
	const idPhysics_Player &body=*static_cast<idPhysics_Player*>(player.GetPlayerPhysics());
	idDict &s=player.spawnArgs;
	int mask=s.GetInt("rp_squad");
	const bool waiting=s.GetBool("rp_crane_wait");
	const bool hold=mask && CraneWait(body,waiting);
	if(hold!=waiting) {
		if(hold) {
			s.SetBool("rp_crane_wait",true);
			// Freeze the safe part of the trail. Clear the last riser if
			// the player left the middle landing for the cable. The flat
			// stretch between the two stair mouths is clear of the return.
			const int n=s.GetInt("rp_trail_n");
			if(n && s.GetBool("rp_trail_active")) {
				const idVec3 lip=Node(s,n).ToVec3();
				if(lip.x>2660 && lip.x<2849 && lip.y< -1460 && lip.y>=-1536 && idMath::Fabs(lip.z-192.f)<9.f) {
					s.SetVec4(Key(n+1),idVec4(lip.x,-1503,192,0));
					s.SetVec4(Key(n+2),idVec4(2752,-1503,192,0));
					s.SetInt("rp_trail_n",n+2);
					for(int role=1;role<=2;role++)if(mask&role) {
						idAI *g=Companion(role);
						if(g && g->spawnArgs.GetBool("rp_stair_walk"))g->spawnArgs.SetInt("rp_pass_end",n+5);
					}
				}
			}
		} else s.Delete("rp_crane_wait");
		if(g_debugDamage.GetBool())gameLocal.Printf("Escort crane %s at %s\n",hold?"wait":"resume",body.GetOrigin().ToString(1));
	}
	if(hold)return;
	if(now>=s.GetInt("rp_squad_at")) {
		s.SetInt("rp_squad_at",now+320);
		for(int role=1;role<=2;role++)if(mask&role) {
			idAI *guard=Companion(role);
			const int hp=s.GetInt(HP(role));
			if(!guard && hp>0) {
				if(now<450 || body.IsCrouching() || body.OnLadder() || !body.HasGroundContacts())continue;
				idVec3 spot;
				if(!Arrival(player,role,spot) || gameLocal.FindEntity(Name(role)))continue;
				guard=SpawnSurvivor(spot,player.viewAngles.yaw,0,role);
				if(!guard)continue;
				guard->health=Min(hp,ESCORT_HEALTH);
				const char *remaining=role==1?"rp_ryan_rescue_ms":"rp_holmes_rescue_ms";
				if(s.GetInt(remaining)>0) {
					guard->spawnArgs.SetInt("rp_bleed_until",now+s.GetInt(remaining));
					guard->spawnArgs.SetInt("rp_help_call",now);s.Delete(remaining);
				}
				guard->spawnArgs.SetInt("rp_escort_armor",idMath::ClampInt(0,EscortArmor(role),s.GetInt(Armor(role))));
				if(g_debugDamage.GetBool())gameLocal.Printf("Escort arrived %s hp=%d armor=%d map=%s at %s\n",
					guard->GetName(),guard->health,guard->spawnArgs.GetInt("rp_escort_armor"),gameLocal.GetMapName(),spot.ToString(1));
			}
			if(hp>0){s.Delete(HP(role));s.Delete(Armor(role));}
			if(!guard || guard->health<=0)mask&=~role;
		}
		if(mask!=s.GetInt("rp_squad"))s.SetInt("rp_squad",mask);
	}
	// A moving platform is not a vertical series of ground footsteps.
	if(mask && !PlayerLift(player))Record(player,body,mask);
}

// Swap the trace model only on a posture change. Never expand before the
// shoulders and head clear the lip. The original shape also survives a save.
bool idAI::EscortShape(bool compact,bool low) {
	idDict &s=spawnArgs;
	const int mode=compact?(low?2:1):0;
	if(mode==s.GetInt("rp_in_shaft"))return true;
	const idVec3 org=physicsObj.GetOrigin();
	idClipModel *clip=physicsObj.GetClipModel();
	if(!s.FindKey("rp_in_shaft")) {
		s.SetVector("rp_hull_mins",physicsObj.GetBounds()[0]);
		s.SetVector("rp_hull_maxs",physicsObj.GetBounds()[1]);
		s.SetInt("rp_hull_mask",physicsObj.GetClipMask());
		const idTraceModel *trm=clip->GetTraceModel();
		s.SetBool("rp_hull_round",trm && trm->type==TRM_CYLINDER);
	}
	const float r=pm_bboxwidth.GetFloat()*.5f;
	const float height=low?pm_crouchheight.GetFloat():pm_normalheight.GetFloat();
	const idBounds box=compact?idBounds(idVec3(-r,-r,0),idVec3(r,r,height)):
		idBounds(s.GetVector("rp_hull_mins"),s.GetVector("rp_hull_maxs"));
	trace_t tr;
	const int mask=compact?MASK_PLAYERSOLID:s.GetInt("rp_hull_mask");
	const idClipModel test{ idTraceModel(box) };
	if(gameLocal.clip.Contents(org,&test,mat3_identity,mask,this) ||
	   gameLocal.clip.TraceBounds(tr,org,org+idVec3(0,0,.1f),box,mask,this))return false;
	const bool round=compact?pm_usecylinder.GetBool():s.GetBool("rp_hull_round");
	clip->LoadModel(round?idTraceModel(box,8):idTraceModel(box));
	physicsObj.SetClipMask(mask);
	physicsObj.LinkClip();
	if(compact)s.SetInt("rp_in_shaft",mode);
	else {
		s.Delete("rp_hull_mins");s.Delete("rp_hull_maxs");s.Delete("rp_hull_mask");
		s.Delete("rp_hull_round");s.Delete("rp_in_shaft");
	}
	return true;
}

bool idAI::CrossBrokenSteps( idPlayer &player ) {
	using namespace Escort;
	idDict &s=spawnArgs;
	const int now=gameLocal.time;
	const idVec3 org=physicsObj.GetOrigin();
	const bool pistol=s.GetInt("rp_escort")==1;
	// In the air, trust the saved monster velocity and normal gravity. Never
	// reposition an actor or restart a jump when loading a mid-flight save.
	if(s.FindKey("rp_gap_air")) {
		if(abs(s.GetInt("rp_gap"))>=2 && s.FindKey("rp_vault_dest")) {
			const idVec3 remain=s.GetVector("rp_vault_dest")-org,v=physicsObj.GetLinearVelocity();
			if(v.z<=0 && remain.ToVec2()*s.GetVector("rp_vault_speed").ToVec2()<=0)
				physicsObj.SetLinearVelocity(idVec3(0,0,v.z));
		}
		physicsObj.SetDelta(vec3_origin);
		RunPhysics();
		if(physicsObj.OnGround()) {
			s.Delete("rp_gap_air");
			s.Delete("rp_vault_dest");s.Delete("rp_vault_speed");
			s.Delete("rp_gap");
			s.SetInt("rp_gap_land",now+180);
			walkIK.EnableAll();
			MarinePose(*this,"rp_land",1.f,NULL,false,pistol);
			StartSoundShader(declManager->FindSound("monster_zombie_security_footstep"),SND_CHANNEL_BODY,0,false,NULL);
			if(g_debugDamage.GetBool())gameLocal.Printf("Escort jump landed %s at %s\n",GetName(),physicsObj.GetOrigin().ToString(1));
		}
		return true;
	}
	if(s.FindKey("rp_gap_land")) {
		if(now<s.GetInt("rp_gap_land")) {
			physicsObj.SetDelta(vec3_origin);
			RunPhysics();
			return true;
		}
		s.Delete("rp_gap_land");
	}
	#include "MaintenanceMove.inl"
	if(org.x< -441 || org.x>16 || org.y< -1450 || org.y> -818 || org.z< -153 || org.z> -55 || !Underground())return false;
	if(player.health<=0 || player.spectating || player.noclip || gameLocal.inCinematic || player.IsHidden())return false;
	const idVec3 lead=player.GetPhysics()->GetOrigin();
	const bool low=org.x> -124 && org.z< -106;
	const bool high=org.x< -142 && org.z> -105 && org.y> -946;
	const bool playerLow=lead.x>=-86 && lead.x<=8 && lead.z< -109 && lead.z> -156 && lead.y> -1450 && lead.y< -839;
	const bool playerHigh=lead.x< -150 && lead.x> -437 && lead.y> -950 && lead.y< -535 && lead.z> -105 && lead.z<20;
	// Line up with the narrow door on the approach. AAS tries to cut the
	// corner through its jamb once the upper route is out of sight.
	const bool queue=low && playerLow && lead.y> -1002 && org.y< -974 && lead.y-org.y>55.f;
	int crossing=s.GetInt("rp_gap");
	if(!crossing && !queue && !(low && playerHigh) && !(high && playerLow))return false;
	idEntity *broken=gameLocal.FindEntity("postinvasion_steps");
	if(!broken || broken->IsHidden() || !broken->GetPhysics()->GetContents())return false;
	if(!crossing && !queue) {
		if(!player.GetPhysics()->HasGroundContacts())return false;
		crossing=low?1:-1;
		s.SetInt("rp_gap",crossing);
		// A save from an old build may be chasing an airborne sample
		// inside the gap. Keep any later, unrelated staircase request.
		if(s.FindKey("rp_passage")) {
			const idVec3 node=Node(player.spawnArgs,s.GetInt("rp_passage")).ToVec3();
			if(node.x> -249 && node.x<10 && node.y> -1140 && node.y< -837) {
				if(EscortShape(false,false)) {walkIK.EnableAll();StopRoute(s);}
			}
		}
		s.Delete("rp_nav_kind");s.Delete("rp_next_step");s.Delete("rp_path_at");
	}
	const bool up=crossing>=0;
	if(crossing && (up?playerLow:playerHigh)) {
		s.Delete("rp_gap");s.Delete("rp_gap_takeoff");s.Delete("rp_gap_check");
		return false;
	}
	const idVec3 launch=up?idVec3(-62,-880,-136):idVec3(-218,-880,-72);
	const idVec3 target=up?idVec3(-218,-880,-72):idVec3(-47,-880,-136);
	idVec3 next=launch;
	if(up && org.y< -897) {
		next=idVec3(-32,queue?-971.f:-880.f,-136);
		if(org.y< -1000 && idMath::Fabs(org.x+32)>4)next.y=org.y;
	}
	idVec3 dir=next-org;dir.z=0;
	const float dist=dir.Normalize();
	const bool ready=!queue && dist<=3.f && physicsObj.OnGround();
	const float yaw=viewAxis[0].ToYaw();
	const float turn=idMath::AngleNormalize180((ready?(up?180.f:0.f):dir.ToYaw())-yaw);
	const float limit=gameLocal.msec*.46f;
	Event_SetAngles(idAngles(0,yaw+idMath::ClampFloat(-limit,limit,turn),0));
	bool move=dist>3.f && idMath::Fabs(turn)<40.f;
	if((lead-org)*dir>0 && (lead-org).ToVec2().LengthSqr()<Square(52.f))move=false;
	const bool run=dist>105.f;
	const float speed=run?185.f:108.f;
	physicsObj.ForceDeltaMove(false);
	physicsObj.SetDelta(move?dir*Min(dist,gameLocal.msec*.001f*speed):vec3_origin);
	if(ready && idMath::Fabs(turn)<9 && now>=s.GetInt("rp_gap_check") &&
	   (lead-target).LengthSqr()>Square(49.f)) {
		idVec3 velocity;
		// Check once before the wind-up and once on push-off in case
		// somebody stepped onto the landing in between.
		const int release=s.GetInt("rp_gap_takeoff");
		if(now>=release) {
			if(!ClearJump(*this,target,up?.56f:.61f,velocity)) {
				s.SetInt("rp_gap_check",now+210);
				s.Delete("rp_gap_takeoff");
			} else if(!release) {
				s.SetInt("rp_gap_takeoff",now+100);
			} else {
				s.Delete("rp_gap_takeoff");s.Delete("rp_gap_check");
				s.SetBool("rp_gap_air",true);
				physicsObj.SetLinearVelocity(velocity);
				if(g_debugDamage.GetBool())gameLocal.Printf("Escort jump launch %s at %s speed %s\n",GetName(),org.ToString(1),velocity.ToString(1));
			}
		}
	} else if(s.FindKey("rp_gap_takeoff"))s.Delete("rp_gap_takeoff");
	const bool jumping=s.FindKey("rp_gap_takeoff") || s.GetBool("rp_gap_air");
	MarinePose(*this,jumping?"rp_jump":!move?"rp_stand":run?"rp_run":"rp_walk",jumping?1.62f:run?.85f:.88f,NULL,false,pistol);
	RunPhysics();
	return true;
}

#include "EscortClearance.inl"

bool idAI::FollowPassage(idPlayer &player) {
	using namespace Escort;
	idDict &s=spawnArgs;
	const idDict &trail=player.spawnArgs;
	const int now=gameLocal.time;
	const idVec3 org=physicsObj.GetOrigin();
	int cursor=s.GetInt("rp_passage");
	const int end=s.GetInt("rp_pass_end");
	const int newest=trail.GetInt("rp_trail_n");
	const int oldest=Max(newest-MAX_STEPS+1,trail.GetInt("rp_trail_base"));
	const bool stairs=s.GetBool("rp_stair_walk");
	const bool in=s.GetInt("rp_in_shaft")>0;
	const bool expired=cursor<oldest || cursor>newest || cursor>end;
	const auto finish=[&]() {
		if(!EscortShape(false,false))return false;
		if(g_debugDamage.GetBool())gameLocal.Printf("Escort left passage %s step %d/%d at %s\n",GetName(),cursor,newest,org.ToString(1));
		// Floor heights cached at the foot of the ladder must never pull
		// the hips down on the landing (or up after descending).
		if(in)walkIK.EnableAll();
		if(stairs && !expired) {
			s.SetVector("rp_stair_lip",Node(trail,s.GetInt("rp_last_special")).ToVec3());
			s.SetInt("rp_stair_until",now+3000);
		}
		StopRoute(s);
		if(!stairs && trail.GetInt("rp_squad")==3)s.SetInt("rp_clear_exit",now+3000);
		physicsObj.SetLinearVelocity(vec3_origin);
		return true;
	};
	if(expired && finish())return false;
	// A U-turn inside a duct puts the entire file between the player
	// and the exit. Stay low until there is space to step sideways.
	const bool retreat=!stairs && !expired && !s.GetBool("rp_on_ladder") && physicsObj.OnGround() &&
		now<s.GetInt("rp_away_until") && now<s.GetInt("rp_yield_until") && !Rung(Node(trail,cursor).w);
	const bool returning=!expired && !stairs && s.FindKey("rp_away_until") &&
		now<s.GetInt("rp_away_until")+1400 && Node(trail,newest).w==1 && !Rung(Node(trail,cursor).w);
	if(!in && (retreat || returning)) {
		// Record() keeps adding low samples while the player backs out.
		// Rejoin the return leg, never replay the trip to the blind end.
		if(returning && cursor<newest && newest<=end && now>=s.GetInt("rp_rejoin_at")) {
			s.SetInt("rp_rejoin_at",now+145);
			if(WalkAcross(*this,Node(trail,newest).ToVec3(),true)) {
				s.SetInt("rp_passage",newest);
				s.Delete("rp_queue_exit");s.Delete("rp_approach");
			}
		}
		return false;
	}
	if(retreat && s.GetInt("rp_in_shaft")==2 && !NearJet(org) && finish())return false;
	// A player can backtrack faster than the guard reaches the entrance.
	// Recover an old save as well as a fresh turn, without dropping a live
	// climb or trying to stand up inside a duct.
	if(!expired && !player.noclip && !gameLocal.inCinematic && player.GetPhysics()->HasGroundContacts() &&
	   physicsObj.OnGround() && !s.GetBool("rp_on_ladder") && !NearJet(org) &&
	   (newest>s.GetInt("rp_last_special")+2 || (!stairs && !Node(trail,newest).w &&
	    cursor>=newest-12 && Low(Node(trail,cursor).w))) && now>=s.GetInt("rp_rejoin_at")) {
		s.SetInt("rp_rejoin_at",now+300);
		if(WalkAcross(*this,player.GetPhysics()->GetOrigin()) && finish())return false;
		// If we only see the last corner, rejoin the player's newer
		// footprints on our floor. An obsolete request must not keep us
		// walking towards the other side of a wall after a round trip.
		if(!in && cursor<s.GetInt("rp_last_special") && newest>end && s.FindKey("rp_approach")) {
			for(int j=newest-1;j>Max(end,newest-56);j-=2) {
				const idVec4 n=Node(trail,j);
				if(n.w!=0)break;
				const idVec3 diff=n.ToVec3()-org;
				if(idMath::Fabs(diff.z)>9 || diff.LengthSqr()>Square(108.f) || !WalkAcross(*this,n.ToVec3()))continue;
				StopRoute(s);
				s.SetInt("rp_passage",j);
				s.SetInt("rp_last_special",j);
				s.SetInt("rp_pass_end",newest+1);
				if(g_debugDamage.GetBool())gameLocal.Printf("Escort rejoined %s step %d from %d at %s\n",GetName(),j,cursor,n.ToVec3().ToString(1));
				return false;
			}
		}
	}
	// A guard already on the stairs may be ahead of the first sample.
	// As more treads are recorded, join on his own tread instead of
	// asking him to walk back through the partner waiting at the foot.
	if(stairs && !in && !expired && !player.noclip && physicsObj.OnGround() &&
	   now>=s.GetInt("rp_join_tread") && newest>cursor) {
		s.SetInt("rp_join_tread",now+170);
		int best=cursor;
		float score=Min(Square(32.f),(Node(trail,cursor).ToVec3()-org).LengthSqr());
		for(int j=cursor+1;j<=Min(Min(newest,end),cursor+38);j++) {
			const idVec4 n=Node(trail,j);
			if(n.w>0)break;
			const idVec3 diff=n.ToVec3()-org;
			if(diff.LengthSqr()>=score || idMath::Fabs(diff.z)>10.f)continue;
			trace_t t;
			if(gameLocal.clip.TracePoint(t,org+idVec3(0,0,26),n.ToVec3()+idVec3(0,0,26),MASK_SOLID,this))continue;
			best=j;score=diff.LengthSqr();
		}
		if(best>cursor) {
			if(g_debugDamage.GetBool())gameLocal.Printf("Escort joined tread %s %d -> %d\n",GetName(),cursor,best);
			cursor=best;s.SetInt("rp_passage",cursor);s.Delete("rp_approach");
			s.Delete("rp_path_at");s.Delete("rp_next_step");
			if(cursor>=s.GetInt("rp_queue_exit"))s.Delete("rp_queue_exit");
		}
	}
	if(!in && s.FindKey("rp_queue_exit")) {
		idAI *first=Companion(3-s.GetInt("rp_escort"));
		if(first && first->health>0 && !first->spawnArgs.FindKey("rp_bleed_until") && !first->spawnArgs.GetInt("rp_order") && now<s.GetInt("rp_queue_timeout") &&
		   first->spawnArgs.FindKey("rp_passage") && first->spawnArgs.GetInt("rp_passage")<s.GetInt("rp_queue_exit") &&
		   (first->GetPhysics()->GetOrigin()-org).LengthSqr()<Square(160.f)) {
			MarinePose(*this,"rp_stand",1.f,NULL,false,s.GetInt("rp_escort")==1);
			physicsObj.SetDelta(vec3_origin);
			RunPhysics();
			return true;
		}
		s.Delete("rp_queue_exit");s.Delete("rp_queue_timeout");
	}
	idVec4 target=expired?idVec4(org.x,org.y,org.z,1):Node(trail,cursor);
	idVec3 dir=target.ToVec3()-org;
	if(!in) {
		// The AAS route ends outside most crawl spaces. Test the final
		// stretch using the actual low hull, not the standing shoulder width.
		bool join=dir.ToVec2().LengthSqr()<=Square(33.f) && idMath::Fabs(dir.z)<=23.f;
		if(!join && dir.LengthSqr()<Square(116.f) && idMath::Fabs(dir.z)<13.f) {
			trace_t t;
			const float r=pm_bboxwidth.GetFloat()*.5f;
			const idBounds low(idVec3(-r,-r,4),idVec3(r,r,pm_crouchheight.GetFloat()));
			join=!gameLocal.clip.TraceBounds(t,org,target.ToVec3(),low,MASK_PLAYERSOLID,this);
			for(int i=1;join && i<=4;i++) {
				const idVec3 p=org+dir*(i*.25f);
				join=gameLocal.clip.TracePoint(t,p+idVec3(0,0,9),p-idVec3(0,0,18),MASK_SOLID,this) && t.c.normal.z>.65f;
			}
		}
		if(!join) {
			if(g_debugDamage.GetBool() && (gameLocal.framenum%60)==0)
				gameLocal.Printf("Escort approach %s from %s to %s\n",GetName(),org.ToString(1),target.ToVec3().ToString(1));
			// A contact at a door jamb or the foot of a ladder can make the
			// original run-in unreachable. Pick a later clear point on this
			// same approach, never skip the climb or a drop.
			if(now>=s.GetInt("rp_approach_check")) {
				s.SetInt("rp_approach_check",now+410);
				const int limit=Min(Min(cursor+18,end),newest);
				int last=cursor;
				for(int j=cursor+1;j<=limit;j++) {
					const idVec4 n=Node(trail,j);
					if(Rung(n.w) || Low(n.w) || idMath::Fabs(n.z-target.z)>10.f)break;
					last=j;
				}
				for(int j=last;j>cursor;j--) {
					const idVec3 next=Node(trail,j).ToVec3();
					if((next-org).LengthSqr()>=dir.LengthSqr() || !WalkAcross(*this,next))continue;
					s.SetInt("rp_passage",j);
					s.Delete("rp_next_step");s.Delete("rp_path_at");s.Delete("rp_approach");
					target=Node(trail,j);
					break;
				}
			}
			if(!s.FindKey("rp_approach"))s.SetVector("rp_approach",target.ToVec3());
			return false;
		}
		s.Delete("rp_approach");s.Delete("rp_next_step");s.Delete("rp_nav_kind");
		s.Delete("reprisal_escort_target");
		// The run-in to a duct may already be too narrow for the rig.
		const bool vent=Low(target.w) || (cursor+4<=newest && Low(Node(trail,cursor+4).w));
		if(!EscortShape(true,vent)) {
			if(g_debugDamage.GetBool() && (gameLocal.framenum%60)==0)
				gameLocal.Printf("Escort entry blocked %s at %s\n",GetName(),org.ToString(1));
			return false;
		}
	}
	// Keep clearance behind the player and any other climber. Both are
	// physical actors. Collision tests stay enabled for the entire crossing.
	const idVec3 lead=player.GetPhysics()->GetOrigin()-org;
	const bool paused=gameLocal.inCinematic || player.spectating || player.noclip || player.health<=0;
	bool hold=expired || paused;
	const bool latched=s.GetBool("rp_on_ladder");
	// When the leader stops just past a hatch the last few breadcrumbs
	// are occupied. Hand off to normal formation as soon as the guard
	// can safely stand behind them instead of waiting for an exact match.
	const bool underJet=!latched && !stairs && NearJet(org);
	const bool caughtUp=!underJet && cursor>=newest-6 && cursor>=s.GetInt("rp_last_special")-5 &&
		!Node(trail,newest).w && idMath::Fabs(lead.z)<10.f && lead.LengthSqr()<Square(95.f) &&
		player.GetPhysics()->GetLinearVelocity().LengthSqr()<Square(18.f);
	if(!hold && in && !latched && !Rung(target.w) && physicsObj.OnGround()) {
		// The leader can stop on a cable or pipe just beyond the lip.
		// Release both climbers once their feet have cleared the opening,
		// even when there are too few unoccupied footsteps to follow.
		const int rung=s.GetInt("rp_ladder_step");
		const bool landed=rung>0 && rung>=oldest && cursor>rung && !underJet &&
		    !target.w && !Node(trail,newest).w && player.GetPhysics()->HasGroundContacts() &&
		    idMath::Fabs(lead.z)<26.f && lead.LengthSqr()<Square(121.f) &&
		    player.GetPhysics()->GetLinearVelocity().LengthSqr()<Square(18.f) &&
		    (org-Node(trail,rung).ToVec3()).ToVec2().LengthSqr()>Square(34.f) &&
		    EyeLine(org+idVec3(0,0,45),player.GetEyePosition(),this);
		if((cursor>=end-2 || caughtUp || landed) && finish())return false;
	}
	const float margin=latched?4.5f:stairs?3.5f:5.5f;
	// A crouched drop can leave the last sample above the guard on the
	// far side of a lip. Continue toward the landing, never back up the pipe.
	const bool passedDrop=!latched && !Rung(target.w) && dir.z>=8.f && cursor<newest &&
		Node(trail,cursor+1).z<=target.z && dir.ToVec2().LengthSqr()<Square(39.f);
	const bool reached=passedDrop || (dir.ToVec2().LengthSqr()<Square(margin) && idMath::Fabs(dir.z)<(latched?3.f:stairs?16.5f:8.f));
	if(!hold && reached) {
		if(cursor>=end || (cursor==newest && !target.w && physicsObj.OnGround())) {
			if(finish())return false;
			// A full-sized marine can still be under the lip, or too close
			// to the leader to unfold. Keep following the safe route until
			// there is room to stand instead of stopping at the last rung.
			if(cursor>=end && cursor<newest)s.SetInt("rp_pass_end",cursor+1);
		}
		if(cursor>=newest)hold=true;
		else {
			s.SetInt("rp_passage",++cursor);
			target=Node(trail,cursor);
			dir=target.ToVec3()-org;
		}
	}
	const bool onRung=Rung(target.w);
	const bool overLip=latched && !onRung && (!physicsObj.HasGroundContacts() || dir.z>4.f);
	const bool climb=onRung || overLip;
	bool duck=underJet || Low(target.w);
	for(int k=1;!expired && !duck && k<=4 && cursor+k<=newest;k++)
		duck=Low(Node(trail,cursor+k).w);
	if(!EscortShape(true,duck))duck=s.GetInt("rp_in_shaft")==2;
	if(expired && in && !paused && !climb && !underJet && physicsObj.OnGround() &&
	   now>=s.GetInt("rp_rejoin_at") && StandClear(*this,player,dir))hold=false;
	if(retreat && duck && !climb && !hold) {
		// Follow the player's movement out, keeping normal slide collisions.
		// Never back over a drop, even if the lead guard is being pushed too.
		dir=s.GetVector("rp_away")*12.f;
		trace_t floor;
		const idVec3 foot=org+dir;
		if(!gameLocal.clip.TracePoint(floor,foot+idVec3(0,0,10),foot-idVec3(0,0,15),MASK_SOLID,this) ||
		   floor.c.normal.z<.68f)hold=true;
	}
	if(onRung) {
		s.SetFloat("rp_ladder_yaw",target.w-(Low(target.w)?362.f:2.f));
		if(cursor!=s.GetInt("rp_ladder_step"))s.SetInt("rp_ladder_step",cursor);
	}
	if(latched!=climb)s.SetBool("rp_on_ladder",climb);
	if(onRung && idMath::Fabs(dir.z)>2.5f && s.GetBool("rp_descend")!=(dir.z<0.f))s.SetBool("rp_descend",dir.z<0.f);
	const bool down=s.GetBool("rp_descend");
	const float goalYaw=climb?s.GetFloat("rp_ladder_yaw"):(dir.ToVec2().LengthSqr()>4?dir.ToYaw():viewAxis[0].ToYaw());
	const float yaw=viewAxis[0].ToYaw();
	const float angle=idMath::AngleNormalize180(goalYaw-yaw);
	const float turn=gameLocal.msec*.45f;
	Event_SetAngles(idAngles(0,yaw+idMath::ClampFloat(-turn,turn,angle),0));
	if(idMath::Fabs(angle)>54.f)hold=true;
	if(!climb)dir.z=0;
	const float len=dir.Normalize();
	auto crowds=[&](const idVec3 &diff){
		return diff*dir>0 && idMath::Fabs(diff.x)<46.f && idMath::Fabs(diff.y)<46.f &&
			idMath::Fabs(diff.z)<(climb?91.f:duck?48.f:74.f);
	};
	if(crowds(lead))hold=true;
	if(!hold && trail.GetInt("rp_squad")==3) {
		idAI *other=Companion(3-s.GetInt("rp_escort"));
		if(other && other->health>0 && crowds(other->GetPhysics()->GetOrigin()-org)) {
			// Two guards converging from opposite shoulders must not both
			// yield to the same waypoint. The nearer one goes first.
			const int ahead=other->spawnArgs.GetInt("rp_passage");
			const float gap=(other->GetPhysics()->GetOrigin()-target.ToVec3()).Length();
			if(!ahead && other->physicsObj.OnGround() && !other->spawnArgs.FindKey("rp_lift") && !other->spawnArgs.FindKey("rp_bleed_until") &&
			   now>=other->spawnArgs.GetInt("rp_yield_at")) {
				// The leader has already finished, but his normal follow
				// distance can leave him standing on the last rung forever.
				idDict &mate=other->spawnArgs;
				mate.SetVector("rp_yield_from",org);
				mate.SetInt("rp_yield_until",now+780);
				mate.SetInt("rp_yield_at",now+850);
				mate.Delete("rp_next_step");mate.Delete("rp_path_at");mate.Delete("rp_nav_kind");
			}
			if(!ahead || ahead>cursor || (ahead==cursor && (gap<len-.25f ||
				(idMath::Fabs(gap-len)<=.25f && s.GetInt("rp_escort")==2))))hold=true;
		}
	}
	// Quicker strides on clear treads, normal footwork around the rail.
	const bool hurry=stairs && health>31 && !climb && !duck && idMath::Fabs(angle)<24.f &&
		(lead.LengthSqr()>Square(165.f) || (lead.LengthSqr()>Square(90.f) &&
		 player.GetPhysics()->GetLinearVelocity().ToVec2().LengthSqr()>Square(176.f)));
	const float speed=climb?83.f:duck?76.f:hurry?178.f:health<=31?83.f:stairs?102.f:115.f;
	const float dt=Max(1,gameLocal.msec)*.001f;
	const float travel=hold?0.f:Min(len,dt*speed);
	// SlideMove tests the real volume against the level, doors and other
	// bodies. Suppress gravity only for this rung, never during the next tick.
	physicsObj.ForceDeltaMove(false);
	physicsObj.UseFlyMove(climb);
	if(climb)physicsObj.SetLinearVelocity(dir*(travel/dt));
	else {
		if(latched)physicsObj.SetLinearVelocity(vec3_origin);
		else if(!physicsObj.OnGround()) {
			idVec3 v=dir*(travel/dt);
			v.z=physicsObj.GetLinearVelocity().z;
			physicsObj.SetLinearVelocity(v);
		}
		physicsObj.SetDelta(dir*travel);
	}
	RunPhysics();
	if(climb) {
		physicsObj.UseFlyMove(false);
		physicsObj.SetLinearVelocity(vec3_origin);
	}
	const idVec3 moved=physicsObj.GetOrigin()-org;
	const bool advancing=moved.LengthSqr()>.0025f;
	// Detect a wedged shoulder even if physics makes it rock in place.
	if(stairs && !expired && !climb && !duck && !crowds(lead) && physicsObj.OnGround() && cursor<newest) {
		if(cursor!=s.GetInt("rp_tread_at") || (org-s.GetVector("rp_tread_pos")).LengthSqr()>Square(5.f)) {
			s.SetInt("rp_tread_at",cursor);s.SetVector("rp_tread_pos",org);
			s.SetInt("rp_tread_due",now+420);
		} else if(now>=s.GetInt("rp_tread_due")) {
			s.SetInt("rp_tread_due",now+330);
			const int better=NextTread(*this,trail,cursor,Min(newest,end));
			if(better>cursor) {
				s.SetInt("rp_passage",better);s.Delete("rp_trail_still");
				if(g_debugDamage.GetBool())gameLocal.Printf("Escort tread %s %d -> %d\n",GetName(),cursor,better);
			}
		}
	}
	if(!advancing && !hold && !expired) {
		if(!s.FindKey("rp_trail_still"))s.SetInt("rp_trail_still",now);
		const int still=now-s.GetInt("rp_trail_still");
		if(still>550 && climb && cursor<newest && now>=s.GetInt("rp_rung_check")) {
			// Player movement at a ladder lip can produce an unreachable
			// sample. Skip it only if the full hull can sweep to the next.
			s.SetInt("rp_rung_check",now+290);
			for(int j=Min(cursor+4,newest);j>cursor;j--) {
				const idVec3 q=Node(trail,j).ToVec3();
				trace_t test;
				if((q-org).LengthSqr()>Square(38.f) ||
				   gameLocal.clip.Translation(test,org,q,physicsObj.GetClipModel(),physicsObj.GetAxis(),physicsObj.GetClipMask(),this))continue;
				s.SetInt("rp_passage",j);
				s.Delete("rp_trail_still");
				break;
			}
		}
		if(still>1550 && (!climb || (physicsObj.HasGroundContacts() && !Rung(target.w))) && finish())return false;
	} else if(s.FindKey("rp_trail_still"))s.Delete("rp_trail_still");
	// Fade out the firing pose and bend the knees before entering the duct.
	if(climb) {
		const char *name=down?"rp_descend":"rp_climb";
		const int anim=animator.GetAnim(name);
		if(anim && animator.CurrentAnim(ANIMCHANNEL_ALL)->AnimNum()!=anim) {
			animator.Clear(ANIMCHANNEL_LEGS,now,110);
			animator.Clear(ANIMCHANNEL_TORSO,now,110);
			animator.CycleAnim(ANIMCHANNEL_ALL,anim,now,128);
		}
		idAnimBlend *pose=animator.CurrentAnim(ANIMCHANNEL_ALL);
		pose->AllowFrameCommands(false);
		pose->SetPlaybackRate(now,advancing?idMath::ClampFloat(.15f,2.3f,moved.Length()/dt/40.f):0.f);
	} else {
		if(duck) {
			const int anim=animator.GetAnim(advancing?"rp_duckwalk":"rp_duck");
			if(anim && animator.CurrentAnim(ANIMCHANNEL_ALL)->AnimNum()!=anim) {
				animator.Clear(ANIMCHANNEL_LEGS,now,135);
				animator.Clear(ANIMCHANNEL_TORSO,now,135);
				animator.CycleAnim(ANIMCHANNEL_ALL,anim,now,155);
				const idAnim *seq=animator.GetAnim(anim);
				const float length=seq->TotalMovementDelta().Length();
				if(advancing && length>1.f)animator.CurrentAnim(ANIMCHANNEL_ALL)->SetPlaybackRate(now,speed*seq->Length()/(length*1000.f));
			}
		} else MarinePose(*this,advancing?(hurry?"rp_run":"rp_walk"):"rp_stand",hurry?.82f:.8f,NULL,false,s.GetInt("rp_escort")==1);
	}
	if(g_debugDamage.GetBool() && (gameLocal.framenum%25)==0)
		gameLocal.Printf("Escort transit %s step %d/%d at %s goal %s rung %d low %d hold %d hull %.1f\n",
			GetName(),cursor,newest,org.ToString(1),target.ToVec3().ToString(1),int(climb),int(duck),int(hold),physicsObj.GetBounds()[1].z);
	return true;
}
