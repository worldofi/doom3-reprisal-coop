// A reflection has no independent AI, combat bounds, audible frames or
// shadow. Only consider washrooms that actually contain a working mirror.
static void MirrorVisit(idPlayer &p,idDict &s,int now) {
	if ( s.GetBool("rp_mirror_done") || now<s.GetInt("rp_mirror_due","3300") ) return;
	const idVec3 eye=p.GetEyePosition();
	const bool city=mapName=="mars_city2";
	const idVec3 mirror(-2647,-1114,229);
	const bool room=(city && (eye-mirror).LengthSqr()<Square(168.f)) ||
		(mapName=="alphalabs2" && (eye-idVec3(-3352,3403,344)).LengthSqr()<Square(229.f)) ||
		(mapName=="delta2a" && (eye-idVec3(-483,241,-46)).LengthSqr()<Square(231.f)) ||
		(mapName=="delta3" && (eye-idVec3(3520,-1024,-364)).LengthSqr()<Square(337.f));
	if ( !room ) return;
	s.SetInt("rp_mirror_due",now+(city?215:630));
	idVec3 f=p.viewAngles.ToForward();
	trace_t tr;
	if(city) {
		// The tilted mirror over the sinks does not always accept decals.
		// Check the face and its sightline directly, once per room visit.
		idVec3 to=mirror-eye;
		if(eye.x<mirror.x+25 || to.Normalize()<=0 || idMath::Fabs(eye.z-mirror.z)>50 ||
		   to*f<.88f || gameLocal.clip.TracePoint(tr,eye,mirror+idVec3(3,0,0),MASK_SOLID,&p))return;
		f.Set(-1,0,0);
	} else {
		modelTrace_t panel;
		if ( !gameRenderWorld->TraceDecalSurface(panel,eye,eye+f*179) || !panel.material ||
		     idStr::Icmp(panel.material->GetName(),"textures/washroom/mirror") ) return;
		f.z=0; if ( f.Normalize()<.7f ) return;
	}
	const idVec3 side(-f.y,f.x,0);
	for ( int i=0;i<2;++i ) {
		const idVec3 behind=city ? eye+idVec3(31,i?-39.f:39.f,0) : eye-f*58+side*(i?-31.f:31.f);
		gameLocal.clip.TracePoint(tr,eye,behind,MASK_SOLID,&p);
		if ( tr.fraction<1 ) continue;
		gameLocal.clip.TracePoint(tr,behind,behind-idVec3(0,0,96),MASK_SOLID,&p);
		if ( tr.fraction>=1 || tr.c.normal.z<.88f || idMath::Fabs(tr.endpos.z-p.GetPhysics()->GetOrigin().z)>16 ) continue;
		const idVec3 floor=tr.endpos+idVec3(0,0,1);
		const idBounds box(idVec3(-12,-12,0),idVec3(12,12,66));
		gameLocal.clip.TraceBounds(tr,floor,floor+idVec3(0,0,1),box,MASK_MONSTERSOLID,&p);
		if ( tr.fraction<1 ) continue;
		idDict a;
		a.SetVector("origin",floor);a.SetFloat("angle",city?(mirror-floor).ToYaw():f.ToYaw());
		a.Set("model","monster_demon_imp");if(!city)a.Set("skin","skins/reprisal/crossing");
		a.SetBool("noshadows",true);a.SetBool("solid",false);a.SetBool("rp_echo",true);
		idAnimatedEntity *e=static_cast<idAnimatedEntity *>(gameLocal.SpawnEntityType(idAnimatedEntity::Type,&a));
		if ( !e ) return;
		e->GetPhysics()->SetContents(0);
		e->GetRenderEntity()->suppressSurfaceInViewID=p.entityNumber+1;
		e->SetShaderParm(SHADERPARM_ALPHA,.82f);
		e->PostEventMS(&EV_Remove,city?712:1040);
		idAnimator *anim=e->GetAnimator();
		const int peek=anim->GetAnim("idle");
		if ( peek ) {
			anim->CycleAnim(ANIMCHANNEL_ALL,peek,now,0);
			anim->CurrentAnim(ANIMCHANNEL_ALL)->AllowFrameCommands(false);
			e->BecomeActive(TH_ANIMATE);
		}
		e->UpdateVisuals();
		s.SetBool("rp_mirror_done",true);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Reflection at %s\n",floor.ToString());
		return;
	}
}

static void PortalShiver(idPlayer &p,idDict &s,int now) {
	if ( now<s.GetInt("rp_shiver_due") || s.GetInt("rp_shiver_count")>=3 ) return;
	s.SetInt("rp_shiver_due",now+1630);
	idEntity *nearby[48];
	const idVec3 at=p.GetPhysics()->GetOrigin();
	const int num=gameLocal.clip.EntitiesTouchingBounds(idBounds(at).Expand(238.f),CONTENTS_CORPSE|CONTENTS_BODY,nearby,48);
	for ( int i=0;i<num;i++ ) {
		idEntity *e=nearby[i];
		if ( !e || e->health>0 || e->IsHidden() || !e->IsType(idAI::Type) || e->GetBindMaster() ||
		     e->spawnArgs.FindKey("rp_shook") || !gameLocal.InPlayerPVS(e) || e->spawnArgs.FindKey("reprisal_possession_rise") ) continue;
		idAI *actor=static_cast<idAI*>(e);
		if ( !actor->IsActiveAF() ) continue;
		idPhysics_AF *body=actor->GetAFPhysics();
		if ( !body->IsAtRest() || body->GetNumBodies()<3 ) continue;
		const int j=body->GetNumBodies()-2;
		if ( !body->GetContents(j) || (body->GetOrigin(j)-at).LengthSqr()<Square(36.f) ) continue;
		body->SetLinearVelocity(idVec3(12,-18,61),j);
		body->Activate();
		e->spawnArgs.SetBool("rp_shook",true);
		s.SetInt("rp_shiver_due",now+12700);
		s.SetInt("rp_shiver_count",s.GetInt("rp_shiver_count")+1);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Portal twitch %s\n",e->GetName());
		return;
	}
}
// Single, non-interactive silhouette. All lifetime state lives in the map,
// including the entity reference, so loading a save cannot create a duplicate.
static void Passage(idPlayer &p) {
	idDict &s=gameLocal.world->spawnArgs;
	const int now=gameLocal.time;
	const bool enabled=cvarSystem->GetCVarBool("g_horrorFX") && Playing(&p) &&
		!p.objectiveSystemOpen && !g_skipFX.GetBool() && !p.noclip && !p.fl.notarget &&
		!s.GetBool("no_Weapons") && mapName.Length() && mapName!="mars_city1" && mapName!="reprisal_module_range";
	if ( s.FindKey("rp_cross_id") ) {
		idEntityPtr<idEntity> ref;
		const int age=now-s.GetInt("rp_cross_t");
		if ( !ref.SetSpawnId(s.GetInt("rp_cross_id")) || !ref.GetEntity() ||
		     !ref.GetEntity()->spawnArgs.GetBool("rp_echo") || age<0 || age>=900 ) s.Delete("rp_cross_id");
		else {
			idEntity *e=ref.GetEntity();
			if ( !enabled ) { e->Hide(); s.Delete("rp_cross_id"); }
			else {
				const float u=age/900.f;
				e->SetOrigin(s.GetVector("rp_cross_from")+s.GetVector("rp_cross_axis")*(u*144.f));
				e->SetShaderParm(SHADERPARM_ALPHA,.82f*Min(1.f,Min(u*5,(1-u)*5)));
				e->UpdateVisuals();
			}
		}
	}
	if ( now<nextPassage ) return;
	nextPassage=now+205;
	const idVec3 foot=p.GetPhysics()->GetOrigin();
	struct gate_t { const char *map; idVec3 at; };
	static const gate_t gates[]={
		{"delta4",idVec3(1880,1460,-624)},{"delta5",idVec3(1880,1460,-624)},
		{"hell1",idVec3(-9664,2136,-2352)},{"hell1",idVec3(-9808,-672,-2688)},
		{"hell1",idVec3(2400,-4192,2)},{"delta2a",idVec3(64,4174,-64)},{"delta3",idVec3(4512,-2169,-443)}
	};
	float depth=0;
	if ( enabled ) for ( const gate_t &g:gates ) if ( mapName==g.map )
		depth=Max(depth,idMath::ClampFloat(0,1,(588.f-(foot-g.at).Length())/485.f));
	if ( depth || lastWarp ) {
		lastWarp+=idMath::ClampFloat(-.18f,.18f,depth-lastWarp);
		if ( !enabled || lastWarp<.001f ) lastWarp=0;
		cvarSystem->SetCVarFloat("s_rpWarp",lastWarp);
	}
	if ( !enabled || s.FindKey("reprisal_hush_action") || now<p.spawnArgs.GetInt("rp_pda_voice_end") ) return;
	MirrorVisit(p,s,now);
	if ( depth>.58f ) PortalShiver(p,s,now);
	if ( now>=s.GetInt("rp_pane_due") && s.GetInt("rp_panes")<3 ) {
		s.SetInt("rp_pane_due",now+751);
		const idVec3 sight=p.viewAngles.ToForward();
		trace_t traceLeaf;
		gameLocal.clip.TracePoint(traceLeaf,p.GetEyePosition(),p.GetEyePosition()+sight*212,MASK_SHOT_BOUNDINGBOX,&p);
		if ( traceLeaf.fraction<1 && traceLeaf.c.entityNum>=0 && traceLeaf.c.entityNum<ENTITYNUM_WORLD ) {
			idEntity *leaf=gameLocal.entities[traceLeaf.c.entityNum];
			if ( leaf && (leaf->IsType(idDoor::Type) || leaf->IsType(idBrittleFracture::Type)) &&
			     gameLocal.world->GlassPrint(p.GetEyePosition(),sight,*leaf) ) {
				s.SetInt("rp_panes",s.GetInt("rp_panes")+1);
				s.SetInt("rp_pane_due",now+12500);
			}
		}
	}
	if ( now>s.GetInt("rp_clank_due","9500") && p.GetPhysics()->GetLinearVelocity().LengthSqr()>Square(30.f) ) {
		for ( int i=0;i<ducts.Num();++i ) {
			const float dist=(ducts[i]-foot).LengthSqr();
			if ( dist>Square(175.f) || dist<Square(50.f) || s.GetBool(va("rp_vent_%d",i)) ) continue;
			trace_t t;
			gameLocal.clip.TracePoint(t,p.GetEyePosition(),ducts[i],MASK_SOLID,&p);
			if ( (t.endpos-ducts[i]).LengthSqr()>Square(40.f) ) continue;
			HallNoise(t.endpos,"shaky_metal_bangs",false,0);
			s.SetBool(va("rp_vent_%d",i),true);
			s.SetInt("rp_clank_due",now+26000);
			return;
		}
	}
	if ( now<s.GetInt("rp_cross_due","30300") || s.FindKey("rp_cross_id") || p.GetPhysics()->GetLinearVelocity().LengthSqr()<Square(20.f) ) return;
	s.SetInt("rp_cross_due",now+4100);
	const idVec3 eye=p.GetEyePosition();
	idVec3 f=p.viewAngles.ToForward(); f.z=0;
	if ( f.Normalize()<.75f ) return;
	idVec3 across(-f.y,f.x,0);
	if ( s.GetBool("rp_other_side") ) across=-across;
	trace_t t;
	gameLocal.clip.TracePoint(t,eye,eye+f*748,MASK_SHOT_BOUNDINGBOX,&p);
	const bool glass=t.fraction<1 && t.c.material && t.c.material->GetSurfaceType()==SURFTYPE_GLASS;
	const float d=t.fraction*748;
	if ( d<(glass?115:465) || (t.fraction<1 && !glass && t.c.entityNum!=ENTITYNUM_WORLD) ) return;
	const idVec3 probe=t.endpos+f*(glass?88.f:-105.f);
	gameLocal.clip.TracePoint(t,probe,probe-idVec3(0,0,139),MASK_SOLID,&p);
	if ( t.fraction>=1 || t.c.normal.z<.97f || t.c.entityNum!=ENTITYNUM_WORLD ) return;
	const idVec3 from=t.endpos-across*72+idVec3(0,0,2);
	const idBounds box(idVec3(-13,-13,0),idVec3(13,13,64));
	gameLocal.clip.TraceBounds(t,from,from+across*144,box,MASK_MONSTERSOLID,&p);
	if ( t.fraction<1 ) return;
	for ( int j=0;j<=1;++j ) {
		const idVec3 edge=from+across*(144.f*j);
		gameLocal.clip.TracePoint(t,edge,edge-idVec3(0,0,8),MASK_SOLID,&p);
		if ( t.fraction>=1 || t.c.normal.z<.97f ) return;
	}
	idDict a;
	a.SetVector("origin",from); a.SetFloat("angle",across.ToYaw());
	a.Set("model","monster_demon_imp"); a.Set("skin","skins/reprisal/crossing");
	a.SetBool("noshadows",true); a.SetBool("rp_echo",true); a.SetBool("solid",false);
	idAnimatedEntity *e=static_cast<idAnimatedEntity *>(gameLocal.SpawnEntityType(idAnimatedEntity::Type,&a));
	if ( !e ) return;
	e->GetPhysics()->SetContents(0);
	e->SetShaderParm(SHADERPARM_ALPHA,0);
	e->PostEventMS(&EV_Remove,900);
	idAnimator *anim=e->GetAnimator();
	const int run=anim->GetAnim("run");
	if ( !run ) { e->Hide();return; }
	anim->CycleAnim(ANIMCHANNEL_ALL,run,now,0);
	anim->CurrentAnim(ANIMCHANNEL_ALL)->AllowFrameCommands(false);
	e->BecomeActive(TH_ANIMATE);
	s.SetInt("rp_cross_id",gameLocal.GetSpawnId(e));
	s.SetInt("rp_cross_t",now); s.SetInt("rp_cross_due",now+48500);
	s.SetVector("rp_cross_from",from); s.SetVector("rp_cross_axis",across);
	s.SetBool("rp_other_side",!s.GetBool("rp_other_side"));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Crossing %s glass %d\n",from.ToString(),glass);
}
