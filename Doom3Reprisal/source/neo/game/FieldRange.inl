// Same clear queue, floor tests and ownership as the other reaction panels.
static bool FieldRange(idPlayer &p,idEntity &panel,idEntity &desk,int mode) {
	if(mode<69 || mode>76)return false;
	const int owner=gameLocal.GetSpawnId(&desk);
	if(mode==76) {
		p.spawnArgs.SetInt("rp_wash_until",gameLocal.time+2120);
		ModuleConsoleStatus(panel,"#str_94177");
		return true;
	}
	const char *const actors[]={"monster_demon_hellknight","monster_demon_imp","monster_zsec_machinegun",
		"monster_zsec_machinegun","monster_zombie_maint","monster_zombie_maint","monster_zombie_fat"};
	const bool partner=mode==75;
	const float r=mode==69?53.f:mode==75?34.f:25.f;
	idVec3 at,backup;
	const idBounds box(idVec3(-r,-r,0),idVec3(r,r,mode==69?128:91));
	if(!DrillFloor(idVec3(partner?535:mode==70?445:357,0,1),box,at,10))return false;
	if(partner && !DrillFloor(idVec3(272,-57,1),idBounds(idVec3(-22,-22,0),idVec3(22,22,82)),backup,10))return false;
	idDict a;
	a.Set("classname",actors[mode-69]);a.SetInt("reprisal_test_desk",owner);
	a.SetBool("reprisal_response_trial",true);a.SetBool("rp_zone_trial",true);
	a.SetVector("origin",at);a.SetFloat("angle",(p.GetPhysics()->GetOrigin()-at).ToYaw());
	a.SetInt("rp_field_mode",mode);
	if(mode==73)a.SetInt("health",132);
	if(mode==74)a.SetInt("health",305);
	if(partner)a.SetBool("rp_rescue_attacker",true);
	if(mode<74 && (mode>=71 || !panel.spawnArgs.GetBool("reprisal_manual"))) {
		a.SetInt("rp_demo_at",gameLocal.time+1530);a.SetBool("rp_hold_trial",true);
	}
	idEntity *e=NULL;
	if(!gameLocal.SpawnEntityDef(a,&e) || !e || !e->IsType(idAI::Type))return false;
	if(partner) {
		idAI *ally=idAI::SpawnSurvivor(backup,(at-backup).ToYaw(),owner,1);
		if(!ally){ClearTrialEntities(owner);return false;}
		e->ProcessEvent(&EV_Activate,ally);
	} else ActivateRangeTarget(e,p);
	ModuleConsoleStatus(panel,va("#str_%d",94170+mode-69));
	if(g_debugDamage.GetBool())gameLocal.Printf("Field range %d %s at %s\n",mode,e->GetName(),at.ToString(1));
	return true;
}
