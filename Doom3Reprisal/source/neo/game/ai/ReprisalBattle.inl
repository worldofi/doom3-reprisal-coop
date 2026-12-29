// Campaign combat additions. State lives in spawnArgs for old save compatibility.
// No global enemy searches: a feud is recorded on actual damaging contacts.
bool idAI::MayFeud() const {
	if ( gameLocal.isMultiplayer || gameLocal.inCinematic || cinematic || num_cinematics || !fl.takedamage || health<=0 ||
	     fl.isDormant || IsHidden() || GetBindMaster() || spawnArgs.GetBool("boss") || spawnArgs.FindKey("reprisal_boss_label") ||
	     spawnArgs.GetBool("reprisal_portal_baron") || spawnArgs.GetBool("reprisal_ally") || spawnArgs.FindKey("reprisal_daze_kind") ||
	     spawnArgs.GetBool("reprisal_bench_target") || spawnArgs.GetBool("reprisal_lab_wait") || spawnArgs.GetBool("no_infighting") ) return false;
	const char *d=GetEntityDefName();
	return !idStr::Icmp(d,"monster_demon_imp") || !idStr::Icmp(d,"monster_demon_pinky") ||
	       !idStr::Icmp(d,"monster_demon_maggot") || !idStr::Icmp(d,"monster_demon_hellknight") ||
	       !idStr::Icmp(d,"monster_demon_mancubus") || !idStr::Icmp(d,"monster_demon_revenant") ||
	       !idStr::Icmp(d,"monster_flying_cacodemon") || !idStr::Icmp(d,"monster_demon_wraith");
}

bool idAI::FriendlyStrike( idAI &source ) {
    if (team==source.team && source.spawnArgs.GetInt("rp_hold_fire")>gameLocal.time) return true;
	if ( team!=source.team || !MayFeud() || !source.MayFeud() || !enemy.GetEntity() ) return false;
	const int now=gameLocal.time;
	if ( now<spawnArgs.GetInt("reprisal_feud_recover") || spawnArgs.FindKey("reprisal_feud_target") ) return true;
	const int attacker=gameLocal.GetSpawnId(&source);
	const int gap=now-spawnArgs.GetInt("reprisal_last_crossfire","-6000");
	if ( attacker!=spawnArgs.GetInt("reprisal_crossfire_source") || gap>4800 ) {
		spawnArgs.SetInt("reprisal_last_crossfire",now);
		spawnArgs.SetInt("reprisal_crossfire_source",attacker);
		return true;
	}
	// A volley/splash on a single tick is a single incident.
	if ( gap<210 || !CanSee(&source,false) ) return true;
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( !p || p->health<=0 || p->team==team ) return true;
	const bool demo=spawnArgs.GetInt("reprisal_test_desk") && spawnArgs.GetInt("reprisal_test_desk")==source.spawnArgs.GetInt("reprisal_test_desk");
	if ( !demo && now<p->spawnArgs.GetInt("reprisal_feud_next") ) return true;
	p->spawnArgs.SetInt("reprisal_feud_next",now+3400);
	for ( int side=0;side<2;++side ) {
		idAI *actor=side ? &source : this;
		if ( actor==&source && (actor->enemy.GetEntity()!=p || actor->spawnArgs.FindKey("reprisal_feud_target")) ) continue;
		idAI *opponent=actor==this?&source:this;
		actor->spawnArgs.SetInt("reprisal_feud_target",gameLocal.GetSpawnId(opponent));
		actor->spawnArgs.SetInt("reprisal_feud_until",now+6300);
		actor->spawnArgs.SetInt("reprisal_feud_recover",now+14900);
		actor->spawnArgs.Delete("reprisal_crossfire_source");
		actor->StopMove(MOVE_STATUS_DONE);
		actor->SetEnemy(opponent);
		actor->TurnToward(opponent->GetPhysics()->GetOrigin());
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Infighting %s against %s at %i\n",GetName(),source.GetName(),now);
	return true;
}

// An actual pair of imp fireballs crosses the forward lane. The test stops
// directing both actors before the normal hostility controller takes over.
bool idAI::DemoCrossfire() {
	const int age=gameLocal.time-spawnArgs.GetInt("reprisal_trial_start");
	const int other=spawnArgs.GetInt("reprisal_trial_peer");
	idEntityPtr<idEntity> ref;
	ref.SetSpawnId(other);
	idEntity *target=ref.GetEntity();
	if ( age<0 || age>2630 || !target || target->health<=0 || target->IsHidden() || !target->IsType(idAI::Type) ||
	     !spawnArgs.GetInt("reprisal_test_desk") || spawnArgs.GetInt("reprisal_test_desk")!=target->spawnArgs.GetInt("reprisal_test_desk") ||
	     !MayFeud() || spawnArgs.FindKey("reprisal_feud_target") || AttackInterrupted() ||
	     (spawnArgs.GetBool("reprisal_trial_thrower") && health<spawnArgs.GetInt("health")) ) {
		spawnArgs.Delete("reprisal_trial_start");
		animator.Clear(ANIMCHANNEL_ALL,gameLocal.time,115);
		return false;
	}
	const bool thrower=spawnArgs.GetBool("reprisal_trial_thrower");
	const int cycle=age/1080, step=age%1080;
	if ( thrower ) { TurnToward(target->GetPhysics()->GetOrigin()); Turn(); }
	if ( !spawnArgs.FindKey("reprisal_trial_cycle") || (thrower && cycle<2 && cycle!=spawnArgs.GetInt("reprisal_trial_cycle")) ) {
		spawnArgs.SetInt("reprisal_trial_cycle",cycle);
		const int anim=animator.GetAnim(thrower?"range_attack1":"idle");
		if ( anim ) {
			if ( thrower ) {
				animator.PlayAnim(ANIMCHANNEL_ALL,anim,gameLocal.time,100);
				animator.CurrentAnim(ANIMCHANNEL_ALL)->SetPlaybackRate(gameLocal.time,1.28f);
				StartSound("snd_createmissile",SND_CHANNEL_WEAPON,0,false,NULL);
			} else animator.CycleAnim(ANIMCHANNEL_ALL,anim,gameLocal.time,90);
			animator.CurrentAnim(ANIMCHANNEL_ALL)->AllowFrameCommands(false);
		}
	}
	if ( thrower && cycle<2 && step>=684 && spawnArgs.GetInt("reprisal_trial_thrown")<=cycle ) {
		spawnArgs.SetInt("reprisal_trial_thrown",cycle+1);
		idVec3 hand; idMat3 palm;
		const jointHandle_t id=animator.GetJointHandle("Rhand");
		if ( id<0 || !GetJointWorldTransform(id,gameLocal.time,hand,palm) ) hand=GetEyePosition();
		const idVec3 aim=target->GetPhysics()->GetAbsBounds().GetCenter()+idVec3(0,0,6);
		idVec3 dir=aim-hand; dir.Normalize();
		idDict a;
		a.Set("classname","projectile_impfireball");
		a.SetInt("reprisal_test_desk",spawnArgs.GetInt("reprisal_test_desk"));
		idEntity *e=NULL;
		if ( gameLocal.SpawnEntityDef(a,&e) && e && e->IsType(idProjectile::Type) ) {
			idProjectile *ball=static_cast<idProjectile*>(e);
			ball->Create(this,hand,dir);
			ball->Launch(hand,dir,vec3_origin,0,1,.65f);
			StartSound("snd_attackmissile",SND_CHANNEL_WEAPON,0,false,NULL);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Crossfire shot %d at %i\n",cycle+1,gameLocal.time);
		}
	}
	physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false);
	RunPhysics();
	return true;
}

void idAI::CheckFeud() {
	idActor *opponent=enemy.GetEntity();
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( opponent && opponent!=p && opponent->health>0 && !opponent->IsHidden() && !opponent->cinematic &&
	     gameLocal.GetSpawnId(opponent)==spawnArgs.GetInt("reprisal_feud_target") &&
	     gameLocal.time<spawnArgs.GetInt("reprisal_feud_until") && !gameLocal.inCinematic && !cinematic && !num_cinematics ) return;
	const bool bound=opponent && opponent!=p && gameLocal.GetSpawnId(opponent)==spawnArgs.GetInt("reprisal_feud_target");
	spawnArgs.Delete("reprisal_feud_target");
	spawnArgs.Delete("reprisal_feud_until");
	if ( bound && opponent->team==team ) ClearEnemy();
	if ( health>0 && !AI_DEAD && !enemy.GetEntity() && p && p->health>0 && !p->fl.notarget &&
	     !gameLocal.inCinematic && !cinematic && !num_cinematics && CanSee(p,false) ) SetEnemy(p);
}

namespace {
enum rushPhase_t { COIL=1, DRIVE, CRASH, RECENTER, CLAW };
static float RushEase( float t ) {
	t=idMath::ClampFloat(0,1,t);
	return t*t*(3-2*t);
}
static float RushPulse( int t, int a, int b, int c ) {
	return RushEase((t-a)/float(b-a))*(1-RushEase((t-b)/float(c-b)));
}
}

// Animated additives ride the run/pain cycles. The root stays under monster
// physics even during the recoil, with no reposition or replacement actor.
void idAI::RushPose( int phase, int age, bool pinky ) {
	const int now=gameLocal.time;
	const float beat=idMath::Sin(age*.024f);
	float bow=0, head=0, lean=0, shrug=0, bite=0, sink=0;
	if ( phase==COIL ) {
		const float gather=RushEase(age/480.f), bark=RushPulse(age,60,220,525);
		bow=9*gather-4*bark; head=-13*bark+9*gather; sink=-4*gather;
		lean=-4*RushPulse(age,0,320,650); shrug=8*gather; bite=14*bark;
	} else if ( phase==DRIVE ) {
		const float plant=RushEase(age/190.f);
		bow=9+3*plant+1.4f*beat; head=8-5*plant-2*beat; sink=-4+2*plant;
		lean=2.7f*beat; shrug=7+2*beat;
	} else if ( phase==CRASH ) {
		const float stop=RushPulse(age,0,69,235), toss=RushPulse(age,54,190,420);
		const float wilt=RushEase((age-160)/288.f);
		bow=10+12*stop-16*toss+5*wilt; head=5+14*stop-20*toss+8*wilt;
		lean=8*toss+4*idMath::Sin(age*.014f)*wilt; bite=13*toss+7*wilt;
		shrug=11*stop-5*toss; sink=-2-6*stop-4*wilt;
	} else if ( phase==RECENTER ) {
		const float lift=1-RushEase(age/490.f), shake=RushPulse(age,0,170,455);
		head=12*lift-8*shake; bow=14*lift; lean=shake*9*idMath::Sin(.033f*age);
		bite=6*lift; sink=-5*lift;
	} else if ( phase==CLAW ) {
		bow=6*RushPulse(age,0,214,520); lean=4*RushPulse(age,12,140,365);
	}
	// Reserve clearance for the chin and teeth over the imported paw cycle.
	// Lift from the neck, leaving the planted feet on the floor.
	if ( pinky ) {
		if ( phase==DRIVE ) { head-=6.5f*RushEase(age/106.f); sink+=1.2f*RushEase(age/110.f); }
		if ( phase==CRASH ) {
			const float compress=RushPulse(age,0,73,244);
			head-=6.5f+7.3f*compress;
			// Plant against the impact, let the weight sag, then shake twice.
			const float sag=RushPulse(age,162,502,1293);
			const float shake=RushPulse(age,665,959,1525);
			head+=11*sag-5*shake;
			lean+=shake*14*idMath::Sin((age-664)*.023f);
			bite+=6*sag+4*shake;
			shrug+=7*compress-6*sag;
			sink-=2.2f*sag;
			sink+=1.15f+4.05f*compress;
		}
		if ( phase==RECENTER ) { head-=6.5f*(1.f-RushEase(age/337.f)); sink+=1.15f*(1.f-RushEase(age/414.f)); }
	}
	const float scale=pinky?1.f:.64f;
	auto joint=[&](const char *name,const idAngles &angles) {
		const jointHandle_t j=animator.GetJointHandle(name);
		if ( j==INVALID_JOINT ) return;
		if ( !phase ) animator.ClearJoint(j);
		else animator.SetJointAxis(j,JOINTMOD_WORLD,(angles*scale).ToMat3());
	};
	joint("Chest",idAngles(bow,0,lean)); joint("Head",idAngles(head,-lean*1.35f,lean*.33f));
	joint("Jaw",idAngles(bite,0,0));
	if ( pinky ) {
		joint("LShldr",idAngles(shrug,0,lean)); joint("Rshldr",idAngles(shrug,0,-lean));
		const jointHandle_t body=animator.GetJointHandle("Body");
		if ( body>=0 && phase ) animator.SetJointPos(body,JOINTMOD_WORLD,idVec3(0,0,sink));
		else if ( body>=0 ) animator.ClearJoint(body);
	}
}

void idAI::StopRush() {
	if ( !spawnArgs.FindKey("reprisal_drive_phase") ) return;
	RushPose(0,0,spawnArgs.GetBool("reprisal_drive_pinky"));
	spawnArgs.Delete("reprisal_drive_phase");
	spawnArgs.Delete("reprisal_drive_lab");
	spawnArgs.SetInt("reprisal_drive_next",gameLocal.time+(spawnArgs.GetBool("reprisal_drive_pinky")?6800:3300));
	if ( !AttackInterrupted() && !cinematic && !num_cinematics && health>0 && !AI_DEAD && !spawnArgs.FindKey("reprisal_daze_kind") ) {
		animator.Clear(ANIMCHANNEL_ALL,gameLocal.time,170);
		if ( !IsHidden() && move.moveType==MOVETYPE_ANIM && !gameLocal.inCinematic ) {
			SetWaitState("");
			SetAnimState(ANIMCHANNEL_TORSO,"Torso_Idle",4);
			SetAnimState(ANIMCHANNEL_LEGS,"Legs_Idle",4);
		}
	}
	physicsObj.SetDelta(vec3_origin);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Rush released %s\n",GetName());
}

// Do not open scripted barriers, explosive barrels or metal cargo boxes.
static bool RushTimber(idEntity *e) {
	if ( !e || e->GetBindMaster() || e->targets.Num() || e->IsHidden() ) return false;
	if ( e->IsType(idStaticEntity::Type) && e->spawnArgs.GetInt("reprisal_panel_hp")>0 &&
	     !e->spawnArgs.GetBool("reprisal_panel_steel") ) return true;
	const char *model=e->spawnArgs.GetString("model");
	return (e->IsType(idStaticEntity::Type) || e->IsType(idMoveable::Type)) &&
	       !e->IsType(idExplodingBarrel::Type) && (e->spawnArgs.GetBool("reprisal_brittle_wood") ||
	       ((idStr::FindText(model,"wood",false)>=0 || idStr::FindText(model,"timber",false)>=0) &&
	        (idStr::FindText(model,"crate",false)>=0 || idStr::FindText(model,"box",false)>=0))) &&
	       (e->GetPhysics()->GetAbsBounds()[1]-e->GetPhysics()->GetAbsBounds()[0]).LengthSqr()<Square(127.f);
}
static bool RushLoose(idEntity *e) {
	return e && e->IsType(idMoveable::Type) && !e->IsType(idExplodingBarrel::Type) && !e->GetBindMaster() &&
	       !e->targets.Num() && e->GetPhysics()->IsPushable() && (e->GetPhysics()->GetMass()<=130.f ||
	       idStr::FindText(e->spawnArgs.GetString("model"),"/chairs/",false)>=0);
}
bool idAI::BattleRush( bool pinky ) {
	const int now=gameLocal.time;
	idPlayer *p=gameLocal.GetLocalPlayer();
	int phase=spawnArgs.GetInt("reprisal_drive_phase");
	const bool lab=spawnArgs.GetBool("reprisal_drive_lab") && spawnArgs.GetInt("reprisal_test_desk");
	const bool wounded=!pinky && (spawnArgs.GetBool("rp_brawler") || health*100<=spawnArgs.GetInt("health","900")*35);
	if ( !phase && ((!pinky && !wounded) || now<spawnArgs.GetInt("reprisal_drive_next")) ) return false;
	if ( !p || enemy.GetEntity()!=p || !CanTakeLimbWound() || p->health<=0 || p->fl.notarget || p->noclip ||
	     cinematic || gameLocal.GetCamera() || p->GetInfluenceLevel() || p->objectiveSystemOpen || AttackInterrupted() ||
	     kickImpactUntil || bootPushUntil || spawnArgs.FindKey("reprisal_daze_kind") || spawnArgs.FindKey("reprisal_knight_slam") ||
	     spawnArgs.GetBool("boss") || spawnArgs.FindKey("reprisal_boss_label") || spawnArgs.GetBool("reprisal_portal_baron") ||
	     spawnArgs.FindKey("reprisal_pair_move") || spawnArgs.GetBool("reprisal_bench_target") || spawnArgs.GetBool("reprisal_turret") ||
	     !state || state!=idealState || !strstr(state->Name(),"state_Combat") ) {
		if ( phase ) StopRush();
		return false;
	}
	const idVec3 org=physicsObj.GetOrigin(), target=p->GetPhysics()->GetOrigin();
	idVec3 dir=target-org;
	const float dz=dir.z;
	dir.z=0;
	const float distance=dir.Normalize();
	if (pinky && lab && (spawnArgs.GetInt("rp_field_mode")==51 || spawnArgs.GetInt("rp_field_mode")==64)) dir=idVec3(-1,0,0);
	auto clip=[&](const char *name,int blend,float speed,bool cycle) {
		int anim=animator.GetAnim(name);
		if ( !anim ) anim=animator.GetAnim("idle");
		if ( cycle ) animator.CycleAnim(ANIMCHANNEL_ALL,anim,now,blend);
		else animator.PlayAnim(ANIMCHANNEL_ALL,anim,now,blend);
		idAnimBlend *track=animator.CurrentAnim(ANIMCHANNEL_ALL);
		track->SetPlaybackRate(now,speed);
		track->AllowFrameCommands(false);
	};
	auto setPhase=[&](int next) {
		phase=next;
		spawnArgs.SetInt("reprisal_drive_phase",phase);
		spawnArgs.SetInt("reprisal_drive_start",now);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Rush %s phase %d at %i pos %s\n",GetName(),phase,now,physicsObj.GetOrigin().ToString(1));
	};
	if ( !phase ) {
		if ( !physicsObj.OnGround() || !allowMove || projectile.GetEntity() || attack.Length() ||
		     (!lab && (AI_PAIN || WaitState() || !AI_ENEMY_VISIBLE || !AI_ENEMY_IN_FOV || now<p->spawnArgs.GetInt("reprisal_big_tell_ready"))) ||
		     idMath::Fabs(dz)>58 || distance<(lab?145.f:pinky?198.f:144.f) || distance>(lab?890.f:pinky?594.f:490.f) ||
		     (!lab && dir*viewAxis[0]<.78f) || !animator.GetAnim(pinky?"run":"walk") ) return false;
		// Commit to a clear lane or a fragile obstruction.
		trace_t check;
		gameLocal.clip.TracePoint(check,org+idVec3(0,0,40),org+dir*118+idVec3(0,0,40),MASK_SOLID,this);
		idEntity *e=gameLocal.GetTraceEntity(check);
		if ( check.fraction<1 && (!pinky || !e || (!RushTimber(e) && !RushLoose(e) &&
		     (!e->IsType(idBrittleFracture::Type) || !static_cast<idBrittleFracture*>(e)->IsBreakableGlass()))) ) {
			spawnArgs.SetInt("reprisal_drive_next",now+535); return false;
		}
		StopMove(MOVE_STATUS_DONE);
		spawnArgs.SetBool("reprisal_drive_pinky",pinky);
		spawnArgs.SetVector("reprisal_drive_dir",dir);
		spawnArgs.SetInt("reprisal_drive_until",now+4900);
		spawnArgs.SetInt("reprisal_drive_hits",0);
		spawnArgs.SetInt("reprisal_drive_beat",0);
		spawnArgs.SetBool("reprisal_drive_hit",false);
		p->spawnArgs.SetInt("reprisal_big_tell_ready",now+1780);
		setPhase(COIL);
		animator.ClearAllAnims(now,125);
		clip(pinky?"roar1":"sight",136,1.36f,false);
		StartSound("snd_sight1",SND_CHANNEL_VOICE,0,false,NULL);
	}
	if ( now>spawnArgs.GetInt("reprisal_drive_until") ) { StopRush(); return false; }
	int age=now-spawnArgs.GetInt("reprisal_drive_start");
	idVec3 step=vec3_origin;
	idVec3 locked=spawnArgs.GetVector("reprisal_drive_dir");
	const float dt=MS2SEC(gameLocal.msec);
	if ( phase==COIL ) {
		TurnToward(org+locked*250); Turn();
		if ( age>=(pinky?700:530) ) {
			setPhase(DRIVE); age=0;
			clip(pinky?"run":"walk",109,pinky?1.32f:1.55f,true);
		}
	}
	if ( phase==DRIVE ) {
		if ( !pinky ) {
			if ( AI_ENEMY_VISIBLE && age<1040 ) {
				TurnToward(target); Turn();
				locked=viewAxis[0];
			}
			if ( distance<111 && dir*viewAxis[0]>.64f ) {
				if ( spawnArgs.GetBool("rp_brawler") ) { StopRush(); PressureMove(); return false; }
				setPhase(CLAW); age=0; clip("melee_attack3",86,1.17f,false);
			}
		}
		if ( phase==DRIVE ) {
			const float speed=(pinky?428.f:198.f)*(.47f+.53f*RushEase(age/215.f));
			const float stride=speed*dt;
			trace_t ground;
			// Keep the landing sample behind the shoulder of the swept hull.
			// A point beyond the wall could see empty space outside the map.
			const idVec3 look=org+locked*(stride+physicsObj.GetBounds()[1].x*.73f);
			gameLocal.clip.TracePoint(ground,look+idVec3(0,0,22),look-idVec3(0,0,44),MASK_SOLID,this);
			// Starting the downward probe inside the wall is not a ledge.
			// Let the full shoulder sweep below classify that contact.
			if ( ground.fraction>=1 || (ground.fraction>0 && ground.c.normal.z<.61f) || age>(pinky?(lab?2150:1740):1970) ) {
				setPhase(RECENTER); age=0; clip("idle",175,1,true);
			} else {
				if ( now>=spawnArgs.GetInt("reprisal_drive_beat") ) {
					StartSound("snd_footstep",SND_CHANNEL_BODY,0,false,NULL);
					spawnArgs.SetInt("reprisal_drive_beat",now+(pinky?188:348));
				}
				step=locked*stride;
				idBounds hull=physicsObj.GetBounds();
				hull[0].z+=10; hull[1].z-=4;
				trace_t hit;
				gameLocal.clip.TraceBounds(hit,org,org+locked*(stride+5),hull,MASK_MONSTERSOLID,this);
				idEntity *e=hit.fraction<1 ? gameLocal.GetTraceEntity(hit) : NULL;
				if ( e && e!=this ) {
					bool proceed=pinky && e->spawnArgs.GetInt("rp_bowled")>now;
                    if(proceed) { /* allow a struck body to clear the sweeping shoulder */ }
                    else 
					if ( pinky && gameLocal.world && RushTimber(e) ) {
						idEntity *pieces[18];
						const int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(hit.endpos).Expand(53),CONTENTS_SOLID, pieces,18);
						for ( int j=-1;j<n;++j ) {
							idEntity *b=j<0?e:pieces[j];
							if ( !RushTimber(b) || (j>=0 && (!b->spawnArgs.FindKey("reprisal_panel_hp") ||
							     b->spawnArgs.GetInt("reprisal_test_desk")!=e->spawnArgs.GetInt("reprisal_test_desk"))) ) continue;
							gameLocal.world->PanelSplinters(*b,locked);
							if ( b->spawnArgs.FindKey("reprisal_panel_hp") ) {
								auto *board=static_cast<idStaticEntity*>(b);
								board->StrikeBarricade(32,false); board->StrikeBarricade(32,false);
							}
							b->Hide(); b->GetPhysics()->SetContents(0);
						}
						proceed=true;
						if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field breached timber %s\n",e->GetName());
					} else if ( pinky && gameLocal.world && RushLoose(e) ) {
						if ( now>=spawnArgs.GetInt("rp_ram_push") ) {
							gameLocal.world->DisplaceProps(*this,org+idVec3(0,0,28),locked,111,true);
							spawnArgs.SetInt("rp_ram_push",now+105);
						}
						proceed=true;
					} else if ( pinky && e->IsType(idBrittleFracture::Type) ) {
						idBrittleFracture *pane=static_cast<idBrittleFracture*>(e);
						if ( pane->IsBreakableGlass() ) {
							proceed=pane->BreakForGrenade(*this,*this,hit,locked*3800);
							if ( proceed && g_debugDamage.GetBool() ) gameLocal.Printf("Rampage broke glass\n");
						}
					} else if ( e==p ) {
						if ( pinky ) {
							const idDict *melee=gameLocal.FindEntityDefDict("melee_pinky_back",false);
							if ( melee ) ApplyMeleeHit(p,"melee_pinky_back",*melee);
						} else { setPhase(CLAW); age=0; clip("melee_attack3",96,1.17f,false); }
					} else if ( pinky && e->IsType(idAI::Type) && spawnArgs.GetInt("reprisal_drive_hits")<5 ) {
						idAI &victim=*static_cast<idAI*>(e);
						const float sign=(victim.GetPhysics()->GetOrigin()-org)*viewAxis[1]<0 ? -1.f:1.f;
						if ( !victim.cinematic && !victim.num_cinematics && !victim.spawnArgs.GetBool("reprisal_ally") &&
						     !victim.spawnArgs.GetBool("boss") && !victim.spawnArgs.FindKey("reprisal_boss_label") &&
						     victim.health>0 && !victim.spawnArgs.FindKey("reprisal_daze_kind") && !victim.spawnArgs.FindKey("reprisal_pair_move") &&
                             victim.BeginImpactFall(locked*202+viewAxis[1]*(sign*293)+idVec3(0,0,129)) ) {
							victim.spawnArgs.SetInt("rp_bowled",now+345);
                            victim.spawnArgs.Delete("rp_demo_at");
                            victim.spawnArgs.Delete("rp_hold_trial");
                            StartSoundShader(declManager->FindSound("reprisal_bash_enemy"),SND_CHANNEL_BODY,0,false,NULL);
                            spawnArgs.SetInt("reprisal_drive_hits",spawnArgs.GetInt("reprisal_drive_hits")+1);
							proceed=true;
							if ( g_debugDamage.GetBool() ) gameLocal.Printf("Rampage trampled %s\n",victim.GetName());
						}
					}
					if ( !proceed && phase==DRIVE ) {
						step.Zero();
						const bool wall=pinky && (hit.c.entityNum==ENTITYNUM_WORLD || e->IsType(idStaticEntity::Type) || e->IsType(idDoor::Type));
						if ( g_debugDamage.GetBool() ) gameLocal.Printf("Rush contact %s wall %d\n",e->GetName(),int(wall));
						setPhase(wall?CRASH:RECENTER); age=0;
						clip(wall?"pain_head":"idle",55,wall?.86f:1.f,!wall);
						if ( wall ) {
							StartSound("snd_pain",SND_CHANNEL_VOICE,0,false,NULL);
							StartSoundShader(declManager->FindSound("solid_impact"),SND_CHANNEL_BODY,0,false,NULL);
						}
					}
				}
			}
		}
	} else if ( phase==CRASH ) {
		if ( age<175 ) step=-locked*(dt*116.f*(1-RushEase(age/175.f)));
		if ( age>=1550 ) { setPhase(RECENTER); age=0; clip("idle",190,1,true); }
	} else if ( phase==RECENTER ) {
		if ( age>=490 ) { StopRush(); return false; }
	} else if ( phase==CLAW ) {
		if ( age>=405 && !spawnArgs.GetBool("reprisal_drive_hit") ) {
			spawnArgs.SetBool("reprisal_drive_hit",true);
			if ( distance<123 && viewAxis[0]*dir>.55f && idMath::Fabs(dz)<65 && CanSee(p,false) ) {
				const idDict *def=gameLocal.FindEntityDefDict("melee_hellknightLeftClaw",false);
				if ( def ) ApplyMeleeHit(p,"melee_hellknightLeftClaw",*def);
			}
		}
		if ( age>=955 ) { StopRush(); return false; }
	}
	if ( health<=0 || !spawnArgs.FindKey("reprisal_drive_phase") ) return false;
	RushPose(phase,age,pinky);
	physicsObj.SetDelta(step); physicsObj.ForceDeltaMove(false);
	RunPhysics();
	AI_ONGROUND=physicsObj.OnGround();
	return true;
}

