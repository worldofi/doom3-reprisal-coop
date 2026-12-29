// Small, saved list of short-lived environmental hazards. Physics and visibility
// use the same positions. Detail settings only affect the extra particles.
static void UtilityZone(const idVec3 &at,const idVec3 &normal,bool electric,bool test=false) {
	if(gameLocal.inCinematic || gameLocal.isMultiplayer || !gameLocal.world)return;
	idDict &s=gameLocal.world->spawnArgs;
	const int n=electric?0:1+(s.GetInt("rp_jet_side")^1);
	if(!electric) s.SetInt("rp_jet_side",n-1);
	idVec3 origin=at;
	if(electric) {
		trace_t tr;
		const idVec3 start=at+normal*9;
		if(!gameLocal.clip.TracePoint(tr,start,start-idVec3(0,0,124),MASK_SOLID,NULL) ||
		   tr.c.normal.z<.64f) return;
		const idMaterial *m=tr.c.material;
		if(!test && (!m || (m->GetSurfaceType()!=SURFTYPE_METAL &&
			idStr::FindText(m->GetName(),"metal",false)<0 && idStr::FindText(m->GetName(),"grate",false)<0)))return;
		origin=tr.endpos+idVec3(0,0,3);
	}
	const int end=gameLocal.time+(electric?1740:1970);
	s.SetVector(va("rp_env_at%d",n),origin);
	s.SetVector(va("rp_env_dir%d",n),normal);
	s.SetInt(va("rp_env_end%d",n),end);
	s.SetInt("rp_zones",Max(end,s.GetInt("rp_zones")));
	if(g_debugDamage.GetBool())gameLocal.Printf("Zone %d %s until %d\n",n,origin.ToString(1),end);
}
static void UtilityTick(idWorldspawn &world) {
	idDict &s=world.spawnArgs;
	const int now=gameLocal.time;
	if(now>=s.GetInt("rp_zones") || now<s.GetInt("rp_zone_tick") || gameLocal.isMultiplayer || gameLocal.inCinematic)return;
	s.SetInt("rp_zone_tick",now+145);
	idPlayer *p=gameLocal.GetLocalPlayer(); if(!p)return;
	for(int i=0;i<3;i++) {
		if(now>=s.GetInt(va("rp_env_end%d",i))) continue;
		const idVec3 at=s.GetVector(va("rp_env_at%d",i)), n=s.GetVector(va("rp_env_dir%d",i));
		if((p->GetEyePosition()-at).LengthSqr()>Square(1080.f)) continue;
		idEntity *nearby[36];
		const int count=gameLocal.clip.EntitiesTouchingBounds(idBounds(at).Expand(148),CONTENTS_BODY|CONTENTS_MONSTERCLIP,nearby,36);
		for(int j=0;j<count;j++) {
			idEntity *e=nearby[j];
			if(!e->IsType(idAI::Type) || e->health<=0 || e->IsHidden() || !e->fl.takedamage || e->cinematic ||
			   e->spawnArgs.GetBool("reprisal_ally") || e->spawnArgs.GetBool("boss") || e->spawnArgs.FindKey("reprisal_boss_label") ||
			   e->spawnArgs.GetBool("reprisal_portal_baron") || e->spawnArgs.GetInt("rp_next_hazard")>now)continue;
			idAI *a=static_cast<idAI*>(e);
			if(a->GetEnemy()!=p && !a->spawnArgs.GetBool("rp_zone_trial"))continue;
			const idVec3 body=a->GetPhysics()->GetAbsBounds().GetCenter();
			const idVec3 end=i?body:a->GetPhysics()->GetOrigin()+idVec3(0,0,8);
			const idVec3 delta=end-at;
			const float dist=delta*n;
			if(i ? (dist<0 || dist>132 || (delta-n*dist).LengthSqr()>Square(24.f+.19f*dist)) :
				(!a->GetPhysics()->HasGroundContacts() || idMath::Fabs(delta.z)>22 || delta.LengthSqr()>Square(108.f))) continue;
			trace_t t;
			if(gameLocal.clip.TracePoint(t,at,end,MASK_SOLID,NULL) && t.c.entityNum!=e->entityNumber)continue;
			a->spawnArgs.SetInt("rp_next_hazard",now+(i?520:430));
			if(a->spawnArgs.GetInt("rp_scorched_again")<=now && !a->AttackInterrupted()) {
				a->spawnArgs.SetInt("rp_scorched_again",now+1460);
				a->UtilityReaction(!i);
			}
			const int before=a->health;
			if(!i)a->spawnArgs.SetInt("rp_terminal",2);
			a->Damage(&world,p,i?n:idVec3(0,0,1),i?"damage_rp_jet":"damage_rp_grid",1,INVALID_JOINT);
			if(a->health>0 && !i)a->spawnArgs.Delete("rp_terminal");
			if(g_debugDamage.GetBool())gameLocal.Printf("Hazard %d hit %s hp %d -> %d\n",i,e->GetName(),before,e->health);
		}
	}
}
bool RP_Concealed(const idActor &viewer,const idVec3 &eye,const idVec3 &goal) {
	if(!gameLocal.world || gameLocal.isMultiplayer || gameLocal.inCinematic ||
	   idStr::Icmpn(viewer.GetEntityDefName(),"monster_zsec_",13) || viewer.spawnArgs.GetBool("reprisal_ally"))return false;
	const idDict &s=gameLocal.world->spawnArgs;
	const int now=gameLocal.time;
	const idVec3 ray=goal-eye;
	const float d=ray.LengthSqr();
	if(d<Square(88.f))return false;
	if(s.GetInt("rp_zones")>now) for(int i=1;i<=2;i++) {
		if(s.GetInt(va("rp_env_end%d",i))<=now)continue;
		const idVec3 center=s.GetVector(va("rp_env_at%d",i))+s.GetVector(va("rp_env_dir%d",i))*66;
		const float f=(center-eye)*ray/d;
		if(f>0 && f<1 && (eye+ray*f-center).LengthSqr()<Square(42.f))return true;
	}
	if(d<Square(239.f) || !s.GetInt("rp_shadows"))return false;
	idPlayer *p=gameLocal.GetLocalPlayer();
	if(!p || p->spawnArgs.GetInt("rp_no_stealth")>now)return false;
	for(int i=0;i<Min(6,s.GetInt("rp_shadows"));i++) {
		idEntityPtr<idEntity> lamp;
		if(!lamp.SetSpawnId(s.GetInt(va("rp_dark_ref%d",i))) || !lamp.GetEntity())continue;
		const idVec3 pos=s.GetVector(va("rp_dark_at%d",i));
		if((pos-goal).LengthSqr()<Square(134.f))return true;
	}
	return false;
}
