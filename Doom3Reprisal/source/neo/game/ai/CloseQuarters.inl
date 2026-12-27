// Local, short-lived tactics. The retail script retains ownership of attacks,
// doors, damage and kill targets. We never move an actor by teleportation.
bool idAI::SpringAmbush( idPlayer &player ) {
	const int now=gameLocal.time;
	const idVec3 foot=physicsObj.GetOrigin();
	const idVec3 delta=player.GetPhysics()->GetOrigin()-foot;
	const float range=delta.Length();
	if ( range<104 || range>304 || idMath::Fabs(delta.z)>23 || !CanSee(&player,false) ||
	     delta*viewAxis[0]<range*.78f || !player.GetPhysics()->HasGroundContacts() ||
	     !scriptObject.GetFunction("Torso_LeapAttack") || gameLocal.time<player.spawnArgs.GetInt("rp_lunge_gap") ) return false;
	idVec3 *v=reinterpret_cast<idVec3*>(scriptObject.GetVariable("jumpVelocity",ev_vector));
	if ( !v ) return false;
	const float flight=Max(.39f,range/590.f);
	const idVec3 gravity=physicsObj.GetGravity();
	const idVec3 launch=delta/flight-gravity*(flight*.5f);
	// Check the actual arc for a lintel, railing or another demon. Leave
	// the final collision and the shield counter to the normal leap script.
	idVec3 previous=foot+idVec3(0,0,1.5f);
	for ( int i=1;i<=6;++i ) {
		const float t=flight*i/6.f;
		const idVec3 dest=foot+idVec3(0,0,1.5f)+launch*t+gravity*(.5f*t*t);
		trace_t tr;
		gameLocal.clip.TraceBounds(tr,previous,dest,physicsObj.GetBounds(),MASK_MONSTERSOLID,this);
		if ( tr.fraction<1 && tr.c.entityNum!=player.entityNumber ) return false;
		if ( tr.c.entityNum==player.entityNumber && tr.fraction<1 ) break;
		previous=dest;
	}
	*v=launch;
	player.spawnArgs.SetInt("rp_lunge_gap",now+3400);
	spawnArgs.SetInt("rp_bank_due",now+3800);
	StopMove(MOVE_STATUS_DONE);
	SetAnimState(ANIMCHANNEL_TORSO,"Torso_LeapAttack",4);
	spawnArgs.SetInt("reprisal_field_step",9);
	spawnArgs.SetInt("reprisal_field_stop",now+2580);
	// Let the native attack choose its takeoff frame and play its voice.
	// Cross-fade through the matching crouch instead of standing back up.
	UpdateAnimState();
	idAnimBlend *windup=animator.CurrentAnim(ANIMCHANNEL_TORSO);
	if ( windup->AnimNum() && !idStr::Icmp(windup->AnimName(),"jump_start") )
		windup->SetPlaybackRate(now,1.35f);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ambush leap %s\n",GetName());
	return true;
}

bool idAI::CloseQuarters( idPlayer &player, bool gun, bool imp, bool visible ) {
	const int now=gameLocal.time;
	if ( now<quarters.survey || !aas || spawnArgs.GetInt("reprisal_test_desk") || !allowMove ||
	     spawnArgs.GetBool("big_monster") || spawnArgs.GetBool("reprisal_portal_baron") ||
	     spawnArgs.FindKey("reprisal_boss_label") || spawnArgs.FindKey("rp_bank") ||
	     spawnArgs.FindKey("rp_evade_end") || spawnArgs.GetInt("reprisal_pair_stage") ||
	     physicsObj.GetGravityNormal().z>-.99f || WaitState() ) return false;
	quarters.survey=now+276+entityNumber%117;
	const int tier=CampaignSkill::Tier(g_skill.GetInteger());
	const int seen=spawnArgs.GetInt("reprisal_last_sighting","-10000");
	const idVec3 base=physicsObj.GetOrigin();
	idVec3 f=lastVisibleEnemyPos-base;
	f.z=0;
	const float distance=f.Normalize();
	if ( distance<99 || distance>858 || now-seen>3300 ) return false;
	const idVec3 side(-f.y,f.x,0), up(0,0,1);
	const bool pursuing=move.moveCommand==MOVE_TO_ENEMY || move.moveCommand==MOVE_TO_ATTACK_POSITION;
	if ( !pursuing || (base-quarters.anchor).LengthSqr()>Square(19.f) || !quarters.stop ) {
		quarters.anchor=base;
		quarters.stop=now;
	}
	const bool stuck=pursuing && now-quarters.stop>1170 && now-lastAttackTime>840;
	const bool demon=imp || !idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_maggot");
	idAI *partner=NULL, *front=NULL;
	float nearest=Square(358.f);
	// Inspect only actors already attacking this player. Hidden actors
	// waiting for a level trigger must never count as a squad.
	for ( idActor *a=player.enemyList.Next();a;a=a->enemyNode.Next() ) {
		if ( a==this || a->health<=0 || a->IsHidden() || a->fl.isDormant || !a->IsType(idAI::Type) ) continue;
		idAI *mate=static_cast<idAI*>(a);
		if ( mate->team!=team || mate->cinematic || mate->num_cinematics ||
		     mate->spawnArgs.GetBool("reprisal_ally") ) continue;
		const idVec3 r=mate->GetPhysics()->GetOrigin()-base;
		if ( idMath::Fabs(r.z)>51 || r.LengthSqr()>Square(358.f) ) continue;
		if ( r*f>25 && r*f<127 && idMath::Fabs(r*side)<40 && (!front || r.LengthSqr()<(front->GetPhysics()->GetOrigin()-base).LengthSqr()) ) front=mate;
		if ( r.LengthSqr()>=nearest ) continue;
		const char *type=mate->GetEntityDefName();
		if ( (gun && idStr::Icmpn(type,"monster_zsec_",13)) || (demon && idStr::Icmpn(type,"monster_demon_",14)) ) continue;
		nearest=r.LengthSqr();
		partner=mate;
	}
	// The last demon only gets a short pursuit burst when its observed
	// partner has really died. No extra damage, teleport or attack reset.
	if ( demon && tier>=2 && !partner && visible && quarters.partner.GetEntity() &&
	     quarters.partner.GetEntity()->health<=0 && now<=quarters.deadline &&
	     !spawnArgs.GetBool("rp_lone_spent") && now>=player.spawnArgs.GetInt("rp_lone_gap") ) {
		quarters.rage=now+2960;
		spawnArgs.SetBool("rp_lone_spent",true);
		player.spawnArgs.SetInt("rp_lone_gap",now+5300);
		if ( *spawnArgs.GetString("snd_sight") ) StartSound("snd_sight",SND_CHANNEL_VOICE,0,false,NULL);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Last demon %s\n",GetName());
	}
	if ( demon && tier>=2 && partner && (partner!=quarters.partner.GetEntity() || now+1170>=quarters.deadline) &&
	     CanSee(partner,false) ) {
		quarters.partner=partner;
		quarters.deadline=now+1900;
	}
	// An imp that has just lost sight at low cover folds into its own
	// jump wind-up. It turns only toward the last sighting while hidden.
	if ( imp && tier>=2 && !AI_ENEMY_VISIBLE && now-seen<1720 && distance>113 && distance<325 &&
	     now>=player.spawnArgs.GetInt("rp_lunge_gap") && now>=spawnArgs.GetInt("rp_crouch_due") &&
	     now-lastAttackTime>580 && (entityNumber+now/730)%3!=0 ) {
		const int anim=animator.GetAnim("jump_start");
		trace_t wall;
		gameLocal.clip.TracePoint(wall,base+up*30.f,base+up*30.f+f*97.f,MASK_SOLID,this);
		if ( anim && wall.fraction<1 && idMath::Fabs(wall.c.normal.z)<.43f && !projectile.GetEntity() ) {
			StopMove(MOVE_STATUS_DONE);
			animator.PlayAnim(ANIMCHANNEL_ALL,anim,now,132);
			idAnimBlend *stance=animator.CurrentAnim(ANIMCHANNEL_ALL);
			stance->AllowFrameCommands(false);
			// Ease down into the first compression. Hold before the takeoff
			// frames so the imp never appears to jump while still waiting.
			stance->SetPlaybackRate(now,idMath::ClampFloat(.25f,1.2f,animator.AnimLength(anim)/1020.f));
			spawnArgs.SetInt("reprisal_field_step",8);
			spawnArgs.SetInt("reprisal_field_stop",now+1290);
			spawnArgs.SetInt("rp_crouch_due",now+10200);
			spawnArgs.SetInt("rp_bank_due",now+1850);
			return true;
		}
	}
	const bool retreat=gun && partner && health*10<=spawnArgs.GetInt("health")*4 && visible &&
		!partner->spawnArgs.GetInt("reprisal_field_step") && now>=partner->spawnArgs.GetInt("reprisal_backing_until") &&
		now>=quarters.retreat && distance>136 && nearest<Square(200.f) && now-lastAttackTime>258 &&
		CanSee(partner,false);
	if ( !retreat && !stuck && !(front && pursuing) ) return false;
	if ( now<quarters.bypass || !physicsObj.OnGround() ) return false;
	quarters.bypass=now+788;
	bool door=false;
	if ( front && pursuing ) {
		const idVec3 center=front->GetPhysics()->GetOrigin()+up*36.f;
		door=gameRenderWorld->FindPortal(idBounds(center).Expand(66.f))!=0;
		if ( !door ) {
			trace_t a,b;
			gameLocal.clip.TracePoint(a,center,center+side*79.f,MASK_SOLID,front);
			gameLocal.clip.TracePoint(b,center,center-side*79.f,MASK_SOLID,front);
			door=a.fraction<1 && b.fraction<1;
		}
	}
	if ( !door && !stuck && !retreat ) return false;
	// Reserve the passing lane on the lead actor. A third member waits
	// instead of beginning the same manoeuvre on the same side.
	if ( door && !retreat && now<front->spawnArgs.GetInt("rp_lane_until") ) return false;
	// Never queue in the doorway. Take a reachable side lane or briefly
	// give the lead actor space. A failed reroute simply returns to script.
	const int walk=animator.GetAnim("walk"), run=animator.GetAnim("run");
	const int clip=retreat?walk:run?run:walk;
	if ( !clip || animator.TotalMovementDelta(clip).LengthSqr()<Square(4.f) ) return false;
	for ( int pass=0;pass<2;++pass ) {
		const float sign=((entityNumber+pass)&1)?1.f:-1.f;
		idVec3 dest=base+side*(sign*(door?78.f:66.f))+f*(door?-29.f:19.f);
		if ( retreat ) {
			dest=partner->GetPhysics()->GetOrigin()-f*83.f+side*(sign*39.f);
			const idVec3 path=dest-base;
			if ( path*f>-38 || path.LengthSqr()>Square(159.f) || idMath::Fabs(path*side)>-(path*f) ) continue;
		}
		if ( !ShieldPairFloor(dest,dest) || !ShieldPairWalk(base,dest) ) continue;
		if ( !MoveToPosition(dest) ) continue;
		AI_BLOCKED=false;
		spawnArgs.SetVector("reprisal_field_goal",dest);
		spawnArgs.SetInt("reprisal_field_step",retreat?7:door?5:6);
		spawnArgs.SetInt("reprisal_field_stop",now+(retreat?1680:971));
		quarters.bypass=now+2600;
		quarters.stop=now;
		if ( door && !retreat ) front->spawnArgs.SetInt("rp_lane_until",now+690);
		if ( retreat ) {
			quarters.retreat=now+8500;
			partner->spawnArgs.SetInt("reprisal_backing_until",now+1360);
			animator.CycleAnim(ANIMCHANNEL_LEGS,clip,now,112);
			animator.CurrentAnim(ANIMCHANNEL_LEGS)->SetPlaybackRate(now,-1.f);
			animator.CurrentAnim(ANIMCHANNEL_LEGS)->AllowFrameCommands(false);
			spawnArgs.SetBool("reprisal_backstepping",true);
		} else {
			animator.CycleAnim(ANIMCHANNEL_ALL,clip,now,124);
		}
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Path correction %s %s\n", GetName(),retreat?"cover":door?"door":"stuck");
		return true;
	}
	if ( stuck ) {
		AI_BLOCKED=true;
		move.blockTime=0;
		quarters.stop=now;
		quarters.bypass=now+1870;
	}
	return false;
}
