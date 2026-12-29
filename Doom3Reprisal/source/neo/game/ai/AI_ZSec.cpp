// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "idlib/geometry/JointTransform.h"
#include "ai/AI.h"
#include "Player.h"
#include "WorldSpawn.h"
#include "Moveable.h"
#include "Mover.h"
#include "Misc.h"
#include "gamesys/SysCvar.h"
#include "framework/CampaignSkill.h"

namespace {
enum coverRole_t { COVER_NONE, COVER_SHOOTER, COVER_MOVER };

bool NearDoor( const idVec3 &position ) {
	idEntity *nearby[64];
	const int found = gameLocal.clip.EntitiesTouchingBounds( idBounds(position).Expand(56.0f), -1, nearby, 64 );
	for ( int i = 0; i < found; ++i ) {
		if ( nearby[i]->IsType(idDoor::Type) ) return true;
	}
	return false;
}

bool CrossesDoorPanel( const idVec3 &from, const idVec3 &to, const idBounds &hull ) {
	idBounds path = hull + from;
	path.AddBounds( hull + to );
	idEntity *nearby[64];
	const int count = gameLocal.clip.EntitiesTouchingBounds( path.Expand(56.0f), CONTENTS_SOLID | CONTENTS_TRIGGER, nearby, 64 );
	if ( count == 64 ) return true;
	for ( int i = 0; i < count; ++i ) {
		if ( !nearby[i]->IsType(idDoor::Type) ) continue;
		// The automatic opening sensor extends into the adjoining room. Use
		// the space swept by the actual panels, including the other door leaf.
		const idDoor *door = static_cast<idDoor *>(nearby[i]);
		for ( idMover_Binary *panel = door->GetMoveMaster(); panel; panel = panel->GetActivateChain() ) {
			if ( !panel->IsType(idDoor::Type) || panel->IsHidden() ) continue;
			const idBounds sweep = static_cast<idDoor *>(panel)->PanelTravelBounds().Expand(2.0f);
			const idBounds blocked( sweep[0] - hull[1], sweep[1] - hull[0] );
			if ( blocked.LineIntersection(from, to) ) return true;
		}
	}
	return false;
}

bool StandardZSecCombat( const function_t *state ) {
	return state && !idStr::Icmp( state->Name(), "monster_base::state_Combat" );
}

const float pairSpacing = 52.0f;
const float pairJoinDistance = 200.0f;
}

bool idAI::ShieldPairLane( const idVec3 &muzzle, const idPlayer &player ) const {
	trace_t hit;
	gameLocal.clip.TracePoint( hit, muzzle, player.GetPhysics()->GetAbsBounds().GetCenter(),
	                           MASK_SHOT_BOUNDINGBOX | CONTENTS_RENDERMODEL, this );
	return hit.fraction == 1.0f || hit.c.entityNum == player.entityNumber;
}

bool idAI::ShieldPairRifleInCover( const idEntity *rifle ) const {
	if ( !rifle || rifle->health <= 0 || rifle->IsHidden() || rifle->spawnArgs.GetInt("reprisal_pair_stage") != PAIR_HIDE ||
	     idStr::Cmp(rifle->spawnArgs.GetString("reprisal_pair_peer"), GetName()) ) return false;
	const idVec3 offset = rifle->GetPhysics()->GetOrigin() - physicsObj.GetOrigin();
	const idMat3 facing = idAngles( 0, spawnArgs.GetFloat("reprisal_pair_yaw", spawnArgs.GetString("angle")), 0 ).ToMat3();
	return offset * facing[0] < -16.0f && idMath::Fabs(offset * facing[1]) < 22.0f && offset.LengthSqr() < Square(84.0f);
}

bool idAI::ShieldPairFloor( const idVec3 &mark, idVec3 &foot ) const {
	const idVec3 up = -physicsObj.GetGravityNormal();
	trace_t floor;
	if ( !gameLocal.clip.TracePoint(floor, mark + up*18, mark - up*24, MASK_SOLID, this) || floor.c.normal*up < 0.72f ) return false;
	if ( floor.c.entityNum != ENTITYNUM_WORLD ) {
		idEntity *support = gameLocal.entities[floor.c.entityNum];
		if ( !support || !support->IsType(idStaticEntity::Type) || support->GetBindMaster() ) return false;
	}
	foot = floor.endpos + up * CM_CLIP_EPSILON;
	return true;
}

bool idAI::ShieldPairWalk( const idVec3 &from, const idVec3 &to ) const {
	if ( !aas || idMath::Fabs(from.z - to.z) > 12.0f ) return false;
	const int start = PointReachableAreaNum(from), finish = PointReachableAreaNum(to);
	idVec3 end, middle;
	int endArea;
	if ( !start || !finish || !aas->WalkPathValid(start, from, finish, to, travelFlags, end, endArea) ||
	     !aas->WalkPathValid(finish, to, start, from, travelFlags, end, endArea) ||
	     !ShieldPairFloor((from + to)*0.5f, middle) || idMath::Fabs(middle.z - (from.z + to.z)*0.5f) > 10 ) return false;
	idBounds hull = physicsObj.GetBounds();
	hull[0].z += 3.0f;
	trace_t sweep;
	return !gameLocal.clip.TraceBounds(sweep, from, to, hull, MASK_MONSTERSOLID, this) &&
	       !gameLocal.clip.TraceBounds(sweep, to, from, hull, MASK_MONSTERSOLID, this) &&
	       (!spawnArgs.GetBool("remake_horde_reinforcement") || !CrossesDoorPanel(from, to, hull));
}

bool idAI::ShieldPairApproach( const idVec3 &goal, const idVec3 &side, idVec3 &waypoint ) const {
	const idVec3 from = physicsObj.GetOrigin();
	waypoint = goal;
	if ( ShieldPairWalk(from, goal) ) return true;
	// When the rifle arrives first, a straight approach can cross the partner.
	// Only walk around him if both legs fit and still keep the rendezvous short.
	if ( (from-goal).LengthSqr() < Square(32.0f) ) return false;
	for ( int i = -1; i <= 1; i += 2 ) {
		idVec3 corner;
		if ( !ShieldPairFloor((from+goal)*0.5f + side*(76.0f*i), corner) ||
		     (from-corner).Length() + (corner-goal).Length() > 278.0f ) continue;
		if ( ShieldPairWalk(from, corner) && ShieldPairWalk(corner, goal) ) {
			waypoint = corner;
			return true;
		}
	}
	return false;
}

bool idAI::SelectShieldPairPeek( const idPlayer &player, const idVec3 &home, float yaw ) {
	const idVec3 up = -physicsObj.GetGravityNormal();
	const idVec3 right = -idAngles( 0, yaw, 0 ).ToMat3()[1];
	const bool reserve = spawnArgs.GetBool("remake_horde_reinforcement");
	const float steps[] = { 67.0f, 52.0f };
	for ( int j = 0; j < (reserve ? 2 : 1); ++j ) {
		int side = spawnArgs.GetInt( "reprisal_pair_side", "1" );
		for ( int i = 0; i < 2; ++i, side = -side ) {
			idVec3 goal;
			if ( !ShieldPairFloor(home + right * (steps[j] * side), goal) || !ShieldPairWalk(home, goal) ||
			     !ShieldPairLane(goal + up*48.0f, player) ) continue;
			spawnArgs.SetInt( "reprisal_pair_side", side );
			spawnArgs.SetVector( "reprisal_pair_peek", goal );
			return true;
		}
	}
	return false;
}

bool idAI::TryFormWaveShieldPair( idAI &rifle, idPlayer &player ) {
	if ( spawnArgs.GetBool("reprisal_plate_gone") ) return false;
	const idVec3 lead = physicsObj.GetOrigin(), rear = rifle.physicsObj.GetOrigin();
	if ( team != rifle.team || !(AI_ENEMY_VISIBLE || rifle.AI_ENEMY_VISIBLE) ||
	     (lead-rear).LengthSqr() > Square(pairJoinDistance + pairSpacing) ||
	     !ZSecCombatReady(&player, true, true) || !rifle.ZSecCombatReady(&player, true, true) ||
	     spawnArgs.GetInt("reprisal_cover_role") || rifle.spawnArgs.GetInt("reprisal_cover_role") ||
	     !physicsObj.OnGround() || !rifle.physicsObj.OnGround() ) return false;
	idVec3 facing = player.GetPhysics()->GetOrigin() - lead;
	facing.z = 0;
	if ( facing.Normalize() < 95.0f ) return false;
	const idVec3 left( -facing.y, facing.x, 0 );
	// Prefer anchoring on a guard's current feet. A guard following a wall or
	// clearing a doorway can instead step into the open space immediately beside it.
	const idVec3 posts[] = { lead, rear, lead + left*56, lead - left*56, lead + facing*56, lead - facing*56 };
	for ( size_t i = 0; i < sizeof(posts)/sizeof(posts[0]); ++i ) {
		const bool fixedRifle = i == 1;
		const idVec3 &anchor = posts[i];
		idVec3 forward = player.GetPhysics()->GetOrigin() - anchor;
		forward.z = 0;
		const float range = forward.Normalize();
		if ( range < 155.0f || range > 1050.0f ) continue;
		const float yaw = forward.ToYaw();
		idVec3 shieldHome, rifleHome, shieldWaypoint, rifleWaypoint;
		const idVec3 side( -forward.y, forward.x, 0 );
		if ( !ShieldPairFloor(fixedRifle ? anchor + forward*pairSpacing : anchor, shieldHome) ||
		     !rifle.ShieldPairFloor(fixedRifle ? anchor : anchor - forward*pairSpacing, rifleHome) ||
		     idMath::Fabs(shieldHome.z-rifleHome.z) > 8.0f ||
		     (lead-shieldHome).LengthSqr() > Square(pairJoinDistance) || (rear-rifleHome).LengthSqr() > Square(pairJoinDistance) ||
		     !ShieldPairLane(shieldHome + idVec3(0,0,50), player) ||
		     !ShieldPairApproach(shieldHome, side, shieldWaypoint) || !rifle.ShieldPairApproach(rifleHome, side, rifleWaypoint) ||
		     !rifle.SelectShieldPairPeek(player, rifleHome, yaw) ) continue;
		if ( i >= 2 ) {
			// The rifle waits for the shield to settle. Its route must also fit
			// around the shield's future body, which isn't in the clip world yet.
			const idBounds &a = physicsObj.GetBounds(), &b = rifle.physicsObj.GetBounds();
			const idBounds occupied( shieldHome + a[0] - b[1], shieldHome + a[1] - b[0] );
			if ( occupied.LineIntersection(rear, rifleWaypoint) || occupied.LineIntersection(rifleWaypoint, rifleHome) ) continue;
			rifle.spawnArgs.SetBool( "reprisal_pair_wait", true );
		}
		spawnArgs.Set( "reprisal_pair_peer", rifle.GetName() );
		rifle.spawnArgs.Set( "reprisal_pair_peer", GetName() );
		spawnArgs.SetBool( "reprisal_pair_shield", true );
		spawnArgs.SetVector( "reprisal_pair_home", shieldHome );
		rifle.spawnArgs.SetVector( "reprisal_pair_home", rifleHome );
		if ( shieldWaypoint != shieldHome ) spawnArgs.SetVector( "reprisal_pair_via", shieldWaypoint );
		if ( rifleWaypoint != rifleHome ) rifle.spawnArgs.SetVector( "reprisal_pair_via", rifleWaypoint );
		spawnArgs.SetFloat( "reprisal_pair_yaw", yaw );
		rifle.spawnArgs.SetFloat( "reprisal_pair_yaw", yaw );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Wave shield pair %s with %s at %s / %s\n",
		     GetName(), rifle.GetName(), shieldHome.ToString(1), rifleHome.ToString(1) );
		return true;
	}
	return false;
}

void idAI::SetShieldPairStage( shieldPairStage_t stage ) {
	const int now = gameLocal.time;
	const int previous = spawnArgs.GetInt( "reprisal_pair_stage" );
	const char *torso = "range_attack_aim", *legs = "idle";
	int duration = 0;
	switch ( stage ) {
		case PAIR_BRACE:
			duration = 1100;
			break;
		case PAIR_FORM:
			legs = "walk";
			duration = 3400;
			break;
		case PAIR_WAIT:
			torso = legs = "crouch_range_attack_aim";
			duration = 3700;
			break;
		case PAIR_HIDE:
			if ( spawnArgs.GetBool("reprisal_pair_switch") ) {
				spawnArgs.SetInt( "reprisal_pair_side", -spawnArgs.GetInt("reprisal_pair_side", "1") );
				spawnArgs.Delete( "reprisal_pair_switch" );
			}
			torso = legs = "crouch_range_attack_aim";
			duration = 1300;
			break;
		case PAIR_OUT:
		case PAIR_BACK: {
			const bool right = spawnArgs.GetInt("reprisal_pair_side") > 0;
			legs = (right == (stage == PAIR_OUT)) ? "step_right" : "step_left";
			duration = 1400;
			break;
		}
		case PAIR_PISTOL:
		case PAIR_FIRE:
			torso = "range_attack_loop";
			spawnArgs.SetInt( "reprisal_pair_rounds", 0 );
			duration = 900;
			break;
		default:
			break;
	}
	StopMove( MOVE_STATUS_DONE );
	spawnArgs.SetInt( "reprisal_pair_stage", stage );
	spawnArgs.SetInt( "reprisal_pair_until", now + duration );
	if ( stage != PAIR_PISTOL && previous != PAIR_PISTOL ) {
		animator.CycleAnim( ANIMCHANNEL_LEGS, animator.GetAnim(legs), now, 110 );
	}
	if ( stage == PAIR_FIRE || stage == PAIR_PISTOL ) {
		animator.PlayAnim( ANIMCHANNEL_TORSO, animator.GetAnim(torso), now, 75 );
	} else {
		animator.CycleAnim( ANIMCHANNEL_TORSO, animator.GetAnim(torso), now, 110 );
		animator.CurrentAnim(ANIMCHANNEL_TORSO)->AllowFrameCommands( false );
	}
	if ( g_debugDamage.GetBool() ) {
		static const char *names[] = { "none", "brace", "hide", "out", "burst", "back", "pistol", "form", "wait" };
		gameLocal.Printf( "Shield pair %s %s at %d pos %s\n", GetName(), names[stage], now, physicsObj.GetOrigin().ToString(1) );
	}
}

void idAI::ReleaseShieldPair() {
	idEntity *other = gameLocal.FindEntity( spawnArgs.GetString("reprisal_pair_peer") );
	const bool controlled = spawnArgs.GetInt("reprisal_pair_stage") != PAIR_NONE;
	spawnArgs.Delete( "reprisal_pair_peer" );
	spawnArgs.Delete( "reprisal_pair_stage" );
	if ( spawnArgs.FindKey("reprisal_pair_home") ) {
		spawnArgs.Delete( "reprisal_pair_home" );
		spawnArgs.Delete( "reprisal_pair_via" );
		spawnArgs.Delete( "reprisal_pair_wait" );
		spawnArgs.Delete( "reprisal_pair_yaw" );
		spawnArgs.Delete( "reprisal_pair_misses" );
		spawnArgs.Delete( "reprisal_pair_blanks" );
		spawnArgs.Delete( "reprisal_pair_switch" );
		spawnArgs.SetInt( "reprisal_pair_retry", gameLocal.time + 7000 );
	}
	if ( other && other->IsType(idAI::Type) && !idStr::Cmp(other->spawnArgs.GetString("reprisal_pair_peer"), GetName()) ) {
		static_cast<idAI *>(other)->ReleaseShieldPair();
	}
	if ( !controlled ) return;
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Shield pair %s released at %d\n", GetName(), gameLocal.time );
	if ( health <= 0 || IsHidden() || !state || state != idealState || AI_PAIN || AttackInterrupted() || ZSecDodgeAnim() ||
	     move.moveType != MOVETYPE_ANIM || num_cinematics || gameLocal.inCinematic ||
	     (!StandardZSecCombat(state) && idStr::Icmp(state->Name(),"monster_base::state_LostCombat")) ) return;
	animator.CurrentAnim(ANIMCHANNEL_TORSO)->AllowFrameCommands( false );
	ResumeZSecCombat();
}

bool idAI::UpdateShieldPair() {
	const int now = gameLocal.time;
	shieldPairStage_t stage = static_cast<shieldPairStage_t>(spawnArgs.GetInt("reprisal_pair_stage"));
	idEntity *other = gameLocal.FindEntity( spawnArgs.GetString("reprisal_pair_peer") );
	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( !other || !other->IsType(idAI::Type) || other->health <= 0 || !player || health <= 0 || player->health <= 0 ) {
		ReleaseShieldPair();
		return false;
	}
	idAI *peer = static_cast<idAI *>(other);
	if ( idStr::Cmp(peer->spawnArgs.GetString("reprisal_pair_peer"), GetName()) ||
	     peer->team != team || peer->move.moveType != MOVETYPE_ANIM ) {
		ReleaseShieldPair();
		return false;
	}
	const bool combat = state && (StandardZSecCombat(state) || !idStr::Icmp(state->Name(),"monster_base::state_LostCombat"));
	if ( IsHidden() || num_cinematics || gameLocal.inCinematic || player->fl.notarget || player->IsHidden() ||
	     player->GetInfluenceLevel() || !combat || state != idealState || enemy.GetEntity() != player ||
	     AI_PAIN || AttackInterrupted() || ZSecDodgeAnim() || move.moveType != MOVETYPE_ANIM ) {
		if ( stage != PAIR_NONE || spawnArgs.FindKey("reprisal_pair_home") ) ReleaseShieldPair();
		return false;
	}

	const bool wavePair = spawnArgs.FindKey("reprisal_pair_home") != NULL;
	const idVec3 home = spawnArgs.GetVector( "reprisal_pair_home", spawnArgs.GetString("origin") );
	const idVec3 here = physicsObj.GetOrigin();
	const idVec3 up = -physicsObj.GetGravityNormal();
	idVec3 incoming = player->GetPhysics()->GetOrigin() - home;
	incoming -= up * (incoming * up);
	const float distance = incoming.Normalize();
	const float yaw = spawnArgs.GetFloat( "reprisal_pair_yaw", spawnArgs.GetString("angle") );
	const idVec3 front = idAngles( 0, yaw, 0 ).ToForward();
	const bool forming = wavePair && (stage == PAIR_NONE || stage == PAIR_FORM || stage == PAIR_WAIT);
	if ( distance < 95.0f || incoming * front < 0.89f || (here-home).LengthSqr() > Square(forming ? pairJoinDistance + 4.0f : 120.0f) ||
	     ( stage != PAIR_NONE && (peer->AttackInterrupted() || peer->AI_PAIN) ) ) {
		ReleaseShieldPair();
		return false;
	}
	if ( stage == PAIR_NONE ) {
		if ( !wavePair && (here-home).LengthSqr() > Square(23.0f) ) { ReleaseShieldPair(); return false; }
		stage = spawnArgs.GetBool("reprisal_pair_shield") ? PAIR_BRACE : PAIR_HIDE;
		if ( wavePair && (here-home).LengthSqr() > Square(2.0f) ) stage = PAIR_FORM;
		if ( spawnArgs.GetBool("reprisal_pair_wait") ) stage = PAIR_WAIT;
		SetShieldPairStage( stage );
		spawnArgs.SetInt( "reprisal_pair_join", now + 4200 );
		spawnArgs.SetInt( "reprisal_pair_lost", now + 6500 );
	}
	// The retail relay releases the second guard 1.5 s later. If he never reaches
	// combat, or a later script takes either guard away, let the survivor act.
	if ( (!peer->spawnArgs.GetInt("reprisal_pair_stage") && now >= spawnArgs.GetInt("reprisal_pair_join")) ||
	     (peer->spawnArgs.GetInt("reprisal_pair_stage") && (peer->IsHidden() || peer->num_cinematics)) ) {
		ReleaseShieldPair();
		return false;
	}
	if ( AI_ENEMY_VISIBLE || (!peer->IsHidden() && peer->enemy.GetEntity() == player && peer->AI_ENEMY_VISIBLE) ) {
		if ( spawnArgs.GetInt("reprisal_pair_lost") < now + 2000 ) spawnArgs.SetInt( "reprisal_pair_lost", now + 3000 );
	} else if ( now >= spawnArgs.GetInt("reprisal_pair_lost") ) {
		ReleaseShieldPair();
		return false;
	}

	const bool via = stage == PAIR_FORM && spawnArgs.FindKey("reprisal_pair_via");
	const idVec3 approach = via ? spawnArgs.GetVector("reprisal_pair_via") : home;
	TurnToward( stage == PAIR_FORM ? approach : player->GetEyePosition() );
	Turn();
	idVec3 step = vec3_origin;
	const int until = spawnArgs.GetInt( "reprisal_pair_until" );
	if ( stage == PAIR_WAIT ) {
		if ( peer->spawnArgs.GetInt("reprisal_pair_stage") == PAIR_BRACE ) {
			spawnArgs.Delete( "reprisal_pair_wait" );
			SetShieldPairStage( PAIR_FORM );
		} else if ( now >= until ) { ReleaseShieldPair(); return false; }
	} else if ( stage == PAIR_FORM ) {
		step = approach - here;
		step -= up * (step * up);
		const float remaining = step.Normalize();
		if ( remaining <= 1.5f ) {
			step.Zero();
			if ( via ) spawnArgs.Delete( "reprisal_pair_via" );
			else SetShieldPairStage( spawnArgs.GetBool("reprisal_pair_shield") ? PAIR_BRACE : PAIR_HIDE );
		} else if ( now >= until ) { ReleaseShieldPair(); return false; }
		else step *= Min( remaining, 100.0f * MS2SEC(gameLocal.msec) );
	} else if ( stage == PAIR_BRACE && now >= until && AI_ENEMY_VISIBLE &&
	     now < peer->spawnArgs.GetInt("reprisal_pair_until") && ShieldPairRifleInCover(peer) ) {
		// The rifle has reached cover. Use the shield model's standing pistol animation,
		// whose frame command supplies both the report and the shot from the barrel.
		idVec3 muzzle;
		idMat3 axis;
		GetMuzzle( "pistol", muzzle, axis );
		if ( ShieldPairLane(muzzle, *player) ) {
			SetShieldPairStage( PAIR_PISTOL );
		} else {
			spawnArgs.SetInt( "reprisal_pair_until", now + 200 );
		}
	} else if ( stage == PAIR_PISTOL ) {
		if ( now >= until || animator.CurrentAnim(ANIMCHANNEL_TORSO)->IsDone(now) || !ShieldPairRifleInCover(peer) ) {
			SetShieldPairStage( PAIR_BRACE );
		}
	} else if ( stage == PAIR_HIDE && now >= until && !peer->IsHidden() && peer->spawnArgs.GetInt("reprisal_pair_stage") == PAIR_BRACE ) {
		if ( SelectShieldPairPeek(*player, home, yaw) ) {
			spawnArgs.Delete( "reprisal_pair_misses" );
			SetShieldPairStage( PAIR_OUT );
		} else {
			const int misses = spawnArgs.GetInt("reprisal_pair_misses") + 1;
			if ( misses >= 5 ) { ReleaseShieldPair(); return false; }
			spawnArgs.SetInt( "reprisal_pair_misses", misses );
			spawnArgs.SetInt( "reprisal_pair_until", now + 350 );
		}
	} else if ( stage == PAIR_OUT || stage == PAIR_BACK ) {
		const idVec3 goal = stage == PAIR_OUT ? spawnArgs.GetVector("reprisal_pair_peek") : home;
		step = goal - here;
		step -= up * (step * up);
		const float remaining = step.Normalize();
		// Stop the outward step as soon as both the eyes and muzzle have
		// cleared the shield. The three-round cap and return path stay intact.
		bool readyToFire=false;
		if ( stage==PAIR_OUT && remaining<22.f && AI_ENEMY_VISIBLE && IsCampaignSMGGuard() &&
		     animator.GetJointHandle("barrel")!=INVALID_JOINT ) {
			idVec3 muzzle; idMat3 axis;
			GetMuzzle("barrel",muzzle,axis);
			readyToFire=ShieldPairLane(muzzle,*player);
		}
		if ( remaining <= 1.5f || readyToFire ) {
			step.Zero();
			SetShieldPairStage( stage == PAIR_OUT ? PAIR_FIRE : PAIR_HIDE );
		} else if ( now >= until ) {
			if ( stage == PAIR_BACK ) { ReleaseShieldPair(); return false; }
			step.Zero();
			SetShieldPairStage( PAIR_BACK );
		} else {
			step *= Min( remaining, 112.0f * MS2SEC(gameLocal.msec) );
		}
	} else if ( stage == PAIR_FIRE ) {
		const int fired = spawnArgs.GetInt( "reprisal_pair_rounds" );
		if ( fired >= 3 || now >= until || !AI_ENEMY_VISIBLE ) {
			if ( !fired ) {
				const int blanks = spawnArgs.GetInt("reprisal_pair_blanks") + 1;
				if ( blanks >= 2 ) { ReleaseShieldPair(); return false; }
				spawnArgs.SetInt( "reprisal_pair_blanks", blanks );
				// Try the other shoulder after returning on the current leg animation.
				spawnArgs.SetBool( "reprisal_pair_switch", true );
			} else {
				spawnArgs.Delete( "reprisal_pair_blanks" );
			}
			SetShieldPairStage( PAIR_BACK );
		} else if ( animator.CurrentAnim(ANIMCHANNEL_TORSO)->IsDone(now) ) {
			animator.PlayAnim( ANIMCHANNEL_TORSO, animator.GetAnim("range_attack_loop"), now, 40 );
		}
	}
	physicsObj.SetDelta( step );
	physicsObj.ForceDeltaMove( false );
	RunPhysics();
	AI_ONGROUND = physicsObj.OnGround();
	if ( here != physicsObj.GetOrigin() ) TouchTriggers();
	return true;
}

namespace {
const int seatDuration = 4960;
const char *SeatJoint( const idDict &args ) {
	const char *def=args.GetString("def_projectile");
	if ( !idStr::Icmp(def,"projectile_bullet_zsec_pistol") ) return "pistol";
	if ( !idStr::Icmp(def,"projectile_bullet_zsec_shotgun") ||
	     !idStr::Icmp(def,"projectile_bullet_zsec_machinegun") || args.GetBool("reprisal_plasma_rifle") ) return "barrel";
	return NULL;
}
}

void idAI::TryLastStand() {
	idPlayer *player=gameLocal.GetLocalPlayer();
	const char *joint=SeatJoint(spawnArgs);
	const bool practice=spawnArgs.GetBool("reprisal_range_seated") &&
		idStr::FindText(gameLocal.GetMapName(),"reprisal_module_range",false)>=0;
	if ( !player || !joint || !projectileDef || !CanGloryStagger() || !physicsObj.OnGround() ||
	     enemy.GetEntity()!=player || player->health<=0 || gameLocal.GetCamera() || (!practice && !StandardZSecCombat(state)) ||
	     spawnArgs.GetBool("reprisal_range_disarmed") || spawnArgs.GetInt("remake_sever_mask") ||
	     spawnArgs.GetInt("reprisal_pair_stage") || spawnArgs.GetInt("reprisal_cover_role") ||
	     spawnArgs.GetBool("reprisal_seat_used") || animator.GetJointHandle(joint)==INVALID_JOINT ||
	     !animator.GetAnim("range_attack_aim") || GetPhysics()->GetGravityNormal().z>-.99f ) return;

	const idVec3 org=physicsObj.GetOrigin(), f=viewAxis[0], left=viewAxis[1];
	const float range=(player->GetPhysics()->GetOrigin()-org)*f;
	if ( range<54 || range>840 || NearDoor(org) ) return;
	// Only lean against fixed geometry. Require support for both shoulders
	// and the pelvis, a flat floor under both heels and space for the knees.
	trace_t tr;
	float gap=0;
	for ( int i=-1; i<=1; ++i ) {
		const idVec3 back=org+left*(i*8.f)+idVec3(0,0,i?32:11);
		gameLocal.clip.TracePoint(tr,back,back-f*28.f,MASK_SOLID,this);
		if ( tr.fraction>=1 || tr.c.entityNum!=ENTITYNUM_WORLD || tr.c.normal*f<.91f ||
		     tr.fraction<.34f || (i!=-1 && idMath::Fabs(gap-tr.fraction*28)>4) ) return;
		gap=tr.fraction*28;
		if ( !i ) continue;
		const idVec3 heel=org+f*26.f+left*(i*9.f)+idVec3(0,0,9);
		gameLocal.clip.TracePoint(tr,heel,heel-idVec3(0,0,15),MASK_SOLID,this);
		if ( tr.fraction>=1 || tr.c.normal.z<.92f || idMath::Fabs(org.z-tr.endpos.z)>3 ) return;
	}
	const idBounds legRoom(idVec3(-5,-5,-5),idVec3(5,5,5));
	const idVec3 knee=org+idVec3(0,0,12);
	gameLocal.clip.TraceBounds(tr,knee,knee+f*32,legRoom,MASK_MONSTERSOLID,this);
	// The longer aim clips sweep vertically. Freeze the level pose for the seated animation.
	const int aimFrame = (animator.NumFrames(animator.GetAnim("range_attack_aim"))+1)/2;
	// A hand-placed training target can wait for the other lanes to be
	// finished. The campaign always uses the normal five-second reaction.
	const int wait=practice ? 1800000 : 0;
	if ( tr.fraction<1 || !StartCombatReaction("range_attack_aim",seatDuration+wait,aimFrame) ) return;
	if ( wait ) spawnArgs.SetInt("reprisal_seat_wait",wait);
	StopMove(MOVE_STATUS_DONE);
	RemoveProjectile();
	walkIK.ClearJointMods();
	spawnArgs.SetBool("reprisal_seat_used",true);
	spawnArgs.SetInt("reprisal_seat_start",gameLocal.time);
	spawnArgs.SetVector("reprisal_seat_anchor",org);
	spawnArgs.SetFloat("reprisal_seat_back",Min(gap-7.f,15.f));
	spawnArgs.SetInt("reprisal_seat_next",gameLocal.time+1180);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Last Stand seated %s gap %.1f\n",GetName(),gap);
}

bool idAI::UpdateLastStand() {
	const int now=gameLocal.time, start=spawnArgs.GetInt("reprisal_seat_start");
	const int wait=spawnArgs.GetInt("reprisal_seat_wait");
	const int end=start+seatDuration+wait;
	idPlayer *player=gameLocal.GetLocalPlayer();
	const char *joint=SeatJoint(spawnArgs);
	const bool owns=combatReactUntil==end;
	if ( !owns || !CanGloryStagger() || !player || !joint || player->health<=0 || enemy.GetEntity()!=player ||
	     gameLocal.GetCamera() || spawnArgs.GetBool("reprisal_range_disarmed") || spawnArgs.GetInt("remake_sever_mask") ||
	     !physicsObj.OnGround() || (physicsObj.GetOrigin()-spawnArgs.GetVector("reprisal_seat_anchor")).LengthSqr()>25 ) {
		// Death, disarm and knockdown own their own poses. Do not clear them.
		if ( owns ) {
			animator.Clear(ANIMCHANNEL_ALL,now,120);
			combatReactUntil=combatBlendOutAt=0;
		}
		static const char *keys[]={ "start","anchor","back","next","shot","aim","warn","brace","wait" };
		for ( const char *key : keys )
			spawnArgs.Delete(va("reprisal_seat_%s",key));
		animator.ForceUpdate();
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Last Stand released %s age %d\n",GetName(),now-start);
		return false;
	}
	animator.ForceUpdate();
	if ( now>=end-970 || now<start+wait ) return true;
	// Freeze the arms only during a committed seated finisher. An interrupt
	// immediately hands control back, even if a save was made in the wind-up.
	if ( spawnArgs.FindKey("reprisal_seat_brace") ) {
		if ( now < spawnArgs.GetInt("reprisal_seat_brace") &&
		     player->spawnArgs.GetInt("reprisal_stomp_target")==gameLocal.GetSpawnId(this) &&
		     !player->spawnArgs.GetBool("reprisal_stomp_done") ) return true;
		spawnArgs.Delete("reprisal_seat_brace");
	}
	const idVec3 torso=physicsObj.GetOrigin()+idVec3(0,0,33);
	const idVec3 toPlayer=player->GetPhysics()->GetAbsBounds().GetCenter()-torso;
	const float yaw=idMath::AngleDelta(toPlayer.ToYaw(),current_yaw);
	const float pitch=idMath::AngleNormalize180(toPlayer.ToPitch());
	idVec3 aim=spawnArgs.GetVector("reprisal_seat_aim");
	const float step=Max(1,now-gameLocal.previousTime)*.095f;
	aim.x+=idMath::ClampFloat(-step,step,idMath::ClampFloat(-22,20,pitch)-aim.x);
	aim.y+=idMath::ClampFloat(-step,step,idMath::ClampFloat(-37,37,yaw)-aim.y);
	spawnArgs.SetVector("reprisal_seat_aim",aim);
	if ( now<spawnArgs.GetInt("reprisal_seat_next") ) return true;
	spawnArgs.SetInt("reprisal_seat_next",now+160);
	if ( idMath::Fabs(yaw-aim.y)>6 || idMath::Fabs(pitch-aim.x)>13 || toPlayer*viewAxis[0]<35 ||
	     toPlayer.LengthSqr()>Square(880.f) || !CanSee(player,false) ) return true;
	idVec3 muzzle;
	idMat3 axis;
	GetMuzzle(joint,muzzle,axis);
	trace_t line;
	gameLocal.clip.TracePoint(line,torso,muzzle,MASK_SHOT_BOUNDINGBOX,this);
	if ( line.fraction<1 || !ShieldPairLane(muzzle,*player) ) return true;
	const bool plasma=spawnArgs.GetBool("reprisal_plasma_rifle");
	if ( plasma && !spawnArgs.GetBool("reprisal_seat_warn") ) {
		PlasmaRifleWarning(joint);
		spawnArgs.SetBool("reprisal_seat_warn",true);
		spawnArgs.SetInt("reprisal_seat_next",now+210);
		return true;
	}
	spawnArgs.Delete("reprisal_seat_warn");
	if ( !LaunchProjectile(joint,player,true,true) ) return true;
	const bool pump=!idStr::Icmp(spawnArgs.GetString("def_projectile"),"projectile_bullet_zsec_shotgun");
	if ( !IsCampaignSMGGuard() && !plasma )
		StartSoundShader(declManager->FindSound(pump?"monster_shotgun_fire":"monster_pistol_fire"),SND_CHANNEL_WEAPON,0,false,NULL);
	spawnArgs.SetInt("reprisal_seat_shot",now);
	spawnArgs.SetInt("reprisal_seat_next",now+(pump?1570:plasma?530:IsCampaignSMGGuard()?640:1030));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Last Stand shot %s age %d from %s\n",GetName(),now-start,muzzle.ToString(1));
	return true;
}

bool idAI::IsCampaignSMGGuard() const {
	return !gameLocal.isMultiplayer && !spawnArgs.GetBool( "reprisal_plasma_rifle" ) &&
	       !idStr::Icmp( spawnArgs.GetString( "def_projectile" ), "projectile_bullet_zsec_machinegun" );
}

bool idAI::ZSecCoverSurface( int entityNum ) {
	if ( entityNum == ENTITYNUM_WORLD ) return true;
	idEntity *ent = gameLocal.entities[entityNum];
	return ent && (ent->IsType(idStaticEntity::Type) || ent->IsType(idDoor::Type) ||
	               ent->IsType(idMoveable::Type));
}

bool idAI::ZSecCombatReady( idPlayer *player, bool rifleSpacing, bool wavePair ) const {
	if ( spawnArgs.GetBool( "reprisal_range_disarmed" ) ) return false;
	const bool searching = rifleSpacing && AI_ENEMY_VISIBLE && state && !idStr::Icmp(state->Name(), "monster_base::state_LostCombat");
	if ( !player || spawnArgs.FindKey("reprisal_pair_peer") || enemy.GetEntity() != player || team == player->team || player->health <= 0 ||
	     player->IsHidden() || player->fl.notarget || player->GetInfluenceLevel() || gameLocal.inCinematic ||
	     health <= 0 || IsHidden() || fl.isDormant || num_cinematics || !allowMove ||
	     move.moveType != MOVETYPE_ANIM || AttackInterrupted() || AI_PAIN || !projectileDef ||
	     (!StandardZSecCombat(state) && !searching) || state != idealState || idStr::Icmp(scriptObject.GetTypeName(), "monster_zombie_security_pistol") ||
	     ZSecDodgeAnim() ) return false;
	const char *torso = GetAnimState( ANIMCHANNEL_TORSO );
	if ( !idStr::Icmp(torso, "Torso_TurretAttack") || !idStr::Icmp(torso, "Torso_Pain") ) return false;
	return move.moveCommand == MOVE_NONE || move.moveCommand == MOVE_FACE_ENEMY ||
	       move.moveCommand == MOVE_TO_ENEMY || move.moveCommand == MOVE_TO_ATTACK_POSITION ||
	       ((searching || wavePair) && move.moveCommand == MOVE_WANDER) ||
	       (wavePair && (move.moveCommand == MOVE_OUT_OF_RANGE || move.moveCommand == MOVE_TO_COVER)) ||
	       (move.moveCommand == MOVE_TO_POSITION && ((rifleSpacing && OwnsZSecRetreat()) || spawnArgs.GetInt("reprisal_cover_role") == COVER_MOVER));
}

bool idAI::FindZSecSideMove( const idVec3 &mark, idVec3 &destination ) const {
	const idVec3 origin = physicsObj.GetOrigin();
	const idVec3 up = -physicsObj.GetGravityNormal();
	idVec3 forward = mark - origin;
	forward -= up * (forward * up);
	if ( forward.Normalize() < 1.0f ) return false;
	const idVec3 side = up.Cross( forward );
	const int fromArea = PointReachableAreaNum( origin );
	if ( !fromArea ) return false;
	idBounds walking = physicsObj.GetBounds();
	walking[0].z += 4.0f; // Permit floor contact while testing full-height horizontal clearance.
	const bool mapped = *spawnArgs.GetString( "reprisal_drill_pair" ) != '\0';
	idVec3 mappedGoal;
	if ( mapped && (!spawnArgs.GetVector("reprisal_drill_goal", "0 0 0", mappedGoal) ||
	     (mappedGoal-origin).LengthSqr() > Square(384.0f) || ReachedPos(mappedGoal,MOVE_TO_POSITION)) ) return false;
	const float offsets[] = {112.0f, -112.0f, 76.0f, -76.0f};
	for ( int i = 0; i < (mapped ? 1 : 4); ++i ) {
		const idVec3 proposed = mapped ? mappedGoal : origin + side * offsets[i] + forward * 22.0f;
		trace_t floor, sweep;
		gameLocal.clip.TracePoint( floor, proposed + up*24, proposed - up*44, MASK_SOLID, this );
		if ( floor.fraction >= 1.0f || floor.c.normal*up < 0.72f ) continue;
		idVec3 goal = floor.endpos;
		const int area = PointReachableAreaNum( goal, 1.0f );
		if ( !area ) continue;
		aas->PushPointIntoAreaNum( area, goal );
		if ( (goal-floor.endpos).LengthSqr() > Square(18.0f) || (!mapped && NearDoor(goal)) ) continue;
		// The mapped side bay has a jamb. AnimMove follows AAS waypoints and
		// handles moving obstacles en route; a sweep straight to the far bay
		// would reject a perfectly walkable route. Check the actual landing pad.
		gameLocal.clip.TraceBounds( sweep, mapped ? goal : origin, goal, walking, MASK_MONSTERSOLID, this );
		aasPath_t path;
		if ( sweep.fraction < 1.0f || !PathToGoal(path, fromArea, origin, area, goal) ) continue;
		destination = goal;
		return true;
	}
	return false;
}

void idAI::ResumeZSecCombat() {
	animator.Clear( ANIMCHANNEL_TORSO, gameLocal.time, 80 );
	animator.Clear( ANIMCHANNEL_LEGS, gameLocal.time, 80 );
	// The paused combat coroutine may have been inside stand_attack/crouch_attack.
	// Resume at its normal decision point and release the old animation wait.
	int *fire = reinterpret_cast<int *>( scriptObject.GetVariable("fire", ev_boolean) );
	int *crouched = reinterpret_cast<int *>( scriptObject.GetVariable("crouch_fire", ev_boolean) );
	if ( fire ) *fire = 0;
	if ( crouched ) *crouched = 0;
	animPrefix.Clear();
	SetWaitState( "" );
	SetAnimState( ANIMCHANNEL_LEGS, "Legs_Idle", 3 );
	SetAnimState( ANIMCHANNEL_TORSO, "Torso_Idle", 3 );
	SetState( state );
}

void idAI::EndZSecCover() {
	const int role = spawnArgs.GetInt( "reprisal_cover_role" );
	if ( !role ) return;
	const bool drill = *spawnArgs.GetString("reprisal_drill_pair") != '\0';
	idEntityPtr<idEntity> peer;
	peer.SetSpawnId( spawnArgs.GetInt("reprisal_cover_peer") );
	spawnArgs.SetInt( "reprisal_cover_role", COVER_NONE );
	spawnArgs.Delete( "reprisal_cover_peer" );
	spawnArgs.Delete( "reprisal_cover_seen" );
	{
		spawnArgs.Delete( "reprisal_drill_step_at" );
		spawnArgs.Delete( "reprisal_drill_reacquired" );
		// Release both halves in the same game tick, even when the shooter
		// enters a pain or death state after the mover has already thought.
		idEntity *other = peer.GetEntity();
		if ( other && other->IsType(idAI::Type) &&
		     other->spawnArgs.GetInt("reprisal_cover_peer") == gameLocal.GetSpawnId(this) ) {
			static_cast<idAI *>(other)->EndZSecCover();
		}
	}
	if ( role == COVER_MOVER && move.moveCommand == MOVE_TO_POSITION &&
	     (move.moveDest-spawnArgs.GetVector("reprisal_cover_goal")).LengthSqr() < Square(4.0f) ) StopMove( MOVE_STATUS_DONE );
	idAnimBlend *torso = animator.CurrentAnim( ANIMCHANNEL_TORSO );
	if ( role == COVER_SHOOTER && !idStr::Icmp(torso->AnimName(), "range_attack_loop") ) torso->AllowFrameCommands( false );
	// A hurt actor or a scripted takeover already owns the animation and script flags.
	// Release the cover loop without replacing the new pose or spending its pain event.
	if ( health <= 0 || IsHidden() || !StandardZSecCombat(state) || state != idealState || num_cinematics ||
	     gameLocal.inCinematic || move.moveType != MOVETYPE_ANIM || AttackInterrupted() || AI_PAIN ||
	     !idStr::Icmp(GetAnimState(ANIMCHANNEL_TORSO), "Torso_Pain") || ZSecDodgeAnim() ) return;
	ResumeZSecCombat();
	if ( drill && role == COVER_MOVER ) spawnArgs.SetInt( "reprisal_drill_brace_until", gameLocal.time + 420 );
}

bool idAI::UpdateZSecCover() {
	if ( !aas || gameLocal.isMultiplayer || idStr::Icmp(scriptObject.GetTypeName(), "monster_zombie_security_pistol") ) return false;
	idPlayer *player = gameLocal.GetLocalPlayer();
	const int now = gameLocal.time;
	const int role = spawnArgs.GetInt( "reprisal_cover_role" );
	if ( ZSecDodgeAnim() ) {
		if ( role ) EndZSecCover();
		return false;
	}
	const bool ready = ZSecCombatReady( player );
	const char *drill = spawnArgs.GetString( "reprisal_drill_pair" );
	// An SMG can also be the covering weapon during regular encounters.
	// Never fire at updated hidden player coordinates, only the cover edge.
	if ( role ) {
		idEntityPtr<idEntity> ref;
		ref.SetSpawnId( spawnArgs.GetInt("reprisal_cover_peer") );
		idEntity *other = ref.GetEntity();
		const bool waiting = *drill && role == COVER_MOVER && spawnArgs.FindKey("reprisal_drill_step_at");
		bool reacquired = AI_ENEMY_VISIBLE;
		if ( *drill ) {
			// A short peek gives the player a chance to wound the covering arm.
			// The mover can also see around the corner before reaching the mark.
			reacquired = false;
			if ( role == COVER_SHOOTER && AI_ENEMY_VISIBLE ) {
				const int since = spawnArgs.GetInt( "reprisal_drill_reacquired" );
				if ( !since ) spawnArgs.SetInt( "reprisal_drill_reacquired", now );
				else reacquired = now - since >= 380;
			} else if ( spawnArgs.FindKey("reprisal_drill_reacquired") ) {
				spawnArgs.Delete( "reprisal_drill_reacquired" );
			}
		}
		if ( !ready || !other || !other->IsType(idAI::Type) || other->spawnArgs.GetInt("reprisal_cover_peer") != gameLocal.GetSpawnId(this) ||
		     !other->spawnArgs.GetInt("reprisal_cover_role") || !static_cast<idAI *>(other)->ZSecCombatReady(player) ||
		     now >= spawnArgs.GetInt("reprisal_cover_until") || reacquired ||
		     (role == COVER_MOVER && !waiting && (move.moveCommand != MOVE_TO_POSITION || move.moveStatus != MOVE_STATUS_MOVING)) ) {
			EndZSecCover();
			return *drill && role == COVER_MOVER && now < spawnArgs.GetInt("reprisal_drill_brace_until");
		}
		if ( waiting ) {
			const int stepAt = spawnArgs.GetInt( "reprisal_drill_step_at" );
			if ( !stepAt && other->spawnArgs.GetInt("reprisal_cover_shots") > 0 ) {
				const char *voice=spawnArgs.GetString("snd_squad_move","enpro_moving_in");
				const idSoundShader *callout=!idStr::Icmp(voice,"enpro_moving_in") ?
					declManager->FindSound("rp_possessed_moving_in",false) : NULL;
				if ( !callout ) callout=declManager->FindSound(voice);
				int length = 0;
				StartSoundShader( callout, SND_CHANNEL_VOICE, 0, false, &length );
				chat_time = Max( chat_time, now + Max(length, 600) );
				spawnArgs.SetInt( "reprisal_drill_step_at", now + 200 );
			} else if ( stepAt && now >= stepAt ) {
				// Recheck the lane after the cue, in case the marine kicked a crate into it.
				idVec3 goal;
				if ( !FindZSecSideMove(other->spawnArgs.GetVector("reprisal_cover_aim"), goal) || !MoveToPosition(goal) ) {
					EndZSecCover();
					return now < spawnArgs.GetInt("reprisal_drill_brace_until");
				}
				spawnArgs.SetVector( "reprisal_cover_goal", goal );
				spawnArgs.Delete( "reprisal_drill_step_at" );
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Cover move %s to %s\n",GetName(),goal.ToString(1));
				const int run = animator.GetAnim("run");
				animator.CycleAnim( ANIMCHANNEL_LEGS, run, now, 100 );
				animator.CycleAnim( ANIMCHANNEL_TORSO, run, now, 100 );
				animator.CurrentAnim(ANIMCHANNEL_TORSO)->AllowFrameCommands( false );
			}
		}
		if ( role == COVER_SHOOTER ) {
			const idVec3 mark = spawnArgs.GetVector("reprisal_cover_aim");
			if ( spawnArgs.FindKey("reprisal_drill_obstacle") && now >= spawnArgs.GetInt("reprisal_drill_cover_check") ) {
				// The obstacle can move or be destroyed after the last round, while the
				// other guard is still crossing. Check only the remembered surface.
				spawnArgs.SetInt( "reprisal_drill_cover_check", now + 100 );
				const idVec3 eye = GetEyePosition();
				idVec3 toward = mark - eye;
				toward.Normalize();
				trace_t tr;
				gameLocal.clip.TracePoint( tr, eye, mark + toward * 12.0f, MASK_SOLID | CONTENTS_MOVEABLECLIP, this );
				if ( tr.fraction == 1.0f || tr.c.entityNum != spawnArgs.GetInt("reprisal_drill_obstacle") ||
				     (tr.endpos - mark).LengthSqr() > Square(18.0f) ) {
					EndZSecCover();
					return false;
				}
			}
			TurnToward( mark );
			idAnimBlend *fire = animator.CurrentAnim( ANIMCHANNEL_TORSO );
			if ( spawnArgs.GetInt("reprisal_cover_shots") >= (IsCampaignSMGGuard()?6:3) ) {
				fire->AllowFrameCommands( false );
			} else if ( fire->IsDone(now) ) {
				// Play discrete retail clips: cycling a frame-one muzzle event can
				// issue it twice on consecutive ticks when a loop lands exactly on zero.
				animator.PlayAnim( ANIMCHANNEL_TORSO, animator.GetAnim("range_attack_loop"), now, 40 );
			}
		}
		AI_HIT_ENEMY = false;
		return true;
	}
	// A guard can see the marine during its retail alert animation. Remember
	// that glimpse for the drill, but wait for combat before taking its anims.
	const bool designated = *drill && spawnArgs.GetInt("reprisal_drill_role") == COVER_SHOOTER;
	const bool alertSight = designated && player && enemy.GetEntity() == player && health > 0 && !IsHidden() &&
	                        !gameLocal.inCinematic && !num_cinematics && !player->fl.notarget &&
	                        player->health > 0 && !player->IsHidden() && !player->GetInfluenceLevel();
	if ( !ready && !(alertSight && AI_ENEMY_VISIBLE) ) return false;
	if ( *drill && !designated ) {
		// Let the surviving mover plant its feet after losing covering fire.
		return now < spawnArgs.GetInt("reprisal_drill_brace_until");
	}
	if ( ready && !*drill && player && AI_ENEMY_VISIBLE && TryLowCover(*player) ) return true;
	const int seen = spawnArgs.GetInt( "reprisal_cover_seen" );
	if ( AI_ENEMY_VISIBLE ) {
		// Native lastVisibleEnemyPos can also be updated when a hidden enemy is heard.
		if ( AI_ENEMY_IN_FOV && (!seen || now-seen >= 50) ) {
			spawnArgs.SetInt( "reprisal_cover_seen", now );
			spawnArgs.SetVector( "reprisal_cover_seen_pos", player->GetEyePosition() + player->GetPhysics()->GetGravityNormal()*12 );
		}
		return false;
	}
	if ( !seen || now-seen > 1800 || now < spawnArgs.GetInt("reprisal_cover_cooldown") ) return false;
	spawnArgs.SetInt( "reprisal_cover_cooldown", now + 450 );
	const idVec3 eye = GetEyePosition();
	const idVec3 sight = spawnArgs.GetVector( "reprisal_cover_seen_pos" );
	const idVec3 up = -physicsObj.GetGravityNormal();
	idVec3 forward = sight-eye;
	const float range = forward.Normalize();
	if ( range < 96.0f || range > 720.0f || !CheckFOV(sight) ) return false;
	idVec3 side = up.Cross(forward);
	side.Normalize();
	// The last exposed position is often still empty when the marine goes round a corner.
	// Look for a nearby solid surface at that depth, on either side or below the sighting.
	const int offsets[][2] = {{0,0},{16,0},{-16,0},{0,-16},{32,0},{-32,0},{0,-32},{48,0},{-48,0}};
	idVec3 mark;
	int surfaceNum = ENTITYNUM_NONE;
	for ( int i = 0; i < 9; ++i ) {
		trace_t tr;
		const idVec3 sample = sight + side*offsets[i][0] + up*offsets[i][1] + forward*44;
		gameLocal.clip.TracePoint( tr, eye, sample, MASK_SHOT_BOUNDINGBOX | CONTENTS_RENDERMODEL, this );
		if ( tr.fraction >= 1.0f || !ZSecCoverSurface(tr.c.entityNum) ) continue;
		const idEntity *obstacle = gameLocal.entities[tr.c.entityNum];
		// The range's deep crate puts its front face farther from the glimpse at
		// the rear edge than a thin doorway would. Keep ordinary walls local.
		const bool rangeCrate = *drill && obstacle && !idStr::Cmp(obstacle->GetName(), "reprisal_test_player_cover") &&
		                        obstacle->spawnArgs.GetInt("reprisal_test_desk") == spawnArgs.GetInt("reprisal_test_desk");
		if ( (tr.endpos-sight).LengthSqr() < Square(rangeCrate ? 132.0f : 82.0f) ) {
			mark = tr.endpos;
			surfaceNum = tr.c.entityNum;
			break;
		}
	}
	const int firing = animator.GetAnim( "range_attack_loop" );
	if ( surfaceNum == ENTITYNUM_NONE || !firing ) return false;
	idEntity *nearby[96];
	const int n = gameLocal.clip.EntitiesTouchingBounds( idBounds(physicsObj.GetOrigin()).Expand(384), CONTENTS_BODY, nearby, 96 );
	for ( int i = 0; i < n; ++i ) {
		if ( nearby[i] == this || !nearby[i]->IsType(idAI::Type) ) continue;
		idAI *partner = static_cast<idAI *>(nearby[i]);
		const char *partnerDrill = partner->spawnArgs.GetString( "reprisal_drill_pair" );
		if ( idStr::Cmp(drill, partnerDrill) || (*drill && partner->spawnArgs.GetInt("reprisal_drill_role") != COVER_MOVER) ) continue;
		if ( partner->team != team || !partner->ZSecCombatReady(player) || partner->spawnArgs.GetInt("reprisal_cover_role") ||
		     partner->spawnArgs.GetInt("reprisal_cover_cooldown") > now+500 || (!*drill && partner->CanSee(player, false)) ) continue;
		const idVec3 colleague = partner->physicsObj.GetOrigin();
		if ( (physicsObj.GetOrigin()-colleague).LengthSqr() > Square(384.0f) ) continue;
		trace_t reach;
		gameLocal.clip.TracePoint( reach, eye, partner->GetEyePosition(), MASK_OPAQUE, this );
		if ( reach.fraction < 1.0f && reach.c.entityNum != partner->entityNumber ) continue;
		const int running = partner->animator.GetAnim("run");
		idVec3 goal;
		if ( !running || !partner->FindZSecSideMove(mark,goal) || (goal-physicsObj.GetOrigin()).LengthSqr() < Square(48.0f) ||
		     (!*drill && !partner->MoveToPosition(goal)) ) continue;
		spawnArgs.SetInt( "reprisal_drill_obstacle", surfaceNum );
		spawnArgs.SetInt( "reprisal_drill_cover_check", now + 180 );
		if ( *drill ) {
			partner->StopMove( MOVE_STATUS_DONE );
			partner->spawnArgs.SetInt( "reprisal_drill_step_at", 0 );
		}
		StopMove( MOVE_STATUS_DONE );
		SquadCall("enpro_move_in");
		spawnArgs.SetInt( "reprisal_cover_peer", gameLocal.GetSpawnId(partner) );
		partner->spawnArgs.SetInt( "reprisal_cover_peer", gameLocal.GetSpawnId(this) );
		spawnArgs.SetInt( "reprisal_cover_role", COVER_SHOOTER );
		partner->spawnArgs.SetInt( "reprisal_cover_role", COVER_MOVER );
		spawnArgs.SetVector( "reprisal_cover_aim", mark );
		partner->spawnArgs.SetVector( "reprisal_cover_goal", goal );
		spawnArgs.SetInt( "reprisal_cover_shots", 0 );
		const int next = now + 6400 + ((entityNumber*131) % 1200);
		spawnArgs.SetInt( "reprisal_cover_cooldown", next );
		partner->spawnArgs.SetInt( "reprisal_cover_cooldown", next );
		const int until = now + (*drill ? 2350 : 1640);
		spawnArgs.SetInt( "reprisal_cover_until", until );
		partner->spawnArgs.SetInt( "reprisal_cover_until", until );
		animator.Clear( ANIMCHANNEL_TORSO, now, 0 );
		animator.Clear( ANIMCHANNEL_LEGS, now, 0 );
		animator.CycleAnim( ANIMCHANNEL_LEGS, animator.GetAnim("idle"), now, 80 );
		animator.PlayAnim( ANIMCHANNEL_TORSO, firing, now, 80 );
		partner->animator.Clear( ANIMCHANNEL_TORSO, now, 0 );
		partner->animator.Clear( ANIMCHANNEL_LEGS, now, 0 );
		const int stance = *drill ? partner->animator.GetAnim("idle") : running;
		partner->animator.CycleAnim( ANIMCHANNEL_LEGS, stance, now, 80 );
		partner->animator.CycleAnim( ANIMCHANNEL_TORSO, stance, now, 80 );
		partner->animator.CurrentAnim(ANIMCHANNEL_TORSO)->AllowFrameCommands( false );
		TurnToward( mark );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Z-Sec cover: %s covers %s at %s\n", GetName(), partner->GetName(), mark.ToString(1) );
		AI_HIT_ENEMY = false;
		return true;
	}
	return false;
}

bool idAI::FindZSecRetreat( const idVec3 &threat, idVec3 &goal ) const {
	const idVec3 origin = physicsObj.GetOrigin();
	const idVec3 up = -physicsObj.GetGravityNormal();
	idVec3 away = origin - threat;
	away -= up * (away * up);
	if ( away.Normalize() < 1.0f ) return false;
	const idVec3 side = up.Cross(away) * ((entityNumber & 1) ? 1.0f : -1.0f);
	const int startArea = PointReachableAreaNum( origin );
	if ( !startArea ) return false;
	idBounds body = physicsObj.GetBounds();
	body[0].z += 4.0f;

	// Try straight back, then either shoulder. The shorter steps also fit small rooms.
	const int steps[][2] = {{120,0}, {96,76}, {96,-76}, {56,0}, {40,54}, {40,-54}};
	for ( int i = 0; i < 6; ++i ) {
		const idVec3 proposed = origin + away * steps[i][0] + side * steps[i][1];
		trace_t floor, sweep;
		gameLocal.clip.TracePoint( floor, proposed + up*20, proposed - up*28, MASK_SOLID, this );
		if ( floor.fraction >= 1.0f || floor.c.normal*up < 0.72f ) continue;
		idVec3 end = floor.endpos;
		const int area = PointReachableAreaNum( end, 1.0f );
		if ( !area ) continue;
		aas->PushPointIntoAreaNum( area, end );
		if ( (end-floor.endpos).LengthSqr() > Square(12.0f) ) continue;
		idVec3 validEnd;
		int validArea;
		if ( !aas->WalkPathValid(startArea, origin, area, end, travelFlags, validEnd, validArea) ) continue;
		gameLocal.clip.TraceBounds( sweep, origin, end, body, MASK_MONSTERSOLID, this );
		if ( sweep.fraction < 1.0f ) continue;
		goal = end;
		return true;
	}
	return false;
}

bool idAI::OwnsZSecRetreat() const {
	return move.moveCommand == MOVE_TO_POSITION && spawnArgs.GetInt("reprisal_retreat_until") &&
	       (move.moveDest-spawnArgs.GetVector("reprisal_retreat_goal")).LengthSqr() < Square(4.0f);
}

static int RiflePressure( const idAI &guard ) {
	if ( gameLocal.isMultiplayer || guard.spawnArgs.GetInt("reprisal_test_desk") ||
	     guard.spawnArgs.GetBool("reprisal_ally") || guard.spawnArgs.FindKey("reprisal_drill_pair") ) return 0;
	return Max(0,CampaignSkill::Tier(g_skill.GetInteger())-2);
}

// Calling FaceEnemy after the script can remove the forward delta but
// leave Legs_Run looping for a whole burst. Change only the lower channel.
// Gate a blocked retreat by actual displacement, not individual foot plants.
void idAI::PlantRifleFeet( bool holding, bool retreating ) {
	if ( !physicsObj.OnGround() || !ZSecCombatReady(gameLocal.GetLocalPlayer(),true) ||
	     spawnArgs.GetInt("reprisal_cover_role") || bootPushUntil || kickImpactUntil ||
	     spawnArgs.GetBool("reprisal_impact_dummy") ) return;
	idAnimBlend *legs=animator.CurrentAnim(ANIMCHANNEL_LEGS);
	const char *pose=legs->AnimName();
	const char *action=GetAnimState(ANIMCHANNEL_LEGS);
	if ( !legs->AnimNum() || (idStr::Icmp(pose,"run") && idStr::Icmp(pose,"walk")) ||
	     !idStr::Icmpn(action,"Legs_Step",9) ) return;
	const int now=gameLocal.time;
	if ( retreating || !holding ) {
		const int sample=spawnArgs.GetInt("reprisal_step_at","-1");
		if ( sample>=0 && now-sample<165 ) return;
		const idVec3 here=physicsObj.GetOrigin();
		const idVec3 old=spawnArgs.GetVector("reprisal_step_anchor");
		spawnArgs.SetInt("reprisal_step_at",now);
		spawnArgs.SetVector("reprisal_step_anchor",here);
		if ( sample<0 || now-sample>255 || (here-old).ToVec2().LengthSqr()>Square(2.f) ) return;
		// Give navigation a chance to change the approach on the next
		// decision. Do not trap a guard behind a blocked firing lane.
		if ( retreating ) {
			spawnArgs.Delete("reprisal_backstepping");
			spawnArgs.Delete("reprisal_retreat_until");
			spawnArgs.SetInt("reprisal_retreat_check",now+850);
			FaceEnemy();
			spawnArgs.SetBool("reprisal_holding_lane",true);
		} else if ( move.moveCommand!=MOVE_FACE_ENEMY && move.moveCommand!=MOVE_NONE ) {
			StopMove(MOVE_STATUS_BLOCKED_BY_OBJECT);
		}
	}
	AI_FORWARD=false;
	if ( legs->GetPlaybackRate()<0 ) legs->SetPlaybackRate(now,1.f);
	if ( !idStr::Icmp(action,"Legs_Walk") || !idStr::Icmp(action,"Legs_Run") )
		SetAnimState(ANIMCHANNEL_LEGS,"Legs_Idle",2);
	const bool crouch=!idStr::Icmp(GetAnimState(ANIMCHANNEL_TORSO),"Torso_CrouchAttack");
	const int stance=animator.GetAnim(crouch?"crouch_range_attack_aim":"stand");
	if ( stance ) {
		animator.CycleAnim(ANIMCHANNEL_LEGS,stance,now,105);
		animator.CurrentAnim(ANIMCHANNEL_LEGS)->AllowFrameCommands(false);
	}
}

bool idAI::UpdateZSecRifleSpacing() {
	if ( gameLocal.isMultiplayer || (!spawnArgs.GetBool("reprisal_plasma_rifle") &&
	     idStr::Icmp(spawnArgs.GetString("def_projectile"), "projectile_bullet_zsec_machinegun")) ) return false;
	idPlayer *player = gameLocal.GetLocalPlayer();
	const int now = gameLocal.time;
	const int until = spawnArgs.GetInt( "reprisal_retreat_until" );
	idVec3 goal;
	const bool ownMove = until && OwnsZSecRetreat();
	// Both rifles inherit the retail alert and long idle tail. Keep the
	// script in charge of stance, movement and actual muzzle events.
	const bool plasma = spawnArgs.GetBool("reprisal_plasma_rifle");
	const bool rifle = IsCampaignSMGGuard();
	const int pressure=RiflePressure(*this);
	if ( (rifle || plasma) && player && AI_ENEMY_VISIBLE && AI_ENEMY_IN_FOV && enemy.GetEntity()==player &&
	     player->health>0 && !player->IsHidden() && !player->fl.notarget && !player->GetInfluenceLevel() &&
	     !gameLocal.inCinematic && !num_cinematics && !AI_PAIN && health>0 && !IsHidden() &&
	     !AttackInterrupted() && !spawnArgs.FindKey("reprisal_pair_peer") && !spawnArgs.GetInt("reprisal_cover_role") &&
	     !spawnArgs.GetBool("reprisal_range_disarmed") && !spawnArgs.FindKey("reprisal_drill_pair") &&
	     !idStr::Icmp(scriptObject.GetTypeName(), "monster_zombie_security_pistol") ) {
		idAnimBlend *torso = animator.CurrentAnim(ANIMCHANNEL_TORSO);
		const char *pose = torso->AnimName();
		const char *action = GetAnimState(ANIMCHANNEL_TORSO);
		const int age = now-torso->GetStartTime();
		// Blend out the generic alert after the voice cue. A custom on_activate
		// sequence (doors, jumps, scripted ambushes) must run to completion.
		if ( !idStr::Icmp(action,"Torso_Sight") && !idStr::Icmp(pose,"sight") &&
		     !idStr::Icmp(spawnArgs.GetString("on_activate"),"sight") && age>=68 &&
		     WaitState() && !idStr::Icmp(WaitState(),"sight") ) {
			SetWaitState("");
			SetAnimState(ANIMCHANNEL_TORSO,"Torso_Idle",2);
		} else if ( StandardZSecCombat(state) && state==idealState && !ZSecDodgeAnim() ) {
			const bool crouch = !idStr::Icmp(action,"Torso_CrouchAttack");
			const bool attacking = crouch || !idStr::Icmp(action,"Torso_RangeAttack") || !idStr::Icmp(action,"Torso_TurretAttack");
			if ( attacking && !idStr::Icmpn(pose,"crouch_",7) ) pose+=7;
			if ( attacking && !idStr::Icmp(pose,"range_attack") && age==0 && torso->GetPlaybackRate()==1.f ) {
				// Quick shoulder mount. The fire clip itself keeps its normal cadence.
				torso->SetPlaybackRate(now,3.3f);
			} else if ( attacking && !idStr::Icmp(pose,"range_attack_loop") &&
			            torso->NumFrames()==60 && torso->GetEndTime()-now>420 &&
			            (torso->GetFrameNumber(now)>32 || (plasma && !spawnArgs.GetInt("reprisal_plasma_shots") &&
			             lastAttackTime>=torso->GetStartTime() && now-lastAttackTime>=80)) ) {
				// A short plasma burst finishes earlier than frame 31.
				// Skip its empty tail only after the final live muzzle event.
				// Keep its settling pose and let animDone advance the original script.
				torso->SetStartTime(now-torso->Length()+148);
			} else if ( ( (attacking && !idStr::Icmp(pose,"range_attack_aim")) ||
			              (!idStr::Icmp(action,"Torso_Idle") && (!idStr::Icmp(pose,"stand") || !idStr::Icmp(pose,"run")) &&
			               ZSecCombatReady(player,true)) ) &&
			            (plasma ? now>=spawnArgs.GetInt("reprisal_plasma_next") : now-lastAttackTime>=390-30*pressure) &&
			            idMath::Fabs(idMath::AngleDelta((lastVisibleEnemyPos-physicsObj.GetOrigin()).ToYaw(),current_yaw))<32 &&
			            now>=spawnArgs.GetInt("reprisal_smg_check") ) {
				// Reacquired while the script is waiting between bursts. Use the
				// matching crouch/standing take, never spawn bullets from the eyes.
				spawnArgs.SetInt("reprisal_smg_check",now+100);
				const int burst=animator.GetAnim(crouch?"crouch_range_attack_loop":"range_attack_loop");
				if ( burst && animator.GetJointHandle("barrel")!=INVALID_JOINT ) {
					idVec3 muzzle,dir; idMat3 axis;
					GetMuzzle("barrel",muzzle,axis);
					if ( GetAimDir(muzzle,player,this,dir) ) {
						// Torso_RangeAttack guarantees one burst even when coming out
						// of a crouch into a retreat. Leave the legs and fire flags alone.
						if ( !attacking ) SetAnimState(ANIMCHANNEL_TORSO,"Torso_RangeAttack",2);
						else animator.PlayAnim(ANIMCHANNEL_TORSO,burst,now,55);
						spawnArgs.Delete("reprisal_smg_seek_until");
					}
				}
			} else if ( !idStr::Icmp(action,"Torso_Idle") && now-lastAttackTime>=350 ) {
				float *next = reinterpret_cast<float *>(scriptObject.GetVariable("nextAttack",ev_float));
				if ( next && *next > MS2SEC(now) ) *next=MS2SEC(now);
			}
		}
	}
	if ( !AI_ENEMY_VISIBLE || !ZSecCombatReady(player, true) || spawnArgs.GetInt("reprisal_cover_role") ) {
		if ( spawnArgs.FindKey("reprisal_block_since") ) spawnArgs.Delete("reprisal_block_since");
		if ( ownMove ) StopMove( MOVE_STATUS_DONE );
		if ( spawnArgs.GetBool("reprisal_holding_lane") ) {
			spawnArgs.Delete( "reprisal_holding_lane" );
			if ( !AI_ENEMY_VISIBLE && move.moveCommand == MOVE_FACE_ENEMY && ZSecCombatReady(player) ) MoveToEnemy();
		}
		if ( until ) spawnArgs.Delete( "reprisal_retreat_until" );
		return false;
	}

	const idVec3 origin = physicsObj.GetOrigin();
	const idVec3 threat = player->GetPhysics()->GetOrigin();
	const float range = (threat-origin).LengthSqr();
	// A prolonged frontal block can invite a single rifleman to open a
	// second angle. Require actual sight from both ends of a safe lane.
	const bool guarding=pressure && !until && range>=Square(142.f) && range<Square(409.f) &&
		player->GuardingWithShield() && AI_ENEMY_IN_FOV && !spawnArgs.GetBool("reprisal_impact_dummy") &&
		!spawnArgs.GetBool("reprisal_lab_wait") && !spawnArgs.GetBool("reprisal_range_seated") &&
		!spawnArgs.GetInt("reprisal_plasma_shots") && !spawnArgs.GetBool("reprisal_backstepping");
	if ( guarding ) {
		const int since=spawnArgs.GetInt("reprisal_block_since");
		if ( !since ) spawnArgs.SetInt("reprisal_block_since",now);
		else if ( now-since>=1080-pressure*85 && now>=spawnArgs.GetInt("reprisal_shift_after") &&
		          now>=player->spawnArgs.GetInt("reprisal_flank_after") && now-lastAttackTime>=230 ) {
			spawnArgs.SetInt("reprisal_shift_after",now+850);
			const idVec3 toPlayer=threat-origin;
			if ( idMath::Fabs(idMath::AngleDelta(toPlayer.ToYaw(),current_yaw))<21 && !NearDoor(origin) && TryEvasion(player->GetEyePosition(),true) ) {
				player->spawnArgs.SetInt("reprisal_flank_after",now+4350-315*pressure);
				spawnArgs.SetInt("reprisal_shift_after",now+8600-395*pressure);
				return true;
			}
		}
	} else if ( spawnArgs.FindKey("reprisal_block_since") ) spawnArgs.Delete("reprisal_block_since");
	if ( range >= Square(208.0f) && rifle && now < spawnArgs.GetInt( "reprisal_smg_seek_until" ) ) {
		// Give the retail pathfinder time to clear a jamb below eye level.
		if ( move.moveCommand != MOVE_TO_ATTACK_POSITION && move.moveCommand != MOVE_TO_ENEMY ) MoveToEnemy();
		return false;
	}
	if ( until ) {
		goal = spawnArgs.GetVector( "reprisal_retreat_goal" );
		if ( now < until && range < Square(health*2<spawnArgs.GetInt("health","90")?443.f:280.f) && !ReachedPos(goal, MOVE_TO_POSITION) &&
		     (goal-threat).LengthSqr() > range && (ownMove || MoveToPosition(goal)) ) {
			AI_FORWARD = true;
			return true;
		}
		if ( ownMove ) FaceEnemy();
		spawnArgs.Delete( "reprisal_retreat_until" );
	}

	const bool hurt=rifle && health>0 && health*2<spawnArgs.GetInt("health","90") && !spawnArgs.GetInt("reprisal_test_desk");
	if ( aas && range < Square(hurt?368.f:208.f) && now >= spawnArgs.GetInt("reprisal_retreat_check") ) {
		spawnArgs.SetInt( "reprisal_retreat_check", now + 650 );
		if ( FindZSecRetreat(threat, goal) && MoveToPosition(goal) ) {
			// The retail crouch pins the legs until the current firing clip ends.
			// Release its script flag so the guard rises using the stock transition.
			const bool crouched = !idStr::Icmp(GetAnimState(ANIMCHANNEL_TORSO), "Torso_CrouchAttack");
			if ( crouched ) {
				int *fire = reinterpret_cast<int *>( scriptObject.GetVariable("crouch_fire", ev_boolean) );
				if ( fire ) *fire = 0;
			}
			spawnArgs.Delete( "reprisal_holding_lane" );
			if ( IsCampaignSMGGuard() ) spawnArgs.SetInt( "reprisal_retreat_check", now + 3200 );
			if ( hurt ) SquadCall("enpro_watch_yourself");
			if ( rifle ) {
				spawnArgs.SetInt("reprisal_step_at",now);
				spawnArgs.SetVector("reprisal_step_anchor",origin);
			}
			spawnArgs.SetVector( "reprisal_retreat_goal", goal );
			spawnArgs.SetInt( "reprisal_retreat_until", now + (crouched ? 2900 : 1500) );
			if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Z-Sec retreat: %s from %s to %s\n", GetName(), origin.ToString(1), goal.ToString(1) );
			return true;
		}
	}
	// The retail combat coroutine may request a new running attack every frame.
	// Keep its aim and firing animation, and let it seek a lane around intervening cover.
	if ( move.moveCommand == MOVE_TO_ENEMY || move.moveCommand == MOVE_TO_ATTACK_POSITION || move.moveCommand == MOVE_WANDER ) {
		trace_t lane;
		const idVec3 belowEye = physicsObj.GetGravityNormal() * 12.0f;
		gameLocal.clip.TracePoint( lane, GetEyePosition()+belowEye, player->GetEyePosition()+belowEye, MASK_SHOT_BOUNDINGBOX, this );
		if ( lane.fraction >= 1.0f || lane.c.entityNum == player->entityNumber ) {
			FaceEnemy();
			// combat_chase treats a completed move as a failed pursuit and enters
			// lost combat. Stay in its attack checks while waiting for the next shot.
			AI_MOVE_DONE = false;
			spawnArgs.SetBool( "reprisal_holding_lane", true );
			return true;
		}
		return false;
	} else if ( move.moveCommand != MOVE_FACE_ENEMY && spawnArgs.GetBool("reprisal_holding_lane") ) {
		spawnArgs.Delete( "reprisal_holding_lane" );
	}
	return true;
}

void idAI::PlasmaRifleWarning( const char *jointname ) {
	idVec3 muzzle;
	idMat3 axis;
	GetMuzzle( jointname, muzzle, axis );
	StartSound( "snd_plasma_charge", SND_CHANNEL_WEAPON, 0, false, NULL );
	TriggerWeaponEffects( muzzle );
}

bool idAI::PlasmaRifleReady( const char *jointname ) {
	const int now = gameLocal.time;
	if ( IsHidden() || health <= 0 || gameLocal.inCinematic ) return false;
	const int shots = spawnArgs.GetInt( "reprisal_plasma_shots" );
	const int echo = spawnArgs.GetInt( "reprisal_plasma_echo" );
	if ( now < spawnArgs.GetInt("reprisal_plasma_next") ) {
		if ( echo && now >= echo ) {
			PlasmaRifleWarning( jointname );
			spawnArgs.Delete( "reprisal_plasma_echo" );
			if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Z-Sec plasma: %s second charge\n", GetName() );
		}
		return false;
	}
	if ( shots > 0 && now <= spawnArgs.GetInt("reprisal_plasma_window") ) return true;

	const int shorts = spawnArgs.GetInt( "reprisal_plasma_shorts" );
	const bool aimed = !spawnArgs.GetInt("reprisal_cover_role") && AI_ENEMY_VISIBLE;
	// The two warning beats and up to seven bolts fit in the stock clip.
	// Waiting for its next loop avoids turning the tail of an old clip into half a burst.
	if ( aimed && animator.CurrentAnim(ANIMCHANNEL_TORSO)->GetFrameNumber(now) > 5 ) return false;
	const bool extended = aimed && shorts > 0 && (shorts >= 2 || gameLocal.random.RandomInt(3) == 0);
	spawnArgs.SetBool( "reprisal_plasma_long", extended );
	spawnArgs.SetInt( "reprisal_plasma_shots", extended ? 7 : 4 );
	spawnArgs.SetInt( "reprisal_plasma_echo", extended ? now + 100 : 0 );
	spawnArgs.SetInt( "reprisal_plasma_next", now + 210 );
	spawnArgs.SetInt( "reprisal_plasma_window", now + 460 );
	PlasmaRifleWarning( jointname );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Z-Sec plasma: %s charging %d\n", GetName(), extended ? 7 : 4 );
	return false;
}

void idAI::PlasmaRifleFired() {
	const int now = gameLocal.time;
	const int left = spawnArgs.GetInt("reprisal_plasma_shots") - 1;
	const bool extended = spawnArgs.GetBool( "reprisal_plasma_long" );
	spawnArgs.SetInt( "reprisal_plasma_shots", left );
	if ( left ) {
		spawnArgs.SetInt( "reprisal_plasma_next", now + 90 );
		spawnArgs.SetInt( "reprisal_plasma_window", now + 250 );
	} else {
		spawnArgs.SetInt( "reprisal_plasma_next", now + (extended ? 530 : 270) - RiflePressure(*this)*(extended ? 40 : 20) );
		if ( !spawnArgs.GetInt("reprisal_cover_role") )
			spawnArgs.SetInt( "reprisal_plasma_shorts", extended ? 0 : Min(2, spawnArgs.GetInt("reprisal_plasma_shorts")+1) );
	}
	StartSound( "snd_plasma_fire", SND_CHANNEL_WEAPON, 0, false, NULL );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Z-Sec plasma: %s fired, %d left\n", GetName(), left );
}

#include "FieldCover.inl"
#include "RifleCover.inl"
