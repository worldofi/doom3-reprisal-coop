// Contextual behaviour only for living, recruited marines.
static void ReleaseSeat(idAI &g) {
	idDict &s=g.spawnArgs;
	if(s.FindKey("rp_seated") && !s.FindKey("rp_get_up")) {
		s.SetInt("rp_get_up",gameLocal.time);s.SetInt("rp_seat_age",Min(990,gameLocal.time-s.GetInt("rp_seated")));
	}
	s.Delete("rp_take_seat");s.Delete("rp_sip_at");s.Delete("rp_sip_sound");
}
static bool ChairFree(idAI &g,idAI *mate,idPlayer &p,idEntity &prop,const idVec3 &base) {
	const int key=gameLocal.GetSpawnId(&prop);
	if(prop.IsHidden() || prop.GetBindMaster() || key==p.spawnArgs.GetInt("rp_sit_id"))return false;
	if(Ready(mate) && (key==mate->spawnArgs.GetInt("rp_take_seat") ||
	   (mate->spawnArgs.FindKey("rp_seated") && (mate->spawnArgs.GetVector("rp_seat_base")-base).LengthSqr()<Square(42.f))))return false;
	const auto *ph=prop.GetPhysics();
	if(ph->GetAxis()[2].z<.97f || ph->GetLinearVelocity().LengthSqr()>Square(3.f) ||
	   (base-ph->GetOrigin()).LengthSqr()>Square(3.f))return false;
	idEntity *hit[16];
	const int count=gameLocal.clip.EntitiesTouchingBounds(idBounds(base-idVec3(10,10,-23),base+idVec3(10,10,57)),
	                  CONTENTS_BODY|CONTENTS_CORPSE,hit,16);
	for(int i=0;i<count;i++)if(hit[i] && hit[i]!=&g && hit[i]!=&prop && !hit[i]->IsHidden() &&
	    (hit[i]->IsType(idActor::Type) || hit[i]->IsType(idAFEntity_Base::Type)))return false;
	return true;
}
static void ChooseSeat(idAI &g,idAI *mate,idPlayer &p) {
	idDict &s=g.spawnArgs;
	const idVec3 bed=p.spawnArgs.GetVector("rp_sit_target"),org=g.GetPhysics()->GetOrigin();
	const idVec3 up(0,0,1);
	float best=1e8f;
	for(idEntity *e=gameLocal.spawnedEntities.Next();e;e=e->spawnNode.Next()) {
		if(!e->IsType(idStaticEntity::Type) && !e->IsType(idMoveable::Type))continue;
		const idVec3 base=e->GetPhysics()->GetOrigin();
		if((base-bed).LengthSqr()>Square(218.f) || idMath::Fabs(base.z-org.z)>10.f)continue;
		const char *model=e->spawnArgs.GetString("model");
		const bool bench=idStr::FindText(model,"/modseat.",false)>=0;
		const bool kitchen=idStr::FindText(model,"/kitchenchair.",false)>=0;
		const bool tall=idStr::FindText(model,"/chair1.",false)>=0 || idStr::FindText(model,"/chair5.",false)>=0;
		if(!bench && !kitchen && !tall && idStr::FindText(model,"/chair2.",false)<0)continue;
		if(!ChairFree(g,mate,p,*e,base))continue;
		idVec3 front=-e->GetPhysics()->GetAxis()[1];front.z=0;front.Normalize();
		const idVec3 pad=base+up*(bench?20.1f:kitchen?22.5f:tall?26.2f:20.f)+front*3.f;
		if((pad-bed).LengthSqr()<Square(35.f))continue;
		idVec3 at=base+front*(bench?38.f:41.f);
		const float cost=(at-org).LengthSqr()+.27f*(pad-bed).LengthSqr();
		if(cost>=best || (at-p.GetPhysics()->GetOrigin()).LengthSqr()<Square(45.f))continue;
		trace_t tr;
		if(!gameLocal.clip.TracePoint(tr,at+up*10,at-up*13,MASK_SOLID,&g) || tr.c.normal.z<.85f)continue;
		at=tr.endpos+up*.4f;
		const idBounds box(idVec3(-17,-17,1),idVec3(17,17,71));
		if(gameLocal.clip.TraceBounds(tr,at,at+up,box,MASK_MONSTERSOLID,&g) ||
		   !EyeLine(at+up*42,pad+up*15,&g) || !EyeLine(g.GetEyePosition(),pad+up*29,&g))continue;
		if(Ready(mate) && mate->spawnArgs.FindKey("rp_take_seat") && (at-mate->spawnArgs.GetVector("rp_aisle")).LengthSqr()<Square(47.f))continue;
		best=cost;
		s.SetInt("rp_take_seat",gameLocal.GetSpawnId(e));s.SetVector("rp_aisle",at);
		s.SetVector("rp_seat_look",front);s.SetVector("rp_pad",pad);s.SetVector("rp_seat_base",base);
		s.SetInt("rp_seat_until",gameLocal.time+5800);
	}
}
static bool ASeat(idAI &g,idAI *mate,idPlayer &p,idVec3 &goal,idVec3 &look,float &radius) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time;
	if(!p.spawnArgs.FindKey("rp_sit_id") || p.spawnArgs.FindKey("rp_sit_lift") || s.FindKey("rp_get_up"))return false;
	if(!s.FindKey("rp_take_seat") && now>=s.GetInt("rp_chair_scan")) {
		s.SetInt("rp_chair_scan",now+2250);ChooseSeat(g,mate,p);
	}
	if(!s.FindKey("rp_take_seat"))return false;
	idEntityPtr<idEntity> ref;ref.SetSpawnId(s.GetInt("rp_take_seat"));
	idEntity *chair=ref.GetEntity();
	if(!chair || (!s.FindKey("rp_seated") && now>=s.GetInt("rp_seat_until")) ||
	   !ChairFree(g,mate,p,*chair,s.GetVector("rp_seat_base"))) {ReleaseSeat(g);return false;}
	goal=s.GetVector("rp_aisle");look=s.GetVector("rp_seat_look");radius=10;
	const idVec3 org=g.GetPhysics()->GetOrigin();
	if((org-goal).LengthSqr()<Square(11.f) && look*g.viewAxis[0]>.996f && !s.FindKey("rp_seated")) {
		s.SetInt("rp_seated",now);
		const idVec3 pad=s.GetVector("rp_pad");
		s.SetVector("rp_seat_local",(pad-org)*g.viewAxis.Transpose());
		s.SetInt("rp_cup_due",now+1600+s.GetInt("rp_escort")*530);
		if(g_debugDamage.GetBool())gameLocal.Printf("Field seated %s %s\n",g.GetName(),chair->GetName());
	}
	if(s.FindKey("rp_seated")) {
		if((org-goal).LengthSqr()>Square(18.f)){ReleaseSeat(g);return false;}
		goal=org;
		if(now-s.GetInt("rp_seated")<260)s.SetVector("rp_seat_local",(s.GetVector("rp_pad")-org)*g.viewAxis.Transpose());
		if(s.FindKey("rp_sip_sound") && now>=s.GetInt("rp_sip_sound")) {
			s.Delete("rp_sip_sound");
			g.StartSoundShader(declManager->FindSound("rp_site_swallow",false),SND_CHANNEL_BODY,0,false,NULL);
		}
		if(now>=s.GetInt("rp_cup_due") && !s.FindKey("rp_sip_at") &&
		   (now<s.GetInt("rp_java_until") || (p.spawnArgs.GetInt("rp_refresh")==1 && p.spawnArgs.GetInt("rp_coffee_left")>0))) {
			s.SetInt("rp_sip_at",now);s.SetInt("rp_cup_due",now+60000);s.SetInt("rp_sip_sound",now+1030);
			if(g_debugDamage.GetBool())gameLocal.Printf("Field coffee break %s\n",g.GetName());
		}
	}
	return true;
}
static bool InspectBody(idAI &g,idAI *mate,idPlayer &p,idVec3 &goal,idVec3 &look,float &radius) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time;
	const idVec3 org=g.GetPhysics()->GetOrigin();
	if(now>=s.GetInt("rp_body_scan") && now>=s.GetInt("rp_body_end")) {
		s.SetInt("rp_body_scan",now+1460);
		idEntity *nearby[64];
		const int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(org).Expand(186),CONTENTS_CORPSE|CONTENTS_BODY,nearby,64);
		for(int j=0;j<n;j++) {
			idEntity *e=nearby[j];
			if(!e || e==&g || e==&p || e==mate || e->IsHidden() || e->spawnArgs.FindKey("rp_examined") ||
			   (!e->IsType(idAFEntity_Base::Type) && !e->IsType(idActor::Type)) || e->spawnArgs.GetInt("rp_escort"))continue;
			const char *model=e->spawnArgs.GetString("model"),*def=e->GetEntityDefName();
			if(e->IsType(idActor::Type) && e->health>0)continue;
			if(idStr::FindText(def,"marine",false)<0 && idStr::FindText(model,"marine",false)<0 &&
			   idStr::FindText(def,"security",false)<0 && idStr::FindText(def,"ragdoll_zsec",false)<0)continue;
			const idVec3 pos=e->GetPhysics()->GetAbsBounds().GetCenter();
			if((pos-p.GetPhysics()->GetOrigin()).LengthSqr()>Square(158.f) || idMath::Fabs(pos.z-org.z)>38.f ||
			   !EyeLine(g.GetEyePosition(),pos,&g))continue;
			idVec3 aim=org-pos;aim.z=0;aim.Normalize();
			idVec3 stop=pos+aim*49.f;stop.z=org.z;
			if((pos-org).LengthSqr()<Square(69.f))stop=org;
			else if(!ClearGround(g,org,stop))continue;
			e->spawnArgs.SetBool("rp_examined",true);s.SetInt("rp_body_end",now+3280);
			s.SetVector("rp_body_stop",stop);s.SetVector("rp_body_at",pos);
			if(g_debugDamage.GetBool())gameLocal.Printf("Field inspect body %s %s\n",g.GetName(),e->GetName());
			break;
		}
	}
	if(now>=s.GetInt("rp_body_end"))return false;
	goal=s.GetVector("rp_body_stop");look=s.GetVector("rp_body_at")-org;look.z=0;look.Normalize();radius=14;
	if((goal-org).LengthSqr()<Square(16.f))s.SetInt("rp_study",now+180);
	return true;
}
static Assignment Leisure(idAI &g,idAI *mate,idPlayer &p,idVec3 &goal,idVec3 &look,float &radius) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time;
	if(s.FindKey("rp_passage") || s.FindKey("rp_lift") || now<s.GetInt("rp_just_fought") ||
	   now<s.GetInt("rp_pressure") || now<s.GetInt("rp_stair_until") || now<s.GetInt("rp_breach_end") ||
	   now<s.GetInt("rp_cover_mate") || Reloading(g) || !g.GetPhysics()->HasGroundContacts() ||
	   (g.GetPhysics()->GetOrigin()-p.GetPhysics()->GetOrigin()).LengthSqr()>Square(303.f))return Normal;
	if(ASeat(g,mate,p,goal,look,radius))return RestSeat;
	if(p.spawnArgs.FindKey("rp_sit_id") || p.GetPhysics()->GetLinearVelocity().LengthSqr()>Square(28.f) ||
	   now<s.GetInt("rp_reply_face") || now<p.spawnArgs.GetInt("rp_file_end"))return Normal;
	if(InspectBody(g,mate,p,goal,look,radius))return Examine;
	if(s.FindKey("rp_wall_side") && now-s.GetInt("rp_wall_since")<4980 && (g.GetPhysics()->GetOrigin()-p.GetPhysics()->GetOrigin()).LengthSqr()<Square(122.f)) {
		look=s.GetVector("rp_lean_axis");return LeanWall;
	}
	return Normal;
}
static void Chatter(idAI &g,idAI *mate,idPlayer &p) {
	if(!Ready(mate) || StoryVoice(p,gameLocal.time))return;
	const int now=gameLocal.time;
	idDict &s=g.spawnArgs,&a=p.spawnArgs;
	const idDict &m=mate->spawnArgs;
	if((g.GetPhysics()->GetOrigin()-mate->GetPhysics()->GetOrigin()).LengthSqr()>Square(249.f) ||
	   now<m.GetInt("rp_just_fought") || m.GetInt("reprisal_escort_target") || now<m.GetInt("rp_reply_end") ||
	   now<a.GetInt("rp_voice_after") || now<s.GetInt("rp_reply_end") || now<s.GetInt("rp_react_lock"))return;
	if(!a.FindKey("rp_chat_next"))a.SetInt("rp_chat_next",now+29250);
	if(now>=a.GetInt("rp_chat_next") && s.GetInt("rp_escort")==1 && g.CanSee(mate,false)) {
		const int pair=a.GetInt("rp_chat_pair")^1;
		a.SetInt("rp_chat_pair",pair);a.SetInt("rp_chat_next",now+57000+gameLocal.random.RandomInt(32000));
		const int ms=Speak(g,p,pair?"enpro_give_status":"enpro_do_u_see");
		if(ms>0) {
			mate->spawnArgs.SetInt("rp_answer_at",Max(a.GetInt("rp_voice_after"),now+ms+560));
			s.SetInt("rp_chat_face",now+ms+1750);
			if(g_debugDamage.GetBool())gameLocal.Printf("Field chat question %d\n",pair);
		}
	}
	const int at=s.GetInt("rp_answer_at");
	if(at && now>=at) {
		s.Delete("rp_answer_at");
		if(now-at<2700 && g.CanSee(mate,false)) {
			const int ms=Speak(g,p,a.GetBool("rp_chat_pair")?"voc_im_armed_and_ready":"voc_negative");
			s.SetInt("rp_chat_face",now+ms);
			if(g_debugDamage.GetBool())gameLocal.Printf("Field chat reply %dms\n",ms);
		}
	}
}

static void LifeTick(idAI &g,idPlayer &p,bool stepping,bool fight,Assignment duty) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time;
	idAI *mate=Companion(3-s.GetInt("rp_escort"));
	const idVec3 org=g.GetPhysics()->GetOrigin(),eye=g.GetEyePosition();
	if(duty!=RestSeat && s.FindKey("rp_take_seat"))ReleaseSeat(g);
	if(s.FindKey("rp_get_up") && (fight || now-s.GetInt("rp_get_up")>710)) {
		s.Delete("rp_get_up");s.Delete("rp_seated");
	}
	const bool nearPlayer=(org-p.GetPhysics()->GetOrigin()).LengthSqr()<Square(420.f);
	const bool safe=nearPlayer && !fight && !gameLocal.inCinematic && !p.objectiveSystemOpen && now>=s.GetInt("rp_just_fought") &&
	    now>=s.GetInt("rp_pressure") && now>=s.GetInt("rp_reply_face") && !Reloading(g) && !s.FindKey("rp_passage") &&
	    (duty==Normal || duty==Wait || duty==RestSeat || duty==File || duty==Mouth || duty==Spread || duty==LeanWall);
	if(!safe || stepping) {
		if(s.FindKey("rp_resting")) {s.Delete("rp_resting");s.Delete("rp_idle_action");s.Delete("rp_wall_side");}
	} else if(!s.FindKey("rp_resting")) {
		s.SetInt("rp_resting",now);s.SetInt("rp_look_gear",now+6280+s.GetInt("rp_escort")*970);
		s.SetInt("rp_wall_check",now+10800);s.SetInt("rp_chat_scan",now+700);
	}
	const idDict &w=p.spawnArgs;
	const int blast=w.GetInt("rp_blast_tick","-9999"),noise=w.GetInt("rp_noise_tick","-9999");
	if(blast>s.GetInt("rp_heard_blast") && now-blast<540) {
		s.SetInt("rp_heard_blast",blast);
		const idVec3 at=w.GetVector("rp_blast_source");
		if((eye-at).LengthSqr()<Square(474.f)) {
			s.SetVector("rp_heard",at);s.SetInt("rp_attention",now+1380);
			if((eye-at).LengthSqr()<Square(261.f) && EyeLine(eye,at,&g))s.SetInt("rp_shield_face",now);
			if(g_debugDamage.GetBool())gameLocal.Printf("Field blast %s brace%d\n",g.GetName(),s.GetInt("rp_shield_face")==now);
		}
	}
	if(noise>s.GetInt("rp_heard_noise") && now-noise<440 && now>=s.GetInt("rp_attention")) {
		s.SetInt("rp_heard_noise",noise);
		const idVec3 at=w.GetVector("rp_noise_source");
		if((eye-at).LengthSqr()<Square(528.f) && (eye-at).LengthSqr()>Square(25.f)) {
			const int kind=w.GetInt("rp_noise_kind");
			s.SetVector("rp_heard",at);s.SetInt("rp_attention",now+(kind==1?910:1820));
			if(kind==SquadNoise::Glass)s.SetInt("rp_glass_start",now);
			if(kind==SquadNoise::Power)s.SetInt("rp_dark_start",now);
			if(g_debugDamage.GetBool())gameLocal.Printf("Field noise %s type%d\n",g.GetName(),kind);
		}
	}
	if(safe && !stepping && !s.FindKey("rp_seated") && now>=s.GetInt("rp_attention")) {
		if(now>=s.GetInt("rp_look_gear")) {
			const bool wipe=s.GetBool("rp_bloodied") && now>=s.GetInt("rp_wipe_after");
			const int action=wipe?3:s.GetInt("rp_gear_cycle")%2+1;
			if(wipe)s.SetInt("rp_wipe_after",now+64000);
			else s.SetInt("rp_gear_cycle",s.GetInt("rp_gear_cycle")+1);
			s.SetInt("rp_idle_action",action);s.SetInt("rp_idle_since",now);
			s.SetInt("rp_look_gear",now+14500+gameLocal.random.RandomInt(6700));
			if(g_debugDamage.GetBool())gameLocal.Printf("Field idle %s action%d\n",g.GetName(),action);
		}
		if(now>=s.GetInt("rp_wall_check") && !s.FindKey("rp_passage")) {
			s.SetInt("rp_wall_check",now+5700);s.Delete("rp_wall_side");
			for(int side:{1,-1}) {
				const idVec3 shoulder=org+idVec3(0,0,49);
				trace_t tr;
				if(!gameLocal.clip.TracePoint(tr,shoulder,shoulder+g.viewAxis[1]*(side*25.f),MASK_SOLID,&g) ||
				   idMath::Fabs(tr.c.normal.z)>.1f || tr.c.normal*g.viewAxis[1]*side>-.84f)continue;
				idEntity *e=gameLocal.entities[tr.c.entityNum];
				if(e && (e==gameLocal.world || e->IsType(idStaticEntity::Type)) && !e->GetRenderEntity()->gui[0]) {
					s.SetInt("rp_wall_side",side);s.SetInt("rp_wall_since",now);s.SetVector("rp_lean_axis",g.viewAxis[0]);
					if(g_debugDamage.GetBool())gameLocal.Printf("Field lean %s\n",g.GetName());
					break;
				}
			}
		}
	}
	if(safe && now>=s.GetInt("rp_chat_scan")) {s.SetInt("rp_chat_scan",now+380);Chatter(g,mate,p);}
	if(stepping && now>=s.GetInt("rp_foot_test")) {
		s.SetInt("rp_foot_test",now+127);
		const idVec3 up(0,0,1),from=org+g.viewAxis[0]*22;
		trace_t floor;
		if(gameLocal.clip.TracePoint(floor,from+up*23,from-up*4,MASK_SOLID|CONTENTS_CORPSE|CONTENTS_MOVEABLECLIP,&g)) {
			const float h=floor.endpos.z-org.z;
			if(h>3 && h<20) {
				s.SetInt("rp_high_step",now);s.SetFloat("rp_sole_lift",Min(h,11.f));
			}
		}
	}
	if(now<s.GetInt("rp_gaze_tick"))return;
	s.SetInt("rp_gaze_tick",now+51);
	float yaw=0,pitch=0;
	if(!fight && !Reloading(g)) {
		const bool chat=Ready(mate) && now<s.GetInt("rp_chat_face");
		if(now<s.GetInt("rp_attention") || chat) {
			const idVec3 d=(chat?mate->GetEyePosition():s.GetVector("rp_heard"))-eye;
			yaw=idMath::ClampFloat(-60,60,idMath::AngleNormalize180(d.ToYaw()-g.viewAxis[0].ToYaw()));
			pitch=idMath::ClampFloat(-28,34,idMath::AngleNormalize180(d.ToAngles().pitch));
		} else if(duty==Stack || duty==Sweep || duty==Peek)yaw=s.GetInt("rp_escort")==1?32.f:-32.f;
		else if(stepping) {
			// Look around an occluding corner before the shoulders turn.
			const idVec3 to=p.GetPhysics()->GetOrigin()-org;
			yaw=idMath::ClampFloat(-43,43,idMath::AngleNormalize180(to.ToYaw()-g.viewAxis[0].ToYaw()))*.8f;
		} else {
			yaw=24.f*idMath::Sin(now*.00124f+g.entityNumber)+7.f*idMath::Sin(now*.00281f);
			pitch=3.f*idMath::Sin(now*.00083f);
		}
	}
	const float oldYaw=s.GetFloat("rp_head_yaw"),oldPitch=s.GetFloat("rp_head_pitch");
	s.SetFloat("rp_head_yaw",oldYaw+idMath::ClampFloat(-7,7,yaw-oldYaw));
	s.SetFloat("rp_head_pitch",oldPitch+idMath::ClampFloat(-5,5,pitch-oldPitch));
}

