	// Intercept only a genuine crossing. This also repairs a saved approach
	// to an unreachable stair sample on the far side of the C51 doorway.
	const int route=MaintenanceRoute(*this,player);
	if(route!=s.GetInt("rp_vault_lane")) {
		s.Delete("rp_vault_dest");s.Delete("rp_vault_speed");s.Delete("rp_vault_fire");s.Delete("rp_vault_plan_at");s.Delete("rp_vault_check");
		s.Delete("rp_vault_lane");s.Delete("rp_vault_ready");s.Delete("rp_vault_way");
		if(route) {
			if(!physicsObj.OnGround() || !player.GetPhysics()->HasGroundContacts())return false;
			if(s.FindKey("rp_passage")) {
				if(!EscortShape(false,false))return false;
				s.Delete("rp_vault_shape");
			}
			StopRoute(s);walkIK.EnableAll();
			s.SetInt("rp_vault_lane",route);
			s.Delete("rp_gap_takeoff");s.Delete("rp_gap_check");s.Delete("rp_gap");
			s.Delete("rp_walk_sample");s.Delete("rp_steer_until");
			if(g_debugDamage.GetBool())gameLocal.Printf("Escort vault route %s %d at %s\n",GetName(),route,org.ToString(1));
		}
	}
	if(!route && s.FindKey("rp_vault_shape") && EscortShape(false,false))s.Delete("rp_vault_shape");
	if(s.GetInt("rp_order"))return false;
	if(route) {
		// Use the same round player-sized hull as the ladder and stair
		// controller on the gantry. Never mix it with a stale trail cursor.
		if(s.FindKey("rp_passage")) {
			if(!EscortShape(false,false))return false;
			s.Delete("rp_vault_shape");
			StopRoute(s);walkIK.EnableAll();
		}
		if((abs(route)==3 || abs(route)==5) && !s.FindKey("rp_vault_shape") && EscortShape(true,false))s.SetBool("rp_vault_shape",true);
		VaultPlan plan;plan.route=route;
		MaintenancePlan(*this,player,plan);
		if(plan.retry) {
			s.SetInt("rp_vault_retry",now+640);s.Delete("rp_vault_fire");
			if(s.FindKey("rp_vault_shape") && EscortShape(false,false))s.Delete("rp_vault_shape");
			return false;
		}
		idVec3 move=plan.goal-org;
		move.z=0;
		const float distance=move.Normalize();
		bool jump=plan.vault && physicsObj.OnGround() && now>=s.GetInt("rp_vault_check");
		const int release=s.GetInt("rp_vault_fire");
		if(jump && (!release || now>=release)) {
			idVec3 dest,v;
			if(!ShelfArc(*this,org,route,dest,v)) {
				if(g_debugDamage.GetBool())gameLocal.Printf("Escort vault waiting %s at %s\n",GetName(),org.ToString(1));
				s.SetInt("rp_vault_check",now+257);s.Delete("rp_vault_plan_at");
				jump=false;
			} else {
				s.SetVector("rp_vault_dest",dest);s.SetVector("rp_vault_speed",v);
			}
		}
		const idVec3 face=jump?s.GetVector("rp_vault_dest")-org:move;
		const float yaw=viewAxis[0].ToYaw(),limit=gameLocal.msec*.46f;
		const float turn=face.ToVec2().LengthSqr()<.01f?0.f:idMath::AngleNormalize180(face.ToYaw()-yaw);
		Event_SetAngles(idAngles(0,yaw+idMath::ClampFloat(-limit,limit,turn),0));
		const idVec3 lead=player.GetPhysics()->GetOrigin()-org;
		const bool advance=!plan.vault && distance>plan.stop && idMath::Fabs(turn)<40.f &&
		    !(lead*move>0 && lead.ToVec2().LengthSqr()<Square(abs(route)==4?37.f:48.f));
		physicsObj.UseFlyMove(false);physicsObj.ForceDeltaMove(false);
		const float speed=distance>113.f?163.f:(health<=31?82.f:113.f);
		physicsObj.SetDelta(advance?move*Min(distance,gameLocal.msec*.001f*speed):vec3_origin);
		if(jump && idMath::Fabs(turn)<9) {
			if(!release)s.SetInt("rp_vault_fire",now+100);
			else if(now>=release) {
				s.Delete("rp_vault_fire");s.SetInt("rp_gap",route);s.SetBool("rp_gap_air",true);
				s.Delete("rp_vault_plan_at");walkIK.DisableAll();
				physicsObj.SetLinearVelocity(s.GetVector("rp_vault_speed"));
				if(g_debugDamage.GetBool())gameLocal.Printf("Escort jump launch %s route%d at %s to %s\n",
					GetName(),route,org.ToString(1),s.GetVector("rp_vault_dest").ToString(1));
			}
		} else s.Delete("rp_vault_fire");
		const bool jumping=s.FindKey("rp_vault_fire") || s.GetBool("rp_gap_air");
		MarinePose(*this,jumping?"rp_jump":!advance?"rp_stand":speed>140?"rp_run":"rp_walk",
			jumping?1.62f:speed>140?.84f:.88f,NULL,false,pistol);
		RunPhysics();
		return true;
	}
