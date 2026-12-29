// Private to the two rescued marines. Check intent, not just velocity:
// the engine has already clipped the player's velocity at contact.
namespace Escort {
static void ClearWay(idAI &g,idPlayer &p) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time;
	const idVec3 org=g.GetPhysics()->GetOrigin();
	const idVec3 d=org-p.GetPhysics()->GetOrigin();
	const bool nearby=idMath::Fabs(d.z)<64 && d.ToVec2().LengthSqr()<Square(89.f);
	// Old saves can contain a pass-through timer. Contact is always solid.
	if(s.FindKey("rp_squeeze"))s.Delete("rp_squeeze");
	const idMat3 axis=idAngles(0,p.viewAngles.yaw,0).ToMat3();
	idVec3 wish=axis[0]*float(p.usercmd.forwardmove)-axis[1]*float(p.usercmd.rightmove);
	if(!nearby || gameLocal.inCinematic || p.health<=0 || p.noclip || p.spectating ||
	   wish.Normalize()<12.f || d*wish<3.f || idMath::Fabs(d.x*wish.y-d.y*wish.x)>39.f)return;
	if(now<s.GetInt("rp_give_space"))return;
	// In a vent the animated head can be above the low collision hull.
	const idVec3 center=g.GetPhysics()->GetAbsBounds().GetCenter();
	if(!EyeLine(p.GetPhysics()->GetAbsBounds().GetCenter(),center,&p))return;
	s.SetInt("rp_give_space",now+145);
	auto yield=[&](idAI &a,const idVec3 &from) {
		idDict &b=a.spawnArgs;
		b.SetVector("rp_yield_from",from);
		b.SetInt("rp_yield_until",now+500);
		b.SetVector("rp_away",wish);
		b.SetInt("rp_away_until",now+500);
		b.Delete("rp_path_at");
	};
	yield(g,org-wish*48);
	idAI *other=Companion(3-s.GetInt("rp_escort"));
	if(other && other->health>0 && !other->IsHidden()) {
		const idVec3 between=other->GetPhysics()->GetOrigin()-org;
		if(between*wish>0 && between.LengthSqr()<Square(95.f) &&
		   idMath::Fabs(between.x*wish.y-between.y*wish.x)<41.f &&
		   EyeLine(center,other->GetPhysics()->GetAbsBounds().GetCenter(),&g))yield(*other,org);
	}
}

// Two low hulls can fit shoulder to shoulder where neither guard can
// stand up. Once the trail has expired there is no waypoint left to
// separate them. Take a short step only if the full rig fits at its end.
static bool StandClear(idAI &g,idPlayer &player,idVec3 &step) {
	idDict &s=g.spawnArgs;
	const idPhysics *body=g.GetPhysics();
	const idVec3 org=body->GetOrigin();
	const idBounds full(s.GetVector("rp_hull_mins"),s.GetVector("rp_hull_maxs"));
	idVec3 away=org-player.GetPhysics()->GetOrigin();
	idAI *mate=Companion(3-s.GetInt("rp_escort"));
	if(mate && !mate->IsHidden() && mate->health>0) {
		const idVec3 diff=org-mate->GetPhysics()->GetOrigin();
		if(diff.LengthSqr()<away.LengthSqr())away=diff;
	}
	away.z=0;
	if(away.Normalize()<1.f)away=idVec3(1,0,0);
	const idVec3 up(0,0,1);
	for(float angle:{0.f,45.f,-45.f,90.f,-90.f,135.f,-135.f,180.f}) {
		const idVec3 to=org+idAngles(0,away.ToYaw()+angle,0).ToForward()*16.f;
		trace_t tr;
		if(!gameLocal.clip.TracePoint(tr,to+up*5,to-up*5,MASK_SOLID,&g) || tr.c.normal.z<.75f)continue;
		const idVec3 foot=tr.endpos+up*.25f;
		if(gameLocal.clip.Translation(tr,org,foot,body->GetClipModel(),body->GetAxis(),body->GetClipMask(),&g) ||
		   gameLocal.clip.TraceBounds(tr,foot,foot+up,full,s.GetInt("rp_hull_mask"),&g))continue;
		step=to-org;
		return true;
	}
	s.SetInt("rp_rejoin_at",gameLocal.time+260);
	return false;
}

// A bad footprint on the inside of a turn must not stall a flight. Fit
// a full-width sweep above the riser and require floor under each sample.
// Never skip a rung, a duct, a drop, the landing queue or a blocked door.
static int NextTread(idAI &g,const idDict &trail,int cur,int last) {
	const idVec3 start=g.GetPhysics()->GetOrigin();
	const float rise=pm_stepsize.GetFloat()+.75f;
	const int mask=MASK_PLAYERSOLID;
	idBounds hull=g.GetPhysics()->GetBounds();hull[0].z+=rise;
	const idClipModel shape{ idTraceModel(hull,8) };
	int best=cur;
	for(int i=cur+1;i<=Min(last,cur+6);i++) {
		const idVec4 n=Node(trail,i);
		const idVec3 delta=n.ToVec3()-start;
		if(n.w>0 || idMath::Fabs(delta.z)>rise*2 || delta.ToVec2().LengthSqr()>Square(43.f))break;
		if(delta.ToVec2().LengthSqr()<Square(4.f))continue;
		trace_t tr;
		if(gameLocal.clip.Translation(tr,start,n.ToVec3(),&shape,mat3_identity,mask,&g))continue;
		float floor=start.z;
		bool clear=true;
		for(int j=1;j<=4;j++) {
			idVec3 at=start+delta*(j*.25f);at.z=floor;
			if(!gameLocal.clip.TracePoint(tr,at+idVec3(0,0,rise),at-idVec3(0,0,rise+2),MASK_SOLID,&g) ||
			   tr.c.normal.z<.68f) {clear=false;break;}
			floor=tr.endpos.z;
		}
		if(clear && idMath::Fabs(floor-n.z)<rise)best=i;
	}
	return best;
}
}
