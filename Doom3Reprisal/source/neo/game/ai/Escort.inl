// Rescue-specific movement, responses and line-of-fire checks. A saved escort
// needs only the spawn ids, short timers and positions already carried in spawnArgs.
namespace Escort {
enum Plan { Rest, Follow, Yield, OpenLane, BreakContact };

static bool StoryVoice(const idPlayer &player,int now) {
	return gameLocal.inCinematic || player.objectiveSystemOpen ||
	       now<player.spawnArgs.GetInt("rp_radio_end") || now<player.spawnArgs.GetInt("rp_pda_voice_end");
}

// The guards and the possessed Z-Secs share models, not their voices.
// Keep the positional voice channel separate from gunshots and the radio.
static int Speak(idAI &guard,idPlayer &player,const char *line) {
	const idSoundShader *sound=declManager->FindSound(line,false);
	int ms=0;
	if(!sound || !guard.StartSoundShader(sound,SND_CHANNEL_VOICE,0,false,&ms) || ms<=0)return 0;
	const int end=gameLocal.time+ms;
	idDict &s=guard.spawnArgs;
	s.Set("rp_reply_last",line);
	s.SetInt("rp_reply_end",end);
	s.SetInt("rp_reply_due",end+880);
	player.spawnArgs.SetInt("rp_voice_after",end+250);
	return ms;
}

enum Cue { Contact, ShiftLeft, ShiftRight, Retreat, OpenFire };

// Invoked by an actual acquisition, change of firing lane or first round
// of a burst. Missed calls are discarded, never played back out of context.
static void Callout(idAI &guard,idPlayer &player,Cue cue,bool nearThreat=false) {
	idDict &s=guard.spawnArgs;
	const int now=gameLocal.time;
	const int role=s.GetInt("rp_escort");
	if((role!=1 && role!=2) || !s.GetBool("reprisal_ally") || gameLocal.isMultiplayer ||
	   now<player.spawnArgs.GetInt("rp_escort_voice_at") || now<s.GetInt("rp_reply_due") ||
	   now<s.GetInt("rp_reply_end") || now<player.spawnArgs.GetInt("rp_voice_after") ||
	   guard.IsHidden() || guard.health<=0 || player.health<=0 || player.spectating ||
	   StoryVoice(player,now) || (guard.GetPhysics()->GetOrigin()-player.GetPhysics()->GetOrigin()).LengthSqr()>Square(380.f))return;

	// Ryan keeps the helmet comms used in his Talk responses. Holmes
	// uses one dry marine voice, without the EnPro radio clicks.
	const bool helmet=role==1;
	const char *line=NULL;
	switch(cue) {
		case Contact:
			if(nearThreat)line=helmet?"enpro_watch_yourself":"voc_pull_back";
			else if(!helmet)line="voc_enemy_spotted";
			break;
		case ShiftLeft:  line=helmet?"enpro_swinging_left":"voc_cover_me"; break;
		case ShiftRight: line=helmet?"enpro_moving_right":"voc_cover_me"; break;
		case Retreat:    line=helmet?"enpro_watch_yourself":"voc_pull_back"; break;
		case OpenFire:   line=helmet?"enpro_fire_fire":"voc_attack_now"; break;
	}
	if(!line || !idStr::Icmp(s.GetString("rp_reply_last"),line))return;
	// Ordinary bursts are quieter than warnings. Don't roll again on
	// every round of a burst or spend a trace for each animation frame.
	if(cue==OpenFire && gameLocal.random.RandomInt(3)!=0) {
		s.SetInt("rp_burst_quiet",now+3700);
		return;
	}
	if(!guard.CanSee(&player,false))return;
	const int ms=Speak(guard,player,line);
	if(!ms)return;
	player.spawnArgs.SetInt("rp_escort_voice_at",now+ms+12000+gameLocal.random.RandomInt(6001));
	if(g_debugDamage.GetBool())gameLocal.Printf("Escort call %s %s at %d duration %d next %d\n",
		guard.GetName(),line,now,ms,player.spawnArgs.GetInt("rp_escort_voice_at"));
}

// Clicking Ryan still requests a direct answer, independent of automatic calls.
static void Answer(idAI &guard,idPlayer &player) {
	const int now=gameLocal.time;
	idDict &s=guard.spawnArgs;
	if(guard.IsHidden() || guard.health<=0 || player.health<=0 || player.spectating ||
	   StoryVoice(player,now) || now<player.spawnArgs.GetInt("rp_voice_after") ||
	   now<s.GetInt("rp_reply_due") || (guard.GetPhysics()->GetOrigin()-player.GetPhysics()->GetOrigin()).LengthSqr()>Square(122.f))return;
	idEntityPtr<idEntity> picked;
	picked.SetSpawnId(s.GetInt("reprisal_escort_target"));
	idEntity *enemy=picked.GetEntity();
	const bool danger=enemy && enemy->health>0 && !enemy->IsHidden();
	const bool recent=now<s.GetInt("rp_just_fought");
	const int i=s.GetInt("rp_reply_index");
	const char *idle[]={"mark_mcu_secondary1","enpro_quiet","enpro_moving_in","enpro_watch_yourself"};
	const char *line=danger?"enpro_watch_yourself":recent?"enpro_hallway_clear":idle[i%4];
	if(!idStr::Icmp(s.GetString("rp_reply_last"),line)) {
		if(danger)line="enpro_moving_in";
		else line=idle[!idStr::Icmp(idle[i%4],line)?(i+1)%4:i%4];
	}
	const int ms=Speak(guard,player,line);
	if(!ms)return;
	s.SetInt("rp_reply_index",(i+1)%4);
	if(!danger)s.SetInt("rp_reply_face",now+Min(ms+220,2400));
	if(g_debugDamage.GetBool())gameLocal.Printf("Escort reply %s %s %d ms\n",guard.GetName(),line,ms);
}


// Use the same three pitch samples as the single-player marine. The Z-Sec
// gun, muzzle, helmet, IK and collision skeleton all stay on the guard.
static void Pitch(idAnimBlend &pose, float elevation) {
	if(pose.NumSyncedAnims()!=3)return;
	pose.SetSyncedAnimWeight(0,Max(0.f,-elevation));
	pose.SetSyncedAnimWeight(1,1.f-idMath::Fabs(elevation));
	pose.SetSyncedAnimWeight(2,Max(0.f,elevation));
}

// Do not sweep the player with the barrel when watching the rear, turning
// to answer a question or catching up. Keep the muzzle down until the
// player clears the shoulder line. A nearer enemy still has priority.
static bool MuzzleDown(idAI &guard,const idEntity *mark) {
	idPlayer *p=gameLocal.GetLocalPlayer();
	if(!p || p->health<=0 || p->IsHidden() || p->spectating || p->noclip)return false;
	const idVec3 org=guard.GetPhysics()->GetOrigin();
	const idVec3 facing=guard.viewAxis[0];
	const idVec3 gap=p->GetPhysics()->GetOrigin()-org;
	const float depth=gap.ToVec2()*facing.ToVec2();
	if(depth<0 || depth>720.f || idMath::Fabs(gap.z)>76.f)return false;
	if(mark && (mark->GetPhysics()->GetOrigin()-org).ToVec2().LengthSqr()<Square(Max(0.f,depth-25.f)))return false;
	const float side=idMath::Fabs(gap.y*facing.x-gap.x*facing.y);
	const float room=guard.spawnArgs.GetBool("rp_hold_muzzle")?10.f:0.f;
	return side<24.f+Min(31.f,depth*.18f)+room;
}

static bool MarinePose(idAI &guard,const char *stride,float rate,const idEntity *mark,bool aim,bool pistol) {
	idAnimator &rig=*guard.GetAnimator();
	idDict &state=guard.spawnArgs;
	const int now=gameLocal.time;
	idAnimBlend *legs=rig.CurrentAnim(ANIMCHANNEL_LEGS);
	const bool reset=rig.CurrentAnim(ANIMCHANNEL_ALL)->GetFinalWeight()>0.f || !legs->AnimNum();
	if(reset || legs->IsDone(now) || idStr::Icmp(legs->AnimName(),stride)) {
		const int anim=rig.GetAnim(stride);
		if(!anim)return false;
		// Transfer the supporting foot when accelerating or braking. Run
		// contacts the left foot at frame 8, the jog at frame 2.
		const bool toRun=!idStr::Icmp(stride,"rp_run");
		const bool swap=!reset && ((!idStr::Icmp(legs->AnimName(),"rp_walk") && toRun) ||
			(!idStr::Icmp(legs->AnimName(),"rp_run") && !idStr::Icmp(stride,"rp_walk")));
		const float phase=swap ? float(legs->AnimTime(now))/Max(1,legs->Length()) : 0.f;
		legs->AllowFrameCommands(false);
		if(reset)rig.Clear(ANIMCHANNEL_ALL,now,0);
		rig.CycleAnim(ANIMCHANNEL_LEGS,anim,now,reset?0:swap?116:139);
		legs=rig.CurrentAnim(ANIMCHANNEL_LEGS);
		legs->SetPlaybackRate(now,rate);
		if(swap) {
			float at=phase+(toRun?1.f:-1.f)*(7.f/16.f-1.f/18.f);
			at-=idMath::Floor(at);
			legs->SetStartTime(now-int(at*legs->Length()/rate));
		}
	}
	// Change cadence without restarting the current stride or its footsteps.
	if(!idStr::Icmp(stride,"rp_run") && idMath::Fabs(legs->GetPlaybackRate()-rate)>.015f)
		legs->SetPlaybackRate(now,rate);
	// The torso follows the target through a sidestep or a backpedal.
	// Smooth pitch between AI ticks without restarting the recoil clip.
	const bool low=state.FindKey("rp_bleed_until") || now<state.GetInt("rp_kneel") || MuzzleDown(guard,mark);
	if(low!=state.GetBool("rp_hold_muzzle")) {
		state.SetBool("rp_hold_muzzle",low);
		if(!low)state.SetInt("reprisal_cover_time",Max(now+190,state.GetInt("reprisal_cover_time")));
	}
	if(low)aim=false;
	float slope=low?-1.f:0.f;
	if(aim && mark) {
		const idVec3 line=mark->GetPhysics()->GetAbsBounds().GetCenter()+idVec3(0,0,6)-guard.GetEyePosition();
		slope=idMath::ClampFloat(-.65f,.65f,idMath::ATan(line.z,Max(1.f,line.ToVec2().Length()))*(2.f/idMath::PI));
	}
	const int last=state.GetInt("rp_sight_pitch");
	const int cap=Max(1,gameLocal.msec*(low?5:last< -100?4:2));
	const int pitch=idMath::ClampInt(last-cap,last+cap,int(slope*1000.f));
	if(last!=pitch)state.SetInt("rp_sight_pitch",pitch);
	idAnimBlend *top=rig.CurrentAnim(ANIMCHANNEL_TORSO);
	if(now<state.GetInt("rp_mag_due") && top->AnimNum() && !idStr::Icmp(top->AnimName(),"rp_reload"))return true;
	const bool fired=top->AnimNum() && !idStr::Icmp(top->AnimName(),"rp_fire");
	// Let each successful shot finish its kick, including the lethal shot
	// that immediately cleared the AI target. Interrupt only for a new shot.
	const bool recoil=!low && fired && top->GetEndTime()>now+(pistol?115:70);
	const char *upper=aim?"rp_aim":"rp_ready";
	if(!recoil && (reset || !top->AnimNum() || top->IsDone(now) || idStr::Icmp(top->AnimName(),upper))) {
		rig.CycleAnim(ANIMCHANNEL_TORSO,rig.GetAnim(upper),now,reset?0:aim?120:174);
		top=rig.CurrentAnim(ANIMCHANNEL_TORSO);
		top->AllowFrameCommands(false);
	}
	Pitch(*top,pitch*.001f);
	return low;
}

static bool PlayerInLane(const idVec3 &from,const idVec3 &to,const idPlayer &player,float spread) {
	idVec3 dir=to-from;
	const float range=dir.Normalize();
	const idVec3 toward=player.GetPhysics()->GetAbsBounds().GetCenter()-from;
	const float along=toward*dir;
	return along>0 && along<range && (toward-dir*along).LengthSqr()<Square(spread);
}

// A walkable waypoint alone does not guarantee room for the shoulders or
// ground under the next stride. Let normal physics climb small steps.
// Survivors bypass the usual monster move loop. Replay only genuine
// automatic door contacts. Never touch item, cutscene or mission triggers,
// and never supply the player as activator to satisfy an inventory check.
static bool AutoDoor(idEntity *leaf) {
	if(!leaf || !leaf->IsType(idDoor::Type))return false;
	idMover_Binary *master=static_cast<idDoor*>(leaf)->GetMoveMaster();
	if(!master || !master->IsType(idDoor::Type))return false;
	idDoor *door=static_cast<idDoor*>(master);
	return !door->IsHidden() && !door->IsNoTouch() && !door->IsLocked() &&
		!door->spawnArgs.GetBool("toggle") && !*door->spawnArgs.GetString("requires") &&
		door->spawnArgs.GetInt("rp_lock_until")<=gameLocal.time;
}

static void TouchDoors(idAI &guard) {
	idDict &s=guard.spawnArgs;
	const int now=gameLocal.time;
	if(now<s.GetInt("rp_door_check") || gameLocal.inCinematic || guard.IsHidden())return;
	s.SetInt("rp_door_check",now+75);
	const idPhysics *body=guard.GetPhysics();
	idClipModel *nearby[32];
	int count=gameLocal.clip.ClipModelsTouchingBounds(body->GetAbsBounds(),CONTENTS_TRIGGER,nearby,32);
	for(int i=0;i<count;i++) {
		idClipModel *cm=nearby[i];
		idEntity *e=cm->GetEntity();
		if(!AutoDoor(e) || !body->ClipContents(cm))continue;
		idDoor *door=static_cast<idDoor*>(e);
		const bool closed=!door->IsOpen();
		trace_t touch={};
		touch.endpos=body->GetOrigin();
		touch.endAxis=body->GetAxis();
		touch.c.contents=cm->GetContents();
		touch.c.entityNum=e->entityNumber;
		touch.c.id=cm->GetId();
		door->ProcessEvent(&EV_Touch,&guard,&touch);
		// If the player stops just inside the next room the usual
		// follow distance otherwise leaves the guard in the doorway.
		if(door->IsOpen() && now+240>s.GetInt("rp_clear_exit"))
			s.SetInt("rp_clear_exit",now+440);
		if(g_debugDamage.GetBool() && closed && door->IsOpen())
			gameLocal.Printf("Escort opened %s by %s at %s\n",door->GetName(),guard.GetName(),body->GetOrigin().ToString(1));
	}
}

static bool StrideClear(idAI &guard,const idVec3 &org,const idVec3 &dir,float step) {
	trace_t tr;
	idBounds box=guard.GetPhysics()->GetBounds();
	box[0].z+=12.f;
	const idVec3 to=org+dir*step;
	// A 32-unit door sensor can be just past the 34-unit obstacle
	// look-ahead. Let the guard reach it, still stopping at the panel.
	idVec3 floor=to;
	if(gameLocal.clip.TraceBounds(tr,org,to,box,MASK_MONSTERSOLID,&guard)) {
		if(tr.fraction*step<3.f || !AutoDoor(gameLocal.entities[tr.c.entityNum]))return false;
		floor=tr.endpos;
	}
	return gameLocal.clip.TracePoint(tr,floor+idVec3(0,0,17),floor-idVec3(0,0,31),MASK_SOLID,&guard) && tr.c.normal.z>.59f;
}
}

#include "Squad.inl"

// Reuse the AAS route between decisions. FindPathAroundObstacles is only needed
// for a blocked stride, not for each goal and not on every rendered frame.
bool idAI::EscortMove(idPlayer &player,idEntity *foe,bool &run,escortStride_t &stride,bool &onWatch) {
	using namespace Escort;
	const int now=gameLocal.time;
	const idVec3 org=physicsObj.GetOrigin();
	idVec3 goalAt,sector;float tolerance;
	Assignment duty=Duty(*this,player,foe,goalAt,sector,tolerance);
	const idVec3 leader=player.GetPhysics()->GetOrigin();
	const float gap=(org-leader).LengthSqr();
	const bool follow=(duty==Normal || duty==File || duty==Spread) && !foe && !spawnArgs.GetInt("rp_order") &&
		!spawnArgs.FindKey("rp_passage") && !spawnArgs.FindKey("rp_in_shaft") && !spawnArgs.FindKey("rp_lift") &&
		!spawnArgs.FindKey("rp_approach") && !spawnArgs.GetInt("reprisal_test_desk") && now>=spawnArgs.GetInt("rp_yield_until") &&
		now>=spawnArgs.GetInt("rp_just_fought") && gap>Square(175.f) && player.health>0 && !player.noclip &&
		!player.objectiveSystemOpen && !gameLocal.inCinematic && physicsObj.OnGround() && aas;
	if(!follow) {
		if(spawnArgs.FindKey("rp_walk_sample")) {
			spawnArgs.Delete("rp_walk_sample");spawnArgs.Delete("rp_steer_until");
		}
	} else {
		if(!spawnArgs.FindKey("rp_walk_sample") || (org-spawnArgs.GetVector("rp_walk_sample")).LengthSqr()>Square(36.f)) {
			spawnArgs.SetVector("rp_walk_sample",org);spawnArgs.SetInt("rp_progress",now);spawnArgs.SetInt("rp_repath",now+1790);
		}
		if(now>=spawnArgs.GetInt("rp_repath") && player.GetPhysics()->HasGroundContacts() && !PlayerLift(player)) {
			spawnArgs.SetInt("rp_repath",now+1360);
			idVec3 at;
			if(now-spawnArgs.GetInt("rp_progress")>8400 && gap>Square(414.f) && OutOfView(player,org) &&
			   !player.spawnArgs.FindKey("rp_play") && !player.spawnArgs.FindKey("rp_sit_id") &&
			   !player.spawnArgs.GetBool("rp_trail_active") && !gameLocal.GetCamera() &&
			   Arrival(player,spawnArgs.GetInt("rp_escort"),at) && OutOfView(player,at)) {
				aasPath_t route;
				const int here=PointReachableAreaNum(org),there=PointReachableAreaNum(at);
				if(here && there && PathToGoal(route,here,org,there,at) &&
				   route.type!=PATHTYPE_JUMP && route.type!=PATHTYPE_WALKOFFLEDGE) {
					SetOrigin(at);physicsObj.SetLinearVelocity(vec3_origin);
					for(const char *k:{"rp_next_step","rp_nav_kind","rp_path_at","rp_walk_sample","rp_steer_until"})spawnArgs.Delete(k);
					if(g_debugDamage.GetBool())gameLocal.Printf("Field regroup %s at %s\n",GetName(),at.ToString(1));
					return false;
				}
			}
			if(TrailDetour(*this,player,at)) {
				spawnArgs.SetVector("rp_steer",at);spawnArgs.SetInt("rp_steer_until",now+1240);
				if(g_debugDamage.GetBool())gameLocal.Printf("Field trail %s via %s\n",GetName(),at.ToString(1));
			}
		}
		if(now<spawnArgs.GetInt("rp_steer_until")) {
			goalAt=spawnArgs.GetVector("rp_steer");tolerance=11;duty=Breadcrumb;
			if((org-goalAt).LengthSqr()<Square(12.f))spawnArgs.Delete("rp_steer_until");
		}
	}
	const bool directed=duty!=Normal;
	if(int(duty)!=spawnArgs.GetInt("rp_duty")) {
		spawnArgs.SetInt("rp_duty",int(duty));spawnArgs.Delete("rp_next_step");spawnArgs.Delete("rp_path_at");
		if(g_debugDamage.GetBool())gameLocal.Printf("Escort duty %s %d\n",GetName(),int(duty));
	}
	const bool pushed=now<spawnArgs.GetInt("rp_away_until") && now<spawnArgs.GetInt("rp_yield_until");
	const bool approaching=directed || (!pushed && spawnArgs.FindKey("rp_approach"));
	const idVec3 lead=directed?goalAt:approaching?spawnArgs.GetVector("rp_approach"):player.GetPhysics()->GetOrigin();
	const float dz=idMath::Fabs(lead.z-org.z);
	idVec3 towards=lead-org;towards.z=0;
	const float dist=towards.Normalize();
	if(dist<.1f)towards=-viewAxis[0];
	auto face=[&](const idVec3 &dir,float speed) {
		const float yaw=viewAxis[0].ToYaw();
		const float turn=idMath::AngleNormalize180(dir.ToYaw()-yaw);
		const float limit=gameLocal.msec*speed;
		Event_SetAngles(idAngles(0,yaw+idMath::ClampFloat(-limit,limit,turn),0));
		return idMath::Fabs(turn);
	};
	if(now<spawnArgs.GetInt("rp_reply_end") && StoryVoice(player,now)) {
		StopSound(SND_CHANNEL_VOICE,false);
		spawnArgs.Delete("rp_reply_end");spawnArgs.Delete("rp_reply_face");
	}
	if(!aas || dist>2300 || gameLocal.inCinematic || player.objectiveSystemOpen ||
	   player.health<=0 || player.spectating || player.noclip || !physicsObj.OnGround())return false;
	if(directed && dist<=tolerance && dz<35.f) {
		spawnArgs.Delete("rp_nav_kind");spawnArgs.Delete("rp_next_step");spawnArgs.Delete("rp_path_at");
		if(!foe && sector.LengthSqr()>.01f) {
			face(sector,.36f);onWatch=duty!=Wait && duty!=CheckBody && duty!=Examine && duty!=RestSeat && duty!=LeanWall;
		}
		return false;
	}
	const bool makeRoom=!approaching && now<spawnArgs.GetInt("rp_yield_until");
	const bool talking=!directed && !makeRoom && !foe && now<spawnArgs.GetInt("rp_reply_face") && dist<128 && dz<58;
	if(talking && dist>43) {
		face(towards,.245f);
		spawnArgs.Delete("rp_nav_kind");spawnArgs.Delete("rp_next_step");
		return false;
	}
	const int last=spawnArgs.GetInt("rp_nav_kind");
	const bool moving=last==Follow;
	const idVec3 velocity=player.GetPhysics()->GetLinearVelocity();
	const bool sprint=!approaching && !foe && velocity.ToVec2().LengthSqr()>Square(176.f) && velocity*towards>75.f;
	const bool addressed=!foe && dist<76 && (-towards*player.viewAngles.ToForward())>.8f &&
	                     player.GetPhysics()->GetLinearVelocity().LengthSqr()<Square(14.f);
	const bool close=dz<58 && dist<((talking||addressed)?40.f:54.f);
	const bool passed=dz<55 && dist<115 && dist>15 && (-towards*player.viewAngles.ToForward())>.93f &&
	                  player.GetPhysics()->GetLinearVelocity()*towards<-48.f;
	const bool lane=foe && (spawnArgs.GetInt("rp_lane_blocked")>now ||
		PlayerInLane(GetEyePosition(),foe->GetPhysics()->GetAbsBounds().GetCenter(),player,27.f));
	const bool retreat=foe && (!foe->spawnArgs.GetBool("rp_rescue_attacker") || spawnArgs.GetInt("reprisal_test_desk")) &&
		(foe->GetPhysics()->GetOrigin()-org).LengthSqr()<Square(health<33?123.f:79.f) &&
		now>=spawnArgs.GetInt("rp_back_after");
	// Step out of the return lane as soon as the last riser clears.
	// Waiting for contact leaves no room to turn in a tight stairwell.
	const int landingTime=spawnArgs.GetInt("rp_stair_until")-now;
	const bool clearStairs=landingTime>2800 && !foe && !last && dz<20.f && dist<122.f;
	Plan plan=Rest;
	if(approaching)plan=Follow;
	else if(makeRoom || close || passed || clearStairs) plan=Yield;
	else if(dist>415 || (sprint && dist>(moving?78.f:95.f)) || (foe && dist>268 && dz>95))plan=Follow;
	else if(!foe && now<spawnArgs.GetInt("rp_clear_exit") && dist>78.f)plan=Follow;
	else if(lane)plan=OpenLane;
	else if(retreat)plan=BreakContact;
	else if(!foe && (dist>(moving?89.f:120.f) || dz>62))plan=Follow;
	// Commit to a short lateral step rather than pivoting every time the
	// player crosses the ray. Never finish a sidestep through the player.
	if(plan==Rest && last>=Yield && last<=BreakContact && now<spawnArgs.GetInt("rp_side_until") &&
	   spawnArgs.FindKey("rp_next_step"))plan=static_cast<Plan>(last);
	// The player's facing defines the sectors. A gentle sweep covers side
	// doors without snapping to small changes of view. Leave Talk, evasive
	// steps, ladder approaches and active targets in control of their poses.
	const bool rear=spawnArgs.GetBool("rp_rear");
	const bool quiet=!foe && !talking && !approaching && !spawnArgs.GetInt("reprisal_test_desk") &&
		dz<58.f && now>=spawnArgs.GetInt("rp_clear_exit") && now>=spawnArgs.GetInt("rp_just_fought")-4160;
	if(plan==Rest) {
		if(quiet) {
			const float scan=(rear?27.f:18.f)*idMath::Sin(now*.00121f+(rear?0.f:1.55f));
			const idVec3 patrol=idAngles(0,player.viewAngles.yaw+(rear?180.f:0.f)+scan,0).ToForward();
			onWatch=rear;
			face(patrol,.205f);
		}
		if(last) {spawnArgs.Delete("rp_nav_kind");spawnArgs.Delete("rp_next_step");}
		return false;
	}
	if(plan!=last || now>=spawnArgs.GetInt("rp_path_at") ||
	   (directed && (lead-spawnArgs.GetVector("rp_duty_goal")).LengthSqr()>Square(26.f))) {
		if(directed)spawnArgs.SetVector("rp_duty_goal",lead);
		const bool stuck=plan==last && spawnArgs.FindKey("rp_next_step") &&
			(org-spawnArgs.GetVector("rp_path_from")).LengthSqr()<Square(3.f) &&
			now>=spawnArgs.GetInt("rp_path_started")+375;
		int side=spawnArgs.GetInt("rp_side","1");
		if(stuck)side=-side;
		if(plan!=last || stuck)spawnArgs.SetInt("rp_path_started",now);
		spawnArgs.SetInt("rp_nav_kind",plan);
		spawnArgs.SetVector("rp_path_from",org);
		spawnArgs.SetInt("rp_path_at",now+(plan==Follow?(dist>780?335:sprint?104:202):plan==OpenLane || plan==BreakContact?680:296));
		spawnArgs.Delete("rp_next_step");
		const int here=PointReachableAreaNum(org);
		// Floor grates and the lip of the Underground airlock can lie just
		// outside a walk area. A short, checked line is still usable.
		idVec3 axis=towards;
		if(foe && (plan==OpenLane || plan==BreakContact))axis=foe->GetPhysics()->GetOrigin()-org;
		axis.z=0;
		if(axis.Normalize()<.1f)axis=viewAxis[0];
		const idVec3 across(-axis.y,axis.x,0);
		// Give way towards the open landing, not back into the stairs.
		const bool landing=plan==Yield && landingTime>0 && !makeRoom;
		idVec3 away=makeRoom?org-spawnArgs.GetVector("rp_yield_from"):vec3_origin;
		away.z=0;
		if(makeRoom && away.Normalize()<1.f)away=towards;
		const bool backing=makeRoom && pushed;
		if(backing)away=spawnArgs.GetVector("rp_away");
		const idVec3 left(-away.y,away.x,0);
		const float offset=(org-leader)*left;
		// Prefer the nearer edge of the lane when replanning mid-step.
		if(backing && idMath::Fabs(offset)>4.f)side=offset>0?1:-1;
		if(landing && !stuck && plan!=last)
			side=((org-spawnArgs.GetVector("rp_stair_lip"))*across>=0)?1:-1;
		const idVec3 chest=foe?foe->GetPhysics()->GetAbsBounds().GetCenter()+idVec3(0,0,6):vec3_origin;
		bool detoured=false;
		// Near a wall try a nearly lateral step. In single file leave
		// room for a short retreat while the next guard moves clear.
		static const float retreat[]={24.f,24.f,4.f,4.f,56.f,26.f,13.f};
		for(int i=0;i<(backing?7:3);i++) {
			const int sign=i<(backing?4:2)?(i%2?-side:side):0;
			idVec3 goal;
			if(backing) {
				idVec3 step=away*retreat[i]+left*(sign?sign*48.f-offset:0.f);
				goal=org+step;
				const float travel=step.Normalize();
				if(travel<6 || !StrideClear(*this,org,step,travel))continue;
			} else if(makeRoom) {
				goal=org+away*(sign?26.f:49.f)+left*(sign*48.f);
			} else if(plan==Yield)goal=org-towards*(sign?(landing?3.f:26.f):57.f)+across*(sign*53.f);
			else if(plan==OpenLane)goal=org+across*(sign?sign*69.f:side*42.f)+axis*(sign?7.f:-34.f);
			else if(plan==BreakContact)goal=org-axis*56.f+across*(sign*32.f);
			else if(approaching)goal=i==0?lead:lead-towards*22.f+across*(i==1?16.f:-16.f);
			else if(sprint) {
				// Separate shoulders keep a pair from chasing the same point.
				idVec3 forward=velocity;forward.z=0;forward.Normalize();
				const idVec3 flank(-forward.y,forward.x,0.f);
				const float offset=player.spawnArgs.GetInt("rp_squad")==3?(rear?-39.f:39.f):0.f;
				goal=lead-forward*(i==0?40.f:i==1?28.f:0.f)+flank*(i==0?offset:i==1?-offset:0.f);
			}
			else if(now<spawnArgs.GetInt("rp_clear_exit"))goal=lead-towards*(sign?43.f:0.f)+across*(sign*56.f);
			else goal=lead-towards*(sign?62.f:0.f)+across*(sign*42.f);
			if(plan!=Follow) {
				if((goal-lead).LengthSqr()<Square(47.f))continue;
				if(makeRoom && !backing && (goal-spawnArgs.GetVector("rp_yield_from")).ToVec2().LengthSqr()<Square(67.f))continue;
				trace_t floor;
				if(!gameLocal.clip.TracePoint(floor,goal+idVec3(0,0,17),goal-idVec3(0,0,23),MASK_SOLID,this) || floor.c.normal.z<.68f)continue;
				goal=floor.endpos+idVec3(0,0,1);
				if(plan==OpenLane && foe) {
					const idVec3 peek=goal+idVec3(0,0,54);
					trace_t shot;
					if(PlayerInLane(peek,chest,player,26.f) ||
					   (gameLocal.clip.TracePoint(shot,peek,chest,MASK_SHOT_BOUNDINGBOX,this) && shot.c.entityNum!=foe->entityNumber))continue;
				}
			}
			idVec3 next=goal;
			const idVec3 direct=goal-org;
			bool straight=idMath::Fabs(direct.z)<15 && direct.LengthSqr()<Square(335.f);
			if(straight) {
				idBounds shoulders=physicsObj.GetBounds();
				shoulders[0].z+=11.f;
				trace_t laneTrace;
				straight=!gameLocal.clip.TraceBounds(laneTrace,org,goal,shoulders,MASK_MONSTERSOLID,this);
			}
			if(!straight) {
				const int there=PointReachableAreaNum(goal);
				aasPath_t path;
				if(!here || !there || !PathToGoal(path,here,org,there,goal) ||
				   path.type==PATHTYPE_JUMP || path.type==PATHTYPE_WALKOFFLEDGE)continue;
				next=path.moveGoal;
			}
			idVec3 dir=next-org;dir.z=0;
			float len=dir.Normalize();
			if(len<6 || (plan==Follow && len<12 && (dir*towards)<.2f))continue;
			if(plan!=Follow && (dir*(goal-org)<1 || len>112))continue;
			if((stuck && !detoured) || !StrideClear(*this,org,dir,Min(34.f,len))) {
				if(detoured)continue;
				detoured=true;
				obstaclePath_t pathAround;
				if(!FindPathAroundObstacles(&physicsObj,aas,NULL,org,next,pathAround))continue;
				next=pathAround.seekPos;
				dir=next-org;dir.z=0;len=dir.Normalize();
				if(len<5 || !StrideClear(*this,org,dir,Min(25.f,len)))continue;
			}
			// A coarsely sampled route must not run across a drop between
			// navigation updates, even if the far end of the step has floor.
			if(len>28.f) {
				trace_t ledge;
				const idVec3 midpoint=org+dir*16.f;
				if(!gameLocal.clip.TracePoint(ledge,midpoint+idVec3(0,0,14),midpoint-idVec3(0,0,31),MASK_SOLID,this) ||
				   ledge.c.normal.z<.59f)continue;
			}
			spawnArgs.SetVector("rp_next_step",next);
			spawnArgs.SetInt("rp_side",sign?sign:side);
			if(plan==BreakContact)spawnArgs.SetInt("rp_back_after",now+2450);
			if(plan!=Follow && plan!=last) {
				const int until=now+(landing?950:plan==OpenLane?255:470);
				spawnArgs.SetInt("rp_side_until",until);
				if(landing)spawnArgs.SetInt("rp_path_at",until);
			}
			if(g_debugDamage.GetBool())gameLocal.Printf("Escort step %s kind %d side %d to %s\n",GetName(),int(plan),sign,next.ToString(1));
			break;
		}
	}
	if(!spawnArgs.FindKey("rp_next_step"))return false;
	idVec3 front=spawnArgs.GetVector("rp_next_step")-org; front.z=0;
	const float length=front.Normalize();
	if(length<5) {
		if(makeRoom)spawnArgs.Delete("rp_yield_until");
		spawnArgs.Delete("rp_next_step");
		spawnArgs.Delete("rp_side_until");
		spawnArgs.SetInt("rp_path_at",now+40);
		return false;
	}
	// Step out with the pistol/SMG still trained on the threat, instead
	// of chasing the waypoint in a loop around the player.
	if(foe && (plan==OpenLane || plan==BreakContact || duty==Withdraw || duty==Peek || duty==HideSpot)) {
		idVec3 aim=foe->GetPhysics()->GetOrigin()-org; aim.z=0;
		if(aim.Normalize()>1.f) {
			if((plan==BreakContact || duty==Withdraw || duty==HideSpot) && (aim*front)<-.55f) {
				stride=ESCORT_BACK;
				return face(aim,.42f)<35.f;
			}
			const float lateral=front*idVec3(-aim.y,aim.x,0);
			if(idMath::Fabs(lateral)>.65f) {
				stride=lateral>0?ESCORT_LEFT:ESCORT_RIGHT;
				return face(aim,.42f)<35.f;
			}
		}
	}
	if(makeRoom && pushed && front*viewAxis[0]<-.35f) {
		stride=ESCORT_BACK;onWatch=true;
		return face(-front,.50f)<41.f;
	}
	const bool wasRunning=spawnArgs.GetBool("rp_is_running");
	run=duty==Evade || duty==Dodge || duty==Flank || (plan==Follow && (sprint || dist>(wasRunning?136.f:175.f) || (dist>134 && player.GetPhysics()->GetLinearVelocity().LengthSqr()>Square(145.f))));
	if(quiet && rear && plan==Follow && !run && dist<164.f &&
	   player.GetPhysics()->GetLinearVelocity().ToVec2().LengthSqr()<Square(155.f)) {
		const idVec3 sector=idAngles(0,player.viewAngles.yaw+180.f,0).ToForward();
		if(front*sector<-.64f && viewAxis[0]*sector>.12f) {
			onWatch=true;
			stride=ESCORT_BACK;
			return face(-front,.36f)<34.f;
		}
	}
	const float turn=face(front,run ? .45f : .39f);
	return turn<(run?39.f:33.f);
}
