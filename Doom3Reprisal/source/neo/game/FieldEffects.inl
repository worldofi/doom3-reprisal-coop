// Field events borrow the global particle budget. No persistent emitters.
void idWorldspawn::BarrelHeat(idEntity &gun,const idVec3 &at,const idVec3 &dir) {
	idPlayer *viewer=gameLocal.GetLocalPlayer();
	if ( !viewer || !FullBallistics() || (viewer->GetEyePosition()-at).LengthSqr()>Square(871.f) ) return;
	const int now=gameLocal.time;
	const int n=now-gun.spawnArgs.GetInt("rp_shot_ms","-1000")>269?1:Min(12,gun.spawnArgs.GetInt("rp_heat")+1);
	gun.spawnArgs.SetInt("rp_heat",n);
	gun.spawnArgs.SetInt("rp_shot_ms",now);
	if ( n<5 || nextBarrel>now || now<gun.spawnArgs.GetInt("rp_vapor") ) return;
	nextBarrel=now+94;
	gun.spawnArgs.SetInt("rp_vapor",now+327);
	Spray("rp_barrel",at+dir*1.6f,dir);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field barrel heat %s\n",gun.GetName());
}
void idWorldspawn::PulseFuel(const idVec3 &at,const idVec3 &dir) {
	if ( gameLocal.time<nextLeak || !RoundsEnabled() || GorePressure()>=3 ) return;
	const idPlayer *viewer=gameLocal.GetLocalPlayer();
	if ( !viewer || (viewer->GetEyePosition()-at).LengthSqr()>Square(1050.f) ) return;
	nextLeak=gameLocal.time+(FullBallistics()?61:211);
	Spray("rp_fuel",at,dir);
}
void idWorldspawn::Mist(const idVec3 &at,const idVec3 &dir,int energy) {
	if(CoopScenery::Mist(at,dir,energy))return;
	const idPlayer *viewer=gameLocal.GetLocalPlayer();
	if ( energy<16 || nextMist>gameLocal.time || !viewer || !CoopScenery::GorePaint() || gameLocal.inCinematic ||
	     !g_bloodEffects.GetBool() || !g_goreExtras.GetBool() || g_skipFX.GetBool() || GorePressure()>=2 ||
	     (viewer->GetEyePosition()-at).LengthSqr()>Square(875.f) ) return;
	nextMist=gameLocal.time+(energy>=60?92:152);
	idVec3 fan=dir+idVec3(0,0,.24f);
	if ( fan.Normalize()<.01f ) fan.Set(0,0,1);
	Spray("rp_mist",at,fan);
	if ( energy>=60 && g_goreQuality.GetInteger()>=2 && GorePressure()==0 &&
	     (viewer->GetEyePosition()-at).LengthSqr()<Square(600.f) &&
	     gameLocal.time>=spawnArgs.GetInt("rp_bloom_next") ) {
		spawnArgs.SetInt("rp_bloom_next",gameLocal.time+285);
		Spray("rp_blood_haze",at+fan*2.f,fan);
		if(energy>=72 && !g_skipFX.GetBool())Glow(at+fan*8.f,false);
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field mist energy %d\n",energy);
}
void idWorldspawn::PanelSplinters(idEntity &panel,const idVec3 &dir) {
	if ( !RoundsEnabled() ) return;
	const idVec3 at=panel.GetPhysics()->GetAbsBounds().GetCenter();
	Spray("rp_wood",at,dir);
	if ( FullBallistics() ) Spray("rp_wood",at+idVec3(0,0,15),dir);
}
// Only the instant of contact, never a scan of all active entities.
// Scripted movers, active monsters, intact quest objects and players are exempt.
void idWorldspawn::DisplaceProps(idEntity &source,const idVec3 &at,const idVec3 &dir,float radius,bool charge) {
	if ( gameLocal.isMultiplayer || gameLocal.inCinematic ) return;
	const bool muzzle=charge && source.IsType(idPlayer::Type);
	idEntity *nearby[40];
	const int count=gameLocal.clip.EntitiesTouchingBounds(idBounds(at).Expand(radius),
		CONTENTS_SOLID|CONTENTS_BODY|CONTENTS_CORPSE|CONTENTS_MOVEABLECLIP,nearby,40);
	int moved=0;
	for ( int i=0;i<count && moved<(charge?4:14);++i ) {
		idEntity *e=nearby[i];
		if ( !e || e==&source || e->IsHidden() || e->GetBindMaster() || e->targets.Num() ) continue;
		const bool rag=!charge && e->IsType(idAI::Type) && e->health<=0 && static_cast<idAI*>(e)->IsActiveAF();
		if ( !rag && !e->IsType(idMoveable::Type) ) continue;
		idPhysics *phys=e->GetPhysics();
		if ( !phys || !phys->IsPushable() || gameLocal.time<e->spawnArgs.GetInt("rp_pushed") ) continue;
		const float mass=phys->GetMass();
		if ( muzzle && (mass>23 || e->spawnArgs.GetBool("noimpact") || e->spawnArgs.GetBool("notPushable")) ) continue;
		const bool chair=idStr::FindText(e->spawnArgs.GetString("model"),"/chairs/",false)>=0;
		if ( mass<=0 || (!rag && !chair && mass>(charge?130.f:280.f)) || e->IsType(idExplodingBarrel::Type) ) continue;
		const idVec3 point=phys->GetAbsBounds().GetCenter();
		idVec3 away=point-at;
		const float distance=away.Normalize();
		if ( distance>radius || (charge && away*dir<(muzzle?.28f:-.05f)) ) continue;
		trace_t clip;
		if ( gameLocal.clip.TracePoint(clip,at,point,MASK_SOLID,&source) && clip.c.entityNum!=e->entityNumber ) continue;
		if ( charge ) away=away*.55f+dir*.82f;
		away.z=charge?.37f:.68f; away.Normalize();
		const float gain=(muzzle?46.f:charge?374.f:333.f)*(1.f-.56f*distance/radius);
		e->spawnArgs.SetInt("rp_pushed",gameLocal.time+455);
		if ( rag ) {
			// Share the impulse across the articulated body, not a single joint.
			for ( int j=0;j<phys->GetNumClipModels();++j )
				phys->SetLinearVelocity(phys->GetLinearVelocity(j)*.24f+away*gain,j);
		} else e->ApplyImpulse(&source,0,point+idVec3(0,0,4),away*(gain*mass));
		++moved;
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field %s moved %s mass %.1f\n",
			muzzle?"muzzle":charge?"ram":"slam",e->GetName(),mass);
	}
}
