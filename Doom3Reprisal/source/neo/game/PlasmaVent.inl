// Per-rifle state lives in the weapon's saved dictionary. The render handle
// is transient. A loaded game resumes the pose without replaying the cue.
static constexpr int PLASMA_VENT_MS = 560;
static constexpr int PLASMA_JET_MS = 53;

bool idWeapon::PlasmaCooling() const {
	return spawnArgs.GetInt("rp_vent_until") > gameLocal.time;
}

void idWeapon::BeginPlasmaVent() {
	if ( !spawnArgs.FindKey("rp_plasma_burst") ) return;
	spawnArgs.Delete("rp_plasma_burst");
	if ( !isLinked || !owner || owner->health <= 0 || gameLocal.inCinematic ||
	     IsHidden() || disabled || WEAPON_LOWERWEAPON || IsHolstered() ) return;
	// Never overlap the charged orb's initial kick with the wrist turn.
	const int delay = idMath::ClampInt(0,200,spawnArgs.GetInt("reprisal_cannon_recoil","-500")+200-gameLocal.time);
	spawnArgs.SetInt("rp_vent_until",gameLocal.time+delay+PLASMA_VENT_MS);
	spawnArgs.SetBool("rp_vent_cue",true);
	WEAPON_ATTACK = false;
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Plasma vent %s t%d until%d clip%d\n",
		IsLeftGun()?"left":"right",gameLocal.time,gameLocal.time+delay+PLASMA_VENT_MS,ammoClip);
}

void idWeapon::PosePlasmaVent() {
	const int elapsed = gameLocal.time - spawnArgs.GetInt("rp_vent_until") + PLASMA_VENT_MS;
	if ( elapsed >= PLASMA_VENT_MS ) {
		spawnArgs.Delete("rp_vent_until");
		spawnArgs.Delete("rp_vent_cue");
		return;
	}
	if ( elapsed < 0 || !isLinked || !owner || hide || disabled || IsHidden() || IsInspecting() ||
	     WEAPON_LOWERWEAPON || IsReloading() || owner->health <= 0 || gameLocal.inCinematic ) return;
	if ( elapsed >= PLASMA_JET_MS && gameLocal.isNewFrame && spawnArgs.FindKey("rp_vent_cue") ) {
		// A full magazine can occupy every weapon voice with reflections.
		// Use a free player voice only when no sound started on the rifle.
		int duration = 0;
		if ( elapsed < PLASMA_JET_MS+120 ) {
			const idSoundShader *vent = declManager->FindSound("reprisal_plasma_vent");
			StartSoundShader(vent,SND_CHANNEL_BODY2,0,false,&duration);
			if ( !duration ) owner->StartSoundShader(vent,SND_CHANNEL_ANY,0,false,&duration);
			if ( duration && g_debugDamage.GetBool() ) gameLocal.Printf("Plasma hiss %s t%d length%d\n",IsLeftGun()?"left":"right",gameLocal.time,duration);
		}
		if ( duration || elapsed >= PLASMA_JET_MS+120 ) spawnArgs.Delete("rp_vent_cue");
	}
	// Move about the grip, preserving the existing bob, sight position and
	// attachments. Roll each wrist outwards while showing the side vents.
	const float side = IsLeftGun() ? -1.f : 1.f;
	const float t = Min(1.f,Min(elapsed/149.f,(PLASMA_VENT_MS-elapsed)/223.f));
	const float u = t*t*(3.f-2.f*t);
	const float yaw = owner->DualWielding() ? 3.8f : 8.f;
	const idVec3 grip(7.f,-side*5.f,-9.f);
	const idMat3 tilt = idAngles(-4.f*u,side*yaw*u,side*27.f*u).ToMat3();
	viewWeaponOrigin += (grip - grip*tilt + idVec3(-.72f,-side*1.25f,.2f)*u)*viewWeaponAxis;
	viewWeaponAxis = tilt * viewWeaponAxis;
}

void idWeapon::PresentPlasmaVent( bool visible ) {
	const int age = gameLocal.time - spawnArgs.GetInt("rp_vent_until") + PLASMA_VENT_MS - PLASMA_JET_MS;
	idVec3 origin;
	idMat3 joint;
	const bool emit = visible && age >= 0 && age < 505 && !g_skipFX.GetBool() && isLinked &&
		!hide && !WEAPON_LOWERWEAPON && !IsReloading() && !IsInspecting();
	const jointHandle_t vent = emit ? animator.GetJointHandle("fx") : INVALID_JOINT;
	if ( vent == INVALID_JOINT || !GetGlobalJointTransform(true,vent,origin,joint) ) {
		if ( plasmaSteam >= 0 ) gameRenderWorld->FreeEntityDef(plasmaSteam);
		plasmaSteam = -1;
		return;
	}
	renderEntity_t jet = {};
	jet.hModel = renderModelManager->FindModel("reprisal_plasma_vent.prt");
	jet.allowSurfaceInViewID = owner->entityNumber+1;
	jet.weaponDepthHack = true;
	jet.noShadow = true;
	const float side = IsLeftGun() ? -1.f : 1.f;
	jet.origin = origin + idVec3(-2.18f,.31f*side,.72f)*viewWeaponAxis;
	jet.axis = idAngles(0,0,-5.f*side).ToMat3()*viewWeaponAxis;
	jet.shaderParms[0] = jet.shaderParms[1] = jet.shaderParms[2] = jet.shaderParms[3] = 1.f;
	jet.shaderParms[SHADERPARM_TIMEOFFSET] = -MS2SEC(gameLocal.time-age);
	jet.shaderParms[SHADERPARM_DIVERSITY] = IsLeftGun() ? .35f : .76f;
	jet.bounds = jet.hModel->Bounds(&jet);
	if ( plasmaSteam < 0 ) plasmaSteam = gameRenderWorld->AddEntityDef(&jet);
	else gameRenderWorld->UpdateEntityDef(plasmaSteam,&jet);
}

