// The ladder in Mars City's ventilation shaft has rails on three sides.
// The top rung is already a ground contact, six units above the walkway.
// AAS cannot turn toward the duct until the shoulders pass both posts.
bool idAI::ClearAirlockLadder(idPlayer &player) {
	using namespace Escort;
	idDict &s=spawnArgs;
	const idVec3 org=physicsObj.GetOrigin();
	const int side=s.GetInt("rp_airlock_exit");
	if(!side && (org.x< -654 || org.x> -626 || org.y< -1847 || org.y> -1776 || org.z<303 || org.z>317))return false;
	const idVec3 lead=player.GetPhysics()->GetOrigin();
	const int now=gameLocal.time;
	const auto release=[&]() {
		if(!EscortShape(false,false))return false;
		walkIK.EnableAll();
		s.Delete("rp_airlock_exit");
		s.Delete("rp_path_at");s.Delete("rp_nav_kind");s.Delete("rp_next_step");
		s.Delete("rp_steer_until");s.Delete("rp_approach");
		s.SetInt("rp_clear_exit",now+1450);
		if(g_debugDamage.GetBool())gameLocal.Printf("Escort off airlock ladder %s at %s\n",GetName(),org.ToString(1));
		return true;
	};
	const char *map=gameLocal.GetMapName();
	if((idStr::Icmp(map,"maps/game/mars_city2.map") && idStr::Icmp(map,"maps/game/mars_city2")) ||
	   !gameLocal.FindEntity("airlock_ladder") || s.GetInt("rp_order") || s.GetBool("rp_gap_air") ||
	   player.health<=0 || player.spectating || player.noclip || gameLocal.inCinematic ||
	   org.z<299 || org.z>318 || org.y< -1851 || org.y> -1720 || idMath::Fabs(org.x+640)>106 ||
	   (lead.z<296 && lead.y> -1930 && lead.y< -1780 && idMath::Fabs(lead.x+640)<54)) {
		if(side)release();
		return false;
	}
	if(!side) {
		if(!physicsObj.HasGroundContacts() || s.GetBool("rp_descend") ||
		   (s.GetBool("rp_on_ladder") && org.y< -1822))return false;
		if(!EscortShape(true,false))return false;
		// If the player reached a duct in the meantime, keep its approach.
		// A cursor still on the rungs must not pull us back into the hole.
		if(s.FindKey("rp_passage")) {
			const idDict &trail=player.spawnArgs;
			const int last=s.GetInt("rp_last_special"),n=trail.GetInt("rp_trail_n");
			const idVec4 dest=Node(trail,last);
			if(last<=n && last>n-MAX_STEPS && Low(dest.w) && !Rung(dest.w) && dest.y< -1930) {
				s.SetInt("rp_passage",Max(s.GetInt("rp_passage"),last-4));
				s.Delete("rp_queue_exit");s.Delete("rp_ladder_step");s.Delete("rp_on_ladder");
			} else {
				if(!EscortShape(false,false))return false;
				StopRoute(s);
				if(!EscortShape(true,false))return false;
			}
		}
		s.SetInt("rp_airlock_exit",lead.x> -603?1:-1);
		s.Delete("rp_next_step");s.Delete("rp_approach");s.Delete("rp_path_at");
		walkIK.DisableAll();
		if(g_debugDamage.GetBool())gameLocal.Printf("Escort clearing airlock ladder %s at %s\n",GetName(),org.ToString(1));
	}
	const int flank=s.GetInt("rp_airlock_exit");
	const bool clear=org.y>=-1763;
	const idVec3 goal(clear?-640.f+flank*80.f:-640.f,-1757.f,org.z);
	idVec3 dir=goal-org;
	const float dist=dir.Normalize();
	const idVec3 diff=lead-org;
	const bool nearPlayer=idMath::Fabs(diff.z)<74 && diff.ToVec2().LengthSqr()<Square(44.f) && diff*dir>0;
	if(clear && (dist<5.f || (nearPlayer && (org.x+640)*flank>46.f)) && release())return false;
	const float yaw=viewAxis[0].ToYaw();
	const float turn=idMath::AngleNormalize180(dir.ToYaw()-yaw),limit=gameLocal.msec*.44f;
	Event_SetAngles(idAngles(0,yaw+idMath::ClampFloat(-limit,limit,turn),0));
	bool walk=!nearPlayer && idMath::Fabs(turn)<46.f;
	idAI *mate=Companion(3-s.GetInt("rp_escort"));
	if(walk && Ready(mate)) {
		const idVec3 separation=mate->GetPhysics()->GetOrigin()-org;
		if(separation*dir>0 && separation.LengthSqr()<Square(44.f)) {
			walk=false;
			if(!mate->spawnArgs.FindKey("rp_airlock_exit") && !mate->spawnArgs.GetInt("rp_order") &&
			   !mate->spawnArgs.FindKey("rp_passage") && now>=mate->spawnArgs.GetInt("rp_yield_at")) {
				mate->spawnArgs.SetVector("rp_yield_from",org);
				mate->spawnArgs.SetInt("rp_yield_until",now+780);
				mate->spawnArgs.SetInt("rp_yield_at",now+850);
			}
		}
	}
	physicsObj.UseFlyMove(false);
	physicsObj.ForceDeltaMove(false);
	physicsObj.SetDelta(walk?dir*Min(dist,gameLocal.msec*.105f):vec3_origin);
	MarinePose(*this,walk?"rp_walk":"rp_stand",.9f,NULL,false,s.GetInt("rp_escort")==1);
	RunPhysics();
	return true;
}

