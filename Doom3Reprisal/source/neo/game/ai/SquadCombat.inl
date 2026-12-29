// Combat decisions are sampled separately from animation. All destinations
// still use EscortMove and the monster physics controller.
static idEntity *Mark(const idDict &s,const char *key) {
	idEntityPtr<idEntity> ref;ref.SetSpawnId(s.GetInt(key));
	idEntity *e=ref.GetEntity();
	return e && e->health>0 && !e->IsHidden()?e:NULL;
}
static bool Ready(idAI *g) {
	return g && g->health>0 && !g->IsHidden() && !g->spawnArgs.FindKey("rp_bleed_until") &&
	       !g->spawnArgs.FindKey("rp_passage") && !g->spawnArgs.GetBool("rp_gap_air");
}
static bool ClearGround(idAI &g,const idVec3 &from,idVec3 &to) {
	trace_t t;
	const idVec3 up(0,0,1);
	if(!gameLocal.clip.TracePoint(t,to+up*14,to-up*20,MASK_SOLID,&g) || t.c.normal.z<.74f)return false;
	to=t.endpos+up*.35f;
	if(idMath::Fabs(from.z-to.z)>12.f)return false;
	idBounds hull=g.GetPhysics()->GetBounds();hull[0].z+=10;
	hull[1].z=Max(hull[1].z,70.f);
	if(gameLocal.clip.TraceBounds(t,from,to,hull,MASK_MONSTERSOLID,&g))return false;
	const int count=1+int((to-from).Length()/32.f);
	for(int i=1;i<count;i++) {
		const idVec3 at=from+(to-from)*(float(i)/count);
		if(!gameLocal.clip.TracePoint(t,at+up*12,at-up*18,MASK_SOLID,&g) || t.c.normal.z<.66f)return false;
	}
	return true;
}
static bool Shields(idAI &g,const idVec3 &at,const idVec3 &eye,float height) {
	trace_t hit;
	const idVec3 start=at+idVec3(0,0,height);
	if(!gameLocal.clip.TracePoint(hit,start,eye,MASK_SOLID,&g) || hit.fraction>.76f)return false;
	idEntity *e=gameLocal.entities[hit.c.entityNum];
	return e && !e->IsType(idDoor::Type) && !e->IsType(idActor::Type) &&
	       !e->IsType(idMover::Type) && (hit.endpos-start).LengthSqr()<Square(117.f);
}
static bool FiringLane(idAI &g,idPlayer &p,idEntity &foe,const idVec3 &spot) {
	trace_t tr;
	const idVec3 from=spot+idVec3(0,0,58),to=foe.GetPhysics()->GetAbsBounds().GetCenter()+idVec3(0,0,6);
	return !PlayerInLane(from,to,p,29.f) && (!gameLocal.clip.TracePoint(tr,from,to,MASK_SHOT_BOUNDINGBOX,&g) || tr.c.entityNum==foe.entityNumber);
}
static bool SeekShelter(idAI &g,idPlayer &p,idEntity &foe,const idVec3 &dir,int side) {
	idDict &s=g.spawnArgs;
	const idVec3 org=g.GetPhysics()->GetOrigin(),lateral(-dir.y,dir.x,0);
	const idVec3 source=foe.IsType(idActor::Type)?static_cast<idActor&>(foe).GetEyePosition():foe.GetPhysics()->GetAbsBounds().GetCenter();
	// A covered position must have a safe firing position next to it.
	// Short furniture also permits a vertical peek from a crouch.
	for(float range:{0.f,53.f,90.f,132.f})for(int a:{0,1,2,3,4,5,6}) {
		if(range==0 && a)break;
		const float angles[]={90,-90,132,-132,50,-50,180};
		idVec3 at=org+idAngles(0,dir.ToYaw()+side*angles[a],0).ToForward()*range;
		if(!Shields(g,at,source,32) || (range>0 && !ClearGround(g,org,at)))continue;
		if((at-foe.GetPhysics()->GetOrigin()).LengthSqr()<Square(103.f))continue;
		const bool high=Shields(g,at,source,58);
		for(int j:{0,1,-1,2,-2}) {
			if(!j && high)continue;
			idVec3 peek=at+lateral*(j*side*36.f);
			if(j && !ClearGround(g,at,peek))continue;
			if(!FiringLane(g,p,foe,peek))continue;
			s.SetVector("rp_hide_here",at);s.SetVector("rp_peek_here",peek);
			s.SetInt("rp_spot_until",gameLocal.time+5850);s.SetInt("rp_screen_enemy",gameLocal.GetSpawnId(&foe));
			s.SetInt("rp_cover_mode",1);s.SetInt("rp_look_out",0);s.SetBool("rp_half_wall",!high);
			s.SetInt("rp_signal",gameLocal.time);s.SetInt("rp_sign_kind",1);
			if(g_debugDamage.GetBool())gameLocal.Printf("Field cover %s at %s peek %s\n",g.GetName(),at.ToString(1),peek.ToString(1));
			return true;
		}
	}
	return false;
}
static bool Sidestep(idAI &g,idEntity &foe,const idVec3 &dir,int side) {
	const idVec3 org=g.GetPhysics()->GetOrigin();
	const float dist=(org-foe.GetPhysics()->GetOrigin()).Length();
	if(dist>247 || dist<6)return false;
	const char *name=foe.GetEntityDefName();
	const bool pink=idStr::FindText(name,"pinky",false)>=0 || idStr::FindText(name,"demon_demon",false)>=0;
	const bool imp=idStr::FindText(name,"demon_imp",false)>=0;
	if(!pink && !imp)return false;
	const idVec3 v=foe.GetPhysics()->GetLinearVelocity();
	const idVec3 facing=foe.GetPhysics()->GetAxis()[0];
	const int rush=pink?foe.spawnArgs.GetInt("reprisal_drive_phase"):0;
	const idVec3 course=foe.spawnArgs.GetVector("reprisal_drive_dir");
	const bool charging=(rush==1 || rush==2) && (course*dir<-.69f || facing*dir<-.84f);
	const bool incoming=charging || v*dir< -86.f || (facing*dir<-.73f && dist<144.f);
	if(!incoming || (imp && foe.GetPhysics()->HasGroundContacts() && idMath::Fabs(v.z)<32.f &&
	   !foe.spawnArgs.FindKey("rp_bank") && !foe.spawnArgs.FindKey("reprisal_perch")))return false;
	const idVec3 across(-dir.y,dir.x,0);
	for(float width:{82.f,58.f})for(int sign:{side,-side}) {
		idVec3 to=org+across*(sign*width)-dir*(width>60?24.f:8.f);
		if(!ClearGround(g,org,to))continue;
		g.spawnArgs.SetVector("rp_dodge_point",to);
		g.spawnArgs.SetInt("rp_dodge_until",gameLocal.time+870);g.spawnArgs.SetInt("rp_dodge_cool",gameLocal.time+1850);
		g.spawnArgs.Delete("rp_spot_until");g.spawnArgs.Delete("rp_flank_until");
		if(g_debugDamage.GetBool())gameLocal.Printf("Field evade charge %s vs %s\n",g.GetName(),name);
		return true;
	}
	return false;
}
static Assignment Fight(idAI &g,idPlayer &p,idEntity *foe,idAI *mate,idVec3 &goal,idVec3 &look,float &radius) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time,role=s.GetInt("rp_escort"),side=role==1?1:-1;
	const idVec3 org=g.GetPhysics()->GetOrigin(),lead=p.GetPhysics()->GetOrigin();
	const float gap=(lead-org).LengthSqr();
	const bool posted=s.GetInt("rp_order")!=0;
	const bool backing=Ready(mate) && !mate->spawnArgs.GetBool("rp_safe") && !Reloading(*mate) &&
	                   (mate->GetPhysics()->GetOrigin()-org).LengthSqr()<Square(465.f);
	if(now<s.GetInt("rp_dodge_until")){goal=s.GetVector("rp_dodge_point");radius=9;return Dodge;}
	const bool partner=mate && mate->health>0 && !mate->IsHidden() && mate->spawnArgs.FindKey("rp_bleed_until");
	const bool playerBusy=(p.weapon.GetEntity() && p.weapon.GetEntity()->ReloadUsesOffhand()) ||
	                      (p.dualWeapon.GetEntity() && p.dualWeapon.GetEntity()->ReloadUsesOffhand());
	if(!foe && now<s.GetInt("rp_spot_until"))foe=Mark(s,"rp_screen_enemy");
	if(foe && !s.GetBool("rp_safe") && (partner || playerBusy)) {
		if(now>=s.GetInt("rp_support_again")) {
			s.SetInt("rp_support_again",now+1650);
			s.SetInt("reprisal_cover_time",Min(s.GetInt("reprisal_cover_time"),now+135));
			s.SetInt("rp_signal",now);s.SetInt("rp_sign_kind",2);
			if(g_debugDamage.GetBool())gameLocal.Printf("Field covering %s %s\n",g.GetName(),partner?"casualty":"reload");
		}
		s.SetInt("rp_protect",now+405);
	}
	if(foe) {
		const idVec3 enemy=foe->GetPhysics()->GetOrigin();
		idVec3 dir=enemy-org;dir.z=0;
		const float dist=dir.Normalize();if(dist<.1f)return Normal;
		look=dir;
		if(now>=s.GetInt("rp_dodge_cool") && now>=s.GetInt("rp_charge_scan") && !s.FindKey("rp_passage")) {
			s.SetInt("rp_charge_scan",now+90);
			if(Sidestep(g,*foe,dir,side)){goal=s.GetVector("rp_dodge_point");radius=8;return Dodge;}
		}
		if(posted || gap>Square(395.f))return Normal;
		const bool wounded=g.health<=31;
		if(wounded && dist<195.f && now>=s.GetInt("rp_retreat_at")) {
			s.SetInt("rp_retreat_at",now+1450);
			for(int angle:{0,38,-38,72,-72}) {
				idVec3 retreat=org-idAngles(0,dir.ToYaw()+side*angle,0).ToForward()*95;
				if(!ClearGround(g,org,retreat))continue;
				s.SetVector("rp_back_to",retreat);s.SetInt("rp_retreat_until",now+1180);s.Delete("rp_spot_until");
				if(g_debugDamage.GetBool())gameLocal.Printf("Field fallback %s\n",g.GetName());
				break;
			}
		}
		if(now<s.GetInt("rp_retreat_until")){goal=s.GetVector("rp_back_to");radius=10;return Withdraw;}
		if(partner || playerBusy || now<s.GetInt("rp_cover_mate")) {
			if(now<s.GetInt("rp_spot_until"))goal=s.GetVector("rp_peek_here");
			if(!s.GetBool("rp_safe") && FiringLane(g,p,*foe,goal))return Cover;
			return Normal;
		}
		if(dist<106.f)return Normal;
		const bool underFire=now<s.GetInt("rp_pressure") || Reloading(g);
		const bool mobile=backing && !wounded && !underFire && !s.GetBool("rp_safe") &&
		                  now>=mate->spawnArgs.GetInt("rp_flank_until") && !mate->spawnArgs.GetInt("rp_order");
		if(mobile && now<s.GetInt("rp_flank_until") && Mark(s,"rp_flank_enemy")==foe) {
			goal=s.GetVector("rp_flank");radius=13;return Flank;
		}
		if(mobile && dist>155 && dist<495 && now>=s.GetInt("rp_flank_next") &&
		   mate->spawnArgs.GetInt("reprisal_escort_target")==gameLocal.GetSpawnId(foe) &&
		   FiringLane(*mate,p,*foe,mate->GetPhysics()->GetOrigin())) {
			s.SetInt("rp_flank_next",now+6600);
			const idVec3 lateral(-dir.y,dir.x,0);
			for(float width:{118.f,87.f,68.f})for(int j:{side,-side}) {
				idVec3 at=org+lateral*(j*width)+dir*Min(width*.72f,(dist-103)*.54f);
				if((at-mate->GetPhysics()->GetOrigin()).LengthSqr()<Square(65.f))continue;
				if(!ClearGround(g,org,at) || !FiringLane(g,p,*foe,at))continue;
				s.SetInt("rp_flank_until",now+2080);s.SetInt("rp_flank_enemy",gameLocal.GetSpawnId(foe));
				s.SetVector("rp_flank",at);s.Delete("rp_spot_until");
				s.SetInt("rp_signal",now);s.SetInt("rp_sign_kind",j>0?1:2);
				mate->spawnArgs.SetInt("rp_cover_mate",now+2130);
				mate->spawnArgs.SetInt("rp_cover_target",gameLocal.GetSpawnId(foe));
				goal=at;radius=13;
				if(g_debugDamage.GetBool())gameLocal.Printf("Field flank %s covered by %s\n",g.GetName(),mate->GetName());
				return Flank;
			}
		}
		if(Mark(s,"rp_screen_enemy")!=foe && s.FindKey("rp_spot_until"))s.Delete("rp_spot_until");
		if(now>=s.GetInt("rp_spot_until") && now>=s.GetInt("rp_shelter_next")) {
			s.SetInt("rp_shelter_next",now+(underFire?870:1850)+role*73);
			SeekShelter(g,p,*foe,dir,side);
		}
		if(now<s.GetInt("rp_spot_until")) {
			const idVec3 where=s.GetVector("rp_hide_here"),peek=s.GetVector("rp_peek_here");
			bool out=s.GetInt("rp_cover_mode")==2;
			const bool arrived=(org-(out?peek:where)).LengthSqr()<Square(16.f);
			if(arrived && !s.GetInt("rp_look_out"))s.SetInt("rp_look_out",now+(out?1290:648));
			if((out && (Reloading(g) || now<s.GetInt("rp_pinned"))) ||
			   (arrived && now>=s.GetInt("rp_look_out") && (out || (!Reloading(g) && now>=s.GetInt("rp_pinned"))))) {
				out=!out;s.SetInt("rp_cover_mode",out?2:1);s.SetInt("rp_look_out",0);
			}
			goal=out?peek:where;radius=12;
			if(!out && (org-where).LengthSqr()<Square(18.f))s.SetInt("rp_tuck",now+145);
			return out?Peek:HideSpot;
		}
	}
	if(!posted && partner && gap<Square(380.f) && !foe && !s.GetBool("rp_safe")) {
		idVec3 at=mate->GetPhysics()->GetOrigin(),from=org-at;from.z=0;
		if(from.Normalize()>369.f)return Normal;
		if((org-at).LengthSqr()>Square(99.f))goal=at+from*72;
		look=idAngles(0,p.viewAngles.yaw+180.f+38.f*idMath::Sin(now*.0018f),0).ToForward();radius=18;
		return RescueWatch;
	}
	return Normal;
}
