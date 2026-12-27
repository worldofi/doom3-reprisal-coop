// Brief interruptible actions. No script replacement or teleports, and no
// persistent binds between entities. The play clock is saved with the actor.
namespace response {
enum Kind { SUPPRESS=1, CIRCLE, CATCH, EVADE, FALLBACK, SCREEN, RECOIL, HURL, CLUB, RETREAT, CLEAR_FIRE };
static int Length(int k) {
	const int ms[]={0,1300,1230,1640,690,1370,1480,1290,1680,1480,1550,875};
	return ms[k];
}
static bool Throwable(idAI &knight,idAI &z) {
    return &knight!=&z && z.health>0 && !z.IsHidden() && !z.cinematic && !z.GetBindMaster() &&
        !idStr::Icmp(z.spawnArgs.GetString("scriptobject"),"monster_zombie") &&
        !z.spawnArgs.GetBool("ally") && !z.spawnArgs.GetBool("reprisal_ally") && !z.spawnArgs.GetBool("boss") &&
        !z.spawnArgs.FindKey("reprisal_pair_move") &&
        !z.spawnArgs.FindKey("reprisal_daze_kind") && !z.spawnArgs.FindKey("reprisal_hook_tug") &&
        !z.spawnArgs.GetInt("reprisal_crawl_stage") && !z.spawnArgs.FindKey("rp_air_by") &&
        z.spawnArgs.GetInt("reprisal_test_desk")==knight.spawnArgs.GetInt("reprisal_test_desk");
}
static bool Guard(const idAI &a) {
	return !idStr::Icmp(a.GetEntityDefName(),"monster_zsec_machinegun") ||
	       !idStr::Icmp(a.GetEntityDefName(),"monster_zsec_pistol") || a.spawnArgs.GetBool("reprisal_plasma_rifle");
}
}
bool idAI::ResponseLane(const idVec3 &delta) {
	idVec3 org=physicsObj.GetOrigin();
	trace_t tr;
	idBounds hull=physicsObj.GetBounds();
	hull[0].z+=5;
	gameLocal.clip.TraceBounds(tr,org,org+delta,hull,MASK_MONSTERSOLID,this);
	if(tr.fraction<1) return false;
	const int count=1+int(delta.Length()/35);
	for(int i=1;i<=count;++i) {
		const idVec3 test=org+delta*(float(i)/count);
		gameLocal.clip.TracePoint(tr,test+idVec3(0,0,9),test-idVec3(0,0,14),MASK_SOLID,this);
		if(tr.fraction>=1 || tr.c.normal.z<.75f) return false;
	}
	return true;
}
bool idAI::StartResponse(int k,const idVec3 &offset) {
	using namespace response;
	if (!CanTakeLimbWound() || AttackInterrupted() || projectile.GetEntity() || cinematic || kickImpactUntil ||
	    spawnArgs.FindKey("rp_action_end") || spawnArgs.FindKey("reprisal_pair_move") || spawnArgs.FindKey("reprisal_drive_phase") ||
	    spawnArgs.FindKey("reprisal_knight_slam") || spawnArgs.FindKey("reprisal_daze_kind") || spawnArgs.FindKey("reprisal_hook_tug")) return false;
	const bool left=offset*viewAxis[1]>0;
	const char *pose=k==RETREAT?"run":k==CLEAR_FIRE?"walk":k==SUPPRESS?"range_attack":k==CIRCLE?"run":k==EVADE?"walk":
		k==FALLBACK?"walk_backwards":k==SCREEN?"range_attack_aim":"idle";
	if(!animator.GetAnim(pose)) pose=k==FALLBACK || k==EVADE?"walk":"idle";
	if(!StartCombatReaction(pose,response::Length(k))) return false;
	StopMove(MOVE_STATUS_DONE);
	const int now=gameLocal.time;
	if(k==CIRCLE || k==EVADE || k==FALLBACK || k==CLEAR_FIRE) {
		const int anim=animator.GetAnim(pose);
		if(anim) {
			animator.CycleAnim(ANIMCHANNEL_ALL,anim,now,68);
			idAnimBlend *b=animator.CurrentAnim(ANIMCHANNEL_ALL);
			b->AllowFrameCommands(false);
			b->SetPlaybackRate(now,k==EVADE?2.24f:k==CIRCLE?1.18f:1.41f);
		}
	}
	spawnArgs.SetInt("rp_action_end",combatReactUntil);
	spawnArgs.SetInt("rp_action",k);
	spawnArgs.SetInt("rp_action_at",now);
	spawnArgs.SetVector("rp_action_dir",offset);
	spawnArgs.SetInt("rp_action_side",left?1:-1);
	spawnArgs.SetInt("rp_action_due",now+(k==EVADE?5100: k==CATCH?10200:7850)+entityNumber%541);
	spawnArgs.SetInt("rp_action_step",0);
	if(k==CATCH) StartSound("snd_attackmelee_1",SND_CHANNEL_VOICE,0,false,NULL);
	if(k==EVADE || k==CIRCLE) StartSound("snd_footstep",SND_CHANNEL_BODY,0,false,NULL);
	if(g_debugDamage.GetBool()) gameLocal.Printf("Tactic %d %s at %d offset %s\n",k,GetName(),now,offset.ToString(1));
	return true;
}
void idAI::ReleaseResponse(idPlayer *p) {
	if(!spawnArgs.FindKey("rp_action_end")) return;
	const int k=spawnArgs.GetInt("rp_action");
	if (k==response::CLUB) {
        const int pod=spawnArgs.GetInt("rp_scrap")-1;
        if(pod>=0 && pod<2) {
            jointHandle_t j=animator.GetJointHandle(pod?"r_gun":"l_gun");
            if(j>=0) animator.ClearJoint(j);
            renderEntity.shaderParms[SHADERPARM_MD5_CORPSE_PARTS]=3;
            if(health>0 && !IsHidden()) corpseGore::DropLauncher(this,1<<pod,viewAxis[1]);
            spawnArgs.Delete("rp_scrap"); UpdateVisuals();
        }
    }
    spawnArgs.Delete("rp_carried");
    if(k==response::CATCH && p && p->spawnArgs.GetInt("rp_gripped_by")==gameLocal.GetSpawnId(this)) {
		p->spawnArgs.Delete("rp_gripped_by"); p->spawnArgs.Delete("rp_held_until");
	}
	for(auto name:{"chest","waist","head","ruparm","rloarm","rhand","luparm","lloarm","rupleg","lupleg","rloleg","lloleg","shoulders"}) {
		const jointHandle_t j=animator.GetJointHandle(name);
		if(j>=0) animator.ClearJoint(j);
	}
	spawnArgs.Delete("rp_action_end");
	spawnArgs.Delete("rp_action");
	if(g_debugDamage.GetBool()) gameLocal.Printf("Tactic release %d at %d\n",k,gameLocal.time);
}
bool idAI::CounterGrip(idPlayer &p) {
	if(spawnArgs.GetInt("rp_action")!=response::CATCH || !spawnArgs.FindKey("rp_action_end") ||
	   p.spawnArgs.GetInt("rp_gripped_by")!=gameLocal.GetSpawnId(this) || gameLocal.time>=p.spawnArgs.GetInt("rp_held_until")) return false;
	ReleaseResponse(&p);
	// Let the leg finish its return before the stock claw script resumes.
	// Keep this on the attacker. Other enemies can still hurt the player.
	if(StartCombatReaction("pain_chest",response::Length(response::RECOIL))) {
		spawnArgs.SetInt("rp_action",response::RECOIL);
		spawnArgs.SetInt("rp_action_at",gameLocal.time);
		spawnArgs.SetInt("rp_action_end",combatReactUntil);
		spawnArgs.SetInt("rp_action_step",0);
	}
	StartSound("snd_pain",SND_CHANNEL_VOICE,0,false,NULL);
	if(g_debugDamage.GetBool()) gameLocal.Printf("Grip countered\n");
	return true;
}
bool idAI::AdvanceResponse(idPlayer *p) {
	using namespace response;
	const int k=spawnArgs.GetInt("rp_action"), now=gameLocal.time, t=now-spawnArgs.GetInt("rp_action_at");
	if(!p || p->health<=0 || enemy.GetEntity()!=p || p->noclip || p->fl.notarget || gameLocal.GetCamera() ||
	   !CanTakeLimbWound() || p->GetInfluenceLevel() || cinematic || kickImpactUntil || health<=0 ||
	   spawnArgs.FindKey("reprisal_pair_move") || spawnArgs.FindKey("reprisal_hook_tug") || !combatReactUntil ||
	   spawnArgs.GetInt("rp_action_end")!=combatReactUntil || now>=combatReactUntil-65) {
		ReleaseResponse(p);return false;
	}
	const idVec3 org=physicsObj.GetOrigin();
	idVec3 to=p->GetPhysics()->GetOrigin()-org; const float dz=to.z; to.z=0;
	const float d=to.Normalize();
	const int stage=spawnArgs.GetInt("rp_action_step");
	const float side=spawnArgs.GetInt("rp_action_side"), w=RushEase(t/92.f)*(1-RushEase((t-response::Length(k)+270)/173.f));
	auto pose=[&](const char *name,float pitch,float yaw,float roll) {
		const jointHandle_t j=animator.GetJointHandle(name);
		if(j>=0) animator.SetJointAxis(j,JOINTMOD_WORLD,idAngles(pitch*w,yaw*w,roll*w).ToMat3());
	};
	idVec3 step=vec3_origin;
	TurnToward(p->GetPhysics()->GetOrigin()); Turn();
	if (k==HURL) {
        const float reach=RushPulse(t,0,350,806), lift=RushEase((t-332)/446.f)*(1-RushEase((t-854)/245.f));
        const float snap=RushPulse(t,794,1052,1450);
        pose("waist",12*reach-5*lift+7*snap,10*reach-14*lift+14*snap,-7*reach);
        pose("chest",21*reach-18*lift+18*snap,22*reach-20*lift+19*snap,-15*reach+11*lift);
        pose("head",-14*reach+9*lift-9*snap,-18*reach+13*lift,6*reach);
        pose("ruparm",-36*reach-121*lift-64*snap,25*reach-25*lift+21*snap,21*lift-8*snap);
        pose("rloarm",-19*reach-23*lift+6*snap,9*reach,17*lift);
        pose("luparm",18*reach-21*lift+37*snap,12*reach,-22*lift);
        idEntityPtr<idAI> ref;ref.SetSpawnId(spawnArgs.GetInt("rp_carried"));
        idAI *z=ref.GetEntity();
        if(t>=305 && stage==0) {
            spawnArgs.SetInt("rp_action_step",1);
            if(z && z->health>0 && !z->cinematic && !z->num_cinematics && !z->AttackInterrupted() &&
               !z->spawnArgs.FindKey("reprisal_daze_kind") && (z->physicsObj.GetOrigin()-org).LengthSqr()<Square(126.f) && CanSee(z,false) &&
               z->BeginImpactFall(to*22+idVec3(0,0,128))) {
                z->spawnArgs.Delete("rp_demo_at");z->spawnArgs.Delete("rp_hold_trial");
                z->spawnArgs.SetInt("rp_air_by",gameLocal.GetSpawnId(this));
                z->spawnArgs.SetInt("rp_air_at",now);
                z->spawnArgs.SetInt("reprisal_trample_down",now+2230);
                StartSound("snd_attackmelee_1",SND_CHANNEL_VOICE,0,false,NULL);
                if(g_debugDamage.GetBool()) gameLocal.Printf("Knight lifting %s\n",z->GetName());
            }
        }
        if(t>=890 && stage==1) {
            spawnArgs.SetInt("rp_action_step",2);
            if(z && z->health>0 && z->af.IsActive() && z->spawnArgs.GetInt("rp_air_by")==gameLocal.GetSpawnId(this)) {
                idPhysics_AF *rag=z->af.GetPhysics();
                const idVec3 src=rag->GetOrigin();
                idVec3 delta=p->GetPhysics()->GetOrigin()+idVec3(0,0,44)-src;
                const float flight=idMath::ClampFloat(.25f,.76f,delta.Length()/622.f);
                idVec3 v=delta/flight-rag->GetGravity()*(.5f*flight);
                v.Truncate(790.f);
                z->spawnArgs.SetInt("rp_thrown",now+int(1000*flight)+220);
                for(int i=0;i<rag->GetNumBodies();++i) rag->SetLinearVelocity(v,i);
                StartSound("snd_attack",SND_CHANNEL_WEAPON,0,false,NULL);
                if(g_debugDamage.GetBool()) gameLocal.Printf("Knight release %s at %s\n",z->GetName(),src.ToString(1));
            }
        }
    } else if(k==CLUB) {
        const int pod=spawnArgs.GetInt("rp_scrap")-1;
        if(pod<0||pod>1) { ReleaseResponse(p);return false; }
        const float s=pod?-1.f:1.f, tear=RushEase((t-106)/255.f), draw=RushPulse(t,279,675,949);
        const float grip=RushPulse(t,0,241,507), cut=RushEase((t-671)/286.f)*(1-RushEase((t-1075)/279.f));
        pose("chest",13*grip-9*draw+18*cut,s*(-12*grip+32*draw-44*cut),s*(12*draw-15*cut));
        pose("head",6*grip+8*cut,-s*(20*draw-24*cut),-s*13*cut);
        pose(pod?"ruparm":"luparm",-106*grip-78*draw-49*cut,s*(48*grip+24*draw-54*cut),-s*26*grip);
        pose(pod?"rloarm":"lloarm",-39*grip-12*draw+10*cut,s*21*grip,11*cut);
        const jointHandle_t gun=animator.GetJointHandle(pod?"r_gun":"l_gun"),hand=animator.GetJointHandle(pod?"rhand":"lhand");
        if(gun>=0 && hand>=0) {
            renderEntity.shaderParms[SHADERPARM_MD5_CORPSE_PARTS]=3^(1<<pod);
            animator.ClearJoint(gun);animator.ForceUpdate();
            idVec3 a,b; idMat3 ma,mb;
            if(animator.GetJointTransform(gun,now,a,ma) && animator.GetJointTransform(hand,now,b,mb)) {
                idVec3 follow;follow.Lerp(a,b,tear);
                animator.SetJointPos(gun,JOINTMOD_WORLD_OVERRIDE,follow);
                animator.SetJointAxis(gun,JOINTMOD_WORLD,idAngles(88*tear-65*cut,s*(44*draw-70*cut),-s*17*draw).ToMat3());
            }
        }
        if(!stage && t>=281) {
            StartSoundShader(declManager->FindSound("remake_launcher_break"),SND_CHANNEL_ITEM,0,false,NULL);
            spawnArgs.SetInt("rp_action_step",1);
        }
        if(t>=858 && stage==1) {
            spawnArgs.SetInt("rp_action_step",2);
            if(d<112 && idMath::Fabs(dz)<55 && to*viewAxis[0]>.43f && CanSee(p,false)) {
                const char *hit="melee_revRightClaw";
                if(const idDict *md=gameLocal.FindEntityDefDict(hit,false)) ApplyMeleeHit(p,hit,*md);
            }
            if(g_debugDamage.GetBool()) gameLocal.Printf("Scrap swing %.1f\n",d);
        }
    } else if(k==RETREAT || k==CLEAR_FIRE) {
        const bool leap=k==RETREAT;
        const float bend=RushPulse(t,0,leap?157:89,leap?381:232);
        const float air=leap?RushPulse(t,171,395,625):0.f, land=leap?RushPulse(t,474,669,890):0.f;
        const float cast=leap?RushPulse(t,746,958,1190):0.f, flick=leap?RushPulse(t,932,1140,1378):0.f;
        pose("waist",13*bend-9*air+17*land,side*8*air,-5*side*air);
        pose("chest",6*bend-13*air+14*land-15*cast+19*flick,side*9*air-33*cast+31*flick,side*10*bend);
        pose("head",-12*bend+14*air-12*land,12*cast-10*flick,3*air);
        pose("ruparm",15*bend-27*air-79*cast-36*flick,-21*cast+24*flick,13*air);
        pose("luparm",14*bend-29*air-13*cast+25*flick,16*air,-27*cast);
        pose("lupleg",-31*air-15*land,0,side*14*air);pose("lloleg",38*air+20*land,0,0);
        pose("rupleg",-10*air-21*land,0,-12*side*air);pose("rloleg",18*air+28*land,0,0);
        auto stride=[&](int a){return RushEase((a-(leap?147:78))/(leap?493.f:578.f));};
        const idVec3 move=spawnArgs.GetVector("rp_action_dir");
        step=move*(stride(t)-stride(t-gameLocal.msec));
        if(leap && t>=168 && !stage) {
            spawnArgs.SetInt("rp_action_step",1);
            physicsObj.SetLinearVelocity(idVec3(0,0,195));
            StartSound("snd_sight1",SND_CHANNEL_VOICE,0,false,NULL);
        }
        if(leap && t>=1112 && stage==1) {
            spawnArgs.SetInt("rp_action_step",2);
            if(d>112 && CanSee(p,false) && to*viewAxis[0]>.62f && LaunchProjectile("Rmissile",p,true,true))
                StartSound("snd_attack",SND_CHANNEL_WEAPON,0,false,NULL);
            if(g_debugDamage.GetBool()) gameLocal.Printf("Imp return %.0f\n",d);
        }
    } else if(k==CATCH) {
		// Load the right shoulder, reach, close the hand, lift, release and follow through.
		const float wind=RushPulse(t,0,224,502), grab=RushEase((t-208)/268.f)*(1-RushEase((t-1180)/221.f));
		const float lift=RushEase((t-509)/330.f)*(1-RushEase((t-1082)/164.f));
		const float swing=RushPulse(t,1010,1186,1470);
		pose("chest",-9*wind+18*grab-21*lift+12*swing,-22*wind+19*grab+13*swing,7*grab-12*lift);
		pose("ruparm",11*wind-31*grab-9*lift-12*swing,25*grab-14*wind,-7*grab+13*wind);
		pose("rloarm",-13*wind-11*lift+3*grab,9*grab,11*lift);
		pose("rhand",8*grab-13*lift,6*grab,-22*grab);
		pose("luparm",-21*wind+29*grab-11*lift,-12*grab,19*grab);
		pose("head",6*wind+9*lift-9*swing,-10*grab,4*lift);
		// Solve with the actual posed segment lengths. No bind or stretched
		// wrist. The pole stays below and outside the right shoulder.
		const float catchWeight=RushEase((t-145)/293.f)*(1-RushEase((t-1165)/226.f));
		if(catchWeight>.001f) {
			const auto arm=animator.GetJointHandle("ruparm"), fore=animator.GetJointHandle("rloarm"), palm=animator.GetJointHandle("rhand");
			idVec3 a,b,c;idMat3 ra,rb,rc;
			animator.ForceUpdate();
			if(arm>=0 && fore>=0 && palm>=0 && animator.GetJointTransform(arm,now,a,ra) &&
			   animator.GetJointTransform(fore,now,b,rb) && animator.GetJointTransform(palm,now,c,rc)) {
				const idVec3 shoulder=p->GetEyePosition()-to*(19.f-6.f*swing)+idVec3(0,0,-11.f+3*lift);
				idVec3 target=(shoulder-renderEntity.origin)*renderEntity.axis.Transpose()+idVec3(0,-8,0);
				idVec3 dir=target-a;
				const float u=(b-a).Length(),v=(c-b).Length(),span=dir.Normalize();
				if(u>2 && v>2 && span>1) {
					const float spanSafe=idMath::ClampFloat(idMath::Fabs(u-v)+1.f,u+v-.55f,span);
					const float x=(u*u-v*v+spanSafe*spanSafe)/(2*spanSafe);
					idVec3 pole(0,-.72f,-1);pole-=dir*(dir*pole);
					if(pole.Normalize()<.02f) pole=idVec3(0,-1,0);
					const idVec3 elbow=a+dir*x+pole*idMath::Sqrt(Max(0.f,u*u-x*x));
					const idVec3 wrist=a+dir*spanSafe;
					auto aim=[&](idVec3 src,idVec3 dst) {
						src.Normalize(); dst.Normalize();
						const idVec3 cross=dst.Cross(src);
						idQuat q(cross.x,cross.y,cross.z,1.f+idMath::ClampFloat(-.9999f,1.f,src*dst));
						q.Normalize();idQuat blend;
						blend.Slerp(idQuat(0,0,0,1),q,catchWeight);
						return blend.ToMat3();
					};
					const idMat3 humerus=aim(b-a,elbow-a),radius=aim(c-b,wrist-elbow);
					animator.SetJointAxis(arm,JOINTMOD_WORLD_OVERRIDE,ra*humerus);
					animator.SetJointAxis(fore,JOINTMOD_WORLD_OVERRIDE,rb*radius);
					if(g_debugDamage.GetBool() && stage==0 && t>=456)
						gameLocal.Printf("Grip reach %.1f arm %.1f hand error %.2f\n",span,u+v,(target-a-(b-a)*humerus-(c-b)*radius).Length());
				}
			}
		}
		if(t<436 && d>66 && physicsObj.OnGround()) {
			const float s=RushEase((t-85)/320.f)-RushEase((t-85-gameLocal.msec)/320.f);
			const idVec3 approach=to*Min(d-66,37.f*s);
			if(s>0 && ResponseLane(approach)) step=approach;
		}
		if(t>=456 && stage==0) {
			const bool hit=d<91 && to*viewAxis[0]>.64f && idMath::Fabs(dz)<43 && CanSee(p,false) &&
				!p->GuardingWithShield() && !p->objectiveSystemOpen && now>=p->spawnArgs.GetInt("rp_held_until");
			spawnArgs.SetInt("rp_action_step",hit?1:2);
			if(hit) {
				spawnArgs.SetFloat("rp_lift_from",p->GetPhysics()->GetOrigin().z);
				p->spawnArgs.SetInt("rp_gripped_by",gameLocal.GetSpawnId(this));
				p->spawnArgs.SetInt("rp_held_until",now+733);
				p->spawnArgs.SetInt("rp_lift_start",now);
				idVec3 v=p->GetPhysics()->GetLinearVelocity();
				p->GetPhysics()->SetLinearVelocity(idVec3(.12f*v.x,.12f*v.y,126.f));
				StartSound("snd_footstep",SND_CHANNEL_BODY,0,false,NULL);
			}
			if(g_debugDamage.GetBool()) gameLocal.Printf("Grip contact %d distance %.1f\n",int(hit),d);
		}
		if(stage==1 && t<1140 && p->spawnArgs.GetInt("rp_gripped_by")==gameLocal.GetSpawnId(this)) {
			// Support the lifted weight briefly. Player physics checks ceiling clearance.
			const idVec3 v=p->GetPhysics()->GetLinearVelocity();
			const float height=spawnArgs.GetFloat("rp_lift_from")+12.f;
			if(t>=528) p->GetPhysics()->SetLinearVelocity(idVec3(.18f*v.x,.18f*v.y,idMath::ClampFloat(-50,83,9.f+(height-p->GetPhysics()->GetOrigin().z)*13)));
		}
		if(stage==1 && t>=1140) {
			spawnArgs.SetInt("rp_action_step",2);
			const bool held=p->spawnArgs.GetInt("rp_gripped_by")==gameLocal.GetSpawnId(this);
			if(held) { p->spawnArgs.Delete("rp_gripped_by"); p->spawnArgs.Delete("rp_held_until"); }
			if(held && d<134 && idMath::Fabs(dz)<60 && CanSee(p,false)) {
				const char *def="melee_hellknightRightClaw";
				const idPlayer::shieldHit_t block=p->DamageWithOrigin(this,this,to,def,1.f,INVALID_JOINT,NULL);
				if(block!=idPlayer::SHIELD_ABSORB && p->health>0 && !p->GuardingWithShield()) {
					p->GetPhysics()->SetLinearVelocity(to*304.f+idVec3(0,0,159));
					p->spawnArgs.SetInt("rp_throw_start",now);
				}
				if(g_debugDamage.GetBool()) gameLocal.Printf("Grip throw blocked=%d\n",int(block));
			}
		}
	} else if(k==RECOIL) {
		// Fingers recoil first. The shoulder flinches when the boot connects,
		// then the rear foot catches the weight and the torso rolls forward.
		const float slip=RushPulse(t,0,146,466), drive=RushPulse(t,121,346,768);
		const float settle=RushPulse(t,398,715,1165);
		pose("chest",-17*drive+12*settle,-13*drive+7*settle,8*drive-4*settle);
		pose("ruparm",18*slip+22*drive,19*drive-9*settle,-11*drive);
		pose("rloarm",-21*slip-18*drive,8*slip,8*settle);
		pose("rhand",15*slip,0,-13*slip);
		pose("luparm",-12*drive+8*settle,-13*settle,-13*drive);
		pose("head",-12*drive+10*settle,-9*drive,6*settle);
		pose("rupleg",-9*drive+4*settle,0,0);
		pose("rloleg",15*settle,0,0);
		const float push=RushEase((t-145)/333.f)-RushEase((t-145-gameLocal.msec)/333.f);
		if(push>0 && physicsObj.OnGround()) {
			const idVec3 back=-to*(push*28.f);
			if(ResponseLane(back)) step=back;
		}
	} else if(k==SUPPRESS || k==SCREEN) {
		const bool imp=k==SUPPRESS;
		const float lean=RushPulse(t,24,303,713), snap=RushPulse(t,436,604,856);
		pose("chest",imp?-9*lean+15*snap:-3*lean,imp?-17*lean+24*snap:5*lean,imp?6*lean:-4*lean);
		if(imp) {
			pose("ruparm",-21*lean-14*snap,-19*lean+25*snap,7*lean);
			pose("rloarm",-9*lean+12*snap,8*snap,0);
		}
		if(imp && stage==0 && t>=579) {
			spawnArgs.SetInt("rp_action_step",1);
			if(CanSee(p,false) && to*viewAxis[0]>.55f && d>114) {
				if(LaunchProjectile("Rmissile",p,true,true)) {
					StartSound("snd_attack",SND_CHANNEL_WEAPON,0,false,NULL);
					if(g_debugDamage.GetBool()) gameLocal.Printf("Imp cover fire launched\n");
				}
			}
		}
	} else {
		const bool evade=k==EVADE, circle=k==CIRCLE;
		const idVec3 delta=spawnArgs.GetVector("rp_action_dir");
		auto arc=[&](int a) {
			if(evade) return .84f*RushEase((a-22)/245.f)+.16f*RushEase((a-176)/226.f);
			if(circle) return RushEase((a-73)/920.f);
			return .52f*RushEase((a-53)/485.f)+.48f*RushEase((a-473)/598.f);
		};
		const float thrust=evade?RushPulse(t,0,109,312):RushPulse(t,0,239,794);
		const float brace=evade?RushPulse(t,175,339,558):RushPulse(t,602,862,1146);
		const float stride=idMath::Sin(arc(t)*idMath::TWO_PI*(evade?1:2));
		pose("waist",5*thrust,-side*(evade?16:9)*thrust,side*(15*thrust-8*brace));
		pose("chest",evade?17*thrust:circle?12*thrust:11*brace,side*(11*thrust-5*brace),side*(10*thrust-6*brace));
		pose("head",-8*thrust,side*4*brace,-side*9*thrust);
		if(!circle) {
			pose("lupleg",evade?-13*thrust:22*stride,0,side*(22*thrust-5*brace));
			pose("rupleg",evade?-19*brace:-22*stride,0,-side*(21*brace-6*thrust));
			pose("lloleg",evade?19*thrust:9*idMath::Fabs(stride),0,0);
			pose("rloleg",evade?24*brace:9*idMath::Fabs(stride),0,0);
		}
		if(!stage) {
			step=delta*(arc(t)-arc(t-gameLocal.msec));
			if(step.LengthSqr()>.00001f && (!physicsObj.OnGround() || !ResponseLane(step))) {
				step.Zero(); spawnArgs.SetInt("rp_action_step",1);
			}
		}
	}
	physicsObj.SetDelta(step); physicsObj.ForceDeltaMove(false); RunPhysics();
	AI_ONGROUND=physicsObj.OnGround();animator.ForceUpdate(); return true;
}

// Player rockets notify a threatened revenant once, not every AI every tick.
void idAI::WarnIncomingRocket(const idVec3 &from,const idVec3 &v) {
	if(!hasLaunchers || BothLaunchersGone() || !CanTakeLimbWound() || gameLocal.time<spawnArgs.GetInt("rp_action_due")) return;
	const float seconds=((physicsObj.GetOrigin()-from)*v)/Max(1.f,v.LengthSqr());
	if(seconds>.145f && seconds<1.38f && CheckFOV(from)) {
		spawnArgs.SetInt("rp_incoming",gameLocal.time+118);
		spawnArgs.SetInt("rp_read",0);
	}
}
bool idAI::TryResponse(idPlayer *p) {
	using namespace response;
	const int now=gameLocal.time;
	if(p && enemy.GetEntity()==p && health>0 && !gameLocal.inCinematic && !cinematic && !num_cinematics && p->health>0 &&
       !p->fl.notarget && !p->noclip && !spawnArgs.FindKey("rp_action_end") && !spawnArgs.FindKey("reprisal_guard") &&
       !spawnArgs.FindKey("reprisal_pair_peer") && !spawnArgs.FindKey("rp_power_move") && physicsObj.OnGround()) {
        if(spawnArgs.GetInt("rp_step_aside")>now && now>=spawnArgs.GetInt("rp_cross_check")) {
            spawnArgs.SetInt("rp_cross_check",now+154);
            for(float stride:{74.f,-74.f,43.f,-43.f}) {
                const idVec3 slide=viewAxis[1]*stride;
                if(ResponseLane(slide) && StartResponse(CLEAR_FIRE,slide)) {
                    spawnArgs.Delete("rp_step_aside");
                    return AdvanceResponse(p);
                }
            }
        }
        if(hasLaunchers && BothLaunchersGone() && spawnArgs.GetInt("rp_scrap") &&
           (p->GetPhysics()->GetOrigin()-physicsObj.GetOrigin()).LengthSqr()<Square(112.f) &&
           CanSee(p,false) && StartResponse(CLUB,vec3_origin)) return AdvanceResponse(p);
    }
    if(!p || enemy.GetEntity()!=p || now<spawnArgs.GetInt("rp_read") || now<spawnArgs.GetInt("rp_action_due")) return false;
	const int mode=spawnArgs.GetInt("rp_field_mode");
	const bool lab=mode>=49 && mode<=53 && spawnArgs.GetInt("reprisal_test_desk");
	const bool rocket=hasLaunchers && now<spawnArgs.GetInt("rp_incoming");
	spawnArgs.SetInt("rp_read",now+(lab?122:361+(entityNumber%8)*33));
	if(!CanTakeLimbWound() || p->health<=0 || p->noclip || p->fl.notarget || gameLocal.GetCamera() || p->GetInfluenceLevel() ||
	   p->objectiveSystemOpen || cinematic || AttackInterrupted() || projectile.GetEntity() || attack.Length() ||
	   kickImpactUntil || !physicsObj.OnGround() || !state || state!=idealState || !strstr(state->Name(),"state_Combat") ||
	   (!lab && (!allowMove || !AI_ENEMY_VISIBLE || !AI_ENEMY_IN_FOV || (!rocket && WaitState()) ||
	    spawnArgs.GetInt("reprisal_test_desk") || spawnArgs.GetBool("boss") || spawnArgs.GetBool("reprisal_bench_target"))) ||
	   spawnArgs.FindKey("reprisal_boss_label") || spawnArgs.FindKey("reprisal_pair_peer") || spawnArgs.FindKey("reprisal_guard") ||
	   spawnArgs.FindKey("reprisal_frag_live") || spawnArgs.FindKey("rp_bank_stage") || spawnArgs.GetBool("reprisal_turret") ||
	   spawnArgs.FindKey("reprisal_daze_kind") || spawnArgs.FindKey("rp_evade_start") || spawnArgs.FindKey("rp_action_end")) return false;
	const bool imp=!idStr::Icmp(GetEntityDefName(),"monster_demon_imp");
	const bool knight=!idStr::Icmp(GetEntityDefName(),"monster_demon_hellknight");
	if(!imp && !knight && !rocket && !Guard(*this)) return false;
	const idVec3 org=physicsObj.GetOrigin();
	idVec3 to=p->GetPhysics()->GetOrigin()-org;
	if(idMath::Fabs(to.z)>55) return false;
	to.z=0;
	const float d=to.Normalize();
	const idVec3 side(-to.y,to.x,0);
	if (imp && d>=80 && d<352 && health*100<=spawnArgs.GetInt("health")*43 && !spawnArgs.GetBool("rp_fled") && CanSee(p,false)) {
        for(int i:{1,-1}) {
            idVec3 slide=-to*103.f+side*(i*79.f);
            if(ResponseLane(slide) && StartResponse(RETREAT,slide)) {
                spawnArgs.SetBool("rp_fled",true);
                return AdvanceResponse(p);
            }
        }
    }
    if(knight && d>143 && d<505 && !spawnArgs.GetBool("rp_brawler") && now>=p->spawnArgs.GetInt("reprisal_big_tell_ready") && CanSee(p,false)) {
        idEntity *nearby[16];
        const int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(org).Expand(110.f),CONTENTS_BODY,nearby,16);
        for(int j=0;j<n;++j) {
            if(!nearby[j]->IsType(idAI::Type)) continue;
            idAI *z=static_cast<idAI*>(nearby[j]);
            if(!response::Throwable(*this,*z) || !z->physicsObj.OnGround() || z->enemy.GetEntity()!=p || !CanSee(z,false)) continue;
            idVec3 diff=z->physicsObj.GetOrigin()-org;
            if(idMath::Fabs(diff.z)>11 || diff.LengthSqr()>Square(108.f) || diff*to<7.f) continue;
            if(!StartResponse(HURL,diff)) return false;
            spawnArgs.SetInt("rp_carried",gameLocal.GetSpawnId(z));
            p->spawnArgs.SetInt("reprisal_big_tell_ready",now+2600);
            return AdvanceResponse(p);
        }
    }
    if(knight) {
		if(d>106 || d<41 || to*viewAxis[0]<.69f || now<p->spawnArgs.GetInt("rp_held_until") ||
		   (!lab && (now<p->spawnArgs.GetInt("reprisal_big_tell_ready") || gameLocal.random.RandomInt(3))) || !CanSee(p,false)) return false;
		if(!StartResponse(CATCH,vec3_origin)) return false;
		p->spawnArgs.SetInt("reprisal_big_tell_ready",now+2190);
		return AdvanceResponse(p);
	}
	if(rocket) {
		spawnArgs.Delete("rp_incoming");
		if(!lab && gameLocal.random.RandomInt(100)>=52) return false;
		for(int j=0;j<2;++j) {
			idVec3 step=side*((entityNumber+j)%2?91.f:-91.f);
			if(ResponseLane(step) && StartResponse(EVADE,step)) return AdvanceResponse(p);
		}
		return false;
	}
	if(hasLaunchers || d<150 || d>820 || (!imp && (health*100>spawnArgs.GetInt("health")*42 ||
	   spawnArgs.GetBool("reprisal_range_disarmed"))) || (lab && spawnArgs.GetBool("rp_partner"))) return false;
	if(!lab && gameLocal.random.RandomInt(100)>(imp?28:71)) return false;
	// Pair only with nearby combatants. Cap candidates in large horde fights.
	int budget=18;
	for(idActor *e=p->enemyList.Next();e && budget--;e=e->enemyNode.Next()) {
		if(e==this || !e->IsType(idAI::Type) || e->fl.isDormant || e->team!=team || e->health<=0) continue;
		idAI *ally=static_cast<idAI*>(e);
		if(ally->GetEnemy()!=p || !ally->CanTakeLimbWound() || ally->cinematic || ally->kickImpactUntil ||
		   ally->AttackInterrupted() || ally->projectile.GetEntity() || ally->attack.Length() ||
		   ally->spawnArgs.FindKey("reprisal_pair_peer") || ally->spawnArgs.FindKey("reprisal_guard") ||
		   ally->spawnArgs.FindKey("reprisal_daze_kind") || ally->spawnArgs.FindKey("rp_evade_start") ||
		   ally->spawnArgs.FindKey("reprisal_frag_live") || ally->spawnArgs.GetBool("reprisal_turret") ||
		   ally->spawnArgs.GetInt("reprisal_test_desk")!=spawnArgs.GetInt("reprisal_test_desk") ||
		   now<ally->spawnArgs.GetInt("rp_action_due") || !ally->state || !strstr(ally->state->Name(),"state_Combat") ||
		   (!lab && (!ally->AI_ENEMY_VISIBLE || ally->WaitState() || !ally->allowMove)) ||
		   (imp?idStr::Icmp(ally->GetEntityDefName(),"monster_demon_imp")!=0:!Guard(*ally))) continue;
		idVec3 gap=ally->physicsObj.GetOrigin()-org;
		if(idMath::Fabs(gap.z)>15 || gap.LengthSqr()>Square(imp?338.f:199.f)) continue;
		gap.z=0;
		const float dir=gap*side>=0?1.f:-1.f;
		if(imp) {
			const idVec3 stride=to*Min(129.f,.35f*d)-side*(dir*106);
			if(!ResponseLane(stride) || !ally->CanSee(p,false) || !StartResponse(CIRCLE,stride)) continue;
			ally->StartResponse(SUPPRESS,vec3_origin);
		} else {
			if(gap*to>-19) continue;
			const idVec3 retreat=gap-to*46.f-side*(dir*61.f);
			if(!ResponseLane(retreat) || !StartResponse(FALLBACK,retreat)) continue;
			if(lab) ally->StartResponse(SCREEN,vec3_origin);
		}
		return AdvanceResponse(p);
	}
	return false;
}

void idAI::ResponseDemo(int mode) {
	idPlayer *p=gameLocal.GetLocalPlayer();
	spawnArgs.Delete("rp_hold_trial");
	if(!p || p->health<=0) return;
	SetEnemy(p); SetState("state_Combat"); SetWaitState(""); allowMove=true;allowPain=true;
	StopMove(MOVE_STATUS_DONE);
	SetAnimState(ANIMCHANNEL_LEGS,"Legs_Idle",2);
	SetAnimState(ANIMCHANNEL_TORSO,"Torso_Idle",2);
	if(mode==49) {
		// Arm the two roles together before either stock script can start a cast.
		if(!spawnArgs.GetBool("rp_partner")) {
			idEntityPtr<idAI> ref;ref.SetSpawnId(spawnArgs.GetInt("rp_partner_id"));
			idAI *ally=ref.GetEntity();
			if(ally && ally->health>0 && ally->spawnArgs.GetInt("rp_field_mode")==49) {
				ally->spawnArgs.Delete("rp_demo_at");
				ally->spawnArgs.Delete("rp_hold_trial");
				ally->SetEnemy(p); ally->SetState("state_Combat"); ally->SetWaitState(""); ally->allowMove=true;
				const idVec3 arc(-158,-86,0);
				if(ResponseLane(arc) && StartResponse(response::CIRCLE,arc))
					ally->StartResponse(response::SUPPRESS,vec3_origin);
			}
		}
	}
	if(mode>=64 && mode<=68 && !spawnArgs.GetBool("rp_partner")) {
        idEntityPtr<idAI> ref;ref.SetSpawnId(spawnArgs.GetInt("rp_partner_id"));
        idAI *ally=ref.GetEntity();
        if(mode==64) spawnArgs.SetBool("reprisal_drive_lab",true);
        if(mode==65 && ally && response::Throwable(*this,*ally) && StartResponse(response::HURL,vec3_origin))
            spawnArgs.SetInt("rp_carried",gameLocal.GetSpawnId(ally));
        if(mode==66) StartResponse(response::CLUB,vec3_origin);
        if(mode==67) {
            health=Max(1,spawnArgs.GetInt("health")/3);
            if(ResponseLane(idVec3(103,79,0))) StartResponse(response::RETREAT,idVec3(103,79,0));
        }
        if(mode==68 && ally && ally->health>0) {
            // Trace a real short burst. The response runs through the campaign feedback callback.
            if(!LaunchProjectile("barrel",ally,true,true)) {
                int graze=1;DamageFeedback(ally,this,graze);
            }
        }
    }
    if(mode==51) spawnArgs.SetBool("reprisal_drive_lab",true);
	if(mode==52) {
		// In demo mode launch a live player rocket from a clear, offset line.
		const idVec3 dest=physicsObj.GetOrigin()+idVec3(0,0,49);
		idVec3 axis=dest-p->GetEyePosition();axis.Normalize();
		const idVec3 at=p->GetEyePosition()+axis*54;
		trace_t check; gameLocal.clip.TracePoint(check,at,dest,MASK_SHOT_BOUNDINGBOX,p);
		if(check.c.entityNum==entityNumber && (at-dest).LengthSqr()>Square(368.f)) {
			idDict args; args.Set("classname","projectile_rocket");args.SetInt("reprisal_test_desk",spawnArgs.GetInt("reprisal_test_desk"));
			idEntity *e=NULL;
			if(gameLocal.SpawnEntityDef(args,&e) && e && e->IsType(idProjectile::Type)) {
				idProjectile *r=static_cast<idProjectile*>(e);
				r->Create(p,at,axis);r->Launch(at,axis,vec3_origin);
			}
		}
	}
	if(mode==53 && !spawnArgs.GetBool("rp_partner")) health=Max(1,spawnArgs.GetInt("health")/3);
	spawnArgs.SetInt("rp_read",0);
}