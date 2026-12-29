// Lab pairs and individual campaign low-cover bursts. Keep the current
// stage, timings and peer spawn ID in the save.
void idAI::ReleaseRifleCover(bool resume) {
	const int now=gameLocal.time;
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Rifle %d release %d breach=%d\n",spawnArgs.GetInt("reprisal_guard"),now,spawnArgs.GetBool("rp_breach"));
	const bool active=spawnArgs.GetInt("rp_stage")!=0;
	spawnArgs.Delete("reprisal_guard");
	spawnArgs.Delete("rp_stage");
	spawnArgs.Delete("rp_brace");
	spawnArgs.Delete("rp_reload");
	spawnArgs.Delete("rp_blind_only");
	spawnArgs.Delete("rp_blind");
	spawnArgs.Delete("rp_sprint");
	const bool withdrawing=spawnArgs.FindKey("rp_back")!=NULL;
	spawnArgs.Delete("rp_back");
	spawnArgs.Delete("rp_switch");
	spawnArgs.Delete("rp_hit");
	spawnArgs.Delete("rp_seen");
	spawnArgs.Delete("rp_goal");
	spawnArgs.Delete("rp_go_at");
	spawnArgs.Delete("rp_corner");
	spawnArgs.Delete("rp_withdraw");
	spawnArgs.Delete("rp_used");
	if ( resume && active && health>0 && !AttackInterrupted() && move.moveType==MOVETYPE_ANIM ) {
		animator.Clear(ANIMCHANNEL_ALL,now,125);
		if ( withdrawing ) {
			animator.Clear(ANIMCHANNEL_LEGS,now,125);
			animator.Clear(ANIMCHANNEL_TORSO,now,125);
		}
		if ( state && StandardZSecCombat(state) ) ResumeZSecCombat();
	}
}

void idAI::RifleCoverStage(int stage) {
	const int now=gameLocal.time;
	const bool left=spawnArgs.GetBool("rp_left");
	const bool urgent=now<spawnArgs.GetInt("rp_brace","-1000")+570;
	const char *action=NULL;
	bool cycle=false;
	float rate=1.f;
	int hold=0;
	switch ( stage ) {
	case RP_COVER_BLIND:
		action="crouch_range_attack_aim"; cycle=true; hold=1450;
		spawnArgs.SetInt("rp_blind",now);
		spawnArgs.SetInt("rp_trigger",now+500);
		spawnArgs.SetInt("rp_blind_ready",now+5380);
		spawnArgs.SetFloat("rp_sweep",0.f);
		SquadCall("enpro_fire_fire");
		break;
	case RP_COVER_SHIFT:
		action="run"; cycle=true; hold=1730;
		if ( spawnArgs.GetBool("rp_blind_only") ) hold=450+int(5.8f*(spawnArgs.GetVector("rp_goal")-physicsObj.GetOrigin()).Length());
		spawnArgs.SetInt("rp_sprint",now);
		spawnArgs.SetVector("rp_start",physicsObj.GetOrigin());
		SquadCall(spawnArgs.GetFloat("rp_corner")>0?"enpro_moving_right":"enpro_swinging_left");
		break;
	case RP_COVER_RETREAT:
		action="walk"; cycle=true; hold=1870;
		spawnArgs.SetInt("rp_back",now);
		spawnArgs.SetInt("rp_trigger",now+270);
		spawnArgs.SetVector("rp_start",physicsObj.GetOrigin());
		SquadCall("enpro_watch_yourself");
		break;
	case RP_COVER_DOWN:
		action="crouch_range_attack";
		rate=urgent?1.52f:1.16f;
		break;
	case RP_COVER_LOW:
		action="crouch_range_attack_aim"; cycle=true;
		hold=urgent?545:315;
		if ( spawnArgs.GetBool("rp_second") ) { hold=1640; spawnArgs.Delete("rp_second"); }
		break;
	case RP_COVER_UP:
		action="crouch_range_attack_end"; rate=1.36f;
		break;
	case RP_COVER_OUT:
		action=left?"stepoutleft_out":"stepoutright_out";
		break;
	case RP_COVER_BURST:
		action=left?"stepoutleft_fire":"stepoutright_fire";
		spawnArgs.SetInt("rp_trigger",now+119);
		spawnArgs.SetInt("rp_before_burst",spawnArgs.GetInt("rp_used"));
		hold=756;
		break;
	case RP_COVER_IN:
		action=left?"stepoutleft_in":"stepoutright_in";
		rate=urgent?1.65f:1.13f;
		break;
	case RP_COVER_RELOAD:
		action="crouch_range_attack_aim"; cycle=true;
		hold=1500;
		spawnArgs.SetInt("rp_reload",now);
		StartSoundShader(declManager->FindSound("player_machinegun_reload",false),SND_CHANNEL_BODY,0,false,NULL);
		break;
	default:
		ReleaseRifleCover();
		return;
	}
	const int anim=animator.GetAnim(action);
	if ( !anim ) { ReleaseRifleCover(); return; }
	// Preserve the outgoing animation's motion during the transition. The
	// legs, rifle and barrel stay on the same timeline throughout the lean.
	if ( cycle ) animator.CycleAnim(ANIMCHANNEL_ALL,anim,now,85);
	else animator.PlayAnim(ANIMCHANNEL_ALL,anim,now,urgent?95:72);
	if ( stage==RP_COVER_RETREAT ) {
		animator.CycleAnim(ANIMCHANNEL_LEGS,anim,now,135);
		animator.CycleAnim(ANIMCHANNEL_TORSO,animator.GetAnim("range_attack_loop"),now,162);
		animator.CurrentAnim(ANIMCHANNEL_LEGS)->AllowFrameCommands(false);
		animator.CurrentAnim(ANIMCHANNEL_TORSO)->AllowFrameCommands(false);
	}
	idAnimBlend *blend=animator.CurrentAnim(ANIMCHANNEL_ALL);
	blend->AllowFrameCommands(false);
	if ( rate!=1.f ) blend->SetPlaybackRate(now,rate);
	if ( !hold ) hold=Max(120,(int)(animator.AnimLength(anim)/rate)-24);
	spawnArgs.SetInt("rp_stage",stage);
	spawnArgs.SetInt("rp_until",now+hold);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Rifle %d %s %d at %d hold %d mag %d\n",
		spawnArgs.GetInt("reprisal_guard"),action,stage,now,hold,spawnArgs.GetInt("rp_used"));
}

bool idAI::UpdateRifleCover() {
	const int now=gameLocal.time;
	idPlayer *p=gameLocal.GetLocalPlayer();
	const int stage=spawnArgs.GetInt("rp_stage");
	if ( !p || p->health<=0 || p->IsHidden() || p->fl.notarget || gameLocal.inCinematic || health<=0 || IsHidden() ||
	     !IsCampaignSMGGuard() || move.moveType!=MOVETYPE_ANIM || AttackInterrupted() || (AI_PAIN && !spawnArgs.GetBool("rp_withdraw")) ||
	     (spawnArgs.GetBool("rp_breach") && !spawnArgs.FindKey("rp_goal")) || (stage && enemy.GetEntity()!=p) ||
	     (p->GetPhysics()->GetOrigin()-physicsObj.GetOrigin()).LengthSqr()<Square(142.f) ) {
		ReleaseRifleCover();
		return false;
	}
	if ( !stage ) {
		if ( enemy.GetEntity()!=p ) SetEnemy(p);
		StopMove(MOVE_STATUS_DONE);
		SetWaitState("");
		animator.ClearAllAnims(now,95);
		const bool second=spawnArgs.GetInt("reprisal_guard")==2;
		spawnArgs.SetBool("rp_second",second);
		spawnArgs.SetBool("rp_left",!second);
		spawnArgs.SetInt("rp_lost",now+7300);
		RifleCoverStage(RP_COVER_DOWN);
	} else if ( stage==RP_COVER_SHIFT || stage==RP_COVER_RETREAT ) {
		return FieldCoverMove(*p,stage);
	} else {
		idEntityPtr<idEntity> ref;
		ref.SetSpawnId(spawnArgs.GetInt("rp_peer"));
		const idEntity *mate=ref.GetEntity();
		const int other=mate && mate->health>0 && !mate->IsHidden()?mate->spawnArgs.GetInt("rp_stage"):0;
		const bool due=now>=spawnArgs.GetInt("rp_until");
		if ( now>spawnArgs.GetInt("rp_lost") ||
		     idMath::Fabs(idMath::AngleDelta((p->GetEyePosition()-physicsObj.GetOrigin()).ToYaw(),current_yaw))>35.f ) {
			ReleaseRifleCover();
			return false;
		}
		if ( spawnArgs.FindKey("rp_hit") ) {
			spawnArgs.Delete("rp_hit");
			spawnArgs.SetInt("rp_brace",now);
			spawnArgs.SetBool("rp_switch",true);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Rifle %d suppressed %d\n",spawnArgs.GetInt("reprisal_guard"),now);
		}
		const bool react=spawnArgs.GetBool("rp_switch");
		const bool single=spawnArgs.GetBool("rp_blind_only");
		if ( !single && stage!=RP_COVER_BLIND && now>=spawnArgs.GetInt("rp_scan") ) {
			spawnArgs.SetInt("rp_scan",now+224);
			// A glimpse from a standing pose or an actual firing position,
			// never a live read of the target once the weapon is held high.
			if ( (stage==RP_COVER_UP || stage==RP_COVER_OUT || stage==RP_COVER_IN || stage==RP_COVER_BURST || stage==RP_COVER_DOWN) &&
			     AI_ENEMY_VISIBLE && AI_ENEMY_IN_FOV ) {
				spawnArgs.SetInt("rp_seen",now);
				spawnArgs.SetVector("rp_memory",p->GetEyePosition()-idVec3(0,0,9));
			}
		}
		const bool moving=other==RP_COVER_SHIFT || other==RP_COVER_RETREAT;
		const bool breach=spawnArgs.GetBool("rp_breach");
		if ( AI_PAIN && spawnArgs.GetBool("rp_withdraw") ) spawnArgs.SetInt("rp_go_at",now);
		if ( spawnArgs.FindKey("rp_goal") && (breach || (now>=spawnArgs.GetInt("rp_go_at","2147483647") && stage==RP_COVER_LOW)) &&
		     stage!=RP_COVER_RELOAD && stage!=RP_COVER_BLIND && (breach || (!moving && other!=RP_COVER_RELOAD)) ) {
			const bool back=spawnArgs.GetBool("rp_withdraw");
			spawnArgs.Delete("rp_breach");
			spawnArgs.Delete("rp_switch");
			spawnArgs.SetInt("rp_lost",now+5700);
			if ( mate && other && !moving ) {
				idEntity *cover=ref.GetEntity();
				cover->spawnArgs.SetInt("rp_assist",now+1860);
				if ( other==RP_COVER_LOW ) cover->spawnArgs.SetInt("rp_until",now);
			}
			RifleCoverStage(back?RP_COVER_RETREAT:RP_COVER_SHIFT);
			return true;
		}
		switch ( stage ) {
		case RP_COVER_BLIND: {
			const int age=now-spawnArgs.GetInt("rp_blind");
			animator.ForceUpdate();
			UpdateVisuals();
			if ( due ) {
				spawnArgs.Delete("rp_blind");
				if ( single ) {
					if ( UnderRiflePressure(*p,physicsObj.GetOrigin(),now) && PlanFieldExit(*p,spawnArgs.GetVector("rp_memory")) ) {
						RifleCoverStage(RP_COVER_SHIFT);
						return true;
					}
					ReleaseRifleCover(); return false;
				}
				RifleCoverStage(RP_COVER_LOW);
			} else if ( now>=spawnArgs.GetInt("rp_trigger") && age<990 && spawnArgs.GetInt("rp_used")<15 ) {
				spawnArgs.SetInt("rp_trigger",now+152);
				spawnArgs.SetFloat("rp_sweep",idMath::Sin(age*.018f)*6.f);
				if ( LaunchProjectile("barrel",p,true) ) {
					spawnArgs.SetInt("rp_used",spawnArgs.GetInt("rp_used")+1);
					spawnArgs.SetInt("rp_kick",now);
					spawnArgs.SetInt("rp_lost",now+6300);
				}
			}
			break;
		}
		case RP_COVER_DOWN:
			if ( due ) RifleCoverStage(RP_COVER_LOW);
			break;
		case RP_COVER_LOW: {
			// A nearly finished burst is not covering fire. Wait for the
			// next peek instead of changing magazines as the partner ducks.
			const bool handoff=other!=RP_COVER_IN && other!=RP_COVER_RELOAD &&
				(other!=RP_COVER_BURST || (mate->spawnArgs.GetInt("rp_until")>now+350 &&
				 mate->spawnArgs.GetInt("rp_used")<13));
			const bool assist=now<spawnArgs.GetInt("rp_assist");
			const bool blind=single || (now>=spawnArgs.GetInt("rp_blind_ready") && !moving && !assist &&
				(react || (due && spawnArgs.GetBool("rp_overhead"))) && other!=RP_COVER_BLIND &&
				now-spawnArgs.GetInt("rp_seen","-6000")<3400 && spawnArgs.GetInt("rp_used")<=11);
			if ( blind ) {
				spawnArgs.Delete("rp_switch");
				spawnArgs.SetBool("rp_left",!spawnArgs.GetBool("rp_left"));
				RifleCoverStage(RP_COVER_BLIND);
			} else if ( react ) {
				spawnArgs.SetInt("rp_until",Max(spawnArgs.GetInt("rp_until"),now+410));
				spawnArgs.Delete("rp_switch");
				spawnArgs.SetBool("rp_left",!spawnArgs.GetBool("rp_left"));
			} else if ( spawnArgs.GetInt("rp_used")>=15 ) {
				// With no rounds left, stay low until the partner finishes.
				if ( handoff ) RifleCoverStage(RP_COVER_RELOAD);
			} else if ( !assist && !moving && other && other!=RP_COVER_RELOAD && spawnArgs.GetInt("rp_used")>=8 &&
			            mate->spawnArgs.GetInt("rp_used")>=4 && mate->spawnArgs.GetInt("rp_used")<=10 ) {
				// Reload early while the partner still has a full burst.
				// A blocked shot or an interrupted volley must not sync the magazines.
				if ( handoff ) RifleCoverStage(RP_COVER_RELOAD);
			} else if ( (due || assist || moving || other==RP_COVER_RELOAD) && other!=RP_COVER_UP && other!=RP_COVER_OUT ) {
				RifleCoverStage(RP_COVER_UP);
			}
			break;
		}
		case RP_COVER_UP:
			if ( react ) RifleCoverStage(RP_COVER_DOWN);
			else if ( due ) {
				// Test the exposed edge once per lean. These are inset from
				// the two measured barrel poses. LaunchProjectile still tests
				// the real animated barrel and final spread on each round.
				auto edgeOpen=[&](bool left) {
					const idVec3 src=physicsObj.GetOrigin()+idVec3(29,left?16.f:-28.f,50)*viewAxis;
					idVec3 to=p->GetEyePosition()-src;
					to.Normalize();
					trace_t hit;
					gameLocal.clip.TracePoint(hit,src,src+to*58.f,MASK_SHOT_BOUNDINGBOX,this);
					return hit.fraction>=1.f;
				};
				const bool left=spawnArgs.GetBool("rp_left");
				if ( !edgeOpen(left) && edgeOpen(!left) ) spawnArgs.SetBool("rp_left",!left);
				RifleCoverStage(RP_COVER_OUT);
			}
			break;
		case RP_COVER_OUT:
			if ( due ) RifleCoverStage(react?RP_COVER_IN:RP_COVER_BURST);
			break;
		case RP_COVER_BURST:
			if ( react || due || spawnArgs.GetInt("rp_used")>=15 ) {
				// A blocked muzzle gets a real try at the opposite edge.
				if ( !react && spawnArgs.GetInt("rp_before_burst")==spawnArgs.GetInt("rp_used") )
					spawnArgs.SetBool("rp_switch",true);
				RifleCoverStage(RP_COVER_IN);
			} else if ( now>=spawnArgs.GetInt("rp_trigger") ) {
				spawnArgs.SetInt("rp_trigger",now+120);
				if ( LaunchProjectile("barrel",p,true) ) {
					spawnArgs.SetInt("rp_used",spawnArgs.GetInt("rp_used")+1);
					spawnArgs.SetInt("rp_lost",now+6300);
					spawnArgs.SetInt("rp_seen",now);
					spawnArgs.SetVector("rp_memory",p->GetEyePosition()-idVec3(0,0,9));
				}
			}
			break;
		case RP_COVER_IN:
			if ( due ) RifleCoverStage(RP_COVER_DOWN);
			break;
		case RP_COVER_RELOAD:
			if ( due ) {
				spawnArgs.Delete("rp_reload");
				spawnArgs.SetInt("rp_used",0);
				RifleCoverStage(RP_COVER_LOW);
			}
			break;
		default:
			ReleaseRifleCover();
			return false;
		}
		if ( stage==RP_COVER_RELOAD || now<spawnArgs.GetInt("rp_brace","-1000")+650 ) {
			animator.ForceUpdate();
			UpdateVisuals();
		}
	}
	physicsObj.SetDelta(vec3_origin);
	physicsObj.ForceDeltaMove(false);
	RunPhysics();
	AI_ONGROUND=physicsObj.OnGround();
	AI_HIT_ENEMY=false;
	return true;
}
