// Camera changes and some scripted monster reveals happen before the
// guard's next Think. Vacate the stage synchronously, including the combat
// model and helmet. Reuse the same actor so health, armour and identity
// survive skipped cameras, saves and chained animation sequences.
void idAI::ClearEscortStage(const idAI *actor) {
	idPlayer *p=gameLocal.GetLocalPlayer();
	if(!p || gameLocal.isMultiplayer || !p->spawnArgs.GetInt("rp_squad"))return;
	for(int role=1;role<=2;role++) {
		idAI *g=Escort::Companion(role);
		if(!g || g==actor || g->health<=0 || g->IsHidden() || g->af.IsActive())continue;
		if(actor && !actor->GetPhysics()->GetAbsBounds().Expand(6.f).IntersectsBounds(g->physicsObj.GetAbsBounds()))continue;
		g->spawnArgs.SetInt("rp_stage_wait",gameLocal.time+(actor?600:180));
		g->spawnArgs.Delete("reprisal_escort_target");
		Escort::LampOff(*g);Escort::GearOff(*g);
		g->ClearEnemy();
		g->Hide();
		if(g_debugDamage.GetBool())gameLocal.Printf("Escort stage clear %s for %s\n",g->GetName(),actor?actor->GetName():"camera");
	}
}

bool idAI::ReturnToSquad(idPlayer &player) {
	using namespace Escort;
	idDict &s=spawnArgs;
	const int now=gameLocal.time;
	if(gameLocal.inCinematic || gameLocal.GetCamera() || player.IsHidden() || player.health<=0 ||
	   now<=gameLocal.cinematicStopTime+180 || now<s.GetInt("rp_stage_wait"))return false;
	const bool missed=s.GetBool("rp_wait_floor");
	if(missed && PlayerLift(player))return false;
	const idVec3 org=physicsObj.GetOrigin();
	const int role=s.GetInt("rp_escort");
	idVec3 at=org;
	// Never restore inside a demon, a closing door or over a departed car.
	trace_t floor;
	const bool occupied=gameLocal.clip.Contents(org,physicsObj.GetClipModel(),physicsObj.GetAxis(),MASK_MONSTERSOLID,this)!=0;
	const bool grounded=gameLocal.clip.TracePoint(floor,org+idVec3(0,0,2),org-idVec3(0,0,12),MASK_SOLID,this) && floor.c.normal.z>.6f;
	const bool remote=(org-player.GetPhysics()->GetOrigin()).LengthSqr()>Square(540.f);
	if(missed || occupied || remote || (!grounded && !s.GetBool("rp_on_ladder") && !s.GetBool("rp_gap_air"))) {
		if(!player.GetPhysics()->HasGroundContacts() || !Arrival(player,role,at)) {
			s.SetInt("rp_stage_wait",now+160);
			return false;
		}
		SetOrigin(at);
		if(!EscortShape(false,false)) {
			SetOrigin(org);
			s.SetInt("rp_stage_wait",now+160);
			return false;
		}
		walkIK.EnableAll();
		StopRoute(s);
		s.Delete("rp_airlock_exit");s.Delete("rp_gap");s.Delete("rp_gap_air");s.Delete("rp_gap_takeoff");s.Delete("rp_gap_land");
		s.Delete("rp_vault_fire");s.Delete("rp_vault_lane");s.Delete("rp_vault_shape");s.Delete("rp_vault_plan_at");
		s.Delete("rp_vault_dest");s.Delete("rp_vault_speed");s.Delete("rp_vault_retry");s.Delete("rp_vault_check");
		physicsObj.SetLinearVelocity(vec3_origin);
	}
	s.Delete("rp_wait_floor");s.Delete("rp_stage_wait");s.Delete("rp_next_step");s.Delete("rp_path_at");
	s.SetInt("reprisal_cover_time",now+230);
	Show();
	BecomeActive(TH_THINK|TH_PHYSICS);
	if(g_debugDamage.GetBool())gameLocal.Printf("Escort stage return %s at %s\n",GetName(),at.ToString(1));
	return true;
}

namespace Escort {
// In the stock elevators the car origin is in the doorway. Other maps
// use the GUI stand as the mover with the actual floor bound to it.
static idVec3 CabinCenter(idPlayer &player,idEntity &lift) {
	idEntity *deck=static_cast<idPhysics_Player*>(player.GetPlayerPhysics())->GetGroundEntity();
	const idVec3 lead=player.GetPhysics()->GetOrigin();
	idVec3 center=(deck?deck:&lift)->GetPhysics()->GetAbsBounds().GetCenter();
	center.z=lead.z;
	if((center-lead).LengthSqr()>Square(180.f))return lead;
	return center;
}

static bool OnDeck(idAI &guard,idEntity &lift,const idVec3 &position) {
	trace_t floor;
	return gameLocal.clip.TracePoint(floor,position+idVec3(0,0,6),position-idVec3(0,0,9),MASK_SOLID,&guard) &&
		floor.c.normal.z>.74f && LiftRoot(gameLocal.entities[floor.c.entityNum])==&lift;
}

// The same test applies to a walking destination and a late arrival.
// Use the real cabin floor, leave the panel and player clear and never
// place one guard through the other. The sweep includes closed doors.
static bool CabinSpot(idAI &guard,idPlayer &player,idEntity &lift,const idVec3 &center,idVec3 &spot,const idVec3 *lane=NULL) {
	const int role=guard.spawnArgs.GetInt("rp_escort");
	idAI *mate=Companion(3-role);
	const idPhysics *body=guard.GetPhysics();
	const idVec3 lead=player.GetPhysics()->GetOrigin();
	const int mask=MASK_MONSTERSOLID|CONTENTS_PLAYERCLIP;
	const idVec3 up(0,0,1);
	const int side=role==1?1:-1;
	const idBounds box=body->GetBounds();
	static const int xy[][2]={{34,32},{-34,32},{0,34},{35,0},{-35,0},{34,-32},{-34,-32},{0,-34},
		{24,24},{-24,24},{24,-24},{-24,-24},{0,0},{0,43},{0,-43},{43,0},{-43,0},{0,36},{0,-36},{36,0},{-36,0}};
	for(auto &offset:xy) {
		idVec3 q=center+idVec3(offset[0]*side,offset[1]*side,0);
		// At contact, even a small component towards the player jams
		// the exit. Slide parallel to their shoulder on the same deck.
		if(lane)q+=*lane*((body->GetOrigin()-q)* *lane);
		const idVec3 delta=q-lead;
		if(idMath::Fabs(delta.x)<34 && idMath::Fabs(delta.y)<34)continue;
		if(lane && idMath::Fabs(delta.x*lane->y-delta.y*lane->x)<33.5f)continue;
		if(mate && mate->health>0 && !mate->IsHidden() &&
		   box.Translate(q).Expand(1.f).IntersectsBounds(mate->GetPhysics()->GetAbsBounds()))continue;
		trace_t tr;
		if(!gameLocal.clip.TracePoint(tr,q+up*6,q-up*8,MASK_SOLID,&guard) || tr.c.normal.z<.8f ||
		   LiftRoot(gameLocal.entities[tr.c.entityNum])!=&lift)continue;
		const idVec3 dest=tr.endpos+up*.35f;
		if(lane && gameLocal.clip.Translation(tr,body->GetOrigin(),dest,body->GetClipModel(),body->GetAxis(),mask,&guard))continue;
		if(gameLocal.clip.Contents(dest,body->GetClipModel(),body->GetAxis(),mask,&guard) ||
		   gameLocal.clip.TraceBounds(tr,dest,dest+up,box,mask,&guard) ||
		   gameLocal.clip.TracePoint(tr,lead+up*39,dest+up*39,mask&~CONTENTS_BODY,&guard))continue;
		if(!OnDeck(guard,lift,dest+idVec3(12,0,0)) || !OnDeck(guard,lift,dest-idVec3(12,0,0)) ||
		   !OnDeck(guard,lift,dest+idVec3(0,12,0)) || !OnDeck(guard,lift,dest-idVec3(0,12,0)))continue;
		spot=dest;
		return true;
	}
	return false;
}

static void LeaveCar(idDict &s) {
	for(const char *key:{"rp_lift","rp_lift_slot","rp_lift_retry","rp_lift_z","rp_lift_exit",
	    "rp_lift_seated","rp_lift_depart","rp_lift_air","rp_nav_kind","rp_next_step","rp_path_at"})s.Delete(key);
}
}

// A car cannot be held indefinitely by a blocked NPC. This is called by
// the normal floor event, including after loading a pending trip.
bool idAI::WaitForEscorts(idEntity &lift) {
	using namespace Escort;
	idPlayer *p=gameLocal.GetLocalPlayer();
	if(!p || !p->spawnArgs.GetInt("rp_squad") || gameLocal.inCinematic || p->health<=0 ||
	   p->noclip || p->spectating || PlayerLift(*p)!=&lift)return false;
	const int now=gameLocal.time;
	bool waiting=false;
	for(int role=1;role<=2;role++) {
		idAI *g=Companion(role);
		if(!g || g->health<=0 || g->IsHidden() || g->af.IsActive())continue;
		idDict &s=g->spawnArgs;
		if(s.GetBool("rp_lift_seated") && LiftRoot(g->physicsObj.GetGroundEntity())==&lift)continue;
		if(!s.FindKey("rp_lift_depart"))s.SetInt("rp_lift_depart",now+2050);
		if(now<s.GetInt("rp_lift_depart")+350)waiting=true;
	}
	return waiting;
}

bool idAI::EscortElevator(idPlayer &player,idEntity *lift) {
	using namespace Escort;
	idDict &s=spawnArgs;
	const int now=gameLocal.time;
	const idVec3 org=physicsObj.GetOrigin();
	const idVec3 lead=player.GetPhysics()->GetOrigin();
	const bool pistol=s.GetInt("rp_escort")==1;
	if(player.health<=0 || player.noclip || gameLocal.inCinematic || player.spectating)return false;
	idEntityPtr<idEntity> prior;
	prior.SetSpawnId(s.GetInt("rp_lift"));
	const bool exiting=!lift;
	if(exiting) {
		lift=prior.GetEntity();
		if(!lift) {
			if(!s.FindKey("rp_passage") && !EscortShape(false,false))return false;
			LeaveCar(s);
			return false;
		}
		if(!player.GetPhysics()->HasGroundContacts() && !s.FindKey("rp_lift_exit")) {
			// Don't treat a brief jump in the car as getting off.
			if(!s.FindKey("rp_lift_air"))s.SetInt("rp_lift_air",now+540);
			if(now<s.GetInt("rp_lift_air")) {
				physicsObj.SetDelta(vec3_origin);
				RunPhysics();
				return true;
			}
		}
		if(!s.FindKey("rp_lift_exit"))s.SetInt("rp_lift_exit",now+3200);
		if(now>s.GetInt("rp_lift_exit") || LiftRoot(physicsObj.GetGroundEntity())!=lift) {
			if(s.FindKey("rp_passage") && !s.GetBool("rp_lift_seated")) {
				LeaveCar(s);
				return false;
			}
			// Keep the narrow hull until there is room beyond the jamb.
			if(!EscortShape(false,false))return false;
			LeaveCar(s);
			s.SetInt("rp_clear_exit",now+1600);
			if(g_debugDamage.GetBool())gameLocal.Printf("Escort left lift %s at %s\n",GetName(),org.ToString(1));
			return false;
		}
	} else {
		if(prior.GetEntity()!=lift) {
			if(prior.GetEntity())LeaveCar(s);
			idEntityPtr<idEntity> handle;
			handle=lift;
			s.SetInt("rp_lift",handle.GetSpawnId());
			s.SetFloat("rp_lift_z",lift->GetPhysics()->GetOrigin().z);
			s.Delete("reprisal_escort_target");
			if(g_debugDamage.GetBool())gameLocal.Printf("Escort boarding %s %s\n",GetName(),lift->GetName());
		}
		s.Delete("rp_lift_exit");s.Delete("rp_lift_air");
	}
	const bool aboard=LiftRoot(physicsObj.GetGroundEntity())==lift ||
		(s.GetBool("rp_lift_seated") && OnDeck(*this,*lift,org));
	const bool departure=idMath::Fabs(lift->GetPhysics()->GetOrigin().z-s.GetFloat("rp_lift_z"))>.8f ||
		(s.FindKey("rp_lift_depart") && now>=s.GetInt("rp_lift_depart"));
	if(!exiting && !departure && !aboard && ((lead-org).LengthSqr()>Square(380.f) || idMath::Fabs(lead.z-org.z)>22.f))return false;
	// Never leave someone wedged in the doors if the player and a prop
	// fill the last standing space. Rejoin on the new landing, preserving
	// this exact actor and his health, only once the player has stepped out.
	auto waitForFloor=[&]() {
		LeaveCar(s);
		s.SetBool("rp_wait_floor",true);
		s.SetInt("rp_stage_wait",now+200);
		ClearEnemy();
		Hide();
		if(g_debugDamage.GetBool())gameLocal.Printf("Escort needs landing %s\n",GetName());
		return true;
	};
	// Finish any real climb to the lobby before trying to walk into a car.
	if(s.FindKey("rp_passage")) {
		if(!departure && !aboard && !WalkAcross(*this,lead))return false;
		if(!EscortShape(false,false))return departure && !exiting && !aboard && waitForFloor();
		StopRoute(s);
	}
	if(!EscortShape(true,false))return departure && !exiting && !aboard && waitForFloor();
	idVec3 goal=lead;
	const idVec3 center=exiting?lead:CabinCenter(player,*lift);
	bool wait=false;
	if(!exiting) {
		if(aboard && s.GetBool("rp_lift_seated")) {
			// A rider can block the only exit. Move to a reachable slot
			// on this deck, keeping the player and the other rider solid.
			wait=true;
			if(now<s.GetInt("rp_away_until") && now<s.GetInt("rp_yield_until")) {
				if(now>=s.GetInt("rp_lift_retry")) {
					s.SetInt("rp_lift_retry",now+180);
					const idVec3 lane=s.GetVector("rp_away");
					idVec3 spot;
					if(CabinSpot(*this,player,*lift,center,spot,&lane))s.SetVector("rp_lift_slot",spot-center);
					else s.Delete("rp_lift_slot");
				}
				if(s.FindKey("rp_lift_slot")) {
					goal=center+s.GetVector("rp_lift_slot");
					wait=(goal-org).ToVec2().LengthSqr()<Square(.6f);
				}
			}
		} else {
			if(now>=s.GetInt("rp_lift_retry")) {
				s.SetInt("rp_lift_retry",now+230);
				idVec3 spot;
				if(CabinSpot(*this,player,*lift,center,spot))s.SetVector("rp_lift_slot",spot-center);
				else s.Delete("rp_lift_slot");
			}
			const bool slot=s.FindKey("rp_lift_slot");
			goal=slot?center+s.GetVector("rp_lift_slot"):center;
			if(aboard && ((goal-org).ToVec2().LengthSqr()<Square(6.f) || departure || !slot)) {
				s.SetBool("rp_lift_seated",true);
				wait=true;
				if(g_debugDamage.GetBool())gameLocal.Printf("Escort riding %s at %s\n",GetName(),org.ToString(1));
			} else if(departure && !aboard) {
				// Last resort for an ally cut off when the doors close. A
				// fresh occupancy check is essential when both board late.
				idVec3 safe;
				if(!CabinSpot(*this,player,*lift,center,safe))return waitForFloor();
				SetOrigin(safe);
				physicsObj.SetLinearVelocity(vec3_origin);
				s.SetBool("rp_lift_seated",true);
				wait=true;
				if(g_debugDamage.GetBool())gameLocal.Printf("Escort late boarding %s at %s\n",GetName(),safe.ToString(1));
			}
		}
	} else if((lead-org).ToVec2().LengthSqr()<Square(49.f))wait=true;
	if(!wait) {
		// Approach along the opening's centre line, then fan out inside.
		idVec3 door=lift->GetPhysics()->GetOrigin();
		if(idEntity *inner=gameLocal.FindEntity(lift->spawnArgs.GetString("innerdoor")))
			door=inner->spawnArgs.GetVector("origin");
		door.z=org.z;
		idVec3 inward=exiting?org-door:center-door;
		inward.z=0;
		const float span=inward.Normalize();
		if(span>25.f && span<150.f) {
			if(!exiting && !aboard) {
				const float d=(org-door)*inward;
				goal=door+inward*(d<-48.f?-36.f:27.f);
			} else if(exiting) {
				idVec3 out=lead-door;out.z=0;
				if(out.Normalize()>23 && out*inward<.15f)goal=door+out*44.f;
			}
		}
	}
	idVec3 dir=goal-org;dir.z=0;
	const float dist=dir.Normalize();
	const float yaw=viewAxis[0].ToYaw();
	float facing=dir.ToYaw();
	if(wait) {
		facing=player.viewAngles.yaw;
		if(!exiting && *lift->spawnArgs.GetString("innerdoor")) {
			const idVec3 exit=lift->GetPhysics()->GetOrigin()-center;
			if(exit.ToVec2().LengthSqr()>Square(26.f))facing=exit.ToYaw()+(pistol?11.f:-11.f);
		}
	}
	const float turn=idMath::AngleNormalize180(facing-yaw);
	const float limit=gameLocal.msec*.42f;
	Event_SetAngles(idAngles(0,yaw+idMath::ClampFloat(-limit,limit,turn),0));
	bool move=!wait && dist>(aboard && !exiting?.6f:2.f) && idMath::Fabs(turn)<40.f;
	if(move && (lead-org)*dir>0 && (lead-org).ToVec2().LengthSqr()<Square(34.f))move=false;
	if(move && !aboard) {
		// No overtaking in a single-width entrance. The nearer guard
		// needs the whole turning radius until he clears the car sill.
		idAI *other=Companion(pistol?2:1);
		if(other && other->health>0 && !other->IsHidden() && !other->spawnArgs.GetBool("rp_lift_seated")) {
			const idVec3 offset=other->physicsObj.GetOrigin()-org;
			const float ahead=offset*dir;
			if(offset.LengthSqr()<Square(85.f) && (ahead>5.f || (ahead>=-5.f && !pistol)))move=false;
		}
		if(move && !StrideClear(*this,org,dir,Min(dist,8.f)))move=false;
	}
	if(g_debugDamage.GetBool() && gameLocal.framenum%25==0 && !wait)
		gameLocal.Printf("Escort deck step %s at %s goal %s moving%d aboard%d exit%d\n",GetName(),org.ToString(1),goal.ToString(1),int(move),int(aboard),int(exiting));
	const bool run=dist>96.f;
	physicsObj.ForceDeltaMove(false);
	physicsObj.SetDelta(move?dir*Min(dist,gameLocal.msec*(run?.204f:.124f)):vec3_origin);
	RunPhysics();
	const bool advanced=move && (org-physicsObj.GetOrigin()).ToVec2().LengthSqr()>.01f;
	MarinePose(*this,advanced?(run?"rp_run":"rp_walk"):"rp_stand",run?.86f:.94f,NULL,false,pistol);
	return true;
}
