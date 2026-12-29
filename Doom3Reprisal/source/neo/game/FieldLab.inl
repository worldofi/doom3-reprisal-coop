// Field Lab shares cleanup, target AI, damage and particles with normal play.
static bool SpawnFieldLab(idPlayer &p,idEntity &panel,idEntity &desk,int mode) {
	const int owner=gameLocal.GetSpawnId(&desk);
	const bool demo=!panel.spawnArgs.GetBool("reprisal_manual");
	if ( mode<=30 ) {
		if ( !SpawnBallisticsLab(p,panel,desk,mode==30?23:21,mode) ) return false;
	} else {
		if ( !BeginRangeTrial(p,&desk) ) return false;
		const char *const types[]={"monster_demon_imp","monster_demon_pinky","monster_demon_hellknight",
			"monster_demon_revenant","monster_demon_mancubus","monster_zombie_maint","monster_zombie_maint","monster_zombie_maint"};
		const float x[]={456,595,308,451,520,260,260,260};
		const float h=mode==35?62.f:mode==32 || mode==33 ? 48.f:27.f;
		idVec3 pad;
		if ( !DrillFloor(idVec3(x[mode-31],0,1),idBounds(idVec3(-h,-h,0),idVec3(h,h,mode==35?119:101)),pad) ) return false;
		const idVec3 pos=p.GetPhysics()->GetOrigin();
		idDict a;
		a.Set("classname",types[mode-31]);
		a.SetInt("reprisal_test_desk",owner);
		a.SetBool("reprisal_response_trial",true);
		a.SetInt("rp_field_mode",mode);
		a.SetVector("origin",pad);
		a.SetFloat("angle",(pos-pad).ToYaw());
		if ( mode==32 ) a.SetBool("reprisal_drive_lab",true);
		if ( mode>=36 ) { a.SetInt("health",165); a.SetBool("reprisal_lab_wait",true); }
		if ( demo ) a.SetInt("rp_demo_at",gameLocal.time+(mode>=36?2100:mode<=33?755:1380));
		if ( mode<=33 && demo ) a.SetBool("rp_hold_trial",true);
		idEntity *subject=NULL;
		if ( !gameLocal.SpawnEntityDef(a,&subject) || !subject || !subject->IsType(idAI::Type) ) {
			ClearTrialEntities(owner); return false;
		}
		ActivateRangeTarget(subject,p);
		if ( mode==32 || mode==33 ) {
			auto place=[&](const char *kind,const idVec3 &at,float yaw,bool plank=false) {
				if ( (at-pos).ToVec2().LengthSqr()<Square(52.f) ) return (idEntity*)NULL;
				idDict b;
				b.Set("classname",kind); b.SetInt("reprisal_test_desk",owner);
				b.SetFloat("angle",yaw); b.SetVector("origin",at);
				if ( plank ) {
					b.Set("model","models/reprisal/range/crate_stave.ase");
					b.SetBool("solid",true); b.SetInt("reprisal_panel_hp",40);
				}
				idEntity *e=NULL; gameLocal.SpawnEntityDef(b,&e);
				if ( e && plank ) e->GetPhysics()->SetContents(CONTENTS_SOLID|CONTENTS_OPAQUE);
				return e;
			};
			if ( mode==32 ) {
				const float yaw=(pos-pad).ToYaw();
				const idMat3 axis=idAngles(0,yaw,0).ToMat3();
				const idVec3 at=idVec3(pad.x,pad.y,1)+axis[0]*207;
				for ( int i=-1;i<=1;++i ) place("func_static",at+axis[1]*(19.3f*i),yaw,true);
				place("moveable_chair1",at+axis[0]*78+axis[1]*24+idVec3(0,0,36),yaw+20);
			} else {
				place("moveable_chair1",idVec3(257,-79,37),155);
				place("moveable_cokecan",idVec3(237,-56,8),50);
				idEntity *body=place("monster_zombie_maint",idVec3(255,87,2),142);
				if ( body && body->IsType(idAI::Type) ) {
					body->spawnArgs.SetBool("reprisal_lab_wait",true);
					body->health=1;
					body->Damage(gameLocal.world,gameLocal.world,idVec3(0,1,0),"damage_bullet_machinegun",1.f,INVALID_JOINT);
				}
			}
		}
	}
	ModuleConsoleStatus(panel,va("#str_%d",91717+mode-27));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field lab %d demo=%d\n",mode,int(demo));
	return true;
}

// The new panel stages ordinary actors in the long lane. In manual mode
// they have no scripted timers and must choose their actions in combat.
static bool SpawnEncounterLab(idPlayer &p,idEntity &panel,idEntity &desk,int mode) {
	if ( !BeginRangeTrial(p,&desk) ) return false;
	const int owner=gameLocal.GetSpawnId(&desk);
	const bool demo=!panel.spawnArgs.GetBool("reprisal_manual");
	const idVec3 pos=p.GetPhysics()->GetOrigin();
	const int now=gameLocal.time;
	if ( mode==43 ) {
		const idVec3 ear=p.GetEyePosition();
		const float side=gameLocal.world->spawnArgs.GetInt("rp_omen_index")%2?1.f:-1.f;
		if ( !CampaignHordes::EchoDemon(p,ear+idVec3(207,87*side,13),owner) ) return false;
	} else {
		const char *const types[]={"monster_zsec_machinegun","monster_demon_imp","monster_demon_revenant","monster_zombie_maint"};
		idVec3 spot(411,-30,1);
		if ( mode==40 ) spot=idVec3(idMath::ClampFloat(244,508,pos.x+462),pos.y<0?-127:127,1);
		if ( mode==41 ) spot=idVec3(476,0,1);
		if ( mode==42 ) spot=idVec3(388,-31,1);
		idVec3 pad;
		if ( !DrillFloor(spot,idBounds(idVec3(-26,-26,0),idVec3(26,26,92)),pad) ) return false;
		const float yaw=(pos-pad).ToYaw();
		const idMat3 axis=idAngles(0,yaw,0).ToMat3();
		if ( mode==39 || mode==42 ) {
			const bool cover=mode==39;
			idVec3 at=cover ? pos-axis[0]*110.f : pad-axis[0]*46.f;
			at.z=1;
			trace_t check;
			if ( gameLocal.clip.TraceBounds(check,at,at+idVec3(0,0,1),idBounds(idVec3(-21,-21,1),idVec3(21,21,66)),MASK_MONSTERSOLID,&p) ) return false;
			idDict b;
			b.Set("classname","func_static");
			b.Set("model",cover?"models/reprisal/range/plate.ase":"models/reprisal/range/slab_stone.ase");
			b.SetBool("solid",true);
			b.SetInt("reprisal_test_desk",owner);
			b.SetFloat("angle",yaw);
			b.SetVector("origin",at);
			idEntity *e=NULL;
			if ( !gameLocal.SpawnEntityDef(b,&e) || !e ) return false;
			e->GetPhysics()->SetContents(CONTENTS_SOLID|CONTENTS_OPAQUE);
		}
		idDict a;
		a.Set("classname",types[mode-39]);
		a.SetInt("reprisal_test_desk",owner);
		a.SetBool("reprisal_response_trial",true);
		a.SetInt("rp_field_mode",mode);
		a.SetVector("origin",pad);
		a.SetFloat("angle",yaw);
		if ( mode==42 ) { a.SetInt("health",1); a.SetBool("reprisal_lab_wait",true); }
		if ( mode==39 && demo ) a.SetVector("rp_flush_mark",pos);
		if ( demo ) {
			a.SetInt("rp_demo_at",now+(mode==42?2380:1410));
			if ( mode!=42 ) a.SetBool("rp_hold_trial",true);
		}
		idEntity *target=NULL;
		if ( !gameLocal.SpawnEntityDef(a,&target) || !target || !target->IsType(idAI::Type) ) {
			ClearTrialEntities(owner); return false;
		}
		ActivateRangeTarget(target,p);
	}
	ModuleConsoleStatus(panel,va("#str_%d",91735+mode-39));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Encounter lab %d demo=%d\n",mode,int(demo));
	return true;
}
