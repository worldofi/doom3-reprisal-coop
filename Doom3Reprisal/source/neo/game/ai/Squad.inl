// Campaign escort decisions. Route movement and collision still run through
// EscortMove, including the low-ceiling, ladder and lift controllers.
namespace Escort {
static idAI *Companion(int role);
#include "SquadGear.inl"
static int Capacity(int role) { return role==1?12:60; }
static bool Reloading(const idAI &g) { return gameLocal.time<g.spawnArgs.GetInt("rp_mag_due"); }
static void Reload(idAI &g,idPlayer &p) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time,role=s.GetInt("rp_escort");
	if(s.FindKey("rp_mag_due")) {
		if(s.FindKey("rp_mag_release") && now>=s.GetInt("rp_mag_release"))EmptyMag(g);
		if(Reloading(g))return;
		s.SetInt("rp_mag",Capacity(role));s.Delete("rp_mag_due");
		if(g_debugDamage.GetBool())gameLocal.Printf("Escort loaded %s %d\n",g.GetName(),Capacity(role));
	}
	if(s.GetInt("rp_mag",role==1?"12":"60")>0)return;
	idAI *mate=Companion(3-role);
	if(mate && mate->health>0 && !mate->IsHidden() && Reloading(*mate))return;
	idAnimator &rig=*g.GetAnimator();
	const int anim=rig.GetAnim("rp_reload");
	int duration=role==1?1320:1680;
	if(anim) {
		rig.PlayAnim(ANIMCHANNEL_TORSO,anim,now,90);
		rig.CurrentAnim(ANIMCHANNEL_TORSO)->AllowFrameCommands(false);
		duration=Max(650,rig.GetAnim(anim)->Length());
	}
	s.SetInt("rp_mag_due",now+duration);
	if(!s.GetInt("reprisal_test_desk"))s.SetInt("rp_mag_release",now+duration*34/100);
	s.SetInt("reprisal_cover_time",now+duration+100);
	s.SetInt("reprisal_burst_index",0);
	g.StartSoundShader(declManager->FindSound(role==1?"player_pistol_reload":"player_machinegun_reload"),SND_CHANNEL_WEAPON,0,false,NULL);
	if(mate && mate->health>0 && !mate->IsHidden() && !mate->spawnArgs.FindKey("rp_bleed_until") && !mate->spawnArgs.GetBool("rp_safe") &&
	   (mate->GetPhysics()->GetOrigin()-g.GetPhysics()->GetOrigin()).LengthSqr()<Square(485.f)) {
		idDict &m=mate->spawnArgs;
		m.SetInt("rp_cover_mate",now+duration);
		m.SetInt("rp_cover_target",s.GetInt("reprisal_escort_target"));
		m.SetInt("reprisal_look",now);
		m.SetInt("reprisal_cover_time",Min(m.GetInt("reprisal_cover_time"),now+175));
		if(!StoryVoice(p,now) && now>=p.spawnArgs.GetInt("rp_voice_after"))Speak(g,p,"voc_cover_me");
	}
	if(g_debugDamage.GetBool())gameLocal.Printf("Escort reload %s %d ms\n",g.GetName(),duration);
}

static void LampOff(idAI &g) {
	if(g.IsHidden() || gameLocal.inCinematic || g.health<=0)GearOff(g);
	if(!g.spawnArgs.FindKey("rp_beam"))return;
	idEntityPtr<idEntity> ref;
	ref.SetSpawnId(g.spawnArgs.GetInt("rp_beam"));
	idEntity *e=ref.GetEntity();
	if(e && e->IsType(idLight::Type) && e->spawnArgs.GetBool("rp_search")) {
		static_cast<idLight*>(e)->Off();e->PostEventMS(&EV_Remove,0);
	}
	g.spawnArgs.Delete("rp_beam");
}
static bool Dark(idAI &g) {
	const idVec3 eye=g.GetEyePosition();
	float total=0;
	int traces=0;
	for(idEntity *e=gameLocal.spawnedEntities.Next();e;e=e->spawnNode.Next()) {
		if(!e->IsType(idLight::Type) || e->IsHidden() || e->spawnArgs.GetBool("rp_search"))continue;
		const renderLight_t &l=static_cast<idLight*>(e)->GetRenderLight();
		if(!l.pointLight || (l.shader && (l.shader->IsFogLight() || l.shader->IsBlendLight())))continue;
		const idVec3 d=(eye-l.origin)*l.axis.Transpose();
		const float r=Square(d.x/Max(1.f,l.lightRadius.x))+Square(d.y/Max(1.f,l.lightRadius.y))+Square(d.z/Max(1.f,l.lightRadius.z));
		if(r>=1.f)continue;
		const float lux=(1.f-r)*(.3f*l.shaderParms[0]+.59f*l.shaderParms[1]+.11f*l.shaderParms[2]);
		if(lux<.025f)continue;
		trace_t check;
		if(!gameLocal.clip.TracePoint(check,eye,l.origin,MASK_SOLID,&g))total+=lux;
		if(total>.48f || ++traces==12)break;
	}
	return total<(g.spawnArgs.FindKey("rp_beam")?.42f:.25f);
}
static void Lamp(idAI &g,idPlayer &p) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time;
	if(g.IsHidden() || p.health<=0 || gameLocal.inCinematic || s.FindKey("rp_stage_wait") || s.FindKey("rp_bleed_until") ||
	   (g.GetPhysics()->GetOrigin()-p.GetPhysics()->GetOrigin()).LengthSqr()>Square(780.f)) {
		LampOff(g);return;
	}
	if(s.GetInt("rp_escort")!=2 && s.FindKey("rp_beam"))LampOff(g);
	if(now<s.GetInt("rp_beam_at"))return;
	s.SetInt("rp_beam_at",now+32);
	if(now>=s.GetInt("rp_lux_at")) {
		s.SetInt("rp_lux_at",now+(s.GetInt("rp_escort")==1?564:621));
		const bool dark=Dark(g);
		if(dark && s.FindKey("rp_dim") && !s.GetBool("rp_dim") && now>s.GetInt("rp_dark_after")) {
			s.SetInt("rp_dark_start",now);s.SetInt("rp_dark_after",now+5700);
		}
		s.SetBool("rp_dim",dark);
	}
	if(s.GetInt("rp_escort")!=2 || !s.GetBool("rp_dim")) {LampOff(g);return;}
	idEntityPtr<idEntity> ref;ref.SetSpawnId(s.GetInt("rp_beam"));
	idEntity *e=ref.GetEntity();
	const idVec3 pos=g.GetEyePosition()+g.viewAxis[1]*6.f+g.viewAxis[0]*5.f-idVec3(0,0,4);
	if(!e && gameLocal.num_entities<ENTITYNUM_MAX_NORMAL-40) {
		idDict a;
		a.SetVector("origin",pos);a.SetBool("rp_search",true);a.SetBool("noshadows",true);
		a.Set("texture","lights/flashlight5");a.Set("_color","0.53 0.61 0.70");
		a.Set("light_target","480 0 0");a.Set("light_right","0 -157 0");a.Set("light_up","0 0 157");
		a.Set("light_start","5 0 0");a.Set("light_end","480 0 0");
		e=gameLocal.SpawnEntityType(idLight::Type,&a);
		if(e)s.SetInt("rp_beam",gameLocal.GetSpawnId(e));
	}
	// GearFrame places the beam after locomotion on the animated helmet.
}

static void Fallen(idAI &g) {
	LampOff(g);GearOff(g);
	idDict &s=g.spawnArgs;
	s.Delete("rp_bleed_until");s.Delete("rp_down_start");
	if(!s.GetInt("reprisal_test_desk")) {
		// Restore the standard drop right before ragdoll activation. This
		// handles old saves without adding a duplicate pickup on save/load.
		const bool rifle=s.GetInt("rp_escort")==2;
		s.Set("def_dropDeathItem9",rifle?"moveable_item_machinegun":"moveable_item_pistol");
		s.Set("dropDeathItem9Joint",rifle?"machinegun":"pistol");
	}
	idAI *mate=Companion(3-g.spawnArgs.GetInt("rp_escort"));
	idPlayer *p=gameLocal.GetLocalPlayer();
	if(!p || !mate || mate->health<=0 || mate->IsHidden() || mate->spawnArgs.FindKey("rp_bleed_until") || g.spawnArgs.GetInt("reprisal_test_desk"))return;
	const idVec3 spot=g.GetPhysics()->GetOrigin();
	if((spot-mate->GetPhysics()->GetOrigin()).LengthSqr()>Square(556.f))return;
	if(!StoryVoice(*p,gameLocal.time))Speak(*mate,*p,"enpro_man_down");
	mate->spawnArgs.Delete("rp_checked");mate->spawnArgs.Delete("rp_kneel");
	mate->spawnArgs.SetVector("rp_fallen",spot);
	mate->spawnArgs.SetInt("rp_check_until",gameLocal.time+6900);
	mate->spawnArgs.Delete("rp_cover_mate");
}

static void Danger(idAI &g) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time;
	if(now<s.GetInt("rp_frag_check"))return;
	s.SetInt("rp_frag_check",now+112);
	const idVec3 org=g.GetPhysics()->GetOrigin();
	float nearest=Square(248.f);
	idVec3 threat;
	bool found=false;
	for(idEntity *e=gameLocal.activeEntities.Next();e;e=e->activeNode.Next()) {
		if(!e->IsType(idProjectile::Type) || e->IsHidden())continue;
		idProjectile &q=*static_cast<idProjectile*>(e);
		if(!q.IsLiveGrenade()) {
			idEntity *owner=q.GetOwner();
			if(!owner || !owner->IsType(idAI::Type) || owner==&g || owner->spawnArgs.GetBool("reprisal_ally"))continue;
			const idVec3 rel=g.GetEyePosition()-e->GetPhysics()->GetOrigin(),vel=e->GetPhysics()->GetLinearVelocity();
			const float d=vel*rel;
			if(d>0 && d<vel.LengthSqr()*.34f && (rel-vel*(d/Max(1.f,vel.LengthSqr()))).LengthSqr()<Square(58.f)) {
				if(s.GetInt("rp_incoming")>now-960)s.SetInt("rp_pinned",now+1050);
				s.SetInt("rp_incoming",now);s.SetInt("rp_pressure",now+1570);
			}
			continue;
		}
		const idPhysics &body=*e->GetPhysics();
		const idVec3 at=body.GetOrigin(),v=body.GetLinearVelocity();
		const idVec3 rel=org+idVec3(0,0,20)-at;
		if(rel.LengthSqr()>Square(600.f))continue;
		const float ahead=idMath::ClampFloat(0,.27f,(v*rel)/Max(1.f,v.LengthSqr()));
		const idVec3 impact=at+v*ahead;
		const float d=(impact-org).LengthSqr();
		if(d>=nearest)continue;
		trace_t tr;
		if(gameLocal.clip.TracePoint(tr,g.GetEyePosition(),at,MASK_SOLID,&g))continue;
		found=true;nearest=d;threat=impact;
	}
	if(found) {
		s.SetVector("rp_frag_at",threat);s.SetInt("rp_evade",now+390);
	}
}

// The door controller still decides whether the door can open. Sample
// ordinary automatic leaves from the player's approach, not key panels.
static void DoorTeam(idAI &g,idPlayer &p) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time;
	if(now<s.GetInt("rp_door_probe") || now<s.GetInt("rp_breach_end"))return;
	s.SetInt("rp_door_probe",now+147);
	const idVec3 from=p.GetEyePosition(),dir=idAngles(0,p.viewAngles.yaw,0).ToForward();
	trace_t tr;
	if(!gameLocal.clip.TracePoint(tr,from,from+dir*152,MASK_SOLID,&p) || tr.c.entityNum>=ENTITYNUM_WORLD)return;
	idEntity *e=gameLocal.entities[tr.c.entityNum];
	if(!AutoDoor(e) || static_cast<idDoor*>(e)->IsOpen() || idMath::Fabs(tr.c.normal.z)>.22f || dir*tr.c.normal>-.72f)return;
	const int door=gameLocal.GetSpawnId(e);
	if(s.GetInt("rp_door_id")==door && now<s.GetInt("rp_door_reset"))return;
	idVec3 axis=-tr.c.normal;axis.z=0;axis.Normalize();
	idVec3 at=tr.endpos;at.z=p.GetPhysics()->GetOrigin().z;
	s.SetInt("rp_signal",now);s.SetInt("rp_sign_kind",s.GetInt("rp_escort"));
	s.SetInt("rp_door_id",door);s.SetVector("rp_gate",at);
	s.SetVector("rp_entry",axis);s.SetInt("rp_breach_end",now+2450);
	s.SetInt("rp_door_reset",now+5400);s.Delete("rp_opened");
}

enum Assignment { Normal, Evade, Wait, Hold, GuardShield, CheckBody, Stack, Sweep, Cover, Dodge, Withdraw, Flank, HideSpot, Peek,
    RescueWatch, File, Spread, Mouth, Access, Breadcrumb, Examine, RestSeat, LeanWall };
#include "SquadCombat.inl"
#include "SquadRoutes.inl"
#include "SquadLife.inl"
static Assignment Duty(idAI &g,idPlayer &p,idEntity *foe,idVec3 &goal,idVec3 &look,float &radius) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time,role=s.GetInt("rp_escort");
	const idVec3 org=g.GetPhysics()->GetOrigin(),lead=p.GetPhysics()->GetOrigin();
	const idVec3 forward=idAngles(0,p.viewAngles.yaw,0).ToForward();
	goal=org;look=forward;radius=14;
	if(s.FindKey("rp_kneel") && (foe || s.GetInt("rp_order") || now>=s.GetInt("rp_check_until"))) {
		s.Delete("rp_kneel");s.SetBool("rp_checked",true);
	}
	if(s.GetInt("reprisal_test_desk") || s.FindKey("rp_approach") || now<s.GetInt("rp_yield_until") || gameLocal.inCinematic)return Normal;
	Danger(g);
	if(now<s.GetInt("rp_evade")) {
		if(s.FindKey("rp_kneel"))s.Delete("rp_kneel");
		const idVec3 bomb=s.GetVector("rp_frag_at");
		idVec3 away=org-bomb;away.z=0;
		const float gap=away.Normalize();
		if(gap<1)away=g.viewAxis[0];
		// Keep the escape destination stable between grenade samples.
		// At a dead end, take a shorter safe step. Never walk back to a
		// post while the grenade is still live.
		if(gap>=211.f){look=-away;return Evade;}
		if(now>=s.GetInt("rp_flee_next")) {
			const int side=role==1?1:-1;
			float distance=0;
			for(int angle:{0,45,-45,72,-72,90,-90}) {
				const idVec3 d=idAngles(0,away.ToYaw()+angle*side,0).ToForward();
				if(!StrideClear(g,org,d,30))continue;
				const float length=StrideClear(g,org,d,64)?64.f:30.f;
				if(length>distance){goal=org+d*length;distance=length;}
				if(distance==64.f)break;
			}
			s.SetVector("rp_flee_goal",goal);s.SetInt("rp_flee_next",now+128);
		} else goal=s.GetVector("rp_flee_goal");
		look=goal-org;radius=6;
		return Evade;
	}
	idAI *mate=Companion(3-role);
	const Assignment battle=Fight(g,p,foe,mate,goal,look,radius);
	if(battle!=Normal)return battle;
	const int order=s.GetInt("rp_order");
	if(order) {
		goal=s.GetVector("rp_post");look=s.GetVector("rp_sector");
		if(order==1) {
			radius=24;
			if(s.FindKey("rp_wall_side") && now-s.GetInt("rp_wall_since")<4980)look=s.GetVector("rp_lean_axis");
			else look=idAngles(0,s.GetVector("rp_sector").ToYaw()+34*idMath::Sin(now*.001f),0).ToForward();
			return Wait;
		}
		radius=17;return Hold;
	}
	if(!foe && now>=s.GetInt("rp_check_until") && !p.GuardingWithShield()) {
		const Assignment activity=Leisure(g,mate,p,goal,look,radius);
		if(activity!=Normal)return activity;
	}
	if(now<s.GetInt("rp_check_until") && !foe && !s.FindKey("rp_checked")) {
		const idVec3 at=s.GetVector("rp_fallen");
		look=at-org;look.z=0;
		const float len=look.Normalize();
		if(len<61.f && idMath::Fabs(at.z-org.z)<38.f) {
			if(!s.FindKey("rp_kneel"))s.SetInt("rp_kneel",now+1240);
			if(now>=s.GetInt("rp_kneel")) {s.Delete("rp_kneel");s.SetBool("rp_checked",true);}
			else return CheckBody;
		} else if(len<375.f && (lead-org).LengthSqr()<Square(320.f)) {
			goal=at-look*43;radius=12;return CheckBody;
		}
	}
	if((lead-org).LengthSqr()<Square(49.f))return Normal;
	if(now<s.GetInt("rp_cover_mate") && !s.GetBool("rp_safe") && (lead-org).LengthSqr()<Square(200.f))return Cover;
	if(p.GuardingWithShield() && (lead-org).LengthSqr()<Square(245.f) && idMath::Fabs(lead.z-org.z)<35.f &&
	   (!foe || (foe->GetPhysics()->GetOrigin()-lead)*forward>0)) {
		const idVec3 side(-forward.y,forward.x,0);
		const bool back=role==1 && p.spawnArgs.GetInt("rp_squad")==3;
		goal=lead-forward*(back?108.f:64.f)+side*(back?10.f:-9.f);
		radius=18;return GuardShield;
	}
	if(foe || idMath::Fabs(lead.z-org.z)>25.f)return Normal;
	if((lead-org).LengthSqr()<Square(212.f))DoorTeam(g,p);
	if(now>=s.GetInt("rp_breach_end"))return Formation(g,p,mate,goal,look,radius);
	idEntityPtr<idEntity> ref;ref.SetSpawnId(s.GetInt("rp_door_id"));
	if(!AutoDoor(ref.GetEntity()))return Normal;
	const idVec3 at=s.GetVector("rp_gate"),axis=s.GetVector("rp_entry"),side=idVec3(-axis.y,axis.x,0)*(role==1?1.f:-1.f);
	if((at-lead).LengthSqr()>Square(183.f) || forward*axis<.12f)return Normal;
	if(static_cast<idDoor*>(ref.GetEntity())->IsOpen() || (lead-at)*axis>0) {
		if(!s.FindKey("rp_opened")) {s.SetInt("rp_opened",now);s.SetInt("rp_breach_end",now+1640);}
		look=axis+side*1.35f;
		if((lead-at)*axis>16 && (role==2 || now>s.GetInt("rp_opened")+435))goal=at+axis*61+side*48;
		return Sweep;
	}
	// The rifle covers the opening while the pistol takes the near jamb.
	look=axis-side*.34f;
	goal=at-axis*(role==1?42.f:92.f)+side*(role==1?51.f:42.f);
	return Stack;
}
}
