namespace SquadUI {
static const char *Label(int i) {return i==1?"RYAN":i==2?"HOLMES":"SQUAD";}
static void Hint(idPlayer &p,const char *msg) {
	p.spawnArgs.Set("rp_notice",msg);p.spawnArgs.SetInt("rp_notice_end",gameLocal.time+2120);
	if(g_debugDamage.GetBool())gameLocal.Printf("Field: %s\n",msg);
}
static idAI *Guard(int role) {
	idEntity *e=gameLocal.FindEntity(role==1?"reprisal_ryan":"reprisal_holmes");
	if(!e || !e->IsType(idAI::Type) || e->health<=0 || e->IsHidden() ||
	   e->spawnArgs.GetInt("rp_escort")!=role || !e->spawnArgs.GetBool("reprisal_ally") ||
	   e->spawnArgs.GetInt("reprisal_test_desk"))return NULL;
	return static_cast<idAI*>(e);
}
static void Panel(int x,int y,int w,const char *text,bool active) {
	const idVec4 ink(.86f,.94f,.99f,1), amber(1,.70f,.28f,1);
	renderSystem->SetColor(idVec4(.018f,.045f,.06f,.93f));
	const idMaterial *white=declManager->FindMaterial("_white");
	renderSystem->DrawStretchPic(x,y,w,23,0,0,1,1,white);
	renderSystem->SetColor(active?amber:idVec4(.23f,.65f,.78f,.85f));
	renderSystem->DrawStretchPic(x,y,3,23,0,0,1,1,white);
	renderSystem->DrawSmallStringExt(x+10,y+4,text,active?amber:ink,true,declManager->FindMaterial("textures/bigchars"));
	renderSystem->SetColor(colorWhite);
}
#include "RescueCare.inl"
static void Draw(idPlayer &p) {
	if(p.spawnArgs.GetInt("rp_squad"))RescueHud(p);
	idDict &s=p.spawnArgs;
	if(s.FindKey("rp_orders_at") && gameLocal.time-s.GetInt("rp_orders_at")>=315) {
		const int i=s.GetInt("rp_orders_for"),pick=s.GetInt("rp_choice");
		idAI *g=i?Guard(i):NULL;
		idAI *lead=i?g:Guard(1);
		if(!i && !lead)lead=Guard(2);
		Panel(210,144,220,g?va("%s   %d HP   %d ARM",Label(i),g->health,g->spawnArgs.GetInt("rp_escort_armor")):"SQUAD   /   ALL",true);
		Panel(254,182,132,"W   FOLLOW",pick==1);
		Panel(139,222,144,"A   WAIT HERE",pick==2);
		Panel(357,222,144,"D   HOLD POST",pick==3);
		Panel(240,261,160,lead && lead->spawnArgs.GetBool("rp_safe")?"S   WEAPONS FREE":"S   HOLD FIRE",pick==4);
		Panel(190,302,260,pick?"RELEASE INTERACT TO CONFIRM":"CHOOSE A DIRECTION",false);
	} else if(gameLocal.time<s.GetInt("rp_notice_end")) {
		const char *msg=s.GetString("rp_notice");
		const int w=Min(480,24+8*idStr::Length(msg));
		Panel(320-w/2,337,w,msg,false);
	} else if(gameLocal.time<s.GetInt("rp_feed_hint"))Panel(211,337,218,"U   VIEW SECURITY FEEDS",true);
	else if(coop_useHints.GetBool() && *s.GetString("rp_use_hint")) {
		const char *hint=s.GetString("rp_use_hint");
		idStr key=common->KeysFromBinding(*hint=='o'?"_offhand":"_interact");
		key.ToUpper();
		const char *msg=va("%s   %s",key.c_str(),hint+2);
		const int w=Min(480,24+8*idStr::Length(msg));
		Panel(320-w/2,337,w,msg,false);
	}
}
static int Target(idPlayer &p,float reach) {
	const idVec3 eye=p.GetEyePosition();
	trace_t tr;
	if(!gameLocal.clip.TracePoint(tr,eye,eye+p.viewAngles.ToForward()*reach,MASK_SHOT_BOUNDINGBOX,&p) ||
	   tr.c.entityNum<0 || tr.c.entityNum>=ENTITYNUM_WORLD)return 0;
	idEntity *e=gameLocal.entities[tr.c.entityNum];
	if(e && e->IsType(idAFAttachment::Type))e=static_cast<idAFAttachment*>(e)->GetBody();
	const int role=e?e->spawnArgs.GetInt("rp_escort"):0;
	return role && Guard(role)==e?role:0;
}
static bool Pack(idPlayer &p) {
	if(gameLocal.IsReaper())return false;
	const idVec3 eye=p.GetEyePosition(),forward=p.viewAngles.ToForward();
	idEntity *items[48];int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(eye).Expand(112),CONTENTS_TRIGGER|CONTENTS_RENDERMODEL,items,48);
	idItem *best=NULL;float score=1e7f;
	for(int i=0;i<n;i++) {
		idEntity *e=items[i];
		if(!e || e->IsHidden() || !e->IsType(idItem::Type) || e->GetBindMaster() ||
		   (idStr::Icmp(e->GetEntityDefName(),"item_medkit") && idStr::Icmp(e->GetEntityDefName(),"item_medkit_small")))continue;
		const idVec3 pos=e->GetPhysics()->GetAbsBounds().GetCenter(),d=pos-eye;
		float t=d*forward,r=(d-forward*t).LengthSqr();
		if(t<0 || t>108 || r>Square(13.f) || r>=score)continue;
		trace_t tr;
		if(gameLocal.clip.TracePoint(tr,eye,pos,MASK_SHOT_BOUNDINGBOX,&p) && tr.c.entityNum!=e->entityNumber)continue;
		best=static_cast<idItem*>(e);score=r;
	}
	if(!best)return false;
	if(p.spawnArgs.GetInt("rp_kit"))Hint(p,"SQUAD MEDKIT ALREADY PACKED");
	else {
		p.spawnArgs.SetInt("rp_packing",gameLocal.GetSpawnId(best));
		if(best->Pickup(&p))Hint(p,va("MEDKIT +%d   /   TAP INTERACT ON WOUNDED ALLY",p.spawnArgs.GetInt("rp_kit")));
		p.spawnArgs.Delete("rp_packing");
	}
	return true;
}
static bool Begin(idPlayer &p,bool empty) {
	if(gameLocal.isMultiplayer || !p.spawnArgs.GetInt("rp_squad"))return false;
	if(Assist(p))return true;
	const int i=Target(p,475);
	if(i && Down(Guard(i))) {Hint(p,"MOVE CLOSER FOR FIRST AID");return true;}
	if(!i && Pack(p))return true;
	if(!i && (!empty || (!Guard(1) && !Guard(2))))return false;
	p.spawnArgs.SetInt("rp_orders_for",i);
	p.spawnArgs.SetInt("rp_orders_at",gameLocal.time);p.spawnArgs.Delete("rp_choice");
	return true;
}
static void Order(idPlayer &p,int role,int pick) {
	idAI *g=Guard(role);if(!g || Down(g))return;
	idDict &s=g->spawnArgs;
	if(pick==4) {
		s.SetBool("rp_safe",!s.GetBool("rp_safe"));
		Hint(p,va("%s   /   %s",Label(role),s.GetBool("rp_safe")?"HOLD FIRE":"WEAPONS FREE"));return;
	}
	if(pick>1 && (s.FindKey("rp_in_shaft") || s.FindKey("rp_lift") || s.GetBool("rp_gap_air") || !g->GetPhysics()->HasGroundContacts())) {
		Hint(p,"WAIT FOR SAFE FOOTING");return;
	}
	s.SetInt("rp_order",pick-1);s.SetVector("rp_post",g->GetPhysics()->GetOrigin());
	s.SetVector("rp_sector",pick==3?idAngles(0,p.viewAngles.yaw,0).ToForward():g->viewAxis[0]);
	s.Delete("rp_next_step");s.Delete("rp_nav_kind");s.Delete("rp_path_at");s.Delete("rp_breach_end");
	if(pick>1) {s.Delete("rp_approach");s.Delete("rp_passage");s.Delete("rp_queue_exit");}
	Hint(p,va("%s   /   %s",Label(role),pick==1?"FOLLOWING":pick==2?"WAITING":"HOLDING SECTOR"));
}
// Returns true for a tap which still belongs to the original interact action.
static bool Tick(idPlayer &p,bool allowed) {
	idDict &s=p.spawnArgs;
	if(FirstAid(p,allowed))return false;
	if(s.GetBool("rp_order_release")) {
		if((!p.usercmd.rightmove && !p.usercmd.forwardmove) || !allowed || gameLocal.time>s.GetInt("rp_order_timeout"))s.Delete("rp_order_release");
		else p.usercmd.rightmove=p.usercmd.forwardmove=0;
	}
	if(!s.FindKey("rp_orders_at"))return false;
	const int age=gameLocal.time-s.GetInt("rp_orders_at"),i=s.GetInt("rp_orders_for");
	usercmd_t &cmd=p.usercmd;
	if(!allowed || (i && Down(Guard(i))) || age<0 || age>14000 || (cmd.buttons&BUTTON_ATTACK)) {s.Delete("rp_orders_at");return false;}
	if(age>=315) {
		const int x=cmd.rightmove,y=cmd.forwardmove;
		if(Max(abs(x),abs(y))>36)s.SetInt("rp_choice",abs(x)>abs(y)?(x<0?2:3):(y>0?1:4));
		cmd.forwardmove=cmd.rightmove=0;
	}
	if(cmd.flags&UCF_USE_HELD)return false;
	s.Delete("rp_orders_at");
	if(age>=315) {
		const int pick=s.GetInt("rp_choice");
		if(pick>0) {
			s.SetBool("rp_order_release",true);s.SetInt("rp_order_timeout",gameLocal.time+250);
			if(!i && pick==4) {
				idAI *g1=Guard(1),*leader=g1?g1:Guard(2);
				const bool safe=leader && !leader->spawnArgs.GetBool("rp_safe");
				for(int j=1;j<=2;j++)if(idAI *g=Guard(j))g->spawnArgs.SetBool("rp_safe",safe);
				Hint(p,safe?"SQUAD   /   HOLD FIRE":"SQUAD   /   WEAPONS FREE");
			} else for(int role=1;role<=2;role++)if(!i || i==role)Order(p,role,pick);
		}
		return false;
	}
	idAI *g=i?Guard(i):NULL;
	if(!g || Down(g) || Target(p,102)!=i)return !i;
	const int kit=s.GetInt("rp_kit");
	if(kit && g->health<100) {
		g->health=Min(100,g->health+kit);s.Delete("rp_kit");
		Hint(p,va("%s   /   TREATED   %d HP",Label(i),g->health));
		g->spawnArgs.SetInt("rp_reply_face",gameLocal.time+740);
		return false;
	}
	Hint(p,va("%s   /   %d HP   /   HOLD INTERACT FOR ORDERS",Label(i),g->health));
	return true;
}
}
