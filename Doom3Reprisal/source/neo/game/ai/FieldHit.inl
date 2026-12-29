// Called after armour and campaign scaling, before normal fatal-hit handling.
namespace FieldHit {
static bool Resolve(idActor &g,idEntity &attacker,const char *name,const idDict &def,
                    const idVec3 &dir,int location,int damage) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time;
	auto has=[&](const char *word){return idStr::FindText(name,word,false)>=0;};
	if(damage<=0 || s.GetInt("reprisal_test_desk") || !g.IsType(idAI::Type))return false;
	const int gap=now-s.GetInt("rp_wound_at","-3000");
	s.SetInt("rp_wound_at",now);
	s.SetInt("rp_pressure",now+1450);
	if(gap<980 || damage>=17)s.SetInt("rp_pinned",now+1250);
	idAnimator *rig=g.GetAnimator();
	const bool located=rig && location>=0 && location<rig->NumJoints();
	const char *joint=located?rig->GetJointName((jointHandle_t)location):"Chest";
	auto part=[&](const char *word){return idStr::FindText(joint,word,false)>=0;};
	const int zone=part("leg") || part("ankle") || part("knee")?1:part("arm") || part("shldr") || part("hand")?2:
		part("head") || part("neck")?3:0;
	const int side=located && (joint[0]=='L' || joint[0]=='R')?(joint[0]=='L'?1:-1):(dir*g.viewAxis[1]>0?-1:1);
	s.SetInt("rp_wound_zone",zone);s.SetInt("rp_wound_side",side);
	if(zone==1)s.SetInt("rp_bad_leg",side);
	s.SetFloat("rp_hit_force",idMath::ClampFloat(.4f,1.f,damage/23.f));
	if(g_bloodEffects.GetBool() && g_decals.GetBool() && !has("burn") && gap>150 && rig) {
		idVec3 at;idMat3 axis;
		const jointHandle_t j=rig->GetJointHandle(zone==3?"Chest":joint);
		if(j>=0 && g.GetJointWorldTransform(j,now,at,axis)){
			idVec3 normal=dir;
			if(normal.Normalize()<.1f)normal=-g.viewAxis[0];
			g.ProjectOverlay(at,normal,zone==0?13.f:8.f,"models/reprisal/trace/drying");
			s.SetBool("rp_bloodied",true);
		}
	}
	const bool critical=damage>=g.health;
	const bool instant=damage>=g.health+62 || (has("rocket") && !has("splash")) || has("telefrag") ||
		has("crush") || has("gib") || has("stomp") || has("triggerhurt") || has("suicide") ||
		def.GetBool("remakeDecapitateOnKill") || (attacker.IsType(idAI::Type) && damage>=44 &&
			(has("melee") || has("bite") || has("slash")));
	if(!critical || instant || s.GetBool("rp_gap_air") || s.GetBool("rp_on_ladder"))return false;
	if(s.FindKey("rp_bleed_until")) {
		// Pressure shortens the rescue window. A direct, overwhelming
		// hit still goes through the game's normal death pipeline.
		s.SetInt("rp_bleed_until",s.GetInt("rp_bleed_until")-Min(4500,damage*105));
		return true;
	}
	g.health=1;
	s.SetInt("rp_bleed_until",now+20000);s.SetInt("rp_help_call",now);
	s.Delete("rp_mag_due");s.Delete("rp_cover_mate");s.Delete("rp_kneel");s.Delete("rp_order");
	s.Delete("rp_reply_face");s.Delete("rp_breach_end");s.Delete("rp_react_time");
	s.Delete("reprisal_escort_target");s.Delete("rp_spot_until");s.Delete("rp_take_seat");
	s.Delete("rp_nav_kind");s.Delete("rp_next_step");s.Delete("rp_path_at");
	if(g_debugDamage.GetBool())gameLocal.Printf("Field down %s until %d\n",g.GetName(),now+20000);
	return true;
}
}
