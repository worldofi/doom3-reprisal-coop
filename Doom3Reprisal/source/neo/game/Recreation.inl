
// Only ordinary unbound loose props are eligible. Never pick up triggers,
// mission objects, weapons, explosive cylinders, animated or wired models.
static bool Pocketable(idEntity &e) {
	if(!e.IsType(idMoveable::Type) || e.IsHidden() || Wired(e) || e.spawnArgs.GetBool("rp_spent") ||
	   e.spawnArgs.GetBool("rp_held_prop") || e.spawnArgs.GetBool("inv_objective"))return false;
	const char *def=e.GetEntityDefName();
	for(const char *n:{"moveable_foamcup","moveable_paperwad","moveable_bottle1","moveable_burger","moveable_burgerboxclose",
	    "moveable_burgerboxopen","moveable_clipboard","moveable_book","moveable_soda","moveable_cup","moveable_coffeecup"})
		if(Is(def,n))return true;
	return Has(def,"moveable_plasticjar") && e.GetPhysics()->GetBounds().GetRadius()<14;
}
static bool Bin(idEntity *e){return e && Is(e->GetEntityDefName(),"moveable_trashcan01") && !e->IsHidden();}
static void BinDrop(idEntity &e,idEntity &bin) {
	if(e.spawnArgs.GetBool("rp_discarded"))return;
	CoopScenery::Watch(&e);
	e.spawnArgs.SetBool("rp_discarded",true);e.Hide();e.GetPhysics()->SetContents(0);
	e.PostEventMS(&EV_Remove,10);
	bin.spawnArgs.SetInt("rp_collected",bin.spawnArgs.GetInt("rp_collected")+1);
	Sound(bin,"rp_site_crumple");
	if(g_debugDamage.GetBool())gameLocal.Printf("Bin %s collected %s\n",bin.GetName(),e.GetName());
}
static bool LiftProp(idPlayer &p,idEntity &e) {
	if(!Pocketable(e) || !e.GetPhysics()->GetContents() || p.spawnArgs.FindKey("rp_held_id"))return false;
	auto *ph=e.GetPhysics();
	p.spawnArgs.SetInt("rp_held_id",gameLocal.GetSpawnId(&e));
	e.spawnArgs.SetBool("rp_held_prop",true);
	e.spawnArgs.SetInt("rp_solid_was",ph->GetContents());
	e.spawnArgs.SetVector("rp_hold_base",ph->GetOrigin());
	e.spawnArgs.SetMatrix("rp_grip_rotation",ph->GetAxis());
	e.spawnArgs.SetFloat("rp_grip_yaw",p.viewAngles.yaw);
	ph->PutToRest();ph->SetContents(0);
	if(gameLocal.isMultiplayer)e.forceNetworkSync=true;
	SquadUI::Hint(p,"RMB  THROW    /    U  DROP OR DISCARD");
	return true;
}
static void ReleaseProp(idPlayer &p,bool toss,bool discard=false) {
	idEntity *e=Ref(p.spawnArgs,"rp_held_id");
	p.spawnArgs.Delete("rp_held_id");
	if(!e || !e->spawnArgs.GetBool("rp_held_prop"))return;
	e->spawnArgs.Delete("rp_held_prop");
	if(gameLocal.isMultiplayer)e->forceNetworkSync=false;
	idPhysics *ph=e->GetPhysics();
	const idVec3 eye=p.GetEyePosition(),f=p.viewAngles.ToForward();
	trace_t tr;
	if(discard && gameLocal.clip.TracePoint(tr,eye,eye+f*104,MASK_SHOT_BOUNDINGBOX|CONTENTS_CORPSE,&p) &&
	   tr.c.entityNum>=0 && tr.c.entityNum<ENTITYNUM_WORLD) {
		idEntity *bin=gameLocal.entities[tr.c.entityNum];
		if(Bin(bin)){BinDrop(*e,*bin);SquadUI::Hint(p,"WASTE COLLECTED");return;}
	}
	const idVec3 current=ph->GetOrigin();
	const int mask=ph->GetClipMask();
	const idVec3 fallback=e->spawnArgs.GetVector("rp_hold_base");
	if(gameLocal.clip.Contents(current,ph->GetClipModel(),ph->GetAxis(),mask,e)) {
		idVec3 to=eye+f*42;
		if(gameLocal.clip.Translation(tr,eye,to,ph->GetClipModel(),ph->GetAxis(),mask,&p))to=tr.endpos;
		if((to-eye).LengthSqr()<Square(21.f) || gameLocal.clip.Contents(to,ph->GetClipModel(),ph->GetAxis(),mask,e)) {
			to=fallback;toss=false;
		}
		e->SetOrigin(to);
	}
	ph->SetContents(e->spawnArgs.GetInt("rp_solid_was"));ph->Activate();
	ph->SetLinearVelocity(toss?f*418+up*92:vec3_origin);
	ph->SetAngularVelocity(toss?idVec3(3,10,5):vec3_origin);
	if(toss)Sound(*e,"rp_site_switch");
	if(g_debugDamage.GetBool())gameLocal.Printf("Prop release %s toss%d\n",e->GetName(),toss);
}
static void Carry(idPlayer &p,bool ok) {
	if(!p.spawnArgs.FindKey("rp_held_id"))return;
	idEntity *e=Ref(p.spawnArgs,"rp_held_id");
	if(!ok || !e || e->IsHidden() || !e->spawnArgs.GetBool("rp_held_prop") || (p.usercmd.buttons&BUTTON_ATTACK)) {
		ReleaseProp(p,false);return;
	}
	if((p.usercmd.buttons&BUTTON_6) && !((p.oldButtons|p.buttonMask)&BUTTON_6)) {
		p.buttonMask|=BUTTON_6;
		ReleaseProp(p,true);return;
	}
	auto *ph=e->GetPhysics();
	const idVec3 eye=p.GetEyePosition();
	const idMat3 axis=e->spawnArgs.GetMatrix("rp_grip_rotation")*idAngles(0,p.viewAngles.yaw-e->spawnArgs.GetFloat("rp_grip_yaw"),0).ToMat3();
	const idVec3 dest=eye+idVec3(31,-7,-6)*p.viewAngles.ToMat3()-ph->GetBounds().GetCenter()*axis;
	trace_t t;
	gameLocal.clip.Translation(t,eye,dest,ph->GetClipModel(),axis,ph->GetClipMask(),&p);
	if(t.fraction>.38f) {
		e->SetAxis(axis);e->SetOrigin(t.endpos);ph->PutToRest();e->UpdateVisuals();
	} else ReleaseProp(p,false);
}
static bool ExtraUse(idPlayer &p) {
	idDict &s=p.spawnArgs;
	if(s.FindKey("rp_play")){StopPlay(p);return true;}
	if(s.FindKey("rp_held_id")){ReleaseProp(p,false,true);return true;}
	const idVec3 eye=p.GetEyePosition(),end=eye+p.viewAngles.ToForward()*108;
	trace_t t;
	if(!gameLocal.clip.TracePoint(t,eye,end,MASK_SHOT_RENDERMODEL|CONTENTS_CORPSE,&p) ||
	   t.c.entityNum<0 || t.c.entityNum>=ENTITYNUM_WORLD)return false;
	idEntity *e=gameLocal.entities[t.c.entityNum];
	if(!e || e->IsHidden())return false;
	const int kind=e->spawnArgs.GetInt("rp_amenity");
	if(SecurityDisplay(*e)){BeginPlay(p,*e);return true;}
	if(t.fraction*108>86)return false;
	if(kind==Towel) {
		if(gameLocal.time<e->spawnArgs.GetInt("rp_next_sheet"))return true;
		e->spawnArgs.SetInt("rp_next_sheet",gameLocal.time+1140);
		const idVec3 at=Local(*e,0,-10,-9);
		idEntity *wad=Loose("moveable_paperwad",at,mat3_identity,vec3_origin,60000);
		if(wad) {
			p.spawnArgs.Delete("reprisal_hand_stains_wet");p.spawnArgs.Delete("rp_damp");
			Sound(*e,"rp_site_crumple");LiftProp(p,*wad);
		}
		return true;
	}
	if(Bin(e)) {
		int n=0;idEntity *items[26];
		const int len=gameLocal.clip.EntitiesTouchingBounds(e->GetPhysics()->GetAbsBounds().Expand(28),
			CONTENTS_CORPSE|CONTENTS_BODY|CONTENTS_RENDERMODEL|CONTENTS_SOLID,items,26);
		for(int j=0;j<len;j++) {
			idEntity *q=items[j];
			if(!q || q->IsHidden() || q->GetBindMaster() || Wired(*q) ||
			   (!Is(q->GetEntityDefName(),"moveable_paperwad") && !q->spawnArgs.GetBool("rp_empty_tin")))continue;
			if((q->GetPhysics()->GetOrigin()-e->GetPhysics()->GetOrigin()).LengthSqr()>Square(39.f))continue;
			trace_t clear;
			if(gameLocal.clip.TracePoint(clear,eye,q->GetPhysics()->GetOrigin(),MASK_SOLID,&p) &&
			   clear.c.entityNum!=q->entityNumber && clear.c.entityNum!=e->entityNumber)continue;
			BinDrop(*q,*e);++n;
		}
		SquadUI::Hint(p,n?"LITTER COLLECTED":"BRING A CUP OR PAPER AND PRESS U");return true;
	}
	return LiftProp(p,*e);
}


// A toppled soda dispenser pivots around the bottom front edge. Check the
// sweep before committing. A person in the fall zone keeps it balanced.
static void Tip(idEntity &e) {
	idDict &s=e.spawnArgs;
	if(e.IsHidden() || !s.GetBool("rp_unsteady") || s.GetBool("rp_down"))return;
	const int now=gameLocal.time;
	const idVec3 org=s.GetVector("rp_upright");
	const idMat3 axis=s.GetMatrix("rp_upright_axis");
	const idVec3 out=-axis[1];
	const float half=s.GetFloat("rp_depth"),high=s.GetFloat("rp_height");
	const idVec3 pivot=org+out*half;
	const bool started=s.FindKey("rp_falling");
	const idVec3 a=pivot+out*3+up*2,b=pivot+out*(high+2)+up*(high+1);
	idBounds area(a);area.AddPoint(b);
	idVec3 width=axis[0]*22;
	width.x=idMath::Fabs(width.x);width.y=idMath::Fabs(width.y);width.z=0;
	area[0]-=width;area[1]+=width;
	idEntity *hit[24];int n=gameLocal.clip.EntitiesTouchingBounds(area,CONTENTS_BODY,hit,24);
	bool busy=false;
	for(int i=0;i<n;i++)if(hit[i] && hit[i]->IsType(idActor::Type) && hit[i]->health>0 && !hit[i]->IsHidden())busy=true;
	if(!started) {
		trace_t tr;
		for(int j=-1;j<2;j++) {
			const idVec3 start=pivot+out*2+axis[0]*(j*17.f);
			for(float z:{5.f,27.f,48.f})if(gameLocal.clip.TracePoint(tr,start+up*z,start+up*z+out*high,MASK_SOLID,&e)) {
				s.Delete("rp_unsteady");s.SetInt("rp_boot_count",2);return;
			}
		}
	}
	if(busy || gameLocal.inCinematic) {
		if(started) {
			e.SetAxis(axis);e.SetOrigin(org);s.Delete("rp_falling");
		}
		if(now<s.GetInt("rp_tip_deadline"))Later(e,138,TipMachine);
		else {s.Delete("rp_unsteady");s.SetInt("rp_boot_count",2);}
		return;
	}
	if(!started)s.SetInt("rp_falling",now);
	float t=idMath::ClampFloat(0,1,(now-s.GetInt("rp_falling"))/880.f);
	const float angle=90.f*(.12f*t+.88f*t*t);
	const idMat3 rot=idAngles(0,0,angle).ToMat3()*axis;
	e.SetAxis(rot);e.SetOrigin(pivot+rot[1]*half);e.UpdateVisuals();
	if(t<1){Later(e,16,TipMachine);return;}
	s.SetBool("rp_down",true);s.Delete("rp_unsteady");s.SetBool("rp_spent",true);
	s.Delete("rp_falling");
	Sound(e,"rp_site_vendor_hit");Fx("mist",pivot+up*14,up,560);
	Later(e,40,SpillStock);
	if(g_debugDamage.GetBool())gameLocal.Printf("Vendor down %s\n",e.GetName());
}
static void SpillTin(idEntity &e) {
	auto &s=e.spawnArgs;
	const int left=s.GetInt("rp_stock");
	if(left<=0 || !Room(2))return;
	const idMat3 original=s.GetMatrix("rp_upright_axis");
	const idVec3 out=-original[1];
	const idVec3 edge=s.GetVector("rp_upright")+out*(s.GetFloat("rp_depth")+s.GetFloat("rp_height")+6);
	trace_t tr;
	bool ok=false;
	idVec3 at;int side=(left%2)?1:-1;
	for(int j:{0,1,-1,2,-2}) {
		at=edge+original[0]*float(j*8)+up*13;
		if(!gameLocal.clip.TraceBounds(tr,at,at+out*5,idBounds(vec3_origin).Expand(3.75f),MASK_SHOT_BOUNDINGBOX,&e)) {ok=true;break;}
	}
	if(ok)if(auto *can=Loose("moveable_cokecan",at,idAngles(90,0,0).ToMat3()*original,
			out*(88.f+(left%3)*26)+original[0]*(side*(33.f+left*4))+up*(59.f+left*4),60000)) {
		can->spawnArgs.SetBool("rp_vended",true);Sound(*can,"rp_site_can");
		s.SetInt("rp_stock",left-1);
		if(g_debugDamage.GetBool())gameLocal.Printf("Vendor spill %d remaining\n",left-1);
	}
	if(s.GetInt("rp_stock")>0 && gameLocal.time<s.GetInt("rp_tip_deadline")+4500)Later(e,146,SpillStock);
}

static void Flicker(idEntity &e) {
	idDict &s=e.spawnArgs;
	int i=s.GetInt("rp_pulse");
	const bool on=i==1 || i==3 || i==4 || i==7;
	PanelSkin(e,on?"":"lamp_off");
	idEntity *bulb=Ref(s,"rp_bar_light");
	if(bulb && bulb->IsType(idLight::Type) && bulb->spawnArgs.GetBool("rp_tube_light")){
		if(on)static_cast<idLight*>(bulb)->On();else static_cast<idLight*>(bulb)->Off();
	}
	if(i==3 || i==7)Fx("arc",s.GetVector("rp_spark"),-up,176);
	if(i<8){s.SetInt("rp_pulse",i+1);Later(e,(i==0 || i==4)?121:62,TubePulse);}
	else if(g_debugDamage.GetBool())gameLocal.Printf("Tube spent %s\n",e.GetName());
}

