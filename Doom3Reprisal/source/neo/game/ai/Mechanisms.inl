// Damage to hardware is independent of gore and uses the existing actor save dictionary.
// Socket order is left/right pod, left/right cannon, left/right hydraulic stump.
namespace {
const char *const ventJoints[]={"l_gun","r_gun","Lloarm","Rloarm","Lupleg","Rupleg"};
const char *const ventKeys[]={"reprisal_vent_l","reprisal_vent_r","reprisal_vent_lc","reprisal_vent_rc","reprisal_vent_lh","reprisal_vent_rh"};
}

void idAI::BreakMechanism( int socket, const idVec3 &point, idPlayer *player, bool loaded ) {
	if ( gameLocal.isMultiplayer || socket<0 || socket>=6 ) return;
	const int now=gameLocal.time;
	spawnArgs.SetInt(ventKeys[socket],now+6300);
	spawnArgs.SetInt("reprisal_vent_next",now);
	if ( !loaded ) return;
	idVec3 origin=point; idMat3 axis;
	const jointHandle_t j=animator.GetJointHandle(ventJoints[socket]);
	idVec3 mount;
	if ( j!=INVALID_JOINT && GetJointWorldTransform(j,now,mount,axis) )
		origin.Lerp(mount,point,socket<2?.37f:.67f);
	if ( socket==2 || socket==3 ) {
		const jointHandle_t port=animator.GetJointHandle(socket==2?"Lmissile":"Rmissile");
		idVec3 muzzle;
		if ( port!=INVALID_JOINT && GetJointWorldTransform(port,now,muzzle,axis) ) origin.Lerp(point,muzzle,.67f);
	}
	const idVec3 out=viewAxis[1]*(socket%2?-1.f:1.f);
	const idMat3 spray=(out+idVec3(0,0,.4f)).ToMat3();
	// Full-size rocket smoke clips across the player's eyes at grappling distance.
	const bool grapple=!player && spawnArgs.FindKey("reprisal_pair_move");
	idEntityFx::StartFx(grapple?"fx/reprisal_close_breech":"fx/reprisal_breech_burst",&origin,&spray,NULL,false);
	StartSoundShader(declManager->FindSound(socket<2?"monster_demon_revenant_rocket_explode":"monster_demon_imp_fireball_explode"),SND_CHANNEL_BODY3,0,false,NULL);
	spawnArgs.SetInt("reprisal_rupture_ms",now);
	spawnArgs.SetInt("reprisal_rupture_socket",socket);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Breech burst %s socket %d at %s\n",GetName(),socket,origin.ToString(1));
	// Direct damage only. A radius query here would hit the sibling pod or
	// detonate other projectiles during their own collision callback.
	if ( player && health>0 ) Damage(player,player,-out,socket<2?"damage_RevRocket":"damage_mancubusblast",socket<2?5.f:4.f,INVALID_JOINT);
}

void idAI::VentMechanisms() {
	const int now=gameLocal.time;
	if ( now<spawnArgs.GetInt("reprisal_vent_next") ) return;
	const bool visible=!IsHidden() && !gameLocal.inCinematic && gameLocal.GetLocalPlayer() &&
		(gameLocal.GetLocalPlayer()->GetPhysics()->GetOrigin()-GetPhysics()->GetOrigin()).LengthSqr()<Square(1100.f);
	bool live=false;
	for ( int i=0;i<6;++i ) {
		int end;
		if ( !spawnArgs.GetInt(ventKeys[i],"0",end) ) continue;
		if ( now>=end ) { spawnArgs.Delete(ventKeys[i]); continue; }
		live=true;
		if ( !visible ) continue;
		const jointHandle_t j=animator.GetJointHandle(ventJoints[i]);
		idVec3 point; idMat3 axis;
		if ( j==INVALID_JOINT || !GetJointWorldTransform(j,now,point,axis) ) continue;
		const bool hot=end-now>3750;
		const int seed=entityNumber*37+i*83+now/196;
		const char *effect=hot && (seed%4==0) ? "reprisal_phase_sparks" : "reprisal_phase_smoke";
		const idDeclParticle *p=static_cast<const idDeclParticle*>(declManager->FindType(DECL_PARTICLE,effect,false));
		if ( p ) gameLocal.smokeParticles->EmitSmoke(p,now,idRandom(seed).RandomFloat(),point,mat3_identity);
	}
	if ( live ) spawnArgs.SetInt("reprisal_vent_next",now+196);
	else spawnArgs.Delete("reprisal_vent_next");
	if ( now-spawnArgs.GetInt("reprisal_rupture_ms")>640 ) {
		spawnArgs.Delete("reprisal_rupture_ms");
		spawnArgs.Delete("reprisal_rupture_socket");
	}
}

void idAI::HookGuardPlate( const idVec3 &forward ) {
	if ( health<=0 || spawnArgs.GetBool("reprisal_plate_gone") || gameLocal.isMultiplayer ||
	     idStr::Icmp(spawnArgs.GetString("model"),"model_monster_zsec_shield") ) return;
	const jointHandle_t shield=animator.GetJointHandle("shield");
	idVec3 p;
	idMat3 axis;
	if ( shield==INVALID_JOINT || !GetJointWorldTransform(shield,gameLocal.time,p,axis) ) return;
	trace_t contact={};
	contact.c.id=JOINT_HANDLE_TO_CLIPMODEL_ID(shield);
	contact.c.point=p;
	if ( !HitGuardPlate(contact,forward,"damage_reprisal_fireaxe",4.f) || !spawnArgs.GetBool("reprisal_plate_gone") ) return;
	// HitGuardPlate owns the skin, damage groups and death-drop suppression.
	// Keep the cached item key for pool reuse, and throw the actual prop.
	const char *item=spawnArgs.GetString("reprisal_plate_item");
	if ( !*item || !gameLocal.FindEntityDef(item,false) ) return;
	const idVec3 up(0,0,1);
	idEntity *plate=idMoveableItem::DropItem(item,p,axis,up.Cross(forward)*184.f-forward*24.f+up*83.f,1000,9500);
	if ( !plate ) return;
	plate->GetPhysics()->SetAngularVelocity(forward*5.f+up*3.1f);
	if ( spawnArgs.FindKey("reprisal_test_desk") )
		plate->spawnArgs.SetInt("reprisal_test_desk",spawnArgs.GetInt("reprisal_test_desk"));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Guard plate hooked %s\n",GetName());
}

bool idAI::HitGuardPlate( const trace_t &hit, const idVec3 &dir, const char *damageName, float scale ) {
	if ( gameLocal.isMultiplayer || health<=0 || gameLocal.inCinematic || num_cinematics || !fl.takedamage ||
		 idStr::Icmp(spawnArgs.GetString("model"),"model_monster_zsec_shield") ||
		 spawnArgs.GetBool("reprisal_plate_gone") || !damageName || !*damageName ) return false;
	const int joint=CLIPMODEL_ID_TO_JOINT_HANDLE(hit.c.id);
	if ( idStr::Icmp(GetDamageGroup(joint),"shield") && (!hit.c.material ||
	     !strstr(hit.c.material->GetName(),"/zsheild")) ) return false;
	const idDict *def=gameLocal.FindEntityDefDict(damageName,false);
	const int damage=def?int(def->GetInt("damage")*scale):0;
	if ( damage<=0 ) return false;
	const int stress=spawnArgs.GetInt("reprisal_plate_stress")+damage;
	const int stage=stress>=144 ? 3 : stress>=72 ? 2 : 1;
	spawnArgs.SetInt("reprisal_plate_stress",stress);
	if ( stage!=spawnArgs.GetInt("reprisal_plate_stage") ) {
		spawnArgs.SetInt("reprisal_plate_stage",stage);
		SetSkin(declManager->FindSkin(va("skins/reprisal/guard_damage%d",stage)));
		UpdateVisuals();
		if ( stage==3 ) {
			spawnArgs.SetBool("reprisal_plate_gone",true);
			if ( spawnArgs.FindKey("def_dropDeathItem10") )
				spawnArgs.Set("reprisal_plate_item",spawnArgs.GetString("def_dropDeathItem10"));
			spawnArgs.Delete("def_dropDeathItem10");
			if ( spawnArgs.FindKey("reprisal_pair_peer") ) ReleaseShieldPair();
			if ( !combatReactUntil ) StartCombatReaction("pain_left_arm",470);
			idMat3 axis=(-dir).ToMat3();
			idEntityFx::StartFx("fx/remake_launcher_hit",&hit.c.point,&axis,NULL,false);
			if ( idStr::Icmp(damageName,"damage_reprisal_fireaxe") ) corpseGore::ReleaseGuardArmor(*this,hit.c.point+idVec3(0,0,14),dir);
		}
		StartSoundShader(declManager->FindSound(stage==3?"remake_launcher_break":"remake_launcher_hit"),SND_CHANNEL_ITEM,0,false,NULL);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Guard visor %s stage %d at %d\n",GetName(),stage,stress);
	}
	return true;
}

bool idAI::CannonPrimed( bool right ) {
	if ( health<=0 || AttackInterrupted() || spawnArgs.FindKey("reprisal_broken_cannon") || num_cinematics || gameLocal.inCinematic ) return false;
	for ( int i=0;i<2;++i ) {
		const idAnimBlend *blend=animator.CurrentAnim(i?ANIMCHANNEL_ALL:ANIMCHANNEL_TORSO);
		if ( !blend || !blend->Anim() || blend->IsDone(gameLocal.time) || blend->GetFinalWeight()<=0 ) continue;
		if ( blend->Anim()->MissileAhead(blend->GetFrameNumber(gameLocal.time),8,right?"Rmissile":"Lmissile") ) return true;
	}
	return false;
}

void idAI::FireCapturedPod( idPlayer *player ) {
	const int pod=spawnArgs.GetInt("reprisal_pair_tube","-1");
	if ( pod<0 || pod>1 || !hasLaunchers || podHP[pod]<=0 || !player || health<=0 ) return;
	idVec3 muzzle; idMat3 axis;
	if ( !GetJointWorldTransform(podJoint[pod],gameLocal.time,muzzle,axis) ) return;
	podHP[pod]=0;
	spawnArgs.SetInt(podIntegrityKeys[pod],0);
	SetLauncherWarning(pod,0);
	corpseGore::DropLauncher(this,1<<pod,viewAxis[1]*(pod?-1.f:1.f));
	renderEntity.shaderParms[SHADERPARM_MD5_CORPSE_PARTS]=(!podHP[0]?1:0)|(!podHP[1]?2:0);
	UpdateVisuals();
	// The paired strike owns the lethal hit and the credit for it.
	BreakMechanism(pod,muzzle,NULL,true);
}
