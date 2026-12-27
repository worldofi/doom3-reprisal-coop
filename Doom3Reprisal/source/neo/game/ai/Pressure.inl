// Local reactions. Only a wounded actor or a queued range exercise updates a pose.
// The original actor owns movement, death, level triggers and kill attribution.
bool idAI::CatchRound(idPlayer &shooter,const idVec3 &at,const idVec3 &velocity) {
	if(gameLocal.isMultiplayer || gameLocal.inCinematic || health<=0 || IsHidden() || !fl.takedamage ||
	   num_cinematics || cinematic || idStr::Icmp(GetEntityDefName(),"monster_flying_cacodemon") ||
	   spawnArgs.FindKey("reprisal_daze_kind") || velocity*viewAxis[0]>-48.f) return false;
	bool open=false;
	for(int channel:{ANIMCHANNEL_TORSO,ANIMCHANNEL_ALL}) {
		idAnimBlend *b=animator.CurrentAnim(channel);
		if(!b->AnimNum() || !strstr(b->AnimName(),"range_attack")) continue;
		const int ms=int((gameLocal.time-b->GetStartTime())*b->GetPlaybackRate());
		if(ms>=168 && ms<594) open=true;
	}
	if(!open) return false;
	idVec3 mouth; idMat3 m;
	jointHandle_t joint=animator.GetJointHandle("caco_launch");
	if(joint<0 || !GetJointWorldTransform(joint,gameLocal.time,mouth,m)) return false;
	const idVec3 delta=(at-mouth)*viewAxis.Transpose();
	if(g_debugDamage.GetBool()) gameLocal.Printf("Mouth offset %s\n",delta.ToString(2));
	if(delta.x < -18 || delta.x>48 || Square(delta.y/17.f)+Square(delta.z/14.f)>1.f) return false;
	// Kill through Damage once. The caller still owns the one splash and excludes this actor.
	RemoveProjectile();
	const idVec3 aim=-viewAxis[0];
	Damage(&shooter,&shooter,aim,"damage_reprisal_stomp",float(health+5),INVALID_JOINT);
	if(health>0) return false;
	if(g_bloodEffects.GetBool() && gameLocal.world) {
		corpseGore::FinisherTrauma(*this,GLORY_EYE,mouth,aim);
		corpseGore::Blast(this,mouth,"damage_grenadeSplash",2.f);
		gameLocal.world->Mist(mouth,-aim,114);
		gameLocal.world->SprayBlood(this,mouth,-aim,idWorldspawn::HEAVY_SPRAY);
	}
	if(!g_skipFX.GetBool()) idEntityFx::StartFx("fx/reprisal_breech_burst",&mouth,&viewAxis,NULL,false);
	if(g_debugDamage.GetBool()) gameLocal.Printf("Mouth burst %s\n",GetName());
	return true;
}

void idAI::BreakKnightGuard(int location,int damage) {
	if(damage<=0 || !CanTakeLimbWound() || spawnArgs.FindKey("rp_brawler") ||
		idStr::Icmp(GetEntityDefName(),"monster_demon_hellknight") || spawnArgs.GetBool("boss") ||
		spawnArgs.GetBool("reprisal_portal_baron") || spawnArgs.FindKey("reprisal_boss_label")) return;
	const char *group=GetDamageGroup(location);
	const char *side=!idStr::Icmp(group,"left_arm")?"rp_larm":!idStr::Icmp(group,"right_arm")?"rp_rarm":NULL;
	if(!side) return;
	spawnArgs.SetInt(side,spawnArgs.GetInt(side)+damage);
	const int threshold=idMath::ClampInt(14,48,spawnArgs.GetInt("health","900")/24);
	if(Min(spawnArgs.GetInt("rp_larm"),spawnArgs.GetInt("rp_rarm"))<threshold) return;
	spawnArgs.SetBool("rp_brawler",true);
	spawnArgs.SetInt("reprisal_drive_next",gameLocal.time+390);
	RemoveProjectile();
	if(g_debugDamage.GetBool()) gameLocal.Printf("Knight lost guard %s\n",GetName());
}

void idAI::DemonTrial(int mode) {
	idPlayer *p=gameLocal.GetLocalPlayer();
	spawnArgs.Delete("rp_hold_trial");
	if(!p || p->health<=0 || p->noclip || IsHidden() || !spawnArgs.GetBool("reprisal_response_trial")) return;
	const int now=gameLocal.time;
	int step=spawnArgs.GetInt("rp_trial_beat");
	if(!step) {
		SetEnemy(p); SetState("state_Combat"); SetWaitState(""); allowMove=true; allowPain=true;
		StopMove(MOVE_STATUS_DONE);
		SetAnimState(ANIMCHANNEL_LEGS,"Legs_Idle",2);
		SetAnimState(ANIMCHANNEL_TORSO,"Torso_Idle",2);
		animator.Clear(ANIMCHANNEL_ALL,now,80);
	}
	auto again=[&](int delay) {
		spawnArgs.SetInt("rp_trial_beat",step+1);
		spawnArgs.SetInt("rp_demo_at",now+delay);
	};
	if(mode==44) {
		if(!step) {
			StartCombatReaction("range_attack",1320);
			again(370);
		} else {
			idVec3 mouth; idMat3 axis;
			if(GetJointWorldTransform(animator.GetJointHandle("caco_launch"),now,mouth,axis)) {
				// A real inbound rifle grenade, with a clear starting position and the normal safety interlock.
				const idVec3 src=mouth+viewAxis[0]*264.f;
				trace_t tr;
				gameLocal.clip.TracePoint(tr,mouth,src,MASK_SOLID,this);
				if(tr.fraction<1 || (p->GetEyePosition()-mouth).LengthSqr()<Square(215.f)) return;
				idDict a;
				a.Set("classname","projectile_reprisal_rifle_grenade");
				a.SetInt("reprisal_test_desk",spawnArgs.GetInt("reprisal_test_desk"));
				idEntity *e=NULL;
				if(gameLocal.SpawnEntityDef(a,&e) && e && e->IsType(idProjectile::Type)) {
					idProjectile *g=static_cast<idProjectile*>(e);
					idVec3 dir=mouth+idVec3(0,0,6)-src; dir.Normalize();
					g->Create(p,src,dir); g->spawnArgs.SetVector("rp_breech",src); g->Launch(src,dir,vec3_origin);
				}
			}
		}
	} else if(mode==45) {
		if(spawnArgs.GetInt("reprisal_drive_phase")==DRIVE && now-spawnArgs.GetInt("reprisal_drive_start")>235)
			Damage(p,p,-viewAxis[0],"damage_reprisal_stomp",float(health+1),INVALID_JOINT);
		else if(step<62) again(74);
	} else if(mode==46) {
		const jointHandle_t j=animator.GetJointHandle(step?"ruparm":"luparm");
		if(j>=0) BreakKnightGuard(j,60);
		if(!step) again(495);

	} else if(mode==47) {
		if(!DemoWeakSpot(6) && step<2) again(510);
	} else if(mode==48) {
		DemoWeakSpot(5);
	}
	if(g_debugDamage.GetBool() && step<2) gameLocal.Printf("Reaction trial %d beat %d\n",mode,step);
}

// A planted Hell Knight snaps his leg forward. An unarmed Revenant chains
// opposite hooks. Contact follows the pose, with a fresh arc and sight check.
void idAI::PressureMove() {
	idPlayer *p=gameLocal.GetLocalPlayer();
	const bool knight=spawnArgs.GetBool("rp_brawler");
	const int now=gameLocal.time;
	if(gameLocal.isMultiplayer || !p || enemy.GetEntity()!=p || AttackInterrupted() || p->health<=0 || p->noclip || p->fl.notarget ||
	   !physicsObj.OnGround() || !CanTakeLimbWound() || !AI_ENEMY_VISIBLE || cinematic || attack.Length() ||
	   spawnArgs.FindKey("reprisal_drive_phase") || spawnArgs.FindKey("reprisal_knight_slam") ||
	   spawnArgs.FindKey("reprisal_daze_kind") || kickImpactUntil || now<spawnArgs.GetInt("rp_power_next") ||
	   !state || state!=idealState || !strstr(state->Name(),"state_Combat") || (!knight && !BothLaunchersGone())) return;
	idVec3 d=p->GetPhysics()->GetOrigin()-physicsObj.GetOrigin();
	if(idMath::Fabs(d.z)>54) return;
	d.z=0;
	if(d.Normalize()>(knight?112:81) || d*viewAxis[0]<.69f || !CanSee(p,false)) return;
	if(!StartCombatReaction("idle",knight?1000:1140)) return;
	StopMove(MOVE_STATUS_DONE);
	RemoveProjectile();
	spawnArgs.SetInt("rp_power_move",now);
	spawnArgs.SetInt("rp_power_stop",combatReactUntil);
	spawnArgs.SetInt("rp_power_next",now+(knight?2820:3500));
	spawnArgs.SetInt("rp_power_beats",0);
	StartSound("snd_attackmelee_1",SND_CHANNEL_BODY,0,false,NULL);
	if(g_debugDamage.GetBool()) gameLocal.Printf("Pressure attack %s\n",knight?"knight":"revenant");
}
void idAI::PressurePose(bool release) {
	const int t=gameLocal.time-spawnArgs.GetInt("rp_power_move");
	const bool knight=spawnArgs.GetBool("rp_brawler");
	release=release || gameLocal.inCinematic || health<=0 || IsHidden() || !combatReactUntil ||
		kickImpactUntil || combatReactUntil!=spawnArgs.GetInt("rp_power_stop") ||
		spawnArgs.GetInt("reprisal_parried_at","-1")>=gameLocal.time-t ||
		spawnArgs.FindKey("reprisal_daze_kind") || t>=(knight?913:1035);
	auto pose=[&](const char *name,float pitch,float yaw,float roll) {
		jointHandle_t j=animator.GetJointHandle(name);
		if(j<0) return;
		if(release) animator.ClearJoint(j);
		else animator.SetJointAxis(j,JOINTMOD_WORLD,idAngles(pitch,yaw,roll).ToMat3());
	};
	if(knight) {
		const float brace=RushPulse(t,0,240,541),knee=RushPulse(t,116,407,823),snap=RushPulse(t,376,507,766);
		const float rec=RushPulse(t,509,622,900);
		pose("chest",11*brace-16*snap+6*rec,16*brace-10*snap,9*knee);
		pose("rupleg",-72*knee-19*snap,-5*knee,6*knee);
		pose("rloleg",73*knee-69*snap+14*rec,0,0);
		pose("rankle",-14*knee+16*snap,0,0);
		pose("luparm",-21*brace+15*snap,4*knee,-12*knee);
		pose("ruparm",19*brace-24*snap,-11*knee,13*knee);
	} else {
		const float wind=RushPulse(t,0,164,335), one=RushPulse(t,132,330,583);
		const float roll=RushPulse(t,360,535,719), two=RushPulse(t,501,712,989);
		pose("Waist",6*wind+15*one-5*roll+14*two,-21*wind+32*one+16*roll-34*two,7*(one-two));
		pose("Chest",10*(wind+roll),16*(one-two),11*(two-one));
		pose("Ruparm",-41*wind-74*one,56*one-38*wind,26*(wind+one));
		pose("Rloarm",-41*wind-13*one,29*one,0);
		pose("Luparm",-39*roll-75*two,-53*two+35*roll,-24*(roll+two));
		pose("Lloarm",-45*roll-11*two,-29*two,0);
	}
	if(release) {
		spawnArgs.Delete("rp_power_move");
		spawnArgs.Delete("rp_power_stop");
		return;
	}
	idPlayer *p=gameLocal.GetLocalPlayer();
	const int beat=knight?(t>=490?1:0):(t>=694?2:t>=311?1:0);
	if(!p || !beat || beat<=spawnArgs.GetInt("rp_power_beats")) return;
	spawnArgs.SetInt("rp_power_beats",beat);
	idVec3 d=p->GetPhysics()->GetOrigin()-physicsObj.GetOrigin();
	if(p->health<=0 || p->noclip || p->fl.notarget || idMath::Fabs(d.z)>58) return;
	d.z=0;
	if(d.Normalize()>(knight?122:92) || d*viewAxis[0]<.58f || !CanSee(p,false)) return;
	const char *hit=knight?"melee_hellknightRightClaw":beat==1?"melee_revRightClaw":"melee_revLeftClaw";
	if(const idDict *def=gameLocal.FindEntityDefDict(hit,false)) ApplyMeleeHit(p,hit,*def);
	if(g_debugDamage.GetBool()) gameLocal.Printf("Pressure contact %s\n",hit);
}
