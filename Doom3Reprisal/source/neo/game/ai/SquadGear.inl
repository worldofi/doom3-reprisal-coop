// Helpers in namespace Escort. Keep spawned gear separate from the
// soldier's collision, head attachment, scripted inventory and save layout.
static idEntity *Gear(const idDict &s,const char *key) {
	idEntityPtr<idEntity> ref;ref.SetSpawnId(s.GetInt(key));
	idEntity *e=ref.GetEntity();
	return e && e->spawnArgs.GetBool("rp_kit_prop")?e:NULL;
}
static void Retire(idDict &s,const char *key) {
	if(idEntity *e=Gear(s,key)) {e->Hide();e->PostEventMS(&EV_Remove,0);}
	s.Delete(key);
}
static idEntity *Attach(idAI &g,const char *key,const char *model,const idVec3 &at,const idMat3 &axis) {
	idDict &s=g.spawnArgs;
	idEntity *e=Gear(s,key);
	if(!e && gameLocal.num_entities<ENTITYNUM_MAX_NORMAL-48) {
		idDict a;a.Set("model",model);a.SetBool("solid",false);a.SetBool("noshadows",true);
		a.SetVector("origin",at);a.SetBool("rp_kit_prop",true);a.SetMatrix("rotation",axis);
		e=gameLocal.SpawnEntityType(idStaticEntity::Type,&a);
		if(e){e->GetPhysics()->SetContents(0);s.SetInt(key,gameLocal.GetSpawnId(e));}
	}
	if(e) {
		e->SetOrigin(at);e->SetAxis(axis);e->UpdateVisuals();e->Present();
	}
	return e;
}
static void GearOff(idAI &g) {
	for(const char *k:{"rp_visor","rp_lens","rp_mug"})if(g.spawnArgs.FindKey(k))Retire(g.spawnArgs,k);
}
static void EmptyMag(idAI &g) {
	idDict &s=g.spawnArgs;
	const bool rifle=s.GetInt("rp_escort")==2;
	s.Delete("rp_mag_release");
	if(g.IsHidden() || gameLocal.num_entities>=ENTITYNUM_MAX_NORMAL-56 || g_skipFX.GetBool())return;
	const jointHandle_t hand=g.GetAnimator()->GetJointHandle("Lhand");
	idVec3 at;idMat3 grip;
	if(hand<0 || !g.GetJointWorldTransform(hand,gameLocal.time,at,grip))return;
	const idVec3 up(0,0,1);
	at-=up*3;
	trace_t t;
	if(gameLocal.clip.TraceBounds(t,at,at-up*4,idBounds(vec3_origin).Expand(1.7f),MASK_SOLID,&g))return;
	idDict a;a.Set("model",rifle?"models/reprisal/station/squadgear_smg.ase":"models/reprisal/station/squadgear_pistol.ase");
	a.SetVector("origin",at);a.SetMatrix("rotation",idAngles(14,0,-12).ToMat3()*g.viewAxis);
	a.SetBool("rp_empty_mag",true);a.SetBool("rp_long_mag",rifle);a.SetBool("nodrop",true);
	a.SetFloat("mass",.18f);a.SetFloat("bouncyness",.24f);a.SetFloat("friction",.56f);
	a.SetBool("noshadows",true);a.SetBool("noimpact",false);
	if(idEntity *mag=gameLocal.SpawnEntityType(idMoveable::Type,&a)){
		idPhysics *body=mag->GetPhysics();
		body->SetClipMask(MASK_SOLID);body->SetContents(CONTENTS_CORPSE);
		body->SetLinearVelocity(g.viewAxis[1]*39+g.viewAxis[0]*12-up*52);
		body->SetAngularVelocity(idVec3(-5,3,7));
		mag->PostEventMS(&EV_Remove,12500);
		if(g_debugDamage.GetBool())gameLocal.Printf("Field empty magazine %s\n",g.GetName());
	}
}
static void RemoveHelmetLamp(idDict &s) {
	for(const char *k:{"rp_visor","rp_lens"})if(s.FindKey(k))Retire(s,k);
}
static void GearFrame(idAI &g,idAFAttachment *face) {
	idDict &s=g.spawnArgs;
	const int now=gameLocal.time;
	if(g.IsHidden() || g.health<=0 || gameLocal.inCinematic){GearOff(g);return;}
	const idVec3 up(0,0,1);
	idMat3 joint;
	// Only Holmes carries a lamp. Remove both parts saved on older Ryans.
	// Use the helmet mesh's Head joint, including pitch and roll, every
	// frame. The support pads seat against the moulding above the right ear.
	const jointHandle_t head=s.GetInt("rp_escort")==2 && face?
		face->GetAnimator()->GetJointHandle("Head"):INVALID_JOINT;
	idVec3 skull;
	if(head<0 || !face->GetJointWorldTransform(head,now,skull,joint)) {
		RemoveHelmetLamp(s);
	} else {
		// Inverse bind basis of Head in mhelmet.md5mesh.
		const idMat3 local(idVec3(.8744f,-.4852f,0),idVec3(0,0,1),idVec3(-.4852f,-.8744f,0));
		const idMat3 axis=local*joint;
		const idVec3 at=skull+idVec3(1.34f,-4.85f,3.3f)*axis;
		Attach(g,"rp_visor","models/reprisal/station/squadgear_lamp.ase",at,axis);
		if(s.FindKey("rp_beam")) {
			Attach(g,"rp_lens","models/reprisal/station/squadgear_lens.ase",at+axis[0]*2.46f,axis);
			idEntityPtr<idEntity> ref;ref.SetSpawnId(s.GetInt("rp_beam"));
			idEntity *beam=ref.GetEntity();
			if(beam && beam->spawnArgs.GetBool("rp_search")) {
				beam->SetOrigin(at+axis[0]*2.7f);
				beam->SetAxis(idAngles(s.GetBool("rp_hold_muzzle")?38.f:9.f,0,0).ToMat3()*axis);
				beam->UpdateVisuals();beam->Present();
			}
		} else if(s.FindKey("rp_lens"))Retire(s,"rp_lens");
	}
	if(now<s.GetInt("rp_gear_tick"))return;
	s.SetInt("rp_gear_tick",now+24);
	const int sip=now-s.GetInt("rp_sip_at","-9000");
	if(sip>=0 && sip<2340 && s.FindKey("rp_seated")) {
		idVec3 palm;
		const jointHandle_t hand=g.GetAnimator()->GetJointHandle("Lhand");
		if(hand>=0 && g.GetJointWorldTransform(hand,now,palm,joint)) {
			const float tilt=idMath::ClampFloat(0,1,Min(sip-740,1530-sip)/272.f);
			Attach(g,"rp_mug","models/reprisal/station/mocha.ase",palm+g.viewAxis[0]*1.1f-g.viewAxis[1]*1.4f-up*2,
			       idAngles(-29*tilt,0,0).ToMat3()*g.viewAxis);
		}
	} else if(s.FindKey("rp_mug"))Retire(s,"rp_mug");
}

