// Short commitments owned by active combatants only. Store times and positions
// in the actor dictionary so returning to a save cannot strand a partner.
bool idAI::CoverReload( idPlayer *p ) {
	const int now=gameLocal.time;
	const int used=spawnArgs.GetInt("reprisal_mag_used");
	const bool rifle=IsCampaignSMGGuard() || spawnArgs.GetBool("reprisal_plasma_rifle");
	const bool pump=!idStr::Icmp(GetEntityDefName(),"monster_zsec_shotgun");
	if ( used<(rifle?20:pump?5:12) || now<spawnArgs.GetInt("reprisal_cover_check") ||
	     now<spawnArgs.GetInt("reprisal_backing_until") || now-lastAttackTime<160 || !ZSecCombatReady(p,true) ||
	     !AI_ENEMY_VISIBLE || spawnArgs.GetBool("reprisal_grenadier") || spawnArgs.GetInt("remake_sever_mask") ) return false;
	spawnArgs.SetInt("reprisal_cover_check",now+492);
	const int crouch=animator.GetAnim("crouch_range_attack_aim");
	if ( !crouch ) return false;
	// Never pull a shield formation or a scripted turret out of its own job.
	idEntity *nearby[MAX_GENTITIES];
	const idVec3 origin=physicsObj.GetOrigin();
	const int total=gameLocal.clip.EntitiesTouchingBounds(idBounds(origin).Expand(370.f),CONTENTS_BODY,nearby,MAX_GENTITIES);
	idAI *cover=NULL;
	float best=Square(370.f);
	for ( int i=0;i<total;++i ) {
		idEntity *unit=nearby[i];
		if ( !unit || unit==this || !unit->IsType(idAI::Type) || idStr::Icmpn(unit->GetEntityDefName(),"monster_zsec_",13) ) continue;
		idAI *ally=static_cast<idAI*>(unit);
		const float d=(origin-ally->GetPhysics()->GetOrigin()).LengthSqr();
		if ( d>=best || ally->team!=team || !ally->AI_ENEMY_VISIBLE || !ally->AI_ENEMY_IN_FOV ||
		     !ally->ZSecCombatReady(p,true) || ally->spawnArgs.GetInt("reprisal_cover_role") ||
		     now<ally->spawnArgs.GetInt("reprisal_backing_until") || ally->spawnArgs.GetBool("reprisal_grenadier") ||
		     ally->spawnArgs.GetBool("reprisal_ally") || ally->spawnArgs.GetInt("remake_sever_mask") ||
		     !ally->animator.GetAnim("range_attack_loop") ||
		     idMath::Fabs(idMath::AngleDelta((p->GetEyePosition()-ally->GetEyePosition()).ToYaw(),ally->current_yaw))>37.f ) continue;
		trace_t tr;
		gameLocal.clip.TracePoint(tr,ally->GetEyePosition(),GetEyePosition(),MASK_SOLID,ally);
		if ( tr.fraction<1 && tr.c.entityNum!=entityNumber ) continue;
		idVec3 barrel,dir; idMat3 axis;
		if ( ally->animator.GetJointHandle("barrel")==INVALID_JOINT ) continue;
		ally->GetMuzzle("barrel",barrel,axis);
		gameLocal.clip.TracePoint(tr,barrel,p->GetEyePosition(),MASK_SHOT_BOUNDINGBOX,ally);
		if ( (tr.fraction<1 && tr.c.entityNum!=p->entityNumber) || !ally->GetAimDir(barrel,p,ally,dir) ) continue;
		cover=ally; best=d;
	}
	if ( !cover || !StartCombatReaction("crouch_range_attack_aim",1140) ) return false;
	StopMove(MOVE_STATUS_DONE);
	spawnArgs.SetInt("reprisal_mag_used",0);
	spawnArgs.SetInt("reprisal_mag_until",combatReactUntil);
	cover->spawnArgs.SetInt("reprisal_backing_until",combatReactUntil+300);
	// Request the normal scripted burst. Its actual muzzle frames remain
	// subject to cone, sight, hit reaction and friendly obstruction checks.
	if ( float *gate=reinterpret_cast<float*>(cover->scriptObject.GetVariable("nextAttack",ev_float)) )
		*gate=Min(*gate,MS2SEC(now));
	if ( !idStr::Icmp(cover->GetAnimState(ANIMCHANNEL_TORSO),"Torso_Idle") )
		cover->SetAnimState(ANIMCHANNEL_TORSO,"Torso_RangeAttack",3);
	const idSoundShader *snd=declManager->FindSound(rifle?"player_machinegun_reload":"player_pistol_reload",false);
	if ( snd ) StartSoundShader(snd,SND_CHANNEL_ITEM,0,false,NULL);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Reload cover %s for %s after %d rounds\n",cover->GetName(),GetName(),used);
	return true;
}

bool idAI::FieldTactics() {
	const int now=gameLocal.time;
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( spawnArgs.FindKey("reprisal_mag_until") ) {
		const int end=spawnArgs.GetInt("reprisal_mag_until");
		if ( now>=end || end!=combatReactUntil || health<=0 || gameLocal.inCinematic || kickImpactUntil ||
		     spawnArgs.FindKey("reprisal_daze_kind") ) {
			spawnArgs.Delete("reprisal_mag_until");
		} else {
			physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false); RunPhysics();
			return true;
		}
	}
	const int mode=spawnArgs.GetInt("reprisal_field_step"); // 1 search, 2 sweep, 3 flank, 4 clear lane, 5 doorway, 6 sidestep, 7 retreat, 8 ambush, 9 leap
	if ( !mode && (!p || enemy.GetEntity()!=p || now<spawnArgs.GetInt("reprisal_field_tick")) ) return false;
	if ( !mode ) spawnArgs.SetInt("reprisal_field_tick",now+129+entityNumber%59);
	const bool live=p && enemy.GetEntity()==p && p->health>0 && !p->IsHidden() && !p->fl.notarget &&
		!p->objectiveSystemOpen && !p->GetInfluenceLevel() && !gameLocal.inCinematic && !cinematic &&
		!num_cinematics && !IsHidden() && !GetBindMaster() && !AttackInterrupted() && !kickImpactUntil &&
		!AI_PAIN && health>0 && team!=p->team && !spawnArgs.GetBool("boss") &&
		!spawnArgs.FindKey("reprisal_pair_peer") && !spawnArgs.GetInt("reprisal_cover_role") &&
		!spawnArgs.GetBool("reprisal_ally") && !spawnArgs.GetBool("reprisal_impact_dummy") &&
		!spawnArgs.GetBool("reprisal_bench_target") && !spawnArgs.GetInt("reprisal_crawl_stage") &&
		!spawnArgs.GetBool("reprisal_range_disarmed") && !spawnArgs.GetInt("remake_sever_mask") &&
		state && state==idealState && (strstr(state->Name(),"state_Combat") || strstr(state->Name(),"state_LostCombat"));
	const bool visible=AI_ENEMY_VISIBLE && AI_ENEMY_IN_FOV;
	const idVec3 base=physicsObj.GetOrigin();
	if ( mode ) {
		if ( mode==9 ) {
			// The range and campaign share the script's damage, landing and
			// counter windows. Don't let a new combat decision replace the
			// launch or landing. Always hand back control on interruption.
			if ( live && now<spawnArgs.GetInt("reprisal_field_stop") &&
			     !idStr::Icmp(GetAnimState(ANIMCHANNEL_TORSO),"Torso_LeapAttack") ) {
				UpdateAnimState();
				physicsObj.SetDelta(vec3_origin);
				physicsObj.ForceDeltaMove(false);
				RunPhysics();
				AI_ONGROUND=physicsObj.OnGround();
				if ( !attack.Icmp("melee_impLeapAttack") && TestMelee() ) DirectDamage(attack,p);
				return true;
			}
			spawnArgs.Delete("reprisal_field_step");
			return false;
		}
		if ( mode==8 ) {
			const int remain=spawnArgs.GetInt("reprisal_field_stop")-now;
			const bool safe=live && physicsObj.OnGround() && allowMove && !AI_DAMAGE && !WaitState() &&
				!projectile.GetEntity() && !attack.Length();
			if ( safe && remain>0 && (!visible || remain>995) ) {
				idAnimBlend *crouch=animator.CurrentAnim(ANIMCHANNEL_ALL);
				if ( remain<872 && crouch->AnimNum() && crouch->GetPlaybackRate()>.09f &&
				     !idStr::Icmp(crouch->AnimName(),"jump_start") ) crouch->SetPlaybackRate(now,.045f);
				TurnToward(lastVisibleEnemyPos); Turn();
				physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false); RunPhysics();
				return true;
			}
			spawnArgs.Delete("reprisal_field_step");
			if ( !AttackInterrupted() && health>0 && !gameLocal.inCinematic && !cinematic && !num_cinematics && !AI_PAIN && !kickImpactUntil )
				animator.Clear(ANIMCHANNEL_ALL,now,safe && visible?295:130);
			if ( safe && visible && SpringAmbush(*p) ) {
				physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false); RunPhysics();
				return true;
			}
			return false;
		}
		const bool cancel=!live || now>=spawnArgs.GetInt("reprisal_field_stop") ||
			(mode>=5 ? false : mode==4 ? !visible : mode==3 ? !AI_ENEMY_VISIBLE || !p->GuardingWithShield() : visible) ||
			AI_BLOCKED || !physicsObj.OnGround() || !allowMove;
		if ( !cancel && mode==2 ) {
			const int remain=spawnArgs.GetInt("reprisal_field_stop")-now;
			TurnToward(spawnArgs.GetFloat("reprisal_search_yaw")+(remain>350?38.f:-39.f));
			Turn(); physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false); RunPhysics();
			return true;
		}
		const bool arrived=(base-spawnArgs.GetVector("reprisal_field_goal")).LengthSqr()<Square(33.f);
		if ( !cancel && !arrived && move.moveCommand==MOVE_TO_POSITION && move.moveStatus==MOVE_STATUS_MOVING ) {
			AnimMove(mode==7);
			return true;
		}
		if ( move.moveCommand==MOVE_TO_POSITION ) StopMove(MOVE_STATUS_DONE);
		if ( mode==7 && spawnArgs.GetBool("reprisal_backstepping") ) {
			idAnimBlend *legs=animator.CurrentAnim(ANIMCHANNEL_LEGS);
			if ( legs->GetPlaybackRate()<0 ) {
				legs->SetPlaybackRate(now,1.f);
				legs->AllowFrameCommands(true);
				animator.Clear(ANIMCHANNEL_LEGS,now,116);
			}
			spawnArgs.Delete("reprisal_backstepping");
		} else if ( !AttackInterrupted() && health>0 && !gameLocal.inCinematic && !cinematic && !num_cinematics && !AI_PAIN ) animator.Clear(ANIMCHANNEL_ALL,now,102);
		if ( !cancel && arrived && mode==1 ) {
			const int idle=animator.GetAnim("idle");
			if ( idle ) animator.CycleAnim(ANIMCHANNEL_ALL,idle,now,112);
			spawnArgs.SetInt("reprisal_field_step",2);
			spawnArgs.SetInt("reprisal_field_stop",now+760);
			spawnArgs.SetFloat("reprisal_search_yaw",current_yaw);
			return true;
		}
		spawnArgs.Delete("reprisal_field_step");
		return false;
	}
	if ( !live ) {
		spawnArgs.Delete("reprisal_read_guard");
		return false;
	}
	const char *script=spawnArgs.GetString("scriptobject");
	const bool gun=!idStr::Icmpn(GetEntityDefName(),"monster_zsec_",13);
	const bool imp=!idStr::Icmp(script,"monster_demon_imp");
	if ( !gun && !imp && idStr::Icmp(script,"monster_zombie") && idStr::Icmp(script,"monster_demon_maggot") &&
	     idStr::Icmp(script,"monster_demon_pinky") && idStr::Icmp(script,"monster_demon_hellknight") ) return false;
	if ( visible ) {
		spawnArgs.SetInt("reprisal_last_sighting",now);
		spawnArgs.SetVector("reprisal_last_ground",lastVisibleEnemyPos);
	}
	if ( !visible || !p->GuardingWithShield() ) spawnArgs.Delete("reprisal_read_guard");
	else if ( imp && !spawnArgs.FindKey("reprisal_read_guard") ) spawnArgs.SetInt("reprisal_read_guard",now);
	if ( !allowMove || !physicsObj.OnGround() || projectile.GetEntity() || attack.Length() || ZSecDodgeAnim() ||
	     spawnArgs.GetBool("reprisal_bad_leg") || spawnArgs.FindKey("reprisal_frag_live") ||
	     spawnArgs.FindKey("reprisal_cast_slide") || spawnArgs.FindKey("reprisal_recoil_at") ||
	     now<spawnArgs.GetInt("reprisal_backing_until") ) return false;
	const char *torso=animator.CurrentAnim(ANIMCHANNEL_TORSO)->AnimName();
	if ( torso && (strstr(torso,"jump") || strstr(torso,"pain") || strstr(torso,"evade")) ) return false;
	if ( gun && visible && CoverReload(p) ) {
		physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false); RunPhysics();
		return true;
	}
	if ( move.moveCommand!=MOVE_NONE && move.moveCommand!=MOVE_FACE_ENEMY && move.moveCommand!=MOVE_TO_ENEMY &&
	     move.moveCommand!=MOVE_TO_ATTACK_POSITION && move.moveCommand!=MOVE_WANDER ) return false;
	if ( torso && strstr(torso,"attack") && !strstr(torso,"aim") ) return false;
	if ( CloseQuarters(*p,gun,imp,visible) ) return true;
	const int seen=spawnArgs.GetInt("reprisal_last_sighting","-10000");
	const bool seek=!AI_ENEMY_VISIBLE && now-seen>380 && now-seen<3200 && seen>spawnArgs.GetInt("reprisal_searched");
	const int tier=CampaignSkill::Tier(g_skill.GetInteger());
	const bool flank=imp && visible && spawnArgs.FindKey("reprisal_read_guard") &&
		now-spawnArgs.GetInt("reprisal_read_guard")>1320-85*Max(0,tier-2) && now>spawnArgs.GetInt("reprisal_flank_next");
	// A rear shooter with a friendly actually crossing its firing lane
	// can peel away. Budget by actor and by group, never scan the room.
	bool spread=false;
	if ( !seek && !flank && visible && tier>=2 && (imp || IsCampaignSMGGuard()) && aas &&
	     !spawnArgs.GetBool("reprisal_lab_wait") && !spawnArgs.GetInt("reprisal_test_desk") &&
	     now>=spawnArgs.GetInt("reprisal_lane_test") && now>=p->spawnArgs.GetInt("reprisal_lane_cooldown") &&
	     now>=spawnArgs.GetInt("reprisal_flank_next") && now-lastAttackTime>440 ) {
		spawnArgs.SetInt("reprisal_lane_test",now+1050-100*tier+entityNumber%117);
		const float distance=(lastVisibleEnemyPos-base).LengthSqr();
		if ( distance>Square(158.f) && distance<Square(530.f) ) {
			trace_t lane;
			gameLocal.clip.TracePoint(lane,GetEyePosition(),p->GetEyePosition(),MASK_SHOT_BOUNDINGBOX,this);
			idEntity *blocker=lane.fraction<1.f ? gameLocal.GetTraceEntity(lane) : NULL;
			if ( blocker && blocker->IsType(idAI::Type) && blocker->health>0 &&
			     static_cast<idAI*>(blocker)->team==team && !blocker->IsHidden() )
				spread=true;
		}
	}
	if ( !seek && !flank && !spread ) return false;
	const int walk=animator.GetAnim("walk"), run=animator.GetAnim("run");
	const int clip=run?run:walk;
	if ( !clip || animator.TotalMovementDelta(clip).LengthSqr()<Square(6.f) ) return false;
	idVec3 goal=spawnArgs.GetVector("reprisal_last_ground");
	if ( seek ) {
		spawnArgs.SetInt("reprisal_searched",seen);
		if ( (goal-base).LengthSqr()>Square(670.f) || idMath::Fabs(goal.z-base.z)>99.f || !aas || !PointReachableAreaNum(goal) ) return false;
	} else {
		spawnArgs.SetInt("reprisal_flank_next",now+1250);
		const float dist=(goal-base).Length();
		if ( dist<88 || dist>530 || idMath::Fabs(goal.z-base.z)>62 ) return false;
		const idMat3 facing=idAngles(0,spread?(base-goal).ToYaw():p->viewAngles.yaw,0).ToMat3();
		const float across=(base-goal)*facing[1];
		if ( (base-goal)*facing[0]<dist*.49f ) return false;
		bool found=false;
		for ( int i=0;i<2;++i ) {
			const float s=((across>6 || (across>=-6 && (entityNumber&1)))!=bool(i))?1.f:-1.f;
			idVec3 mark=goal+facing[1]*(s*Min(174.f,dist*.74f))+facing[0]*Max(36.f,dist*.41f);
			if ( spread ) mark=base+facing[1]*(s*(60.f+tier*8.f))-facing[0]*12.f;
			trace_t tr;
			bool clear=true;
			for ( int k=1;k<=4;++k ) {
				const idVec3 q=base+(mark-base)*(k*.25f);
				gameLocal.clip.TracePoint(tr,q+idVec3(0,0,17),q-idVec3(0,0,21),MASK_MONSTERSOLID,this);
				if ( tr.fraction>=1 || tr.c.normal.z<.82f || tr.c.entityNum!=ENTITYNUM_WORLD ) { clear=false; break; }
				if ( k==4 ) mark=tr.endpos;
			}
			if ( !clear || (aas && !PointReachableAreaNum(mark)) ) continue;
			gameLocal.clip.TraceBounds(tr,base+idVec3(0,0,2),mark+idVec3(0,0,2),physicsObj.GetBounds(),MASK_MONSTERSOLID,this);
			if ( tr.fraction<1 ) continue;
			gameLocal.clip.TracePoint(tr,mark+idVec3(0,0,39),p->GetEyePosition(),MASK_SHOT_BOUNDINGBOX,this);
			if ( tr.fraction<1 && tr.c.entityNum!=p->entityNumber ) continue;
			goal=mark; found=true; break;
		}
		if ( !found ) return false;
		spawnArgs.SetInt("reprisal_flank_next",now+(spread?6800-470*tier:5200));
	}
	if ( !MoveToPosition(goal) ) return false;
	if ( spread ) p->spawnArgs.SetInt("reprisal_lane_cooldown",now+2350-210*tier);
	spawnArgs.SetVector("reprisal_field_goal",goal);
	spawnArgs.SetInt("reprisal_field_step",seek?1:spread?4:3);
	spawnArgs.SetInt("reprisal_field_stop",now+(seek?2850:1280));
	animator.CycleAnim(ANIMCHANNEL_ALL,clip,now,105);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Tactic %s %s to %s\n",GetName(),seek?"search":spread?"clear lane":"flank",goal.ToString(1));
	return true;
}
