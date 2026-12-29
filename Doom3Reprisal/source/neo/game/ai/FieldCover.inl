// Drill geometry is supplied by the panel. Outside the range an individual
// rifle may only improvise a blind burst over a low, static lip.
void idAI::SquadCall(const char *shader) {
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( !p || gameLocal.inCinematic || gameLocal.time<p->spawnArgs.GetInt("rp_voice_after") ) return;
	const idSoundShader *sound=!idStr::Icmpn(shader,"enpro_",6) ?
		declManager->FindSound(va("rp_possessed_%s",shader+6),false):NULL;
	if ( !sound ) sound=declManager->FindSound(shader,false);
	if ( !sound ) return;
	int length=0;
	if ( !StartSoundShader(sound,SND_CHANNEL_VOICE,0,false,&length) ) return;
	chat_time=Max(chat_time,gameLocal.time+length);
	p->spawnArgs.SetInt("rp_voice_after",gameLocal.time+Max(2120,length+180));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field radio %s by %s\n",sound->GetName(),GetName());
}

static bool UnderRiflePressure(idPlayer &p,const idVec3 &foot,int now) {
	return now-p.spawnArgs.GetInt("rp_cover_mark_ms","-3000")<850 &&
		p.spawnArgs.GetInt("rp_cover_pressure")>=3 &&
		(p.spawnArgs.GetVector("rp_cover_mark")-foot-idVec3(0,0,44)).LengthSqr()<Square(79.f);
}

// Use a remembered line of sight if the soldier has already ducked.
// Never refresh the target through a barrier.
bool idAI::PlanFieldExit(idPlayer &p,const idVec3 &eye) {
	const int now=gameLocal.time;
	const idVec3 foot=physicsObj.GetOrigin();
	trace_t tr;
	if ( now>=spawnArgs.GetInt("rp_move_ready") && now>=p.spawnArgs.GetInt("rp_other_moving") ) {
		// Only switch if the other lip hides the chest but leaves a clear
		// barrel line, and both directions are safe for the actual AI hull.
		const float offsets[]={117,-117,166,-166,89,-89};
		spawnArgs.SetInt("rp_move_ready",now+1020);
		for ( float offset:offsets ) {
			idVec3 end;
			if ( !ShieldPairFloor(foot+viewAxis[1]*offset,end) || idMath::Fabs(end.z-foot.z)>6.f ) continue;
			idVec3 aim=eye-end;
			aim.z=0; aim.Normalize();
			const idVec3 low=end+idVec3(0,0,42);
			if ( !gameLocal.clip.TracePoint(tr,low,low+aim*67,MASK_SOLID,this) || tr.fraction<.45f ||
			     idMath::Fabs(tr.c.normal.z)>.18f ) continue;
			idEntity *e=gameLocal.GetTraceEntity(tr);
			if ( !e || (e!=gameLocal.world && (!e->IsType(idStaticEntity::Type) || e->GetBindMaster() || e->targets.Num())) ) continue;
			const idVec3 top=tr.endpos+aim*5+idVec3(0,0,35);
			if ( !gameLocal.clip.TracePoint(tr,top,top-idVec3(0,0,37),MASK_SOLID,this) ||
			     tr.c.normal.z<.80f || tr.endpos.z-end.z<49 || tr.endpos.z-end.z>63.5f ||
			     gameLocal.clip.TracePoint(tr,end+idVec3(0,0,68),eye,MASK_SOLID,this) ||
			     NearDoor(end) || !ShieldPairWalk(foot,end) ) continue;
			spawnArgs.SetVector("rp_goal",end);
			spawnArgs.SetInt("rp_go_at",now);
			spawnArgs.SetFloat("rp_corner",offset>0?1.f:-1.f);
			spawnArgs.SetInt("rp_move_ready",now+8910);
			p.spawnArgs.SetInt("rp_other_moving",now+1940);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field cover under fire, moving to %s\n",end.ToString(1));
			return true;
		}
	}
	return false;
}

bool idAI::TryLowCover(idPlayer &p) {
	const int now=gameLocal.time;
	if ( !IsCampaignSMGGuard() || !AI_ENEMY_VISIBLE || !AI_ENEMY_IN_FOV ||
	     spawnArgs.GetInt("reprisal_test_desk") || spawnArgs.FindKey("reprisal_pair_peer") || !physicsObj.OnGround() ||
	     !StandardZSecCombat(state) || WaitState() || projectile.GetEntity() || attack.Length() ||
	     !animator.GetAnim("crouch_range_attack_aim") || GetBindMaster() || !allowMove ) return false;
	const bool pressure=UnderRiflePressure(p,physicsObj.GetOrigin(),now);
	if ( now<spawnArgs.GetInt("rp_survey") && !pressure ) return false;
	if ( now<spawnArgs.GetInt("rp_survey_force") ) return false;
	spawnArgs.SetInt("rp_survey_force",now+373);
	spawnArgs.SetInt("rp_survey",now+840+entityNumber%5*99);
	const idVec3 foot=physicsObj.GetOrigin(),forward=viewAxis[0], eye=p.GetEyePosition();
	idVec3 dir=eye-foot;
	const float range=dir.Normalize();
	if ( range<205 || range>710 || dir*forward<.93f || NearDoor(foot) ) return false;
	const idVec3 from=foot+idVec3(0,0,42);
	trace_t tr;
	if ( !pressure || !PlanFieldExit(p,eye) ) {
		gameLocal.clip.TracePoint(tr,from,from+forward*61,MASK_SOLID,this);
		idEntity *e=tr.fraction<1.f?gameLocal.GetTraceEntity(tr):NULL;
		if ( !e || (e!=gameLocal.world && (!e->IsType(idStaticEntity::Type) || e->GetBindMaster() || e->targets.Num())) ||
		     tr.fraction<.50f || idMath::Fabs(tr.c.normal.z)>.17f ) return false;
		const idVec3 above=tr.endpos+forward*6+idVec3(0,0,36);
		gameLocal.clip.TracePoint(tr,above,above-idVec3(0,0,37),MASK_SOLID,this);
		if ( tr.fraction>=1.f || tr.c.normal.z<.84f || tr.endpos.z-foot.z<51.f || tr.endpos.z-foot.z>63.f ) return false;
		if ( gameLocal.clip.TracePoint(tr,foot+idVec3(0,0,68),eye,MASK_SOLID,this) ) return false;
	}
	spawnArgs.SetInt("rp_survey",now+9400);
	spawnArgs.SetInt("rp_survey_force",now+2370);
	spawnArgs.SetInt("reprisal_guard",3);
	spawnArgs.SetBool("rp_blind_only",true);
	spawnArgs.SetVector("rp_memory",eye-idVec3(0,0,7));
	spawnArgs.SetInt("rp_seen",now);
	return UpdateRifleCover();
}

bool idAI::FieldCoverMove(idPlayer &p,int stage) {
	const bool back=stage==RP_COVER_RETREAT;
	const int now=gameLocal.time;
	const int start=spawnArgs.GetInt(back?"rp_back":"rp_sprint");
	const float duration=Max(1,spawnArgs.GetInt("rp_until")-start);
	const float t=idMath::ClampFloat(0,1,(now-start)/duration);
	const float dt=MS2SEC(gameLocal.msec);
	const idVec3 from=spawnArgs.GetVector("rp_start"), end=spawnArgs.GetVector("rp_goal");
	const idVec3 at=physicsObj.GetOrigin();
	const float side=spawnArgs.GetFloat("rp_corner");
	// Quadratic arc clears the first crate before cutting across the lane.
	// Ease the foot plant at both ends, with the torso leading the turn.
	const float u=t-.11f*idMath::Sin(2.f*idMath::PI*t);
	const bool campaign=spawnArgs.GetBool("rp_blind_only");
	const idVec3 control=back || campaign?(from+end)*.5f:idVec3(from.x+3,side*226,from.z);
	const idVec3 next=from*Square(1-u)+control*(2*u*(1-u))+end*Square(u);
	idVec3 tangent=(control-from)*(1-u)+(end-control)*u;
	const float laneYaw=((campaign?spawnArgs.GetVector("rp_memory"):idVec3(110,0,1))-end).ToYaw();
	const float targetYaw=back?(p.GetEyePosition()-at).ToYaw():t>.76f?laneYaw:tangent.ToYaw();
	const float turn=dt*(back?148.f:413.f);
	current_yaw=idMath::AngleNormalize180(current_yaw+idMath::ClampFloat(-turn,turn,idMath::AngleDelta(targetYaw,current_yaw)));
	ideal_yaw=current_yaw;
	viewAxis=idAngles(0,current_yaw,0).ToMat3();
	idVec3 delta=next-at;
	delta.z=0;
	delta.Truncate((back?118.f:201.f)*dt);
	const float speed=delta.Length()/Max(.001f,dt);
	const int channel=back?ANIMCHANNEL_LEGS:ANIMCHANNEL_ALL;
	idAnimBlend *legs=animator.CurrentAnim(channel);
	const idAnim *stride=animator.GetAnim(legs->AnimNum());
	const float travel=stride && stride->Length()>0?1000.f*stride->TotalMovementDelta().Length()/stride->Length():0.f;
	const float pace=idMath::ClampFloat(.22f,1.82f,speed/(travel>19.f?travel:back?56.f:126.f));
	legs->SetPlaybackRate(now,back?-pace:pace);
	if ( back && now>=spawnArgs.GetInt("rp_trigger") && t<.86f && AI_ENEMY_VISIBLE ) {
		spawnArgs.SetInt("rp_trigger",now+216);
		if ( LaunchProjectile("barrel",&p,true) ) spawnArgs.SetInt("rp_used",spawnArgs.GetInt("rp_used")+1);
	}
	if ( speed>35 && now>=spawnArgs.GetInt("rp_stride") ) {
		StartSound("snd_footstep",SND_CHANNEL_BODY,0,false,NULL);
		spawnArgs.SetInt("rp_stride",now+(back?422:312));
	}
	idVec3 floor;
	if ( !ShieldPairFloor(at+delta,floor) || (at-next).ToVec2().LengthSqr()>Square(29.f) ) {
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field route blocked %s\n",GetName());
		ReleaseRifleCover(); return false;
	}
	physicsObj.SetDelta(delta); physicsObj.ForceDeltaMove(false);
	RunPhysics();
	AI_ONGROUND=physicsObj.OnGround();
	AI_HIT_ENEMY=false;
	if ( t>=1.f ) {
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field arrived %s back=%d at %s gap %.1f\n",
			GetName(),back,physicsObj.GetOrigin().ToString(1),(physicsObj.GetOrigin()-end).LengthFast());
		if ( back || (physicsObj.GetOrigin()-end).ToVec2().LengthSqr()>Square(9.f) ) {
			ReleaseRifleCover();
			return true;
		}
		spawnArgs.Delete("rp_sprint");
		spawnArgs.Delete("rp_goal");
		if ( campaign ) {
			const idVec3 look=physicsObj.GetOrigin()+idVec3(0,0,66);
			trace_t check;
			if ( !gameLocal.clip.TracePoint(check,look,p.GetEyePosition(),MASK_OPAQUE,this) ) {
				spawnArgs.SetVector("rp_memory",p.GetEyePosition()-idVec3(0,0,7));
				spawnArgs.SetInt("rp_seen",now);
			} else if ( now-spawnArgs.GetInt("rp_seen")>3000 ) {
				ReleaseRifleCover();
				return true;
			}
		} else spawnArgs.Delete("rp_memory");
		spawnArgs.SetInt("rp_lost",now+5800);
		RifleCoverStage(RP_COVER_DOWN);
	}
	return true;
}

