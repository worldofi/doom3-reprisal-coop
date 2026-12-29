// The interaction only starts on the actual casualty, in reach and in sight.
// Holding the key keeps the player's hands on the task. Releasing it,
// moving away, taking a hit or opening the PDA cancels without spending a kit.
static bool Down(const idAI *g){return g && g->spawnArgs.FindKey("rp_bleed_until");}
static void Revive(idPlayer &p,idAI &g,int hp) {
	idDict &s=g.spawnArgs;
	g.health=idMath::ClampInt(1,100,hp);
	for(const char *k:{"rp_bleed_until","rp_help_call","rp_down_start","rp_pinned","rp_pressure","rp_wound_at",
	    "rp_squad_brace","rp_cover_mode","rp_tuck","rp_study","rp_evade","rp_dodge_until","rp_spot_until","rp_duty","rp_path_at","rp_flee_next","rp_just_fought","rp_hurt_voice"})s.Delete(k);
	s.SetInt("rp_recovered",gameLocal.time);s.SetInt("reprisal_cover_time",gameLocal.time+750);
	s.SetInt("reprisal_look",gameLocal.time+380);
	p.spawnArgs.Delete("rp_rescuing");
	Hint(p,va("%s   /   BACK UP   %d HP",Label(s.GetInt("rp_escort")),g.health));
}
static int Casualty(idPlayer &p,int reach) {
	const idVec3 eye=p.GetEyePosition(),f=p.viewAngles.ToForward();
	for(int i:{1,2}) {
		idAI *g=Guard(i);if(!Down(g))continue;
		const idVec3 pos=g->GetPhysics()->GetOrigin()+idVec3(0,0,29),d=pos-eye;
		const float t=d*f;
		if(t<1 || t>reach || (d-f*t).LengthSqr()>Square(26.f))continue;
		trace_t tr;
		if(!gameLocal.clip.TracePoint(tr,eye,pos,MASK_SHOT_BOUNDINGBOX,&p) || tr.c.entityNum==g->entityNumber)return i;
	}
	return 0;
}
static bool Assist(idPlayer &p) {
	int role=Casualty(p,102);
	idAI *g=role?Guard(role):NULL;
	if(!Down(g) || gameLocal.time>=g->spawnArgs.GetInt("rp_bleed_until"))return false;
	idDict &s=p.spawnArgs;
	const int kit=s.GetInt("rp_kit");
	s.Delete("rp_orders_at");
	if(kit) {s.Delete("rp_kit");Revive(p,*g,kit);return true;}
	s.SetInt("rp_rescuing",gameLocal.GetSpawnId(g));s.SetInt("rp_aid_time",gameLocal.time);
	return true;
}
static bool FirstAid(idPlayer &p,bool allowed) {
	idDict &s=p.spawnArgs;
	if(!s.FindKey("rp_rescuing"))return false;
	const int time=s.GetInt("rp_aid_time"),age=gameLocal.time-time;
	const int i=allowed?Casualty(p,106):0;
	idAI *g=i?Guard(i):NULL;
	if(!Down(g) || gameLocal.time>=g->spawnArgs.GetInt("rp_bleed_until") || s.GetInt("rp_rescuing")!=gameLocal.GetSpawnId(g) || age<0 ||
	   p.lastDmgTime>time || (p.usercmd.buttons&(BUTTON_ATTACK|BUTTON_6)) ||
	   !(p.usercmd.flags&UCF_USE_HELD)) {s.Delete("rp_rescuing");return false;}
	if(age>=2250)Revive(p,*g,15);
	return true;
}
static void RescueHud(idPlayer &p) {
	int row=0;
	for(int i:{1,2}) {
		idAI *g=Guard(i);if(!Down(g))continue;
		const int seconds=Max(0,(g->spawnArgs.GetInt("rp_bleed_until")-gameLocal.time+999)/1000);
		const bool treating=p.spawnArgs.GetInt("rp_rescuing")==gameLocal.GetSpawnId(g);
		const int pct=idMath::ClampInt(0,100,(gameLocal.time-p.spawnArgs.GetInt("rp_aid_time"))*100/2250);
		const char *action=treating?va("FIRST AID  %d%%",pct):p.spawnArgs.GetInt("rp_kit")?"U   USE MEDKIT":"HOLD U   FIRST AID";
		const idStr msg=va("%s DOWN   %02ds   /   %s",Label(i),seconds,action);
		Panel(136,55+row*26,368,msg.c_str(),true);row++;
	}
}
