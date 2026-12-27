// Cover, wall and ceiling tests are done when choosing a maneuver. The
// second test at release only uses the saved point, never a hidden actor.
namespace {
bool AttackArc(idAI &actor,const idVec3 &from,const idVec3 &to,float gravity,
               float flight,const idBounds &hull,int samples,idVec3 &velocity,int mask=MASK_SHOT_BOUNDINGBOX) {
	velocity=(to-from)/flight+idVec3(0,0,.5f*gravity*flight);
	idVec3 last=from;
	for ( int i=1;i<=samples;++i ) {
		const float t=i*flight/samples;
		const idVec3 at=from+velocity*t-idVec3(0,0,.5f*gravity*t*t);
		trace_t check;
		if ( gameLocal.clip.TraceBounds(check,last,at,hull,mask,&actor) ) {
			// A direct interception by the intended victim is valid. An ally,
			// a lintel or a closed door always vetoes the shot.
			return gameLocal.GetTraceEntity(check)==actor.GetEnemy() && i>samples/2;
		}
		last=at;
	}
	return true;
}

bool FlushArc(idAI &guard,const idVec3 &start,const idVec3 &mark,idVec3 &v) {
	if ( (mark-start).ToVec2().LengthSqr()<Square(207.f) ) return false;
	const float nominal=idMath::ClampFloat(.74f,1.08f,(mark-start).Length()/568.f);
	for ( float flight:{nominal,nominal+.15f,nominal-.13f} ) {
		if ( !AttackArc(guard,start,mark,800.f,flight,idBounds(vec3_origin).Expand(4),11,v) ) continue;
		idEntity *nearby[48];
		const int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(mark).Expand(132),CONTENTS_BODY,nearby,48);
		for ( int i=0;i<n;++i ) {
			idEntity *e=nearby[i];
			if ( e!=guard.GetEnemy() && e->health>0 && e->IsType(idActor::Type) ) return false;
		}
		return n<48;
	}
	return false;
}
}

bool idAI::ManeuverReady(const idPlayer *p) const {
	if ( !p || p->health<=0 || p->fl.notarget || p->noclip || p->IsHidden() || p->spectating ||
	     enemy.GetEntity()!=p || !CanTakeLimbWound() || gameLocal.GetCamera() || p->GetPrivateCameraView() ||
	     !gameLocal.world || cinematic || kickImpactUntil || bootPushUntil || AttackInterrupted() ||
	     spawnArgs.GetInt("remake_sever_mask") || spawnArgs.FindKey("reprisal_daze_kind") ||
	     spawnArgs.FindKey("reprisal_hook_tug") || spawnArgs.GetBool("reprisal_bench_target") ||
	     spawnArgs.GetBool("reprisal_ally") || physicsObj.GetGravityNormal().z>-.99f ) return false;
	return state && state==idealState && (strstr(state->Name(),"::state_Combat") || strstr(state->Name(),"::state_LostCombat"));
}

bool idAI::TryFlush(idPlayer *p) {
	const int now=gameLocal.time;
	const bool drill=spawnArgs.GetInt("rp_field_mode")==39;
	if ( (!drill && spawnArgs.GetInt("reprisal_test_desk")) || now<spawnArgs.GetInt("rp_flush_check") ||
	     spawnArgs.FindKey("reprisal_pair_peer") || spawnArgs.GetInt("reprisal_cover_role") ||
	     spawnArgs.FindKey("reprisal_seat_start") || spawnArgs.FindKey("reprisal_mag_until") ||
	     !ManeuverReady(p) || !physicsObj.OnGround() ) return false;
	spawnArgs.SetInt("rp_flush_check",now+172+entityNumber%4*13);
	// A brief peek over the same low lip does not reset the clock, but
	// seeing the player out in the open or moving to a new cover does.
	const bool sample=AI_ENEMY_VISIBLE && AI_ENEMY_IN_FOV;
	const idVec3 foot=physicsObj.GetOrigin(),eye=GetEyePosition();
	if ( drill && spawnArgs.FindKey("rp_flush_stage") && now-spawnArgs.GetInt("rp_flush_seen")>4500 ) {
		spawnArgs.Delete("rp_flush_stage");
		spawnArgs.Delete("rp_flush_since");
	}
	const bool staged=drill && spawnArgs.FindKey("rp_flush_stage");
	if ( sample && !staged ) {
		idVec3 spot=p->GetPhysics()->GetOrigin();
		if ( idMath::Fabs(p->GetPhysics()->GetLinearVelocity().z)>70 ) return false;
		if ( (spot-spawnArgs.GetVector("rp_flush_mark")).LengthSqr()>Square(68.f) )
			spawnArgs.Delete("rp_flush_since");
		spawnArgs.SetVector("rp_flush_mark",spot);
		spawnArgs.SetInt("rp_flush_seen",now);
	}
	const int recent=now-spawnArgs.GetInt("rp_flush_seen","-10000");
	if ( recent<0 || recent>4500 || (!sample && !staged && AI_ENEMY_VISIBLE) ) {
		spawnArgs.Delete("rp_flush_since"); return false;
	}
	const idVec3 spot=spawnArgs.GetVector("rp_flush_mark"),delta=spot-foot;
	if ( delta.LengthSqr()<Square(241.f) || delta.LengthSqr()>Square(672.f) || idMath::Fabs(delta.z)>76 ) {
		spawnArgs.Delete("rp_flush_since");
		return false;
	}
	trace_t barrier;
	const idVec3 target=spot+idVec3(0,0,29);
	const bool low=gameLocal.clip.TracePoint(barrier,eye,target,MASK_SOLID,this) &&
		idMath::Fabs(barrier.c.normal.z)<.43f && (barrier.endpos-spot).ToVec2().LengthSqr()<Square(178.f);
	// At a corner the last visible point can lie just outside the lip.
	// Only use a flank with nearby cover, not an arbitrary lost sighting.
	bool edge=false;
	if ( !low && !sample && recent>100 ) {
		idVec3 side(-delta.y,delta.x,0); side.Normalize();
		for ( float f:{-48.f,48.f} ) {
			if ( gameLocal.clip.TracePoint(barrier,eye,target+side*f,MASK_SOLID,this) &&
			     idMath::Fabs(barrier.c.normal.z)<.43f && (barrier.endpos-spot).ToVec2().LengthSqr()<Square(132.f) ) { edge=true; break; }
		}
	}
	if ( !low && !edge ) { spawnArgs.Delete("rp_flush_since"); return false; }
	if ( !staged && (!spawnArgs.FindKey("rp_flush_origin") ||
	     (spot-spawnArgs.GetVector("rp_flush_origin")).ToVec2().LengthSqr()>Square(68.f)) ) {
		spawnArgs.SetVector("rp_flush_origin",spot);
		spawnArgs.Delete("rp_flush_since");
	}
	if ( !spawnArgs.FindKey("rp_flush_since") ) spawnArgs.SetInt("rp_flush_since",now);
	if ( now-spawnArgs.GetInt("rp_flush_since")<(staged?1190:2130) || now<spawnArgs.GetInt("reprisal_frag_check") ||
	     (!drill && now<gameLocal.world->spawnArgs.GetInt("reprisal_frag_safe")) || !allowMove ||
	     WaitState() || projectile.GetEntity() || attack.Length() || AI_PAIN ) return false;
	idVec3 v;
	// Put the grenade beside the last boot print. A direct chest hit can
	// bounce all the way back out of cover. Reject unsupported ledges.
	idVec3 side(-delta.y,delta.x,0); side.Normalize();
	const idVec3 mark0=spot+idVec3(0,0,9);
	idVec3 mark=mark0;
	bool safe=false;
	for ( float off:{37.f,-37.f,0.f} ) {
		const idVec3 candidate=mark0+side*off;
		trace_t floor;
		if ( !gameLocal.clip.TracePoint(floor,candidate+idVec3(0,0,7),candidate-idVec3(0,0,22),MASK_SOLID,this) ||
		     floor.c.normal.z<.75f || idMath::Fabs(floor.endpos.z-spot.z)>9 ) continue;
		mark=floor.endpos+idVec3(0,0,7);
		if ( FlushArc(*this,foot+idVec3(0,0,61),mark,v) ) { safe=true; break; }
	}
	if ( !safe ) {
		spawnArgs.SetInt("rp_flush_check",now+540);
		return false;
	}
	spawnArgs.SetBool("rp_flushing",true);
	spawnArgs.SetVector("reprisal_frag_mark",mark);
	if ( !GuardOrdnance() ) { spawnArgs.Delete("rp_flushing"); return false; }
	spawnArgs.Delete("rp_flush_since");
	spawnArgs.Delete("rp_flush_stage");
	spawnArgs.Delete("rp_flush_seen");
	spawnArgs.SetInt("reprisal_frag_check",now+19200);
	if ( !drill ) gameLocal.world->spawnArgs.SetInt("reprisal_frag_safe",now+10400);
	SquadCall("enpro_watch_yourself");
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Flush armed %s at %s last sight %d ms\n",GetName(),mark.ToString(1),recent);
	return true;
}

// Both maneuvers temporarily own the full-body track. No saved pointers,
// script substitutions or disabled gravity are required for an interruption.
void idAI::FinishManeuver(bool recover) {
	const bool jump=spawnArgs.FindKey("rp_bank")!=NULL;
	if ( jump ) {
		if ( !attack.Icmp("melee_impLeapAttack") ) EndAttack();
		if ( !buckleSide ) {
			const jointHandle_t body=animator.GetJointHandle("Body");
			if ( body!=INVALID_JOINT ) animator.ClearJoint(body);
		}
	} else if ( hasLaunchers ) {
		for ( int i=0;i<2;++i ) {
			if ( podWarning[i]>0 ) SetLauncherWarning(i,0);
			if ( podJoint[i]!=INVALID_JOINT ) animator.ClearJoint(podJoint[i]);
		}
	}
	const char *const keys[]={"rp_bank","rp_salvo","rp_takeoff","rp_surface","rp_aim","rp_cut","rp_shot","rp_flight","rp_roll","rp_side"};
	for ( const char *key:keys ) spawnArgs.Delete(key);
	if ( health>0 && !AttackInterrupted() && !kickImpactUntil && !gameLocal.inCinematic && !cinematic &&
	     !IsHidden() && !IsActiveAF() && GetPhysics()==&physicsObj ) {
		animator.Clear(ANIMCHANNEL_ALL,gameLocal.time,120);
		if ( recover && state && state==idealState && enemy.GetEntity() ) {
			SetAnimState(ANIMCHANNEL_LEGS,"Legs_Idle",3);
			SetAnimState(ANIMCHANNEL_TORSO,"Torso_Idle",3);
			MoveToEnemy();
		}
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Maneuver %s %s at %s\n",GetName(),recover?"complete":"cancel",GetPhysics()->GetOrigin().ToString(1));
}

bool idAI::WallLeap(idPlayer *p) {
	const int now=gameLocal.time;
	int step=spawnArgs.GetInt("rp_bank");
	const bool demo=now<spawnArgs.GetInt("rp_bank_request");
	if ( !step && !demo && (!AI_ENEMY_VISIBLE || !AI_ENEMY_IN_FOV || !AI_FORWARD ||
	     now<spawnArgs.GetInt("rp_bank_due") || spawnArgs.FindKey("rp_evade_request") ||
	     (spawnArgs.GetInt("reprisal_test_desk") && spawnArgs.GetInt("rp_field_mode")!=40)) ) return false;
	if ( !ManeuverReady(p) || AI_PAIN || spawnArgs.FindKey("rp_evade_end") || !allowMove ) {
		if ( step ) FinishManeuver(false);
		return false;
	}
	const idVec3 foot=physicsObj.GetOrigin(),up(0,0,1);
	const float g=physicsObj.GetGravity().Length();
	auto clip=[&](const char *name,int duration,int blend) {
		const int anim=animator.GetAnim(name);
		if ( !anim ) return;
		animator.PlayAnim(ANIMCHANNEL_ALL,anim,now,blend);
		idAnimBlend *track=animator.CurrentAnim(ANIMCHANNEL_ALL);
		track->SetPlaybackRate(now,float(animator.AnimLength(anim))/Max(1,duration));
		track->AllowFrameCommands(false);
	};
	if ( !step ) {
		if ( g<800 || g>1300 || !physicsObj.OnGround() || attack.Length() || projectile.GetEntity() ||
		     WaitState() || !animator.GetAnim("jump_start") || !animator.GetAnim("jump_loop") ||
		     !animator.GetAnim("jump_end") || (!demo && now<p->spawnArgs.GetInt("rp_bank_gap")) ) return false;
		spawnArgs.SetInt("rp_bank_due",now+930+entityNumber%3*89);
		const idVec3 target=p->GetPhysics()->GetOrigin();
		idVec3 dir=target-foot;
		if ( idMath::Fabs(dir.z)>27 || !CanSee(p,false) ) return false;
		dir.z=0;
		const float range=dir.Normalize();
		if ( range<218 || range>488 || (!demo && (dir*viewAxis[0]<.67f || gameLocal.random.RandomInt(100)>=36)) ) return false;
		// Prefer a nearby side wall. Reject doors, panes, narrow pillars,
		// lips, low ceilings and any crossing that clips the monster hull.
		idBounds hull=physicsObj.GetBounds();
		hull[0].z+=3.f;
		const float across=Min(166.f,range*.44f);
		const float offsets[]={.32f,.478f,.574f,.395f};
		const float sign=entityNumber&1?1.f:-1.f;
		for ( int attempt=0;attempt<8;++attempt ) {
			const float s=(attempt&1)?-sign:sign;
			const float forward=range*offsets[attempt/2];
			const idVec3 side=idVec3(-dir.y,dir.x,0)*s;
			const idVec3 probe=foot+dir*forward+up*83.f;
			trace_t h;
			if ( !gameLocal.clip.TracePoint(h,probe,probe+side*across,MASK_SOLID,this) ||
			     h.c.normal*side>-.87f || idMath::Fabs(h.c.normal.z)>.1f || h.fraction*across<53 ) continue;
			idEntity *e=gameLocal.GetTraceEntity(h);
			if ( !e || (e!=gameLocal.world && (!e->IsType(idStaticEntity::Type) || e->GetBindMaster() ||
			     e->GetRenderEntity()->gui[0] || e->targets.Num() || e->IsHidden())) ) continue;
			const idVec3 n=h.c.normal;
			const float radius=Max(hull[1].x,-hull[0].x)*idMath::Fabs(n.x)+Max(hull[1].y,-hull[0].y)*idMath::Fabs(n.y);
			const idVec3 rail=h.endpos+n*(radius+2.5f)-up*35.f;
			// Aim for the inside shoulder when a player hugs the same wall,
			// so the returning hull clears the adjacent jamb.
			const idVec3 landing=target+n*idMath::ClampFloat(0,39,radius+59-(target-h.endpos)*n);
			const idVec3 second=rail+up*2-n*1.6f;
			const float flight=idMath::ClampFloat(.38f,.535f,(landing-second).Length()/605.f);
			idVec3 v;
			if ( !AttackArc(*this,foot,rail,g,.372f,hull,7,v,MASK_MONSTERSOLID) ||
			     !AttackArc(*this,second,landing+up*4,g,flight,hull,10,v,MASK_MONSTERSOLID) ) continue;
			trace_t edge;
			const idVec3 tangent(-n.y,n.x,0);
			bool safe=true;
			for ( float offset:{-19.f,19.f} ) {
				const idVec3 hit=h.endpos+tangent*offset-up*9.f;
				if ( !gameLocal.clip.TracePoint(edge,hit+n*6,hit-n*6,MASK_SOLID,this) ||
				     edge.c.entityNum!=h.c.entityNum || edge.c.normal*n<.98f ) { safe=false; break; }
			}
			if ( !safe ) continue;
			StopMove(MOVE_STATUS_DONE);
			spawnArgs.SetInt("rp_bank",1);
			spawnArgs.SetInt("rp_cut",now);
			spawnArgs.SetInt("rp_bank_due",now+10700+entityNumber%3*550);
			p->spawnArgs.SetInt("rp_bank_gap",now+3590);
			spawnArgs.SetVector("rp_takeoff",rail);
			spawnArgs.SetVector("rp_surface",n);
			spawnArgs.SetVector("rp_aim",landing);
			spawnArgs.SetFloat("rp_roll",s);
			spawnArgs.SetFloat("rp_flight",flight);
			spawnArgs.Delete("rp_bank_request");
			Event_SetAngles(idAngles(0,(rail-foot).ToYaw(),0));
			walkIK.ClearJointMods();
			clip("jump_start",322,69);
			StartSound("snd_attackmelee_1",SND_CHANNEL_VOICE,0,false,NULL);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Wall leap windup %s bank %s aim %s\n",GetName(),rail.ToString(1),landing.ToString(1));
			step=1;
			break;
		}
		if ( !step ) return false;
	}
	const idVec3 rail=spawnArgs.GetVector("rp_takeoff"), aim=spawnArgs.GetVector("rp_aim");
	const idVec3 n=spawnArgs.GetVector("rp_surface");
	const float side=spawnArgs.GetFloat("rp_roll"),flight=spawnArgs.GetFloat("rp_flight");
	const int ms=now-spawnArgs.GetInt("rp_cut");
	const jointHandle_t body=animator.GetJointHandle("Body");
	float lean=0;
	if ( step==1 && ms>=300 ) {
		const float t=.372f;
		physicsObj.SetLinearVelocity((rail-foot)/t+up*(.5f*g*(t-.016f)));
		clip("jump_loop",491,80);
		spawnArgs.SetInt("rp_bank",2);
		spawnArgs.SetInt("rp_cut",now);
	} else if ( step==2 ) {
		lean=side*37*idMath::ClampFloat(0,1,ms/296.f);
		const float gap=(foot-rail)*n;
		if ( ms>462 || (ms>100 && physicsObj.OnGround()) ) { FinishManeuver(true); return false; }
		if ( ms>=300 && gap<5 ) {
			trace_t wall;
			const idVec3 shoulder=foot+up*32;
			if ( (foot-rail).LengthSqr()>Square(26.f) ||
			     !gameLocal.clip.TracePoint(wall,shoulder,shoulder-n*46,MASK_SOLID,this) ||
			     wall.c.normal*n<.95f ) { FinishManeuver(true); return false; }
			// Brake against the wall, then coil for just over a tenth of a second.
			physicsObj.SetLinearVelocity(up*65.f-n*44.f);
			spawnArgs.SetInt("rp_bank",3);
			spawnArgs.SetInt("rp_cut",now);
			StartSound("snd_footstep",SND_CHANNEL_BODY,0,false,NULL);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Wall leap contact %s at %s\n",GetName(),foot.ToString(1));
		}
	} else if ( step==3 ) {
		const float f=idMath::ClampFloat(0,1,ms/138.f);
		lean=side*(37+14*idMath::Sin(f*idMath::PI));
		const float yaw=(aim-foot).ToYaw();
		current_yaw+=idMath::ClampFloat(-12,12,idMath::AngleDelta(yaw,current_yaw));
		ideal_yaw=current_yaw;
		viewAxis=idAngles(0,current_yaw,0).ToMat3();
		if ( ms>=124 ) {
			if ( flight<.30f || flight>.61f || (foot-rail).LengthSqr()>Square(25.f) ) { FinishManeuver(false); return false; }
			Event_SetAngles(idAngles(0,yaw,0));
			physicsObj.SetLinearVelocity((aim+up*3-foot)/flight+up*(.5f*g*(flight-.016f)));
			clip("jump_loop",int(1000*flight),91);
			StartSound("snd_sight8",SND_CHANNEL_VOICE,0,false,NULL);
			BeginAttack("melee_impLeapAttack");
			spawnArgs.SetInt("rp_bank",4);
			spawnArgs.SetInt("rp_cut",now);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Wall leap launch %s toward %s\n",GetName(),aim.ToString(1));
		}
	} else if ( step==4 ) {
		lean=side*35*idMath::ClampFloat(0,1,1-ms/234.f);
		if ( ms>900 ) { FinishManeuver(true); return false; }
		if ( ms>112 && physicsObj.OnGround() ) {
			EndAttack();
			clip("jump_end",378,68);
			spawnArgs.SetInt("rp_bank",5);
			spawnArgs.SetInt("rp_cut",now);
			StartSound("snd_footstep",SND_CHANNEL_BODY,0,false,NULL);
		}
	} else if ( step==5 && ms>=305 ) { FinishManeuver(true); return false; }
	if ( body!=INVALID_JOINT ) animator.SetJointAxis(body,JOINTMOD_WORLD,idAngles(0,0,lean).ToMat3());
	physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false);
	RunPhysics(); AI_ONGROUND=physicsObj.OnGround();
	if ( step==4 && attack.Length() && TestMelee() ) {
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Wall leap melee %s\n",GetName());
		DirectDamage(attack,p);
	}
	return true;
}

// Same shootable warhead, sound, trail and splash as the shoulder rocket.
// Ballistic flight replaces guidance for this attack only.
bool idAI::ArcRocket(int side,const idVec3 &target,bool launch) {
	if ( !podHP[side] || podMuzzle[side]==INVALID_JOINT ) return false;
	idVec3 port; idMat3 axis;
	if ( !GetJointWorldTransform(podMuzzle[side],gameLocal.time,port,axis) ) return false;
	const idVec3 up(0,0,1);
	const idVec3 start=port+up*4+viewAxis[0]*5;
	const idBounds box=idBounds(vec3_origin).Expand(5.5f);
	trace_t tr;
	if ( gameLocal.clip.TraceBounds(tr,port,start,box,MASK_SHOT_BOUNDINGBOX,this) ) return false;
	const idVec3 mark=target+viewAxis[1]*(side?-33.f:33.f)+up*7;
	idVec3 v;
	const float range=(mark-start).ToVec2().Length();
	// Prefer a high arc in large rooms. Under a lower ceiling pick a flatter
	// trajectory, or forgo the barrage if even that will not clear it.
	for ( float rise:{159.f,97.f,59.f,41.f} ) {
		const float gravity=Max(560.f,4.35f*rise);
		const float fall=rise+start.z-mark.z;
		if ( fall<8 ) continue;
		const float flight=idMath::Sqrt(2*rise/gravity)+idMath::Sqrt(2*fall/gravity);
		if ( range>flight*630 || !AttackArc(*this,start,mark,gravity,flight,box,16,v) ) continue;
		if ( !launch ) return true;
		idDict a;
		a.Set("classname","projectile_rev_rocket");
		a.Set("spawnclass","idProjectile");
		a.SetBool("rp_high_arc",true);
		a.SetFloat("gravity",gravity);
		a.SetVector("velocity",v);
		a.SetInt("debris_count",1);
		if ( spawnArgs.GetInt("reprisal_test_desk") ) a.SetInt("reprisal_test_desk",spawnArgs.GetInt("reprisal_test_desk"));
		idEntity *e=NULL;
		if ( !gameLocal.SpawnEntityDef(a,&e) || !e ) return false;
		if ( !e->IsType(idProjectile::Type) || e->IsType(idGuidedProjectile::Type) ) {
			e->PostEventMS(&EV_Remove,0); return false;
		}
		idProjectile *rocket=static_cast<idProjectile*>(e);
		v.Normalize();
		rocket->Create(this,start,v);
		rocket->Launch(start,v,vec3_origin);
		StartSound("snd_attackmissile",SND_CHANNEL_WEAPON,0,false,NULL);
		if ( !g_skipFX.GetBool() ) corpseGore::EmitDrops("reprisal_phase_sparks",port,v,gameLocal.time);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Salvo %s side %d start %s impact %s rise %.0f flight %.2f\n",GetName(),side,start.ToString(1),mark.ToString(1),rise,flight);
		return true;
	}
	return false;
}

bool idAI::RocketSalvo(idPlayer *p) {
	const int now=gameLocal.time;
	const bool active=spawnArgs.FindKey("rp_salvo")!=NULL;
	const bool demo=now<spawnArgs.GetInt("rp_salvo_request");
	if ( !active && !demo && (now<spawnArgs.GetInt("rp_salvo_due") || !AI_ENEMY_VISIBLE || !AI_ENEMY_IN_FOV ||
	     (spawnArgs.GetInt("reprisal_test_desk") && spawnArgs.GetInt("rp_field_mode")!=41)) ) return false;
	if ( !ManeuverReady(p) || BothLaunchersGone() || AI_PAIN || !physicsObj.OnGround() || !allowMove ) {
		if ( active ) FinishManeuver(false);
		return false;
	}
	if ( !active ) {
		if ( projectile.GetEntity() || attack.Length() || WaitState() || podWarning[0]>0 || podWarning[1]>0 ||
		     (!demo && now<p->spawnArgs.GetInt("rp_salvo_gap")) ) return false;
		spawnArgs.SetInt("rp_salvo_due",now+1100+entityNumber%6*131);
		const idVec3 aim=p->GetPhysics()->GetOrigin();
		idVec3 dir=aim-physicsObj.GetOrigin();
		const float dz=dir.z;
		dir.z=0;
		const float range=dir.Normalize();
		const int anim=animator.GetAnim("range_attack3");
		if ( !anim || range<274 || range>761 || idMath::Fabs(dz)>67 || !CanSee(p,false) ||
		     (!demo && (dir*viewAxis[0]<.86f || gameLocal.random.RandomInt(100)>=33)) ) return false;
		int mask=0;
		for ( int i=0;i<2;++i ) if ( ArcRocket(i,aim,false) ) mask|=1<<i;
		if ( !mask ) return false;
		StopMove(MOVE_STATUS_DONE);
		Event_SetAngles(idAngles(0,dir.ToYaw(),0));
		animator.PlayAnim(ANIMCHANNEL_ALL,anim,now,102);
		idAnimBlend *track=animator.CurrentAnim(ANIMCHANNEL_ALL);
		track->AllowFrameCommands(false);
		track->SetPlaybackRate(now,float(animator.AnimLength(anim))/1470.f);
		spawnArgs.SetInt("rp_salvo",now);
		spawnArgs.SetVector("rp_aim",aim);
		spawnArgs.SetInt("rp_side",mask);
		spawnArgs.Delete("rp_salvo_request");
		spawnArgs.SetInt("rp_salvo_due",now+13300+entityNumber%4*420);
		p->spawnArgs.SetInt("rp_salvo_gap",now+6180);
		for ( int i=0;i<2;++i ) if ( mask&(1<<i) ) SetLauncherWarning(i,now+925+185*i);
		StartSoundShader(declManager->FindSound("monster_demon_revenant_rocket_tone"),SND_CHANNEL_ITEM,0,false,NULL);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Salvo warning %s mask %d at %s\n",GetName(),mask,aim.ToString(1));
	}
	const int age=now-spawnArgs.GetInt("rp_salvo");
	if ( age>1410 || age<0 ) { FinishManeuver(true); return false; }
	const int mask=spawnArgs.GetInt("rp_side");
	for ( int i=0;i<2;++i ) {
		if ( !(mask&(1<<i)) || !podHP[i] ) continue;
		const int fire=806+i*185;
		const float load=idMath::ClampFloat(0,1,age/550.f);
		const float ease=idMath::ClampFloat(0,1,(age-fire-70)/284.f);
		const float recoil=idMath::Sin(idMath::PI*idMath::ClampFloat(0,1,(age-fire)/166.f));
		const float pitch=39*load*load*(3-2*load)*(1-ease*ease*(3-2*ease))+7*recoil;
		animator.SetJointAxis(podJoint[i],JOINTMOD_WORLD,idAngles(-pitch,0,0).ToMat3());
		if ( age>=fire && !(spawnArgs.GetInt("rp_shot")&(1<<i)) ) {
			spawnArgs.SetInt("rp_shot",spawnArgs.GetInt("rp_shot")|(1<<i));
			SetLauncherWarning(i,0);
			if ( age<fire+148 ) ArcRocket(i,spawnArgs.GetVector("rp_aim"),true);
		}
	}
	physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false);
	RunPhysics(); AI_ONGROUND=physicsObj.OnGround();
	return true;
}
