// Added after the original room helpers so older fixture numbers and
// pending EV_StationPulse events remain valid in existing saves.

static idEntity *Fitting(const char *model,Kind type,const idVec3 &p,float yaw,const char *name) {
	const idStr tag(name);
	idEntity *e=Model(Prop(model),p,idAngles(0,yaw,0).ToMat3(),0,type);
	if(e && !gameLocal.FindEntity(tag))e->SetName(tag);
	return e;
}
static void FitStrip(const idVec3 &p,int index) {
	trace_t t;
	// Select a flat patch between the ducts. The two versions of Mars City
	// have different ceiling details in the cafeteria.
	bool found=false;
	for(const idVec3 &offset:{vec3_origin,idVec3(0,44,0),idVec3(52,0,0),idVec3(-60,12,0),idVec3(0,102,0)}) {
		const idVec3 start=p+offset;
		if(!gameLocal.clip.TracePoint(t,start,start+up*208,MASK_SOLID,NULL) || t.c.normal.z>-.985f || t.endpos.z-p.z<16)continue;
		const idBounds box(idVec3(-23,-4,-4.65f),idVec3(23,4,-.23f));
		trace_t check;
		if(gameLocal.clip.TraceBounds(check,t.endpos,t.endpos-up*.08f,box,MASK_SOLID,NULL))continue;
		found=true;break;
	}
	if(!found)return;
	const idVec3 pos=t.endpos-up*1.35f;
	idEntity *bar=Fitting("leisure_strip",Bulb,pos,0,va("rp_lightbar%d",index));
	if(!bar)return;
	bar->spawnArgs.SetBool("rp_fluorescent",true);
	idDict l;l.SetVector("origin",pos-up*7);
	l.SetVector("light_radius",idVec3(108,96,Max(130.f,pos.z-p.z+115)));
	l.Set("_color","0.40 0.53 0.61");l.SetBool("noshadows",true);l.SetBool("rp_tube_light",true);
	if(auto *e=Make(idLight::Type,&l))bar->spawnArgs.SetInt("rp_bar_light",gameLocal.GetSpawnId(e));
}
static void Facilities() {
	if(!City() && !Has(gameLocal.GetMapName(),"/mars_city2."))return;
	auto &s=gameLocal.world->spawnArgs;
	if(s.GetBool("rp_recreation") || !Room(24))return;
	s.SetBool("rp_recreation",true);
	trace_t t;
	const idVec3 wall(-2656,-1004,198);
	if(gameLocal.clip.TracePoint(t,wall+idVec3(22,0,0),wall-idVec3(7,0,0),MASK_SOLID,NULL) && t.c.normal.x>.9f)
		Fitting("leisure_towels",Towel,t.endpos+idVec3(.2f,0,0),90,"rp_paper");
	FitStrip(idVec3(-3130,-1549,207),1);
	FitStrip(idVec3(-2560,-1115,222),2);
	if(g_debugDamage.GetBool())gameLocal.Printf("Rec room paper%d strip%d/%d\n",
		!!gameLocal.FindEntity("rp_paper"),!!gameLocal.FindEntity("rp_lightbar1"),!!gameLocal.FindEntity("rp_lightbar2"));
}

// This desk display in Reception is decorative on both visits.
// Keep its original model, GUI, damage state and map scripting.
static bool SecurityDisplay(idEntity &e) {
	return Is(e.GetName(),"func_static_5247") && (City() || Has(gameLocal.GetMapName(),"/mars_city2.")) &&
	       !e.IsHidden() && !e.spawnArgs.GetBool("reprisal_shorted") && !e.spawnArgs.GetBool("rp_spent") &&
	       Has(e.spawnArgs.GetString("model"),"/mcity/deskcomp/") && Passive(e);
}
static void DisplayHint(idPlayer &p) {
	const idVec3 eye=p.GetEyePosition();
	if((eye-idVec3(-1099,-1196,181)).LengthSqr()>Square(132.f) || p.objectiveSystemOpen ||
	   p.spawnArgs.FindKey("rp_play") || p.spawnArgs.FindKey("rp_held_id") || p.spawnArgs.FindKey("rp_can_wait"))return;
	trace_t t;
	if(gameLocal.clip.TracePoint(t,eye,eye+p.viewAngles.ToForward()*108,MASK_SHOT_RENDERMODEL|CONTENTS_CORPSE,&p) &&
	   t.c.entityNum>=0 && t.c.entityNum<ENTITYNUM_WORLD && gameLocal.entities[t.c.entityNum] &&
	   SecurityDisplay(*gameLocal.entities[t.c.entityNum]))p.spawnArgs.SetInt("rp_feed_hint",gameLocal.time+158);
}
static void StopPlay(idPlayer &p) {
	idDict &s=p.spawnArgs;
	if(s.FindKey("rp_turn_back") && !gameLocal.inCinematic && p.health>0) {
		const idVec3 v=s.GetVector("rp_turn_back");p.SetViewAngles(idAngles(v.x,v.y,0));
	}
	s.Delete("rp_play");s.Delete("rp_turn_back");s.Delete("rp_play_held");
}
static void BeginPlay(idPlayer &p,idEntity &e) {
	idDict &s=p.spawnArgs;
	s.SetInt("rp_play",gameLocal.GetSpawnId(&e));
	s.SetVector("rp_turn_back",idVec3(p.viewAngles.pitch,p.viewAngles.yaw,0));
	s.SetInt("rp_started",gameLocal.time);s.SetInt("rp_feed",0);
	s.SetBool("rp_play_held",(p.usercmd.buttons&BUTTON_6)!=0);
	Sound(e,"rp_site_switch");
	if(g_debugDamage.GetBool())gameLocal.Printf("Station play %s\n",e.GetName());
}
static void PlayTick(idPlayer &p,bool allowed) {
	idDict &s=p.spawnArgs;
	if(!s.FindKey("rp_play"))return;
	idEntity *e=Ref(s,"rp_play");
	usercmd_t &cmd=p.usercmd;
	const bool press=(cmd.buttons&BUTTON_6)!=0;
	if(press)p.buttonMask|=BUTTON_6;
	if(!allowed || !e || !SecurityDisplay(*e) || p.lastDmgTime>s.GetInt("rp_started") ||
	   cmd.upmove || cmd.forwardmove || cmd.rightmove || (cmd.buttons&BUTTON_ATTACK) ||
	   (e->GetPhysics()->GetOrigin()-p.GetEyePosition()).LengthSqr()>Square(144.f)) {
		StopPlay(p);return;
	}
	if(press && !s.GetBool("rp_play_held")) {
		s.SetInt("rp_feed",(s.GetInt("rp_feed")+1)%3);Sound(*e,"rp_site_switch");
		if(g_debugDamage.GetBool())gameLocal.Printf("Station feed %d\n",s.GetInt("rp_feed"));
	}
	if(press!=s.GetBool("rp_play_held"))s.SetBool("rp_play_held",press);
}

// A separate view for the monitor. The player's collision, sound
// listener, trigger contacts and world position remain at the controls.
bool Monitor(idPlayer &p,const renderView_t &view) {
	idDict &s=p.spawnArgs;
	if(!s.FindKey("rp_play") || gameLocal.inCinematic || gameLocal.GetCamera() || (gameLocal.isMultiplayer && !CoopScenery::Coop()) || p.health<=0)return false;
	idEntity *e=Ref(s,"rp_play");if(!e || e->IsHidden())return false;
	renderView_t feed=view;feed.viewID=0;
	if(!SecurityDisplay(*e))return false;
	const int i=idMath::ClampInt(0,2,s.GetInt("rp_feed"));
	{
		// Live views inside common areas, including the stock check-in
		// and Marine Command security camera positions.
		const idVec3 origins[]={idVec3(-3054,-1613,232),idVec3(-420,-1736,200),idVec3(-3288,-2456,280)};
		const idVec3 aim[]={idVec3(-3154,-1486,158),idVec3(-228,-2088,88),idVec3(-3624,-2600,268)};
		feed.vieworg=origins[i];
		feed.viewaxis=(aim[i]-feed.vieworg).ToAngles().ToMat3();
		gameLocal.CalcFov(83,feed.fov_x,feed.fov_y);
	}
	gameRenderWorld->RenderScene(&feed);
	using SquadUI::Panel;
	{
		Panel(17,18,330,va("LIVE   /   CAM 0%d   %s",i+1,i==0?"COMMON AREA":i==1?"TRANSFER BAY":"MARINE COMMAND"),false);
		Panel(381,434,242,"RMB  NEXT CAMERA    U  EXIT",true);
		const idMaterial *bar=declManager->FindMaterial("_white");
		renderSystem->SetColor(idVec4(.018f,.06f,.075f,.13f));
		for(int j=0;j<480;j+=4)renderSystem->DrawStretchPic(0,float(j),640,.7f,0,0,1,1,bar);
		renderSystem->SetColor(colorWhite);
	}
	return true;
}
