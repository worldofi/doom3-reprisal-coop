// The same bounded player trail is used by ordinary walking, stairs and
// ladders. Never treat a door, lift or a ladder segment as open ground.
static idVec4 Node(const idDict &s,int seq);
static idEntity *PlayerLift(idPlayer &p);
static bool Arrival(const idPlayer &player,int role,idVec3 &spot);
static bool EyeLine(const idVec3 &from,const idVec3 &to,idEntity *pass) {
	trace_t t;
	return !gameLocal.clip.TracePoint(t,from,to,MASK_SOLID,pass);
}
static bool WalkSample(idAI &g,idPlayer &p,int back,idVec3 &point) {
	const idDict &trail=p.spawnArgs;
	const int last=trail.GetInt("rp_trail_n"),start=trail.GetInt("rp_trail_base");
	const idVec3 lead=p.GetPhysics()->GetOrigin();
	if(!last)return false;
	idVec3 prev=lead;float walked=0;
	for(int i=last;i>=Max(start,last-24);--i) {
		const idVec4 node=Node(trail,i);
		if(node.w!=0 || (node.ToVec3()-prev).LengthSqr()>Square(68.f) || idMath::Fabs(node.z-lead.z)>19)break;
		walked+=(prev-node.ToVec3()).Length();prev=node.ToVec3();
		if(walked<back)continue;
		point=prev;
		return (point-lead).LengthSqr()>Square(44.f) && (g.GetPhysics()->GetOrigin()-point).LengthSqr()<Square(490.f);
	}
	return false;
}
static float Width(const idVec3 &at,const idVec3 &side,idPlayer &p) {
	trace_t wall;
	const idVec3 chest=at+idVec3(0,0,39);
	float span=0;
	for(int sign:{1,-1}) {
		gameLocal.clip.TracePoint(wall,chest,chest+side*(sign*128.f),MASK_SOLID,&p);
		span+=128.f*wall.fraction;
	}
	return span;
}
static void Survey(idPlayer &p,idAI &g,idAI *mate) {
	idDict &s=p.spawnArgs;
	const int now=gameLocal.time;
	if(now<s.GetInt("rp_formation_next"))return;
	s.SetInt("rp_formation_next",now+172);
	const idVec3 org=p.GetPhysics()->GetOrigin(),eye=p.GetEyePosition();
	idVec3 dir=p.GetPhysics()->GetLinearVelocity();dir.z=0;
	const float speed=dir.Normalize();
	if(speed>44.f)s.SetVector("rp_follow_axis",dir);
	else if(s.FindKey("rp_follow_axis"))dir=s.GetVector("rp_follow_axis");
	else dir=idAngles(0,p.viewAngles.yaw,0).ToForward();
	const idVec3 side(-dir.y,dir.x,0);
	const float span=Width(org,side,p);
	const bool narrow=span<(s.GetInt("rp_file_end")>now?123.f:106.f);
	if(narrow) {
		if(now>=s.GetInt("rp_file_end") || !s.GetInt("rp_front_guard")) {
			const bool first=!Ready(mate) || (mate->GetPhysics()->GetOrigin()-org).LengthSqr()>(g.GetPhysics()->GetOrigin()-org).LengthSqr();
			s.SetInt("rp_front_guard",first?g.spawnArgs.GetInt("rp_escort"):mate->spawnArgs.GetInt("rp_escort"));
			s.SetVector("rp_entry_point",org);
		}
		s.SetInt("rp_file_end",now+455);
		const idVec3 chest=org+idVec3(0,0,40);
		trace_t stop;
		if(gameLocal.clip.TracePoint(stop,chest,chest+dir*152,MASK_SOLID,&p) && stop.c.normal*dir<-.72f) {
			idEntity *e=gameLocal.entities[stop.c.entityNum];
			const float distance=152*stop.fraction;
			bool closed=e && !e->IsType(idDoor::Type) && !e->IsType(idMover::Type) && !e->GetRenderEntity()->gui[0];
			// A corner has a side opening before the end wall.
			for(float d=20;closed && d<distance;d+=31)if(Width(org+dir*d,side,p)>129.f)closed=false;
			if(closed && distance>=4.f) {
				s.SetInt("rp_pocket_end",now+430);
				s.SetVector("rp_dead_axis",dir);
			}
		}
	} else if(span>=191.f && speed>42.f)s.SetInt("rp_wide_end",now+680);
	trace_t tr;
	const idVec3 end=eye+p.viewAngles.ToForward()*134;
	if(gameLocal.clip.TracePoint(tr,eye,end,MASK_SHOT_RENDERMODEL,&p) && tr.c.entityNum<ENTITYNUM_WORLD) {
		idEntity *e=gameLocal.entities[tr.c.entityNum];
		if(e && e->IsType(idAFAttachment::Type))e=static_cast<idAFAttachment*>(e)->GetBody();
		// If a friendly is exactly in the way, look past his model only.
		// Walls and closed doors still terminate the short interaction ray.
		if(e && e->spawnArgs.GetInt("rp_escort")) {
			e=gameLocal.clip.TracePoint(tr,eye,end,MASK_SOLID,&p) && tr.c.entityNum<ENTITYNUM_WORLD?
				gameLocal.entities[tr.c.entityNum]:NULL;
		}
		if(e) {
			const char *m=e->spawnArgs.GetString("model");
			if(e->IsType(idDoor::Type) || e->GetRenderEntity()->gui[0] || e->spawnArgs.FindKey("gui") ||
			   idStr::FindText(m,"cabinet",false)>=0 || idStr::FindText(m,"locker",false)>=0 ||
			   idStr::FindText(m,"deskcomp",false)>=0 || idStr::FindText(m,"keyboard",false)>=0 ||
			   idStr::FindText(e->GetEntityDefName(),"locker",false)>=0 || idStr::FindText(m,"/newfridge/",false)>=0) {
				s.SetVector("rp_clear_panel",tr.endpos);s.SetInt("rp_panel_until",now+570);
			}
		}
	}
}
static Assignment Formation(idAI &g,idPlayer &p,idAI *mate,idVec3 &goal,idVec3 &look,float &radius) {
	idDict &s=g.spawnArgs;const idDict &a=p.spawnArgs;
	const int role=s.GetInt("rp_escort"),now=gameLocal.time;
	const idVec3 org=g.GetPhysics()->GetOrigin(),lead=p.GetPhysics()->GetOrigin();
	if(s.FindKey("rp_passage") || s.FindKey("rp_lift") || s.GetInt("rp_order") ||
	   now<s.GetInt("rp_clear_exit") || now<s.GetInt("rp_stair_until") || now<s.GetInt("rp_reply_face") ||
	   idMath::Fabs(lead.z-org.z)>29 || (lead-org).LengthSqr()>Square(445.f))return Normal;
	Survey(p,g,mate);
	idVec3 axis=a.GetVector("rp_follow_axis");
	if(axis.LengthSqr()<.85f)axis=idAngles(0,p.viewAngles.yaw,0).ToForward();
	const idVec3 side(-axis.y,axis.x,0);
	const bool pair=Ready(mate) && !mate->spawnArgs.GetInt("rp_order");
	const bool rear=pair && a.GetInt("rp_front_guard")!=role;
	const int sign=role==1?1:-1;
	radius=21;
	if(now<a.GetInt("rp_panel_until") && !s.FindKey("rp_approach")) {
		const idVec3 panel=a.GetVector("rp_clear_panel");
		idVec3 aim=panel-lead;aim.z=0;
		const float span=aim.Normalize();
		const idVec3 across(-aim.y,aim.x,0);
		const float depth=(org-lead)*aim;
		if(depth> -18 && depth<span+20 && idMath::Fabs((org-lead)*across)<55.f) {
			if(now<s.GetInt("rp_access_again") && (panel-s.GetVector("rp_faceplate")).LengthSqr()<Square(10.f)) {
				if(!s.FindKey("rp_access_point"))return Normal;
				goal=s.GetVector("rp_access_point");look=-aim;radius=8;return Access;
			}
			s.SetVector("rp_faceplate",panel);s.SetInt("rp_access_again",now+260);
			s.Delete("rp_access_point");
			// A console can be opposite a wall. Move sideways first so
			// nobody has to cross the player's hull to clear the controls.
			for(float along:{depth,Min(depth,38.f),-26.f})for(float width:{78.f,65.f})
			    for(int sideStep:{sign,-sign}) {
				idVec3 pos=lead+aim*along+across*(sideStep*width);
				if(ClearGround(g,org,pos)){s.SetVector("rp_access_point",pos);goal=pos;look=-aim;radius=8;return Access;}
			}
			idVec3 back=lead-aim*93.f;
			if(ClearGround(g,org,back)){s.SetVector("rp_access_point",back);goal=back;look=-aim;radius=8;return Access;}
		}
	}
	if(now<a.GetInt("rp_file_end")) {
		const bool pocket=now<a.GetInt("rp_pocket_end") && axis*a.GetVector("rp_dead_axis")>.56f;
		const int spacing=rear?147:78;
		idVec3 at;
		if(pocket) {
			const idVec3 mouth=a.GetVector("rp_entry_point");
			const float distance=idMath::ClampFloat(0,306,(lead-mouth)*axis);
			const int back=Max(spacing,int(distance)+(rear?82:18));
			if(!WalkSample(g,p,back,at))at=lead-axis*back;
			if((org-lead)*axis< -back-12 || !EyeLine(lead+idVec3(0,0,36),at+idVec3(0,0,36),&p))at=org;
			goal=at;look=rear?-axis:axis;radius=25;return Mouth;
		}
		if(!WalkSample(g,p,spacing,at)) {
			at=lead-axis*spacing;
			if(!EyeLine(lead+idVec3(0,0,39),at+idVec3(0,0,39),&p))return Normal;
		}
		goal=at;look=rear?-axis:axis;return File;
	}
	if(pair && now<a.GetInt("rp_wide_end") && (org-lead)*axis< -27 && (org-lead).LengthSqr()>Square(82.f)) {
		idVec3 to=lead-axis*(role==1?93.f:68.f)+side*(sign*56.f);
		if(ClearGround(g,org,to)){goal=to;look=role==1?-axis:axis;radius=27;return Spread;}
	}
	return Normal;
}

// Only advance onto a checked contiguous part of the player's walk.
// Escalation to an unseen regroup also requires a live navigation route.
static bool TrailDetour(idAI &g,idPlayer &p,idVec3 &goal) {
	const idDict &s=p.spawnArgs;
	const int n=s.GetInt("rp_trail_n");
	const idVec3 org=g.GetPhysics()->GetOrigin();
	idVec3 last=p.GetPhysics()->GetOrigin();
	for(int i=n;i>=Max(1,Max(s.GetInt("rp_trail_base"),n-72));i--) {
		const idVec4 node=Node(s,i);idVec3 to=node.ToVec3();
		if(node.w!=0 || (last-to).LengthSqr()>Square(64.f))break;
		if(!EyeLine(last+idVec3(0,0,36),to+idVec3(0,0,36),&p))break;
		last=to;
		const float d=(to-org).LengthSqr();
		if(d<Square(24.f) || d>Square(158.f) || !ClearGround(g,org,to))continue;
		goal=to;return true;
	}
	return false;
}
static bool OutOfView(idPlayer &p,const idVec3 &at) {
	const idVec3 eye=p.GetEyePosition(),f=p.viewAngles.ToForward();
	const idVec3 side=idAngles(0,p.viewAngles.yaw,0).ToMat3()[1];
	for(float h:{8.f,42.f,69.f})for(float across:{0.f,20.f,-20.f}) {
		const idVec3 to=at+idVec3(0,0,h)+side*across;
		idVec3 d=to-eye;d.Normalize();
		if(f*d>-.18f && EyeLine(eye,to,&p))return false;
	}
	return true;
}
