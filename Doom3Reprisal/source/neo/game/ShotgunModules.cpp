// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "idlib/geometry/JointTransform.h"
#include "framework/DeclEntityDef.h"
#include "renderer/ModelManager.h"
#include "Game_local.h"
#include "gamesys/SysCvar.h"
#include "ai/AI.h"
#include "Player.h"
#include "SmokeParticles.h"
#include "Weapon.h"
#include "CorpseGore.h"
#include "SpentCasings.h"
#include "WorldSpawn.h"
#include "CoopScenery.h"

extern const idEventDef AI_DragonTrail;

namespace {
const int REWIND_MS = 142;
const float CATCH_DISTANCE = 62.0f;

idAI *HitActor( const trace_t &hit ) {
	if ( hit.fraction >= 1.0f || hit.c.entityNum < 0 || hit.c.entityNum >= MAX_GENTITIES ) return NULL;
	idEntity *e = gameLocal.entities[hit.c.entityNum];
	if ( e && e->IsType(idAFAttachment::Type) ) e = static_cast<idAFAttachment *>(e)->GetBody();
	return e && e->IsType(idAI::Type) ? static_cast<idAI *>(e) : NULL;
}

bool ClearLine( idPlayer *player, idAI *actor, const idVec3 &from, const idVec3 &to ) {
	trace_t trace;
	gameLocal.clip.TracePoint( trace, from, to, MASK_SHOT_BOUNDINGBOX, player );
	return trace.fraction >= 1.0f || HitActor(trace) == actor;
}

void ModuleBurst( const char *name, const idVec3 &point, idVec3 direction, int seed ) {
	const idDeclParticle *p = static_cast<const idDeclParticle *>(declManager->FindType( DECL_PARTICLE, name, false ));
	if ( !p || direction.Normalize() < 0.01f ) return;
	idMat3 axis;
	axis[2] = direction;
	direction.NormalVectors( axis[0], axis[1] );
	idRandom random( gameLocal.time ^ seed );
	gameLocal.smokeParticles->EmitSmoke( p, gameLocal.time, random.RandomFloat(), point, axis );
}

void PlaceModuleRender( int &handle, renderEntity_t &model ) {
	if ( handle < 0 ) handle = gameRenderWorld->AddEntityDef( &model );
	else gameRenderWorld->UpdateEntityDef( handle, &model );
}

void FreeModuleRender( int &handle ) {
	if ( handle >= 0 ) gameRenderWorld->FreeEntityDef( handle );
	handle = -1;
}
}

bool idAI::CanBeReeled() const {
	// The server judges the grip, a client only follows its own rope.
	if ( gameLocal.isClient && CoopScenery::Coop() ) return health > 0 && !IsHidden() && !spawnArgs.GetBool("boss");
	if ( !AllowsLimbWound() || cinematic || !physicsObj.OnGround() || spawnArgs.GetInt("reprisal_crawl_stage") ||
	     spawnArgs.GetInt("reprisal_trample_down") || spawnArgs.GetBool("reprisal_range_disarmed") ||
	     spawnArgs.GetBool("boss") || strstr(GetEntityDefName(), "shield") ) return false;
	const char *script = spawnArgs.GetString("scriptobject");
	return !idStr::Icmp(script,"monster_zombie") || !idStr::Icmp(script,"monster_demon_imp") ||
	       !idStr::Icmp(script,"monster_zombie_security_pistol") || !idStr::Icmp(script,"monster_demon_maggot");
}

// Retain the original ownership flag so existing modules survive an update.
bool idWeapon::HasSlugConverter() const {
	return owner && CoopScenery::Gore() && weaponDef && !idStr::Icmp(weaponDef->GetName(), "weapon_shotgun") &&
	       !owner->HasSecurityShieldEquipped() && !owner->SoulCubeOffhandPresented() &&
	       !owner->DualWielding() && owner->HasWeaponModule("reprisal_shotgun_dragon_owned");
}

// The indicator, selector sound and shot all use the same offhand binding.
bool idWeapon::SlugSelected() const {
	return owner && (owner->usercmd.buttons & BUTTON_6) && HasSlugConverter();
}

void idWeapon::PlaySlugSwitch() {
	if ( !HasSlugConverter() || !isLinked || disabled || !IsReady() || WEAPON_LOWERWEAPON ) return;
	// Keep the selector independent of the shot, shell cycling and low-ammo cue.
	const char *sound = SlugSelected() ? "reprisal_slug_select" : "reprisal_buckshot_select";
	StartSoundShader( declManager->FindSound(sound), SND_CHANNEL_BODY3, 0, false, NULL );
}

void idWeapon::ShotgunAlternate() {
	if ( !CoopScenery::Gore() || !weaponDef || !owner || !isLinked || !IsReady() || IsInspecting() ||
	     IsReloading() || IsHidden() || disabled || WEAPON_LOWERWEAPON || WEAPON_RELOAD ||
	     state != "Idle" || !idealState.IsEmpty() || gameLocal.inCinematic || ShotgunNeedsChamber() ) return;
	const int now = gameLocal.time;
	if ( idStr::Icmp(weaponDef->GetName(),"weapon_shotgun_double") || !owner->HasWeaponModule("reprisal_doomstick_hook_owned") ||
	     spawnArgs.FindKey("reprisal_hook_start") || owner->spawnArgs.GetInt("reprisal_hook_ready") > now ) return;
	const idDict *module = gameLocal.FindEntityDefDict( "item_reprisal_doomstick_hook", false );
	if ( !module ) return;
	idVec3 eye;
	idMat3 aim;
	owner->GetViewPos( eye, aim );
	trace_t trace;
	gameLocal.clip.TracePoint( trace, eye, eye + aim[0] * module->GetFloat("hook_range","520"), MASK_SHOT_RENDERMODEL, owner );
	idAI *actor = HitActor( trace );
	// Classify at cast time, before filtering out heavy and friendly actors.
	// An immune enemy or a miss at full extension is not a scenery impact.
	const idEntity *obstacle = trace.fraction < 1.0f ? gameLocal.GetTraceEntity(trace) : NULL;
	const bool surface = !actor && obstacle && !obstacle->IsType(idActor::Type) &&
		!obstacle->IsType(idAFAttachment::Type) && !(trace.c.contents & CONTENTS_CORPSE) &&
		(!trace.c.material || !(trace.c.material->GetSurfaceFlags() & SURF_NOIMPACT));
	spawnArgs.SetBool( "reprisal_hook_surface", surface );
	if ( actor && (actor->team == owner->team || !actor->CanBeReeled()) ) actor = NULL;
	const int travel = idMath::ClampInt( 70, 315, int((trace.endpos - eye).Length() * 0.58f) );
	spawnArgs.SetInt( "reprisal_hook_start", now );
	spawnArgs.SetInt( "reprisal_hook_contact", now + travel );
	spawnArgs.SetInt( "reprisal_hook_target", actor ? gameLocal.GetSpawnId(actor) : 0 );
	spawnArgs.SetVector( "reprisal_hook_tip", trace.endpos );
	if ( actor ) {
		const idVec3 hit = trace.endpos - aim[0] * 1.5f;
		spawnArgs.SetVector( "reprisal_hook_local", hit - actor->GetPhysics()->GetOrigin() );
		idVec3 origin;
		idMat3 axis;
		jointHandle_t joint = actor->GetAnimator()->GetJointHandle( "Chest" );
		if ( joint != INVALID_JOINT && actor->GetJointWorldTransform(joint,now,origin,axis) )
			spawnArgs.SetVector( "reprisal_hook_chest", (hit-origin) * axis.Transpose() );
		else joint = INVALID_JOINT;
		spawnArgs.SetInt( "reprisal_hook_joint", joint );
	}
	spawnArgs.Delete( "reprisal_hook_return" );
	spawnArgs.Delete( "reprisal_hook_latched" );
	owner->spawnArgs.SetInt( "reprisal_hook_ready", now + module->GetInt("hook_cooldown","1900") );
	StartSoundShader( declManager->FindSound("reprisal_hook_launch"), SND_CHANNEL_ANY, 0, false, NULL );
	gameLocal.AlertAI( owner );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "UAC Impaler cast %s at %s\n", actor ? actor->GetName() : "miss", trace.endpos.ToString(1) );
}

void idWeapon::UpdateDoomstickHook( bool available ) {
	const int now = gameLocal.time;
	const int contact = spawnArgs.GetInt("reprisal_hook_contact");
	const int rewind = spawnArgs.GetInt("reprisal_hook_return");
	if ( !available || !owner || owner->health <= 0 || IsHidden() || disabled || IsReloading() || gameLocal.inCinematic ||
	     WEAPON_LOWERWEAPON || !weaponDef || idStr::Icmp(weaponDef->GetName(),"weapon_shotgun_double") ) {
		spawnArgs.Delete( "reprisal_hook_start" );
		return;
	}
	if ( rewind ) {
		if ( now - rewind >= REWIND_MS ) {
			spawnArgs.Delete( "reprisal_hook_start" );
			StartSoundShader( declManager->FindSound("reprisal_hook_dock"), SND_CHANNEL_BODY3, 0, false, NULL );
		}
		return;
	}
	idEntityPtr<idAI> ref;
	idAI *actor = ref.SetSpawnId( spawnArgs.GetInt("reprisal_hook_target") ) ? ref.GetEntity() : NULL;
	const bool latched = spawnArgs.GetBool("reprisal_hook_latched");
	if ( actor && actor->CanBeReeled() ) {
		const idVec3 delta = actor->GetPhysics()->GetOrigin() - owner->GetPhysics()->GetOrigin();
		idVec3 tip = actor->GetPhysics()->GetOrigin() + spawnArgs.GetVector("reprisal_hook_local");
		const jointHandle_t joint = static_cast<jointHandle_t>(spawnArgs.GetInt("reprisal_hook_joint","-1"));
		idVec3 origin;
		idMat3 axis;
		if ( joint >= 0 && joint < actor->GetAnimator()->NumJoints() && actor->GetJointWorldTransform(joint,now,origin,axis) )
			tip = origin + spawnArgs.GetVector("reprisal_hook_chest") * axis;
		if ( delta.LengthSqr() < Square(570.0f) && delta.LengthSqr() > Square(CATCH_DISTANCE) &&
		     idMath::Fabs(delta.z) < 70.0f && ClearLine(owner,actor,owner->GetEyePosition(),tip) && now-contact < 900 ) {
			spawnArgs.SetVector( "reprisal_hook_tip", tip );
			if ( now < contact ) return;
			if ( !latched ) {
				// Pin the start to the impact tick. Expiring tugs cannot outlive a hidden or switched weapon.
				spawnArgs.SetBool( "reprisal_hook_latched", true );
				actor->spawnArgs.SetInt( "reprisal_hook_owner", gameLocal.GetSpawnId(owner) );
				actor->spawnArgs.SetInt( "reprisal_hook_landed", now );
				actor->spawnArgs.Delete( "reprisal_hook_combo_until" );
				actor->spawnArgs.Delete( "reprisal_hook_stop" );
				StartSoundShader( declManager->FindSound("reprisal_hook_winch"), SND_CHANNEL_BODY3, 0, false, NULL );
				ModuleBurst( "reprisal_pinky_metal_hit", tip, -delta, actor->entityNumber );
			}
			if ( !actor->spawnArgs.GetBool("reprisal_hook_stop") ) {
				actor->spawnArgs.SetInt( "reprisal_hook_tug", now + 36 );
				return;
			}
		}
	}
	if ( now < contact && !actor ) return;
	if ( !latched && !actor && spawnArgs.GetBool("reprisal_hook_surface") ) {
		// The sound survives the short rewind, located at the actual impact.
		if ( gameSoundWorld && !CoopScenery::Host() ) {
			idSoundEmitter *emitter = gameSoundWorld->AllocSoundEmitter();
			const soundShaderParms_t parms = {};
			emitter->UpdateEmitter( spawnArgs.GetVector("reprisal_hook_tip"), 0, &parms );
			emitter->StartSound( declManager->FindSound("reprisal_hook_surface"), SND_CHANNEL_ANY );
			emitter->Free(false);
		}
		spawnArgs.Delete("reprisal_hook_surface");
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Impaler scenery contact at %d\n", now );
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "UAC Impaler return latched=%d distance=%.1f\n", int(latched),
		actor ? (actor->GetPhysics()->GetOrigin() - owner->GetPhysics()->GetOrigin()).Length() : 0.0f );
	if ( actor ) actor->spawnArgs.Delete("reprisal_hook_tug");
	spawnArgs.SetInt( "reprisal_hook_return", now );
}

bool idAI::ReelToMarine() {
	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( CoopScenery::Host() ) {
		idEntityPtr<idPlayer> puller;
		player = puller.SetSpawnId( spawnArgs.GetInt("reprisal_hook_owner") ) ? puller.GetEntity() : NULL;
	}
	const int elapsed = gameLocal.time - spawnArgs.GetInt("reprisal_hook_landed");
	if ( !player || player->health <= 0 || !CanBeReeled() || gameLocal.time > spawnArgs.GetInt("reprisal_hook_tug") ||
	     elapsed < 0 || elapsed > 910 || spawnArgs.GetBool("reprisal_hook_stop") ) {
		spawnArgs.Delete( "reprisal_hook_tug" );
		return false;
	}
	const idVec3 from = physicsObj.GetOrigin();
	const idVec3 down = physicsObj.GetGravityNormal();
	idVec3 toPlayer = player->GetPhysics()->GetOrigin() - from;
	toPlayer -= down * (toPlayer * down);
	const float remaining = toPlayer.Normalize() - CATCH_DISTANCE;
	const float speed = Min(720.0f, Min(240.0f + 6.0f * elapsed, 190.0f + 7.5f * remaining));
	const float step = Min( remaining, speed * MS2SEC(gameLocal.msec) );
	// Keep the normal monster hull and gravity. Never drag a victim into a pit or through a door.
	trace_t floor;
	gameLocal.clip.TracePoint( floor, from - down * 8.0f + toPlayer * (step+8.0f),
		from + down * 28.0f + toPlayer * (step+8.0f), MASK_SOLID, this );
	if ( step <= 0.05f || floor.fraction >= 1.0f || !ClearLine(player,this,player->GetEyePosition(),physicsObj.GetAbsBounds().GetCenter()) ) {
		spawnArgs.SetBool( "reprisal_hook_stop", true );
		return false;
	}
	if ( elapsed <= gameLocal.msec && !AttackInterrupted() ) StartCombatReaction( "pain_chest", 410 );
	physicsObj.SetDelta( step * toPlayer );
	physicsObj.ForceDeltaMove( false );
	RunPhysics();
	// Give the pose only to a target that actually moved. Refresh a
	// short, self-expiring sample even when the owner swaps weapons.
	const idVec3 here = physicsObj.GetOrigin();
	if ( health>0 && (here-from)*toPlayer>=step*.25f ) {
		if ( !spawnArgs.FindKey("reprisal_reel_pose") ) {
			walkIK.ClearJointMods();
			animator.ClearAllJoints();
		}
		spawnArgs.SetInt("reprisal_reel_pose",gameLocal.time);
		spawnArgs.SetVector("reprisal_reel_axis",toPlayer);
		BecomeActive(TH_ANIMATE);
	}
	// Award the combo only after actual travel into kick range, never on a blocked latch.
	if ( (here - from) * toPlayer >= step * .25f && (here - player->GetPhysics()->GetOrigin()).LengthSqr() <= Square(78.0f) ) {
		spawnArgs.SetInt( "reprisal_hook_combo_until", gameLocal.time + 750 );
		spawnArgs.SetInt( "reprisal_hook_combo_owner", gameLocal.GetSpawnId(player) );
	}
	if ( (physicsObj.GetOrigin() - from) * toPlayer < step * 0.25f ) spawnArgs.SetBool( "reprisal_hook_stop", true );
	return true;
}

void idWeapon::ClearHookView( int index ) {
	FreeModuleRender( attachmentModels[6+index] );
	FreeModuleRender( attachmentModels[8+index] );
}

void idWeapon::DrawDoomstickHook( const renderEntity_t &dock, int index, const idDict &mount ) {
	const int now = gameLocal.time;
	const bool deployed = spawnArgs.FindKey("reprisal_hook_start") != NULL;
	const idVec3 socket = dock.origin + dock.axis[0] * 0.12f;
	idVec3 tip = socket;
	if ( deployed ) {
		const int start = spawnArgs.GetInt("reprisal_hook_start");
		const int rewind = spawnArgs.GetInt("reprisal_hook_return");
		const float t = rewind ? 1.0f - idMath::ClampFloat(0,1,float(now-rewind)/REWIND_MS) :
			idMath::ClampFloat(0,1,float(now-start)/Max(1,spawnArgs.GetInt("reprisal_hook_contact")-start));
		tip.Lerp( socket, spawnArgs.GetVector("reprisal_hook_tip"), t*t*(3.0f-2.0f*t) );
	}
	renderEntity_t claw = dock;
	claw.hModel = renderModelManager->FindModel( mount.GetString("model_claw") );
	claw.bounds = claw.hModel->Bounds();
	claw.origin = tip;
	if ( (tip-socket).LengthSqr() > 0.25f ) {
		idVec3 forward = tip - socket;
		forward.Normalize();
		claw.axis = forward.ToMat3();
		claw.weaponDepthHack = false;
		renderEntity_t cable = {};
		cable.origin = socket;
		cable.axis = mat3_identity;
		cable.noShadow = true;
		cable.allowSurfaceInViewID = dock.allowSurfaceInViewID;
		cable.suppressSurfaceInViewID = dock.suppressSurfaceInViewID;
		cable.hModel = renderModelManager->FindModel("_beam");
		cable.customShader = declManager->FindMaterial("models/reprisal/modules/hook_wire");
		cable.shaderParms[0] = cable.shaderParms[1] = cable.shaderParms[2] = cable.shaderParms[3] = 1.0f;
		cable.shaderParms[SHADERPARM_BEAM_END_X] = tip.x;
		cable.shaderParms[SHADERPARM_BEAM_END_Y] = tip.y;
		cable.shaderParms[SHADERPARM_BEAM_END_Z] = tip.z;
		cable.shaderParms[SHADERPARM_BEAM_WIDTH] = 0.69f;
		cable.bounds.Zero();
		cable.bounds.AddPoint( tip-socket );
		cable.bounds.ExpandSelf( 1.0f );
		PlaceModuleRender( attachmentModels[8+index], cable );
	} else FreeModuleRender( attachmentModels[8+index] );
	PlaceModuleRender( attachmentModels[6+index], claw );
}

// Keep legacy burn events alive for actors already burning in old saves.
// Event bound to the actor: keep emitting while the ragdoll sleeps without
// waking its physics or keeping the AI thinking. Only one event can be pending.
void idAI::Event_DragonTrail() {
	const int now=gameLocal.time;
	const int start=spawnArgs.GetInt("reprisal_dragon_hit","-10000");
	const int age=now-start;
	if ( age < 0 || age > corpseGore::DRAGON_TRAIL_END_MS || IsHidden() || gameLocal.isMultiplayer ||
	     (health<=0 && UsesRetailDeath(this)) ) return;
	const idVec3 up = -GetPhysics()->GetGravityNormal();
	const int id=spawnArgs.GetInt("reprisal_dragon_joint","-1");
	idVec3 spot, normal;
	idMat3 axis;
	const bool pinned=id>=0 && id<GetAnimator()->NumJoints() &&
		GetJointWorldTransform(static_cast<jointHandle_t>(id),now,spot,axis);
	if ( pinned ) {
		spot += spawnArgs.GetVector("reprisal_dragon_local")*axis;
		normal=spawnArgs.GetVector("reprisal_dragon_out")*axis;
		if ( normal.Normalize() < .001f ) normal = up;
	} else {
		spot=GetPhysics()->GetAbsBounds().GetCenter();
		normal=up;
	}
	const int stage = corpseGore::DragonBurnGrade(age);
	const bool cool = stage == 4;
	if ( health <= 0 && stage > 0 ) corpseGore::CharDragonVictim(*this);
	if ( !cool && pinned && g_decals.GetBool() && g_bloodEffects.GetBool() &&
	     stage > spawnArgs.GetInt("reprisal_dragon_stage") && spawnArgs.GetInt("reprisal_dragon_stamps") < 8 ) {
		spawnArgs.SetInt("reprisal_dragon_stage",stage);
		const int stamps = spawnArgs.GetInt("reprisal_dragon_stamps")+1;
		spawnArgs.SetInt("reprisal_dragon_stamps",stamps);
		const float angle = idMath::Fabs(idMath::Sin(float(start)*.01f+entityNumber))*2.3f + .72f*stage;
		ProjectOverlayRotated(spot,-normal,15.0f+stage*8.0f,ModelWoundMaterial(WOUND_BFG),angle,stage==2 ? 1.26f : .91f);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Dragon scorch %s stage %d health %d stamps %d\n",GetName(),stage,health,stamps);
	}
	const idPlayer *viewer=gameLocal.GetLocalPlayer();
	if ( viewer && !gameLocal.inCinematic && gameLocal.InPlayerPVS(this) && (spot-viewer->GetEyePosition()).LengthSqr()<Square(950.0f) ) {
		// The root follows the skin. A hot tongue rises independently from there.
		const float phase=now*.018f + entityNumber*2.35f;
		// Once the clothing catches, alternate the original flame with the
		// sternum. A hit on a swinging sleeve must not take all the fire away.
		if ( !cool && spawnArgs.FindKey("reprisal_dragon_panic") && ((age/103)&1) ) {
			idVec3 high, low;
			idMat3 joint;
			const bool heavy = spawnArgs.GetInt("reprisal_dragon_pose") == BURN_CGUN;
			const jointHandle_t top = animator.GetJointHandle(heavy ? "spine_5" : "shoulders");
			const jointHandle_t mid = animator.GetJointHandle(heavy ? "spine_3" : "chest");
			if ( top != INVALID_JOINT && mid != INVALID_JOINT &&
			     GetJointWorldTransform(top,now,high,joint) && GetJointWorldTransform(mid,now,low,joint) ) {
				normal = viewAxis[0] * physicsObj.GetGravityAxis();
				spot = high*.55f + low*.45f + normal*(heavy ? 12.0f : 8.0f);
			}
		}
		idVec3 right,along;
		up.NormalVectors(right,along);
		spot+=right*(3.4f*idMath::Sin(phase))+along*(3.0f*idMath::Cos(phase*.71f));
		if ( normal*up>-.24f ) spot+=normal*1.7f;
		spot+=up*(health<=0 ? 3.3f : .8f);
		ModuleBurst(cool ? "reprisal_dragon_smolder" : "reprisal_dragon_burn",spot,up+right*(.16f*idMath::Sin(phase)),entityNumber*167);
	}
	PostEventMS(&AI_DragonTrail, cool ? 196 : 103);
}

// Several zombie models share a script but have a prop bound to a different
// hand. Only select the pose once, when an actor can start staggering.
idAI::burnPose_t idAI::SelectBurnPose() const {
	const char *script = scriptObject.GetTypeName();
	const char *type = GetEntityDefName();
	if ( !idStr::Icmp(script,"monster_zombie_security_pistol") ) {
		const bool shield = !idStr::Icmp(type,"monster_zsec_shield") ||
		                    !idStr::Icmp(spawnArgs.GetString("model"),"model_monster_zsec_shield");
		return shield ? BURN_SHIELD : BURN_GUARD;
	}
	if ( !idStr::Icmp(script,"monster_zombie_commando_cgun") ) return BURN_CGUN;
	if ( !idStr::Icmp(script,"monster_zombie_commando_tentacle") ) return BURN_TENTACLE;
	if ( !idStr::Icmp(script,"monster_zombie_sawyer") ) return BURN_SAWYER;
	if ( !idStr::Icmp(script,"monster_zombie_bernie") || !idStr::Icmp(script,"monster_zombie_morgue") ) return BURN_BOTH;
	if ( idStr::Icmp(script,"monster_zombie") || !idStr::Icmp(type,"monster_zombie_labcoat_hanging") ) return BURN_NONE;
	if ( !idStr::Icmp(type,"monster_zombie_maint_flashlight") ) return BURN_RIGHT;
	if ( !idStr::Icmp(type,"monster_zombie_maint_wrench") || !idStr::Icmp(type,"monster_zombie_fat_wrench") ||
	     !idStr::Icmp(type,"monster_zombie_labcoat_pipe") ) return BURN_LEFT;
	return BURN_BOTH;
}

void idAI::UpdateBurnReaction() {
	const bool active = spawnArgs.FindKey("reprisal_dragon_walk") != NULL;
	const int now = gameLocal.time;
	if ( !active && spawnArgs.FindKey("reprisal_dragon_release") && now>=spawnArgs.GetInt("reprisal_dragon_release") ) {
		spawnArgs.Delete("reprisal_dragon_panic");
		spawnArgs.Delete("reprisal_dragon_release");
		spawnArgs.Delete("reprisal_dragon_pose");
	}
	const bool burning = spawnArgs.FindKey("reprisal_dragon_until") != NULL;
	const bool canStagger = (active || burning) && CanTakeLimbWound() && !cinematic &&
	     !kickImpactUntil && combatReactUntil <= now && !spawnArgs.GetInt("reprisal_trample_down") &&
	     !spawnArgs.GetInt("reprisal_crawl_stage") && !spawnArgs.FindKey("reprisal_hook_tug");
	if ( !burning || !canStagger ) {
		if ( active ) {
			// A fall, tackle or death can already own the full-body channel.
			// Don't anticipate survival. Let even the very last lethal tick
			// pass the full pose to the AF, then ease surviving actors out.
			const int pose = spawnArgs.GetInt("reprisal_dragon_pose");
			const bool held = health > 0 && animator.CurrentAnim(ANIMCHANNEL_ALL)->AnimNum() == spawnArgs.GetInt("reprisal_dragon_walk");
			if ( held ) {
				animator.Clear( ANIMCHANNEL_ALL, now, 150 );
				spawnArgs.SetInt("reprisal_dragon_release",now+150);
			} else {
				spawnArgs.Delete("reprisal_dragon_panic");
				spawnArgs.Delete("reprisal_dragon_pose");
			}
			spawnArgs.Delete("reprisal_dragon_walk");
			// A paused burst may still be waiting for a frame command. Re-enter
			// combat only on natural expiry. Never replace a scripted state.
			const bool soldier = pose == BURN_GUARD || pose == BURN_SHIELD || pose == BURN_CGUN || pose == BURN_TENTACLE;
			if ( held && canStagger && soldier && !spawnArgs.GetBool("reprisal_range_disarmed") &&
			     state && state == idealState && (!idStr::Icmp(state->Name(),"monster_base::state_Combat") ||
			     !idStr::Icmp(state->Name(),"monster_base::state_LostCombat")) ) {
				ResumeZSecCombat();
			}
			if ( health>0 && g_debugDamage.GetBool() ) gameLocal.Printf("Dragon recovery %s hp=%d\n",GetName(),health);
		}
		return;
	}
	if ( active || !physicsObj.OnGround() ) return;
	const burnPose_t pose = SelectBurnPose();
	if ( pose == BURN_NONE ) return;
	const bool heavy = pose == BURN_CGUN;
	if ( animator.GetJointHandle(heavy ? "spine_5" : "shoulders") == INVALID_JOINT ||
	     animator.GetJointHandle(heavy ? "spine_1" : "waist") == INVALID_JOINT ||
	     animator.GetJointHandle(heavy ? "spine_3" : "chest") == INVALID_JOINT ||
	     animator.GetJointHandle("Luparm") == INVALID_JOINT || animator.GetJointHandle("Ruparm") == INVALID_JOINT ) return;
	int walk = animator.GetAnim("walk");
	const bool run = !walk;
	if ( run ) walk = animator.GetAnim("run");
	if ( !walk ) return;
	EndAttack();
	spawnArgs.Delete("reprisal_impact_dummy");
	spawnArgs.Delete("reprisal_dragon_release");
	spawnArgs.SetInt("reprisal_dragon_panic",now);
	spawnArgs.SetInt("reprisal_dragon_pose",pose);
	spawnArgs.SetInt("reprisal_dragon_walk",walk);
	if ( pose == BURN_GUARD || pose == BURN_SHIELD ) {
		if ( spawnArgs.FindKey("reprisal_pair_peer") ) ReleaseShieldPair();
		if ( spawnArgs.GetInt("reprisal_cover_role") ) EndZSecCover();
		if ( spawnArgs.GetBool("reprisal_range_disarmed") ) {
			PoseUnarmedPunch(-1);
			spawnArgs.Delete("reprisal_range_punch");
			spawnArgs.Delete("reprisal_range_punch_contact");
		}
	}
	if ( pose == BURN_GUARD || pose == BURN_SHIELD || heavy ) {
		muzzleFlashEnd = now;
		StopSound(SND_CHANNEL_WEAPON,false);
	}
	if ( pose == BURN_TENTACLE ) {
		int *activeStrike = reinterpret_cast<int *>(scriptObject.GetVariable("tentacleDamage",ev_boolean));
		if ( activeStrike ) *activeStrike = 0;
	}
	animator.CycleAnim( ANIMCHANNEL_ALL, walk, now, 125 );
	animator.CurrentAnim( ANIMCHANNEL_ALL )->SetPlaybackRate(now,run ? .53f : .80f);
	animator.CurrentAnim( ANIMCHANNEL_ALL )->AllowFrameCommands(false);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Dragon panic %s %s hp=%d pose=%d\n",GetName(),GetEntityDefName(),health,int(pose));
}

void idAI::UpdateDragonBurn() {
	const int now = gameLocal.time;
	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( !player || health <= 0 || IsHidden() || !fl.takedamage || cinematic || gameLocal.inCinematic ||
	     gameLocal.isMultiplayer || now > spawnArgs.GetInt("reprisal_dragon_until") ) {
		spawnArgs.Delete("reprisal_dragon_until");
		return;
	}
	if ( now >= spawnArgs.GetInt("reprisal_dragon_next") ) {
		spawnArgs.SetInt( "reprisal_dragon_next", spawnArgs.GetInt("reprisal_dragon_next") + 350 );
		Damage( player, player, vec3_zero, "damage_reprisal_afterburn", 1.0f, INVALID_JOINT );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Dragon tick %s health=%d\n", GetName(), health );
	}
}
