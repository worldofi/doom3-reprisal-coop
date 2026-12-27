// Modes stay append-only. A pending trial can be serialized in an older save.
static bool SpawnResponsePair(idPlayer &p,idEntity &panel,idEntity &desk,int mode) {
	const bool two=mode==49 || mode==53, demo=!panel.spawnArgs.GetBool("reprisal_manual");
	const int owner=gameLocal.GetSpawnId(&desk);
	const char *actors[]={"monster_demon_imp","monster_demon_hellknight","monster_demon_pinky","monster_demon_revenant","monster_zsec_machinegun"};
	const float r=mode==50?53:mode==51?51:mode==52?36:24;
	const idBounds box(idVec3(-r,-r,0),idVec3(r,r,mode==50?128:mode==52?107:90));
	idVec3 pads[2];
	const idVec3 src=p.GetPhysics()->GetOrigin();
	const float side=src.y>0?1.f:-1.f;
	idVec3 spot(mode==49?488:mode==51?572:mode==53?316:566,mode==49?-63:mode==51?-88:0,1);
	if(mode==50) {
		// The ceiling above the control desk is lower than the one over
		// the lane. Start just above floor level with the full knight hull.
		bool found=false;
		for(float angle : {0.f,-6.f,6.f,-16.f,16.f,-32.f,32.f,-47.f,47.f}) {
			const idVec3 forward=idAngles(0,p.viewAngles.yaw+angle,0).ToForward();
			if(forward.x<.6f) continue;
			spot=src+forward*100; spot.z=1;
			if(spot.x < -24 || spot.x>625 || idMath::Fabs(spot.y)>163) continue;
			if(DrillFloor(spot,box,pads[0],10.f)) {found=true; break;}
		}
		// A narrow clear strip runs alongside the monitors and weapon racks.
		if(!found && src.x>=-116 && src.x<=64 && src.y>=124 && src.y<=192)
			found=DrillFloor(idVec3(src.x+98,156,1),box,pads[0],10.f);
		if(!found && !DrillFloor(idVec3(194,0,1),box,pads[0])) return false;
	} else if(!DrillFloor(spot,box,pads[0])) return false;
	if(two && !DrillFloor(mode==49?idVec3(428,60,1):idVec3(443,-58*side,1),box,pads[1])) return false;
	if(mode==51) {
		// A solid plate across the charge lane, clear of the starting position.
		const idVec3 at(209,-88,1);
		idVec3 floor;
		if(!DrillFloor(at,idBounds(idVec3(-12,-38,0),idVec3(12,38,85)),floor)) return false;
		idDict b; b.Set("classname","func_static"); b.Set("model","models/reprisal/range/slab_stone.ase");
		b.SetVector("origin",floor); b.SetInt("reprisal_test_desk",owner); b.SetBool("solid",true);
		idEntity *plate=NULL;
		if(!gameLocal.SpawnEntityDef(b,&plate) || !plate) return false;
	}
	idAI *pair[2]={NULL,NULL};
	for(int i=0;i<(two?2:1);++i) {
		idDict a;
		a.Set("classname",actors[mode-49]); a.SetInt("reprisal_test_desk",owner);
		a.SetBool("reprisal_response_trial",true); a.SetInt("rp_field_mode",mode);
		a.SetVector("origin",pads[i]); a.SetFloat("angle",(src-pads[i]).ToYaw()); a.SetBool("rp_partner",i!=0);
		if(demo) {
			a.SetInt("rp_demo_at",gameLocal.time+(mode==50?1350:1640));
			a.SetBool("rp_hold_trial",true);
		}
		idEntity *e=NULL;
		if(!gameLocal.SpawnEntityDef(a,&e) || !e || !e->IsType(idAI::Type)) { ClearTrialEntities(owner); return false; }
		pair[i]=static_cast<idAI*>(e); ActivateRangeTarget(e,p);
	}
	if(two) for(int i=0;i<2;++i) pair[i]->spawnArgs.SetInt("rp_partner_id",gameLocal.GetSpawnId(pair[1-i]));
	ModuleConsoleStatus(panel,va("#str_%d",91773+mode-49));
	if(g_debugDamage.GetBool()) gameLocal.Printf("Response lab %d demo=%d\n",mode,int(demo));
	return true;
}

// Practice uses the same range, visibility, ammunition and contact checks
// as the campaign. The only override is the choice of imp choreography.
static bool SpawnExecutionLane(idPlayer &p,idEntity &panel,idEntity &desk,int mode) {
	const int owner=gameLocal.GetSpawnId(&desk);
	const char *actors[]={"monster_zsec_pistol","monster_zombie_maint","monster_demon_imp","monster_zsec_machinegun",
        "monster_zombie_maint","monster_zsec_pistol","monster_demon_revenant","monster_demon_mancubus","monster_zombie_maint","monster_demon_pinky"};
    const float r=mode==61?52.f:mode==63?51.f:mode==60?34.f:24.f;
    const idBounds box(idVec3(-r,-r,0),idVec3(r,r,mode==61?120:mode==60?104:88));
	idVec3 pad,stone;
	bool ready=false;
	for ( int x:{208,304,426,536} ) {
		if ( !DrillFloor(idVec3(x,0,1),box,pad,12.f) ) continue;
		if ( mode==54 && !DrillFloor(idVec3(x+35,0,1),idBounds(idVec3(-9,-27,0),idVec3(9,27,70)),stone) ) continue;
		ready=true;break;
	}
	if ( !ready ) return false;
	if ( mode==54 ) {
		idDict b; b.Set("classname","func_static"); b.Set("model","models/reprisal/range/slab_stone.ase");
		b.SetVector("origin",stone); b.SetInt("reprisal_test_desk",owner); b.SetBool("solid",true);
		idEntity *plate=NULL;
		if ( !gameLocal.SpawnEntityDef(b,&plate) || !plate ) return false;
	}
	idDict a;
	a.Set("classname",actors[mode-54]); a.SetInt("reprisal_test_desk",owner);
	a.SetBool("reprisal_impact_dummy",true); a.SetBool("reprisal_finisher_lane",true);
	a.SetBool("ignore_flashlight",true); a.SetInt("rp_rehearsal",mode);
	a.SetVector("origin",pad); a.SetFloat("angle",180);
	idEntity *e=NULL;
	if ( !gameLocal.SpawnEntityDef(a,&e) || !e || !e->IsType(idAI::Type) ) { ClearTrialEntities(owner); return false; }
	ActivateRangeTarget(e,p);
	ModuleConsoleStatus(panel,va("#str_%d",mode>=58 ? 93909+mode-58 : 91835+mode-54));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Execution lane %d at %s\n",mode,pad.ToString());
	return true;
}

// All pads must be clear before committing even the first actor.
static bool SpawnDemonDrill(idPlayer &p,idEntity &panel,idEntity &desk,int mode) {
    const char* actors[]={"monster_demon_pinky","monster_demon_hellknight","monster_demon_revenant","monster_demon_imp","monster_zsec_machinegun"};
    const int count=mode==64?4:mode==65||mode==68?2:1;
    const int owner=gameLocal.GetSpawnId(&desk);
    const idVec3 src=p.GetPhysics()->GetOrigin();
    const float front=mode==64?574:mode==65?400:mode==66?170:mode==67?345:448;
    idVec3 pads[4];
    for(int i=0;i<count;i++) {
        const float r=i?23.f:mode==64||mode==65?53.f:mode==66?33.f:25.f;
        const idBounds hull(idVec3(-r,-r,0),idVec3(r,r,mode==65&&!i?128:mode==66?105:88));
        idVec3 at(front,0,1);
        if(i) at=mode==64?idVec3(front-114*i,i==2?-27:26,1):
            mode==65?idVec3(front-84,45,1):idVec3(front-104,4,1);
        if(!DrillFloor(at,hull,pads[i],10.f)) return false;
    }
    idAI* group[4]={};
    for(int i=0;i<count;i++) {
        idDict a;
        a.Set("classname",i?(mode==68?"monster_zsec_pistol":"monster_zombie_maint"):actors[mode-64]);
        a.SetInt("reprisal_test_desk",owner);a.SetInt("rp_field_mode",mode);
        a.SetBool("reprisal_response_trial",true);a.SetBool("rp_partner",i!=0);
        a.SetVector("origin",pads[i]);a.SetFloat("angle",(src-pads[i]).ToYaw());
        if (!i && mode==66) {
            a.SetInt("remake_launcher_left_hp",0);a.SetInt("remake_launcher_right_hp",0);
            a.SetInt("rp_scrap",2);
        }
        if (!panel.spawnArgs.GetBool("reprisal_manual")) {
            a.SetInt("rp_demo_at",gameLocal.time+(i?4350:1260));a.SetBool("rp_hold_trial",true);
        }
        idEntity *e=NULL;
        if(!gameLocal.SpawnEntityDef(a,&e)||!e||!e->IsType(idAI::Type)) { ClearTrialEntities(owner);return false; }
        group[i]=static_cast<idAI*>(e);ActivateRangeTarget(e,p);
    }
    if(count>1) group[0]->spawnArgs.SetInt("rp_partner_id",gameLocal.GetSpawnId(group[1]));
    ModuleConsoleStatus(panel,va("#str_%d",93920+mode-64));
    if(g_debugDamage.GetBool()) gameLocal.Printf("Demon drill %d count %d\n",mode,count);
    return true;
}
