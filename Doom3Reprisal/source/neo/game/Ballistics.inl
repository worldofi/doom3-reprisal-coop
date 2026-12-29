// Transient visuals belong to the current world, never to the save stream.
// No gameplay RNG is consumed here. A tracer is a decoration, not a second bullet.
static idCVar g_ballisticFX("g_ballisticFX","2",CVAR_GAME|CVAR_ARCHIVE|CVAR_INTEGER,
	"Ballistic effects: 0 classic, 1 economical, 2 adaptive",0,2);
static const char *const roundPuffs[]={
	"rp_concrete","rp_metal","rp_wood","rp_glass","rp_water","rp_short","rp_ceiling","rp_foam","rp_chip",
	"rp_skip","rp_rubble","rp_smolder","rp_barrel","rp_pressure","rp_fuel","rp_mist","rp_blood_haze"
};
static const char *const roundSounds[]={"rp_fly","rp_crack","rp_clang","rp_jet","rp_ping"};
static void CacheBallistics() {
	if ( gameLocal.isMultiplayer ) return;
	for ( const char *name:roundPuffs ) declManager->FindType(DECL_PARTICLE,name,false);
	for ( const char *name:roundSounds ) declManager->FindSound(name,false);
	static const char *const orders[]={"move_in","moving_in","moving_right","watch_yourself","fire_fire","swinging_left"};
	for ( const char *order:orders ) declManager->FindSound(va("rp_possessed_%s",order),false);
	declManager->FindMaterial("reprisal/ballistics/streak");
	declManager->FindMaterial("lights/squarelight1");
	renderModelManager->FindModel("models/reprisal/range/grille.ase");
}

static bool RoundsEnabled() {
	return !gameLocal.isMultiplayer && g_ballisticFX.GetInteger()>0 && !g_skipFX.GetBool() && !gameLocal.inCinematic;
}
bool FullBallistics() {
	return RoundsEnabled() && g_ballisticFX.GetInteger()>1 && GorePressure()<2;
}
static void RoundSound(const char *shader,const idVec3 &at) {
	if ( !gameSoundWorld ) return;
	const idSoundShader *s=declManager->FindSound(shader,false);
	if ( !s ) return;
	idSoundEmitter *em=gameSoundWorld->AllocSoundEmitter();
	const soundShaderParms_t parms={};
	em->UpdateEmitter(at,0,&parms);
	em->StartSound(s,SND_CHANNEL_ANY,((gameLocal.time*11)&255)/256.f);
	em->Free(false);
}

int idWorldspawn::BeginRound(const char *def,idEntity *shooter,bool restoring) {
	if ( !RoundsEnabled() || !shooter ) return 0;
	const bool heavy=!idStr::Icmp(def,"projectile_zombie_commando_cgun") || !idStr::Icmp(def,"projectile_chaingunbullet");
	if ( !heavy && idStr::Icmpn(def,"projectile_bullet_",sizeof("projectile_bullet_")-1) &&
	     idStr::Icmp(def,"projectile_sentry_bullet") ) return 0;
	int result=ROUND_BULLET | (heavy?ROUND_HEAVY:0);
	if ( !shooter->IsType(idAI::Type) || !gameLocal.GetLocalPlayer() ||
	     static_cast<idAI*>(shooter)->team==gameLocal.GetLocalPlayer()->team || shooter->spawnArgs.GetBool("reprisal_ally") ) return result;
	result|=ROUND_HOSTILE;
	if ( !restoring && (heavy || idStr::FindText(def,"machinegun",false)>=0) ) {
		// 4, 6, 5 ... per rifle, independent of how many other weapons fire.
		int n=shooter->spawnArgs.GetInt("reprisal_belt_index");
		int i=(n+shooter->entityNumber)%15;
		bool lit=heavy ? i%5==0 || i%5==2 : i==0 || i==4 || i==10;
		shooter->spawnArgs.SetInt("reprisal_belt_index",(n+1)%15);
		if ( lit ) result|=ROUND_TRAIL;
	}
	return result;
}

void idWorldspawn::RoundBudget() {
	if ( gameLocal.time<nextBudget ) return;
	int tier=Max(g_ballisticFX.GetInteger()==1?2:0,GorePressure());
	nextBudget=gameLocal.time+100;
	impactsLeft=tier>=3?2:tier>=2?4:8;
	roundSprayLeft=tier>=3?17:tier>=2?34:88;
}
void idWorldspawn::Spray(const char *name,const idVec3 &at,const idVec3 &normal) {
	CountCosmeticBurst();
	RoundBudget();
	if ( roundSprayLeft<=0 || !gameLocal.smokeParticles ) return;
	auto *fx=static_cast<const idDeclParticle*>(declManager->FindType(DECL_PARTICLE,name,false));
	if ( !fx ) return;
	idMat3 axis;
	axis[2]=normal; normal.NormalVectors(axis[0],axis[1]);
	const float seed=((gameLocal.time*11+roundSprayLeft*17)&255)/256.f;
	gameLocal.smokeParticles->EmitSmoke(fx,gameLocal.time,seed,at,axis,&roundSprayLeft);
}
// Replace, never stack with, the per-actor light on ballistic muzzle joints.
// A crowded lane shares a pulse. One decay update, no shadow interactions.
bool idWorldspawn::RifleFlash(const idVec3 &muzzle,const char *def) {
	if ( !RoundsEnabled() || (idStr::Icmpn(def,"projectile_bullet_",sizeof("projectile_bullet_")-1) &&
	     idStr::Icmp(def,"projectile_zombie_commando_cgun")) ) return false;
	const idPlayer *viewer=gameLocal.GetLocalPlayer();
	if ( !viewer || !gameRenderWorld || (viewer->GetEyePosition()-muzzle).LengthSqr()>Square(960.f) ) return true;
	const int now=gameLocal.time;
	const bool low=g_ballisticFX.GetInteger()<2 || GorePressure()>0;
	MuzzlePulse *freeSlot=NULL;
	for ( MuzzlePulse &slot:pulses ) {
		if ( slot.def<0 ) freeSlot=&slot;
		else if ( low || (slot.light.origin-muzzle).LengthSqr()<Square(83.f) ) return true;
	}
	if ( !freeSlot ) return true;
	MuzzlePulse &slot=*freeSlot;
	renderLight_t &l=slot.light;
	l.pointLight=true; l.noShadows=true; l.axis=mat3_identity;
	l.origin=muzzle;
	const bool big=idStr::FindText(def,"shotgun",false)>=0 || idStr::FindText(def,"cgun",false)>=0;
	const float r=low?100.f:big?194.f:160.f;
	l.lightRadius.Set(r,r,r*.91f);
	l.shader=declManager->FindMaterial("lights/squarelight1");
	l.shaderParms[0]=big?1.14f:.88f; l.shaderParms[1]=big?.61f:.43f;
	l.shaderParms[2]=.152f; l.shaderParms[3]=1;
	l.shaderParms[SHADERPARM_TIMEOFFSET]=-MS2SEC(now);
	slot.def=gameRenderWorld->AddLightDef(&l);
	slot.end=now+(low?43:big?89:76);
	slot.faded=low;
	fxPending=true;
	return true;
}

void idWorldspawn::Glow(const idVec3 &at,bool hot) {
	if ( gameLocal.time<nextFlash || g_ballisticFX.GetInteger()<2 || GorePressure()>0 || !gameRenderWorld ) return;
	for ( ShortVisual &s:glints ) if ( s.def<0 ) {
		renderLight_t l={};
		l.pointLight=true; l.noShadows=true; l.axis=mat3_identity;
		l.origin=at;
		float r=hot?78.f:51.f;
		l.lightRadius.Set(r,r,r);
		l.shader=declManager->FindMaterial("lights/squarelight1");
		l.shaderParms[0]=hot?.63f:.45f; l.shaderParms[1]=.215f; l.shaderParms[2]=.048f; l.shaderParms[3]=1;
		s.def=gameRenderWorld->AddLightDef(&l);
		s.end=gameLocal.time+(hot?58:42);
		nextFlash=gameLocal.time+78;
		fxPending=true;
		break;
	}
}
void idWorldspawn::Streak(const idVec3 &a,const idVec3 &b,float width,int length) {
	if ( !gameRenderWorld || (a-b).LengthSqr()<4 ) return;
	int slots=g_ballisticFX.GetInteger()<2 || GorePressure()>=2 ? 4 : 12;
	for ( int i=0;i<slots;i++ ) {
		ShortVisual &s=streaks[i];
		if ( s.def>=0 ) continue;
		renderEntity_t e={};
		e.entityNum=RENDER_ENTITY_DECORATION;
		e.noShadow=e.noSelfShadow=true;
		e.axis=mat3_identity; e.origin=a;
		e.hModel=renderModelManager->FindModel("_beam");
		e.customShader=declManager->FindMaterial("reprisal/ballistics/streak");
		for ( int j=0;j<4;j++ ) e.shaderParms[j]=1;
		for ( int j=0;j<3;j++ ) e.shaderParms[SHADERPARM_BEAM_END_X+j]=b[j];
		e.shaderParms[SHADERPARM_BEAM_WIDTH]=width;
		e.bounds.Clear(); e.bounds.AddPoint(vec3_origin); e.bounds.AddPoint(b-a); e.bounds.ExpandSelf(5);
		s.def=gameRenderWorld->AddEntityDef(&e);
		s.end=gameLocal.time+length;
		fxPending=true;
		return;
	}
}
void idWorldspawn::RoundSegment(int &flags,const idVec3 &from,const idVec3 &to,bool direct) {
	if ( !(flags&ROUND_HOSTILE) || ((flags&ROUND_PASSED) && !(flags&ROUND_TRAIL)) || !RoundsEnabled() ) return;
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( !p || p->health<=0 ) return;
	const int now=gameLocal.time;
	const idVec3 eye=p->GetEyePosition();
	idVec3 dir=to-from;
	float len=dir.Normalize();
	if ( len<.01f || len>512.f ) return;
	if ( (flags&ROUND_TRAIL) && (to-eye).LengthSqr()<Square(1150.f) ) {
		const bool heavy=flags&ROUND_HEAVY;
		// Trim only the beam as it approaches the viewer. A near miss
		// crossing the camera must not expand into a screen-filling quad.
		const float along=(eye-from)*dir;
		const float gap=(eye-(from+dir*along)).LengthSqr();
		float start=0, end=len;
		if ( gap<Square(32.f) ) {
			const float half=idMath::Sqrt(Square(32.f)-gap);
			if ( along>=0 ) end=Min(len,along-half);
			else start=Max(0.f,along+half);
		}
		if ( end-start>2.f ) Streak(from+dir*start,from+dir*end,heavy?4.7f:3.2f,heavy?45:33);
		const float distance=(to-eye).LengthSqr();
		if ( distance>Square(39.f) && distance<Square(520.f) ) Glow(to,heavy);
	}
	if ( direct || (flags&ROUND_PASSED) ) return;
	const float d=(eye-from)*dir;
	if ( d<0 || d>len ) return; // the *actual* segment must cross the listener plane
	flags|=ROUND_PASSED;
	if ( now<nextWhizz ) return;
	const idVec3 nearPoint=from+d*dir;
	const float gap=(nearPoint-eye).LengthSqr();
	if ( gap>Square(86.f) || gap<Square(7.f) ) return;
	trace_t wall;
	if ( gameLocal.clip.TracePoint(wall,eye,nearPoint,MASK_SOLID,p) ) return;
	const bool close=gap<Square(36.f);
	RoundSound(close?"rp_crack":"rp_fly",nearPoint);
	nextWhizz=now+(close?154:121);
	if ( close && g_ballisticFX.GetInteger()>1 ) {
		p->spawnArgs.SetInt("reprisal_snap_end",now+112);
		p->spawnArgs.SetFloat("reprisal_snap_roll",(nearPoint-eye)*p->viewAngles.ToMat3()[1]>0?.28f:-.28f);
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ballistics flyby distance %.1f close %d\n",idMath::Sqrt(gap),close);
}
void idWorldspawn::BlastShock(const idVec3 &origin) {
	if ( gameLocal.time<nextDucking || !RoundsEnabled() || !gameSoundWorld ) return;
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( !p || p->health<=0 ) return;
	const idVec3 eye=p->GetEyePosition();
	float distance=(eye-origin).Length();
	if ( distance>=250 ) return;
	trace_t wall;
	if ( gameLocal.clip.TracePoint(wall,eye,origin,MASK_SOLID,p) && (origin-wall.endpos).LengthSqr()>64 ) return;
	nextDucking=gameLocal.time+620;
	gameSoundWorld->CombatBlast(idMath::ClampFloat(.15f,1,(250.f-distance)/178.f));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ballistics concussion %.1f\n",distance);
}
void idWorldspawn::CoverFire(const idVec3 &at,const idVec3 &eye) {
	const int now=gameLocal.time;
	if ( now<nextThump || (at-eye).LengthSqr()>Square(190.f) ) return;
	if ( now>salvoEnd ) salvoCount=0;
	salvoEnd=now+620;
	if ( ++salvoCount<3 ) return;
	salvoCount=0;
	nextThump=now+890;
	// The sound should not bleed through a solid wall into another room.
	// A nearby crate is valid cover, even when it hides the impact itself.
	trace_t blocked;
	if ( gameLocal.clip.TracePoint(blocked,eye,at,MASK_SOLID,gameLocal.GetLocalPlayer()) &&
	     blocked.c.entityNum==entityNumber && (blocked.endpos-at).LengthSqr()>Square(5.f) ) return;
	const idVec3 up(0,0,1);
	trace_t ceiling;
	gameLocal.clip.TracePoint(ceiling,eye,eye+up*230,MASK_SOLID,gameLocal.GetLocalPlayer());
	if ( ceiling.fraction<1 && ceiling.c.normal.z<-.5f && (!ceiling.c.material || !(ceiling.c.material->GetSurfaceFlags()&SURF_NOIMPACT)) )
		Spray("rp_ceiling",ceiling.c.point-up*3,-up);
	RoundSound("rp_clang",at);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ballistics suppression ceiling %d\n",ceiling.fraction<1);
}

// Move furniture and release loose fittings *after* rigid body collision returns.
// We never exchange or unlink the hit model inside Evaluate().
void idWorldspawn::ImpactProp(idEntity &prop,const contactInfo_t &hit,const idVec3 &dir) {
	const int now=gameLocal.time;
	if ( prop.GetBindMaster() || prop.IsHidden() || prop.targets.Num() || prop.spawnArgs.MatchPrefix("target") ||
	     prop.spawnArgs.MatchPrefix("call") || prop.spawnArgs.MatchPrefix("gui") || prop.spawnArgs.GetBool("reprisal_vent_debris") ) return;
	const char *def=prop.GetEntityDefName();
	const char *model=prop.spawnArgs.GetString("model");
	const bool can=!idStr::Icmp(def,"moveable_fireext") || idStr::FindText(model,"/misc/fireext.",false)>=0;
	const bool grate=prop.spawnArgs.GetBool("reprisal_lab_grate") ||
		(prop.IsType(idStaticEntity::Type) && !prop.fl.takedamage && idMath::Fabs(hit.normal.z)<.22f &&
		 (idStr::FindText(model,"/utility/vent/vent.",false)>=0 || idStr::FindText(model,"/boxvent",false)>=0));
	if ( can && !prop.spawnArgs.GetBool("reprisal_punctured") ) {
		for ( Outlet &jet:foam ) if ( jet.end<=now ) {
			const idPhysics *phys=prop.GetPhysics();
			jet.body=&prop;
			jet.point=(hit.point-phys->GetOrigin())*phys->GetAxis().Transpose();
			jet.normal=hit.normal*phys->GetAxis().Transpose();
			jet.end=now+(FullBallistics()?2910:2110); jet.next=0;
			prop.spawnArgs.SetBool("reprisal_punctured",true);
			fxPending=true;
			RoundSound("rp_jet",hit.point);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ballistics foam %s\n",prop.GetName());
			break;
		}
	}
	if ( grate ) {
		if ( now<nextGrate || prop.spawnArgs.GetBool("reprisal_grate_off") ) return;
	} else if ( now<nextNudge || !(can || !idStr::Icmp(def,"moveable_cokecan") || !idStr::Icmpn(def,"moveable_bottle",15) ||
	             idMoveable::IsKickFurniture(&prop)) ) return;
	for ( Nudge &n:nudges ) if ( !n.type ) {
		n.type=grate?2:1;
		n.body=&prop; n.point=hit.point; n.dir=grate?hit.normal:dir;
		if ( grate ) nextGrate=now+2050; else nextNudge=now+62;
		fxPending=true;
		break;
	}
}
static void ReleaseGrille(idEntity &prop,idVec3 point,idVec3 normal) {
	if ( !prop.spawnArgs.GetBool("reprisal_lab_grate") ) {
		// In the campaign the structural air duct and all scripted doors stay solid.
		point+=normal*5;
	} else {
		point=prop.GetPhysics()->GetOrigin()+normal*4;
	}
	normal.z=0;
	if ( normal.Normalize()<.9f ) return;
	idBounds box(idVec3(-1,-14,-13),idVec3(1,14,13));
	box.RotateSelf(normal.ToMat3());
	trace_t tr;
	if ( gameLocal.clip.TraceBounds(tr,point,point+normal*5,box,MASK_SOLID|CONTENTS_BODY,&prop) ) return;
	idDict args;
	args.Set("model","models/reprisal/range/grille.ase");
	args.SetBool("reprisal_vent_debris",true); args.SetBool("nodrop",true); args.SetBool("noshadows",true);
	args.SetFloat("mass",2); args.SetFloat("friction",.48f); args.SetFloat("bouncyness",.24f);
	args.SetInt("reprisal_test_desk",prop.spawnArgs.GetInt("reprisal_test_desk"));
	args.SetVector("origin",point); args.SetFloat("angle",normal.ToYaw());
	idEntity *e=gameLocal.SpawnEntityType(idMoveable::Type,&args);
	if ( !e ) return;
	e->GetPhysics()->SetContents(0);
	e->GetPhysics()->SetClipMask(MASK_SOLID);
	e->GetPhysics()->SetLinearVelocity(normal*68.f+idVec3(0,0,20));
	e->GetPhysics()->SetAngularVelocity(normal.Cross(idVec3(0,0,1))*5.2f);
	e->PostEventMS(&EV_Remove,4000);
	prop.spawnArgs.SetBool("reprisal_grate_off",true);
	if ( prop.spawnArgs.GetBool("reprisal_lab_grate") ) {
		prop.Hide();
		prop.GetPhysics()->SetContents(0);
	}
	RoundSound("rp_clang",point);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ballistics grille detached\n");
}
void idWorldspawn::TickBallistics(bool purge) {
	const int now=gameLocal.time;
	fxPending=false;
	for ( SkipSpark &s:sparks ) if ( s.due ) {
		if ( purge || !FullBallistics() ) { s.due=0; continue; }
		if ( now<s.due ) { fxPending=true; continue; }
		s.due=0;
		Spray("rp_skip",s.at,s.reflected);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field rebound %s\n",s.at.ToString(1));
	}
	for ( MuzzlePulse &slot:pulses ) if ( slot.def>=0 ) {
		if ( purge || !gameRenderWorld || now>=slot.end || !RoundsEnabled() || !g_muzzleFlash.GetBool() ) {
			if ( gameRenderWorld ) gameRenderWorld->FreeLightDef(slot.def);
			slot.def=-1;
		} else {
			if ( !slot.faded && now>=slot.end-41 ) {
				for ( int i=0;i<3;++i ) slot.light.shaderParms[i]*=.31f;
				gameRenderWorld->UpdateLightDef(slot.def,&slot.light);
				slot.faded=true;
			}
			fxPending=true;
		}
	}
	for ( ShortVisual &s:streaks ) if ( s.def>=0 ) {
		if ( purge || now>=s.end ) {
			if ( gameRenderWorld ) gameRenderWorld->FreeEntityDef(s.def);
			s.def=-1;
		} else fxPending=true;
	}
	for ( ShortVisual &s:glints ) if ( s.def>=0 ) {
		if ( purge || now>=s.end ) {
			if ( gameRenderWorld ) gameRenderWorld->FreeLightDef(s.def);
			s.def=-1;
		} else fxPending=true;
	}
	for ( Outlet &jet:foam ) if ( jet.end ) {
		idEntity *e=jet.body.GetEntity();
		if ( purge || !e || now>=jet.end || e->IsHidden() || !RoundsEnabled() ) { jet.end=0; continue; }
		fxPending=true;
		if ( now<jet.next ) continue;
		jet.next=now+(g_ballisticFX.GetInteger()<2?151:86);
		const idPhysics *phys=e->GetPhysics();
		idVec3 normal=jet.normal*phys->GetAxis();
		const idVec3 hit=phys->GetOrigin()+jet.point*phys->GetAxis(),outlet=hit+normal*2;
        Spray("rp_foam",outlet,normal);
        const int life=jet.end-now;
        if(FullBallistics() && life>1450 && GorePressure()==0) {
            // A broad secondary fan loses pressure first. Recoil is applied
            // to a loose cylinder after the collision callback, never to its mount.
            idVec3 u,v; normal.NormalVectors(u,v);
            Spray("rp_foam",outlet,normal+u*(.29f*idMath::Sin(now*.023f))+v*.13f);
            if(life>2400 && e->IsType(idMoveable::Type) && !e->GetBindMaster() &&
               phys->GetLinearVelocity().LengthSqr()<Square(110.f))
                e->ApplyImpulse(this,0,hit,-normal*(phys->GetMass()*8.f));
        }
	}
	for ( Nudge &n:nudges ) if ( n.type ) {
		const int type=n.type;
		n.type=0;
		if ( purge || !RoundsEnabled() ) continue;
		idEntity *e=n.body.GetEntity();
		if ( !e || e->IsHidden() || e->GetBindMaster() ) continue;
		if ( type==2 ) { ReleaseGrille(*e,n.point,n.dir); continue; }
		idMoveable *body=idMoveable::BodyForKick(*e);
		if ( !body ) continue;
		const float mass=body->GetPhysics()->GetMass();
		if ( mass<=0 || body->GetPhysics()->GetLinearVelocity().LengthSqr()>Square(180.f) ) continue;
		// Even heavy office chairs should rock. Never stack a second large
		// push on a can that the weapon's ordinary impulse already sent flying.
		const float gain=idMoveable::IsKickFurniture(body)?Min(22.f,11800.f/mass):Min(51.f,560.f/mass);
		body->ApplyImpulse(this,0,n.point,(n.dir+idVec3(0,0,.14f))*(gain*mass));
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ballistics nudge %s\n",body->GetName());
	}
}
// Some base-game industrial skins omit a surface flag. Only infer the
// missing flag for known panel families. Doors can also be moving models.
static bool MetalPanelSkin(const char *mat,const char *model) {
	const char prefix[]="textures/base_";
	if ( !idStr::Icmpn(mat,prefix,sizeof(prefix)-1) ) {
		static const char *const families[]={
			"wall/skpanel","wall/sopanel","wall/stepanel","wall/rib_panel","wall/lfwall",
			"wall/stewall","wall/stecolumn","wall/stelab","wall/minwall","wall/minpanel",
			"trim/ste","trim/strim","trim/gotsilver","door/ste",
			"floor/sflgrate","floor/sflpanel","floor/floorvent"
		};
		const char *skin=mat+sizeof(prefix)-1;
		for ( const char *family:families ) {
			if ( !idStr::Icmpn(skin,family,idStr::Length(family)) ) return true;
		}
	}
	const char elevators[]="models/mapobjects/elevators/";
	return !idStr::Icmpn(mat,elevators,sizeof(elevators)-1) ||
		!idStr::Icmpn(model,elevators,sizeof(elevators)-1) ||
		idStr::FindText(mat,"metal",false)>=0 || idStr::FindText(mat,"tecpipe",false)>=0 ||
		idStr::FindText(mat,"superpipes",false)>=0 || idStr::FindText(mat,"reactorpipe",false)>=0;
}

void idWorldspawn::RoundImpact(int flags,const contactInfo_t &hit,const idVec3 &dir,bool glass) {
	if ( !RoundsEnabled() || !hit.material || (hit.material->GetSurfaceFlags()&SURF_NOIMPACT) ||
	     hit.normal.LengthSqr()<.9f ) return;
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( !p ) return;
	const int now=gameLocal.time;
	const idVec3 eye=p->GetEyePosition();
	const float dist=(eye-hit.point).LengthSqr();
	if ( dist>Square(1360.f) ) return;
	idEntity *prop=gameLocal.entities[hit.entityNum];
	if ( !prop ) return;
	int type=glass?SURFTYPE_GLASS:hit.material->GetSurfaceType();
	if ( type==SURFTYPE_FLESH ) return;
	const char *mat=hit.material->GetName();
	const char *model=prop!=this?prop->spawnArgs.GetString("model"):"";
	if ( type==SURFTYPE_NONE && MetalPanelSkin(mat,model) ) type=SURFTYPE_METAL;
	const idVec3 at=hit.point+hit.normal*1.65f;
	if ( type==SURFTYPE_WOOD && prop->spawnArgs.FindKey("reprisal_panel_hp") &&
	     prop->spawnArgs.GetInt("reprisal_panel_hp")==0 && !prop->spawnArgs.GetBool("reprisal_split_fx") ) {
		prop->spawnArgs.SetBool("reprisal_split_fx",true);
		if ( g_ballisticFX.GetInteger()>1 && GorePressure()==0 ) {
			const idBounds &bounds=prop->GetPhysics()->GetAbsBounds();
			const idVec3 c=bounds.GetCenter();
			const float z=(bounds[1].z-bounds[0].z)*.29f;
			Spray("rp_wood",c+idVec3(0,0,z),hit.normal);
			Spray("rp_wood",c-idVec3(0,0,z),hit.normal);
		}
	}
	if ( flags&ROUND_HOSTILE ) CoverFire(at,eye);
	if ( prop!=this && !glass ) ImpactProp(*prop,hit,dir);
	RoundBudget();
	if ( !impactsLeft || roundSprayLeft<=0 ) return;
	Cluster *slot=NULL;
	for ( Cluster &s:strikes ) {
		if ( s.end<=now ) slot=&s;
		else if ( s.surface==type && (hit.point-s.point).LengthSqr()<Square(14.f) ) return;
	}
	if ( !slot ) return;
	slot->end=now+64; slot->surface=type; slot->point=hit.point;
	--impactsLeft;
	const bool electronics=!idStr::Icmpn(mat,"textures/object/elec_box",24) ||
		idStr::FindText(model,"monitor",false)>=0 || idStr::FindText(model,"/lights/",false)>=0 ||
		(prop!=this && (prop->spawnArgs.GetBool("reprisal_lab_box") || prop->spawnArgs.GetBool("reprisal_lab_monitor") ||
		                prop->spawnArgs.GetBool("reprisal_lab_lamp")));
	const bool metal=(prop!=this && (!idStr::Icmp(prop->GetEntityDefName(),"moveable_cokecan") ||
		idStr::FindText(model,"/base/chairs/",false)>=0)) || type==SURFTYPE_METAL || type==SURFTYPE_RICOCHET || idStr::FindText(model,"/shipping_crates/",false)>=0 ||
		idStr::FindText(model,"/pipes/",false)>=0 || (prop!=this && prop->spawnArgs.GetBool("reprisal_lab_tube"));
	const char *fx=electronics?"rp_short":type==SURFTYPE_GLASS?"rp_glass":type==SURFTYPE_LIQUID?"rp_water":
		(type==SURFTYPE_WOOD || type==SURFTYPE_CARDBOARD)?"rp_wood":metal?"rp_metal":"rp_concrete";
	const bool low=dist>Square(840.f) || GorePressure()>=2 || g_ballisticFX.GetInteger()==1;
	Spray(low && !metal && !electronics && type!=SURFTYPE_LIQUID && type!=SURFTYPE_GLASS?"rp_chip":fx,at,hit.normal);
	if ( !low && (!idStr::Cmp(fx,"rp_concrete") || !idStr::Cmp(fx,"rp_metal")) ) {
		if ( now>=nextDust ) {
			nextDust=now+211;
			idVec3 up=hit.normal+idVec3(0,0,.76f); up.Normalize();
			Spray("rp_smolder",at,up);
		}
		if ( metal && now>=nextEmber && hit.normal.z>-.86f && hit.normal.z<.58f ) {
			// A single ray predicts the first bounce for the entire shower.
			nextEmber=now+129;
			const idVec3 fall=hit.normal*.66f+dir*.25f-idVec3(0,0,1.15f);
			trace_t ground;
			if ( gameLocal.clip.TracePoint(ground,at,at+fall*86,MASK_SOLID,NULL) &&
			     ground.fraction>.04f && ground.c.normal.z>.66f &&
			     (!ground.c.material || ground.c.material->GetSurfaceType()!=SURFTYPE_LIQUID) ) {
				for ( SkipSpark &s:sparks ) if ( !s.due ) {
					s.at=ground.endpos+ground.c.normal*.9f;
					s.reflected=fall-1.6f*(fall*ground.c.normal)*ground.c.normal;
					s.reflected.Normalize();
					s.due=now+int(ground.fraction*272);
					fxPending=true;
					break;
				}
			}
		} else if ( !metal && dist>Square(64.f) && now>=nextChipStorm ) {
			BlastSite *site=&chips[0];
			for ( BlastSite &c:chips ) {
				if ( c.end>now && (at-c.at).LengthSqr()<Square(33.f) ) { site=&c; break; }
				if ( c.end<site->end ) site=&c;
			}
			if ( site->end<=now || (at-site->at).LengthSqr()>=Square(33.f) ) site->energy=0;
			site->at=at; site->end=now+725;
			site->energy+=(flags&ROUND_HEAVY)?2:1;
			if ( site->energy>=3 ) {
				Spray("rp_rubble",at,hit.normal);
				site->energy=0; nextChipStorm=now+203;
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field concrete fractured\n");
			}
		}
	}
	if ( !low && (metal || electronics) ) Glow(hit.point+hit.normal*7,flags&ROUND_HEAVY);
	float angle=dir*hit.normal;
	if ( metal && !electronics && angle>-.44f && angle<-.005f && !low && now>=nextBounce ) {
		nextBounce=now+165;
		const idVec3 vector=dir-2*angle*hit.normal;
		trace_t stop;
		gameLocal.clip.TracePoint(stop,at,at+vector*95,MASK_SOLID|CONTENTS_BODY,NULL);
		Streak(at,stop.endpos,1.52f,49);
		RoundSound("rp_ping",at);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ballistics cosmetic ricochet\n");
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ballistics %s on %s at %s hostile %d tracer %d budget %d material %s (%d)\n",
		fx,prop->GetName(),hit.point.ToString(1),!!(flags&ROUND_HOSTILE),!!(flags&ROUND_TRAIL),roundSprayLeft,mat,hit.material->GetSurfaceType());
}

