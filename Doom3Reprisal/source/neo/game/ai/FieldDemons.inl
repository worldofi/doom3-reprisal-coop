// Short states only. The normal navigation, claw frame commands and
// damage checks remain authoritative after an evasive step or an approach.
extern void RP_DemoZone(const idVec3 &at,const idVec3 &n,bool arc);
extern void RP_Pinched(idAI &a,const idVec3 &inward);
void idAI::FieldDemo() {
	spawnArgs.Delete("rp_demo_at");
	if ( health<=0 || IsHidden() || !spawnArgs.GetInt("reprisal_test_desk") || !spawnArgs.GetBool("reprisal_response_trial") ) return;
	const int mode=spawnArgs.GetInt("rp_field_mode");
	if(mode>=69 && mode<=73) {
		const idVec3 n=viewAxis[0],org=physicsObj.GetOrigin();
		spawnArgs.Delete("rp_hold_trial");
		if(mode==69) {
			TryImpactReaction(animator.GetJointHandle("ruparm"),49,-n);
		} else if(mode==70) {
			if(!spawnArgs.GetBool("rp_airlift")) {
				spawnArgs.SetBool("rp_airlift",true);
				spawnArgs.SetInt("rp_demo_at",gameLocal.time+89);
				physicsObj.SetLinearVelocity(n*184.f+idVec3(0,0,363));
				animator.PlayAnim(ANIMCHANNEL_ALL,animator.GetAnim("jump_loop"),gameLocal.time,86);
				BeginAttack("melee_impLeapAttack");
				return;
			}
			TryImpactReaction(0,19,-n);
			if(!spawnArgs.GetInt("rp_balance"))EndAttack();
		} else if(mode==71)RP_DemoZone(org+idVec3(0,0,47),n,true);
		else if(mode==72)RP_DemoZone(org+n*58+idVec3(0,0,42),-n,false);
		else RP_Pinched(*this,viewAxis[1]);
		if(g_debugDamage.GetBool())gameLocal.Printf("Field range demo %d balance %d\n",mode,spawnArgs.GetInt("rp_balance"));
		return;
	}
	if((mode>=49 && mode<=53) || (mode>=64 && mode<=68)) { ResponseDemo(mode); return; }
	if(mode>=44 && mode<=48) { DemonTrial(mode); return; }
	if ( (mode>=31 && mode<=33) || (mode>=39 && mode<=41) ) {
		spawnArgs.Delete("rp_hold_trial");
		idPlayer *p=gameLocal.GetLocalPlayer();
		if ( !p || p->health<=0 ) return;
		SetEnemy(p); SetState("state_Combat"); SetWaitState("");
		allowMove=true; allowPain=true;
		StopMove(MOVE_STATUS_DONE);
		SetAnimState(ANIMCHANNEL_LEGS,"Legs_Idle",2);
		SetAnimState(ANIMCHANNEL_TORSO,"Torso_Idle",2);
		if ( mode==31 ) spawnArgs.SetInt("rp_evade_request",gameLocal.time+2800);
		if ( mode>=39 ) {
			animator.Clear(ANIMCHANNEL_ALL,gameLocal.time,70);
			if ( mode==39 ) {
				spawnArgs.SetInt("rp_flush_seen",gameLocal.time);
				spawnArgs.SetBool("rp_flush_stage",true);
			}
			if ( mode==40 ) spawnArgs.SetInt("rp_bank_request",gameLocal.time+1050);
			if ( mode==41 ) spawnArgs.SetInt("rp_salvo_request",gameLocal.time+1050);
		}
		if ( mode==33 ) p->spawnArgs.Delete("reprisal_big_tell_ready");
	}
	if ( mode==42 ) {
		// Send one real projectile through the normal lethal damage path.
		idPlayer *p=gameLocal.GetLocalPlayer();
		if ( !p || health<=0 || health<spawnArgs.GetInt("health") ) return;
		const idVec3 at=physicsObj.GetOrigin()+idVec3(0,0,45);
		const idVec3 from=at+viewAxis[0]*110;
		trace_t check;
		gameLocal.clip.TracePoint(check,from,at,MASK_SHOT_BOUNDINGBOX,p);
		if ( gameLocal.GetTraceEntity(check)!=this ) return;
		idEntity *e=NULL;
		idDict a;
		a.Set("classname","projectile_bullet_machinegun");
		a.SetInt("reprisal_test_desk",spawnArgs.GetInt("reprisal_test_desk"));
		if ( gameLocal.SpawnEntityDef(a,&e) && e && e->IsType(idProjectile::Type) ) {
			idProjectile *round=static_cast<idProjectile*>(e);
			round->Create(p,from,-viewAxis[0]);
			round->Launch(from,-viewAxis[0],vec3_origin);
		}
	}
	if ( mode==34 && hasLaunchers ) {
		spawnArgs.SetInt("remake_launcher_left_hp",0);
		spawnArgs.SetInt("remake_launcher_right_hp",0);
		InitRevenantLaunchers();
		SetWaitState("");
		SetAnimState(ANIMCHANNEL_TORSO,"Torso_Idle",2);
		SetAnimState(ANIMCHANNEL_LEGS,"Legs_Idle",2);
		SetState("state_Combat");
		MoveToEnemy();
	}
	if ( mode==35 ) corpseGore::WoundLivingLimb(*this,2,85,viewAxis[0],"damage_bullet_machinegun");
	if ( mode>=36 && mode<=38 ) corpseGore::FieldTrauma(*this,mode);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field demo %d %s\n",mode,GetName());
}

void idAI::FuelLeak() {
	const int now=gameLocal.time;
	if ( now>=spawnArgs.GetInt("rp_leak") || health<=0 || IsHidden() ) {
		spawnArgs.Delete("rp_leak"); return;
	}
	if ( now<spawnArgs.GetInt("rp_leak_tick") || !gameLocal.world ) return;
	spawnArgs.SetInt("rp_leak_tick",now+113);
	const bool right=spawnArgs.GetInt("rp_leak_side")==4;
	const bool broken=spawnArgs.FindKey("reprisal_broken_cannon")!=NULL;
	const jointHandle_t id=animator.GetJointHandle(broken?(right?"Rloarm":"Lloarm"):(right?"Rmissile":"Lmissile"));
	idVec3 at; idMat3 m;
	if ( id==INVALID_JOINT || !GetJointWorldTransform(id,now,at,m) ) return;
	idVec3 out=viewAxis[1]*(right?-.65f:.65f)+idVec3(0,0,-.79f);
	out.Normalize();
	gameLocal.world->PulseFuel(at+out*3,out);
    if(broken && !g_skipFX.GetBool() && GorePressure()<2 && !gameLocal.inCinematic && gameLocal.GetLocalPlayer() &&
       (gameLocal.GetLocalPlayer()->GetEyePosition()-at).LengthSqr()<Square(950.f)) {
        const idDeclParticle *flame=static_cast<const idDeclParticle*>(declManager->FindType(DECL_PARTICLE,"reprisal_fragment_fire",false));
        if(flame) gameLocal.smokeParticles->EmitSmoke(flame,now,idRandom(now+entityNumber).RandomFloat(),at+out*6,(-out).ToMat3());
    }
}

bool idAI::SidestepAim(idPlayer *p) {
	const int now=gameLocal.time;
	const bool active=spawnArgs.FindKey("rp_evade_end")!=NULL;
	const bool trial=now<spawnArgs.GetInt("rp_evade_request");
	if ( !active && !trial && (!AI_FORWARD || !AI_ENEMY_VISIBLE || !AI_ENEMY_IN_FOV || now<spawnArgs.GetInt("rp_check_evade")) ) return false;
	auto finish=[&]() {
		spawnArgs.Delete("rp_evade_end");
		spawnArgs.Delete("rp_evade_start");
		spawnArgs.Delete("rp_evade_delta");
		spawnArgs.Delete("rp_evade_from");
		animator.Clear(ANIMCHANNEL_ALL,now,125);
		if ( health>0 && !AttackInterrupted() && !kickImpactUntil && !gameLocal.inCinematic && state==idealState ) {
			SetAnimState(ANIMCHANNEL_LEGS,"Legs_Idle",3);
			SetAnimState(ANIMCHANNEL_TORSO,"Torso_Idle",3);
			if ( enemy.GetEntity()==p && p && p->health>0 ) MoveToEnemy();
		}
	};
	if ( !p || p->health<=0 || !CanTakeLimbWound() || enemy.GetEntity()!=p || p->noclip || p->fl.notarget ||
	     kickImpactUntil || bootPushUntil || AI_PAIN || AttackInterrupted() || spawnArgs.FindKey("reprisal_daze_kind") ||
	     spawnArgs.GetInt("remake_sever_mask") || !physicsObj.OnGround() || !allowMove || cinematic ||
	     !state || state!=idealState || !strstr(state->Name(),"state_Combat") || spawnArgs.GetBool("reprisal_bench_target") ) {
		if ( active ) finish();
		return false;
	}
	if ( !active ) {
		if ( projectile.GetEntity() || attack.Length() || (!trial && WaitState()) ) return false;
		spawnArgs.SetInt("rp_check_evade",now+283+entityNumber%5*61);
		const idVec3 foot=physicsObj.GetOrigin();
		idVec3 toMe=foot+idVec3(0,0,45)-p->GetEyePosition();
		const float range=toMe.Normalize();
		if ( range<149 || range>803 ) return false;
		if ( !trial ) {
			if ( toMe*p->viewAngles.ToMat3()[0]<.993f || gameLocal.random.RandomInt(100)>=24 ) return false;
			trace_t sight;
			if ( gameLocal.clip.TracePoint(sight,p->GetEyePosition(),foot+idVec3(0,0,45),MASK_SOLID,p) ) return false;
		}
		const int side=((now/171+entityNumber)&1)?1:-1;
		for ( int i=0;i<2;++i ) {
			const int sign=i?-side:side;
			const int anim=animator.GetAnim(sign>0?"evade_left":"evade_right");
			if ( !anim ) continue;
			const idVec3 end=foot+viewAxis[1]*(sign*76.f)+viewAxis[0]*12.f;
			idVec3 floor;
			trace_t sweep;
			idBounds box=physicsObj.GetBounds(); box[0].z+=4;
			if ( !ShieldPairFloor(end,floor) || idMath::Fabs(floor.z-foot.z)>8.f ||
			     !ShieldPairFloor((foot+end)*.5f,floor) || idMath::Fabs(floor.z-foot.z)>8.f ||
			     gameLocal.clip.TraceBounds(sweep,foot,end,box,MASK_MONSTERSOLID,this) ) continue;
			StopMove(MOVE_STATUS_DONE);
			const int duration=idMath::ClampInt(506,806,animator.AnimLength(anim));
			animator.PlayAnim(ANIMCHANNEL_ALL,anim,now,84);
			idAnimBlend *track=animator.CurrentAnim(ANIMCHANNEL_ALL);
			track->SetPlaybackRate(now,float(animator.AnimLength(anim))/duration);
			track->AllowFrameCommands(false);
			spawnArgs.SetInt("rp_evade_end",now+duration);
			spawnArgs.SetInt("rp_evade_start",now);
			spawnArgs.SetVector("rp_evade_from",foot);
			spawnArgs.SetVector("rp_evade_delta",end-foot);
			spawnArgs.SetInt("rp_check_evade",now+5280+entityNumber%6*239);
			spawnArgs.Delete("rp_evade_request");
			StartSound("snd_footstep",SND_CHANNEL_BODY,0,false,NULL);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field dodge %s %d ms\n",track->AnimName(),duration);
			return true;
		}
		return false;
	}
	const int start=spawnArgs.GetInt("rp_evade_start"), end=spawnArgs.GetInt("rp_evade_end");
	if ( now>=end ) { finish(); return false; }
	const float t=idMath::ClampFloat(0,1,(now-start)/float(Max(1,end-start)));
	const idVec3 at=physicsObj.GetOrigin();
	idVec3 delta=spawnArgs.GetVector("rp_evade_from")+spawnArgs.GetVector("rp_evade_delta")*(t*t*(3-2*t))-at;
	delta.z=0;
	idVec3 floor;
	if ( delta.LengthSqr()>Square(19.f) || !ShieldPairFloor(at+delta,floor) ) { finish(); return false; }
	physicsObj.SetDelta(delta); physicsObj.ForceDeltaMove(false);
	RunPhysics(); AI_ONGROUND=physicsObj.OnGround();
	return true;
}

// The script already forbids missiles with both launchers gone. Replace
// the stalking gait, preserving real root motion and AAS obstacle avoidance.
bool idAI::PursueDisarmed(idPlayer *p) {
	if ( !p || enemy.GetEntity()!=p || p->health<=0 || !AI_ENEMY_VISIBLE || !AI_FORWARD || !allowMove ||
	     AI_PAIN || WaitState() || attack.Length() || AttackInterrupted() || kickImpactUntil ||
	     gameLocal.inCinematic || cinematic || num_cinematics || !physicsObj.OnGround() ||
	     !state || state!=idealState || !strstr(state->Name(),"state_Combat") || move.moveCommand!=MOVE_TO_ENEMY ||
	     (p->GetPhysics()->GetOrigin()-physicsObj.GetOrigin()).LengthSqr()<Square(58.f) ) return false;
	idAnimBlend *legs=animator.CurrentAnim(ANIMCHANNEL_LEGS);
	const int run=animator.GetAnim("run");
	if ( !run ) return false;
	if ( legs->AnimNum()!=run ) {
		animator.CycleAnim(ANIMCHANNEL_LEGS,run,gameLocal.time,128);
		legs=animator.CurrentAnim(ANIMCHANNEL_LEGS);
		legs->SetPlaybackRate(gameLocal.time,1.42f);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field disarmed pursuit %s\n",GetName());
	}
	return true;
}
