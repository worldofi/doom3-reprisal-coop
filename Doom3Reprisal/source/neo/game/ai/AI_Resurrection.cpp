/*
 * Doom 3 Reprisal. Corpse resurrection uses the actor's original skeleton,
 * stock animations and a real, shootable corpse throughout the channel.
 * Distributed under the GNU General Public License, version 3 or later.
 */
#include "sys/platform.h"
#include "ai/AI.h"
#include "renderer/ModelManager.h"
#include "../CorpseGore.h"
#include "../CampaignHordes.h"
#include "../Player.h"
#include "../Fx.h"
#include "../gamesys/SysCvar.h"

namespace {
const int castDuration = 2100;
const float castRange = 448.0f;
const char *const bodyKey = "reprisal_rite_body";
const char *const claimKey = "reprisal_rite_caster";
const char *const endKey = "reprisal_rite_end";
const char *const retryKey = "reprisal_rite_retry";
const char *const heightKey = "reprisal_rite_height";

idEntity *SavedEntity( const idDict &args, const char *key ) {
    idEntityPtr<idEntity> ptr;
    const int id = args.GetInt( key );
    return id && ptr.SetSpawnId( id ) ? ptr.GetEntity() : NULL;
}

void TrialStatus( const idAI &caster, const char *text ) {
    idEntity *desk = SavedEntity( caster.spawnArgs, "reprisal_test_desk" );
    if ( !desk || !desk->spawnArgs.GetBool("remake_range") ) return;
    idPlayer::SetRangeStatus( desk, text );
}

const char *MonsterForCorpse( idAFEntity_Base *body ) {
    if ( body->IsHidden() || body->spawnArgs.GetBool("boss") || body->spawnArgs.FindKey("reprisal_boss_label") ||
         body->spawnArgs.GetBool("reprisal_portal_baron") || body->spawnArgs.GetBool("reprisal_resurrected") ) return NULL;
    const char *name;
    if ( body->IsType( idAI::Type ) ) {
        idAI *actor = static_cast<idAI *>( body );
        if ( !actor->KeepsCorpse() ) return NULL;
        name = actor->GetEntityDefName();
    } else {
        // Older saves can contain a detached minion ragdoll from the stock summoning pool.
        if ( !body->spawnArgs.GetBool( "remakeCorpse" ) ) return NULL;
        name = body->spawnArgs.GetString( "reprisal_corpse_class", body->spawnArgs.GetString("model") );
    }
    if ( idStr::Icmpn(name, "monster_demon_", 14) && idStr::Icmpn(name, "monster_zombie_", 15) &&
         idStr::Icmpn(name, "monster_flying_", 15) && idStr::Icmpn(name, "monster_zsec_", 13) ) return NULL;
    if ( corpseGore::HeadMissing( body ) || (body->spawnArgs.GetInt("remake_sever_mask") & MODEL_IMP_WAIST) ) return NULL;
    // A replacement body must never grow severed limbs back during the blend.
    if ( body->spawnArgs.GetBool("reprisal_gauss_dispersed") || body->spawnArgs.GetInt("remake_sever_mask") & (2|4|8|16|0xF0000) ||
         body->GetRenderEntity()->burnedParts&MODEL_BURN_SKELETON ) return NULL;
    return name;
}

bool IsCastingHand( const idAnimator &animator, jointHandle_t palm, int joint ) {
    if ( joint < 0 || joint >= animator.NumJoints() ) return false;
    const int *parents = animator.ModelDef()->JointParents();
    for ( int j = joint; j >= 0; j = parents[j] ) {
        if ( j == palm ) return true;
        if ( parents[j] < 0 || parents[j] >= j ) break;
    }
    return false;
}

bool HasSightLine( const idVec3 &from, const idVec3 &to, const idEntity *caster ) {
    trace_t sight;
    gameLocal.clip.TracePoint( sight, from, to, MASK_OPAQUE, caster );
    return sight.fraction == 1.0f;
}

// A small lift at the chest keeps the head and all collision bodies shootable.
int TorsoBody( idAFEntity_Base *body ) {
    idPhysics_AF *af = body->GetAFPhysics();
    if ( body->GetPhysics() != af || !af->GetNumClipModels() ) return -1;
    idAFBody *chest = af->GetBody( "chest" );
    return chest ? af->GetBodyId(chest) : 0;
}

idVec3 CorpseAnchor( idAFEntity_Base *body, int torso ) {
    return torso >= 0 ? body->GetAFPhysics()->GetOrigin(torso) : body->GetPhysics()->GetAbsBounds().GetCenter();
}

void LiftTorso( idAFEntity_Base *body, int torso, float startHeight, float phase ) {
    if ( torso < 0 ) return;
    idPhysics_AF *af = body->GetAFPhysics();
    idVec3 up = -af->GetGravity();
    const float gravity = up.Normalize();
    if ( gravity < 1.0f ) return;
    const idVec3 &point = af->GetOrigin(torso);
    const float height = point * up;
    // A smooth 14-unit rise, with damping and a speed limit. Loose limbs still collide normally.
    const float progress = phase * phase * (3.0f - 2.0f * phase);
    const float error = startHeight + 14.0f * progress - height;
    const float speed = af->GetLinearVelocity(torso) * up;
    if ( error > 30.0f || speed >= 24.0f ) return;
    const float accel = idMath::ClampFloat(0.0f, gravity * .70f, gravity * .38f + error * 25.0f - speed * 6.0f);
    const float weight = Min( 1.0f, phase * 5.0f );
    if ( accel > 0.0f ) af->AddForce( torso, point, up * (af->GetMass() * accel * weight) );
}

void UpdateEffectEntity( qhandle_t &handle, const char *model, const char *material,
                         const idVec3 &origin, const idVec3 *end, float width, float green ) {
    renderEntity_t fx = {};
    fx.hModel = renderModelManager->FindModel( model );
    fx.customShader = declManager->FindMaterial( material );
    fx.origin = origin;
    fx.axis.Identity();
    fx.noShadow = fx.noSelfShadow = true;
    fx.shaderParms[SHADERPARM_RED] = 1.0f;
    fx.shaderParms[SHADERPARM_GREEN] = green;
    fx.shaderParms[SHADERPARM_BLUE] = 0.07f;
    fx.shaderParms[SHADERPARM_ALPHA] = 1.0f;
    fx.bounds.Zero();
    if ( end ) {
        fx.shaderParms[SHADERPARM_BEAM_END_X] = end->x;
        fx.shaderParms[SHADERPARM_BEAM_END_Y] = end->y;
        fx.shaderParms[SHADERPARM_BEAM_END_Z] = end->z;
        fx.shaderParms[SHADERPARM_BEAM_WIDTH] = width;
        fx.bounds.AddPoint( *end - origin );
    } else {
        fx.shaderParms[SHADERPARM_SPRITE_WIDTH] = width;
        fx.shaderParms[SHADERPARM_SPRITE_HEIGHT] = width;
    }
    fx.bounds.ExpandSelf( width );
    if ( handle < 0 ) handle = gameRenderWorld->AddEntityDef( &fx );
    else gameRenderWorld->UpdateEntityDef( handle, &fx );
}
}

void idAI::InitCorpseResurrection() {
    if ( gameLocal.isMultiplayer || idStr::Icmp( spawnArgs.GetString("scriptobject"), "monster_demon_archvile" ) ) return;
    ritePalm = animator.GetJointHandle( "Rhand" );
    if ( ritePalm == INVALID_JOINT ) return;
    declManager->FindMaterial( "fx/reprisal_palm_flare" );
    declManager->FindMaterial( "fx/reprisal_corpse_tether" );
    declManager->FindType( DECL_FX, "fx/reprisal_rite_break" );
    declManager->FindType( DECL_FX, "fx/reprisal_rite_rise" );
    riteEnd = spawnArgs.GetInt( endKey );
    nextRiteCheck = Max( spawnArgs.GetInt(retryKey), gameLocal.time + (entityNumber % 5) * 97 );
}

bool idAI::RitePalmPosition( idVec3 &position ) {
    idMat3 axis;
    if ( !GetJointWorldTransform( ritePalm, gameLocal.time, position, axis ) ) return false;
    idVec3 finger;
    if ( GetJointWorldTransform( animator.GetJointHandle("Rmiddle1"), gameLocal.time, finger, axis ) )
        position = (position + finger) * 0.5f;
    return true;
}

void idAI::ReleaseCorpseRite() {
    if ( riteEnd ) {
        idEntity *body = SavedEntity(spawnArgs, bodyKey);
        if ( body && body->spawnArgs.GetInt(claimKey) == gameLocal.GetSpawnId(this) )
            body->spawnArgs.Delete( claimKey );
    }
    if ( riteFlare >= 0 ) gameRenderWorld->FreeEntityDef( riteFlare );
    if ( riteBeam >= 0 ) gameRenderWorld->FreeEntityDef( riteBeam );
    if ( riteLight >= 0 ) gameRenderWorld->FreeLightDef( riteLight );
    riteFlare = riteBeam = riteLight = -1;
}

void idAI::ShowRiteEffects( const idVec3 &anchor ) {
    idVec3 palm;
    if ( !RitePalmPosition( palm ) ) return;
    const float phase = idMath::ClampFloat(0.0f, 1.0f, 1.0f - float(riteEnd - gameLocal.time) / castDuration);
    const float pulse = 0.5f + 0.5f * idMath::Sin( phase * (18.0f + 12.0f * phase) );
    idVec3 flare = palm;
    const idPlayer *viewer = gameLocal.GetLocalPlayer();
    if ( viewer ) {
        idVec3 toward = viewer->GetEyePosition() - palm;
        const float distance = toward.Normalize();
        if ( distance > 4.0f ) {
            const float reach = Min(24.0f, distance - 1.0f);
            float offset = 3.5f;
            // The joint is inside the fist. Place its glow on the visible skin as the hand turns.
            modelTrace_t skin;
            if ( modelDefHandle >= 0 && gameRenderWorld->ModelTrace(skin, modelDefHandle,
                 palm + toward*reach, palm - toward*8.0f, 0) && IsCastingHand(animator, ritePalm, skin.jointNumber) ) {
                offset = idMath::ClampFloat(0.0f, reach, (skin.point - palm) * toward + 2.0f);
            }
            const idVec3 surface = palm + toward * offset;
            if ( HasSightLine(palm, surface, this) ) flare = surface;
        }
    }
    UpdateEffectEntity( riteFlare, "_sprite", "fx/reprisal_palm_flare", flare, NULL, 14.0f + 5.0f * phase + pulse * 2.5f, 0.47f + 0.2f * pulse );
    UpdateEffectEntity( riteBeam, "_beam", "fx/reprisal_corpse_tether", palm, &anchor, 2.2f + 1.7f * phase, 0.31f + 0.12f * pulse );
    renderLight_t light = {};
    light.origin = flare;
    light.axis.Identity();
    light.pointLight = true;
    light.noShadows = true;
    light.shader = declManager->FindMaterial( "lights/round" );
    const float radius = 74.0f + 24.0f * phase;
    light.lightRadius.Set( radius, radius, radius );
    light.shaderParms[SHADERPARM_RED] = 0.9f + 0.2f * pulse;
    light.shaderParms[SHADERPARM_GREEN] = 0.28f + 0.12f * pulse;
    light.shaderParms[SHADERPARM_BLUE] = 0.045f;
    light.shaderParms[SHADERPARM_ALPHA] = 1.0f;
    if ( riteLight < 0 ) riteLight = gameRenderWorld->AddLightDef( &light );
    else gameRenderWorld->UpdateLightDef( riteLight, &light );
}

void idAI::EndCorpseResurrection( bool interrupted, const char *status ) {
    if ( status && ritePalm != INVALID_JOINT ) TrialStatus(*this, status);
    if ( !riteEnd ) return;
    ReleaseCorpseRite();
    spawnArgs.Delete( bodyKey );
    spawnArgs.Delete( endKey );
    spawnArgs.Delete( heightKey );
    riteEnd = 0;
    nextRiteCheck = gameLocal.time + (interrupted ? 3600 : 5500);
    spawnArgs.SetInt( retryKey, nextRiteCheck );
    StopSound( SND_CHANNEL_BODY2, false );
    animator.Clear( ANIMCHANNEL_ALL, gameLocal.time, 120 );
    if ( health > 0 && !IsHidden() ) {
        SetAnimState( ANIMCHANNEL_TORSO, "Torso_Idle", 3 );
        SetAnimState( ANIMCHANNEL_LEGS, "Legs_Idle", 3 );
        if ( interrupted ) {
            idVec3 hand;
            if ( RitePalmPosition( hand ) )
                idEntityFx::StartFx( "fx/reprisal_rite_break", &hand, &mat3_identity, NULL, false );
            StartCombatReaction( "pain_right_arm", 580 );
            StartSound( "snd_pain", SND_CHANNEL_VOICE, 0, false, NULL );
        }
    }
}

bool idAI::CanRaiseBody( idAFEntity_Base *body ) const {
    if ( !body || !MonsterForCorpse(body) ) return false;
    const int trial = spawnArgs.GetInt( "reprisal_test_desk" );
    if ( trial != body->spawnArgs.GetInt("reprisal_test_desk") ) return false;
    if ( body->IsType(idAI::Type) ) {
        if ( static_cast<idAI *>(body)->team != team ) return false;
    } else {
        int originalTeam;
        if ( body->spawnArgs.GetInt("team", "0", originalTeam) && originalTeam != team ) return false;
    }
    idEntity *owner = SavedEntity( body->spawnArgs, claimKey );
    if ( owner && owner != this && !owner->IsHidden() && owner->health > 0 &&
         owner->spawnArgs.GetInt(bodyKey) == gameLocal.GetSpawnId(body) ) return false;
    const idVec3 anchor = body->GetPhysics()->GetAbsBounds().GetCenter();
    return (anchor - GetPhysics()->GetOrigin()).LengthSqr() <= castRange * castRange &&
           HasSightLine( GetEyePosition(), anchor, this );
}

bool idAI::ResurrectionSpot( idAFEntity_Base *body, idVec3 &spot ) const {
    idBounds standing;
    idClipModel fallback;
    const idClipModel *hull;
    if ( body->IsType(idAI::Type) ) {
        const idPhysics_Monster &physics = static_cast<idAI *>(body)->physicsObj;
        standing = physics.GetBounds();
        hull = physics.GetClipModel();
    } else {
        const char *name = MonsterForCorpse( body );
        const idDict *def = name ? gameLocal.FindEntityDefDict( name, false ) : NULL;
        if ( !def ) return false;
        if ( !def->GetVector( "mins", NULL, standing[0] ) || !def->GetVector( "maxs", NULL, standing[1] ) ) {
            idVec3 size;
            if ( !def->GetVector( "size", NULL, size ) ) return false;
            standing[0].Set( -size.x * .5f, -size.y * .5f, 0 );
            standing[1].Set( size.x * .5f, size.y * .5f, size.z );
        }
        fallback.LoadModel(idTraceModel(standing));
        hull = &fallback;
    }
    const idBounds ragdoll = body->GetPhysics()->GetAbsBounds();
    const idVec3 anchor = ragdoll.GetCenter();
    const idVec3 offsets[] = {
        vec3_zero, idVec3(18,0,0), idVec3(-18,0,0), idVec3(0,18,0), idVec3(0,-18,0),
        idVec3(24,24,0), idVec3(-24,24,0), idVec3(24,-24,0), idVec3(-24,-24,0),
        idVec3(32,0,0), idVec3(-32,0,0), idVec3(0,32,0), idVec3(0,-32,0)
    };
    for ( const idVec3 &offset : offsets ) {
        const idVec3 top = anchor + offset + idVec3(0,0,8);
        trace_t floor, clearance;
        if ( !HasSightLine( anchor, top, body ) ) continue;
        gameLocal.clip.TracePoint( floor, top, top - idVec3(0,0,96), MASK_SOLID, body );
        if ( floor.fraction <= 0 || floor.fraction >= 1 || floor.c.normal.z < .68f ) continue;
        if ( offset.LengthSqr() > 18.0f * 18.0f ) {
            // Beside a wall, stand within one step of the body on the same floor.
            if ( idMath::Fabs(floor.endpos.z - ragdoll[0].z) > 18.0f ) continue;
            const idVec3 foot = floor.endpos + idVec3(0,0,8);
            trace_t across;
            gameLocal.clip.TracePoint( across, idVec3(anchor.x,anchor.y,foot.z), foot, MASK_MONSTERSOLID, body );
            if ( across.fraction < 1.0f ) continue;
        }
        spot = floor.endpos + idVec3(0,0,1.5f - standing[0].z);
        // A sweep starting inside a closing door can report no crossing. Test occupancy too.
        if ( gameLocal.clip.Contents(spot, hull, mat3_identity, MASK_MONSTERSOLID, body) ) continue;
        gameLocal.clip.TraceBounds( clearance, spot, spot + idVec3(0,0,.5f), standing, MASK_MONSTERSOLID, body );
        if ( clearance.fraction == 1.0f && !CampaignHordes::ReservedActorAt( standing + spot ) ) return true;
    }
    return false;
}

idAFEntity_Base *idAI::FindResurrectionBody() const {
    idEntity *around[MAX_GENTITIES];
    const idVec3 origin = GetPhysics()->GetOrigin();
    const int count = gameLocal.clip.EntitiesTouchingBounds( idBounds(origin).Expand(castRange),
        CONTENTS_CORPSE | CONTENTS_BODY | CONTENTS_RENDERMODEL, around, MAX_GENTITIES );
    idAFEntity_Base *best = NULL;
    float nearest = castRange * castRange;
    for ( int i = 0; i < count; ++i ) {
        if ( !around[i]->IsType(idAFEntity_Base::Type) ) continue;
        idAFEntity_Base *candidate = static_cast<idAFEntity_Base *>(around[i]);
        const float distance = (candidate->GetPhysics()->GetAbsBounds().GetCenter() - origin).LengthSqr();
        idVec3 spot;
        if ( distance < nearest && CanRaiseBody(candidate) && ResurrectionSpot(candidate, spot) ) {
            nearest = distance;
            best = candidate;
        }
    }
    return best;
}

// Match only the visible wounds on the same rig. Damage counters,
// death callbacks and running bleed events belong to the old entity.
static void TransferRiteSkin( idEntity &from, idEntity &to ) {
    if ( !from.GetAnimator() || !to.GetAnimator() || from.GetAnimator()->ModelHandle()!=to.GetAnimator()->ModelHandle() ) return;
    to.SetModelBlood(from.GetRenderEntity()->blood);
    const char *prefixes[]={"reprisal_chest_", "reprisal_belly_", "reprisal_skull"};
    for ( const char *prefix:prefixes ) {
        const idKeyValue *entry=NULL;
        while ( (entry=from.spawnArgs.MatchPrefix(prefix,entry))!=NULL ) {
            const idStr &key=entry->GetKey();
            if ( key.Find("pool")>=0 || key.Find("damage")>=0 || key.Find("until")>=0 ) continue;
            to.spawnArgs.Set(key,entry->GetValue());
        }
    }
    corpseGore::ReadChestWound(to.spawnArgs,*to.GetRenderEntity());
    to.UpdateVisuals();
}

bool idAI::RaiseBody( idAFEntity_Base *body ) {
    const char *name = MonsterForCorpse( body );
    idVec3 spot;
    if ( !name || !ResurrectionSpot(body, spot) ) return false;
    idDict args;
    args.Set( "classname", name );
    args.SetVector( "origin", spot );
    args.SetFloat( "angle", (GetEnemy()->GetPhysics()->GetOrigin() - spot).ToYaw() );
    args.SetInt( "team", team );
    args.SetBool( "reprisal_resurrected", true );
    if ( body->spawnArgs.GetInt("reprisal_test_desk") )
        args.SetInt( "reprisal_test_desk", body->spawnArgs.GetInt("reprisal_test_desk") );
    const char *appearance[] = { "skin", "def_head", "head_joint" };
    for ( const char *key : appearance ) {
        const idKeyValue *kv = body->spawnArgs.FindKey( key );
        if ( kv ) args.Set( key, kv->GetValue() );
    }
    // A fresh actor inherits the species, never the original's map targets, scripts or horde wave.
    idEntity *ent = NULL;
    if ( !gameLocal.SpawnEntityDef(args, &ent) || !ent || !ent->IsType(idAI::Type) ) {
        if ( ent ) ent->PostEventMS(&EV_Remove, 0);
        return false;
    }
    idAI *raised = static_cast<idAI *>(ent);
    TransferRiteSkin(*body,*raised);
    if ( raised->CorpseHead() && body->CorpseHead() )
        TransferRiteSkin(*body->CorpseHead(),*raised->CorpseHead());
    body->spawnArgs.SetBool( "reprisal_resurrected", true );
    body->UnlinkCombat();
    body->GetPhysics()->PutToRest();
    body->GetPhysics()->DisableClip();
    raised->SetEnemy( GetEnemy() );
    raised->ActivateSpawn( GetEnemy() );
    // Transfer only between matching skeletons. Large demons keep their
    // own stance and bone lengths rather than borrowing a humanoid take.
    if ( raised->scriptObject.GetFunction("state_Combat") &&
         raised->scriptObject.GetFunction("Torso_Idle") && raised->scriptObject.GetFunction("Legs_Idle") )
        raised->StandFromTrample(spot,body);
    body->Hide();
    if ( g_debugDamage.GetBool() ) gameLocal.Printf("Possession %s at %s rise=%i\n",name,spot.ToString(1),raised->spawnArgs.GetInt("reprisal_trample_rise"));
    const idVec3 flare = spot + idVec3(0,0,24);
    idEntityFx::StartFx( "fx/reprisal_rite_rise", &flare, &mat3_identity, NULL, false );
    return true;
}

bool idAI::UpdateCorpseResurrection() {
    if ( ritePalm == INVALID_JOINT ) return false;
    if ( health <= 0 || IsHidden() || !fl.takedamage || gameLocal.inCinematic || num_cinematics ||
         !GetEnemy() || GetEnemy()->health <= 0 ) {
        EndCorpseResurrection( false );
        return false;
    }
    if ( riteEnd ) {
        idEntity *stored = SavedEntity( spawnArgs, bodyKey );
        idAFEntity_Base *body = stored && stored->IsType(idAFEntity_Base::Type) ? static_cast<idAFEntity_Base *>(stored) : NULL;
        if ( !CanRaiseBody(body) || body->spawnArgs.GetInt(claimKey) != gameLocal.GetSpawnId(this) ) {
            EndCorpseResurrection( true, body && corpseGore::HeadMissing(body) ? "HEAD SEVERED  /  RITE BROKEN" : "RITE BROKEN" );
            return true;
        }
        const int torso = TorsoBody(body);
        const idVec3 anchor = CorpseAnchor(body, torso);
        const float phase = idMath::ClampFloat(0.0f, 1.0f, 1.0f - float(riteEnd-gameLocal.time)/castDuration);
        if ( spawnArgs.FindKey(heightKey) ) LiftTorso(body, torso, spawnArgs.GetFloat(heightKey), phase);
        TurnToward( anchor );
        ShowRiteEffects( anchor );
        if ( gameLocal.time >= riteEnd ) {
            const bool raised = RaiseBody(body);
            EndCorpseResurrection( !raised, raised ? "BODY RAISED  /  NO SECOND CREDIT" : "BODY OBSTRUCTED" );
        }
        return true;
    }
    // A demonstration is one cast. Never start the campaign flame-wall
    // thread here: Reset can remove the casting actor on the next frame.
    const bool demonstration=spawnArgs.GetBool("reprisal_field_rite") && spawnArgs.GetInt("reprisal_test_desk");
    if ( demonstration && !spawnArgs.GetBool("reprisal_test_hold") ) return true;
    if ( state != scriptObject.GetFunction("state_Combat") || AttackInterrupted() || WaitState() ) return false;
    if ( spawnArgs.GetBool("reprisal_test_hold") ) {
        idEntity *imp = SavedEntity( spawnArgs, "reprisal_test_imp" );
        if ( imp && imp->health > 0 && !imp->IsHidden() ) return true;
        // Give the imp time to settle while keeping the demonstration caster in place.
        if ( imp && imp->IsType(idAFEntity_Base::Type) && corpseGore::HeadMissing(static_cast<idAFEntity_Base *>(imp)) ) {
            TrialStatus( *this, "NO HEAD  /  PRESS TO RESTART" );
            spawnArgs.Delete( "reprisal_test_hold" );
            return demonstration;
        }
        const int ready = spawnArgs.GetInt( "reprisal_trial_ready" );
        if ( !ready ) spawnArgs.SetInt( "reprisal_trial_ready", gameLocal.time + 500 );
        if ( !ready || gameLocal.time < ready ) return true;
        spawnArgs.Delete( "reprisal_test_hold" );
        spawnArgs.Delete( "reprisal_trial_ready" );
        nextRiteCheck = gameLocal.time;
    }
    if ( gameLocal.time < nextRiteCheck ) return false;
    nextRiteCheck = gameLocal.time + 600 + (entityNumber % 5) * 43;
    idAFEntity_Base *body = FindResurrectionBody();
    if ( !body ) return demonstration;
    const int anim = animator.GetAnim( "resurrection" );
    if ( !anim ) return demonstration;
    riteEnd = gameLocal.time + castDuration;
    spawnArgs.SetInt( endKey, riteEnd );
    spawnArgs.SetInt( bodyKey, gameLocal.GetSpawnId(body) );
    body->spawnArgs.SetInt( claimKey, gameLocal.GetSpawnId(this) );
    const int torso = TorsoBody(body);
    const idVec3 anchor = CorpseAnchor(body, torso);
    if ( torso >= 0 ) spawnArgs.SetFloat( heightKey, anchor * -body->GetPhysics()->GetGravityNormal() );
    StopMove( MOVE_STATUS_DONE );
    EndAttack();
    TurnToward( body->GetPhysics()->GetAbsBounds().GetCenter() );
    animator.Clear( ANIMCHANNEL_TORSO, gameLocal.time, 0 );
    animator.Clear( ANIMCHANNEL_LEGS, gameLocal.time, 0 );
    animator.PlayAnim( ANIMCHANNEL_ALL, anim, gameLocal.time, 90 );
    idAnimBlend *blend = animator.CurrentAnim(ANIMCHANNEL_ALL);
    // Only stock map summons may invoke the minion pool's frame-10 script callback.
    blend->AllowFrameCommands( false );
    blend->SetPlaybackRate( gameLocal.time, float(animator.AnimLength(anim)) / castDuration );
    TrialStatus( *this, "SHOOT THE LIT PALM OR THE HEAD" );
    StartSound( "snd_resurrection", SND_CHANNEL_BODY2, 0, false, NULL );
    ShowRiteEffects( anchor );
    return true;
}

void idAI::HitResurrectionPalm( const trace_t &hit, const idVec3 &dir ) {
    if ( !riteEnd || health <= 0 || gameLocal.time >= riteEnd ) return;
    jointHandle_t joint = CLIPMODEL_ID_TO_JOINT_HANDLE(hit.c.id);
    if ( hit.c.id >= 0 && modelDefHandle >= 0 ) {
        modelTrace_t surface;
        if ( gameRenderWorld->ModelTrace(surface, modelDefHandle, hit.c.point-dir*14.0f, hit.c.point+dir*18.0f, 0) )
            joint = static_cast<jointHandle_t>(surface.jointNumber);
    }
    if ( IsCastingHand(animator, ritePalm, joint) ) {
        EndCorpseResurrection(true, "PALM HIT  /  RITE BROKEN");
    } else if ( joint < 0 || joint >= animator.NumJoints() ) {
        idVec3 palm;
        if ( RitePalmPosition(palm) && (hit.c.point - palm).LengthSqr() <= 6.0f*6.0f ) {
            EndCorpseResurrection(true, "PALM HIT  /  RITE BROKEN");
        }
    }
}
