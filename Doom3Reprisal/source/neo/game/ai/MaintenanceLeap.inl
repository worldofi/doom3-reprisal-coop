// idAI::CrossBrokenSteps helpers, in namespace Escort. Coordinates are
// anchors for the two flights in mc_underground, never forced positions.
// Every takeoff and landing is checked against the current map and actors.
struct VaultPlan {
	int route=0;          // Signed route. Positive heads upstairs.
	idVec3 goal=vec3_origin;
	float stop=3.f;
	bool vault=false;
	bool retry=false;
};
static bool Cargo(const idEntity *e) {
	if(!e || !e->IsType(idMoveable::Type))return false;
	const char *n=e->GetName();
	return !idStr::Icmpn(n,"crane_beam",10) || !idStr::Icmpn(n,"crane_box",9);
}
static bool StableFooting(idAI &g,idVec3 &dest) {
	// Stairs support the front or back of a boot before the centre.
	// Use a standing sweep and also reject the edge of a drop.
	const idPhysics *ph=g.GetPhysics();
	const idVec3 up(0,0,1);
	trace_t t;
	if(!gameLocal.clip.Translation(t,dest+up*25,dest-up*26,ph->GetClipModel(),ph->GetAxis(),ph->GetClipMask(),&g) ||
	   t.c.normal.z<.82f || t.fraction<.02f || t.c.entityNum<0)return false;
	idEntity *e=gameLocal.entities[t.c.entityNum];
	if(!e || e->IsType(idMoveable::Type) || e->IsType(idActor::Type) || e->IsType(idMover::Type))return false;
	dest=t.endpos+up*.35f;
	if(!gameLocal.clip.TracePoint(t,dest+up*2,dest-up*22,MASK_SOLID,&g) || t.c.normal.z<.68f)return false;
	return true;
}
static bool VaultArc(idAI &g,const idVec3 &from,const idVec3 &to,idVec3 &velocity) {
	const idPhysics *ph=g.GetPhysics();
	const idVec3 gravity=ph->GetGravity(),d=to-from;
	const float span=d.ToVec2().Length();
	// Shortest low arc that clears both the obstruction and the ceiling.
	for(float duration:{.445f,.49f,.54f,.59f,.64f,.69f,.72f}) {
		if(span>duration*346.f)continue;
		const idVec3 v=d/duration-gravity*(.5f*duration);
		if(v.z<76 || v.z>466 || v.z+duration*gravity.z> -55.f)continue;
		idVec3 prev=from;
		bool clear=true;
		for(int j=1;j<=20;j++) {
			const float time=duration*(j*.05f);
			const idVec3 p=from+v*time+gravity*(.5f*time*time);
			trace_t t;
			if(gameLocal.clip.Translation(t,prev,p,ph->GetClipModel(),ph->GetAxis(),ph->GetClipMask(),&g)) {
				clear=false;break;
			}
			prev=p;
		}
		if(clear) {
			velocity=v+gravity*(.0005f*gameLocal.msec);
			return true;
		}
	}
	return false;
}

// Short approach options keep the guards clear of the support column.
// If the load landed in a different place, test the other side too.
static const idVec3 runIn[]={
	idVec3(2754,-1249,72),idVec3(2750,-1241,72),idVec3(2740,-1245,72),idVec3(2727,-1245,72),idVec3(2763,-1243,72),
	idVec3(2746,-1226,72),idVec3(2706,-1246,72),idVec3(2816,-1180,72),idVec3(2823,-1151,72),
	idVec3(2815,-1212,72),idVec3(2795,-1164,72),idVec3(2814,-1235,72)
};
static const idVec3 treads[]={
	idVec3(2816,-1330,106),idVec3(2816,-1345,116),idVec3(2829,-1330,106),idVec3(2802,-1332,106),
	idVec3(2816,-1360,126),idVec3(2816,-1377,137),idVec3(2816,-1395,150),idVec3(2816,-1313,96)
};
static bool ShelfArc(idAI &g,const idVec3 &from,int route,idVec3 &dest,idVec3 &velocity) {
	const bool up=route>0;
	if(abs(route)==2) {
		for(int j:{0,1,-1,2}) {
			idVec3 to(up?2210.f+8*j:2093.f-9*j,-1088,up?72.f:0.f);
			if(StableFooting(g,to) && VaultArc(g,from,to,velocity)){dest=to;return true;}
		}
		return false;
	}
	const idVec3 *targets=up?treads:runIn;
	const int count=up?int(sizeof(treads)/sizeof(*treads)):int(sizeof(runIn)/sizeof(*runIn));
	for(int j=0;j<count;j++){
		idVec3 to=targets[j];
		if((to-from).ToVec2().LengthSqr()>Square(216.f) || !StableFooting(g,to))continue;
		if(VaultArc(g,from,to,velocity)){dest=to;return true;}
	}
	return false;
}
static bool OnImpSteps(const idVec3 &v) {
	return v.x>1988 && v.x<2308 && v.y> -1142 && v.y< -1034 && v.z>=-7 && v.z<91;
}
static bool FallenLoad(idAI &g) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time;
	if(now>=s.GetInt("rp_load_scan")) {
		s.SetInt("rp_load_scan",now+306);
		bool debris=false;
		for(int j=1;j<=9;j++) {
			idEntity *e=gameLocal.FindEntity(j<=5?va("crane_beam%d",j):va("crane_box%d",j-5));
			if(!Cargo(e) || e->IsHidden() || e->GetBindMaster() || !e->GetPhysics()->GetContents())continue;
			const idBounds &b=e->GetPhysics()->GetAbsBounds();
			if(b[1].z<78 || b[0].z>202 || b[1].x<2610 || b[0].x>2858 || b[1].y< -1455 || b[0].y> -1043)continue;
			debris=true;
			if(e->GetPhysics()->GetLinearVelocity().LengthSqr()>Square(29.f))s.SetInt("rp_load_moving",now+430);
		}
		s.SetBool("rp_load_down",debris);
	}
	return s.GetBool("rp_load_down");
}
static int MaintenanceRoute(idAI &g,idPlayer &p) {
	const idVec3 org=g.GetPhysics()->GetOrigin(),lead=p.GetPhysics()->GetOrigin();
	if(org.x<1988 || org.x>2860 || org.y< -1520 || org.y> -1034 || org.z< -7 || org.z>201 ||
	   !Underground() || gameLocal.inCinematic || p.noclip || p.spectating || p.IsHidden() || p.health<=0 ||
	   p.spawnArgs.GetBool("rp_crane_wait") || g.spawnArgs.GetBool("rp_on_ladder") ||
	   g.spawnArgs.GetInt("rp_order") || gameLocal.time<g.spawnArgs.GetInt("rp_yield_until") ||
	   gameLocal.time<g.spawnArgs.GetInt("rp_vault_retry"))return 0;
	if(OnImpSteps(org)) {
		idEntity *damaged=gameLocal.FindEntity("postinvasion_steps");
		if(!damaged || damaged->IsHidden() || !gameLocal.FindEntity("underground_impstairs_1"))return 0;
		// When there is room, leave the lip for the next climber.
		idAI *mate=Companion(3-g.spawnArgs.GetInt("rp_escort"));
		if(Ready(mate) && !mate->spawnArgs.GetInt("rp_order")) {
			const idVec3 q=mate->GetPhysics()->GetOrigin();
			if(org.x>=2180 && org.x<2253 && q.x<2180 && q.x>1975 && q.y> -1160 && q.y< -1030 && lead.x>2260)return 4;
			if(org.x<=2134 && org.x>2040 && q.x>2134 && q.x<2320 && q.y> -1140 && q.y< -1030 && lead.x<2080)return -4;
		}
		if(org.x<2180 && lead.x>2192 && lead.z>48 && (lead.x>2318 || lead.y> -1145))return 2;
		if(org.x>2134 && lead.x<2105 && lead.z<29 && lead.y< -1000)return -2;
		return 0;
	}
	const bool lower=org.x>=2432 && org.z>=62 && org.z<=117 && org.y>=-1297;
	const bool flight=org.x>=2772 && org.y< -1290 && org.y> -1510 && org.z>66;
	if(!lower && !flight)return 0;
	const bool up=lead.z>95 && ((lead.x>2632 && lead.y< -1314) || lead.z>203);
	const bool down=lead.z<104 && lead.y> -1292 && (lead.x<2776 || lead.y> -1190);
	// Clear the last riser so the second marine can stand on the landing.
	if(up && flight && org.y<=-1480 && org.x>2775 && (lead.x<2740 || lead.z>210) &&
	   (g.spawnArgs.GetInt("rp_vault_lane")==3 || g.spawnArgs.GetInt("rp_vault_lane")==5))return 5;
	if(down && lower && org.x>2681 && org.y< -1212 && lead.x<2650 &&
	   (g.spawnArgs.GetInt("rp_vault_lane")==-3 || g.spawnArgs.GetInt("rp_vault_lane")==-5))return -5;
	if(!((up && (lower || org.y> -1480)) || (down && flight)))return 0;
	if(!FallenLoad(g))return 0;
	return up?3:-3;
}

// Match the actual round walking hull and its contents mask. A square
// shoulder test can start inside the pillar beside the entrance.
static bool DeckWalk(idAI &g,const idVec3 &from,const idVec3 &to) {
	trace_t t;
	const idPhysics *ph=g.GetPhysics();
	const idVec3 up(0,0,1);
	if(idMath::Fabs(from.z-to.z)>12.f)return false;
	if(gameLocal.clip.Translation(t,from,to,ph->GetClipModel(),ph->GetAxis(),ph->GetClipMask(),&g))return false;
	const int n=1+int((to-from).Length()/16.f);
	for(int j=1;j<=n;j++) {
		const idVec3 pt=from+(to-from)*(float(j)/n);
		if(!gameLocal.clip.TracePoint(t,pt+up*11,pt-up*14,MASK_SOLID,&g) || t.c.normal.z<.7f)return false;
	}
	return true;
}
static bool AccessToDeck(idAI &g,const idVec3 &org,const idVec3 &launch,idVec3 &next) {
	if((launch-org).ToVec2().LengthSqr()<Square(5.f)) {next=launch;return true;}
	idVec3 end=launch;
	if(DeckWalk(g,org,end)){next=launch;return true;}
	// Try the bends either side of the pillar, never step over a railing.
	for(idVec3 bend:{idVec3(2664,-1249,72.5f),idVec3(2630,-1243,72.5f),idVec3(2676,-1090,72.5f),
	    idVec3(2816,-1080,72.5f),idVec3(2580,-1214,72.5f),idVec3(2700,-1248,72.5f)}) {
		if((bend-org).LengthSqr()<Square(9.f) || !DeckWalk(g,org,bend))continue;
		end=launch;
		if(DeckWalk(g,bend,end)){next=bend;return true;}
	}
	return false;
}
static void MaintenancePlan(idAI &g,idPlayer &p,VaultPlan &plan) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time,r=plan.route;
	const bool up=r>0;
	const idVec3 org=g.GetPhysics()->GetOrigin(),lead=p.GetPhysics()->GetOrigin();
	plan.goal=org;
	idAI *other=Companion(3-s.GetInt("rp_escort"));
	if(Ready(other) && !other->spawnArgs.GetInt("rp_order")) {
		const idVec3 mate=other->GetPhysics()->GetOrigin();
		if(other->spawnArgs.GetBool("rp_gap_air") || (now<other->spawnArgs.GetInt("rp_gap_land") &&
		   (mate-org).LengthSqr()<Square(230.f)))return;
		if(other->spawnArgs.GetInt("rp_vault_lane")==r) {
			const idVec3 split=mate-org;
			// On the way down, the marine in line with the flight goes
			// before a partner standing on the side of the upper landing.
			const float ahead=abs(r)==2?split.x:r==-3?
				-split.y+idMath::Fabs(mate.x-2816)-idMath::Fabs(org.x-2816):-split.y+.45f*split.x;
			if((split.LengthSqr()<Square(64.f) && (up?ahead:-ahead)>0) ||
			   other->spawnArgs.FindKey("rp_vault_fire"))return;
		}
	}
	if(abs(r)==5) {
		const idVec3 exitPoint=up?idVec3(2770,-1494,192.4f):idVec3(2663,-1234,72.4f);
		if(DeckWalk(g,org,exitPoint))plan.goal=exitPoint;
		else plan.retry=true;
		return;
	}
	if(abs(r)==4) {
		plan.goal=idVec3(up?2257.f:2035.f,up?-1072.f:-1104.f,org.z);
		return;
	}
	if(abs(r)==2) {
		const idVec3 at(up?2096.f:2215.f,-1088,org.z);
		if((up?org.x<2092:org.x>2219) || idMath::Fabs(org.y+1088)>14.f) {
			plan.goal=at;
			if((org.x-at.x)*(up?1:-1)>0)plan.goal.x=org.x;
		} else plan.vault=true;
		return;
	}
	if(now<s.GetInt("rp_load_moving"))return;
	// Continue along the centre of the first flight after the vault.
	if(up && org.y< -1308 && org.x>=2776) {
		if((lead-org).LengthSqr()>Square(56.f))plan.goal=idVec3(2816,-1487,192);
		return;
	}
	if(!up && org.y< -1351) {
		if(org.y< -1455 && idMath::Fabs(org.x-2816)>12.f)plan.goal=idVec3(2816,-1480,192);
		else plan.goal=idVec3(2816,-1346,114);
		return;
	}
	if(up && org.x<2586) {
		plan.goal=idVec3(2600,-1118,72.4f);
		if(!DeckWalk(g,org,plan.goal))plan.retry=true;
		return;
	}
	if(now<s.GetInt("rp_vault_plan_at")) {
		plan.goal=s.GetVector("rp_vault_way");
		plan.vault=s.GetBool("rp_vault_ready");
		return;
	}
	s.SetInt("rp_vault_plan_at",now+252);
	idVec3 dest,v;
	if(!up || (org.x>2690 && (org.y< -1200 || org.x>2780) && ShelfArc(g,org,r,dest,v))) {
		plan.vault=true;
	} else {
		// Check the full flight *before* walking to a proposed takeoff.
		for(idVec3 point:runIn) {
			if(!StableFooting(g,point) || !AccessToDeck(g,org,point,plan.goal))continue;
			if(ShelfArc(g,point,r,dest,v)) {
				plan.vault=(org-point).ToVec2().LengthSqr()<=Square(4.f);
				break;
			}
			plan.goal=org;
		}
	}
	if(!plan.vault && plan.goal==org){plan.retry=true;return;}
	s.SetVector("rp_vault_way",plan.goal);s.SetBool("rp_vault_ready",plan.vault);
	if(g_debugDamage.GetBool())gameLocal.Printf("Escort route %s %d at %s via %s ready%d\n",g.GetName(),r,org.ToString(1),plan.goal.ToString(1),plan.vault);
}

