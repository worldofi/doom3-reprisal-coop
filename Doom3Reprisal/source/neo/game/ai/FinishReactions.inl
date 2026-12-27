// Called once on a player's finisher or a heavy overkill. The original AI
// schedules stay intact. The same interruption clock used for hit reactions
// releases torso and leg animation even if the player leaves or dies.
void idAI::WitnessDeath( idPlayer &player, bool execution ) {
	const int now=gameLocal.time;
	if ( gameLocal.isMultiplayer || gameLocal.inCinematic || !gameLocal.world || player.health<=0 ||
	     cinematic || num_cinematics || IsHidden() || spawnArgs.GetBool("boss") ) return;
	const bool drill=spawnArgs.GetBool("reprisal_fear_demo");
	idDict &world=gameLocal.world->spawnArgs;
	if ( !drill && now<world.GetInt("reprisal_witness_gap") ) return;
	idVec3 focus=GetPhysics()->GetOrigin()+idVec3(0,0,45);
	idEntity *nearby[64];
	const float range=execution ? 300.f : 220.f;
	const int count=gameLocal.clip.EntitiesTouchingBounds(idBounds(focus).Expand(range),CONTENTS_BODY,nearby,64);
	int reacted=0;
	for ( int i=0;i<count && reacted<(drill?3:2);++i ) {
		if ( nearby[i]==this || !nearby[i]->IsType(idAI::Type) ) continue;
		idAI &w=*static_cast<idAI*>(nearby[i]);
		if ( w.team!=team || w.team==player.team || w.health<=0 || w.fl.isDormant || w.cinematic ||
		     !w.CanTakeLimbWound() || !w.physicsObj.OnGround() || w.AttackInterrupted() || w.kickImpactUntil ||
		     w.IsActiveAF() || w.spawnArgs.GetBool("boss") || w.spawnArgs.GetBool("big_monster") ||
		     w.spawnArgs.FindKey("reprisal_daze_kind") || w.spawnArgs.FindKey("reprisal_hook_tug") ||
		     w.spawnArgs.FindKey("reprisal_pair_move") || w.spawnArgs.FindKey("reprisal_seat_start") ||
		     w.spawnArgs.GetInt("reprisal_crawl_stage") || w.spawnArgs.GetInt("reprisal_cover_role") ||
		     w.spawnArgs.GetBool("reprisal_range_disarmed") || now<w.spawnArgs.GetInt("reprisal_fear_cooldown") ) continue;
		const bool training=w.spawnArgs.GetBool("reprisal_fear_witness");
		if ( drill!=training || (!training && (w.enemy.GetEntity()!=&player || w.spawnArgs.GetBool("reprisal_impact_dummy"))) ) continue;
		const char *script=w.spawnArgs.GetString("scriptobject");
		const int type=!idStr::Icmp(script,"monster_zombie") ? 1 :
			(!idStr::Icmpn(w.GetEntityDefName(),"monster_zsec_",13) && !strstr(w.GetEntityDefName(),"shield")) ? 2 :
			!idStr::Icmp(script,"monster_demon_imp") ? 3 : 0;
		const idVec3 eye=w.GetEyePosition();
		if ( !type || (eye-focus).LengthSqr()>Square(range) || !w.CheckFOV(focus) ) continue;
		if ( !training && ( (now/73+w.entityNumber*37+entityNumber*19)%100 >= (execution?67:38) ||
		     (type==3 && (now<world.GetInt("reprisal_imp_roar_gap") || now<w.spawnArgs.GetInt("reprisal_imp_next_roar"))) ) ) continue;
		trace_t sight;
		gameLocal.clip.TracePoint(sight,eye,focus,MASK_OPAQUE,&w);
		if ( sight.fraction<1 && sight.c.entityNum!=entityNumber ) continue;
		const int duration=type==1?710:type==2?794:1020;
		const char *clip=type==3 && w.animator.GetAnim("sight1")?"sight1":"idle";
		if ( !w.StartCombatReaction(clip,duration) ) continue;
		w.RemoveProjectile();
		w.walkIK.ClearJointMods();
		w.spawnArgs.SetInt("reprisal_fear_start",now);
		w.spawnArgs.SetInt("reprisal_fear_end",now+duration);
		w.spawnArgs.SetInt("reprisal_fear_kind",type);
		w.spawnArgs.SetInt("reprisal_fear_cooldown",now+9200+(w.entityNumber%6)*460);
		if ( type==3 ) {
			w.spawnArgs.SetInt("reprisal_imp_next_roar",now+11000);
			world.SetInt("reprisal_imp_roar_gap",now+2600);
		}
		if ( type==2 ) {
			idVec3 away=w.physicsObj.GetOrigin()-focus; away.z=0;
			away.Normalize();
			w.spawnArgs.SetVector("reprisal_fear_step",away);
		}
		w.BecomeActive(TH_THINK|TH_ANIMATE);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Witness %s type %d duration %d\n",w.GetName(),type,duration);
		++reacted;
	}
	if ( !drill ) world.SetInt("reprisal_witness_gap",now+(reacted?1850:220));
}

bool idAI::WitnessStep() {
	const int age=gameLocal.time-spawnArgs.GetInt("reprisal_fear_start");
	const int type=spawnArgs.GetInt("reprisal_fear_kind");
	if ( age<0 || gameLocal.time>=combatReactUntil || combatReactUntil!=spawnArgs.GetInt("reprisal_fear_end") ||
	     !CanTakeLimbWound() || cinematic || kickImpactUntil || spawnArgs.FindKey("reprisal_hook_tug") ) {
		spawnArgs.Delete("reprisal_fear_start");
		spawnArgs.Delete("reprisal_fear_end");
		spawnArgs.Delete("reprisal_fear_kind");
		spawnArgs.Delete("reprisal_fear_step");
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Witness released %s age %d\n",GetName(),age);
		return false;
	}
	if ( type==3 && age>=210 && age-gameLocal.msec<210 ) StartSound("snd_sight",SND_CHANNEL_VOICE,0,false,NULL);
	idVec3 step=vec3_origin;
	if ( type==2 && physicsObj.OnGround() && spawnArgs.FindKey("reprisal_fear_step") ) {
		auto stride=[](float t) {
			auto ramp=[](float x) { x=idMath::ClampFloat(0,1,x);return x*x*(3-2*x); };
			return 13.f*ramp((t-85)/273.f)+9.f*ramp((t-355)/265.f);
		};
		const float d=stride(age)-stride(age-gameLocal.msec);
		if ( d>.001f ) {
			const idVec3 dir=spawnArgs.GetVector("reprisal_fear_step");
			const idVec3 from=physicsObj.GetOrigin();
			trace_t ahead,ground;
			gameLocal.clip.TraceBounds(ahead,from,from+dir*(d+2),physicsObj.GetBounds(),MASK_MONSTERSOLID,this);
			const idVec3 test=from+dir*(d+17);
			gameLocal.clip.TracePoint(ground,test+idVec3(0,0,5),test-idVec3(0,0,7),MASK_SOLID,this);
			if ( ahead.fraction>=1 && ground.fraction<1 && ground.c.normal.z>.85f ) step=dir*d;
			else spawnArgs.Delete("reprisal_fear_step");
		}
	}
	physicsObj.SetDelta(step);
	physicsObj.ForceDeltaMove(false);
	RunPhysics();
	animator.ForceUpdate();
	return true;
}
