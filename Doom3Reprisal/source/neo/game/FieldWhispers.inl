// A voice around the next corner. No trigger activation, AI sound alert,
// radio replacement, global channel or persistent looping emitter.
bool EchoDemon(idPlayer &p,const idVec3 &source,int owner,bool occluded) {
	if ( !Playing(&p) || p.objectiveSystemOpen || p.noclip || p.fl.notarget ||
	     gameLocal.time<p.spawnArgs.GetInt("rp_pda_voice_end") ) return false;
	const idVec3 ear=p.GetEyePosition();
	idVec3 dir=source-ear;
	const float range=dir.Normalize();
	if ( range<62 ) return false;
	idDict &story=gameLocal.world->spawnArgs;
	const int index=Max(0,story.GetInt("rp_omen_index"));
	const char *const sounds[]={"rp_omen_death","rp_omen_help","rp_omen_life"};
	// Keep scripted whispers intact. Alternate environmental accents only
	// at the existing occluded, quiet locations, once per ambient slot.
	const int accent=story.GetInt("rp_hall_accent");
	const bool distant=!owner && occluded;
	const bool mars=distant && idStr::FindText(gameLocal.GetMapName(),"hell",false)<0 &&
		idStr::FindText(gameLocal.GetMapName(),"mars_city1",false)<0;
	const bool salvo=mars && (accent%5==3 || (accent%5==0 && !story.GetBool("rp_radio_intro")));
	const bool radio=salvo && CampaignHordes::MarineRadioAllowed() && !story.GetBool("rp_radio_skip");
	const bool roar=distant && accent%5==1;
	const idSoundShader *s=declManager->FindSound(salvo?"rp_hall_round":roar?"rp_hall_roar":sounds[index%3],false);
	if ( !s ) return false;
	// Place the voice on our side of the obstruction. The source remains
	// at a fixed point in the world when the listener turns away.
	dir.z=idMath::ClampFloat(-.18f,.18f,dir.z);
	dir.Normalize();
	trace_t tr;
	gameLocal.clip.TracePoint(tr,ear,ear+dir*Min(174.f,range),MASK_SOLID,&p);
	if ( (tr.endpos-ear).LengthSqr()<Square(42.f) ) return false;
	idDict a;
	a.SetVector("origin",tr.endpos-dir*8);
	if ( owner ) a.SetInt("reprisal_test_desk",owner);
	idEntity *e=gameLocal.SpawnEntityType(idStaticEntity::Type,&a);
	if ( !e ) return false;
	int ms=0;
	const bool played=e->StartSoundShader(s,SND_CHANNEL_BODY,0,false,&ms);
	e->PostEventMS(&EV_Remove,played?(radio?8200:idMath::ClampInt(4400,8500,ms+280)):0);
	if ( !played ) return false;
	if ( salvo ) {
		e->PostEventMS(&EV_StartSoundShader,116,"rp_hall_round",int(SND_CHANNEL_BODY2));
		e->PostEventMS(&EV_StartSoundShader,267,"rp_hall_round",int(SND_CHANNEL_BODY3));
		story.SetBool("rp_radio_intro",true);
		story.SetBool("rp_radio_skip",radio);
		e->PostEventMS(&EV_StartSoundShader,455,radio?"rp_hall_radio":"rp_hall_roar",int(SND_CHANNEL_BODY));
		if ( !radio ) {
			e->PostEventMS(&EV_StartSoundShader,577,"rp_hall_round",int(SND_CHANNEL_BODY2));
			e->PostEventMS(&EV_StartSoundShader,690,"rp_hall_round",int(SND_CHANNEL_BODY3));
			e->PostEventMS(&EV_StopSound,795,int(SND_CHANNEL_ANY),0);
		}
	}
	if ( !salvo && !roar ) story.SetInt("rp_omen_index",(index+1)%3);
	if ( distant ) story.SetInt("rp_hall_accent",(accent+1)%5);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Whisper %s at %s duration %d\n",s->GetName(),e->GetPhysics()->GetOrigin().ToString(1),ms);
	return true;
}

// The index is built once on level load and contains map names, not pointers.
// Resolve at most a small slice in each tick even in maps with many actors.
static void ApproachingDemons(idPlayer &p) {
	const int now=gameLocal.time;
	omenTick=now+615;
	idDict &story=gameLocal.world->spawnArgs;
	if ( !Playing(&p) || p.objectiveSystemOpen || p.noclip || p.fl.notarget || story.GetBool("no_Weapons") ||
	     story.FindKey("reprisal_hush_action") || now<story.GetInt("rp_omen_due") || now<story.GetInt("reprisal_hush_due") ||
	     now<p.spawnArgs.GetInt("rp_pda_voice_end") || now<p.spawnArgs.GetInt("rp_voice_after") || now<p.spawnArgs.GetInt("rp_radio_end") ||
	     now<p.lastDmgTime+8600 ) return;
	const idVec3 eye=p.GetEyePosition();
	if ( !story.FindKey("rp_omen_walk") ) {
		story.SetVector("rp_omen_walk",eye);
		story.SetInt("rp_omen_due",now+4200);
		return;
	}
	if ( (story.GetVector("rp_omen_walk")-eye).LengthSqr()<Square(104.f) ) return;
	const idVec3 ahead=p.viewAngles.ToForward();
	for ( int i=0;i<Min(10,omens.Num());++i ) {
		omenCursor=(omenCursor+1)%omens.Num();
		idEntity *e=gameLocal.FindEntity(omens[omenCursor]);
		if ( !e || e->health<=0 || !e->IsType(idAI::Type) || e->IsHidden() || e->cinematic || e->GetBindMaster() ||
		     e->spawnArgs.GetBool("rp_omen_used") || static_cast<idAI*>(e)->GetEnemy() ) continue;
		const idVec3 at=e->GetPhysics()->GetOrigin()+idVec3(0,0,49);
		idVec3 dir=at-eye;
		const float range=dir.Normalize();
		if ( range<218 || range>714 || dir*ahead<.22f || idMath::Fabs(at.z-eye.z)>118 ) continue;
		trace_t tr;
		if ( !gameLocal.clip.TracePoint(tr,eye,at,MASK_OPAQUE,&p) || tr.fraction*range<54.f ) continue;
		for ( idEntity *other=gameLocal.activeEntities.Next();other;other=other->activeNode.Next() ) {
			if ( other->health>0 && other->IsType(idAI::Type) && !other->IsHidden() && !other->fl.isDormant &&
			     static_cast<idAI*>(other)->GetEnemy()==&p && (other->GetPhysics()->GetOrigin()-eye).LengthSqr()<Square(1000.f) ) {
				story.SetInt("rp_omen_due",now+9700); return;
			}
		}
		if ( !EchoDemon(p,at,0,true) ) return;
		e->spawnArgs.SetBool("rp_omen_used",true);
		story.SetVector("rp_omen_walk",eye);
		story.SetInt("rp_omen_due",now+54000+now%12100);
		story.SetInt("reprisal_hush_due",now+10500);
		return;
	}
}
