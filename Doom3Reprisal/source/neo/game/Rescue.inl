// Branch only at the two original scene relays. Keep all map progression targets.
namespace Rescue {
static bool Pad(const idVec3 &center, idVec3 &pad, idEntity *ignore=NULL) {
	const idVec3 up(0,0,1);
	const idBounds box(idVec3(-16,-16,0),idVec3(16,16,75));
	for(int ring=0;ring<13;ring++) {
		const float r=ring==0?0:((ring-1)/4+1)*24.f;
		const idVec3 top=center+idAngles(0,90*ring,0).ToForward()*r+up*30;
		trace_t tr;
		if(!gameLocal.clip.TracePoint(tr,top,top-up*54,MASK_SOLID,ignore) || tr.c.normal.z<.85f)continue;
		pad=tr.endpos+up*1.5f;
		if(!gameLocal.clip.TraceBounds(tr,pad,pad+up,box,MASK_MONSTERSOLID,ignore))return true;
	}
	return false;
}
static void Retire(const char *name) {
	idEntity *e=gameLocal.FindEntity(name);
	if(e) { e->Hide(); e->GetPhysics()->SetContents(0); e->PostEventMS(&EV_Remove,0); }
}
static bool AtAirlock(idDict &s) {
	idEntity *gun=gameLocal.FindEntity("moveable_item_pistol_2");
	// Taking Ryan's specific desk pistol commits to the retail airlockdrag scene.
	// Carrying a different pistol, including in an older save, changes nothing.
	if(s.GetBool("rp_ryan_lost"))return false;
	if(s.GetBool("rp_ryan_unarmed") || !gun || gun->IsHidden()) {
		s.SetBool("rp_ryan_lost",true);
		return false;
	}
	idVec3 a,b;
	if(!Pad(idVec3(-446,-1425,-231),a) || !Pad(idVec3(-304,-1411,-231),b) ||
	   (a-b).LengthSqr()<Square(75.f))return false;
	idDict d; d.Set("classname","monster_zombie_jumpsuit"); d.SetVector("origin",b);
	d.Set("skin","skins/reprisal/airlock_orange");
	d.SetFloat("angle",(a-b).ToYaw());d.SetBool("rp_rescue_attacker",true);
	// A wounded walker: Ryan can finish it while the broken locks cycle.
	d.SetInt("health",14);
	idEntity *attacker=NULL;
	if(!gameLocal.SpawnEntityDef(d,&attacker) || !attacker || !attacker->IsType(idAI::Type)) return false;
	idAI *ally=idAI::SpawnSurvivor(a,(b-a).ToYaw(),0,1);
	if(!ally){attacker->PostEventMS(&EV_Remove,0);return false;}
	Retire("moveable_item_pistol_2");
	Retire("underground_security_helmet_mark_1");
	Retire("underground_fatty_1");
	Retire("underground_fatty_2");
	// The gate opens only a sliver at first. Pick out the silhouettes with
	// a single fading, local maintenance light until the jam is cleared.
	if(!g_skipFX.GetBool()) {
		idDict pool;
		pool.SetVector("origin",a+idVec3(27,-47,74));
		pool.Set("_color","0.84 0.64 0.43");
		pool.Set("light_radius","182 128 126");
		pool.SetBool("noshadows",true);
		idLight *light=static_cast<idLight*>(gameLocal.SpawnEntityType(idLight::Type,&pool));
		if(light){light->FadeOut(6.7f);light->PostEventMS(&EV_Remove,6800);}
	}
	attacker->ProcessEvent(&EV_Activate,ally);
	s.SetBool("rp_ryan_joined",true);
	if(g_debugDamage.GetBool())gameLocal.Printf("Rescue Ryan %s vs %s\n",a.ToString(1),b.ToString(1));
	return true;
}
static bool AtHall(idDict &s) {
	s.SetBool("rp_holmes_scene",true);
	idEntity *holmes=gameLocal.FindEntity("marscity2_hallway_marine_1");
	if(!holmes || !s.GetBool("rp_holmes_saved") || holmes->health<=0)return false;
	idVec3 pad;
	if(!Pad(holmes->GetPhysics()->GetOrigin(),pad,holmes))return false;
	idAI *ally=idAI::SpawnSurvivor(pad,0,0,2);
	if(!ally)return false;
	Retire("marscity2_hallway_marine_1");Retire("marscity2_hallway_zombie_1");
	s.SetBool("rp_holmes_joined",true);
	if(g_debugDamage.GetBool())gameLocal.Printf("Rescue Holmes %s\n",pad.ToString(1));
	return true;
}
static int Branch(const idEntity &relay) {
	if(!gameLocal.world || gameLocal.isMultiplayer) return 0;
	idDict &s=gameLocal.world->spawnArgs;
	if(!idStr::Icmp(relay.GetName(),"airlockzombietrigger") &&
	   idStr::FindText(gameLocal.GetMapName(),"mc_underground",false)>=0)
		return s.GetBool("rp_ryan_joined") || AtAirlock(s)?1:0;
	if(!idStr::Icmp(relay.GetName(),"trigger_once_6") &&
	   idStr::FindText(gameLocal.GetMapName(),"mars_city2",false)>=0)
		return s.GetBool("rp_holmes_joined") || AtHall(s)?2:0;
	return 0;
}
}
