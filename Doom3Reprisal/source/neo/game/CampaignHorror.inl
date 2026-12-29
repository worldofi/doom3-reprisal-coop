// Only props already audited for the ambient pool are eligible. No story corpse
// is repositioned. Pull the physics bodies in small steps and let friction stop them.
static void PullIntoDark(idPlayer &p,idDict &s) {
	const int now=gameLocal.time;
	idEntityPtr<idEntity> ref;
	ref.SetSpawnId(s.GetInt("rp_drag_id"));
	idEntity *e=ref.GetEntity();
	s.Delete("rp_drag_id");
	if(!e || e->IsHidden() || !e->IsType(idAFEntity_Base::Type) || e->GetBindMaster() ||
	   now>=s.GetInt("rp_drag_end") || !Playing(&p) || p.objectiveSystemOpen ||
	   !cvarSystem->GetCVarBool("g_horrorFX"))return;
	idPhysics_AF *af=static_cast<idAFEntity_Base*>(e)->GetAFPhysics();
	if(!af || e->GetPhysics()!=af || !af->GetNumBodies())return;
	const idVec3 c=af->GetAbsBounds().GetCenter();
	idVec3 delta=c-p.GetEyePosition();
	if(delta.Normalize()<92 || delta*p.viewAngles.ToForward()>.12f)return;
	const idVec3 dir=s.GetVector("rp_drag_direction");
	trace_t t;
	if(gameLocal.clip.TracePoint(t,c,c+dir*37,MASK_SOLID,e) ||
	   !gameLocal.clip.TracePoint(t,c+dir*25,c+dir*25-idVec3(0,0,30),MASK_SOLID,e) || t.c.normal.z<.8f)return;
	for(int i=0;i<af->GetNumBodies();++i)af->SetLinearVelocity(dir*(i?63.f:87.f),i);
	if((s.GetVector("rp_drag_last")-c).LengthSqr()>Square(6.f) && g_bloodEffects.GetBool() && g_decals.GetBool()) {
		gameLocal.world->CrawlMark(c,idVec3(0,0,-1),dir,false,false);
		s.SetVector("rp_drag_last",c);
	}
	s.SetInt("rp_drag_tick",now+102);s.SetInt("rp_drag_id",gameLocal.GetSpawnId(e));
}
static bool SlipAway(idPlayer &p,idDict &s,int now) {
	if(!ducts.Num() || !fallen.Num() || s.GetBool("rp_body_dragged") || !cvarSystem->GetCVarBool("g_horrorFX") || GorePressure())return false;
	const idVec3 eye=p.GetEyePosition();
	for(int i=0;i<fallen.Num();++i) {
		idEntity *e=gameLocal.FindEntity(fallen[i]);
		if(!e || e->IsHidden() || e->GetBindMaster() || e->targets.Num() || !e->IsType(idAFEntity_Base::Type) ||
		   e->spawnArgs.GetBool("reprisal_wake_spent") || !e->GetPhysics()->IsAtRest())continue;
		const idVec3 c=e->GetPhysics()->GetAbsBounds().GetCenter();
		idVec3 delta=c-eye;
		const float span=delta.Normalize();
		if(span<91 || span>335)continue;
		if(delta*p.viewAngles.ToForward()>.12f) {
			trace_t t;
			if(delta*p.viewAngles.ToForward()>.65f && !gameLocal.clip.TracePoint(t,eye,c,MASK_SOLID,&p)) {
				// Leave ordinary wake-ups alone when there is no vent to pull toward.
				for(int j=0;j<ducts.Num();++j) {
					idVec3 to=ducts[j]-c;
					if(idMath::Fabs(to.z)>143)continue;
					to.z=0;
					if(to.LengthSqr()<Square(60.f) || to.LengthSqr()>Square(620.f))continue;
					e->spawnArgs.SetInt("rp_body_seen",now+7600);
					break;
				}
			}
			continue;
		}
		if(now>=e->spawnArgs.GetInt("rp_body_seen"))continue;
		idVec3 dir=vec3_origin;float best=620;
		for(int j=0;j<ducts.Num();++j) {
			idVec3 toward=ducts[j]-c;
			if(idMath::Fabs(toward.z)>143)continue;
			toward.z=0;float r=toward.Normalize();
			if(r<60 || r>best || toward*delta<-.2f)continue;
			trace_t t;
			if(gameLocal.clip.TracePoint(t,c,c+toward*73,MASK_SOLID,e))continue;
			dir=toward;best=r;
		}
		if(dir.LengthSqr()<.5f)continue;
		e->spawnArgs.SetBool("reprisal_wake_spent",true);
		s.SetBool("rp_body_dragged",true);
		s.SetVector("rp_drag_direction",dir);s.SetVector("rp_drag_last",c);
		s.SetInt("rp_drag_end",now+1550);s.SetInt("rp_drag_id",gameLocal.GetSpawnId(e));
		s.SetInt("reprisal_hush_due",now+9200);
		HallNoise(c,"pinkyscrape1",false,0);
		if(g_debugDamage.GetBool())gameLocal.Printf("Body drag %s near duct\n",e->GetName());
		return true;
	}
	return false;
}
