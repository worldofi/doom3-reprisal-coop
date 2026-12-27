// Reload interruption is visual until the weapon script's only addToClip.
// Keep a checkpoint on the player, as weapon entities are reused across slots.
bool idWeapon::MagazineReload() const {
	if(!weaponDef || gameLocal.isMultiplayer || !owner || IsLeftGun() || owner->DualWielding()) return false;
	const char *s=weaponDef->GetName();
	return !idStr::Icmp(s,"weapon_pistol") || !idStr::Icmp(s,"weapon_machinegun") ||
	       !idStr::Icmp(s,"weapon_reaper") || !idStr::Icmp(s,"weapon_plasmagun");
}

void idWeapon::TrackMagazineSwitch() {
	if(!owner || !weaponDef || !isLinked || gameLocal.isMultiplayer || owner->health<=0) return;
	if(state=="Reload" && WEAPON_LOWERWEAPON && MagazineReload() && scriptObject.GetFunction("Lower")) {
		const int now=gameLocal.time;
		const idAnimBlend *track=animator.CurrentAnim(ANIMCHANNEL_ALL);
		const int start=track->GetStartTime();
		const int duration=animDoneTime-start;
		if(duration<=0 || now>=animDoneTime || !track->AnimNum() || idStr::Icmpn(track->AnimName(),"reload",6)) return;
		const char *type=weaponDef->GetName();
		const float t=float(now-start)/duration;
		const float gate=!idStr::Icmp(type,"weapon_reaper")?.21f:(!idStr::Icmp(type,"weapon_pistol")?.32f:.38f);
		if(t>=gate && AmmoAvailable()>ammoClip) {
			const int percent=idMath::ClampInt(21,79,int(t*100));
			owner->spawnArgs.SetInt(va("rp_resume_%s",type),percent);
			owner->spawnArgs.SetInt(va("rp_prior_%s",type),ammoClip);
			if(g_debugWeapon.GetBool()) gameLocal.Printf("Magazine saved %s %d pct clip=%d\n",type,percent,ammoClip);
		}
		WEAPON_ATTACK=false;WEAPON_RELOAD=false;
		spawnArgs.Delete("rp_last_end");
		SetState("Lower",3);
	} else if(state=="Idle" && idealState.IsEmpty() && !WEAPON_LOWERWEAPON && IsReady() && MagazineReload()) {
		const char *type=weaponDef->GetName();
		const idStr key=va("rp_resume_%s",type);
		if(!owner->spawnArgs.FindKey(key)) return;
		if(AmmoAvailable()<=ammoClip || ammoClip>=MaxLoadedRounds() ||
		   ammoClip!=owner->spawnArgs.GetInt(va("rp_prior_%s",type))) {
			owner->spawnArgs.Delete(key); return;
		}
		if(!owner->PrepareShieldReload()) {
			WEAPON_ATTACK=false;WEAPON_RELOAD=false;
			SetState("Reload",5);
		}
	}
}

// A short action sound at the end of each magazine. The weapon channel
// remains dedicated to the shot, and automatic fire does not stack tails.
void idWeapon::LastRoundCue() {
	if(!owner || !weaponDef || !isLinked || gameLocal.isMultiplayer || gameLocal.inCinematic ||
	   cvarSystem->GetCVarBool("s_noSound") || ammoClip<0 || clipSize<3 || ammoClip>2) return;
	const char *n=weaponDef->GetName();
	if(!CanKeepRound(n) && idStr::Icmp(n,"weapon_chaingun") && idStr::Icmp(n,"weapon_plasmagun")) return;
	const char *cue=ammoClip==0?"reprisal_empty_latch":"reprisal_low_latch";
	StartSoundShader(declManager->FindSound(cue),SND_CHANNEL_BODY3,0,false,NULL);
	if(g_debugWeapon.GetBool()) gameLocal.Printf("Magazine latch %s %d\n",n,ammoClip);
}

void idWeapon::BreechSmoke() {
	if (!weaponDef || idStr::Icmp(weaponDef->GetName(),"weapon_reaper") ||
	    ejectJointView==INVALID_JOINT || gameLocal.isMultiplayer || !owner || !owner->CanShowWeaponViewmodel() ||
	    g_skipFX.GetBool() || g_performanceMode.GetBool() || GorePressure() || !gameLocal.smokeParticles ||
	    gameLocal.time<spawnArgs.GetInt("rp_port_due")) return;
	idVec3 at; idMat3 local;
	if(!GetGlobalJointTransform(true,ejectJointView,at,local)) return;
	spawnArgs.SetInt("rp_port_due",gameLocal.time+233);
	trace_t tr;gameLocal.clip.TracePoint(tr,playerViewOrigin,at,MASK_SOLID,owner);
	if(tr.fraction<1) return;
	const auto *fx=static_cast<const idDeclParticle*>(declManager->FindType(DECL_PARTICLE,"reprisal_breech_wisp",false));
	if(fx) gameLocal.smokeParticles->EmitSmoke(fx,gameLocal.time,((gameLocal.time+entityNumber)%431)/431.f,at,playerViewAxis);
	if(g_debugWeapon.GetBool()) gameLocal.Printf("Reaper breech %d %s\n",int(fx!=NULL),at.ToString(1));
}
