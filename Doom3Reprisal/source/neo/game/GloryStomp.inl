// Reprisal: short, interruptible finishers on a grounded crawler or a staggered actor.
// The actor, player and original aim never teleport. The camera offset is render-only.
namespace {
const float STOMP_REACH = 18.f; // horizontal distance from the planted foot to the posed head
// A crawler stops to swipe at 54 units. Its head retracts to ~29 while
// striking and its claw can push the player sideways during the wind-up.
const float SWIPE_REACH = 31.f;
const char *const stompCounter = "reprisal_stomp_counter";
const char *const stompKey = "reprisal_stomp_target";
const char *const stompPoint = "reprisal_stomp_point";
const char *const stompFloor = "reprisal_stomp_floor";

bool StompVisible( idPlayer &player, idAI &actor, const idVec3 &point, float &floorZ, float reach ) {
	const idVec3 feet = player.GetPhysics()->GetOrigin();
	const idVec3 relative = point - feet;
	if ( relative.ToVec2().LengthSqr() > Square(reach) || relative.z < -2 || relative.z > 26 ) return false;
	trace_t sight;
	gameLocal.clip.TracePoint( sight, player.GetEyePosition(), point, MASK_SHOT_BOUNDINGBOX, &player );
	if ( sight.fraction < 1 && sight.c.entityNum != actor.entityNumber &&
	     (!actor.CorpseHead() || gameLocal.entities[sight.c.entityNum] != actor.CorpseHead()) ) return false;
	trace_t surface;
	gameLocal.clip.TracePoint( surface, point, point - idVec3(0,0,34), MASK_SOLID, &actor );
	if ( surface.fraction >= 1 || surface.c.normal.z < .65f || idMath::Fabs(surface.endpos.z-feet.z) > 10 ) return false;
	floorZ = surface.endpos.z;
	return true;
}

bool StompHeadJoint( idAI &actor, idVec3 &p, idMat3 &axis ) {
	jointHandle_t j = actor.GetAnimator()->GetJointHandle(actor.spawnArgs.GetString("head_joint","head"));
	if ( actor.spawnArgs.GetInt("reprisal_daze_kind")==idAI::GLORY_GUT ) j=actor.GetAnimator()->GetJointHandle("Belly");
	if ( !idStr::Icmp(actor.spawnArgs.GetString("scriptobject"),"monster_demon_maggot") )
		j=actor.GetAnimator()->GetJointHandle("Shoulders");
	if ( j == INVALID_JOINT ) j = actor.GetAnimator()->GetJointHandle( "head" );
	if ( j == INVALID_JOINT ) j = actor.GetAnimator()->GetJointHandle( "loneck" );
	if ( j == INVALID_JOINT ) j = actor.GetAnimator()->GetJointHandle( "neck" );
	if ( j == INVALID_JOINT ) j = actor.GetAnimator()->GetJointHandle( "chest" );
	return j != INVALID_JOINT && actor.GetJointWorldTransform( j, gameLocal.time, p, axis );
}

int GlorySide( idAI &actor, const idVec3 &feet ) {
	idVec2 toward = (feet-actor.GetPhysics()->GetOrigin()).ToVec2();
	idVec2 facing = actor.GetRenderEntity()->axis[0].ToVec2();
	if ( toward.Normalize()<.01f || facing.Normalize()<.01f ) return GLORY_FRONT;
	const float dot = facing*toward;
	if ( dot < -.58f ) return GLORY_REAR;
	if ( dot < .58f ) return facing.x*toward.y > facing.y*toward.x ? GLORY_LEFT : GLORY_RIGHT;
	return GLORY_FRONT;
}

bool GloryReach( idPlayer &player, idAI &actor, const idVec3 &target, int kind, bool committed = false, bool link = false ) {
	const idVec3 feet = player.GetPhysics()->GetOrigin();
	const idVec3 delta = target - player.GetEyePosition();
	if ( kind==idAI::GLORY_GUT || kind==idAI::GLORY_SNAP ) {
		const bool gut=kind==idAI::GLORY_GUT;
		const idVec3 hips=actor.GetPhysics()->GetOrigin()-feet;
		// Hull radii are 61 and 47. Also require a free line to the actual grip.
		if ( hips.ToVec2().LengthSqr()>Square((gut?100.f:86.f)+(committed?6.f:0.f)) ||
		     idMath::Fabs(hips.z)>24 || delta.ToVec2().LengthSqr()<Square(5.f) ||
		     delta.ToVec2().LengthSqr()>Square(committed?85.f:73.f) || idMath::Fabs(delta.z)>76 ) return false;
		trace_t check;
		gameLocal.clip.TracePoint(check,player.GetEyePosition(),target,MASK_SHOT_BOUNDINGBOX,&player);
		return check.fraction>=1.f || check.c.entityNum==actor.entityNumber;
	}
	if ( kind==idAI::GLORY_RIP ) kind=idAI::GLORY_IMP;
	if ( kind==idAI::GLORY_NECK ) kind=idAI::GLORY_ZOMBIE;
	if ( kind==idAI::GLORY_CLASH ) kind=idAI::GLORY_MAGGOT;
	// Allow a little head sway during the committed swing, never extra reach on input.
	if ( kind==idAI::GLORY_EYE || kind==idAI::GLORY_PINKY || kind==idAI::GLORY_REVENANT || kind==idAI::GLORY_KNEE ) {
		const float maxGap=kind==idAI::GLORY_PINKY ? 85.f : kind==idAI::GLORY_EYE ? 77.f : 61.f;
		if ( (actor.GetPhysics()->GetOrigin()-feet).ToVec2().LengthSqr()>Square(maxGap+(committed?5.f:0.f)) ||
		     delta.ToVec2().LengthSqr()>Square(kind==idAI::GLORY_PINKY?(committed?76.f:68.f):(committed?60.f:52.f)) ||
		     idMath::Fabs(delta.z)>(kind==idAI::GLORY_PINKY?68:(committed?60:50)) || delta.ToVec2().LengthSqr()<Square(3.f) ) return false;
		trace_t check;
		gameLocal.clip.TracePoint(check,player.GetEyePosition(),target,MASK_SHOT_BOUNDINGBOX,&player);
		return check.fraction>=1.f || check.c.entityNum==actor.entityNumber;
	}
	const bool low=kind==idAI::GLORY_SEATED;
	const bool pull=kind==idAI::GLORY_IMPALER;
	const bool twins=kind==idAI::GLORY_MAGGOT;
	if ( pull || twins ) {
		const idVec3 hips=actor.GetPhysics()->GetOrigin()-feet;
		// The tether stops at 62 units. It is not a ranged attack: check
		// the actual arrival, eye line and elevation again at contact.
		if ( hips.ToVec2().LengthSqr()>Square(pull?(committed?69.f:65.f):74.f) ||
		     idMath::Fabs(hips.z)>25.f || delta.ToVec2().LengthSqr()<Square(5.f) ||
		     delta.ToVec2().LengthSqr()>Square(pull?83.f:51.f) || idMath::Fabs(delta.z)>58.f ) return false;
		trace_t check;
		gameLocal.clip.TracePoint(check,player.GetEyePosition(),target,MASK_SHOT_BOUNDINGBOX,&player);
		return check.fraction>=1.f || check.c.entityNum==actor.entityNumber ||
			(actor.CorpseHead() && gameLocal.entities[check.c.entityNum]==actor.CorpseHead());
	}
	// A seated guard leans behind the standing hull. Measure the approach
	// at the planted hips and still require an unobstructed view of the head.
	const float dist=low ? (actor.GetPhysics()->GetOrigin()-feet).ToVec2().LengthSqr() : delta.LengthSqr();
	if ( low && delta.ToVec2().LengthSqr()>Square(committed ? 64.f : 60.f) ) return false;
	// Include the short, collision-swept slide caused by the bash itself.
	const bool pinned=actor.spawnArgs.GetInt("reprisal_pin_actor","-1")==gameLocal.GetSpawnId(&player);
	const bool follow=link || player.spawnArgs.GetInt("reprisal_link_only")==gameLocal.GetSpawnId(&actor) ||
	                   player.spawnArgs.GetInt("reprisal_link_contact")==gameLocal.GetSpawnId(&actor);
	const bool falling=committed && actor.spawnArgs.GetInt("rp_pair_action")==1 && actor.spawnArgs.FindKey("reprisal_pair_move");
	if ( dist > Square(falling ? 92.f : pinned ? 68.f : follow ? (committed?63.f:60.f) : committed ? 54.f : 50.f) || delta.ToVec2().LengthSqr() < Square(6.f) ||
	     (actor.GetPhysics()->GetOrigin()-feet).LengthSqr() > Square(64.f) ||
	     idMath::Fabs(delta.z) > (falling?72.f:low?51.f:36.f) ) return false;
	trace_t tr;
	gameLocal.clip.TracePoint(tr,player.GetEyePosition(),target,MASK_SHOT_BOUNDINGBOX,&player);
	return tr.fraction >= 1.f || tr.c.entityNum == actor.entityNumber ||
	       (actor.CorpseHead() && gameLocal.entities[tr.c.entityNum] == actor.CorpseHead());
}

// This is an input hint only. The X handler selects the target and
// validates it again, including visibility, on the actual contact frame.
bool ExecutionInReach( idPlayer &player ) {
	const idVec3 feet=player.GetPhysics()->GetOrigin(), eye=player.GetEyePosition();
	const idVec3 aim=player.viewAngles.ToForward();
	const idVec3 forward=idAngles(0,player.viewAngles.yaw,0).ToForward();
	idEntity *nearby[64];
	const int count=gameLocal.clip.EntitiesTouchingBounds(idBounds(feet).Expand(66.f),CONTENTS_BODY,nearby,64);
	for ( int i=0;i<count;++i ) {
		if ( !nearby[i]->IsType(idAI::Type) ) continue;
		idAI &actor=*static_cast<idAI*>(nearby[i]);
		if ( actor.team==player.team || !actor.spawnArgs.FindKey("reprisal_daze_kind") ) continue;
		const int kind=actor.GloryTarget();
		if ( kind!=idAI::GLORY_ZOMBIE && kind!=idAI::GLORY_ZSEC && kind!=idAI::GLORY_IMP ) continue;
		idVec3 head;
		if ( !corpseGore::GloryHeadPoint(actor,head) ) continue;
		if ( GlorySide(actor,feet)==GLORY_REAR ) head-=actor.GetRenderEntity()->axis[0]*4.f;
		idVec3 ray=head-eye;
		if ( (head-feet)*forward<3.f || ray.Normalize()<.01f || aim*ray<.80f ) continue;
		if ( GloryReach(player,actor,head,kind) ) return true;
	}
	return false;
}

// Last Stand checks the low wall on entry. Recheck behind the head: a
// full-height probe at the standing shoulder can miss this cover entirely.
idAI::backdrop_t BootSupport( idAI &actor, int kind, const idVec3 &feet, trace_t &face ) {
	const idVec3 toward=actor.GetPhysics()->GetOrigin()-feet;
	if ( kind!=idAI::GLORY_SEATED ) return actor.FindBackdrop(toward,face,true);
	idVec3 head;
	if ( !corpseGore::GloryHeadPoint(actor,head) ) return idAI::OPEN_SPACE;
	idVec3 back=-actor.GetRenderEntity()->axis[0];
	back.z=0;
	if ( back.Normalize()<.9f || toward*back<=0 ) return idAI::OPEN_SPACE;
	gameLocal.clip.TracePoint(face,head,head+back*34.f,MASK_SOLID,&actor);
	return face.fraction<1 && face.c.entityNum==ENTITYNUM_WORLD && face.c.normal*back<-.85f ?
		idAI::BACK_WALL : idAI::OPEN_SPACE;
}

// Pick the shin once, before the stagger pose reacts. Save the point in
// the kick's local frame so the reflected leg follows the same trajectory.
idVec3 LowKickTarget( idAI &victim, const idVec3 &feet, const idVec3 &head ) {
	const idMat3 local = idAngles(0,(head-feet).ToYaw(),0).ToMat3().Transpose();
	const int missing = victim.spawnArgs.GetInt("remake_sever_mask");
	for ( int i=0; i<2; ++i ) {
		if ( missing & ((8 | (1<<18)) << i) ) continue;
		const jointHandle_t j = victim.GetAnimator()->GetJointHandle(i ? "Rloleg" : "Lloleg");
		idVec3 knee; idMat3 axis;
		if ( j==INVALID_JOINT || !victim.GetJointWorldTransform(j,gameLocal.time,knee,axis) ) continue;
		const idVec3 shin = (knee-feet)*local;
		if ( shin.x>0 && shin.z>6 ) return shin-idVec3(0,0,5);
	}
	return idVec3((head-feet).ToVec2().Length(),-4,15);
}

int BootTiming( int style, int support ) {
	if ( style==idAI::GLORY_SEATED ) return 419;
	switch ( support ) {
		case idAI::BACK_RAIL: return 442;
		case idAI::BACK_STAIRS: return 384;
		case idAI::BACK_CORNER: return 455;
		case idAI::BACK_PANE: case idAI::BACK_CASE: return 395;
		case idAI::BACK_TABLE: case idAI::BACK_CRATE: return 432;
		default: return 407;
	}
}

void ReleaseGloryArm( idAnimator &rig, bool both=false ) {
	const char *bones[] = { "Ruparm", "Rloarm", "Rhand", "Luparm", "Lloarm", "Lhand" };
	for ( int i=0;i<(both?6:3);++i ) {
		const char *name=bones[i];
		const jointHandle_t j = rig.GetJointHandle(name);
		if ( j != INVALID_JOINT ) rig.ClearJoint(j);
	}
}
}

void idPlayer::ClearReelRequest() {
	spawnArgs.Delete("reprisal_finish_queue");
	spawnArgs.Delete("reprisal_finish_cast");
	spawnArgs.Delete("reprisal_finish_expiry");
}

void idPlayer::StartGloryStomp() {
	if (!(cvarSystem->GetCVarBool("g_allowFinishers") && cvarSystem->GetCVarInteger("g_campaignStyle")!=2)) return;
	if ( !CanMelee() || quickStart >= 0 || gameLocal.time < meleeEndTime || kickHoldStart >= 0 ||
	     noclip || !physicsObj.HasGroundContacts() || physicsObj.IsCrouching() || physicsObj.OnLadder() ||
	     physicsObj.GetGravityNormal().z > -.99f || ActiveGui() || GetBindMaster() ||
	     (weapon.GetEntity() && weapon.GetEntity()->IsReloading()) ) return;
	const idVec3 feet = physicsObj.GetOrigin(), eye = GetEyePosition();
	const idVec3 aim = viewAngles.ToForward();
	if ( !spawnArgs.FindKey(stompKey) ) spawnArgs.Delete("reprisal_link_contact");
	const bool unlocked = GloryKillsUnlocked();
	const bool armed = unlocked && currentWeapon == idealWeapon && weapon.GetEntity() && !weapon.GetEntity()->IsHidden() &&
		currentWeapon != weapon_pda && currentWeapon != weapon_soulcube;

	// Only the grounded head stomp is available before buying the perk.
	// An unrelated press stays silent and cannot queue a hook finisher.
	if ( !unlocked ) {
		ClearReelRequest();
		if ( aim.z > -.4f ) return;
	}

	// A buffered request belongs to a single live cast and spawn id. A
	// failed pull never transfers to another actor standing in front of us.
	const bool queued=spawnArgs.FindKey("reprisal_finish_queue")!=NULL;
	idAI *caught=NULL;
	if ( armed && !idStr::Icmp(spawnArgs.GetString(va("def_weapon%d",currentWeapon)),"weapon_shotgun_double") &&
	     HasWeaponModule("reprisal_doomstick_hook_owned") ) {
		const idDict &cast=weapon.GetEntity()->spawnArgs;
		const int serial=cast.GetInt("reprisal_hook_target");
		const int start=cast.GetInt("reprisal_hook_start");
		idEntityPtr<idEntity> ref;
		if ( serial && start && !cast.FindKey("reprisal_hook_return") && ref.SetSpawnId(serial) &&
		     ref.GetEntity() && ref.GetEntity()->IsType(idAI::Type) &&
		     (!queued || (serial==spawnArgs.GetInt("reprisal_finish_queue") && start==spawnArgs.GetInt("reprisal_finish_cast"))) ) {
			idAI *target=static_cast<idAI*>(ref.GetEntity());
			if ( target->team!=team && target->CanBeReeled() && !target->spawnArgs.GetBool("reprisal_hook_stop") ) {
				const idVec3 delta=target->GetPhysics()->GetOrigin()-feet;
				const bool traveled=target->spawnArgs.GetInt("reprisal_hook_combo_owner")==gameLocal.GetSpawnId(this) &&
					target->spawnArgs.GetInt("reprisal_hook_combo_until")>gameLocal.time &&
					target->spawnArgs.GetInt("reprisal_reel_pose")>=start;
				if ( cast.GetBool("reprisal_hook_latched") && traveled && delta.ToVec2().LengthSqr()<=Square(65.f) ) {
					caught=target;
				} else if ( gameLocal.time<=cast.GetInt("reprisal_hook_contact")+900 ) {
					spawnArgs.SetInt("reprisal_finish_queue",serial);
					spawnArgs.SetInt("reprisal_finish_cast",start);
					spawnArgs.SetInt("reprisal_finish_expiry",cast.GetInt("reprisal_hook_contact")+900);
					return;
				}
			}
		}
	}
	if ( queued ) {
		ClearReelRequest();
		if ( !caught ) return;
	}
	// One local broadphase query on the key press. Do not iterate the map each frame.
	idEntity *nearby[64];
	const int count = caught ? 1 : gameLocal.clip.EntitiesTouchingBounds( idBounds(feet).Expand(92), CONTENTS_BODY, nearby, 64 );
	if ( caught ) nearby[0]=caught;
	idAI *best = NULL;
	bool counterSwipe = false;
	float score = .80f, ground = 0;
	int style = idAI::GLORY_NONE;
	idVec3 point, offset;
	for ( int i = 0; i < count; ++i ) {
		if ( !nearby[i]->IsType(idAI::Type) ) continue;
		idAI &actor = *static_cast<idAI*>(nearby[i]);
		if ( actor.team == team ) continue;
		if ( spawnArgs.FindKey("reprisal_link_only") &&
		     gameLocal.GetSpawnId(&actor)!=spawnArgs.GetInt("reprisal_link_only") ) continue;
		if ( spawnArgs.GetBool("reprisal_pin_queued") && gameLocal.GetSpawnId(&actor)!=spawnArgs.GetInt("reprisal_pin_target") ) continue;
		const int kind = caught ? idAI::GLORY_IMPALER : armed ? actor.GloryTarget() : idAI::GLORY_NONE;
		if ( !kind && (aim.z > -.4f || !actor.CanBeStomped()) ) continue;
		idVec3 target, joint;
		idMat3 jointAxis;
		if ( !StompHeadJoint(actor,joint,jointAxis) ) continue;
		if ( kind==idAI::GLORY_EYE ) {
			// Center of the front eye quad in Head space, measured from the installed mesh.
			target=joint+idVec3(-7.625f,37.161f,-6.574f)*jointAxis;
		} else if ( kind==idAI::GLORY_PINKY ) {
			idVec3 chin; idMat3 axis;
			if ( !actor.GetJointWorldTransform(actor.GetAnimator()->GetJointHandle("Chin"),gameLocal.time,chin,axis) ) continue;
			target=chin+actor.GetRenderEntity()->axis[0]*2.f+idVec3(0,0,6);
		} else if ( kind==idAI::GLORY_GUT || kind==idAI::GLORY_SNAP ) {
			if ( GlorySide(actor,feet)!=GLORY_FRONT ) continue;
			target=joint+actor.GetRenderEntity()->axis[0]*(kind==idAI::GLORY_GUT?20.f:3.f);
			if ( kind==idAI::GLORY_GUT ) target.z+=3.f;
		} else if ( kind==idAI::GLORY_REVENANT ) {
			target=joint+actor.GetRenderEntity()->axis[0]*3.f;
		} else if ( !corpseGore::GloryHeadPoint(actor,target) ) continue;
		if ( (kind==idAI::GLORY_EYE || kind==idAI::GLORY_PINKY) && GlorySide(actor,feet)!=GLORY_FRONT ) continue;
		// The lowered face can swing beyond reach behind the collision hull.
		// Aim at the back of the skull for a rear finisher, keeping the same reach.
		if ( kind && !caught && !PairHands(kind) && GlorySide(actor,feet)==GLORY_REAR ) target -= actor.GetRenderEntity()->axis[0]*4.f;
		// A reaching face may come right under the boots. Require the
		// attacking body to be in front, even when looking straight down.
		const idVec3 facing = idAngles(0,viewAngles.yaw,0).ToForward();
		const idVec3 body = actor.GetPhysics()->GetOrigin()-feet;
		const bool counter = !kind && actor.CrawlSwipeActive() &&
			body.ToVec2().LengthSqr() <= Square(58.f) && body*facing > 0;
		if ( (target-feet)*facing < (counter ? -3.f : 3.f) ) continue;
		idVec3 ray = target - eye;
		ray.Normalize();
		// A successful tether already selected its actor. A short target's
		// face can pass below the crosshair during the last metre of travel.
		float centered = aim * ray;
		if ( caught ) {
			idVec3 toward = actor.GetPhysics()->GetOrigin()-feet;
			toward.z=0;
			toward.Normalize();
			centered = toward * idAngles(0,viewAngles.yaw,0).ToForward();
		}
		float floorZ = 0;
		if ( centered < score ) continue;
		if ( kind ? !GloryReach(*this,actor,target,kind) :
		     (centered < (counter ? .89f : .955f) ||
		      !StompVisible(*this,actor,target,floorZ,counter ? SWIPE_REACH : STOMP_REACH)) ) continue;
		best = &actor;
		counterSwipe = counter;
		style = kind;
		point = target;
		ground = floorZ;
		offset = (target - joint) * jointAxis.Transpose();
		score = centered;
	}
	if ( !best ) return;
	// Reserve through the active player's generation-qualified target. The
	// reservation expires with the move, death or disconnect, without a timer.
	if(gameLocal.gameType==GAME_COOP) {
		if(!gameLocal.isServer) return;
		for(int i=0;i<gameLocal.numClients;++i) {
			idPlayer *p=gameLocal.GetClientByNum(i);
			if(p && p!=this && p->health>0 && !p->spectating &&
				p->spawnArgs.GetInt(stompKey,"-1")==gameLocal.GetSpawnId(best)) return;
		}
	}
	spawnArgs.Delete("reprisal_twice");
	spawnArgs.Delete("reprisal_combo_until");
	spawnArgs.Delete("reprisal_combo_slot");
	spawnArgs.Delete("reprisal_turn_from");
	// The crouched head stomp keeps the boot. For a standing target commit
	// only when both hands are actually available, including after a reload.
	const bool dual=style && !caught && DualWielding();
	if ( dual ) {
		idWeapon *other=dualWeapon.GetEntity();
		if ( !weapon.GetEntity() || dualSlot!=currentWeapon || !other || other->IsHidden() || !other->IsLinked() ||
		     DualDrawFraction(gameLocal.time)<.96f || spawnArgs.GetInt("reprisal_dual_reload") ||
		     other->ReloadUsesOffhand() || weapon.GetEntity()->ReloadUsesOffhand() ) return;
		other->CancelInspection();
		other->EndAttack();
		weapon.GetEntity()->EndAttack();
		MaskDualTriggers();
	}
	if ( weapon.GetEntity() ) weapon.GetEntity()->CancelInspection();
	meleeStartTime = gameLocal.time;
	spawnArgs.SetInt( "melee_start_time", meleeStartTime );
	spawnArgs.SetInt( stompKey, gameLocal.GetSpawnId(best) );
	spawnArgs.SetVector( stompPoint, point );
	spawnArgs.SetVector( "reprisal_stomp_offset", offset );
	spawnArgs.SetFloat( stompFloor, ground );
	if ( counterSwipe ) spawnArgs.SetBool(stompCounter,true);
	else spawnArgs.Delete(stompCounter);
	spawnArgs.SetBool( "reprisal_bash", false );
	spawnArgs.SetBool( "reprisal_sprint_kick", false );
	spawnArgs.SetBool( "reprisal_mirror_kick", false );
	spawnArgs.SetFloat( "reprisal_kick_rate", 1.0f );
	spawnArgs.Delete( "remake_kick_contact" );
	spawnArgs.Delete( "reprisal_kick_contact_time" );
	spawnArgs.Delete( "reprisal_stomp_done" );
	spawnArgs.Delete("rp_axe_seated");
	spawnArgs.Delete("rp_axe_chest");
	spawnArgs.Delete(gloryMove);
	spawnArgs.Delete("reprisal_boot_arc"); // Retired side kick from earlier development saves.
	spawnArgs.Delete("reprisal_pin_dry");
	spawnArgs.Delete("reprisal_execution");
	spawnArgs.Delete("rp_signature");
	spawnArgs.Delete("reprisal_hooked_plate");
	spawnArgs.Delete("rp_end_style"); spawnArgs.Delete("rp_close_move"); spawnArgs.Delete("rp_plug_muzzle");
	parryUntil = 0;
	if ( style ) {
		int pull=idAI::PULL_COMMON;
		if ( caught ) {
			const char *script=best->spawnArgs.GetString("scriptobject");
			if ( !idStr::Icmp(script,"monster_demon_imp") ) pull=idAI::PULL_IMP;
			else if ( !idStr::Icmp(script,"monster_demon_maggot") ) pull=idAI::PULL_TWINS;
			else if ( !idStr::Icmp(script,"monster_zombie_security_pistol") ) pull=idAI::PULL_GUARD;
			best->spawnArgs.SetInt("reprisal_pull_motion",pull);
		}
		spawnArgs.SetInt("reprisal_pull_motion",pull);
		bool guard = !dual && CanDisplayShield();
		const bool pin=guard && !caught && SupportsShield(currentWeapon) && weapon.GetEntity() &&
			best->spawnArgs.GetInt("reprisal_pin_actor","-1")==gameLocal.GetSpawnId(this);
		// Commit intent on X. Only confirmed contact below spends ammunition.
		const char *held=spawnArgs.GetString(va("def_weapon%d",currentWeapon));
		const bool common=!dual && !caught && (style==idAI::GLORY_ZOMBIE || style==idAI::GLORY_ZSEC || style==idAI::GLORY_IMP);
		const bool axe=common && !idStr::Icmp(held,"weapon_fireaxe");
		const bool shot=common && (usercmd.buttons&BUTTON_ATTACK) && ExecutionGun(held) && weapon.GetEntity()->PinShotReady();
		const bool last=common && !guard && !pin && !SoulCubeOffhandSelected() &&
			(!idStr::Icmp(held,"weapon_pistol") || !idStr::Icmp(held,"weapon_machinegun") ||
			 !idStr::Icmp(held,"weapon_reaper") || !idStr::Icmp(held,"weapon_plasmagun")) &&
			weapon.GetEntity()->AmmoInClip()==0 && weapon.GetEntity()->AmmoAvailable()>0;
		const bool custom=axe || (shot && !pin) || last;
		if ( custom ) {
			const bool hook=axe && !idStr::Icmp(best->spawnArgs.GetString("model"),"model_monster_zsec_shield") &&
				!best->spawnArgs.GetBool("reprisal_plate_gone") && GlorySide(*best,feet)==GLORY_FRONT;
			spawnArgs.SetInt("reprisal_execution",last?4:shot?3:hook?2:1);
			const int finish=last?END_LAST_RESORT:axe&&!hook?END_EXECUTIONER:
				shot&&!idStr::Icmp(held,"weapon_shotgun_double")?END_POINT_BLANK:
				shot&&!idStr::Icmp(held,"weapon_plasmagun")?END_OVERLOAD:END_STANDARD;
			spawnArgs.SetInt("rp_end_style",finish);
			if(g_debugDamage.GetBool()) gameLocal.Printf("Weapon finish %s style %d\n",held,finish);
			guard=false;
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Execution %s mode %d clip %d\n",held,spawnArgs.GetInt("reprisal_execution"),weapon.GetEntity()->AmmoInClip());
		}
		if ( custom || pin ) {
			weapon.GetEntity()->EndAttack();
			buttonMask |= BUTTON_ATTACK;
			usercmd.buttons &= ~BUTTON_ATTACK;
		}
		if ( pin && !axe ) {
			// Commit to the right-hand weapon and action once. With an empty
			// chamber, jab with the gun instead of faking a shot.
			spawnArgs.SetInt(gloryMove,FINISH_PIN);
			spawnArgs.SetBool("reprisal_pin_dry",!shot);
		}
		spawnArgs.SetInt("reprisal_glory_original",style);
		if ( !caught && (style==idAI::GLORY_ZOMBIE || style==idAI::GLORY_IMP || style==idAI::GLORY_ZSEC) &&
		     !idStr::Icmp(spawnArgs.GetString(va("def_weapon%d",currentWeapon)),"weapon_chainsaw") &&
		     corpseGore::HasSawSeam(*best) ) style=idAI::GLORY_CHAIN;
		// Commit to the scenery before selecting a bare-handed imp rip.
		// Authored paired moves, the active saw and the hook keep priority.
		trace_t face;
		const bool check = (style==idAI::GLORY_SEATED || style==idAI::GLORY_ZOMBIE ||
			style==idAI::GLORY_ZSEC || style==idAI::GLORY_IMP) && !best->spawnArgs.GetBool("reprisal_range_backfire");
		const idAI::backdrop_t set=check && !pin && !custom ? BootSupport(*best,style,feet,face) : idAI::OPEN_SPACE;
		// Preserve the traced pane, wall or rail for the victim's fall.
		const bool rim=common && guard && !custom && !shot && (pin || set==idAI::BACK_WALL ||
			set==idAI::BACK_CORNER || best->spawnArgs.GetInt("rp_rehearsal")==54);
		const bool boot=!dual && !rim && (set!=idAI::OPEN_SPACE || style==idAI::GLORY_SEATED);
		if ( rim ) spawnArgs.SetInt("rp_close_move",CLOSE_SHIELD);
		else if ( axe && spawnArgs.GetInt("reprisal_execution")==1 ) spawnArgs.SetInt("rp_close_move",CLOSE_AXE);
		else if ( shot && !pin && !idStr::Icmp(held,"weapon_reaper") ) spawnArgs.SetInt("rp_close_move",CLOSE_RIFLE);
		// Only two nearby independently staggered targets. Never reselect
		// in the recovery, even when a monster dies or a slot is reused.
		if ( check && !custom && !pin && !boot && !rim && !caught && !spawnArgs.FindKey("reprisal_link_only") &&
		     style!=idAI::GLORY_SEATED && style!=idAI::GLORY_CHAIN ) {
			idAI *partner=NULL;
			float gap=Square(67.f);
			for ( int i=0;i<count;++i ) {
				if ( nearby[i]==best || !nearby[i]->IsType(idAI::Type) ) continue;
				idAI &other=*static_cast<idAI*>(nearby[i]);
				const int k=other.GloryTarget();
				if ( other.team==team || (k!=idAI::GLORY_ZOMBIE && k!=idAI::GLORY_IMP && k!=idAI::GLORY_ZSEC) ||
				     other.spawnArgs.FindKey("reprisal_pin_actor") ) continue;
				idVec3 head;
				if ( !corpseGore::GloryHeadPoint(other,head) || !GloryReach(*this,other,head,k,false,true) ) continue;
				idVec3 side=head-eye;
				if ( side.Normalize()<=0 || side*aim<.15f || (point-head).LengthSqr()>=gap ) continue;
				partner=&other;
				gap=(point-head).LengthSqr();
			}
			if ( partner ) {
				partner->BraceForGlory(1850);
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Linked pair %s %s\n",best->GetName(),partner->GetName());
				spawnArgs.SetInt("reprisal_twice",gameLocal.GetSpawnId(partner));
			}
		}
		if ( dual ) spawnArgs.SetInt(gloryMove,FINISH_DUAL);
		const bool longGun=!idStr::Icmp(held,"weapon_reaper") || !idStr::Icmp(held,"weapon_shotgun") || !idStr::Icmp(held,"weapon_shotgun_double") ||
		                   !idStr::Icmp(held,"weapon_machinegun") || !idStr::Icmp(held,"weapon_plasmagun");
		if ( boot ) {
			int beat=BootTiming(style,set);
			if ( style!=idAI::GLORY_SEATED ) {
				const bool solo=!guard && !DualWielding() && !SoulCubeOffhandSelected();
				const bool gun=longGun || !idStr::Icmp(held,"weapon_pistol");
				const bool solid=set==idAI::BACK_WALL || set==idAI::BACK_CORNER || set==idAI::BACK_CRATE;
				// Glass and low supports stay intact until the final kick. On a
				// solid backing a gun in both hands leaves a leg free to check the shin.
				if ( solo && gun && solid ) {
					spawnArgs.SetInt(gloryMove,longGun?FINISH_LOW_STOCK:FINISH_LOW_GUN);
					beat=LOW_LEAD+GloryImpact(style,false);
				} else if ( solo || (!solid && !DualWielding() && !SoulCubeOffhandSelected()) ) {
					spawnArgs.SetInt(gloryMove,FINISH_SHOVE);
					beat+=SHOVE_LEAD;
				}
			}
			// Commit once, before the knee buckles. The follow-up always
			// uses a closed hand, even with a gun in the right slot.
			if ( !LowStrike(spawnArgs) && gameLocal.random.RandomInt(3)==0 ) {
				spawnArgs.SetInt(gloryMove,FINISH_LOW_FIST);
				spawnArgs.SetVector("reprisal_boot_shin",LowKickTarget(*best,feet,point));
				beat=LOW_LEAD+GloryImpact(style,false);
			}
			guard=false;
			spawnArgs.SetInt(bootHit,beat);
			if ( set ) spawnArgs.SetVector("reprisal_boot_normal",face.c.normal);
		}
		// A frontal bare-handed approach preserves the gun, hook and shield finishers.
		if ( !boot && !guard && currentWeapon==weapon_fists && GlorySide(*best,feet)==GLORY_FRONT ) {
			if ( style==idAI::GLORY_IMP && !best->spawnArgs.GetBool("reprisal_range_backfire") && g_bloodEffects.GetBool() &&
			     !(best->spawnArgs.GetInt("remake_sever_mask")&(4|(1<<17))) &&
			     best->GetAnimator()->GetJointHandle("Rhand")!=INVALID_JOINT ) style=idAI::GLORY_RIP;
			else if ( style==idAI::GLORY_MAGGOT ) style=idAI::GLORY_CLASH;
		}
		// Choose once at commitment. Empty shoulders can never fire a phantom rocket.
		if ( !dual && style==idAI::GLORY_REVENANT && (currentWeapon==weapon_fists || best->AvailablePod()<0) )
			style=idAI::GLORY_KNEE;
		if ( !dual && style==idAI::GLORY_REVENANT ) spawnArgs.SetInt("reprisal_glory_tube",best->AvailablePod());
		// Read the torso's actual facing, not its head sway or AI ideal yaw.
		const int approach = set || style==idAI::GLORY_SEATED ? GLORY_FRONT : GlorySide(*best,feet);
		if ( !dual && !boot && !guard && !caught && !custom && currentWeapon==weapon_fists &&
		     style==idAI::GLORY_ZOMBIE && approach!=GLORY_FRONT && !SoulCubeOffhandSelected() )
			style=idAI::GLORY_NECK;
		if ( !custom && !dual && style==idAI::GLORY_IMP && !set && approach==GLORY_FRONT &&
		     ((!guard && !best->spawnArgs.GetBool("reprisal_finisher_lane")) || best->spawnArgs.GetBool("reprisal_range_backfire")) &&
		     !(best->spawnArgs.GetInt("remake_sever_mask")&(4|(1<<17))) &&
		     best->GetAnimator()->GetJointHandle("Rhand")!=INVALID_JOINT ) style=idAI::GLORY_BACKFIRE;
		if ( style==idAI::GLORY_RIP && (usercmd.forwardmove>0 || best->spawnArgs.GetInt("rp_rehearsal")==56) )
			spawnArgs.SetInt("rp_close_move",CLOSE_TURN);
		if ( style==idAI::GLORY_RIP ) best->spawnArgs.SetBool("rp_reverse_wrist",spawnArgs.GetInt("rp_close_move")==CLOSE_TURN);
		// Commit the variation once. Forward + use on a staggered actor leaves
		// the neutral, wall, pin, disarm and hook moves available on their own.
		const int trial=best->spawnArgs.GetInt("rp_rehearsal");
		const bool press=trial ? (trial>=58 && trial<=63) : usercmd.forwardmove>0;
		const int missing=best->spawnArgs.GetInt("remake_sever_mask");
		if ( !dual && style==idAI::GLORY_REVENANT ) spawnArgs.SetInt("rp_close_move",CLOSE_BACK);
		if ( press && !boot && !pin && !caught && !rim && !shot && !last ) {
			if ( dual && (style==idAI::GLORY_ZOMBIE || style==idAI::GLORY_ZSEC || style==idAI::GLORY_IMP)
			     && weapon.GetEntity() && weapon.GetEntity()->PinShotReady() )
				spawnArgs.SetInt("rp_close_move",CLOSE_TAP);
			else if ( !dual && style==idAI::GLORY_GUT && (missing&6)!=6 ) {
				const int port=missing&2 ? 3 : 2;
				if ( best->GetAnimator()->GetJointHandle(port==2?"Lmissile":"Rmissile")!=INVALID_JOINT ) {
					spawnArgs.SetInt("rp_close_move",CLOSE_PLUG);
					spawnArgs.SetInt("rp_plug_port",port);
				}
			} else if ( !dual && style==idAI::GLORY_PINKY && currentWeapon==weapon_fists )
				spawnArgs.SetInt("rp_close_move",CLOSE_JAW);
			else if ( axe && spawnArgs.GetInt("reprisal_execution")==1 ) spawnArgs.SetInt("rp_close_move",CLOSE_HOOK);
			else if ( common && guard && !custom ) spawnArgs.SetInt("rp_close_move",CLOSE_DROP);
		}
		const int variation=spawnArgs.GetInt("rp_close_move");
		// Actor-local variants share the saved pair clock, never a raw player pointer.
		best->spawnArgs.SetInt("rp_pair_action",variation==CLOSE_DROP ? 1 : variation==CLOSE_HOOK ? 2 :
			variation==CLOSE_JAW ? 3 : variation==CLOSE_PLUG ? spawnArgs.GetInt("rp_plug_port")+2 : 0);
		if ( g_debugDamage.GetBool() && spawnArgs.GetInt("rp_close_move") )
			gameLocal.Printf("Close move %d target %s\n",spawnArgs.GetInt("rp_close_move"),best->GetName());
		if ( PairHands(style) || caught || style==idAI::GLORY_CHAIN ) guard=false;
		if ( !custom && !boot && !guard && !caught && !PairHands(style) && longGun && !DualWielding() &&
		     (style==idAI::GLORY_ZOMBIE || style==idAI::GLORY_ZSEC || style==idAI::GLORY_IMP) ) {
			spawnArgs.SetInt(gloryMove,FINISH_STOCK);
			const int motion=!idStr::Icmp(held,"weapon_reaper") ? 1 :
				!idStr::Icmp(held,"weapon_shotgun") ? 2 : !idStr::Icmp(held,"weapon_plasmagun") ? 3 : 0;
			if ( motion ) {
				spawnArgs.SetInt("rp_signature",motion);
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Signature %s %d\n",held,motion);
			}
		}
		spawnArgs.SetInt(gloryBackdrop,set);
		if ( set==idAI::BACK_CORNER ) spawnArgs.SetFloat("reprisal_corner_side", face.c.normal*idAngles(0,viewAngles.yaw,0).ToMat3()[1]>0?1.f:-1.f);
		if ( set ) {
			spawnArgs.SetInt("reprisal_glory_surface",gameLocal.GetSpawnId(gameLocal.entities[face.c.entityNum]));
			spawnArgs.SetVector("reprisal_glory_contact",face.endpos);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Glory backdrop %d at %s\n",int(set),face.endpos.ToString(1));
		}
		spawnArgs.SetInt(gloryApproach,approach);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Glory approach %d\n",approach);
		spawnArgs.SetInt(gloryStyle,style);
		spawnArgs.SetBool(gloryShield,guard);
		spawnArgs.SetInt("reprisal_glory_slot",currentWeapon);
		PlayMeleeAnimation();
		if ( dual ) {
			best->BraceForGlory(DUAL_IMPACT+350);
		} else if ( variation==CLOSE_DROP || variation==CLOSE_HOOK ) {
			best->CommitFinisher(style,GloryImpact(style,guard));
		} else if ( PairHands(style) || caught || style==idAI::GLORY_CHAIN ) {
			best->CommitFinisher(style,GloryImpact(style,false,pull));
			if ( style==idAI::GLORY_CHAIN ) StartSoundShader(declManager->FindSound("player_chainsaw_startAttack"),SND_CHANNEL_BODY3,0,false,NULL);
			if ( style==idAI::GLORY_REVENANT ) StartSoundShader(declManager->FindSound("remake_launcher_hit"),SND_CHANNEL_BODY3,0,false,NULL);
			if ( style==idAI::GLORY_BACKFIRE ) best->StartSound("snd_createmissile",SND_CHANNEL_BODY3,0,false,NULL);
			if ( caught ) StartSoundShader(declManager->FindSound("reprisal_hook_dock"),SND_CHANNEL_BODY3,0,false,NULL);
		} else best->BraceForGlory((boot ? BootBeat(spawnArgs) : GloryImpact(style,guard))+
			(variation==CLOSE_AXE && approach==GLORY_FRONT?478:240));
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Glory start %s kind %d shield %d head %s feet %s\n",
			best->GetName(),style,guard,point.ToString(1),feet.ToString(1));
		return;
	}
	PlayMeleeAnimation();
	best->BraceForStomp( STOMP_IMPACT + 96 );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Stomp start %s head %s feet %s\n", best->GetName(), point.ToString(), feet.ToString());
}

void idPlayer::UpdateGloryStomp() {
	const int age = gameLocal.time - meleeStartTime;
	const int kind = spawnArgs.GetInt(gloryStyle);
	const bool guard = spawnArgs.GetBool(gloryShield);
	const int beat = BootBeat(spawnArgs);
	const bool dual=DualStrike(spawnArgs);
	const int impact = dual ? DUAL_IMPACT : beat ? beat : kind ? GloryImpact(kind,guard,spawnArgs.GetInt("reprisal_pull_motion")) : STOMP_IMPACT;
	const bool extract=spawnArgs.GetInt("rp_close_move")==CLOSE_AXE && spawnArgs.GetInt(gloryApproach)==GLORY_FRONT;
	const bool changed = kind && (currentWeapon != idealWeapon || currentWeapon != spawnArgs.GetInt("reprisal_glory_slot") ||
		!weapon.GetEntity() || weapon.GetEntity()->IsReloading() || (guard && !CanDisplayShield()) ||
		(dual && (!DualWielding() || dualSlot!=currentWeapon || !dualWeapon.GetEntity() ||
		 dualWeapon.GetEntity()->IsHidden() || dualWeapon.GetEntity()->IsReloading() || spawnArgs.GetInt("reprisal_dual_reload"))));
	const int finish=dual ? STOMP_END : beat ? beat+BOOT_RECOVERY : FinishLength(kind);
	const bool abort=age<0 || !CanMelee() || changed || noclip || physicsObj.OnLadder() || !physicsObj.HasGroundContacts();
	int follow=0;
	if ( !abort && age>impact && spawnArgs.FindKey("reprisal_twice") &&
	     spawnArgs.GetBool("remake_kick_contact") && GloryKillsUnlocked() ) {
		idEntityPtr<idAI> ref;
		ref.SetSpawnId(spawnArgs.GetInt("reprisal_twice"));
		idAI *other=ref.GetEntity();
		idVec3 head;
		if ( other && other->health>0 && other->GloryTarget() && corpseGore::GloryHeadPoint(*other,head) &&
		     GloryReach(*this,*other,head,other->GloryTarget(),false,true) ) {
			const idAngles goal=(head-GetEyePosition()).ToAngles();
			if ( !spawnArgs.FindKey("reprisal_turn_from") ) spawnArgs.SetVector("reprisal_turn_from",idVec3(viewAngles.pitch,viewAngles.yaw,0));
			const idVec3 a=spawnArgs.GetVector("reprisal_turn_from");
			float u=idMath::ClampFloat(0,1,(age-impact-44.f)/Max(110.f,float(finish-impact-58)));
			u=u*u*(3.f-2.f*u);
			SetViewAngles(idAngles(a.x+idMath::AngleNormalize180(goal.pitch-a.x)*u,a.y+idMath::AngleNormalize180(goal.yaw-a.y)*u,0));
			if ( age>=finish ) follow=gameLocal.GetSpawnId(other);
		} else spawnArgs.Delete("reprisal_twice");
	}
	if ( abort || age>=finish ) {
		const bool feed=!abort && !follow && spawnArgs.GetInt("rp_end_style")==END_LAST_RESORT &&
			spawnArgs.GetBool("remake_kick_contact") && weapon.GetEntity() &&
			currentWeapon==spawnArgs.GetInt("reprisal_glory_slot") && weapon.GetEntity()->AmmoInClip()==0 &&
			weapon.GetEntity()->AmmoAvailable()>0;
		spawnArgs.Delete("rp_end_style"); spawnArgs.Delete("rp_close_move");
		spawnArgs.Delete("rp_axe_seated"); spawnArgs.Delete("rp_axe_chest");
		if ( !abort && !follow ) {
			handling.finish = gameLocal.time;
			handling.finishSide = ((kind + handling.sequence++) & 1) ? 1 : -1;
		}
		spawnArgs.Delete("reprisal_twice");
		spawnArgs.Delete("reprisal_turn_from");
		if ( !dual && (PairHands(kind) || kind==idAI::GLORY_IMPALER || kind==idAI::GLORY_CHAIN) ) {
			idEntityPtr<idEntity> partner;
			if ( partner.SetSpawnId(spawnArgs.GetInt(stompKey)) && partner.GetEntity() &&
			     partner.GetEntity()->spawnArgs.GetInt("reprisal_pair_start")==meleeStartTime ) {
				idDict &other=partner.GetEntity()->spawnArgs;
				other.Delete("reprisal_pull_motion");
				other.Delete("reprisal_pair_move");
				other.Delete("reprisal_pair_start");
				other.Delete("reprisal_pair_hit");
				other.Delete("reprisal_pair_tube");
				other.Delete("rp_reverse_wrist");
			}
			FreeFinishEffects();
			FreeKickModel();
		}
		if ( kind ) {
			animator.ClearJoint(animator.GetJointHandle("Waist"));
			if ( !guard ) ReleaseGloryArm(animator,dual || kind==idAI::GLORY_KNEE || spawnArgs.GetInt("rp_signature")==2);
		}
		spawnArgs.Delete("reprisal_pull_motion");
		spawnArgs.Delete(gloryStyle);
		spawnArgs.Delete(gloryShield);
		spawnArgs.Delete("reprisal_execution");
		spawnArgs.Delete("rp_signature");
		spawnArgs.Delete("reprisal_hooked_plate");
		spawnArgs.Delete(gloryApproach);
		spawnArgs.Delete(gloryBackdrop);
		spawnArgs.Delete(bootHit);
		if ( LowFist(spawnArgs) && gripJoint==INVALID_JOINT && weapon.GetEntity() &&
		     currentWeapon==spawnArgs.GetInt("reprisal_glory_slot") &&
		     !IsHidden() && !weapon.GetEntity()->IsHidden() && health>0 ) weapon.GetEntity()->ShowWorldModel();
		spawnArgs.Delete(gloryMove);
		spawnArgs.Delete("reprisal_pin_dry");
		spawnArgs.Delete("reprisal_boot_normal");
		spawnArgs.Delete("reprisal_boot_shin");
		spawnArgs.Delete("reprisal_boot_shatter");
		if ( beat ) FreeKickModel();
		spawnArgs.Delete("reprisal_corner_side");
		spawnArgs.Delete("reprisal_glory_surface");
		spawnArgs.Delete("reprisal_glory_contact");
		spawnArgs.Delete("reprisal_glory_slot");
		spawnArgs.Delete("reprisal_glory_original");
		spawnArgs.Delete("reprisal_glory_tube");
		spawnArgs.Delete("reprisal_contact_locked");
		spawnArgs.Delete("reprisal_grip_print");
		spawnArgs.Delete("reprisal_arm_ripped");
		spawnArgs.Delete("reprisal_belly_grip");
		spawnArgs.Delete( stompKey );
		spawnArgs.Delete("reprisal_link_contact");
		spawnArgs.Delete( stompPoint );
		spawnArgs.Delete( stompFloor );
		spawnArgs.Delete(stompCounter);
		spawnArgs.Delete( "reprisal_stomp_offset" );
		spawnArgs.Delete( "reprisal_stomp_done" );
		spawnArgs.Delete("reprisal_finish_orb");
		meleeEndTime = meleeStartTime = -1000;
		spawnArgs.Delete( "melee_start_time" );
		spawnArgs.Delete( "melee_anim_length" );
		if ( feed ) {
			weapon.GetEntity()->Reload();
			if(g_debugDamage.GetBool()) gameLocal.Printf("Last resort requested reload\n");
		}
		if ( follow ) {
			spawnArgs.SetInt("reprisal_link_only",follow);
			StartGloryStomp();
			spawnArgs.Delete("reprisal_link_only");
			if ( spawnArgs.GetInt(stompKey)==follow ) spawnArgs.SetInt("reprisal_link_contact",follow);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Double finish %d continuing=%d\n",follow,spawnArgs.GetInt(stompKey)==follow);
		}
		return;
	}
	// Swap view rigs below the lens, after the first limb retracts.
	// Keep the equipped weapon and its animator intact throughout.
	const bool shove=spawnArgs.GetInt(gloryMove)==FINISH_SHOVE;
	if ( (shove && age>=SHOVE_SWITCH && gripJoint==INVALID_JOINT) ||
	     (LowFist(spawnArgs) && age>=LOW_HAND_SWITCH && gripJoint!=INVALID_JOINT) ) {
		FreeKickModel();
		PlayMeleeAnimation();
		if ( !shove && gripJoint==INVALID_JOINT ) weapon.GetEntity()->HideWorldModel();
	}
	// The supporting foot is planted until the rebound. No player transform,
	// god mode or lingering change to movement speed is required.
	if ( age < Max(640,impact+(extract?355:beat?264:136)) ) usercmd.forwardmove = usercmd.rightmove = usercmd.upmove = 0;
	usercmd.buttons &= ~( BUTTON_ATTACK | BUTTON_6 );
	if ( (spawnArgs.GetBool("remake_kick_contact") || spawnArgs.GetBool("rp_axe_seated")) && spawnArgs.GetInt("rp_close_move")==CLOSE_AXE ) {
		const int prev=age-(gameLocal.time-gameLocal.previousTime);
		const int plant=impact+(extract?132:90);
		if ( prev<plant && age>=plant )
			StartSoundShader(declManager->FindSound("fist_impact_flesh"),SND_CHANNEL_BODY3,0,false,NULL);
		if ( prev<impact+235 && age>=impact+235 )
			StartSoundShader(declManager->FindSound("reprisal_axe_arc"),SND_CHANNEL_BODY3,0,false,NULL);
	}
	if ( spawnArgs.GetBool("reprisal_stomp_done") ) return;
	const int swish=(!dual && kind==idAI::GLORY_EYE ? 352 : impact)-144;
	if ( kind!=idAI::GLORY_CHAIN && age>=swish && age-(gameLocal.time-gameLocal.previousTime)<swish )
		StartSoundShader( declManager->FindSound("fist_whoosh"), SND_CHANNEL_BODY2, 0, false, NULL );

	idEntityPtr<idEntity> ref;
	ref.SetSpawnId( spawnArgs.GetInt(stompKey) );
	idEntity *entity = ref.GetEntity();
	idAI *victim = entity && entity->IsType(idAI::Type) ? static_cast<idAI*>(entity) : NULL;
	idVec3 p;
	idMat3 axis;
	const bool paired=!dual && (PairHands(kind) || kind==idAI::GLORY_IMPALER || kind==idAI::GLORY_CHAIN);
	const int expected=kind==idAI::GLORY_KNEE ? idAI::GLORY_REVENANT : (kind==idAI::GLORY_CHAIN || Grapple(kind)) ? spawnArgs.GetInt("reprisal_glory_original") :
	                   kind==idAI::GLORY_BACKFIRE ? idAI::GLORY_IMP : kind;
	bool valid = victim && victim->team != team && victim->health>0 &&
		(!paired || (victim->spawnArgs.GetInt("reprisal_pair_start")==meleeStartTime &&
		             victim->spawnArgs.GetInt("reprisal_pair_move")==kind)) &&
		(kind==idAI::GLORY_IMPALER ? victim->CanBeReeled() : kind ? victim->GloryTarget()==expected : victim->CanBeStomped()) &&
		StompHeadJoint(*victim,p,axis);
	if ( valid ) {
		if ( kind==idAI::GLORY_MAGGOT || kind==idAI::GLORY_CLASH ||
		     (kind==idAI::GLORY_IMPALER && !idStr::Icmp(victim->spawnArgs.GetString("scriptobject"),"monster_demon_maggot")) )
			valid=corpseGore::GloryHeadPoint(*victim,p);
		else p += spawnArgs.GetVector("reprisal_stomp_offset") * axis;
		if ( (p-spawnArgs.GetVector(stompPoint)).LengthSqr() < Square((paired || dual)?24.f:8.f) ) spawnArgs.SetVector(stompPoint,p);
		else valid = false;
	}
	const int execution=spawnArgs.GetInt("reprisal_execution");
	const int finisher=spawnArgs.GetInt("rp_end_style");
	const int closeMove=spawnArgs.GetInt("rp_close_move");
	if ( valid && age<impact && (closeMove==CLOSE_RIFLE || closeMove==CLOSE_SHIELD || closeMove==CLOSE_TAP || closeMove==CLOSE_DROP || closeMove==CLOSE_HOOK) ) {
		const int setup=closeMove==CLOSE_RIFLE || closeMove==CLOSE_TAP ? impact*48/100 : impact/3;
		if ( age>=setup && age-(gameLocal.time-gameLocal.previousTime)<setup && GloryReach(*this,*victim,p,kind,true) ) {
			victim->spawnArgs.SetInt("reprisal_setup_hit",gameLocal.time);
			victim->spawnArgs.SetBool("reprisal_setup_low",false);
			victim->GetAnimator()->ForceUpdate();
			StartSoundShader(declManager->FindSound(closeMove==CLOSE_HOOK?"reprisal_hook_dock":closeMove==CLOSE_TAP?"fist_impact_flesh":"reprisal_bash_enemy"),SND_CHANNEL_BODY3,0,false,NULL);
		}
	}
	if ( valid && execution==2 && !spawnArgs.GetBool("reprisal_hooked_plate") && age>=impact-199 &&
	     age<impact && GloryReach(*this,*victim,p,kind,true) ) {
		spawnArgs.SetBool("reprisal_hooked_plate",true);
		victim->HookGuardPlate(viewAngles.ToForward());
	}
	if ( valid && execution && execution<3 && age>=impact-135 && age-(gameLocal.time-gameLocal.previousTime)<impact-135 )
		StartSoundShader(declManager->FindSound("reprisal_axe_arc"),SND_CHANNEL_BODY3,0,false,NULL);
	if ( valid && (shove || LowStrike(spawnArgs)) ) {
		const int setup=shove?SHOVE_AT:LOW_AT;
		const int prev=age-(gameLocal.time-gameLocal.previousTime);
		if ( prev<setup && age>=setup && GloryReach(*this,*victim,p,kind,true) ) {
			// A preparatory contact is a pose and sound only. The one lethal
			// event below still checks the victim, range and scenery at impact.
			victim->spawnArgs.SetInt("reprisal_setup_hit",gameLocal.time);
			victim->spawnArgs.SetBool("reprisal_setup_low",!shove);
			victim->GetAnimator()->ForceUpdate();
			StartSoundShader(declManager->FindSound(shove?"fist_impact_flesh":"reprisal_bash_enemy"),SND_CHANNEL_BODY3,0,false,NULL);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Glory setup %s age %d\n",shove?"shove":"low kick",age);
		}
	}
	if ( valid && closeMove==CLOSE_PLUG && age<=impact ) {
		const int port=spawnArgs.GetInt("rp_plug_port");
		const jointHandle_t id=victim->GetAnimator()->GetJointHandle(port==2?"Lmissile":"Rmissile");
		idVec3 muzzle; idMat3 local;
		if ( id!=INVALID_JOINT && victim->GetJointWorldTransform(id,gameLocal.time,muzzle,local) )
			spawnArgs.SetVector("rp_plug_muzzle",muzzle);
	}
	if ( valid && !dual && Grapple(kind) ) {
		const int prev=age-(gameLocal.time-gameLocal.previousTime);
		if ( age>=258 && prev<258 && GloryReach(*this,*victim,p,kind,true) )
			StartSoundShader(declManager->FindSound("fist_impact_flesh"),SND_CHANNEL_BODY3,0,false,NULL);
		if ( kind==idAI::GLORY_RIP && spawnArgs.GetInt("rp_close_move")!=CLOSE_TURN && age>=392 && !spawnArgs.GetBool("reprisal_arm_ripped") &&
		     GloryReach(*this,*victim,p,kind,true) ) {
			if ( corpseGore::TakeImpArm(*victim,*this,meleeStartTime,impact) ) {
				spawnArgs.SetBool("reprisal_arm_ripped",true);
				if ( gameLocal.world ) gameLocal.world->QueueGoreCue(p,idWorldspawn::GORE_CRUSH);
			}
		}
		if ( closeMove!=CLOSE_PLUG && kind==idAI::GLORY_GUT && age>=463 && !spawnArgs.GetBool("reprisal_belly_grip") && GloryReach(*this,*victim,p,kind,true) ) {
			corpseGore::OpenGripWound(*victim);
			spawnArgs.SetBool("reprisal_belly_grip",true);
			StartSoundShader(declManager->FindSound("fist_impact_flesh"),SND_CHANNEL_BODY2,0,false,NULL);
		}
	}
	if ( valid && !dual && kind==idAI::GLORY_EYE && age>=352 && !spawnArgs.GetBool("reprisal_contact_locked") &&
	     GloryReach(*this,*victim,p,kind,true) ) {
		spawnArgs.SetBool("reprisal_contact_locked",true);
		if ( gameLocal.world ) gameLocal.world->QueueGoreCue(p,idWorldspawn::GORE_CRUSH);
		corpseGore::EmitDrops("reprisal_blood_ribbon",p,-viewAngles.ToForward(),entityNumber);
		corpseGore::FinisherTrauma(*victim,kind,p,p-GetEyePosition());
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Eye contact %d at %s\n",age,p.ToString(1));
	}
	if ( valid && kind==idAI::GLORY_CHAIN && age>=242 && age<impact &&
	     GloryReach(*this,*victim,p,kind,true) ) {
		const idVec3 right=-idAngles(0,viewAngles.yaw,0).ToMat3()[1], front=idAngles(0,viewAngles.yaw,0).ToForward();
		const idVec3 waist=victim->GetPhysics()->GetOrigin()+idVec3(0,0,36)+right*(16-32*KickRamp(age,248,605));
		const idVec3 top(0,0,1);
		corpseGore::SawBladeCut(*victim,*this,waist-front*25,waist+front*6,top,70,0);
		if ( HasWeaponModule("reprisal_twin_chain_owned") )
			corpseGore::SawBladeCut(*victim,*this,waist-front*25+top*3,waist+front*6+top*3,top,70,1);
		if ( !spawnArgs.GetBool("reprisal_contact_locked") ) {
			spawnArgs.SetBool("reprisal_contact_locked",true);
			StartSoundShader(declManager->FindSound("player_chainsaw_attack"),SND_CHANNEL_BODY2,0,false,NULL);
		}
		if ( age/80!=(age-gameLocal.msec)/80 ) corpseGore::EmitDrops("reprisal_blood_ribbon",waist-front*8,-right-front,age);
	}
	if ( valid && kind==idAI::GLORY_BACKFIRE ) {
		idVec3 hand; idMat3 wrist;
		const jointHandle_t id=victim->GetAnimator()->GetJointHandle("Rhand");
		if ( id!=INVALID_JOINT && victim->GetJointWorldTransform(id,gameLocal.time,hand,wrist) ) {
			const float press=KickRamp(age,382,impact);
			const idVec3 origin=hand+victim->GetRenderEntity()->axis[0]*3.6f+idVec3(0,0,5.25f);
			idVec3 ball; ball.Lerp(origin,p,press);
			spawnArgs.SetVector("reprisal_finish_orb",ball);
		}
	}
	// Guide the final part of the swing using the same joint as the hold.
	if (extract && valid && age>=impact-130 && !spawnArgs.GetBool("rp_axe_seated")) {
		idVec3 chest=p-idVec3(0,0,13);
		idMat3 jointAxis;
		const jointHandle_t spine=victim->GetAnimator()->GetJointHandle("Chest");
		idVec3 center;
		if(spine>=0 && victim->GetJointWorldTransform(spine,gameLocal.time,center,jointAxis) &&
			(center-chest).LengthSqr()<Square(20.f)) chest=center+idVec3(0,0,3);
		idVec3 normal=GetEyePosition()-chest;
		normal.z=0; normal.Normalize();
		spawnArgs.SetVector("rp_axe_chest",chest+normal*5);
	}
	if ( age < impact ) return;
	// Contact, foot brace and release are separate beats. Hold the live pose
	// until the release. Saving mid-stroke preserves the target and both gates.
	if (extract && !spawnArgs.GetBool("rp_axe_seated")) {
		if (!valid || !GloryReach(*this,*victim,p,kind,true)) {
			spawnArgs.SetBool("reprisal_stomp_done",true);
			return;
		}
		const idVec3 chest=spawnArgs.GetVector("rp_axe_chest");
		idVec3 normal=GetEyePosition()-chest;
		normal.z=0; normal.Normalize();
		trace_t check;
		if(gameLocal.clip.TracePoint(check,GetEyePosition(),chest,MASK_SOLID,this) && check.c.entityNum!=victim->entityNumber) {
			spawnArgs.SetBool("reprisal_stomp_done",true);
			return;
		}
		spawnArgs.SetBool("rp_axe_seated",true);
		StartSoundShader(declManager->FindSound("reprisal_axe_chop"),SND_CHANNEL_BODY2,0,false,NULL);
		if (gameLocal.world && g_bloodEffects.GetBool()) gameLocal.world->SprayBlood(victim,chest,normal,idWorldspawn::CHEST_SPRAY);
		if(g_debugDamage.GetBool()) gameLocal.Printf("Axe seated %s age %d point %s\n",victim->GetName(),age,chest.ToString(1));
	}
	if(extract && age<impact+232) return;
	// Mark the tick before damage so loading or re-entrant death events cannot hit twice.
	spawnArgs.SetBool( "reprisal_stomp_done", true );
	float floorZ = 0;
	// Recheck the same victim, head and floor. Only the committed swipe
	// can spend a few extra units on lateral knockback during recovery.
	const float reach = spawnArgs.GetBool(stompCounter) ? SWIPE_REACH+3.f : STOMP_REACH;
	if ( !valid || (kind ? !GloryReach(*this,*victim,p,kind,true) : !StompVisible(*this,*victim,p,floorZ,reach)) ) return;
	if ( execution && (currentWeapon!=spawnArgs.GetInt("reprisal_glory_slot") || !weapon.GetEntity()) ) return;
	if ( closeMove==CLOSE_TAP && dual && currentWeapon==spawnArgs.GetInt("reprisal_glory_slot") && weapon.GetEntity() ) {
		// Fall back to the second impact if a reload or an ammo drain intervened.
		const bool shot=weapon.GetEntity()->FirePinShot();
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Double tap fired %d clip %d\n",shot,weapon.GetEntity()->AmmoInClip());
	}
	if ( closeMove==CLOSE_PLUG ) {
		const int socket=spawnArgs.GetInt("rp_plug_port");
		if ( (socket==2 || socket==3) && !(victim->spawnArgs.GetInt("remake_sever_mask")&(socket==2?2:4)) )
			victim->BreakMechanism(socket,p,NULL,true);
	}
	if ( execution==3 && !weapon.GetEntity()->FirePinShot() ) return;
	// This is the single damage event. A real cartridge and muzzle flash
	// are consumed only on confirmed contact, with no second projectile.
	if ( spawnArgs.GetInt(gloryMove)==FINISH_PIN ) {
		if ( !weapon.GetEntity() || !SupportsShield(currentWeapon) ||
		     victim->spawnArgs.GetInt("reprisal_pin_actor","-1")!=gameLocal.GetSpawnId(this) ||
		     (!spawnArgs.GetBool("reprisal_pin_dry") && !weapon.GetEntity()->FirePinShot()) ) return;
	}
	// Revalidate the exact support at contact. A panel may have shattered
	// during the wind-up. The regular hit is still valid on an exposed target.
	idAI::backdrop_t set=idAI::OPEN_SPACE;
	trace_t face;
	idEntityPtr<idEntity> support;
	if ( kind && spawnArgs.GetInt(gloryBackdrop) ) {
		support.SetSpawnId(spawnArgs.GetInt("reprisal_glory_surface"));
		set=BootSupport(*victim,kind,GetPhysics()->GetOrigin(),face);
		if ( set!=spawnArgs.GetInt(gloryBackdrop) || !support.GetEntity() ||
		     gameLocal.entities[face.c.entityNum]!=support.GetEntity() ||
		     (face.endpos-spawnArgs.GetVector("reprisal_glory_contact")).LengthSqr()>Square(kind==idAI::GLORY_SEATED?9.f:5.f) ) set=idAI::OPEN_SPACE;
	}
	if ( !kind ) spawnArgs.SetFloat( stompFloor, floorZ );
	idVec3 down(0,0,-1);
	if ( kind ) {
		const bool hook = LowFist(spawnArgs) || (!guard && currentWeapon == weapon_fists);
		down = hook ? idVec3(.38f,1.f,.16f) : guard ? idVec3(.55f,-1.f,-.12f) :
		       StockStrike(spawnArgs) ? idVec3(.68f,-.84f,-.24f) : idVec3(.64f,.52f,-.58f);
		const int approach = spawnArgs.GetInt(gloryApproach);
		if ( approach == GLORY_REAR ) down = idVec3(.52f,guard ? -.12f : .12f,-1.f);
		else if ( approach ) down = idVec3(1.f,guard ? -.43f : .43f,.12f*approach);
		if ( execution==3 ) down=idVec3(1,0,.08f);
		else if ( execution==2 || (execution==1 && approach==GLORY_LEFT) ) down=idVec3(.42f,-1.f,-.14f);
		if ( spawnArgs.GetInt(gloryMove)==FINISH_PIN )
			down=spawnArgs.GetBool("reprisal_pin_dry") ? idVec3(.64f,.8f,-.2f) : idVec3(1,0,.1f);
		if ( closeMove==CLOSE_SHIELD ) down.Set(.44f,0,-1);
		down *= idAngles(0,viewAngles.yaw,0).ToMat3();
		if ( kind==idAI::GLORY_SEATED ) down=idVec3(.24f,guard?-.08f:.08f,-1)*idAngles(0,viewAngles.yaw,0).ToMat3();
		else if ( set ) down=-face.c.normal+idVec3(0,0,set==idAI::BACK_RAIL?.46f:-.1f);
		down.Normalize();
	}
	if ( beat && !LowStrike(spawnArgs) ) {
		down=p-GetPhysics()->GetOrigin();
		down.z=0;
		if ( down.Normalize()<.1f ) down=idAngles(0,viewAngles.yaw,0).ToForward();
		if ( set==idAI::BACK_WALL || set==idAI::BACK_CORNER ) down=down*.35f-face.c.normal*.65f;
		down.z=kind==idAI::GLORY_SEATED ? -.14f : set==idAI::BACK_RAIL ? .52f :
			set==idAI::BACK_STAIRS ? -.38f : set==idAI::BACK_CRATE ? .35f : set==idAI::BACK_TABLE ? .17f : .03f;
		down.Normalize();
	}
	if ( paired ) {
		down = kind==idAI::GLORY_IMPALER ? idVec3(.64f,.35f,.83f) :
		       kind==idAI::GLORY_BACKFIRE ? idVec3(1,.06f,.25f) : idVec3(.28f,0,-1);
		down *= idAngles(0,viewAngles.yaw,0).ToMat3();
		down.Normalize();
	}
	const int pull=spawnArgs.GetInt("reprisal_pull_motion");
	const idVec3 forward=idAngles(0,viewAngles.yaw,0).ToForward();
	if ( dual ) {
		// The two lateral impulses cancel. Drive the body into its support,
		// with a single kill, no extra projectiles and no ammo consumption.
		down=set ? -face.c.normal : forward;
		down.z=set==idAI::BACK_RAIL ? .42f : kind==idAI::GLORY_SEATED ? -.34f : -.12f;
		down.Normalize();
		if ( kind==idAI::GLORY_GUT ) corpseGore::OpenGripWound(*victim);
		if ( kind==idAI::GLORY_EYE ) corpseGore::FinisherTrauma(*victim,kind,p,p-GetEyePosition());
	} else if ( kind==idAI::GLORY_IMPALER ) {
		if ( pull==idAI::PULL_IMP ) down=forward*.33f-idVec3(0,0,.94f);
		else if ( pull==idAI::PULL_GUARD ) corpseGore::ReleaseGuardArmor(*victim,p,forward);
		else if ( pull==idAI::PULL_TWINS ) {
			idMat3 jointAxis; idVec3 left;
			jointHandle_t j=victim->GetAnimator()->GetJointHandle("Lhead");
			if ( j!=INVALID_JOINT && victim->GetJointWorldTransform(j,gameLocal.time,left,jointAxis) ) p=left;
		}
	}
	if ( dual ) {
		StartSoundShader(declManager->FindSound("reprisal_bash_enemy"),SND_CHANNEL_BODY2,0,false,NULL);
	} else if ( Grapple(kind) ) {
		const idVec3 left(-forward.y,forward.x,0);
		if ( kind==idAI::GLORY_RIP ) down=.57f*forward-.82f*left;
		if ( kind==idAI::GLORY_GUT ) down=.95f*forward+idVec3(0,0,.3f);
		if ( kind==idAI::GLORY_SNAP ) down=.44f*forward+.78f*left-idVec3(0,0,.45f);
		if ( gameLocal.world ) gameLocal.world->QueueGoreCue(p,idWorldspawn::GORE_CRUSH);
	} else if ( kind==idAI::GLORY_KNEE ) {
		down=forward*.73f+idVec3(0,0,.68f);
		if ( gameLocal.world ) gameLocal.world->QueueGoreCue(p,idWorldspawn::GORE_CRUSH);
	} else if ( kind==idAI::GLORY_REVENANT ) {
		if ( victim->AvailablePod()==spawnArgs.GetInt("reprisal_glory_tube") ) victim->FireCapturedPod(this);
		down=forward*.83f+idVec3(0,0,.5f);
	} else if ( kind==idAI::GLORY_EYE ) {
		if ( !spawnArgs.GetBool("reprisal_contact_locked") ) return;
		down=forward*.92f-idVec3(0,0,.38f);
	} else if ( kind==idAI::GLORY_PINKY ) {
		down=forward*.5f-idVec3(0,0,.86f);
	}
	if ( kind==idAI::GLORY_PINKY || kind==idAI::GLORY_REVENANT || kind==idAI::GLORY_KNEE )
		corpseGore::FinisherTrauma(*victim,kind,p,p-GetEyePosition());
	if ( closeMove==CLOSE_DROP ) down=forward*.22f-idVec3(0,0,.98f);
	if ( closeMove==CLOSE_JAW ) down=forward*.61f+idVec3(0,0,.79f);
	if ( finisher==END_POINT_BLANK ) down=forward*.51f+idVec3(0,0,.92f);
	if ( kind==idAI::GLORY_NECK ) down=forward*.16f+idVec3(-forward.y,forward.x,-.77f);
	if ( finisher==END_OVERLOAD ) {
		down=forward;
		p.z-=14.f;
	}
	if ( !dual && (LowFist(spawnArgs) || (!beat && (guard || currentWeapon==weapon_fists))) &&
	     (kind==idAI::GLORY_ZOMBIE || kind==idAI::GLORY_ZSEC || kind==idAI::GLORY_IMP) )
		corpseGore::ToothImpact(victim,p,forward,guard,true);
	const int hp = victim->health;
	if (extract) {
		p=spawnArgs.GetVector("rp_axe_chest");
		down=forward*.98f+idVec3(0,0,.18f);
	}
	if ( StockStrike(spawnArgs) && spawnArgs.GetInt("rp_signature")==2 )
		down=forward*.68f+idVec3(0,0,.73f);
	victim->Damage( this, this, down, "damage_reprisal_stomp", float(hp+1), INVALID_JOINT );
	if ( !ref.GetEntity() || victim->health > 0 ) return;
	if ( !kind || beat || closeMove==CLOSE_AXE || kind==idAI::GLORY_KNEE ) spawnArgs.SetInt("rp_boot_until",gameLocal.time+36000);
	spawnArgs.SetBool( "remake_kick_contact", true );
	spawnArgs.SetInt( "reprisal_kick_contact_time", gameLocal.time );
	if ( StockStrike(spawnArgs) && gameLocal.world ) {
		if ( spawnArgs.GetInt("rp_signature")==3 && !g_skipFX.GetBool() && GorePressure()<2 )
			corpseGore::EmitDrops("reprisal_phase_sparks",p,-forward,gameLocal.time);
		gameLocal.world->Mist(p,down,85);
	}
	if ( !beat || LowStrike(spawnArgs) ) {
		const char *gear = LowFist(spawnArgs) ? "weapon_fists" : spawnArgs.GetString(va("def_weapon%d",currentWeapon));
		const float side=idMath::ClampFloat(-1.f,1.f,(p-GetEyePosition())*viewAngles.ToMat3()[1]/18.f +
			(guard?.48f:LowFist(spawnArgs)?-.28f:-.53f));
		if(guard && gameLocal.world) {
			spawnArgs.SetFloat("rp_visor_side",side);
			gameLocal.world->StainGuard(*this);
		}
		corpseGore::StainGear(*this,guard?"weapon_fists":gear,side);
	}
	if ( kind==idAI::GLORY_CHAIN ) {
		if ( g_bloodEffects.GetBool() ) corpseGore::SplitSawWaist(*victim,idVec3(-forward.y,forward.x,0));
		StartSoundShader(declManager->FindSound("player_chainsaw_stopAttack"),SND_CHANNEL_BODY2,0,false,NULL);
	} else {
		if (extract) {
			if (g_bloodEffects.GetBool()) {
				corpseGore::OpenExtractionWound(*victim,p,forward);
				if(gameLocal.world) gameLocal.world->SprayBlood(victim,p,-forward,idWorldspawn::CHEST_SPRAY);
			}
			if (victim->IsActiveAF()) victim->GetPhysics()->ApplyImpulse(0,p,down*Min(4200.f,victim->GetPhysics()->GetMass()*48.f));
		} else if ( finisher==END_OVERLOAD ) {
			if ( g_bloodEffects.GetBool() ) corpseGore::SetBurnGrade(*victim,3);
			if ( !g_skipFX.GetBool() && GorePressure()<2 ) {
				corpseGore::EmitDrops("reprisal_phase_sparks",p,-forward,gameLocal.time);
				corpseGore::EmitDrops("reprisal_phase_sparks",p,forward,entityNumber);
			}
		} else if ( kind!=idAI::GLORY_GUT && kind!=idAI::GLORY_SNAP && kind!=idAI::GLORY_NECK )
			corpseGore::CrushGloryHead(*victim,p,down);
		if ( Grapple(kind) && kind!=idAI::GLORY_NECK && g_bloodEffects.GetBool() ) {
			if ( kind!=idAI::GLORY_SNAP ) corpseGore::EmitDrops("reprisal_chest_rupture",p,-forward,gameLocal.time);
			else corpseGore::EmitDrops("remake_blood_hit",p,-forward,gameLocal.time);
		}
		if ( kind==idAI::GLORY_EYE || kind==idAI::GLORY_PINKY || kind==idAI::GLORY_KNEE || kind==idAI::GLORY_REVENANT ) {
			corpseGore::EmitDrops("reprisal_headshot_crown",p,-forward,entityNumber);
			corpseGore::EmitDrops("reprisal_chest_rupture",p,idVec3(0,0,1),gameLocal.time);
		}
	}
	if ( kind==idAI::GLORY_BACKFIRE ) {
		spawnArgs.SetVector("reprisal_finish_orb",p);
		victim->StartSoundShader(declManager->FindSound("monster_demon_imp_fireball_explode"),SND_CHANNEL_BODY3,0,false,NULL);
	} else if ( kind==idAI::GLORY_IMPALER ) {
		victim->CableFall(pull,forward);
		StartSoundShader(declManager->FindSound("reprisal_bash_enemy"),SND_CHANNEL_BODY2,0,false,NULL);
	}
	if ( set && support.GetEntity() && ref.GetEntity() ) {
		if ( set==idAI::BACK_PANE || set==idAI::BACK_CASE ) {
			idBrittleFracture *pane=static_cast<idBrittleFracture*>(support.GetEntity());
			if ( !pane->IsBreakableGlass() || !pane->KickGlass(*this,face,down,down*1900.f,KICK_DAMAGE,Max(1,pane->health)) )
				set=idAI::OPEN_SPACE;
			else if ( beat ) spawnArgs.SetBool("reprisal_boot_shatter",true);
		}
		if ( (beat || closeMove==CLOSE_SHIELD) && g_bloodEffects.GetBool() && gameLocal.world && ref.GetEntity() && set==idAI::BACK_WALL &&
		     kind==idAI::GLORY_SEATED && corpseGore::HeadMissing(victim) ) {
			gameLocal.world->WallImpact(face.endpos+face.c.normal*4,face.c.normal,idVec3(0,0,-1),victim->entityNumber,victim);
			victim->spawnArgs.SetInt("reprisal_injury_transfer",gameLocal.time+1150);
		}
		if ( ref.GetEntity() && support.GetEntity() ) victim->BackdropFall(set,face,kind!=idAI::GLORY_SEATED);
	}
	if ( !kind ) StartSound( "snd_land_hard", SND_CHANNEL_BODY, 0, false, NULL );
	if ( beat ) {
		StartSoundShader(declManager->FindSound(LowFist(spawnArgs) ? "fist_impact_flesh" : "reprisal_bash_enemy"),SND_CHANNEL_BODY2,0,false,NULL);
		if ( set==idAI::BACK_WALL || set==idAI::BACK_CORNER ) StartSound("snd_land_hard",SND_CHANNEL_BODY,0,false,NULL);
	} else if ( execution ) {
		if ( execution<3 && !extract ) StartSoundShader(declManager->FindSound("reprisal_axe_chop"),SND_CHANNEL_BODY2,0,false,NULL);
		else if ( execution==4 ) StartSoundShader(declManager->FindSound("reprisal_bash_enemy"),SND_CHANNEL_BODY2,0,false,NULL);
	} else if ( spawnArgs.GetInt(gloryMove)==FINISH_PIN ) {
		if ( spawnArgs.GetBool("reprisal_pin_dry") )
			StartSoundShader(declManager->FindSound("fist_impact_flesh"),SND_CHANNEL_BODY2,0,false,NULL);
		if ( gameLocal.world ) gameLocal.world->StainGuard(*this);
	} else if ( guard ) {
		if ( gameLocal.world ) gameLocal.world->StainGuard(*this);
		StartSoundShader(declManager->FindSound("reprisal_bash_enemy"),SND_CHANNEL_BODY2,0,false,NULL);
		if ( HasWeaponModule(SHIELD_COIL_OWNER) )
			StartSoundShader(declManager->FindSound("reprisal_shield_coil_contact"),SND_CHANNEL_ANY,0,false,NULL);
	} else victim->StartSoundShader(declManager->FindSound("fist_impact_flesh"), SND_CHANNEL_ANY, 0, false, NULL);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("%s impact age %d hp %d -> %d broken %d point %s\n",
		kind ? "Glory" : "Stomp",age,hp,victim->health,corpseGore::HeadMissing(victim),p.ToString());
}

// Continuous curves are evaluated at render time. The sole descends through the
// head at the hit tick, compresses, plants on the floor, then peels off toe last.
namespace {
// The slot is frozen at the start of the move and survives saving. Derive
// the pose from the weapon definition so a remapped slot still behaves correctly.
enum pinGun_t { PIN_PISTOL, PIN_SMG, PIN_PLASMA, PIN_PUMP, PIN_DOUBLE };
pinGun_t PinGun( const idDict &args ) {
	const char *held=args.GetString(va("def_weapon%d",args.GetInt("reprisal_glory_slot")));
	if ( !idStr::Icmp(held,"weapon_machinegun") || !idStr::Icmp(held,"weapon_chaingun") || !idStr::Icmp(held,"weapon_reaper") ) return PIN_SMG;
	if ( !idStr::Icmp(held,"weapon_plasmagun") ) return PIN_PLASMA;
	if ( !idStr::Icmp(held,"weapon_shotgun") ) return PIN_PUMP;
	if ( !idStr::Icmp(held,"weapon_shotgun_double") ) return PIN_DOUBLE;
	return PIN_PISTOL;
}

float PinRecoil( pinGun_t gun ) {
	switch ( gun ) {
		case PIN_SMG: return .62f;
		case PIN_PLASMA: return .8f;
		case PIN_PUMP: return 1.24f;
		case PIN_DOUBLE: return 1.52f;
		default: return 1.f;
	}
}

struct GloryCurve {
	float phase, focus, load, drive, settle, rebound, hit;
	int kind, approach, backdrop, pull;
	bool guard,stock;
	bool Seated() const { return kind==idAI::GLORY_SEATED; }
	bool Rear() const { return approach == GLORY_REAR; }
	bool Flank() const { return approach == GLORY_LEFT || approach == GLORY_RIGHT; }
	float Sweep() const {
		return kind==idAI::GLORY_IMP ? 1.f : kind==idAI::GLORY_ZSEC ? .58f : .22f;
	}
	GloryCurve( const idDict &args, float age ) {
		kind = args.GetInt(gloryStyle);
		backdrop = args.GetInt(gloryBackdrop);
		approach = args.GetInt(gloryApproach);
		guard = args.GetBool(gloryShield);
		stock = StockStrike(args);
		pull = args.GetInt("reprisal_pull_motion");
		const float impact = DualStrike(args) ? DUAL_IMPACT : GloryImpact(kind,guard,pull);
		if ( LowStrike(args) ) {
			// Reuse the complete strike track after planting the foot, including
			// its own contact tick and recovery. No second damage callback.
			const float after=age-BootBeat(args);
			age=Max(0.f,impact+after*(after<0 ? 1.f : (STOMP_END-impact)/BOOT_RECOVERY));
			backdrop=0;
		}
		const float t = age-impact;
		phase = GloryPhase(age,impact);
		focus = KickRamp(age,0,impact*.78f) * (1.f-KickRamp(age,impact+110,STOMP_END));
		load = KickRamp(age,0,impact-129) * (1.f-KickRamp(t,-139,1));
		drive = KickRamp(t,-146,0) * (1.f-KickRamp(age,impact+115,STOMP_END-55));
		hit = args.GetBool("remake_kick_contact") ? KickCameraPulse(t,0,34,112) : 0.f;
		rebound = KickCameraPulse(t,45,129,243);
		settle = KickCameraPulse(age,impact+152,STOMP_END-131,STOMP_END);
	}
};

void PairedCamera( renderView_t &view, const idDict &args, float age );
void GloryCamera( renderView_t &view, const idDict &args, float age, bool hook ) {
	if ( !DualStrike(args) && (PairHands(args.GetInt(gloryStyle)) || args.GetInt(gloryStyle)==idAI::GLORY_IMPALER || args.GetInt(gloryStyle)==idAI::GLORY_CHAIN) ) {
		PairedCamera(view,args,age);
		return;
	}
	const GloryCurve k(args,age);
	const float scale = idMath::ClampFloat(0,1.4f,g_kickAmplitude.GetFloat()*10000);
	const float hit = k.hit*scale;
	const float side = k.guard || k.stock ? -1.f : 1.f;
	const float sweep = k.Sweep();
	const float overhead = k.Seated() || k.Rear() ? 1.f : k.Flank() ? .2f : k.guard ? .09f : k.stock ? .27f : hook ? .05f : .78f-.55f*sweep;
	const idVec3 target = args.GetVector(stompPoint);
	// Keep the lens behind the contact point even when the actor leans into us.
	const float room = KickRamp((target-view.vieworg).ToVec2().Length(),9.f,36.f);
	const idMat3 yaw = idAngles(0,view.viewaxis[0].ToYaw(),0).ToMat3();
	const int close=args.GetInt("rp_close_move");
	if ( close==CLOSE_DROP || close==CLOSE_HOOK || close==CLOSE_TAP ) {
		const float first=KickCameraPulse(k.phase,14,close==CLOSE_TAP?215:148,317);
		const float load=KickCameraPulse(k.phase,172,332,449);
		const float drive=KickRamp(k.phase,344,459)*(1-KickRamp(k.phase,537,872));
		const float low=KickRamp(k.phase,178,457)*(1-KickRamp(k.phase,570,968));
		const float brake=KickCameraPulse(k.phase,458,538,827);
		idVec3 move; idAngles tilt;
		if ( close==CLOSE_DROP ) {
			move.Set(4*first-2*load+7*drive,1.4f*first-1.6f*drive,-18*low-2*first-3*hit+brake);
			tilt.Set(3*first-5*load+6*hit-2*brake,2*first-3*load+2*hit,4*first+6*load-4*drive+2*brake);
		} else if ( close==CLOSE_HOOK ) {
			move.Set(5*first-3*load+5*drive-2*hit,-2*first+2*load-2*drive,-2*first-3*load-4*drive);
			tilt.Set(-3*first+3*load+4*hit-2*brake,-4*first+6*load-5*drive+2*brake,-5*first+8*load-6*drive+3*brake);
		} else {
			move.Set(4*first-1.8f*load+3*drive-2*hit,2*first-1.3f*drive,-3*first-1.6f*drive+hit);
			tilt.Set(3*first-4.3f*hit+1.6f*brake,4*first-2*load-hit,6*first-3*drive+2*brake);
		}
		trace_t check;
		const idVec3 step=move*room*yaw;
		gameLocal.clip.TracePoint(check,view.vieworg,view.vieworg+step,MASK_SOLID,gameLocal.GetLocalPlayer());
		view.vieworg+=step*check.fraction;
		idAngles lock=((target-view.vieworg)*view.viewaxis.Transpose()).ToAngles().Normalize180();
		tilt*=scale;
		tilt.pitch+=idMath::ClampFloat(-50,62,lock.pitch)*k.focus;
		tilt.yaw+=idMath::ClampFloat(-31,31,lock.yaw)*k.focus;
		view.viewaxis=tilt.ToMat3()*view.viewaxis;
		return;
	}
	if ( DualStrike(args) ) {
		// Draw both shoulders back, compress into the strike and release the
		// camera with the arms. Reserve the sharp jolt for actual contact.
		const float lead=k.approach==GLORY_LEFT ? -1.f : 1.f;
		const float dip=k.Seated() ? 7.f : 2.2f;
		view.vieworg+=idVec3(5.1f*k.drive-1.6f*k.load-1.2f*hit,lead*k.load,
			1.1f*k.load-dip*k.drive+.75f*k.rebound)*room*yaw;
		idAngles lock=((target-view.vieworg)*view.viewaxis.Transpose()).ToAngles().Normalize180();
		lock.pitch=idMath::ClampFloat(-60,60,lock.pitch)*k.focus+(-2.2f*k.load+4.4f*hit-1.7f*k.rebound+.5f*k.settle)*scale;
		lock.yaw=idMath::ClampFloat(-38,38,lock.yaw)*k.focus+lead*(1.9f*k.load-.6f*hit)*scale;
		lock.roll=lead*(3.3f*k.load-1.8f*hit+.8f*k.rebound-.35f*k.settle)*scale;
		view.viewaxis=lock.ToMat3()*view.viewaxis;
		return;
	}
	const int execution=args.GetInt("reprisal_execution");
	if ( execution==1 || execution==2 ) {
		const float dir=execution==2 || k.approach==GLORY_LEFT ? -1.f : k.Rear()?.15f:1.f;
		const float yank=execution==2?KickCameraPulse(k.phase,136,263,388):args.GetBool("remake_kick_contact")?1.6f*KickCameraPulse(k.phase,578,711,923):0;
		const float cut=KickCameraPulse(k.phase,312,495,813);
		const bool extraction=args.GetInt("rp_close_move")==CLOSE_AXE && k.approach==GLORY_FRONT;
		const float plant=extraction?KickCameraPulse(k.phase,426,623,884):args.GetInt("rp_close_move")==CLOSE_AXE?KickCameraPulse(k.phase,345,549,844):0.f;
		if(extraction) {
			const float seat=KickCameraPulse(k.phase,390,454,541);
			const float rip=KickCameraPulse(k.phase,650,731,873);
			view.vieworg+=idVec3(1.7f*seat-3.1f*rip,-.55f*seat+.8f*rip,-.7f*seat+.6f*rip)*room*scale*yaw;
		}
		view.vieworg+=idVec3(-1.5f*plant,1.3f*plant,-4.6f*plant)*room*scale*yaw;
		view.vieworg+=idVec3(3.2f*cut-1.6f*yank-1.2f*hit,dir*(cut-k.load),.74f*k.load-.9f*cut-1.3f*yank)*room*scale*yaw;
		idAngles lock=((target-view.vieworg)*view.viewaxis.Transpose()).ToAngles().Normalize180();
		lock.pitch=idMath::ClampFloat(-33,33,lock.pitch)*k.focus+((k.Rear()?1.65f:1.f)*(2.4f*cut-2.7f*k.load)-2.5f*hit+3.f*yank+15.f*plant)*scale;
		lock.yaw=idMath::ClampFloat(-38,38,lock.yaw)*k.focus+dir*(4.4f*cut-3.1f*k.load-1.7f*hit)*scale;
		lock.roll=dir*(4.2f*k.load-5.3f*cut+2.7f*hit+1.6f*k.rebound)*scale;
		view.viewaxis=lock.ToMat3()*view.viewaxis;
		return;
	}
	const int finish=args.GetInt("rp_end_style");
	if ( finish>=END_POINT_BLANK ) {
		const bool low=finish==END_OVERLOAD, dry=finish==END_LAST_RESORT;
		const float catchUp=KickRamp(k.phase,85,401)*(1-KickRamp(k.phase,515,841));
		const float thrust=KickCameraPulse(k.phase,294,450,647);
		const float recoil=args.GetBool("remake_kick_contact")?KickCameraPulse(k.phase,450,503,662):0;
		const float settle=KickCameraPulse(k.phase,528,695,909);
		view.vieworg+=idVec3(4*catchUp+1.6f*thrust-2.6f*recoil,-1.2f*catchUp+.9f*recoil,
			(low?-2.4f:-1.3f)*catchUp+1.2f*recoil)*room*scale*yaw;
		idAngles lock=((target-view.vieworg)*view.viewaxis.Transpose()).ToAngles().Normalize180();
		lock.pitch=idMath::ClampFloat(-30,32,lock.pitch)*k.focus+
			((low?10.f:dry?1.f:-2.f)*catchUp-(low?3.5f:dry?2.f:8.f)*recoil+1.5f*settle)*scale;
		lock.yaw=idMath::ClampFloat(-33,33,lock.yaw)*k.focus+(dry?4.7f:1.9f)*(thrust-recoil)*scale;
		lock.roll=(dry?6.f:3.f)*(k.load-thrust+.45f*settle)*scale;
		view.viewaxis=lock.ToMat3()*view.viewaxis;
		return;
	}
	if ( args.GetInt("rp_close_move")==CLOSE_SHIELD || args.GetInt("rp_close_move")==CLOSE_RIFLE ) {
		const bool edge=args.GetInt("rp_close_move")==CLOSE_SHIELD;
		const float catchUp=KickCameraPulse(k.phase,12,edge?153:193,324);
		const float lift=KickCameraPulse(k.phase,200,356,468);
		const float hitStop=KickCameraPulse(k.phase,383,459,608);
		const float snap=args.GetBool("remake_kick_contact")?KickCameraPulse(k.phase,450,501,712):0.f;
		const float relax=KickCameraPulse(k.phase,544,672,925);
		view.vieworg+=idVec3(3.1f*catchUp-1.6f*lift+3.4f*hitStop-2.7f*snap,
			(edge?-1.8f:1.6f)*catchUp+1.6f*lift,-1.3f*catchUp+(edge?3.f:.5f)*lift-1.4f*hitStop)*room*scale*yaw;
		idAngles lock=((target-view.vieworg)*view.viewaxis.Transpose()).ToAngles().Normalize180();
		lock.pitch=idMath::ClampFloat(-29,32,lock.pitch)*k.focus+
			(2.4f*catchUp+(edge?-5.f:1.f)*lift+4.f*hitStop-(edge?2.3f:9.f)*snap+1.5f*relax)*scale;
		lock.yaw=idMath::ClampFloat(-30,30,lock.yaw)*k.focus+((edge?1.5f:-5.f)*catchUp+2.f*lift-1.4f*snap)*scale;
		lock.roll=((edge?3.f:-5.f)*catchUp+4.3f*lift-4*hitStop+1.9f*snap)*scale;
		view.viewaxis=lock.ToMat3()*view.viewaxis;
		return;
	}
	if ( args.GetInt(gloryMove)==FINISH_PIN || execution==3 ) {
		const float lean=KickRamp(k.phase,0,285)*(1-KickRamp(k.phase,618,STOMP_END));
		const float ram=KickCameraPulse(k.phase,44,154,270);
		const bool dry=args.GetBool("reprisal_pin_dry");
		const float thrust=dry ? KickCameraPulse(k.phase,286,456,667) : 0.f;
		const float snap=args.GetBool("remake_kick_contact") ?
			(dry ? .48f : PinRecoil(PinGun(args)))*KickCameraPulse(k.phase,450,488,637) : 0.f;
		const float settle=KickCameraPulse(k.phase,520,662,862);
		view.vieworg+=idVec3(3.2f*lean+2.f*ram-1.6f*snap+3.4f*thrust,-3.15f*lean+.4f*snap+.8f*thrust,
			-1.95f*lean-.95f*ram+.47f*snap)*room*yaw;
		idAngles lock=((target-view.vieworg)*view.viewaxis.Transpose()).ToAngles().Normalize180();
		lock.pitch=idMath::ClampFloat(-28,28,lock.pitch)*k.focus+(2.f*ram-5.8f*snap+1.1f*settle)*scale;
		lock.yaw=idMath::ClampFloat(-26,26,lock.yaw)*k.focus+(.9f*ram-1.4f*snap)*scale;
		lock.roll=(3.2f*lean-2.1f*ram+1.8f*snap-.55f*settle-3.5f*thrust)*scale;
		view.viewaxis=lock.ToMat3()*view.viewaxis;
		return;
	}
	// Lean from the striking shoulder. Keep the head behind the leading
	// edge and let the view follow the hand a little beyond contact.
	view.vieworg += idVec3((7.2f+1.3f*overhead)*k.drive - 2.4f*k.load,
		side*(2.45f*k.load-1.6f*k.drive), (1.f+1.8f*overhead)*k.load - (1.f+overhead)*k.drive) * room * yaw;
	if ( k.Seated() ) {
		const float dip=KickRamp(k.phase,87,437)*(1.f-KickRamp(k.phase,538,929));
		view.vieworg+=idVec3(2.4f,side*.8f,-8.6f)*dip*room*yaw;
	} else if ( k.backdrop ) {
		const float push=KickCameraPulse(k.phase,325,457,705);
		view.vieworg+=idVec3(2.f*push,0,k.backdrop==idAI::BACK_RAIL?2.3f*push-4.f*k.load:0.f)*room*yaw;
	}
	idAngles look = ((target-view.vieworg)*view.viewaxis.Transpose()).ToAngles().Normalize180();
	look.pitch = idMath::ClampFloat(-30,k.Seated()?52.f:30.f,look.pitch)*k.focus;
	look.yaw = idMath::ClampFloat(-32,32,look.yaw)*k.focus;
	// Apply compression *after* tracking. Otherwise looking back up at the
	// head cancels the downstroke. The 34 ms accent shares the hand's hit tick.
	if ( k.guard || k.stock ) {
		const float coil = KickCameraPulse(k.phase,105,327,446);
		const float follow = KickCameraPulse(k.phase,437,553,786);
		look.roll += side*(2.5f*coil-3.1f*follow)*scale;
		view.vieworg+=yaw[1]*(side*room*scale*(-2.3f*coil+2.2f*follow));
	}
	const float cross = k.Rear() ? .6f : k.Flank() ? 3.2f : k.guard ? 5.3f : k.stock ? 4.7f : hook ? 5.2f : 2.f+2.f*sweep;
	const float carry = KickCameraPulse(k.phase,450,552,745);
	view.vieworg += idVec3(-1.35f*hit-.7f*k.rebound, side*(.24f*cross*hit-.4f*k.rebound),
		-(1.2f+1.25f*overhead)*hit+.62f*k.rebound-.8f*k.settle) * room * yaw;
	look.pitch += -(4.f+5.f*overhead)*k.load + .8f*k.drive +
		(2.4f+3.6f*overhead)*hit - 1.6f*k.rebound + 2.3f*k.settle;
	look.yaw += side*(-(3.f+cross)*k.load + 2.f*k.drive + cross*hit + (k.guard ? 7.3f : k.stock ? 5.3f : hook ? 6.2f : 4.5f)*carry - 1.2f*k.rebound);
	look.roll = side*((5.f+overhead)*k.load - 4.3f*k.drive + 1.2f*k.settle)*scale - side*2.7f*hit;
	if ( k.stock && args.GetInt("rp_signature") ) {
		const int move=args.GetInt("rp_signature");
		const float dip=KickCameraPulse(k.phase,112,312,450);
		const float turn=KickCameraPulse(k.phase,450,558,816);
		const float vertical=move==1 ? -1.f : move==2 ? 1.f : 0.f;
		look.pitch+=scale*vertical*(4.5f*dip-3.f*turn);
		look.roll+=scale*(move==3 ? -2.6f : 1.8f)*(dip-turn);
		view.vieworg+=idVec3(move==3 ? -1.3f*k.hit : .4f*turn,0,vertical*(turn-1.5f*dip))*room*scale*yaw;
	}
	if ( k.Seated() || k.backdrop ) {
		const float slide=KickCameraPulse(k.phase,501,704,954);
		look.yaw-=side*(hook?5.8f:2.f)*carry;
		// Track the visible fall, then release the original sight line.
		const float follow=args.GetBool("remake_kick_contact") ? KickCameraPulse(k.phase,450,682,969) : 0.f;
		if ( k.backdrop==idAI::BACK_STAIRS ) {
			look.pitch+=14*follow-3*k.load;
			look.roll+=2*follow; view.vieworg+=yaw[0]*(3*follow*room);
		} else if ( k.backdrop==idAI::BACK_TABLE || k.backdrop==idAI::BACK_CRATE ) {
			const float low=k.backdrop==idAI::BACK_TABLE?1.f:0.f;
			look.pitch+=follow*(7+8*low)-5*k.load;
			view.vieworg+=yaw[2]*room*(2*k.load-3*low*follow);
		} else if ( k.backdrop==idAI::BACK_CORNER ) {
			const float edge=args.GetFloat("reprisal_corner_side","1");
			look.yaw+=edge*(8*carry-4*k.load); look.roll+=edge*6*k.drive; look.pitch+=10*follow;
		} else if ( k.backdrop==idAI::BACK_CASE ) {
			look.pitch+=2.2f*k.rebound+5*follow;
			look.yaw+=side*(4*k.rebound-2.4f*follow);
			view.vieworg-=yaw[0]*(3*k.rebound*room);
		}
		look.roll*=.53f;
		if ( k.Seated() ) look.pitch+=6.f*carry+3.f*slide;
		else if ( k.backdrop==idAI::BACK_RAIL ) look.pitch+=12.f*k.load-6.f*carry+4.f*slide;
		else look.pitch+=k.backdrop==idAI::BACK_WALL ? 7.f*slide : -2.f*carry;
	} else if ( k.Rear() ) {
		look.pitch += 4.f*carry;
		look.yaw -= side*4.f*carry;
		look.roll *= .46f;
	} else if ( k.Flank() ) {
		look.roll += k.approach*(3.f*k.load-2.8f*k.drive)*scale;
		view.vieworg += idVec3(2.3f,-1.3f*k.approach,.5f)*(room*k.drive)*yaw;
	}
	view.viewaxis = look.ToMat3()*view.viewaxis;
}

// Grip offsets and rotation in eye space, wrist relative to the right
// shoulder in mirrors. The fastest part is the crossing at 450. Keep the
// hand travelling left after contact, then recover underneath the swing.
static const idVec3 glorySwingContact(22,2,3);
static const MeleePoseKey glorySwingKeys[] = {
	{   0, idVec3(0,0,0),              idVec3(0,0,0),      idVec3(12,-3,-5) },
	{  68, idVec3(-.2f,.3f,-.5f),      idVec3(3,2,2),      idVec3(11,-3,-6) },
	{ 144, idVec3(-1,-.3f,-.1f),       idVec3(-3,-4,-4),   idVec3(10,-6,-3) },
	{ 220, idVec3(-1.6f,-1,1.1f),      idVec3(-14,-14,-12),idVec3(8,-10,2) },
	{ 295, idVec3(-1.8f,-1.1f,1.8f),   idVec3(-18,-19,-19),idVec3(7,-14,7) },
	{ 333, idVec3(-1.6f,-1.4f,2),      idVec3(-19,-20,-20),idVec3(8,-14,8) },
	{ 371, idVec3(-.2f,-1.8f,2.5f),    idVec3(-17,-16,-17),idVec3(11,-12,8) },
	{ 404, idVec3(1.6f,-1.6f,2.9f),    idVec3(-13,-7,-9),  idVec3(16,-8,7) },
	{ 431, idVec3(2.8f,-.9f,3),        idVec3(-8,6,1),     idVec3(20,-3,5) },
	{ 450, idVec3(3.2f,.15f,3),        idVec3(-5,19,11),   glorySwingContact },
	{ 472, idVec3(3.1f,1.9f,2.9f),     idVec3(-4,34,18),   idVec3(21,7,2) },
	{ 504, idVec3(2.6f,4.4f,2.8f),     idVec3(-4,50,23),   idVec3(19,11,1) },
	{ 547, idVec3(1.5f,6.1f,2.5f),     idVec3(-3,62,26),   idVec3(15,14,0) },
	{ 596, idVec3(.6f,6.3f,1.8f),      idVec3(-1,65,26),   idVec3(12,15,-2) },
	{ 656, idVec3(-.3f,5,.3f),         idVec3(4,55,20),    idVec3(10,13,-5) },
	{ 728, idVec3(-.7f,2.4f,-1.4f),    idVec3(7,31,12),    idVec3(9,8,-8) },
	{ 813, idVec3(-.5f,.1f,-1.1f),     idVec3(4,8,2),      idVec3(11,1,-7) },
	{ 902, idVec3(.1f,-.2f,.15f),      idVec3(-1,-1,-2),   idVec3(13,-3,-4) },
	{ STOMP_END, idVec3(0,0,0),        idVec3(0,0,0),      idVec3(12,-3,-5) }
};

// Fold across the chest and drive the heel back out to the right.
// The fore-end stays outside the face. The grip follows the trigger hand.
static const MeleePoseKey stockKeys[] = {
	{   0,idVec3(6,-5,-5),     idVec3(0,0,0),     idVec3(12,-3,-5) },
	{  68,idVec3(6,-5,-5.7f),  idVec3(3,3,1),     idVec3(11,-3,-6) },
	{ 134,idVec3(7,-4,-5.2f),  idVec3(-3,13,5),   idVec3(11,1,-4) },
	{ 196,idVec3(8,-1,-3.6f),  idVec3(-11,28,11), idVec3(10,6,-1) },
	{ 255,idVec3(9,3,-2.5f),   idVec3(-19,47,18), idVec3(9,11,2) },
	{ 301,idVec3(10,6,-2),     idVec3(-21,62,24), idVec3(9,14,4) },
	{ 337,idVec3(10.5f,7,-2),  idVec3(-19,73,27), idVec3(10,15,4) },
	{ 370,idVec3(12.5f,6.6f,-2.1f),idVec3(-12,82,28),idVec3(13,13,4) },
	{ 404,idVec3(15,5.1f,-2.1f),idVec3(-3,92,27),idVec3(17,10,3) },
	{ 432,idVec3(17.6f,2.4f,-2.1f),idVec3(5,99,26),idVec3(21,5,3) },
	{ 450,idVec3(18.5f,.2f,-2.2f),idVec3(9,103,24),glorySwingContact },
	{ 468,idVec3(18.2f,-2,-2.4f),idVec3(11,104,22),idVec3(21,-2,2) },
	{ 497,idVec3(17.1f,-5,-2.7f),idVec3(13,99,18),idVec3(19,-6,1) },
	{ 537,idVec3(15.7f,-7.2f,-3.1f),idVec3(14,86,15),idVec3(16,-9,0) },
	{ 581,idVec3(13,-8.1f,-3.8f),idVec3(12,69,13),idVec3(13,-11,-1) },
	{ 640,idVec3(10,-7.7f,-4.8f),idVec3(10,52,10),idVec3(11,-10,-3) },
	{ 720,idVec3(8,-6.5f,-5.5f),idVec3(8,31,6),idVec3(10,-7,-6) },
	{ 811,idVec3(6,-5.4f,-5.7f),idVec3(4,11,2),idVec3(10,-4,-6) },
	{ 906,idVec3(6,-5,-5),idVec3(-1,-1,-1),idVec3(12,-3,-5) },
	{ STOMP_END,idVec3(6,-5,-5),idVec3(0,0,0),idVec3(12,-3,-5) }
};

MeleePoseKey CableStrike( float phase, int pull );
MeleePoseKey GlorySwingPose( const GloryCurve &k ) {
	if ( k.kind==idAI::GLORY_IMPALER ) return CableStrike(k.phase,k.pull);
	if ( k.stock ) {
		MeleePoseKey strike=SampleMeleeTrack(stockKeys,k.phase);
		const float arc=KickCameraPulse(k.phase,167,326,450);
		const float weight=k.Flank()?k.approach:k.Rear()?1.5f:.56f-k.Sweep();
		strike.grip.z+=weight*2.f*arc;
		strike.tilt.x-=weight*9.f*arc;
		strike.wrist.z+=weight*4.f*arc;
		return strike;
	}
	MeleePoseKey pose = SampleMeleeTrack(glorySwingKeys,k.phase);
	// A lower, wider sweep on the imp and a steeper diagonal on the zombie.
	const float slope = .58f-k.Sweep();
	const float wind = slope*k.load;
	const float through = slope*KickCameraPulse(k.phase,450,575,820);
	pose.tilt.x += -10.f*wind+6.f*through;
	pose.tilt.y += 8.f*wind-9.f*through;
	pose.grip.z += 1.5f*wind-1.6f*through;
	pose.wrist.z += 6.f*(wind-through);
	const float carry = KickCameraPulse(k.phase,450,552,804);
	if ( k.Seated() ) {
		pose.grip+=idVec3(-.6f,.2f,3.8f)*k.load+idVec3(1,-5,-6)*carry;
		pose.tilt+=idVec3(-26,12,8)*k.load+idVec3(32,-39,-9)*carry;
		pose.wrist+=idVec3(-2,6,9)*k.load+idVec3(-1,-9,-14)*carry;
	} else if ( k.backdrop ) {
		const float lift=k.backdrop==idAI::BACK_RAIL ? 1.f : 0.f;
		const float brace=KickCameraPulse(k.phase,325,450,656);
		pose.grip+=idVec3(-1,1,-1-4*lift)*k.load+idVec3(2.5f,0,.4f)*brace+idVec3(0,-5,3*lift)*carry;
		pose.tilt+=idVec3(12+28*lift,7,8)*k.load+idVec3(-13*lift,-40,-7)*carry;
		pose.wrist+=idVec3(0,5,-4-6*lift)*k.load+idVec3(3,-9,6*lift)*carry;
		const float heave=k.backdrop==idAI::BACK_CRATE?1.f:k.backdrop==idAI::BACK_TABLE?-1.f:0.f;
		if ( heave ) {
			pose.tilt.x+=heave*(16*k.load-24*carry);
			pose.grip.z+=heave*(-3*k.load+3.6f*carry);
			pose.wrist.z+=heave*(-4*k.load+8*carry);
		} else if ( k.backdrop==idAI::BACK_STAIRS ) {
			pose.grip.x+=3*brace; pose.grip.z-=3*carry; pose.tilt.x+=14*carry;
		} else if ( k.backdrop==idAI::BACK_CASE ) {
			pose.grip.x+=2*brace-4*k.rebound;
			pose.tilt.z-=11*k.rebound;
		} else if ( k.backdrop==idAI::BACK_CORNER ) {
			pose.tilt.y+=18*k.load-15*carry;
			pose.grip.y+=3*k.load-2*carry;
		}
	} else if ( k.Rear() ) {
		pose.grip += idVec3(1,1,3)*k.load+idVec3(1,-5,-5)*carry;
		pose.tilt += idVec3(-23,10,9)*k.load+idVec3(25,-35,-5)*carry;
		pose.wrist += idVec3(0,7,6)*k.load+idVec3(0,-10,-9)*carry;
	} else if ( k.Flank() ) {
		pose.grip += idVec3(-1,1,-2)*k.load+idVec3(2.5f,-3.3f,k.approach)*carry;
		pose.tilt += idVec3(12,9,16)*k.load+idVec3(-3,-16,11)*carry;
		pose.wrist += idVec3(0,5,-4)*k.load+idVec3(3,-7,3*k.approach)*carry;
	}
	return pose;
}

// The fists share one mesh. Drive the right wrist, not the mesh origin, so the
// left hand can guard independently. The elbow leads on the way out and bends
// back in as the knuckles travel across the target. Both views hit at phase 450.
// grip = eye-space wrist, tilt = hand rotation in the forearm frame.
static const MeleePoseKey gloryHookKeys[] = {
	{    0, idVec3(6,-8,-7),            idVec3(0,0,0),    idVec3(12,-3,-5) },
	{   76, idVec3(7,-7,-5),            idVec3(0,0,0),    idVec3(12,-4,-4) },
	{  151, idVec3(7.7f,-7,-3.7f),      idVec3(0,0,3),    idVec3(10,-6,0) },
	{  220, idVec3(7.1f,-8.2f,-3.3f),   idVec3(0,0,5),    idVec3(8,-9,1) },
	{  285, idVec3(6.1f,-9.6f,-3.4f),   idVec3(0,0,8),    idVec3(6,-12,1) },
	{  324, idVec3(6,-10,-3.1f),        idVec3(0,0,10),   idVec3(6,-13,2) },
	{  363, idVec3(7.2f,-10.3f,-2.3f),  idVec3(0,0,15),   idVec3(9,-13,3) },
	{  400, idVec3(8.9f,-8.5f,-1.2f),   idVec3(0,0,20),   idVec3(14,-10,4) },
	{  431, idVec3(9.5f,-5.6f,-.5f),    idVec3(0,0,26),   idVec3(18,-5,4) },
	{  450, idVec3(9.4f,-3.3f,-.2f),    idVec3(0,0,29),   glorySwingContact },
	{  472, idVec3(9.1f,-.9f,-.17f),    idVec3(0,0,32),   idVec3(20,7,3) },
	{  505, idVec3(8.6f,1.7f,-.55f),    idVec3(0,0,35),   idVec3(16,12,3) },
	{  555, idVec3(8.2f,2.9f,-1.23f),   idVec3(0,0,33),   idVec3(10,15,1) },
	{  606, idVec3(7.9f,2.1f,-2.16f),   idVec3(0,0,29),   idVec3(8,15,-1) },
	{  675, idVec3(7.6f,-.8f,-3.8f),    idVec3(0,0,19),   idVec3(8,10,-4) },
	{  746, idVec3(7.2f,-4.2f,-4.6f),   idVec3(0,0,9),    idVec3(9,4,-6) },
	{  833, idVec3(7.3f,-7.2f,-4.5f),   idVec3(0,0,4),    idVec3(11,-3,-3) },
	{  915, idVec3(7,-8,-5.4f),         idVec3(0,0,0),    idVec3(12,-4,-4) },
	{ STOMP_END, idVec3(6,-8,-7),       idVec3(0,0,0),    idVec3(12,-3,-5) }
};

MeleePoseKey GloryHookPose( const GloryCurve &k ) {
	// A folded arm leaves the elbow leading. At the back the fist loads
	// above the shoulder, comes down through the target and recoils low.
	static const MeleePoseKey elbow[] = {
		{0, idVec3(6,-8,-7), idVec3(0,0,0), idVec3(12,-3,-5)},
		{146,idVec3(7,-6,-3),idVec3(0,0,12),idVec3(9,-3,0)},
		{264,idVec3(6,-7,-2),idVec3(0,0,24),idVec3(7,-4,2)},
		{332,idVec3(6,-6,-1),idVec3(0,0,30),idVec3(8,0,3)},
		{392,idVec3(6,-1,-1),idVec3(0,0,38),idVec3(9,5,4)},
		{428,idVec3(5,3,-1),idVec3(0,0,46),idVec3(10,9,4)},
		{450,idVec3(5,5,-1),idVec3(0,0,50),idVec3(11,11,3)},
		{494,idVec3(5.5f,6,-1.7f),idVec3(0,0,54),idVec3(10,14,2)},
		{581,idVec3(6.6f,4,-3.3f),idVec3(0,0,42),idVec3(8,13,0)},
		{682,idVec3(7,0,-4),idVec3(0,0,24),idVec3(9,6,-4)},
		{801,idVec3(7,-6,-5),idVec3(0,0,7),idVec3(10,-2,-4)},
		{STOMP_END,idVec3(6,-8,-7),idVec3(0,0,0),idVec3(12,-3,-5)}
	};
	static const MeleePoseKey hammer[] = {
		{0,idVec3(6,-8,-7),idVec3(0,0,0),idVec3(12,-3,-5)},
		{130,idVec3(7,-7,-3),idVec3(0,0,4),idVec3(10,-4,1)},
		{221,idVec3(7,-7,1),idVec3(0,0,11),idVec3(8,-6,9)},
		{309,idVec3(6,-6,4),idVec3(0,0,20),idVec3(6,-6,15)},
		{353,idVec3(7,-5,4),idVec3(0,0,27),idVec3(10,-5,16)},
		{410,idVec3(9,-4,2),idVec3(0,0,36),idVec3(17,-2,10)},
		{450,idVec3(10,-2,-.8f),idVec3(0,0,41),glorySwingContact},
		{487,idVec3(10,-1,-3.8f),idVec3(0,0,44),idVec3(20,3,-4)},
		{557,idVec3(9,-1,-5.7f),idVec3(0,0,40),idVec3(16,3,-9)},
		{662,idVec3(8,-2,-4.6f),idVec3(0,0,23),idVec3(12,1,-7)},
		{819,idVec3(7,-7,-4),idVec3(0,0,6),idVec3(11,-3,-3)},
		{STOMP_END,idVec3(6,-8,-7),idVec3(0,0,0),idVec3(12,-3,-5)}
	};
	if ( k.Seated() ) {
		MeleePoseKey punch=SampleMeleeTrack(hammer,k.phase);
		const float drop=KickCameraPulse(k.phase,436,545,812);
		punch.grip+=idVec3(.2f,0,-1.7f)*drop;
		punch.wrist+=idVec3(-2,0,-6)*drop;
		return punch;
	}
	if ( k.backdrop ) {
		// A planted straight push for a wall, an upward scoop at a rail.
		static const MeleePoseKey push[]={
			{0,idVec3(6,-8,-7),idVec3(0,0,0),idVec3(12,-3,-5)},
			{139,idVec3(7,-7,-3),idVec3(0,0,6),idVec3(10,-5,0)},
			{268,idVec3(5,-9,-2),idVec3(0,0,12),idVec3(7,-10,1)},
			{340,idVec3(5,-8,-2),idVec3(0,0,15),idVec3(8,-9,1)},
			{405,idVec3(8,-5,-1),idVec3(0,0,24),idVec3(15,-3,2)},
			{450,idVec3(11,-1.6f,-.5f),idVec3(0,0,33),glorySwingContact},
			{485,idVec3(11.6f,-1,-.4f),idVec3(0,0,33),idVec3(23,2,3)},
			{553,idVec3(11,-1.2f,-1),idVec3(0,0,32),idVec3(21,3,2)},
			{691,idVec3(8,-5,-5),idVec3(0,0,16),idVec3(14,-2,-4)},
			{849,idVec3(6,-8,-6),idVec3(0,0,4),idVec3(11,-4,-6)},
			{STOMP_END,idVec3(6,-8,-7),idVec3(0,0,0),idVec3(12,-3,-5)}
		};
		MeleePoseKey punch=SampleMeleeTrack(push,k.phase);
		if ( k.backdrop==idAI::BACK_RAIL ) {
			const float lift=KickCameraPulse(k.phase,450,527,733)-k.load;
			punch.grip.z+=3.8f*lift;
			punch.wrist.z+=8.f*lift;
		}
		return punch;
	}
	if ( k.Rear() ) return SampleMeleeTrack(hammer,k.phase);
	if ( k.Flank() ) return SampleMeleeTrack(elbow,k.phase);
	MeleePoseKey pose = SampleMeleeTrack(gloryHookKeys,k.phase);
	// Dip a little deeper before coming across the lower imp's jaw.
	const float dip = k.Sweep()*k.load;
	pose.grip.z -= .9f*dip;
	pose.wrist.z -= 2.f*dip;
	return pose;
}

bool GloryHookView( renderEntity_t &gun, const renderView_t &view, const GloryCurve &k,
                    idIK &ik, idJointMat *&scratch, int &capacity ) {
	if ( !gun.hModel || !gun.joints || !gun.hModel->GetJoints() ) return false;
	const idMD5Joint *rig = gun.hModel->GetJoints();
	const jointHandle_t arm = gun.hModel->GetJointHandle("Ruparm");
	const jointHandle_t fore = gun.hModel->GetJointHandle("Rloarm");
	const jointHandle_t hand = gun.hModel->GetJointHandle("Rhand");
	const jointHandle_t left = gun.hModel->GetJointHandle("Luparm");
	if ( arm < 0 || arm >= gun.numJoints || fore < 0 || fore >= gun.numJoints ||
	     hand < 0 || hand >= gun.numJoints || left < 0 || left >= gun.numJoints ) return false;

	const MeleePoseKey pose = GloryHookPose(k);
	const float blend = KickRamp(k.phase,0,163)*(1.f-KickRamp(k.phase,800,STOMP_END));
	const float turn = KickRamp(k.phase,303,453)*(1.f-KickRamp(k.phase,575,818));
	const idMat3 eye = gun.axis*view.viewaxis.Transpose();
	const idMat3 local = eye.Transpose();
	const idVec3 origin = (gun.origin-view.vieworg)*view.viewaxis.Transpose();
	const idVec3 shoulder = gun.joints[arm].ToVec3(), elbow = gun.joints[fore].ToVec3();
	const idVec3 wrist = gun.joints[hand].ToVec3();
	const idVec3 upper = elbow-shoulder, lower = wrist-elbow;
	const float a = upper.Length(), b = lower.Length();
	if ( a < .1f || b < .1f ) return false;

	// Advance the shoulder with the torso. Preserve both bone lengths, also
	// when an alternate idle animation changes the starting guard.
	const float followThrough = KickRamp(k.phase,452,560);
	const idVec3 push = k.Flank() ? idVec3(8,6,6-3*followThrough) : idVec3(5,2.4f,4.3f);
	const idVec3 start = shoulder+(idVec3(-.6f,-.5f,k.Rear()?3.4f:.8f)*k.load+push*turn)*local;
	idVec3 reach, pole, bend;
	reach.Lerp(wrist,(pose.grip-origin)*local,blend);
	reach -= start;
	const float length = reach.Normalize();
	if ( length < .01f ) return false;
	const idVec3 goal = start+reach*idMath::ClampFloat(idMath::Fabs(a-b)+.02f,a+b-.02f,length);
	const idVec3 guide = k.Flank() ? idVec3(.1f+turn,-1.f,-.9f+1.1f*turn) :
		idVec3(.1f,-1,-.9f+(k.Rear()?.35f:1.06f)*turn);
	pole.Lerp(upper,guide*local*a,blend);
	if ( !ik.SolveTwoBones(start,goal,pole,a,b,bend) ) return false;
	const idMat3 upperTurn = OffhandBoneRotation(upper,bend-start);
	const idMat3 lowerTurn = OffhandBoneRotation(lower,goal-bend);
	// Straighten the knuckles in line with the forearm through contact.
	jointHandle_t fingers = gun.hModel->GetJointHandle("Rfings1");
	if ( fingers==INVALID_JOINT ) fingers=gun.hModel->GetJointHandle("Rmiddle1");
	idMat3 fistTurn = lowerTurn;
	if ( fingers >= 0 && fingers < gun.numJoints ) {
		idVec3 aim = gun.joints[fingers].ToVec3()-wrist;
		aim.Normalize();
		fistTurn = OffhandBoneRotation(aim,aim+(lower/b-aim)*turn)*lowerTurn;
	}
	jointHandle_t twist = gun.hModel->GetJointHandle("Rforearm");
	if ( twist==INVALID_JOINT ) twist=gun.hModel->GetJointHandle("Rwrist");
	const idMat3 roll = idRotation(vec3_origin,(goal-bend)/b,pose.tilt.z*.5f).ToMat3();
	fistTurn *= roll*roll;
	// The guard comes up on the wind-up, then tucks under the crossing arm.
	const float tuck = KickRamp(k.phase,340,500)*(1.f-KickRamp(k.phase,682,837));
	const idVec3 guard = (idVec3(.7f,.7f,2.7f)*blend+idVec3(-1.3f,1.7f,-3.7f)*tuck)*local;

	CopyViewJoints(gun,scratch,capacity);
	for ( int i=0; i<gun.numJoints; ++i ) {
		idJointMat &joint = gun.joints[i];
		const idVec3 p = joint.ToVec3();
		for ( const idMD5Joint *bone=&rig[i]; bone; bone=bone->parent ) {
			if ( bone == &rig[left] ) {
				joint.SetTranslation(p+guard);
				break;
			}
			const bool palm = bone == &rig[hand], forearm = bone == &rig[fore];
			if ( !palm && !forearm && bone != &rig[arm] ) continue;
			const idMat3 &rot = palm ? fistTurn : forearm ? lowerTurn : upperTurn;
			const idVec3 &from = palm ? wrist : forearm ? elbow : shoulder;
			const idVec3 &to = palm ? goal : forearm ? bend : start;
			// Share the wrist roll with the half-way forearm joint.
			joint.SetRotation(joint.ToMat3()*(i == twist ? rot*roll : rot));
			joint.SetTranslation(to+(p-from)*rot);
			break;
		}
	}
	gun.bounds.ExpandSelf(20.f);
	return true;
}

// Draw the stock back so that a long barrel clears the outside edge of
// the shield. Keep the muzzle just below the face until confirmed contact.
void PinShoulderPose( renderEntity_t &gun, const renderView_t &view, float t, pinGun_t kind, bool dry, bool hit ) {
	static const MeleePoseKey shoulder[] = {
		{0,vec3_zero,vec3_zero,vec3_zero},
		{75,idVec3(-1,-1,-1.1f),idVec3(4,-2,-5),vec3_zero},
		{151,idVec3(-3,-.6f,-.5f),idVec3(2,-2,-14),vec3_zero},
		{225,idVec3(-3.2f,.6f,.3f),idVec3(-1,2,-20),vec3_zero},
		{311,idVec3(-2.2f,1.3f,1),idVec3(-4,5,-18),vec3_zero},
		{394,idVec3(-1.3f,1.7f,1.3f),idVec3(-4,6,-13),vec3_zero},
		{450,idVec3(-1,1.7f,1.3f),idVec3(-4,6,-12),vec3_zero},
		{503,idVec3(-1,1.6f,1.3f),idVec3(-4,6,-12),vec3_zero},
		{598,idVec3(-1.5f,1.4f,1),idVec3(-3,5,-14),vec3_zero},
		{718,idVec3(-2.4f,.3f,.1f),idVec3(1,2,-12),vec3_zero},
		{849,idVec3(-.9f,-.5f,-.6f),idVec3(3,-1,-4),vec3_zero},
		{STOMP_END,vec3_zero,vec3_zero,vec3_zero}
	};
	MeleePoseKey p=SampleMeleeTrack(shoulder,t);
	const float ready=KickRamp(t,138,369)*(1-KickRamp(t,473,693));
	const float length=kind==PIN_DOUBLE ? 2.8f : kind==PIN_PUMP ? 2.f : .5f;
	p.grip.x-=length*ready;
	const bool shotgun=kind==PIN_DOUBLE || kind==PIN_PUMP;
	// The longer fore-ends start farther outboard in the shield stance.
	if ( !dry ) p.grip+=idVec3(0,shotgun ? 2.45f : 1.25f,shotgun ? 1.15f : .65f)*ready;
	if ( dry ) {
		// A short thrust stays on the gun side of the rim. Draw back at
		// the elbow, turn the wrist in and drive through the contact tick.
		const float load=KickCameraPulse(t,130,309,438);
		const float jab=KickRamp(t,317,452)*(1-KickRamp(t,477,681));
		p.grip+=idVec3(-1.6f,-2.f,-.85f)*load+idVec3(6.6f,2.4f,1.3f)*jab;
		p.tilt+=idVec3(6,-6,-12)*load+idVec3(-2,3,-17)*jab;
	} else {
		const float kick=hit ? PinRecoil(kind)*KickCameraPulse(t,450,495,646) : 0.f;
		const float catchBack=KickCameraPulse(t,537,637,773);
		p.grip+=idVec3(-1.8f,-.28f,.42f)*kick;
		p.tilt+=idVec3(-6,1,-3)*kick+idVec3(1.6f,-.4f,1.3f)*catchBack;
	}
	const idVec3 shoulderPoint=view.vieworg+idVec3(6,-6,-5)*view.viewaxis;
	const idMat3 turn=view.viewaxis.Transpose()*idAngles(p.tilt.x,p.tilt.y,p.tilt.z).ToMat3()*view.viewaxis;
	gun.origin=shoulderPoint+(gun.origin-shoulderPoint)*turn+p.grip*view.viewaxis;
	gun.axis*=turn;
	// Correct for the actual rig, with bounded travel for replacement models.
	// Release the correction at the shot so it never cancels native recoil.
	const jointHandle_t flash=gun.hModel ? gun.hModel->GetJointHandle("flash") : INVALID_JOINT;
	if ( flash>=0 && flash<gun.numJoints && gun.joints ) {
		const idVec3 tip=(gun.origin+gun.joints[flash].ToVec3()*gun.axis-view.vieworg)*view.viewaxis.Transpose();
		const float align=dry ? KickRamp(t,315,441)*(1-KickRamp(t,468,638)) : ready*(1-KickRamp(t,450,544));
		const float side=dry ? (shotgun ? -.046f : -.012f) : (shotgun ? -.006f : .03f);
		const float low=dry ? (shotgun ? -.035f : .01f) : .016f;
		gun.origin+=idVec3(0,idMath::ClampFloat(-4,6,-side*tip.x-tip.y),
			idMath::ClampFloat(-4,4,-low*tip.x-tip.z))*align*view.viewaxis;
	}
}

// Both hands follow the same contact clock. Stagger the draw and recovery,
// keeping a short compression at the temples before separating the guns.
void DualStrikePose( renderEntity_t &gun, const renderView_t &view, const GloryCurve &k, pinGun_t held, bool left ) {
	static const MeleePoseKey arc[] = {
		{0,vec3_zero,vec3_zero,vec3_zero},
		{78,idVec3(-.6f,.2f,-1),idVec3(5,-1,-4),vec3_zero},
		{150,idVec3(-1.6f,.8f,-.5f),idVec3(1,-4,-12),vec3_zero},
		{226,idVec3(-2,1.3f,.6f),idVec3(-7,-8,-25),vec3_zero},
		{290,idVec3(-1.8f,1.6f,1.4f),idVec3(-12,-10,-34),vec3_zero},
		{340,idVec3(-1,1.7f,1.9f),idVec3(-14,-7,-37),vec3_zero},
		{392,idVec3(1.7f,1.1f,2.4f),idVec3(-12,5,-31),vec3_zero},
		{429,idVec3(4.2f,.2f,2.5f),idVec3(-7,16,-21),vec3_zero},
		{450,idVec3(5,-.4f,2.3f),idVec3(-5,19,-18),vec3_zero},
		{482,idVec3(5,-.4f,2.3f),idVec3(-5,19,-18),vec3_zero},
		{514,idVec3(4,.3f,1.9f),idVec3(-7,15,-20),vec3_zero},
		{570,idVec3(2.4f,1,1.7f),idVec3(-10,6,-21),vec3_zero},
		{640,idVec3(.2f,1.5f,.5f),idVec3(-4,-2,-14),vec3_zero},
		{728,idVec3(-1,1,-1.2f),idVec3(6,-3,-9),vec3_zero},
		{843,idVec3(-.3f,.5f,-.5f),idVec3(2,-1,-4),vec3_zero},
		{922,idVec3(.2f,0,.1f),idVec3(-1,0,1),vec3_zero},
		{STOMP_END,vec3_zero,vec3_zero,vec3_zero}
	};
	const float side=left ? 1.f : -1.f;
	const float lag=side*(k.approach==GLORY_LEFT ? -1.f : 1.f);
	const float t=k.phase+lag*(13.f*KickCameraPulse(k.phase,0,185,420)-19.f*KickCameraPulse(k.phase,495,692,978));
	const float bulk=held==PIN_PLASMA ? 1.f : held==PIN_SMG ? .62f : 0.f;
	MeleePoseKey p=SampleMeleeTrack(arc,t);
	p.grip.x*=1.f-.35f*bulk;
	p.grip.y*=side*(1.f-.5f*bulk);
	p.tilt.y*=-side*(1.f-.34f*bulk);
	p.tilt.z*=-side*(1.f-.22f*bulk);
	const idMat3 local=view.viewaxis.Transpose();
	// The two guns share view-lag when turning. Ease it away before the
	// swing so that looking down or turning fast cannot bias both to one side.
	const float brace=KickRamp(t,30,332)*(1.f-KickRamp(t,505,886));
	if ( brace>0.f ) {
		idQuat aligned;
		aligned.Slerp(gun.axis.ToQuat(),view.viewaxis.ToQuat(),brace);
		gun.axis=aligned.ToMat3();
	}
	const idVec3 pivot=view.vieworg+idVec3(6,side*6,-5)*view.viewaxis;
	const idMat3 turn=local*idAngles(p.tilt.x,p.tilt.y,p.tilt.z).ToMat3()*view.viewaxis;
	gun.origin=pivot+(gun.origin-pivot)*turn+p.grip*view.viewaxis;
	gun.axis*=turn;
	// Correct for the rig at the end of the inward sweep. Keep each muzzle
	// on its own side of the face, including mirrored add-on models.
	const float weight=KickRamp(t,328,440)*(1.f-KickRamp(t,482,625));
	if ( weight<=0.f || !gun.hModel || !gun.joints ) return;
	const jointHandle_t flash=gun.hModel->GetJointHandle("flash");
	if ( flash<0 || flash>=gun.numJoints ) return;
	idVec3 muzzle=gun.joints[flash].ToVec3();
	if ( gun.mirroredWeapon ) muzzle.y=-muzzle.y;
	// Flash is outside the actual muzzle. Match its metal rim instead.
	const float recess=held==PIN_PISTOL ? 3.8f : held==PIN_SMG ? 4.8f : 4.f;
	const idVec3 tip=(gun.origin+muzzle*gun.axis-gun.axis[0]*recess-view.vieworg)*local;
	// Account for the recessed barrels and the raised fins on the plasma gun.
	const float spread=held==PIN_PISTOL ? .053f : held==PIN_PLASMA ? .027f : -.017f;
	const float lift=held==PIN_PLASMA ? .070f : held==PIN_SMG ? .018f : .002f;
	gun.origin+=idVec3(0,idMath::ClampFloat(-7,7,side*spread*tip.x-tip.y),
		idMath::ClampFloat(-5,5,lift*tip.x-tip.z))*weight*view.viewaxis;
}

// Keep the pump, palm, thumb and fingers in the actual weapon pose. Work
// backwards from that wrist. Only the two arm bones move on the render copy.
static void StockArm(renderEntity_t &gun,const renderView_t &view,float lock,bool right) {
	auto find=[&](const char *name) {
		jointHandle_t j=gun.hModel->GetJointHandle(name);
		if ( j<0 ) j=gun.hModel->GetJointHandle(va("new_%s",name));
		if ( j<0 ) j=gun.hModel->GetJointHandle(va("%s1",name));
		return (j>=0 && j<gun.numJoints) ? j : INVALID_JOINT;
	};
	const jointHandle_t upper=find(right?"Ruparm":"Luparm"), fore=find(right?"Rloarm":"Lloarm");
	const jointHandle_t palm=find(right?"Rhand":"Lhand"), twist=find(right?"Rwrist":"Lwrist");
	if ( lock<=0.f || fore<0 || palm<0 ) return;
	const idVec3 wrist=gun.joints[palm].ToVec3();
	const idVec3 elbow=gun.joints[fore].ToVec3();
	const idVec3 lower=elbow-wrist;
	const float b=lower.Length();
	if ( b<.1f ) return;
	const idMat3 local=gun.axis.Transpose();
	const idVec3 guide=(view.vieworg+idVec3(3.2f,right?-10.f:7.6f,-14.5f)*view.viewaxis-gun.origin)*local;
	const idVec3 shoulder=(view.vieworg+idVec3(-3.8f,right?-7.f:5.4f,-10.7f)*view.viewaxis-gun.origin)*local;
	auto bend=[lock](const idVec3 &from,const idVec3 &to) {
		idQuat q;
		q.Slerp(mat3_identity.ToQuat(),OffhandBoneRotation(from,to).ToQuat(),lock);
		return q.ToMat3();
	};
	idVec3 aim=guide-wrist;
	const idVec3 reach=shoulder-wrist;
	if ( upper>=0 && twist<=0 ) {
		const float a=(gun.joints[upper].ToVec3()-elbow).Length();
		idVec3 axis=reach;
		float span=axis.Normalize();
		if ( a>.1f && span>.1f ) {
			span=idMath::ClampFloat(idMath::Fabs(a-b)+.02f,a+b-.02f,span);
			const float x=(b*b+span*span-a*a)/(2.f*span);
			idVec3 pole=aim-axis*(aim*axis);
			if ( pole.Normalize()>.01f ) aim=x*axis+idMath::Sqrt(Max(0.f,b*b-x*x))*pole;
		}
	}
	if ( aim.LengthSqr()<.01f ) return;
	// A replacement rig can end at the elbow seam. Keep that seam outside
	// the view, with the same roll on both sides to avoid a twist at the cut.
	const bool fullSleeve=upper>=0 && twist>0;
	if ( fullSleeve ) aim=guide-wrist;
	const idMat3 roll=bend(lower,aim);
	idMat3 turn=roll;
	if ( fullSleeve ) {
		idVec3 dir=lower;
		dir.Normalize();
		const idMat3 frame=dir.ToMat3();
		idMat3 cuff=frame;
		cuff[0]*=1.f+lock*idMath::ClampFloat(0.f,.63f,aim.Length()/b-1.f);
		turn=frame.Transpose()*cuff*roll;
	}
	const idVec3 joint=wrist+lower*turn;
	gun.joints[fore].SetTranslation(joint);
	gun.joints[fore].SetRotation(gun.joints[fore].ToMat3()*turn);
	if ( twist>0 && twist!=palm ) {
		// Reanimated has a separate twist joint between the forearm and glove.
		idJointMat &bone=gun.joints[twist];
		idQuat flex;
		flex.Slerp(mat3_identity.ToQuat(),roll.ToQuat(),.76f);
		bone.SetTranslation(wrist+(bone.ToVec3()-wrist)*turn);
		bone.SetRotation(bone.ToMat3()*flex.ToMat3());
	}
	if ( upper>=0 ) {
		const idVec3 arm=gun.joints[upper].ToVec3()-elbow;
		if ( arm.LengthSqr()>.01f && (shoulder-joint).LengthSqr()>.01f ) {
			const idMat3 turnArm=roll*bend(arm*roll,shoulder-joint);
			gun.joints[upper].SetTranslation(joint+arm*turnArm);
			gun.joints[upper].SetRotation(gun.joints[upper].ToMat3()*turnArm);
		}
	}
	// The unfired spare is parented to the glove, outside the ordinary
	// view frustum. Keep it out of the side-on swing too.
	const jointHandle_t shell=gun.hModel->GetJointHandle("shell");
	if ( !right && shell>0 && shell<gun.numJoints && gun.hModel->GetJoints() && gun.hModel->GetJoints()[shell].parent==gun.hModel->GetJoints()+palm )
		gun.joints[shell].SetTranslation((view.vieworg-view.viewaxis[0]*15.f-gun.origin)*local);
}

void GloryWeapon( renderEntity_t &gun, const renderView_t &view, const idDict &args, float age, bool left, idJointMat *&scratch, int &capacity ) {
	GloryCurve k(args,age);
	if ( DualStrike(args) ) {
		if ( args.GetInt("rp_close_move")==CLOSE_TAP ) {
			if ( left ) {
				GloryCurve jab(args,Min(float(STOMP_END),age*2.08f));
				DualStrikePose(gun,view,jab,PinGun(args),true);
				gun.origin+=idVec3(-1,4,-6)*KickCameraPulse(k.phase,305,540,913)*view.viewaxis;
			} else {
				const float draw=KickCameraPulse(k.phase,0,180,382);
				const float aim=KickRamp(k.phase,202,402)*(1-KickRamp(k.phase,621,909));
				const float recoil=args.GetBool("remake_kick_contact")?KickCameraPulse(k.phase,450,489,640)*PinRecoil(PinGun(args)):0.f;
				gun.origin+=idVec3(-1.3f*draw+1.5f*aim-1.8f*recoil,-3*draw+1.9f*aim,-6*draw+1.6f*aim+.7f*recoil)*view.viewaxis;
				gun.axis*=view.viewaxis.Transpose()*idAngles(19*draw-8*recoil,3*aim-8*draw,9*draw-5*aim+3*recoil).ToMat3()*view.viewaxis;
			}
			return;
		}
		DualStrikePose(gun,view,k,PinGun(args),left);
		return;
	}
	const int finish=args.GetInt("rp_end_style");
	if ( !left && finish>=END_POINT_BLANK ) {
		// Separate the presentation, strike, impact brake and recoil.
		// A spent magazine hits with its heel, without a projectile or a dry flash.
		static const MeleePoseKey chin[]={
			{0,vec3_origin,vec3_origin,vec3_origin},
			{86,idVec3(-.6f,-.5f,-.66f),idVec3(4,-2,-6),vec3_origin},
			{215,idVec3(-1.85f,.7f,-2.5f),idVec3(8,3,-17),vec3_origin},
			{294,idVec3(-1.f,1.3f,-1.7f),idVec3(4,4,-21),vec3_origin},
			{384,idVec3(1.7f,2.1f,.5f),idVec3(-5,5,-12),vec3_origin},
			{430,idVec3(2.6f,2.5f,1.55f),idVec3(-8.1f,5,-9),vec3_origin},
			{450,idVec3(2.65f,2.5f,1.58f),idVec3(-8.1f,5,-9),vec3_origin},
			{559,idVec3(1.2f,2.1f,1.2f),idVec3(-7,4,-12),vec3_origin},
			{707,idVec3(.2f,1.f,-.75f),idVec3(2,2,-5),vec3_origin},
			{842,idVec3(-.4f,.42f,-.48f),idVec3(1,1,1),vec3_origin},
			{STOMP_END,vec3_origin,vec3_origin,vec3_origin}
		};
		static const MeleePoseKey baseplate[]={
			{0,vec3_origin,vec3_origin,vec3_origin},
			{114,idVec3(-1.4f,-.6f,.2f),idVec3(-8,-3,-12),vec3_origin},
			{224,idVec3(-2,-1,1.8f),idVec3(-24,-9,-25),vec3_origin},
			{325,idVec3(-1,-.8f,3.8f),idVec3(-51,-12,-32),vec3_origin},
			{406,idVec3(1.3f,1.7f,4.4f),idVec3(-61,-3,-16),vec3_origin},
			{450,idVec3(3.9f,3.4f,3.7f),idVec3(-65,8,-9),vec3_origin},
			{492,idVec3(3.6f,3.5f,3.3f),idVec3(-63,10,-8),vec3_origin},
			{576,idVec3(2,2.7f,2.6f),idVec3(-47,11,-18),vec3_origin},
			{706,idVec3(-1.7f,1.1f,1.25f),idVec3(-23,4,-21),vec3_origin},
			{854,idVec3(-.6f,.38f,-.7f),idVec3(1,1,-7),vec3_origin},
			{STOMP_END,vec3_origin,vec3_origin,vec3_origin}
		};
		const bool mag=finish==END_LAST_RESORT;
		MeleePoseKey key=mag?SampleMeleeTrack(baseplate,k.phase):SampleMeleeTrack(chin,k.phase);
		const float aim=KickRamp(k.phase,196,399)*(1-KickRamp(k.phase,534,764));
		const float fire=args.GetBool("remake_kick_contact")?KickCameraPulse(k.phase,450,503,684):0.f;
		if ( finish==END_OVERLOAD ) {
			key.grip+=idVec3(1.25f,-.1f,-2.9f)*aim+idVec3(-2.2f,0,.4f)*fire;
			key.tilt+=idVec3(11,-.7f,-5)*aim+idVec3(-7,1,5)*fire;
		} else if ( !mag ) {
			key.grip+=idVec3(-3.9f,-.4f,1.8f)*fire;
			key.tilt+=idVec3(-17,-2.3f,8)*fire;
		} else if ( PinGun(args)!=PIN_PISTOL ) {
			key.tilt.x+=14.f*aim;
			key.grip.z-=1.4f*aim;
		}
		const idVec3 pivot=view.vieworg+idVec3(mag?9.f:6.f,-4.5f,-5.7f)*view.viewaxis;
		const idMat3 delta=view.viewaxis.Transpose()*idAngles(key.tilt.x,key.tilt.y,key.tilt.z).ToMat3()*view.viewaxis;
		gun.origin=pivot+(gun.origin-pivot)*delta+key.grip*view.viewaxis;
		gun.axis*=delta;
		return;
	}
	if ( !left && (args.GetInt("rp_close_move")==CLOSE_SHIELD || args.GetInt("rp_close_move")==CLOSE_DROP) ) {
		const float tuck=KickRamp(k.phase,0,168)*(1.f-KickRamp(k.phase,638,985));
		gun.origin+=idVec3(-2,-6,-10)*tuck*view.viewaxis;
		gun.axis*=view.viewaxis.Transpose()*idAngles(21*tuck,-13*tuck,13*tuck).ToMat3()*view.viewaxis;
		return;
	}
	if ( !left && args.GetInt("rp_close_move")==CLOSE_RIFLE ) {
		// Move the stock across first, then bring the muzzle back on line.
		PinShoulderPose(gun,view,k.phase,PIN_SMG,false,args.GetBool("remake_kick_contact"));
		const float load=KickCameraPulse(k.phase,0,75,180);
		const float crack=KickCameraPulse(k.phase,70,181,355);
		const float carry=KickCameraPulse(k.phase,162,236,377);
		const idVec3 pivot=view.vieworg+idVec3(9,-5,-5)*view.viewaxis;
		const idMat3 delta=view.viewaxis.Transpose()*idAngles(-12*crack+6*load,-74*crack-23*carry+9*load,-21*crack+10*carry).ToMat3()*view.viewaxis;
		jointHandle_t hand=gun.hModel->GetJointHandle("Rhand");
		if ( hand==INVALID_JOINT ) hand=gun.hModel->GetJointHandle("new_Rhand");
		const bool valid=hand>=0 && hand<gun.numJoints && gun.joints;
		const idVec3 local=valid ? gun.joints[hand].ToVec3() : (pivot-gun.origin)*gun.axis.Transpose();
		const idVec3 grip=gun.origin+local*gun.axis;
		const float align=KickRamp(k.phase,39,164)*(1-KickRamp(k.phase,254,369));
		idVec3 goal;
		goal.Lerp(grip,view.vieworg+idVec3(16+4*crack,-8+4.4f*crack+1.5f*carry,-6+4.7f*crack)*view.viewaxis,align);
		gun.axis*=delta;
		gun.origin=goal-local*gun.axis;
		return;
	}
	if ( !left && (args.GetInt(gloryMove)==FINISH_PIN || args.GetInt("reprisal_execution")==3) ) {
		const pinGun_t held=PinGun(args);
		const bool dry=args.GetBool("reprisal_pin_dry");
		if ( dry || held!=PIN_PISTOL ) {
			PinShoulderPose(gun,view,k.phase,held,dry,args.GetBool("remake_kick_contact"));
			return;
		}
		// Tuck below the shoulder, clear the rim, sight and fire. The slide
		// impulse begins on the damage frame, never during the wind-up.
		static const MeleePoseKey pistol[] = {
			{0,idVec3(0,0,0),idVec3(0,0,0),vec3_zero},
			{84,idVec3(-1,-1,-1.2f),idVec3(5,-3,-9),vec3_zero},
			{162,idVec3(-2,-.8f,-.2f),idVec3(1,-2,-18),vec3_zero},
			{229,idVec3(-1,1,1.5f),idVec3(-5,3,-25),vec3_zero},
			{310,idVec3(1,3,2.4f),idVec3(-7,7,-24),vec3_zero},
			{383,idVec3(3,4,2.7f),idVec3(-6,8,-17),vec3_zero},
			{432,idVec3(4,4.2f,2.6f),idVec3(-5,8,-15),vec3_zero},
			{450,idVec3(4,4.2f,2.6f),idVec3(-5,8,-15),vec3_zero},
			{475,idVec3(1.3f,4.1f,3.2f),idVec3(-17,10,-22),vec3_zero},
			{516,idVec3(.2f,3.6f,3.4f),idVec3(-21,9,-23),vec3_zero},
			{610,idVec3(2,3.5f,2.1f),idVec3(-7,7,-17),vec3_zero},
			{703,idVec3(1.4f,2.8f,1.6f),idVec3(-6,5,-15),vec3_zero},
			{846,idVec3(-1,.35f,-.6f),idVec3(3,-1,-6),vec3_zero},
			{STOMP_END,idVec3(0,0,0),idVec3(0,0,0),vec3_zero}
		};
		// An interrupted pin still brings the pistol down without kicking the slide.
		MeleePoseKey p=SampleMeleeTrack(pistol,k.phase);
		if ( !args.GetBool("remake_kick_contact") && k.phase>450.f && k.phase<610.f ) {
			const float lower=KickRamp(k.phase,450,610);
			const MeleePoseKey sight=SampleMeleeTrack(pistol,450.f);
			const MeleePoseKey rest=SampleMeleeTrack(pistol,610.f);
			p.grip.Lerp(sight.grip,rest.grip,lower);
			p.tilt.Lerp(sight.tilt,rest.tilt,lower);
		}
		const float clear=KickRamp(k.phase,124,305)*(1-KickRamp(k.phase,572,839));
		p.grip+=idVec3(0,-2.62f,-1.7f)*clear;
		p.tilt.y+=2.9f*clear;
		const idVec3 handle=view.vieworg+idVec3(6,-6,-5)*view.viewaxis;
		const idMat3 turn=view.viewaxis.Transpose()*idAngles(p.tilt.x,p.tilt.y,p.tilt.z).ToMat3()*view.viewaxis;
		gun.origin=handle+(gun.origin-handle)*turn+p.grip*view.viewaxis;
		gun.axis*=turn;
		return;
	}
	if ( k.guard || left ) {
		const float tuck = KickRamp(age,0,240)*(1.f-KickRamp(age,588,STOMP_END));
		gun.origin += idVec3(-3.f,left?4.f:-4.f,-8.f)*tuck*view.viewaxis;
		return;
	}
	if ( k.kind==idAI::GLORY_CHAIN ) {
		const float raise=KickRamp(age,0,206)*(1-KickRamp(age,678,981));
		// Brief dwell in the seam, then pull free after the split.
		const float cut=.55f*KickRamp(age,210,433)+.12f*KickRamp(age,413,600)+.33f*KickRamp(age,580,732);
		const float push=KickRamp(age,140,318)*(1-KickRamp(age,635,824));
		const float buzz=push*idMath::Sin(age*.167f);
		const idVec3 grip=view.vieworg+idVec3(3,-4,-5)*view.viewaxis;
		const idMat3 turn=view.viewaxis.Transpose()*idAngles(-9*raise+.64f*buzz,(30*cut-16)*raise,-39*raise-10*push).ToMat3()*view.viewaxis;
		gun.origin=grip+(gun.origin-grip)*turn+idVec3(1*push,(9*cut-3)*raise,4*raise+1.4f*push+.1f*buzz-1.4f*KickCameraPulse(age,410,594,759))*view.viewaxis;
		gun.axis*=turn;
		return;
	}
	jointHandle_t joint=INVALID_JOINT;
	if ( k.stock && gun.hModel && gun.joints ) {
		joint=gun.hModel->GetJointHandle("Rhand");
		if ( joint==INVALID_JOINT ) joint=gun.hModel->GetJointHandle("new_Rhand");
	}
	// A replacement rig without the palm falls back to the relative swipe.
	if ( joint<0 || joint>=gun.numJoints ) k.stock=false;
	MeleePoseKey pose = GlorySwingPose(k);
	if ( k.stock ) {
		// Shape the same contact frame around each receiver. Both sides
		// of the arc remain anchored to the original hand IK track.
		const int move=args.GetInt("rp_signature");
		const float wind=KickCameraPulse(k.phase,76,309,450);
		const float meet=KickCameraPulse(k.phase,344,450,560);
		const float follow=KickCameraPulse(k.phase,450,565,825);
		if ( move==1 ) {
			// Reaper: lead with the shoulder, bring the butt diagonally down.
			pose.grip+=idVec3(-1.7f*wind,1.3f*wind-1.6f*follow,2.1f*wind-2.8f*follow);
			pose.tilt+=idVec3(-15.f*wind+10.f*follow,3.f*meet-7.f*follow,-13.f*wind+9.f*follow);
		} else if ( move==2 ) {
			// Pump: dip the stock below the jaw, then snap back upwards.
			const float brace=KickCameraPulse(k.phase,105,347,497);
			pose.grip+=idVec3(1.9f*brace+1.8f*meet,-4.3f*brace-1.f*meet,-3.3f*wind+2.6f*follow);
			pose.tilt+=idVec3(21.f*wind-12.f*follow,-17.f*brace-10.f*meet,10.f*wind-9.f*follow);
		} else if ( move==3 ) {
			// Plasma: a heavy, short lateral ram and quick wrist recovery.
			pose.grip+=idVec3(-2.f*wind+2.f*meet,1.8f*wind+1.2f*follow,.7f*wind-.8f*follow);
			pose.tilt+=idVec3(4.f*wind,-8.f*wind+9.f*follow,-19.f*wind-8.f*meet);
		}
	}
	const idAngles swing(pose.tilt.x,pose.tilt.y,pose.tilt.z);
	if ( k.stock ) {
		const idVec3 handle=gun.joints[joint].ToVec3();
		const idVec3 origin=gun.origin+handle*gun.axis;
		const float lock=KickRamp(k.phase,38,235)*(1.f-KickRamp(k.phase,715,946));
		idVec3 goal;
		// Account for the distance from the trigger to each butt plate.
		// Bring the rear edge through the centre at contact.
		const char *held=args.GetString(va("def_weapon%d",args.GetInt("reprisal_glory_slot")));
		idVec3 offset(0,0,0);
		if ( !idStr::Icmp(held,"weapon_shotgun_double") ) offset.Set(1.7f,9.5f,.5f);
		else if ( !idStr::Icmp(held,"weapon_reaper") ) offset.Set(1.55f,6.8f,-.5f);
		else if ( !idStr::Icmp(held,"weapon_machinegun") ) offset.Set(1.3f,5.6f,-.8f);
		else if ( !idStr::Icmp(held,"weapon_plasmagun") ) offset.Set(1.5f,7.f,-1.4f);
		const float swingIn=KickRamp(k.phase,217,402)*(1.f-KickRamp(k.phase,476,697));
		goal.Lerp(origin,view.vieworg+(pose.grip+offset*swingIn)*view.viewaxis,lock);
		gun.axis*=view.viewaxis.Transpose()*swing.ToMat3()*view.viewaxis;
		gun.origin=goal-handle*gun.axis;
		if ( lock>0 && args.GetInt("rp_signature")==2 ) {
			CopyViewJoints(gun,scratch,capacity);
			StockArm(gun,view,lock,false);
		}
		// A rigid turn would point the cut end of the sleeve across the
		// screen. Leave the fingers on the stock and bend about the palm.
		jointHandle_t fore=gun.hModel->GetJointHandle("Rloarm");
		if ( fore==INVALID_JOINT ) fore=gun.hModel->GetJointHandle("new_Rloarm");
		if ( lock>0 && fore>=0 && fore<gun.numJoints ) {
			CopyViewJoints(gun,scratch,capacity);
			const idVec3 rest=gun.joints[fore].ToVec3()-handle;
			const bool upper=gun.hModel->GetJointHandle("Ruparm")!=INVALID_JOINT ||
			                 gun.hModel->GetJointHandle("new_Ruparm")!=INVALID_JOINT;
			const idVec3 elbow=view.vieworg+(upper?idVec3(-3,-8.5f,-14.5f):idVec3(-1,-8.2f,-10.5f))*view.viewaxis;
			idQuat q;
			q.Slerp(mat3_identity.ToQuat(),OffhandBoneRotation(rest,(elbow-goal)*gun.axis.Transpose()).ToQuat(),lock);
			idMat3 turn=q.ToMat3();
			// Keep the end of each cropped first-person sleeve below the frame.
			// The pump mesh stops mid-forearm and needs a longer extension.
			if ( rest.LengthSqr()>.01f ) {
				idVec3 dir=rest; dir.Normalize();
				const idMat3 local=dir.ToMat3();
				idMat3 sleeve=local;
				sleeve[0]*=1.f+(upper ? .55f : 1.65f)*lock;
				turn=local.Transpose()*sleeve*turn;
			}
			const idMD5Joint *bones=gun.hModel->GetJoints();
			// The plasma view model parks its spare cell just behind the stock.
			// A side-on swing exposes it. Keep it behind the eye until recovery.
			if ( !idStr::Icmp(held,"weapon_plasmagun") && gun.hModel->GetJointHandle("pgbody2")>=0 ) {
				const jointHandle_t cell=gun.hModel->GetJointHandle("joint1");
				if ( cell>0 && cell<gun.numJoints && cell!=joint && bones[cell].parent==bones )
					gun.joints[cell].SetTranslation((view.vieworg-view.viewaxis[0]*12-gun.origin)*gun.axis.Transpose());
			}
			// The idle pose leaves the last three fingers loose. Close them
			// around the grip as the wrist turns into the backswing.
			auto squeeze=[&](const char *base,float degrees) {
				const jointHandle_t root=gun.hModel->GetJointHandle(base);
				if ( root<1 || root>=gun.numJoints ) return;
				const idVec3 pivot=gun.joints[root].ToVec3();
				const idMat3 flex=idAngles(0,degrees*lock,0).ToMat3();
				for ( int i=root;i<gun.numJoints;++i ) {
					if ( i!=root && (!bones[i].parent || bones[i].parent<bones+root) ) break;
					idJointMat &bone=gun.joints[i];
					bone.SetTranslation(pivot+(bone.ToVec3()-pivot)*flex);
					bone.SetRotation(bone.ToMat3()*flex);
				}
			};
			const bool alt=gun.hModel->GetJointHandle("new_Rhand")==joint;
			squeeze(alt?"new_Rmiddle1":"Rmiddle1",16);
			squeeze(alt?"new_Rmiddle2":"Rmiddle2",25);
			squeeze(alt?"new_Rring1":"Rring1",22);
			squeeze(alt?"new_Rring2":"Rring2",33);
			squeeze(alt?"new_Rpinky1":"Rpinky1",23);
			squeeze(alt?"new_Rpinky2":"Rpinky2",35);
			if ( upper && args.GetInt("rp_signature")==2 ) {
				StockArm(gun,view,lock,true);
				return;
			}
			for ( int i=0;i<gun.numJoints;++i ) {
				if ( i!=fore && bones[i].name.Icmp("Ruparm") && bones[i].name.Icmp("new_Ruparm") &&
				     bones[i].name.Icmp("Rforearm") && bones[i].name.Icmp("new_Rforearm") ) continue;
				idJointMat &bone=gun.joints[i];
				bone.SetTranslation(handle+(bone.ToVec3()-handle)*turn);
				bone.SetRotation(bone.ToMat3()*turn);
			}
		}
		return;
	}
	// Pivot nearer the wrist on the crossing so the side of the weapon leads.
	const float reach = KickRamp(k.phase,330,450)*(1.f-KickRamp(k.phase,620,840));
	const idVec3 grip = view.vieworg+idVec3(2.f+4.f*reach,-4,-4)*view.viewaxis;
	const idMat3 turn = view.viewaxis.Transpose()*swing.ToMat3()*view.viewaxis;
	gun.origin = grip+(gun.origin-grip)*turn+pose.grip*view.viewaxis;
	gun.axis *= turn;
}

struct StompCurve {
	float weight, lift, stretch, drive, press, recoil, peel, recoilCam;
	explicit StompCurve( float ms ) {
		weight = KickRamp(ms, 0, 226) * (1 - KickRamp(ms, 660, STOMP_END));
		lift = KickRamp(ms, 42, 291) * (1 - KickRamp(ms, 711, 945));
		stretch = KickRamp(ms, 121, 366) * (1 - KickRamp(ms, 705, 922));
		const float drop = idMath::ClampFloat(0,1,(ms-280)/152);
		drive = drop * drop * (1-KickRamp(ms,641,798));
		press = KickRamp(ms, STOMP_IMPACT, 484) * (1-KickRamp(ms,640,788));
		recoil = KickCameraPulse(ms, 458, 514, 600);
		peel = KickCameraPulse(ms, 632, 753, 889);
		recoilCam = KickCameraPulse(ms, STOMP_IMPACT, 466, 556);
	}
};

void StompCamera( renderView_t &view, const idDict &args, float age ) {
	const StompCurve k(age);
	const idVec3 spot = args.GetVector(stompPoint);
	const idMat3 yaw = idAngles(0,view.viewaxis[0].ToYaw(),0).ToMat3();
	const float hit = args.GetBool("remake_kick_contact") ? 1 : .35f;
	const float scale = idMath::ClampFloat(0,1.4f,g_kickAmplitude.GetFloat()*10000);
	const float jolt = k.recoilCam * hit * scale;
	// Remain inside the standing capsule, even beside a wall or under a pipe.
	const float lean = idMath::ClampFloat(.28f,1.f,(spot-view.vieworg).ToVec2().Length() * .058f);
	view.vieworg += idVec3( lean*(4.f*k.weight + 4.4f*k.drive), 3.2f*k.lift - 1.4f*k.drive,
		-1.6f*k.weight - 5.55f*k.drive - 2.1f*jolt + .85f*k.recoil ) * yaw;
	const idVec3 delta = (spot-view.vieworg)*view.viewaxis.Transpose();
	idAngles look = delta.ToAngles().Normalize180();
	look.pitch = idMath::ClampFloat(-26,26,look.pitch) * k.weight - 6.5f*k.drive + 3.9f*jolt - 1.3f*k.recoil + .8f*k.peel;
	look.yaw = idMath::ClampFloat(-19,19,look.yaw) * k.weight;
	look.roll = scale*(-3.25f*k.lift + 4.65f*k.drive - 1.5f*jolt - .6f*k.peel);
	view.viewaxis = look.ToMat3() * view.viewaxis;
}

// Pose the six-joint Reprisal action rig in a level frame. A two-bone solve
// maintains the actual thigh and shin lengths as the floor and target vary.
bool StompLeg( idAnimator &rig, const idDict &args, const idVec3 &feet, const idMat3 &basis,
               float age, renderEntity_t &leg ) {
	rig.GetJoints( &leg.numJoints, &leg.joints );
	if ( !leg.joints || leg.numJoints != 6 ) return false;
	const StompCurve k(age);
	const idVec3 local = (args.GetVector(stompPoint)-feet) * basis.Transpose();
	const float floor = args.GetFloat(stompFloor)-feet.z;
	const idVec3 upper(-1.17928f,-3.28820f,-20.36357f), lower(-1.04497f,-2.92037f,-18.08476f);
	const idVec3 toe(3.24512f,-.33116f,-3.93639f);
	const float a=upper.Length(), b=lower.Length();
	const float high = Max(25.f,local.z+12.5f);
	const float contact = Max(floor+6.2f,local.z+8.0f);
	idVec3 ankle;
	ankle.x = -24 + 24*k.lift + (local.x-10.0f)*k.stretch + 6.f*k.drive - .85f*k.peel;
	ankle.y = -12.0f + (local.y+4.f)*k.stretch + 8.f*k.drive - 2.9f*k.peel;
	ankle.z = 5 + (high-5)*k.lift + (contact-high)*k.drive + (floor+6.2f-contact)*k.press + .52f*k.recoil;
	const float reach = idMath::ClampFloat(0.f,1.f,local.x/STOMP_REACH);
	idVec3 hip( -26.f+(8.f+5.f*reach)*k.lift, -8.5f+1.6f*k.weight, 37.5f-5.0f*k.drive-1.25f*k.recoilCam );
	idVec3 axis = ankle-hip;
	float distance = axis.Normalize();
	if ( distance < 1 ) return false;
	if ( distance > a+b-.28f ) {
		hip += axis*(distance-a-b+.28f);
		distance = a+b-.28f;
	}
	idVec3 pole(1,-.42f+.18f*k.drive,.1f+.37f*k.lift-.26f*k.drive);
	pole -= axis*(axis*pole);
	pole.Normalize();
	const float mid = (a*a-b*b+distance*distance)/(2.f*distance);
	const idVec3 knee = hip + axis*mid + pole*idMath::Sqrt(Max(0.f,a*a-mid*mid));
	const float air = Max(0.f,k.lift-k.drive);
	const idMat3 boot = idAngles( 8.f*air+12.f*k.peel, -4.f*air, -5.f*air ).ToMat3();
	const float hands = k.weight+.16f*k.drive;
	auto bone = [&](int i,const idVec3 &p,const idMat3 &m) {
		leg.joints[i].SetTranslation(p);
		leg.joints[i].SetRotation(m);
	};
	bone(0, vec3_origin, mat3_identity);
	bone(1, hip, OffhandBoneRotation(upper,knee-hip));
	bone(2, knee, OffhandBoneRotation(lower,ankle-knee));
	bone(3, ankle, boot);
	bone(4, ankle+toe*boot, idAngles(-12.f*k.peel,0,0).ToMat3()*boot);
	// The grip is consumed by PresentMelee in view space, not skinned to the leg.
	bone(5, idVec3(-3.2f*hands,-2.9f*hands,-8.8f*hands), idAngles(11*hands,-3*hands,-4*hands).ToMat3());
	leg.bounds = idBounds( idVec3(-40,-36,-12), idVec3(65,36,68) );
	rig.ForceUpdate();
	return true;
}
}
