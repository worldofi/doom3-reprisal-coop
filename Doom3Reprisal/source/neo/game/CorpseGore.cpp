#include "sys/platform.h"
#include "idlib/geometry/JointTransform.h"
#include "renderer/ModelManager.h"
#include "renderer/PelletTrace.h"
#include "Game_local.h"
#include "AFEntity.h"
#include "Player.h"
#include "ai/AI.h"
#include "Fx.h"
#include "SmokeParticles.h"
#include "Projectile.h"
#include "SpentCasings.h"
#include "gamesys/SysCvar.h"
#include "physics/Physics_RigidBody.h"
#include "CorpseGore.h"
#include "PinkyLegs.h"
#include "framework/DeclSkin.h"
#include "WorldSpawn.h"
#include "CrushImpact.h"
#include <utility>
#include "CoopScenery.h"

namespace {
const int HEAD = 1, SECOND_HEAD = 32, LAST_PART = 2048;
const int FIRST_DISTAL = 1 << 16, LAST_DISTAL = 1 << 20;
const char *const MASK_KEY = "remake_sever_mask";

const idDict *Profile( idAFEntity_Base *body ) {
	idRenderModel *model = body->GetAnimator()->ModelHandle();
	if ( !model ) return NULL;
	return gameLocal.FindEntityDefDict( va( "remake_gore/%s", model->Name() ), false );
}

idAFEntity_Base *Corpse( idEntity *ent ) {
	if ( !ent || ent->IsHidden() || !CoopScenery::Gore() || !g_bloodEffects.GetBool() ) return NULL;
	if ( ent->IsType( idAFAttachment::Type ) ) {
		idEntity *owner = static_cast<idAFAttachment *>( ent )->GetBody();
		if ( !owner || !owner->IsType( idAFEntity_Base::Type ) ||
			 static_cast<idAFEntity_Base *>( owner )->CorpseHead() != ent ) return NULL;
		ent = owner;
	}
	if ( ent->IsHidden() ) return NULL;
	if ( ent->IsType( idAI::Type ) ) {
		if ( !static_cast<idAI *>( ent )->KeepsCorpse() ) return NULL;
	} else if ( !ent->IsType( idAFEntity_Generic::Type ) && !ent->IsType( idAFEntity_WithAttachedHead::Type ) ) {
		return NULL;
	}
	return static_cast<idAFEntity_Base *>( ent );
}

void CopyTorsoKeys( const idDict &source, idDict &destination ) {
	for ( const char *prefix : { "reprisal_chest_", "reprisal_belly_", "reprisal_skull" } ) {
		const idKeyValue *entry = NULL;
		while ( (entry = source.MatchPrefix( prefix, entry )) != NULL )
			destination.Set( entry->GetKey(), entry->GetValue() );
	}
}

void DisableMissingBodies( idAFEntity_Base *body, const idDict &profile, int mask ) {
	idPhysics_AF *physics = body->GetAFPhysics();
	if ( body->GetPhysics() != physics ) return;
	idAnimator *anim = body->GetAnimator();
	idList<int> parts;
	parts.SetNum( physics->GetNumClipModels() );
	for ( int i = 0; i < parts.Num(); ++i ) parts[i] = 0;
	for ( int j = 0; j < anim->NumJoints(); ++j ) {
		const jointHandle_t joint = static_cast<jointHandle_t>( j );
		const int index = body->BodyForClipModelId( JOINT_HANDLE_TO_CLIPMODEL_ID( joint ) );
		if ( index < 0 || index >= parts.Num() ) continue;
		const int bit = profile.GetInt( anim->GetJointName( joint ) );
		parts[index] |= bit ? bit : (1 << 30); // retain torso and shared bodies
	}
	for ( int i = 0; i < parts.Num(); ++i ) {
		if ( parts[i] && !( parts[i] & ~mask ) ) {
			const idStr saved = va("remake_body_contents_%d",i);
			if ( !body->spawnArgs.FindKey(saved) ) {
				body->spawnArgs.SetInt(saved,physics->GetContents(i));
				body->spawnArgs.SetInt(va("remake_body_clip_%d",i),physics->GetBody(i)->GetClipMask());
			}
			physics->SetContents( 0, i );
			physics->GetBody(i)->SetClipMask( 0 );
		}
	}
}
}

void corpseGore::EmitDrops( const char *particle, const idVec3 &point, idVec3 out, int seed ) {
	if ( CoopScenery::Drops( particle, point, out, seed ) ) return;
	if ( !g_bloodEffects.GetBool() || !CoopScenery::GorePaint() ) return;
	if ( gameLocal.world ) gameLocal.world->CountCosmeticBurst();
	// Cull before finding a particle declaration or advancing a smoke stage.
	// Keep direct hit cues, attack telegraphs and primary gore at every tier.
	const int pressure=g_goreQuality.GetInteger()<0?3:GorePressure();
	if ( pressure && (!idStr::Cmp(particle,"reprisal_stump_side_stream") || !idStr::Cmp(particle,"reprisal_aerosol") ||
	     !idStr::Cmp(particle,"reprisal_stump_drip") || !idStr::Cmp(particle,"reprisal_blast_stream") ||
	     !idStr::Cmp(particle,"reprisal_blood_ribbon") || !idStr::Cmp(particle,"reprisal_remains_cinders")) ) {
		idPlayer *viewer=gameLocal.GetLocalPlayer();
		if ( !viewer || pressure>=3 || (viewer->GetEyePosition()-point).LengthSqr()>Square(pressure==2?265.f:580.f) ) return;
	}
	int *remaining = gameLocal.world ? gameLocal.world->GoreParticleBudget() : NULL;
	if ( remaining && !*remaining ) return;
	const idDeclParticle *drops = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, particle, false ) );
	if ( !drops ) return;
	if ( out.Normalize() < 0.01f ) out.Set( 0, 0, 1 );
	idMat3 axis;
	axis[2] = out;
	out.NormalVectors( axis[0], axis[1] );
	idRandom local( seed ^ gameLocal.time );
	gameLocal.smokeParticles->EmitSmoke( drops, gameLocal.time, local.RandomFloat(), point, axis, remaining );
}

void corpseGore::EmitStumpStreams( int part, const idVec3 &cut, const idVec3 &jointDirection, const idMat3 &jointAxis,
                                   int age, int seed, int pulseAge ) {
	const idVec3 outward = jointDirection * jointAxis;
	const bool neck = part == HEAD || part == SECOND_HEAD;
	const int duration = neck ? 6900 : 5150;
	if ( age < 0 ) return;
	const idPlayer *viewer = gameLocal.GetLocalPlayer();
	if ( !viewer || ( cut - viewer->GetEyePosition() ).LengthSqr() > Square(900.f) ) return;
	// Drive the large and trailing pulse on one clock for every outlet.
	// Gravity wins as the two pulses lose pressure. No new timers or lights.
	const float left=1.f-idMath::ClampFloat(0,1,float(age)/duration);
	// Shared across the entire body. Integrate the declining rate instead of
	// restarting the pulse each time a second limb is hit.
	const float sec=idMath::ClampFloat(0,15,.001f*pulseAge);
	const float phase=(.83f*sec+3.46f*(1-idMath::Exp(-.358f*sec)))*idMath::TWO_PI;
	const bool lean=g_performanceMode.GetBool() || GorePressure()>0;
	if(lean && age>1550 && (age/125)%2) return;
	const float beat=Max(0.f,idMath::Cos(phase));
	const float echo=Max(0.f,idMath::Cos(phase-2.45f));
	const float initial=age<750 ? .68f*(1.f-age/750.f) : 0.f;
	const float pressure=idMath::ClampFloat(0,1,initial+left*(.78f+.22f*left)*(.12f+1.18f*beat*beat+.51f*echo*echo));
	const idVec3 gravity(0,0,-1);
	if ( pressure<.16f ) {
		if ( age/125 % (age<duration ? 3 : 7)==0 )
			EmitDrops("reprisal_stump_drip",cut,outward*.35f+gravity,seed);
		return;
	}
	idVec3 localSide,localUp;
	jointDirection.NormalVectors(localSide,localUp);
	const idVec3 side=localSide*jointAxis;
	const idVec3 up=localUp*jointAxis;
	const idVec3 jet=outward*(.42f+.66f*pressure)+gravity*(1.55f*Square(1-pressure))+
		side*((neck?.15f:.085f)*idMath::Sin(phase))+up*(.065f*idMath::Cos(phase*.5f));
	EmitDrops(pressure>.53f ? "reprisal_stump_side_stream" : pressure>.28f ?
		"reprisal_stump_stream" : "reprisal_stump_tail",cut,jet,seed);
	if ( !lean && g_goreExtras.GetBool() && pressure>.58f && age<1800 && (cut-viewer->GetEyePosition()).LengthSqr()<Square(500.f) ) {
		EmitDrops("reprisal_blood_ribbon",cut+up*.46f,jet*1.14f+up*.22f-side*.12f,seed^549);
	}
	if ( lean || pressure<.37f ) return;
	const float radius=neck ? .82f : .56f;
	EmitDrops("reprisal_stump_stream",cut+side*radius,jet+side*(.30f+.19f*pressure)+up*.12f,seed^71);
	if ( neck || pressure>.6f )
		EmitDrops(pressure>.63f?"reprisal_stump_side_stream":"reprisal_stump_tail",cut-side*radius,jet-side*(.25f+.18f*pressure)-up*.17f,seed^173);
}

static void ChestImpactBlood( idAFEntity_Base &body, const idVec3 &point, const idVec3 &outward, int stage ) {
	if ( gameLocal.world ) gameLocal.world->QueueGoreCue(point, idWorldspawn::GORE_CHEST);
	const idPlayer *viewer = gameLocal.GetLocalPlayer();
	if ( !viewer || (point-viewer->GetEyePosition()).LengthSqr() > Square(1200.0f) || !gameLocal.InPlayerPVS(&body) ) return;
	const int seed = body.entityNumber ^ (stage*157);
	corpseGore::EmitDrops( stage == 1 ? "reprisal_chest_puncture" : "reprisal_chest_rupture", point, outward, seed );
	if ( stage == 3 ) corpseGore::EmitDrops("reprisal_blood_ribbon",point,outward,seed ^ 283);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Chest spray %s stage %d at %s\n",body.GetName(),stage,point.ToString(1));
}

static bool ShotgunDamage( const char *name ) {
	return !idStr::Icmp( name, "damage_shotgun" ) || !idStr::Icmp( name, "damage_shotgun_double" ) ||
	       !idStr::Icmp( name, "damage_reprisal_slug" );
}

float corpseGore::FleshWoundSize( const char *damageName ) {
	// Each pellet leaves its own entry mark. Keep compact bullet wounds affordable on high-density skins.
	if ( ShotgunDamage( damageName ) ) return 7.0f;
	if ( !idStr::Icmpn( damageName, "damage_bullet_", idStr::Length("damage_bullet_") ) ) return 10.0f;
	return 20.0f;
}

static bool BallisticTorsoDamage( const char *name ) {
	return ShotgunDamage( name ) || !idStr::Icmp( name, "damage_rocketDirect" );
}

// Conventional explosives sever appendages. Demon missiles and BFG arcs keep their own impacts.
static bool ConventionalBlastSplash( const char *name ) {
	return !idStr::Icmp( name, "damage_rocketSplash" ) || !idStr::Icmp( name, "damage_grenadeSplash" ) ||
	       !idStr::Icmp( name, "damage_grenadeSplash_inhand" ) || !idStr::Icmp( name, "damage_explodingbarrel" );
}

static bool ConventionalBlastDirect( const char *name ) {
	return !idStr::Icmp( name, "damage_rocketDirect" ) || !idStr::Icmp( name, "damage_grenadeDirect" );
}

static bool BFGDamage( const char *name ) {
	return !idStr::Icmp( name, "damage_bfg" ) || !idStr::Icmp( name, "damage_bfgSplash" ) ||
	       !idStr::Icmp( name, "damage_bfgFreq" ) || !idStr::Icmp( name, "damage_reprisal_bfg_wave" );
}

float corpseGore::DetachedBlastSpeed( const char *damageName, float power ) {
	if ( !CoopScenery::GoreRules() || power <= 0.0f ) return 0.0f;
	float speed;
	if ( !idStr::Icmp( damageName, "damage_rocketSplash" ) ) speed = 420.0f;
	else if ( !idStr::Icmp( damageName, "damage_grenadeSplash" ) || !idStr::Icmp( damageName, "damage_grenadeSplash_inhand" ) ) speed = 370.0f;
	else if ( !idStr::Icmp( damageName, "damage_bfgSplash" ) ) speed = 480.0f;
	else return 0.0f;

	// Higher BFG charges increase the throw without multiplying it by four.
	return speed * ( power <= 1.0f ? power : 1.0f + 0.14f * ( Min( 4.0f, power ) - 1.0f ) );
}

void corpseGore::TipThermalLimb( idAI &body, const idProjectile &shot, const idVec3 &direction, int location ) {
	const trace_t *contact = shot.DirectDamageContact();
	if ( !g_bloodEffects.GetBool() || !contact || contact->c.entityNum != body.entityNumber ||
		 !shot.GetOwner() || !shot.GetOwner()->IsType(idPlayer::Type) ||
		 !IsPlasmaDamage(shot.spawnArgs.GetString("def_damage")) ) return;
	idAnimator *anim = body.GetAnimator();
	const modelBlood_t *marks = body.GetRenderEntity()->blood;
	if ( marks && marks->heat.hits && marks->heat.last == gameLocal.time ) location = marks->heat.joint;
	const idDict *profile = Profile( &body );
	if ( !profile || location < 0 || location >= anim->NumJoints() ) return;
	const int part = profile->GetInt( anim->GetJointName(static_cast<jointHandle_t>(location)) );
	if ( !part || part == HEAD || part == SECOND_HEAD ) return;
	// Follow this rig's anatomical chain. For example, a Revenant's first
	// two gore bits belong to its launchers and a Cherub's last two to wings.
	const idMD5Joint *joint = anim->ModelHandle()->GetJoints() + location;
	bool leg = false, arm = false;
	for ( ; joint && profile->GetInt(joint->name) == part; joint = joint->parent ) {
		const idStr &name = joint->name;
		leg |= name.Find("leg",false)>=0 || name.Find("knee",false)>=0 || name.Find("thigh",false)>=0 || name.Find("foot",false)>=0;
		arm |= name.Find("arm",false)>=0 || name.Find("shldr",false)>=0 || name.Find("hand",false)>=0 || name.Find("elbow",false)>=0;
	}
	if ( !leg && !arm ) return;
	idPhysics_AF *af = body.GetAFPhysics();
	const int struck = body.BodyForClipModelId( JOINT_HANDLE_TO_CLIPMODEL_ID(location) );
	if ( !af->IsPushable() || struck < 0 || struck >= af->GetNumBodies() ) return;
	idList<int> parts;
	parts.SetNum( af->GetNumBodies() );
	for ( int i = 0; i < parts.Num(); ++i ) parts[i] = 0;
	for ( int i = 0; i < anim->NumJoints(); ++i ) {
		jointHandle_t j = static_cast<jointHandle_t>(i);
		int index = body.BodyForClipModelId( JOINT_HANDLE_TO_CLIPMODEL_ID(j) );
		if ( index >= 0 && index < parts.Num() ) parts[index] |= profile->GetInt(anim->GetJointName(j)) == part ? 1 : 2;
	}
	const idVec3 up = -af->GetGravityNormal();
	const idVec3 root = af->GetOrigin(0);
	float lowest = idMath::INFINITY, highest = -idMath::INFINITY;
	if ( leg ) for ( int i = 0; i < parts.Num(); ++i ) {
		if ( parts[i] != 1 ) continue;
		const float height = af->GetOrigin(i) * up;
		lowest = Min(lowest,height);
		highest = Max(highest,height);
	}
	idVec3 side = af->GetOrigin(struck) - root;
	side -= up * (side * up);
	side.Normalize();
	idVec3 forward = direction - up * (direction * up);
	forward.Normalize();
	const float weight = idMath::ClampFloat(0.35f, 1.0f, 160.0f / Max(1.0f, af->GetMass()));
	for ( int i = 0; i < parts.Num(); ++i ) {
		if ( !af->GetContents(i) ) continue;
		idVec3 velocity = vec3_zero;
		const float height = (af->GetOrigin(i) - root) * up;
		if ( parts[i] == 1 ) {
			// Sweep the supporting leg and let its knee fold. Drop a struck
			// arm beside the chest while the existing joints take the load.
			if ( leg ) {
				const float bend = (af->GetOrigin(i) * up - lowest) / Max(1.0f, highest - lowest);
				velocity = forward * (78.0f - 106.0f * bend) - up * (38.0f + 48.0f * bend);
			} else {
				velocity = side * 18.0f - up * 106.0f;
			}
		} else if ( height > 0.0f ) {
			velocity = side * Min(34.0f, height * 1.35f);
			af->SetAngularVelocity( af->GetAngularVelocity(i) + up.Cross(side) * (weight * 1.15f), i );
		}
		af->SetLinearVelocity( af->GetLinearVelocity(i) + velocity * weight, i );
	}
}


bool corpseGore::IsPlasmaDamage( const char *damageName ) {
	return !idStr::Icmp( damageName, "damage_plasmablast" ) || !idStr::Icmpn( damageName, "damage_bfg", 10 );
}

bool corpseGore::IsThermalBreakDamage( const char *damageName ) {
	return damageName && (IsPlasmaDamage( damageName ) || !idStr::Icmp( damageName, "damage_reprisal_gauss" ) ||
	       !idStr::Icmp( damageName, "damage_reprisal_bfg_wave" ));
}

// Trace back into the same animated mesh. A separate head, a ragdoll and a
// detached limb each own their own triangles and persistent wound collection.
static bool BallisticExit( idEntity *surface, const idVec3 &entry, const idVec3 &direction, idVec3 &outlet, float width ) {
	if ( !surface || surface->GetModelDefHandle()<0 || !surface->GetRenderEntity() ) return false;
	idVec3 ray=direction;
	if ( ray.Normalize()<.01f ) return false;
	// Start outside this model, including wide torsos. Reverse tracing
	// against the victim alone cannot mark another body in the line of fire.
	const idBounds &bounds=surface->GetRenderEntity()->bounds;
	const float through=bounds.IsCleared()?68.f:idMath::ClampFloat(68.f,192.f,(bounds[1]-bounds[0]).Length()+3.f);
	modelTrace_t exit;
	if ( !gameRenderWorld->ModelTrace(exit,surface->GetModelDefHandle(),entry+ray*through,
	     entry+ray*2.5f,0) || !exit.material ) return false;
	const int type=exit.material->GetSurfaceType();
	const float slope=exit.normal*ray;
	if ( (type!=SURFTYPE_NONE && type!=SURFTYPE_FLESH) || slope<.24f || (exit.point-entry)*ray<3.f ) return false;
	idVec3 tangent=ray-exit.normal*slope, u,v;
	const float oblique=tangent.Normalize();
	exit.normal.NormalVectors(u,v);
	const float angle=oblique>.075f?idMath::TWO_PI+idMath::ATan(-(tangent*v),tangent*u):0.f;
	// One depth-limited wound, oriented in the exit plane. Preserve a round
	// hole for square hits and stretch only along the bullet's tangent.
	surface->ProjectOverlayRotated(exit.point,-exit.normal,width*(1.f+.29f*oblique),
		"textures/decals/hurt02",angle,1.f+.62f*oblique);
	if ( slope<.91f && width>=16.f && g_goreQuality.GetInteger()>=2 && GorePressure()==0 ) {
		surface->ProjectOverlayRotated(exit.point+tangent*(width*.31f),-exit.normal,width*.59f,
			"textures/decals/hurt02",angle,1.56f);
	}
	outlet = exit.point + exit.normal * 1.5f;
	return true;
}

static idEntity *WoundBody( idEntity *surface ) {
	return surface && surface->IsType( idAFAttachment::Type ) ? static_cast<idAFAttachment *>( surface )->GetBody() : surface;
}

// Raycast the posed body and any separate head from both ends of this flight segment.
static bool GaussSkin( const modelTrace_t &hit ) {
	if ( !hit.material ) return false;
	const char *material = hit.material->GetName();
	return !strstr( material, "/weapons/" ) && !strstr( material, "shield" ) && !strstr( material, "sheild" );
}

static bool GaussWounds( idEntity *target, idEntity *body, const idVec3 &contact, const idVec3 &dir ) {
	idEntity *head = static_cast<idAI *>(body)->CorpseHead();
	idEntity *surfaces[] = { body, head != body ? head : NULL };
	modelTrace_t entry = {}, exit = {};
	idEntity *entrySkin = NULL, *exitSkin = NULL;
	for ( idEntity *skin : surfaces ) {
		if ( !skin || skin->IsHidden() || skin->GetModelDefHandle() < 0 ) continue;
		const renderEntity_t &pose = *skin->GetRenderEntity();
		const idVec3 center = pose.origin + pose.bounds.GetCenter() * pose.axis;
		const float span = idMath::Fabs( (center - contact) * dir ) + pose.bounds.GetRadius( pose.bounds.GetCenter() ) + 4.0f;
		const idVec3 start = contact - dir * span, end = contact + dir * span;
		modelTrace_t hit;
		if ( gameRenderWorld->ModelTrace( hit, skin->GetModelDefHandle(), start, end, 0, true ) &&
		     GaussSkin( hit ) && hit.normal * dir < -0.02f && (!entrySkin || (hit.point-entry.point) * dir < 0) ) {
			entry = hit;
			entrySkin = skin;
		}
		if ( gameRenderWorld->ModelTrace( hit, skin->GetModelDefHandle(), end, start, 0, true ) &&
		     GaussSkin( hit ) && hit.normal * dir > 0.02f && (!exitSkin || (hit.point-exit.point) * dir > 0) ) {
			exit = hit;
			exitSkin = skin;
		}
	}
	// A grazing hull hit might miss the visible mesh. Never invent a second side.
	if ( !entrySkin ) return false;
	const bool through = exitSkin && (exit.point - entry.point) * dir > 1.0f;
	idRandom rng( target->entityNumber ^ gameLocal.time );
	const float angle = rng.RandomFloat() * idMath::TWO_PI;
	auto mark = [&]( idEntity *skin, const modelTrace_t &hit, float size ) {
		if ( pinkyLegs::IsMetal(hit.material) ) return;
		if ( g_decals.GetBool() && !idAI::UsesRetailDeath( body ) ) {
			if ( CoopScenery::Host() ) CoopScenery::Scorch( *skin, hit.point, hit.normal, dir, WOUND_GAUSS, size, hit.jointNumber, true, false );
			else skin->ProjectOverlayRotated( hit.point, -hit.normal, size, ModelWoundMaterial(WOUND_GAUSS), angle );
		}
		corpseGore::EmitDrops( "reprisal_gauss_puncture", hit.point + hit.normal * 0.65f, hit.normal, skin->entityNumber );
	};
	mark( entrySkin, entry, 7.5f );
	if ( through ) mark( exitSkin, exit, 10.0f );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Gauss wound %s entry %s exit %s direction %s\n", body->GetName(),
		entry.point.ToString(1), through ? exit.point.ToString(1) : "none", dir.ToString(2) );
	return true;
}

void corpseGore::GaussImpact( idEntity *target, const trace_t &impact, const idVec3 &dir ) {
	idEntity *body = WoundBody( target );
	if ( (!g_decals.GetBool() && !g_bloodEffects.GetBool()) || !body || !body->IsType(idAI::Type) || body->IsHidden() ) return;
	if ( GaussWounds( target, body, impact.endpos, dir ) ) return;
	// A corner of the two-unit bolt can clip the skin with its center just outside.
	if ( (impact.c.point-impact.endpos).Cross(dir).LengthSqr() > 0.1f )
		GaussWounds( target, body, impact.c.point, dir );
}

namespace {
const char *const vestPieces[] = {
	"debris_reprisal_vest_chip", "debris_reprisal_vest_flake", "debris_reprisal_vest_plate"
};

void ThrowVestChips( idAI &actor, const idVec3 &point, const idVec3 &normal, const idVec3 &incoming, int stage, bool lostPlate ) {
	if ( gameLocal.isMultiplayer || gameLocal.inCinematic || actor.health <= 0 || !actor.fl.takedamage ) return;
	idDict &args = actor.spawnArgs;
	int total = args.GetInt( "reprisal_vest_pieces" );
	// Reserve three slots for the panels even after scattered hits.
	if ( total >= 8 || (!lostPlate && (total>=5 || gameLocal.time < args.GetInt("reprisal_vest_next"))) ) return;
	args.SetInt( "reprisal_vest_next", gameLocal.time + 90 );

	const idVec3 up = -actor.GetPhysics()->GetGravityNormal();
	idVec3 side = up.Cross( normal );
	if ( side.Normalize() < 0.1f ) side = normal.ToMat3()[1];
	const idMat3 pose( side, normal.Cross(side), normal );
	idVec3 carried = actor.GetPhysics()->GetLinearVelocity();
	carried.Truncate( 90.0f );
	const idVec3 glance = incoming - normal * (normal * incoming);
	idRandom random( gameLocal.time ^ (actor.entityNumber << 8) ^ total );
	const float sign = random.RandomFloat() < 0.5f ? -1.0f : 1.0f;
	// Named slots also cover sleeping debris and survive saves without a second registry.
	int piece = lostPlate ? 2 : Min(stage,1);
	for ( int slot = 0; slot < 24 && piece >= 0 && total < 8; ++slot ) {
		const idStr name = va( "reprisal_vest_fragment_%d", slot );
		if ( gameLocal.FindEntity( name ) ) continue;
		const float lateral = (piece & 1) ? -sign : sign;
		const idVec3 start = point + (lostPlate ? 2.3f : 1.1f) * normal + 0.6f * lateral * side;
		idDict spawn;
		spawn.Set( "classname", vestPieces[piece] );
		if ( lostPlate ) {
			spawn.SetFloat("reprisal_fragment_scale",2.45f);
			spawn.SetFloat("mass",1.3f);
		}
		spawn.Set( "name", name );
		spawn.SetVector( "origin", start );
		const int desk = args.GetInt( "reprisal_test_desk" );
		if ( desk ) spawn.SetInt( "reprisal_test_desk", desk );
		idEntity *e = NULL;
		if ( !gameLocal.SpawnEntityDef(spawn, &e) || !e ) break;
		if ( !e->IsType(idDebris::Type) ) {
			e->PostEventMS( &EV_Remove, 0 );
			break;
		}
		idDebris *chip = static_cast<idDebris *>( e );
		chip->Create( &actor, start, pose );
		chip->Launch();
		const float scatter = lateral * (85.0f + random.RandomFloat() * 105.0f - piece * 15.0f);
		const idVec3 velocity = carried + glance * 85.0f + side * scatter +
			normal * (80.0f + random.RandomFloat() * 65.0f) + up * (65.0f + random.CRandomFloat() * 84.0f);
		chip->GetPhysics()->SetLinearVelocity( velocity );
		chip->GetPhysics()->SetAngularVelocity( side * (13.0f * lateral) + up * (17.0f * random.CRandomFloat()) + normal * 7.0f );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Vest piece %s from %s at %s\n", vestPieces[piece], actor.GetName(), start.ToString(1) );
		--piece;
		++total;
		if ( lostPlate || total>=5 ) break;
	}
	args.SetInt( "reprisal_vest_pieces", total );
}
}

bool corpseGore::VestImpact( idEntity *target, const idVec3 &contact, const idVec3 &dir ) {
	if ( !target->IsType( idAI::Type ) || target->IsHidden() || (!g_decals.GetBool() && !g_bloodEffects.GetBool()) ||
	     (idStr::Icmpn(target->GetEntityDefName(),"monster_zsec_",13) &&
	      idStr::Icmpn(target->spawnArgs.GetString("scriptobject"),"monster_zombie_security",23)) ) return false;
	idAI *actor = static_cast<idAI *>( target );
	idAnimator *anim = actor->GetAnimator();
	modelTrace_t hit;
	if ( !gameRenderWorld->ModelTrace( hit, actor->GetModelDefHandle(), contact - dir * 36.0f, contact + dir * 32.0f, 0, true ) ||
	     !hit.material || !strstr( hit.material->GetName(), "/security/" ) || idStr::Icmp(actor->GetDamageGroup(hit.jointNumber), "chest") ) return false;

	const jointHandle_t chest = anim->GetJointHandle( "Chest" );
	idVec3 origin, top, left, right;
	idMat3 axis, unused;
	if ( !actor->GetJointWorldTransform( chest, gameLocal.time, origin, axis ) ||
	     !actor->GetJointWorldTransform( anim->GetJointHandle("Shoulders"), gameLocal.time, top, unused ) ||
	     !actor->GetJointWorldTransform( anim->GetJointHandle("Lshldr"), gameLocal.time, left, unused ) ||
	     !actor->GetJointWorldTransform( anim->GetJointHandle("Rshldr"), gameLocal.time, right, unused ) ) return false;
	idVec3 up = top - origin, side = left - right;
	const float height = up.Normalize();
	side -= up * (up * side);
	if ( side.Normalize() < 1.0f || height < 1.0f ) return false;
	const idVec3 front = side.Cross( up );
	const idVec3 offset = hit.point - origin;
	if ( offset * front < 1.0f || hit.normal * front < 0.15f || offset * up < -2.5f || offset * up > height+2.7f ||
	     idMath::Fabs(offset * side) > 10.5f ) return false;

	// Fixed chest-local sites keep separate clusters independent as the rifleman turns.
	idDict &args = actor->spawnArgs;
	const float across = offset * side;
	const int panel = across>3.6f ? 1 : across< -3.6f ? 4 : 2;
	const int missing = args.GetInt("reprisal_vest_missing");
	if ( missing & panel ) return false;
	// Two hits to one panel, or several simultaneous pellets, can pull it
	// away. A burst can only detach each panel once, regardless of site.
	const idStr dentKey=va("reprisal_vest_dents_%d",panel);
	const idStr sprayKey=va("reprisal_vest_spray_%d",panel);
	const idStr hitKey=va("reprisal_vest_last_%d",panel);
	const bool sameBlast=gameLocal.time-args.GetInt(hitKey,"-1000")<36;
	const int dents=args.GetInt(dentKey)+(sameBlast ? 0 : 1);
	const int pellets=sameBlast ? args.GetInt(sprayKey)+1 : 1;
	args.SetInt(sprayKey,pellets);
	if ( !sameBlast ) {
		args.SetInt(hitKey,gameLocal.time);
		args.SetInt(dentKey,dents);
	}
	// Single rounds now progress through chip -> cracked ceramic -> exposed
	// backing. A concentrated shotgun blast may still tear it free at once.
	const bool lostPlate=dents>=3 || pellets>=4;
	if ( sameBlast && !lostPlate ) return true;
	const idVec3 local = offset * axis.Transpose();
	const int count = args.GetInt( "reprisal_vest_count" );
	int site = count;
	float nearest = 3.25f * 3.25f;
	for ( int i = 0; i < count; ++i ) {
		const float distance = (args.GetVector(va("reprisal_vest_point_%d",i)) - local).LengthSqr();
		if ( distance < nearest ) { nearest = distance; site = i; }
	}
	if ( site == count ) {
		if ( count >= 8 ) return false;
		args.SetInt( "reprisal_vest_count", count + 1 );
		args.SetVector( va("reprisal_vest_point_%d",site), local );
		args.SetVector( va("reprisal_vest_normal_%d",site), hit.normal * axis.Transpose() );
	}
	const int stage = args.GetInt( va("reprisal_vest_stage_%d",site) );
	if ( stage >= 3 && !lostPlate ) return false;
	// Pellets arriving in the same volley chip a site once.
	if ( !lostPlate && stage && gameLocal.time - args.GetInt(va("reprisal_vest_time_%d",site)) < 36 ) return true;
	const idVec3 center = origin + args.GetVector(va("reprisal_vest_point_%d",site)) * axis;
	const idVec3 normal = args.GetVector(va("reprisal_vest_normal_%d",site)) * axis;
	idVec3 u, v;
	normal.NormalVectors( u, v );
	float angle = idMath::ATan( -(up * v), up * u );
	if ( angle < 0 ) angle += idMath::TWO_PI;
	const modelWoundType_t stages[] = { WOUND_VEST_CHIP, WOUND_VEST_CRACK, WOUND_VEST_TEAR };
	if ( g_decals.GetBool() ) {
		if ( !lostPlate ) {
			const bool cracked=dents==2 || stage>0;
			const float tilt=idMath::ClampFloat(-.47f,.47f,dir*side);
			actor->ProjectOverlayRotated(center,-normal,cracked?11.f:6.25f,
				ModelWoundMaterial(stages[cracked?1:0]),angle+idMath::TWO_PI+tilt,cracked?1.12f:1.f);
		}
		else {
			const float lateral=panel==1 ? 6.4f : panel==4 ? -6.4f : 0.0f;
			const idVec3 panelCenter=origin+side*lateral+up*(height*.49f)+front*(offset*front);
			actor->ProjectOverlayRotated(panelCenter,-front,16,ModelWoundMaterial(WOUND_VEST_CRACK),angle);
			actor->ProjectOverlayRotated(panelCenter,-front,13,ModelWoundMaterial(WOUND_VEST_TEAR),angle,1.30f);
		}
	}
	if ( lostPlate ) {
		args.SetInt("reprisal_vest_missing",missing|panel);
		actor->GetRenderEntity()->shaderParms[SHADERPARM_MD5_WEAR_LEFT]=-float(missing|panel);
		actor->UpdateVisuals();
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Vest panel detached %s panel=%d missing=%d\n",actor->GetName(),panel,missing|panel);
	}
	if ( stage < 2 && gameLocal.time >= args.GetInt("reprisal_vest_click") ) {
		actor->StartSoundShader( declManager->FindSound("smallpanel_impact"), SND_CHANNEL_ANY, 0, false, NULL );
		args.SetInt( "reprisal_vest_click", gameLocal.time + 85 );
	}
	ThrowVestChips( *actor, hit.point, hit.normal, dir, stage, lostPlate );
	args.SetInt( va("reprisal_vest_stage_%d",site), lostPlate ? 3 : Max(dents,stage+1) );
	args.SetInt( va("reprisal_vest_time_%d",site), gameLocal.time );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Vest wound %s site %d stage %d at %s\n", actor->GetName(), site, lostPlate ? 3 : Max(dents,stage+1), center.ToString(1) );
	return true;
}

static bool ReceivesShotBlood( idEntity *body, bool directContact ) {
	if ( !body || body->IsHidden() || !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() ) return false;
	if ( body->IsType( idAI::Type ) ) {
		if ( body->health <= 0 ) return !idAI::UsesRetailDeath( body );
		// Trite and Tick use retail impact particles even on the shot that kills them.
		if ( idAI::UsesRetailDeath( body ) && body->scriptObject.GetTypeDef()->Inherits(
			gameLocal.program.FindType( "monster_demon_trite" ) ) ) return false;
		if ( body->fl.takedamage ) return true;
		// The Guardian routes damage through a separate weak point. A round can
		// still hit its visible body while its health is protected by the script.
		const idPlayer *player = gameLocal.GetLocalPlayer();
		return directContact && player && !gameLocal.inCinematic && static_cast<idAI *>( body )->team != player->team;
	}
	if ( body->spawnArgs.GetBool( "remakeCorpse" ) ) return body->spawnArgs.GetBool( "bleed", "1" );
	idAFEntity_Base *corpse = Corpse( body );
	return corpse && (body->spawnArgs.GetBool( "bleed" ) || Profile( corpse ) || idAFEntity_Base::ImpactRagdoll( corpse ));
}

static bool CanScorch( idEntity *target, idEntity *body ) {
	if ( !target || !body || target->IsHidden() || body->IsHidden() || target->GetModelDefHandle() < 0 ||
	     !CoopScenery::GoreRules() || ( !g_decals.GetBool() && !g_bloodEffects.GetBool() ) || body->IsType( idPlayer::Type ) ) return false;
	if ( body->IsType( idAI::Type ) ) return !idAI::UsesRetailDeath( body ) && (body->health <= 0 || body->fl.takedamage);
	if ( target->spawnArgs.GetBool( "remakeCorpse" ) ) return true;
	idAFEntity_Base *corpse = Corpse( body );
	return corpse && (body->spawnArgs.GetBool( "bleed" ) || Profile( corpse ));
}

static bool WoundSurface( idEntity *target, idEntity *body, const idVec3 &source, const idVec3 &aim, const idVec3 &dir,
                         const idVec3 *contactNormal, idVec3 &point, idVec3 &normal, modelTrace_t *surface = NULL ) {
	if ( target->GetModelDefHandle() < 0 ) return false;
	modelTrace_t hit;
	bool onMesh = gameRenderWorld->ModelTrace( hit, target->GetModelDefHandle(), source, aim + dir * 24.0f, 0.0f );
	if ( !onMesh && !contactNormal ) {
		// CanDamage aims at a physics bound. A crouched or two-legged mesh may
		// leave its center empty; try nearby points that the energy can reach.
		idVec3 right, up;
		dir.NormalVectors( right, up );
		const idBounds &bounds = target->GetPhysics()->GetAbsBounds();
		const float span = idMath::ClampFloat( 3.0f, 12.0f, bounds.GetRadius( bounds.GetCenter() ) * 0.24f );
		const idVec3 offsets[] = { up * span, -up * span, right * span, -right * span };
		for ( int i = 0; i < 4 && !onMesh; ++i ) {
			const idVec3 through = aim + offsets[i] + dir * 24.0f;
			if ( !gameRenderWorld->ModelTrace( hit, target->GetModelDefHandle(), source, through, 0.0f ) ) continue;
			trace_t line;
			gameLocal.clip.TracePoint( line, source, hit.point, MASK_SOLID, NULL );
			const idEntity *blocker = gameLocal.GetTraceEntity( line );
			onMesh = line.fraction >= 1.0f || blocker == target || blocker == body;
		}
	}
	if ( onMesh ) {
		if ( surface ) *surface = hit;
		point = hit.point;
		normal = hit.normal;
	} else if ( contactNormal ) {
		point = aim;
		normal = *contactNormal;
	} else {
		return false;
	}
	return true;
}

// Record the actual point on the skin before a lethal hit starts the ragdoll.
// Reuse the persistent triangle overlay, without the plasma geometry cut.
bool corpseGore::MarkDragonHit( idAI &actor, const idVec3 &from, const idVec3 &aim ) {
	idDict &args = actor.spawnArgs;
	args.Delete("reprisal_dragon_joint");
	if ( !CanScorch(&actor,&actor) ) return false;
	idVec3 dir = aim-from, point, normal;
	if ( dir.Normalize() < .001f ) return false;
	modelTrace_t sample;
	if ( !WoundSurface(&actor,&actor,from,aim,dir,NULL,point,normal,&sample) || !sample.material ) return false;
	const char *skin = sample.material->GetName();
	if ( strstr(skin,"/weapons/") || strstr(skin,"shield") || strstr(skin,"sheild") ) return false;
	const jointHandle_t id=static_cast<jointHandle_t>(sample.jointNumber);
	idVec3 origin;
	idMat3 joint;
	if ( id < 0 || id >= actor.GetAnimator()->NumJoints() || !actor.GetJointWorldTransform(id,gameLocal.time,origin,joint) ) return false;
	args.SetInt("reprisal_dragon_joint",id);
	args.SetVector("reprisal_dragon_local",(point-origin)*joint.Transpose());
	args.SetVector("reprisal_dragon_out",normal*joint.Transpose());
	return true;
}

// A heat hit leaves one persistent geometric change per anatomical part.
static bool BurnSurface( idEntity *target, const idVec3 &point, const idVec3 &normal,
                         int jointNumber, modelWoundType_t type, float size );
static void PaintScorch( idEntity *target, const idVec3 &point, const idVec3 &normal, idVec3 dir, modelWoundType_t type, float size, int joint, bool stamp, bool glow );
static void ProjectScorch( idEntity *target, const idVec3 &point, const idVec3 &normal, idVec3 dir, modelWoundType_t type, float size, const modelTrace_t &surface, bool contactHeat ) {
	bool stamp = true;
	const woundHeatKind_t kind = type == WOUND_BEAM ? HEAT_BEAM : type == WOUND_BFG ? HEAT_CORE : HEAT_BOLT;
	const bool glow = contactHeat && g_bloodEffects.GetBool() && surface.material && surface.jointNumber >= 0;
	const modelBlood_t *marks = target->GetRenderEntity()->blood;
	if ( type == WOUND_BEAM && marks && marks->heat.hits && marks->heat.kind == HEAT_CORE &&
		 gameLocal.time - marks->heat.last < 330 ) return;
	if ( surface.material ) {
		const char *material = surface.material->GetName();
		if ( strstr( material, "/weapons/" ) || strstr( material, "shield" ) || strstr( material, "sheild" ) ) return;
		if ( CoopScenery::Host() ) {
			// The burnt parts travel with the body. Only the surface mark needs a message.
			const bool torsoScorch = !(target->GetRenderEntity()->burnedParts & MODEL_BURN_TORSO) && Corpse(target) == target;
			if ( type != WOUND_BEAM || torsoScorch ) stamp = BurnSurface( target, point, normal, surface.jointNumber, type, size );
			if ( idEntity *body = WoundBody(target) ) CoopScenery::Wounds( body );
			CoopScenery::Scorch( *target, point, normal, dir, type, size, surface.jointNumber, stamp, glow );
			return;
		}
		const bool needsCorpseScorch = !(target->GetRenderEntity()->burnedParts & MODEL_BURN_TORSO) && Corpse(target) == target;
		if ( glow && !needsCorpseScorch && target->RefreshWoundHeat( kind, point, normal ) ) return;
		if ( type != WOUND_BEAM || needsCorpseScorch ) stamp = BurnSurface( target, point, normal, surface.jointNumber, type, size );
	}
	if ( CoopScenery::Host() ) return;
	PaintScorch( target, point, normal, dir, type, size, surface.jointNumber, stamp, glow );
}

// A client draws the mark that its server has already judged.
static void PaintScorch( idEntity *target, const idVec3 &point, const idVec3 &normal, idVec3 dir, modelWoundType_t type, float size, int joint, bool stamp, bool glow ) {
	const woundHeatKind_t kind = type == WOUND_BEAM ? HEAT_BEAM : type == WOUND_BFG ? HEAT_CORE : HEAT_BOLT;
	if ( (!stamp || !g_decals.GetBool()) && !glow ) return;
	// Keep the mark aligned with the incoming energy across ribs and armor seams.
	idVec3 face = normal;
	if ( face.Normalize() > 0.0f ) {
		dir = dir * 0.8f - face * 0.2f;
		dir.Normalize();
	}
	idRandom rotation( gameLocal.time ^ (target->entityNumber << 8) );
	const float angle = type == WOUND_BEAM ? 0.40f : rotation.RandomFloat() * idMath::TWO_PI;
	if ( stamp && g_decals.GetBool() ) target->ProjectOverlayRotated( point, type == WOUND_BEAM ? -normal : dir, size, ModelWoundMaterial(type), angle, type == WOUND_BEAM ? 4.5f : 1.0f );
	if ( glow ) target->StartWoundHeat( kind, static_cast<jointHandle_t>(joint), point, normal,
		type == WOUND_BEAM ? size : size * (type == WOUND_BFG ? 1.42f : 1.56f), angle );
}

namespace corpseGore {
void ReplayScorch( idEntity &skin, const idVec3 &point, const idVec3 &normal, const idVec3 &dir, int type, float size, int joint, bool stamp, bool heat ) {
	if ( type == WOUND_GAUSS ) {
		if ( g_decals.GetBool() ) skin.ProjectOverlayRotated( point, -normal, size, ModelWoundMaterial(WOUND_GAUSS), gameLocal.random.RandomFloat() * idMath::TWO_PI );
		return;
	}
	const modelWoundType_t wound = static_cast<modelWoundType_t>(type);
	const bool glow = heat && joint >= 0 && g_bloodEffects.GetBool();
	if ( glow && skin.RefreshWoundHeat( wound == WOUND_BEAM ? HEAT_BEAM : wound == WOUND_BFG ? HEAT_CORE : HEAT_BOLT, point, normal ) ) return;
	PaintScorch( &skin, point, normal, dir, wound, size, joint, stamp, glow );
}
}

bool corpseGore::SealPlasmaCut( idEntity *target, const trace_t &impact ) {
	if ( !g_bloodEffects.GetBool() || !target->IsType(idAFEntity_Base::Type) ||
	     !target->spawnArgs.GetInt(CoopScenery::Host() ? MASK_KEY : "reprisal_stump_active") ) return false;
	// The physics contact can lie on a corner of the bolt's hull. Start with its flight axis.
	const idVec3 dir = impact.endAxis[2];
	const idVec3 rays[] = { impact.endpos, impact.c.point };
	for ( const idVec3 &center : rays ) {
		modelTrace_t cut;
		if ( !gameRenderWorld->ModelTrace( cut, target->GetModelDefHandle(), center - dir * 28.0f, center + dir * 32.0f, 0, true ) ) continue;
		if ( cut.bodyCap && static_cast<idAFEntity_Base *>(target)->CauterizeStump( cut.bodyCap ) ) {
			EmitDrops( "reprisal_plasma_contact", cut.point + cut.normal, cut.normal, target->entityNumber );
			return true;
		}
	}
	return false;
}

// Feed both the contact flash and the cooling sound from one budget. No new
// entity or thinker is needed, even for overlapping BFG splashes.
static void SmolderContact( idEntity &body, const idVec3 &point, const idVec3 &normal, bool plasma ) {
	const int now = gameLocal.time;
	const idPlayer *viewer = gameLocal.GetLocalPlayer();
	const bool host = CoopScenery::Host();
	if ( (!viewer && !host) || !gameLocal.world || !g_bloodEffects.GetBool() ||
	     body.spawnArgs.GetInt( "reprisal_next_cinders" ) > now ||
	     gameLocal.world->spawnArgs.GetInt( "reprisal_next_cinders" ) > now ||
	     (viewer && (point - viewer->GetEyePosition()).LengthSqr() > Square( 850.0f )) || (viewer && !gameLocal.InPlayerPVS( &body )) ) return;
	body.spawnArgs.SetInt( "reprisal_next_cinders", now + 380 );
	gameLocal.world->spawnArgs.SetInt( "reprisal_next_cinders", now + 90 );
	const idVec3 origin = point + 2.0f * normal;
	if ( plasma ) corpseGore::EmitDrops( "reprisal_plasma_contact", origin, normal, body.entityNumber );
	corpseGore::EmitDrops( "reprisal_remains_cinders", origin, normal, body.entityNumber );
	if ( body.spawnArgs.GetInt( "reprisal_next_crackle" ) <= now && gameLocal.world->spawnArgs.GetInt( "reprisal_next_crackle" ) <= now ) {
		body.StartSoundShader( declManager->FindSound( "reprisal_remains_crackle" ), SND_CHANNEL_ANY, 0, host, NULL );
		body.spawnArgs.SetInt( "reprisal_next_crackle", now + 1450 );
		gameLocal.world->spawnArgs.SetInt( "reprisal_next_crackle", now + 360 );
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Cooling remains %s at %d\n", body.GetName(), now );
}

void corpseGore::ScorchImpact( idEntity *target, const idVec3 &source, const idVec3 &aim, modelWoundType_t type, float size, const idVec3 *contactNormal, int clipId ) {
	idEntity *body = WoundBody( target );
	if ( !CanScorch( target, body ) ) return;
	const renderEntity_t &render = *target->GetRenderEntity();
	const bool directHeat = contactNormal && g_bloodEffects.GetBool();
	const bool remains = g_bloodEffects.GetBool() && (Corpse( body ) || body->spawnArgs.GetBool( "remakeCorpse" ));
	if ( directHeat && remains ) {
		SmolderContact( *body, aim, *contactNormal, type == WOUND_PLASMA );
	} else if ( directHeat && type == WOUND_PLASMA ) {
		// Put the flash in front of the struck skin, including hits that only refresh an existing burn.
		EmitDrops( "reprisal_plasma_contact", aim + *contactNormal * 3.0f, *contactNormal, target->entityNumber );
	}
	const bool needsCorpseScorch = target == body && !(render.burnedParts & MODEL_BURN_TORSO) && Corpse(target) == target;
	if ( directHeat && !needsCorpseScorch && target->RefreshWoundHeat( type == WOUND_BFG ? HEAT_CORE : HEAT_BOLT, aim, *contactNormal ) ) return;
	if ( !directHeat && (render.burnedParts & MODEL_BURN_SEPARATE_HEAD) ) return;
	if ( !directHeat && !needsCorpseScorch && clipId < 0 && target == body && body->IsType( idAFEntity_Base::Type ) ) {
		const jointHandle_t joint = CLIPMODEL_ID_TO_JOINT_HANDLE( clipId );
		if ( joint >= 0 && joint < render.numJoints ) {
			if ( render.burnedParts ) {
				const idDict *profile = Profile( static_cast<idAFEntity_Base *>( body ) );
				if ( profile && (render.burnedParts & profile->GetInt( body->GetAnimator()->GetJointName(joint) )) ) return;
			}
			for ( const renderTorsoWound_t *wound : { &render.chestWound, &render.bellyWound } ) {
				if ( wound->charred && wound->joint == joint && render.joints ) {
					const idJointMat &pose = render.joints[joint];
					const idVec3 center = render.origin + (pose.ToVec3() + pose * wound->point) * render.axis;
					if ( (aim-center).LengthSqr() <= Square(wound->radius) ) return;
				}
			}
		}
	}
	idVec3 dir = aim - source, point, normal;
	modelTrace_t surface = {};
	if ( dir.Normalize() > 0.001f && WoundSurface( target, body, source, aim, dir, contactNormal, point, normal, &surface ) ) {
		if ( !directHeat && remains && type == WOUND_BFG ) SmolderContact( *body, point, normal, false );
		// The generated lining follows the chest anchor but has no MD5 joint of its own.
		if ( surface.jointNumber < 0 && surface.material && (render.chestWound.frontStage || render.chestWound.backStage) ) {
			const char *name = surface.material->GetName();
			if ( !idStr::Cmp(name,"models/reprisal/gore/darkblood") ||
			     !idStr::Cmp(name,"models/reprisal/scorch/charred_tissue") || !idStr::Cmp(name,"models/reprisal/scorch/imp_ember") )
				surface.jointNumber = render.chestWound.joint;
		}
		ProjectScorch( target, point, normal, dir, type, size, surface, directHeat );
	}
}

static void ContactBurst( idEntity *body, const char *effect, const idVec3 &start, const idVec3 &normal, const idVec3 &dir, int seed ) {
	const idVec3 outward = normal * 1.2f - dir * 0.45f - body->GetPhysics()->GetGravityNormal() * 0.25f;
	corpseGore::EmitDrops( effect, start, outward, seed );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Blood spray %s %s\n", body->GetName(), effect );
}

void corpseGore::ShotSpray( idEntity *target, trace_t &hit, const idVec3 &direction, shotBlood_t kind, int projectileNumber ) {
	idEntity *body = WoundBody( target );
	if ( !ReceivesShotBlood( body, true ) ) return;
	idVec3 point = hit.c.point, normal = hit.c.normal;
	const idMaterial *material = hit.c.material;
	if ( hit.c.id >= 0 && target->GetModelDefHandle() >= 0 ) {
		// A rigid collision hull can be inside the animated skin, especially on a fallen body.
		modelTrace_t surface;
		if ( gameRenderWorld->ModelTrace( surface, target->GetModelDefHandle(), point - direction * 32.0f, point + direction * 28.0f, 0, true ) ) {
			// Use the same posed skin contact for the wound and the spray. Physics still uses the original hull hit.
			point = hit.c.point = surface.point;
			normal = hit.c.normal = surface.normal;
			material = hit.c.material = surface.material;
			if ( surface.jointNumber >= 0 ) hit.c.id = JOINT_HANDLE_TO_CLIPMODEL_ID( surface.jointNumber );
		} else if ( body->spawnArgs.GetBool( "bleed" ) ) {
			material = NULL; // The hull material does not describe this body's skin.
		}
	}
	if ( material && !body->IsType( idAI::Type ) ) {
		const int type = material->GetSurfaceType();
		if ( type == SURFTYPE_METAL || type == SURFTYPE_STONE || type == SURFTYPE_GLASS ) return;
	}
	if ( normal * direction > 0.0f ) normal = -normal;
	if ( body->IsType(idAI::Type) && gameLocal.time>=body->spawnArgs.GetInt("reprisal_contact_wet")-8200 )
		body->spawnArgs.SetInt("reprisal_contact_wet",gameLocal.time+9500);
	const idVec3 start = point + normal * 2.5f - direction * 1.5f;
	const int seed = (body->entityNumber << 8) ^ projectileNumber;
	const bool pellets = kind == PELLET_HIT;
	const bool mainPellet = pellets && gameLocal.time - body->spawnArgs.GetInt( "reprisal_last_pellet_fan", "-100" ) >= 66;
	if ( gameLocal.world && (kind==BLAST_HIT || kind==CHAINGUN_HIT || mainPellet) ) {
		idPlayer *p = mainPellet ? gameLocal.GetLocalPlayer() : NULL;
		const bool close = p && (p->GetEyePosition()-point).LengthSqr()<Square(215.f);
		gameLocal.world->Mist(start,normal,kind==BLAST_HIT?85:close?76:mainPellet?44:18);
	}
	const char *effect = "remake_blood_hit";
	idVec3 sprayNormal = normal;
	if ( kind == BLAST_HIT ) {
		effect = "remake_blood_blast";
	} else {
		// Each round throws drops across the silhouette, including simultaneous pellet contacts.
		const idVec3 up = -body->GetPhysics()->GetGravityNormal();
		idVec3 side = direction.Cross( up );
		if ( side.Normalize() < 0.01f ) {
			idVec3 other;
			direction.NormalVectors( side, other );
		}
		idRandom pattern( seed ^ gameLocal.time );
		const float spread = kind == CHAINGUN_HIT ? 1.25f : 0.72f;
		sprayNormal += side * (pattern.RandomInt(2) ? spread : -spread) + up * (0.18f + 0.17f * pattern.RandomFloat());
		if ( kind == CHAINGUN_HIT ) effect = "reprisal_blood_chaingun";
		else if ( pellets ) effect = mainPellet ? "remake_blood_shotgun" : "remake_blood_pellet";
	}
	ContactBurst( body, effect, start, sprayNormal, direction, seed );

	if ( mainPellet ) {
		body->spawnArgs.SetInt( "reprisal_last_pellet_fan", gameLocal.time );
		// At most one short puff for a cloud of pellets, even when it hits
		// three bodies. Never emit a second cloud along the exit trajectory.
		idPlayer *local=gameLocal.GetLocalPlayer();
		if ( local && g_goreExtras.GetBool() && CoopScenery::GorePaint() &&
		     (local->GetEyePosition()-point).LengthSqr()<Square(188.f) &&
		     gameLocal.time>=local->spawnArgs.GetInt("reprisal_mist_next") ) {
			EmitDrops("reprisal_close_mist",point+normal*2.f,normal,seed^791);
			local->spawnArgs.SetInt("reprisal_mist_next",gameLocal.time+108);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Close mist %s\n",body->GetName());
		}
	}
	if ( idAI::UsesRetailDeath( body ) ) return;
	idVec3 outlet = start;
	// Spend at most one reverse skin trace per target per burst. This is
	// a cosmetic exit on the same actor, not a second damage or wall trace.
	// Only the primary pellet of the volley requests the paired back-face trace.
	const idEntity *projectile=(projectileNumber>=0 && projectileNumber<ENTITYNUM_WORLD)?gameLocal.entities[projectileNumber]:NULL;
	const bool penetrating=projectile && projectile->IsType(idProjectile::Type) && !projectile->spawnArgs.GetBool("reprisal_gauss") &&
		(projectile->spawnArgs.GetBool("reprisal_pierces_actors") ||
		 !idStr::Icmp(projectile->spawnArgs.GetString("def_damage"),"damage_reprisal_slug"));
	const bool doubleShot=mainPellet && projectile && !idStr::Icmp(projectile->spawnArgs.GetString("def_damage"),"damage_shotgun_double");
	if ( (doubleShot || kind==BLAST_HIT) && gameLocal.world && GorePressure()==0 && g_goreExtras.GetBool() &&
	     g_goreQuality.GetInteger()>=2 && gameLocal.GetLocalPlayer() &&
	     (gameLocal.GetLocalPlayer()->GetEyePosition()-point).LengthSqr()<Square(420.f) &&
	     gameLocal.time>=gameLocal.world->spawnArgs.GetInt("rp_shear_fog") ) {
		gameLocal.world->spawnArgs.SetInt("rp_shear_fog",gameLocal.time+145);
		EmitDrops("rp_wide_mist",point+normal*4,normal,seed^813);
	}
	const bool slug=kind==BULLET_HIT || kind==CHAINGUN_HIT || (penetrating && (!pellets || mainPellet));
	const bool exit=slug && body->IsType(idAFEntity_Base::Type) && g_decals.GetBool() && g_goreExtras.GetBool() && g_goreQuality.GetInteger()>0 &&
		!gameLocal.isMultiplayer && gameLocal.time>=body->spawnArgs.GetInt("reprisal_outlet_after") &&
		body->spawnArgs.GetInt("reprisal_outlet_count")<14;
	if ( exit ) body->spawnArgs.SetInt("reprisal_outlet_after",gameLocal.time+115);
	if ( ((mainPellet && !penetrating && g_decals.GetBool() && GorePressure()<2) || exit) &&
	     BallisticExit(target,point,direction,outlet,penetrating?20.f:mainPellet?23.f:kind==CHAINGUN_HIT?16.f:13.f) ) {
		if ( exit ) {
			body->spawnArgs.SetInt("reprisal_outlet_count",body->spawnArgs.GetInt("reprisal_outlet_count")+1);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Exit wound %s %.1f\n",body->GetName(),(outlet-point).Length());
		}
		EmitDrops( mainPellet?"remake_blood_jet":"reprisal_blood_ribbon", outlet, direction, seed ^ 187 );
		if ( exit && (penetrating || kind==CHAINGUN_HIT) && GorePressure()==0 && g_goreQuality.GetInteger()>=2 && gameLocal.world ) {
			trace_t wall;
			gameLocal.clip.TracePoint(wall,outlet,outlet+direction*98.f,MASK_SOLID,body);
			if ( wall.fraction<1 && wall.c.entityNum==ENTITYNUM_WORLD && wall.c.normal*direction<-.3f ) {
				gameLocal.world->Mist(wall.endpos+wall.c.normal,wall.c.normal,24);
			}
		}
	}
	if ( gameLocal.world && (!pellets || mainPellet) ) {
		const bool heavy = pellets || kind == BLAST_HIT;
		gameLocal.world->SprayBlood( body, outlet, direction, heavy ? idWorldspawn::HEAVY_SPRAY : idWorldspawn::BULLET_SPRAY );
	}
}

// A tether or a blast has a damage point and line of sight, but no collision trace.
// Locate the exposed side of the target for the blast, Soul Cube or BFG burn.
bool corpseGore::AreaImpact( idEntity *target, const idVec3 &source, const idVec3 &aim, shotBlood_t kind, int projectileNumber, float bfgScorchSize ) {
	if ( !target || target->IsHidden() ) return false;
	idEntity *body = WoundBody( target );
	const bool beam = kind == BFG_BEAM_HIT;
	const bool spray = !beam && kind != BFG_HIT && ReceivesShotBlood( body, false );
	const bool burn = (beam || kind == BFG_HIT) && bfgScorchSize > 0.0f && CanScorch( target, body );
	if ( !spray && !burn ) return false;

	idVec3 dir = aim - source;
	if ( dir.Normalize() < 0.001f ) dir = idVec3( 0, 0, 1 );
	const idBounds &bounds = target->GetPhysics()->GetAbsBounds();
	// At contact the BFG or the Soul Cube can already be inside the target.
	// Start outside its near side so the brief spray is visible on the skin.
	const idVec3 traceStart = bounds.ContainsPoint( source ) ? aim - dir * ((bounds[1] - bounds[0]).Length() + 8.0f) : source;
	idVec3 point, normal;
	modelTrace_t surface = {};
	const bool onMesh = WoundSurface( target, body, traceStart, aim, dir, NULL, point, normal, &surface );
	if ( onMesh ) {
		if ( burn ) ProjectScorch( target, point, normal, dir, beam ? WOUND_BEAM : WOUND_BFG, bfgScorchSize, surface, beam );
	} else {
		if ( !spray ) return false;
		// An animation can leave the center of the damage bounds empty. Put the
		// short burst on the exposed side of the same target, along the tested ray.
		float distance;
		point = aim;
		if ( bounds.RayIntersection( traceStart, dir, distance ) && distance >= 0.0f && distance <= (aim-traceStart).Length() )
			point = traceStart + dir * distance;
		normal = -dir;
	}
	if ( spray ) {
		const idVec3 start = point + normal * 2.0f;
		const bool blast = kind == BLAST_HIT;
		ContactBurst( body, blast ? "remake_blood_blast" : "remake_blood_arc", start, normal, dir, (body->entityNumber << 8) ^ projectileNumber );
		if ( blast && gameLocal.world && !idAI::UsesRetailDeath( body ) )
			gameLocal.world->SprayBlood( body, start, dir, idWorldspawn::HEAVY_SPRAY );
	}
	return true;
}

// A piece keeps the source skin and the exact pose of the hit frame while a single
// small rigid body simulates it. No actor, script, duplicate inventory or kill credit.
static const idEventDef EV_ShedPiece( "<reprisalShedPiece>", "v" );
static const idEventDef EV_PiecePool( "<reprisalPiecePool>", "d" );

class idCorpsePiece : public idEntity {
public:
	CLASS_PROTOTYPE( idCorpsePiece );
	int poseStamp=-1, poseDuration=0;
	idVec3 poseFrom,poseTo;
	idQuat poseRot,poseTarget;
	void NetPose(const idVec3 &p,const idMat3 &axis){
		int gap=gameLocal.time-poseStamp;
		if(poseStamp>=0 && gap>=poseDuration){poseFrom=poseTo;poseRot=poseTarget;}
		else{poseFrom=rigid.GetOrigin();poseRot=rigid.GetAxis().ToQuat();}
		poseTo=p;poseTarget=axis.ToQuat();
		poseDuration=poseStamp<0 || gap>120 || gap<=0 || (p-poseFrom).LengthSqr()>Square(96.f)?0:Min(gap,48);
		poseStamp=gameLocal.time;
		BecomeActive(TH_THINK);
	}
	idCorpsePiece() : frozenJoints( NULL ), combat( NULL ), limbAxis( vec3_origin ), tipUntil( 0 ) {}
	virtual ~idCorpsePiece() { delete combat; SetPhysics( NULL ); Mem_Free16( frozenJoints ); }
	bool Init( idEntity *source, idRenderModel *mesh, int part, const idVec3 &dir, bool throwPiece );
	void LaunchWaist( const idVec3 &incoming, const idVec3 &pelvisVelocity, bool rocket );
	bool SplitJoint( const idVec3 &point, const idVec3 &dir, int clipId, const char *damageName, float scale );
	void Save( idSaveGame *save ) const;
	void Restore( idRestoreGame *save );
	virtual void Think();
	virtual void Present();
	virtual bool Collide( const trace_t &collision, const idVec3 &velocity );
	void Event_PiecePool( int attempt );
	void Event_ShedPiece( idVec3 &normal );
	float TissueVolume();
	void Shatter( const idVec3 &point, const idVec3 &dir, const char *damageName );
	virtual void FreeModelDef() { if ( combat ) combat->Unlink(); idEntity::FreeModelDef(); }
	virtual void AddDamageEffect( const trace_t &hit, const idVec3 &velocity, const char *damageName );
private:
	idPhysics_RigidBody rigid;
	idJointMat *frozenJoints;
	idClipModel *combat;
	idVec3 limbAxis;
	int tipUntil;
	bool floorImpact = false; // Transient contact during the current physics step.
	void TipLimb( const idVec3 &normal, float targetSpeed );
	void UpdateWaistFall( int age );
	void ClearLimbOverlap( const idVec3 &outward, bool blast = false );
};

CLASS_DECLARATION( idEntity, idCorpsePiece )
	EVENT( EV_ShedPiece, idCorpsePiece::Event_ShedPiece )
	EVENT( EV_PiecePool, idCorpsePiece::Event_PiecePool )
END_CLASS

// MD5 surfaces may have unused or collapsed vertices outside the visible
// limb. Those vertices must not enlarge the volume, collision hull or burst.
static idBounds TissueBounds( const idRenderModel &mesh, idVec3 *extremes = NULL, const idMat3 *toLocal = NULL ) {
	idBounds bounds;
	bounds.Clear();
	for ( int i = 0; i < mesh.NumBaseSurfaces(); ++i ) {
		const modelSurface_t &s = *mesh.Surface( i );
		if ( !s.geometry || !s.shader || !s.shader->IsDrawn() ) continue;
		const srfTriangles_t &t = *s.geometry;
		for ( int j = 0; j + 2 < t.numIndexes; j += 3 ) {
			const idVec3 &a = t.verts[t.indexes[j]].xyz, &b = t.verts[t.indexes[j + 1]].xyz, &c = t.verts[t.indexes[j + 2]].xyz;
			if ( (b - a).Cross(c - a).LengthSqr() < 1.0e-8f ) continue;
			for ( int k = 0; k < 3; ++k ) {
				const idVec3 &v = t.verts[t.indexes[j+k]].xyz;
				if ( extremes ) {
					for ( int n = 0; n < 3; ++n ) {
						if ( v[n] < bounds[0][n] ) extremes[2*n] = v;
						if ( v[n] > bounds[1][n] ) extremes[2*n+1] = v;
					}
				}
				bounds.AddPoint( toLocal ? v * *toLocal : v );
			}
		}
	}
	return bounds;
}

// Measure the detached pose itself. A diagonal forearm in a standing
// character's coordinate system otherwise gets a squat, almost cubic hull.
static idClipModel *LimbClipModel( const idRenderModel &mesh, const idVec3 extremes[6],
		const idVec3 &pivot, idVec3 &axis ) {
	float longest = 0.0f;
	for ( int i = 1; i < 6; ++i ) {
		for ( int j = 0; j < i; ++j ) {
			const idVec3 span = extremes[i] - extremes[j];
			if ( span.LengthSqr() > longest ) { axis = span; longest = span.LengthSqr(); }
		}
	}
	if ( axis.Normalize() < 1.0f ) return NULL;
	const idMat3 basis = axis.ToMat3(), inverse = basis.Transpose();
	const idBounds fit = TissueBounds( mesh, NULL, &inverse );
	const idVec3 center = fit.GetCenter();
	idVec3 half = (fit[1] - center) * 0.80f;
	for ( int i = 0; i < 3; ++i ) half[i] = Max( 1.0f, half[i] );
	idTraceModel hull( idBounds( -half, half ) );
	hull.Rotate( basis );
	hull.Translate( center * basis - pivot );
	return new idClipModel( hull );
}

void idCorpsePiece::TipLimb( const idVec3 &normal, float targetSpeed ) {
	idVec3 length = limbAxis * rigid.GetAxis();
	const float slope = length * normal;
	if ( idMath::Fabs( slope ) < 0.23f ) return;
	if ( slope < 0 ) length = -length;
	idVec3 side = length - normal * (length * normal);
	if ( side.Normalize() < 0.12f ) {
		side = rigid.GetLinearVelocity();
		side -= normal * (side * normal);
		if ( side.Normalize() < 0.01f ) side = normal.ToMat3()[1];
	}
	idVec3 rotation = length.Cross( side );
	rotation.Normalize();
	float delta = targetSpeed - rotation * rigid.GetAngularVelocity();
	if ( delta <= 0 ) return;
	const idVec3 force = rotation.Cross( length );
	impactInfo_t at;
	const idVec3 origin = rigid.GetOrigin();
	rigid.GetImpactInfo( 0, origin, &at );
	const float response = rotation * (at.invInertiaTensor * length.Cross( force ));
	if ( response <= 1e-8f ) return;
	// Equal and opposite impulses tip about the center without sliding the piece.
	const idVec3 impulse = force * (0.5f * Min( delta, 4.0f ) / response);
	rigid.ApplyImpulse( 0, origin + length, impulse );
	rigid.ApplyImpulse( 0, origin - length, -impulse );
}

void idCorpsePiece::ClearLimbOverlap( const idVec3 &outward, bool blast ) {
	idClipModel *clip = rigid.GetClipModel();
	const idVec3 start = rigid.GetOrigin(), up = -rigid.GetGravityNormal();
	const int mask = rigid.GetClipMask();
	const idMat3 &axis = rigid.GetAxis();
	if ( !gameLocal.clip.Contents( start, clip, axis, mask, this ) ) return;
	const idVec3 offsets[] = { up, -outward, outward, up + outward, up - outward };
	for ( float dist = 2.0f; dist <= 16.0f; dist *= 2.0f ) {
		for ( int i = 0; i < 5; ++i ) {
			const idVec3 clear = start + offsets[i] * dist;
			trace_t path;
			if ( gameLocal.clip.TracePoint( path, start, clear, mask, this ) ||
			     gameLocal.clip.Contents( clear, clip, axis, mask, this ) ) continue;
			gameLocal.clip.Translation( path, clear, start, clip, axis, mask, this );
			if ( blast && gameLocal.clip.Contents( path.endpos, clip, axis, mask, this ) ) continue;
			rigid.SetOrigin( path.endpos );
			return;
		}
	}
	// A lethal pose can already have its center inside a protruding wall.
	// In that case every trace starting there fails. Sweep the full hull
	// from the entry side instead, bounded to one stance width.
	if ( blast ) {
		const idVec3 clear = start - outward * 32.0f + up * 16.0f;
		if ( !gameLocal.clip.Contents( clear, clip, axis, mask, this ) ) {
			trace_t path;
			gameLocal.clip.Translation( path, clear, start, clip, axis, mask, this );
			rigid.SetOrigin( path.endpos );
		}
	}
}

// The boots and hips seldom line up with the actor's vertical axis.
// Fit the resting face to both contact points in this particular stance.
// The other two pairs of faces let the body roll over the heels first.
static bool WaistHull( idTraceModel &hull, const idRenderModel &mesh, const idVec3 &center, const idVec3 &half, idVec3 &axis ) {
	if ( half.z < 11.0f ) return false;
	idVec3 ends[2]={idVec3(1e6f,0,0),idVec3(1e6f,0,0)};
	for ( int i=0; i<mesh.NumBaseSurfaces(); ++i ) {
		const modelSurface_t &s=*mesh.Surface(i);
		if ( !s.geometry || !s.shader || !s.shader->IsDrawn() ) continue;
		const srfTriangles_t &t=*s.geometry;
		for ( int j=0; j+2<t.numIndexes; j+=3 ) {
			const idVec3 &a=t.verts[t.indexes[j]].xyz, &b=t.verts[t.indexes[j+1]].xyz, &c=t.verts[t.indexes[j+2]].xyz;
			if ( (b-a).Cross(c-a).LengthSqr()<1e-8f ) continue;
			for ( int k=0; k<3; ++k ) {
				const idVec3 p=t.verts[t.indexes[j+k]].xyz-center;
				const int end=p.z>0;
				if ( idMath::Fabs(p.z)>.38f*half.z && p.x<ends[end].x ) ends[end]=p;
			}
		}
	}
	if ( ends[0].x>=-1 || ends[1].x>=-1 ) return false;
	idVec3 length=ends[1]-ends[0];
	length.y=0;
	if ( length.Normalize()<10 || length.z<.96f ) return false;
	const idVec3 front(length.z,0,-length.x);
	const float depth=idMath::ClampFloat(2.0f,1.22f*half.x,-(front*ends[0]) - .45f);
	// Convert contact depth to the radius of a regular hexagon (1/cos(30)).
	const idVec3 size(half.z,depth*1.1547005f,half.y);
	hull.SetupCylinder(idBounds(-size,size),6);
	hull.Rotate(idMat3(length,front,idVec3(0,1,0)));
	axis=length;
	return true;
}

// Apply a pure torque in world space. The solver scales inverse inertia,
// so setting angular momentum directly would depend on the pose and mass.
static void TiltWaist( idPhysics_RigidBody &body, const idVec3 &up, const idVec3 &back, float speed, float maxChange = 3.8f ) {
	const idVec3 axis=up.Cross(back);
	impactInfo_t at;
	const idVec3 origin=body.GetOrigin();
	body.GetImpactInfo(0,origin,&at);
	const float response=axis*(at.invInertiaTensor*axis);
	if ( response<1e-8f ) return;
	const float change=idMath::ClampFloat(-1.0f,maxChange,speed-body.GetAngularVelocity()*axis);
	const idVec3 impulse=back*(.5f*change/response);
	body.ApplyImpulse(0,origin+up,impulse);
	body.ApplyImpulse(0,origin-up,-impulse);
}

// Keep the hips at their posed position. The feet leave the ground a little
// later as the pair tips away from the shot, independently of the victim's yaw.
void idCorpsePiece::LaunchWaist( const idVec3 &incoming, const idVec3 &pelvisVelocity, bool rocket ) {
	const idVec3 up = -rigid.GetGravityNormal();
	if ( up.LengthSqr() < 0.5f ) return;
	idVec3 away = incoming - up * ( incoming * up );
	if ( away.Normalize() < 0.05f ) {
		away = pelvisVelocity - up * ( pelvisVelocity * up );
		if ( away.Normalize() < 1.0f ) {
			away = -rigid.GetAxis()[0];
			away -= up * ( away * up );
			if ( away.Normalize() < 0.1f ) away = up.ToMat3()[1];
		}
	}

	// The ragdoll's pelvis already carries the shotgun's range and mass scaling.
	// A direct rocket only tips the original AF. Supply the blast once here,
	// since the same tick's radial push deliberately skips the detached pair.
	const float forward = Max( 0.0f, pelvisVelocity * away );
	const float speed = rocket ? idMath::ClampFloat( 400.0f, 455.0f, 330.0f + forward ) :
	                             idMath::ClampFloat( 155.0f, 408.0f, 0.90f * forward );
	const float lift = rocket ? 177.0f : 78.0f + 0.18f * speed;

	// Reduce the run-up near a wall. The swept rigid body handles the actual
	// collision without moving the spawn point during the launch.
	const idVec3 from = rigid.GetOrigin();
	trace_t wall;
	gameLocal.clip.TracePoint( wall, from, from + away * 96.0f, rigid.GetClipMask(), this );
	const float room = idMath::ClampFloat( 0.0f, 1.0f, ( wall.fraction * 96.0f - 18.0f ) / 78.0f );
	idVec3 roll = away;
	idVec3 launch = away * ( speed * ( 0.29f + 0.71f * room ) ) + up * ( lift * ( 0.70f + 0.30f * room ) );
	if ( room < 0.35f ) {
		// The initial push still hits the wall. Let the hips fold away
		// from it instead of driving the rotation into a closed corner.
		idVec3 normal = wall.c.normal - up * ( wall.c.normal * up );
		if ( normal.Normalize() < 0.1f ) normal = -away;
		const idVec3 side = up.Cross( normal );
		trace_t left, right;
		const idVec3 rebound = from + normal * 36.0f;
		gameLocal.clip.TracePoint( left, from, rebound + side * 42.0f, rigid.GetClipMask(), this );
		gameLocal.clip.TracePoint( right, from, rebound - side * 42.0f, rigid.GetClipMask(), this );
		const idVec3 tangent = left.fraction >= right.fraction ? side : -side;
		roll = normal * 0.8f + tangent * 0.6f;
		launch += tangent * 78.0f;
	}
	spawnArgs.SetVector( "reprisal_fall_back", roll );
	spawnArgs.SetInt( "reprisal_fall_time", gameLocal.time );
	rigid.SetFriction( 0.65f, 0.68f, 0.82f );
	rigid.SetBouncyness( 0.03f );
	rigid.SetLinearVelocity( launch );
	const idVec3 hips = limbAxis * rigid.GetAxis();
	const float angle = idMath::ATan( hips * roll, hips * up );
	const float rate = idMath::ClampFloat( 2.4f, 6.0f, ( idMath::HALF_PI - angle ) / ( rocket ? 0.42f : 0.37f ) );
	TiltWaist( rigid, up, roll, rate, 6.0f );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Waist launch %d origin %s velocity %s\n", entityNumber, from.ToString(1), rigid.GetLinearVelocity().ToString(1) );
}

void idCorpsePiece::UpdateWaistFall( int age ) {
	const idVec3 up = -rigid.GetGravityNormal();
	const float vertical = ( limbAxis * rigid.GetAxis() ) * up;
	bool grounded = false;
	for ( int i = 0; i < rigid.GetNumContacts(); ++i ) {
		if ( rigid.GetContact(i).normal * up > 0.71f ) { grounded = true; break; }
	}
	const idVec3 velocity = rigid.GetLinearVelocity();
	const idVec3 spin = rigid.GetAngularVelocity();
	const bool flat = idMath::Fabs( vertical ) < 0.25f;
	const bool landed = grounded && flat && age > 230 && velocity.LengthSqr() < Square( 45.0f );
	const bool struck = velocity.LengthSqr() > Square( age < 550 ? 525.0f : 220.0f ) || spin.LengthSqr() > Square( 9.0f );
	if ( landed || age > 1450 || struck ) {
		if ( landed && !struck ) rigid.PutToRest();
		tipUntil = 0;
		spawnArgs.SetInt( "reprisal_limb_tip_until", 0 );
		spawnArgs.Delete( "reprisal_fall_back" );
		spawnArgs.Delete( "reprisal_fall_time" );
		spawnArgs.Delete( "reprisal_waist_volley" );
		BecomeInactive( TH_THINK );
		return;
	}

	// Do not cancel the launch on a toe contact. Once the hips come down,
	// dissipate the slide and pitch on the floor, never in mid-air.
	if ( age < 150 || ( !grounded && !floorImpact ) ) return;
	idVec3 lateral = velocity - up * ( velocity * up );
	if ( vertical > 0.28f && age < 980 ) {
		const idVec3 toward = spawnArgs.GetVector( "reprisal_fall_back" );
		TiltWaist( rigid, up, toward, Min( 3.4f, 1.9f + age * 0.0038f ) );
		// If the heels catch between the wall and the floor, let them slide
		// clear as the pelvis tips.
		if ( vertical > 0.45f && age > 250 && age < 720 && lateral.LengthSqr() < Square( 60.0f ) ) {
			lateral += toward * Max( 0.0f, 58.0f - lateral * toward );
		}
	} else if ( flat ) {
		rigid.SetAngularVelocity( spin * 0.36f );
	}
	rigid.SetLinearVelocity( lateral * ( flat ? 0.58f : 0.89f ) + up * Min( velocity * up, 4.0f ) );
}

void idCorpsePiece::Think() {
	if(gameLocal.isClient && spawnArgs.GetBool("coop_live_piece")){
		if(poseStamp>=0){
			float f=poseDuration?idMath::ClampFloat(0,1,float(gameLocal.time-poseStamp)/poseDuration):1.f;
			idQuat q;
			rigid.SetOrigin(poseFrom+(poseTo-poseFrom)*f);
			rigid.SetAxis(q.Slerp(poseRot,poseTarget,f).ToMat3());
			UpdateVisuals();
		}
		Present();
		return;
	}
	if ( spawnArgs.FindKey("reprisal_club_owner") ) {
		idEntityPtr<idPlayer> ref;
		ref.SetSpawnId(spawnArgs.GetInt("reprisal_club_owner"));
		idPlayer *owner=ref.GetEntity();
		const int start=spawnArgs.GetInt("reprisal_club_start"), t=gameLocal.time-start;
		const int hit=spawnArgs.GetInt("reprisal_club_hit");
		const renderView_t *v=owner ? owner->GetRenderView() : NULL;
		const int wrist=renderEntity.hModel->GetJointHandle("Rhand");
		const int shoulder=renderEntity.hModel->GetJointHandle("Ruparm");
		if ( v && wrist>=0 && shoulder>=0 && wrist<renderEntity.numJoints && shoulder<renderEntity.numJoints &&
		     t>=0 && t<hit+55 && owner->health>0 && owner->spawnArgs.GetInt("reprisal_glory_style")==idAI::GLORY_RIP ) {
			auto ramp=[&](int a,int b){ float u=idMath::ClampFloat(0,1,float(t-a)/(b-a)); return u*u*(3-2*u); };
			const float draw=ramp(392,574), sweep=ramp(603,hit), pass=ramp(hit,hit+95);
			const idVec3 end=owner->spawnArgs.GetVector("reprisal_stomp_point");
			const idVec3 a=frozenJoints[wrist].ToVec3();
			idVec3 oldLine=frozenJoints[shoulder].ToVec3()-a;
			const float span=oldLine.Normalize();
			const idVec3 grip=v->vieworg+idVec3(15-1.6f*draw+4*sweep,7+3.1f*draw-10*sweep-5*pass,-2+4*draw-3*sweep-2*pass)*v->viewaxis;
			idVec3 line=idVec3(.85f-.31f*draw,.04f+.34f*draw,.4f+.32f*draw)*v->viewaxis;
			idVec3 aim=end-grip-v->viewaxis[1]*(6*pass); aim.Normalize();
			line.Lerp(line,aim,sweep); line.Normalize();
			if ( span>1.f ) {
				const idMat3 axis=oldLine.ToMat3().Transpose()*line.ToMat3();
				const idVec3 pivot=grip+(end-grip-line*span)*(.88f*sweep);
				rigid.SetAxis(axis);
				rigid.SetOrigin(pivot-a*axis);
				UpdateVisuals();
				Present();
				return;
			}
		}
		spawnArgs.Delete("reprisal_club_owner");
		rigid.SetContents(CONTENTS_CORPSE);
		const idVec3 fling=v ? v->viewaxis[0]*59-v->viewaxis[1]*136 : idVec3(0,0,-12);
		idVec3 outward=fling; outward.Normalize();
		ClearLimbOverlap(outward);
		rigid.SetLinearVelocity(fling);
		rigid.SetAngularVelocity(idVec3(4,-3,6));
	}
	// A touching ragdoll can wake a resting rigid body every tick without
	// actually hitting it. Ignore that notification but let a real impulse
	// knock the limb off the wall before its timed release.
	if ( spawnArgs.FindKey("reprisal_wall_hold") ) {
		if ( rigid.GetLinearVelocity().LengthSqr()<Square(26.f) && rigid.GetAngularVelocity().LengthSqr()<Square(3.f) ) {
			rigid.PutToRest();
			BecomeInactive(TH_THINK);
			Present();
			return;
		}
		spawnArgs.Delete("reprisal_wall_hold");
	}
	floorImpact = false;
	RunPhysics();
	if ( spawnArgs.FindKey("reprisal_wall_hold") ) {
		BecomeInactive(TH_THINK);
		Present();
		return;
	}
	// Up to four short emissions while the actual limb is still flying.
	// No extra physics object or timer is kept once the limb has landed.
	if ( spawnArgs.FindKey("rp_air_tail") ) {
		const int stop=spawnArgs.GetInt("rp_air_tail"), now=gameLocal.time;
		if ( now>=stop || floorImpact || rigid.HasGroundContacts() || rigid.IsAtRest() ||
		     !spawnArgs.FindKey("reprisal_piece_wet_until") || spawnArgs.GetInt("reprisal_burn_grade") ||
		     g_performanceMode.GetBool() || !g_bloodEffects.GetBool() || !g_goreExtras.GetBool() ) {
			spawnArgs.Delete("rp_air_tail");
		} else if ( now>=spawnArgs.GetInt("rp_air_mark") ) {
			const int load=GorePressure();
			spawnArgs.SetInt("rp_air_mark",now+(load?158:103));
			idPlayer *p=gameLocal.GetLocalPlayer();
			const idVec3 at=rigid.GetAbsBounds().GetCenter();
			idVec3 back=-rigid.GetLinearVelocity();
			if ( load<2 && p && (p->GetEyePosition()-at).LengthSqr()<Square(465.f) && back.Normalize()>113.f ) {
				corpseGore::EmitDrops("reprisal_stump_drip",at,back+rigid.GetGravityNormal()*.75f,entityNumber^stop);
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Air trail %s\n",GetName());
			}
		}
	}
	corpseGore::SmolderScrap(*this);
	if ( (thinkFlags & TH_THINK) && spawnArgs.FindKey("reprisal_fall_time") ) {
		UpdateWaistFall(gameLocal.time-spawnArgs.GetInt("reprisal_fall_time"));
		Present();
		return;
	}
	if ( thinkFlags & TH_THINK ) {
		const idVec3 up = -rigid.GetGravityNormal();
		if ( gameLocal.time >= tipUntil || idMath::Fabs((limbAxis*rigid.GetAxis())*up) < .24f ) {
			BecomeInactive(TH_THINK);
		} else if ( rigid.IsAtRest() || rigid.HasGroundContacts() ) {
			TipLimb(up,3.8f);
		}
	}
	if ( gameLocal.time < tipUntil && rigid.HasGroundContacts() ) {
		const idVec3 &down = rigid.GetGravityNormal();
		for ( int i = 0; i < rigid.GetNumContacts(); ++i ) {
			const idVec3 &normal = rigid.GetContact(i).normal;
			if ( normal * down < -0.65f ) { TipLimb( normal, 2.4f ); break; }
		}
	}
	Present();
}

// Faces, teeth, visors and neck seams can overlap and have inconsistent
// winding. For these shells integrate occupied intervals on a small grid.
static float SectionVolume( const idRenderModel &mesh, const idBounds &bounds, int axis ) {
	const int grid = 14, u = (axis + 1) % 3, v = (axis + 2) % 3;
	const float du = (bounds[1][u] - bounds[0][u]) / grid, dv = (bounds[1][v] - bounds[0][v]) / grid;
	if ( du < 0.001f || dv < 0.001f ) return 0.0f;
	struct ScanLine { float depth[24]; int n; };
	ScanLine lines[grid][grid] = {};
	for ( int i = 0; i < mesh.NumBaseSurfaces(); ++i ) {
		const modelSurface_t &s = *mesh.Surface( i );
		if ( !s.geometry || !s.shader || !s.shader->IsDrawn() ) continue;
		const srfTriangles_t &t = *s.geometry;
		for ( int j = 0; j + 2 < t.numIndexes; j += 3 ) {
			const idVec3 a = t.verts[t.indexes[j]].xyz;
			const idVec3 ab = t.verts[t.indexes[j + 1]].xyz - a, ac = t.verts[t.indexes[j + 2]].xyz - a;
			const float det = ab[u] * ac[v] - ab[v] * ac[u];
			if ( idMath::Fabs( det ) < 0.00001f ) continue;
			const float x = (a[u] - bounds[0][u]) / du, y = (a[v] - bounds[0][v]) / dv;
			const int x0 = Max( 0, int(x + Min(0.0f, Min(ab[u], ac[u])) / du) );
			const int x1 = Min( grid - 1, int(x + Max(0.0f, Max(ab[u], ac[u])) / du) );
			const int y0 = Max( 0, int(y + Min(0.0f, Min(ab[v], ac[v])) / dv) );
			const int y1 = Min( grid - 1, int(y + Max(0.0f, Max(ab[v], ac[v])) / dv) );
			for ( int iy = y0; iy <= y1; ++iy ) {
				const float qv = (iy + 0.43f - y) * dv;
				for ( int ix = x0; ix <= x1; ++ix ) {
					const float qu = (ix + 0.53f - x) * du;
					const float b = (qu * ac[v] - qv * ac[u]) / det, c = (ab[u] * qv - ab[v] * qu) / det;
					if ( b < 0 || c < 0 || b + c > 1 ) continue;
					const float d = a[axis] + b * ab[axis] + c * ac[axis];
					ScanLine &line = lines[iy][ix];
					int k = 0;
					while ( k < line.n && line.depth[k] < d - 0.002f ) ++k;
					if ( (k < line.n && line.depth[k] <= d + 0.002f) || line.n == 24 ) continue;
					for ( int h = line.n; h > k; --h ) line.depth[h] = line.depth[h - 1];
					line.depth[k] = d;
					++line.n;
				}
			}
		}
	}
	float thickness = 0.0f;
	for ( int y = 0; y < grid; ++y ) for ( int x = 0; x < grid; ++x ) {
		const ScanLine &line = lines[y][x];
		for ( int i = 1; i < line.n; i += 2 ) thickness += line.depth[i] - line.depth[i - 1];
	}
	return thickness * du * dv;
}

static float MedianSectionVolume( const idRenderModel &mesh, const idBounds &bounds ) {
	const float x = SectionVolume( mesh, bounds, 0 ), y = SectionVolume( mesh, bounds, 1 );
	const float z = SectionVolume( mesh, bounds, 2 );
	return Max( Min(x, y), Min(Max(x, y), z) );
}

// Signed tetrahedra measure the volume of the posed skin, in cubic map units.
// Reprisal cut caps have opposite-wound copies for lighting. Count half their
// unsigned contribution and use a local reference point for stability.
static float TissueVolumeOf( const idRenderModel &snapshot, const idBounds &bounds, bool head ) {
	if ( bounds.IsCleared() ) return 0.0f;
	if ( head ) return MedianSectionVolume( snapshot, bounds );
	const idVec3 center = bounds.GetCenter();
	double skin = 0.0, caps = 0.0;
	for ( int i = 0; i < snapshot.NumBaseSurfaces(); ++i ) {
		const modelSurface_t &surface = *snapshot.Surface( i );
		if ( !surface.geometry || !surface.shader || !surface.shader->IsDrawn() ||
		     surface.shader->Coverage() == MC_TRANSLUCENT ) continue;
		const srfTriangles_t &tri = *surface.geometry;
		const bool cap = !idStr::Icmp( surface.shader->GetName(), "models/remake/gore/cut_blood" );
		for ( int j = 0; j + 2 < tri.numIndexes; j += 3 ) {
			const idVec3 a = tri.verts[tri.indexes[j]].xyz - center;
			const idVec3 b = tri.verts[tri.indexes[j + 1]].xyz - center;
			const idVec3 c = tri.verts[tri.indexes[j + 2]].xyz - center;
			const float sixVolume = a * b.Cross( c );
			if ( cap ) caps += idMath::Fabs( sixVolume ) * 0.5;
			else skin += sixVolume;
		}
	}
	const float box = bounds.GetVolume();
	const float volume = ( fabs( skin ) + caps ) / 6.0;
	if ( volume < 0.035f * box ) return MedianSectionVolume( snapshot, bounds );
	return Min( volume, box * 0.78f );
}

static float PosedVolume( idAnimatedEntity &source, idRenderModel *mesh, int mask, bool head = false, idVec3 *center = NULL ) {
	if ( !mesh || mesh->IsDefaultModel() ) return 0.0f;
	idAnimator *anim = source.GetAnimator();
	renderEntity_t pose = *source.GetRenderEntity();
	anim->CreateFrame( gameLocal.time, false );
	anim->GetJoints( &pose.numJoints, &pose.joints );
	if ( !pose.joints || mesh->NumJoints() != pose.numJoints ) return 0.0f;
	pose.hModel = mesh;
	pose.blood = NULL; // Decal triangles carry no tissue.
	pose.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] = mask;
	idScopedPelletTrace volumeProbe( &pose );
	idRenderModel *snapshot = mesh->InstantiateDynamicModel( &pose, NULL, NULL );
	if ( !snapshot ) return 0.0f;
	const idBounds bounds = TissueBounds( *snapshot );
	if ( center && !bounds.IsCleared() ) *center = pose.origin + bounds.GetCenter() * pose.axis;
	const float volume = TissueVolumeOf( *snapshot, bounds, head );
	delete snapshot;
	return volume;
}

static float PartVolume( idAFEntity_Base &body, const idDict &profile, idRenderModel *mesh, int bit,
                         idVec3 *center = NULL, int missingChildren = 0 ) {
	if ( bit == HEAD && body.CorpseHead() ) {
		idAFAttachment *head = body.CorpseHead();
		if ( head->IsHidden() || !idStr::Icmp( body.spawnArgs.GetString( "def_head" ), "head_stump" ) ) return 0.0f;
		idRenderModel *hm = head->GetAnimator()->ModelHandle();
		const idDict *headProfile = hm ? gameLocal.FindEntityDefDict( va( "remake_gore/%s", hm->Name() ), false ) : NULL;
		if ( headProfile ) hm = renderModelManager->CheckModel( headProfile->GetString( "mesh" ) );
		return PosedVolume( *head, hm, 0, true, center );
	}
	if ( bit == HEAD && !profile.GetBool( "integratedHead" ) ) return 0.0f;
	return PosedVolume( body, mesh, -(bit | missingChildren), bit == HEAD || bit == SECOND_HEAD, center );
}

enum fragmentRegion_t { SHARED_TISSUE, HEAD_TISSUE, ARM_TISSUE, LEG_TISSUE };

static fragmentRegion_t FragmentRegion( int bit, const char *root ) {
	if ( bit == 0 || bit == HEAD || bit == SECOND_HEAD ) return HEAD_TISSUE;
	if ( strstr( root, "shldr" ) || strstr( root, "arm" ) || strstr( root, "elbow" ) ) return ARM_TISSUE;
	if ( strstr( root, "upleg" ) || strstr( root, "loleg" ) ) return LEG_TISSUE;
	return SHARED_TISSUE;
}

struct fragmentChoice_t {
	SpentCasings::fleshModel_t model;
	fragmentRegion_t region;
};

// Shuffle without replacement. Give one characteristic silhouette the first
// share in each size class so small limbs still read differently from a torso.
template<int N>
static int ShuffleFragmentShapes( const fragmentChoice_t (&choices)[N], fragmentRegion_t region,
		bool crumbs, idRandom &random, fragmentChoice_t *deck ) {
	int count = 0;
	for ( int i = 0; i < N; ++i ) {
		const fragmentChoice_t &choice = choices[i];
		if ( choice.region != SHARED_TISSUE && choice.region != region ) continue;
		if ( crumbs && choice.model < SpentCasings::FLESH_SHRED ) continue;
		deck[count++] = choice;
	}
	for ( int i = count - 1; i > 0; --i ) {
		const int other = random.RandomInt( i + 1 );
		std::swap( deck[i], deck[other] );
	}
	if ( region != SHARED_TISSUE ) {
		for ( int i = 0; i < count; ++i ) {
			if ( deck[i].region == region ) {
				std::swap( deck[0], deck[i] );
				break;
			}
		}
	}
	return count;
}

// Allocate a whole burst before applying the shared flying-debris cap. A busy
// room drops the excess pieces rather than enlarging the survivors to compensate.
enum fragmentHeat_t { UNBURNT_FRAGMENT, CHARRED_FRAGMENT, PLASMA_CANNON_FRAGMENT, PHASE_FRAGMENT };

static fragmentHeat_t FragmentHeat( const char *damageName ) {
	if ( !corpseGore::IsThermalBreakDamage( damageName ) ) return UNBURNT_FRAGMENT;
	return !idStr::Icmp( damageName, "damage_reprisal_gauss" ) ? PLASMA_CANNON_FRAGMENT : CHARRED_FRAGMENT;
}

// Bind these details to the actual mesh rather than the NPC's display name.
// Each entry replaces a normal piece, sharing its volume and flight slot.
static int DistinctFragments( const char *rig, int lost, fragmentRegion_t region, idRandom &rng,
                              SpentCasings::fleshModel_t (&pieces)[3] ) {
	using namespace SpentCasings;
	const bool chest=region==SHARED_TISSUE;
	const bool arm=region==ARM_TISSUE;
	const bool wrist=arm || (chest && (!(lost&(2|(1<<16))) || !(lost&(4|(1<<17)))));
	const bool brow=region==HEAD_TISSUE || (chest && !(lost&HEAD));
	int n=0;
	if ( strstr(rig,"/imp/") ) {
		if ( chest || arm ) pieces[n++]=REM_IMP_RIDGE;
		if ( wrist ) pieces[n++]=REM_IMP_CLUTCHES;
		if ( brow ) pieces[n++]=REM_IMP_BROW;
	} else if ( strstr(rig,"/zsec_") ) {
		if ( chest || arm ) pieces[n++]=REM_SECURITY_PAULDRONS;
		if ( wrist ) pieces[n++]=REM_SECURITY_BRACE;
		if ( chest ) pieces[n++]=REM_SECURITY_WEBBING;
	} else if ( strstr(rig,"/zct/") || strstr(rig,"/zcc/") ) {
		if ( chest || arm ) {
			pieces[n++]=REM_COMMANDO_SPURS;
			pieces[n++]=REM_COMMANDO_BAND;
		}
		if ( wrist && strstr(rig,"/zct/") ) pieces[n++]=REM_COMMANDO_LASH;
	} else if ( strstr(rig,"/zmaint/") ) {
		if ( wrist ) pieces[n++]=REM_WORK_CUFF;
		if ( chest ) { pieces[n++]=REM_WORK_BADGE; pieces[n++]=REM_WORK_SEAM; }
	} else if ( strstr(rig,"/labcoat") ) {
		if ( wrist ) pieces[n++]=REM_LAB_CUFF;
		if ( chest ) { pieces[n++]=REM_LAB_BADGE; pieces[n++]=REM_LAB_SEAM; }
	} else if ( chest && strstr(rig,"/suitzombie") ) pieces[n++]=REM_CIVIL_COLLAR;
	else if ( chest && strstr(rig,"/jumpsuitzombie") ) pieces[n++]=REM_JUMPSUIT_POCKET;
	else if ( chest && strstr(rig,"/zfat/") ) pieces[n++]=REM_HEAVY_FOLD;
	for ( int i=n-1; i>0; --i ) std::swap(pieces[i],pieces[rng.RandomInt(i+1)]);
	// Leave room for the original soft tissue, even on a heavily armored rig.
	if ( chest ) {
		n=Min(n,2);
		const fleshModel_t tissue[]={REM_CHEST_ARC,REM_TORN_LOOP,REM_MUSCLE_ROSETTE};
		const int first=rng.RandomInt(3);
		pieces[n++]=tissue[first];
		if ( n<3 ) pieces[n++]=tissue[(first+1+rng.RandomInt(2))%3];
	}
	return n;
}

static int ThrowFragments( const idVec3 &point, const idVec3 &dir, const idVec3 &inherited, float solidVolume,
                            int limit, fragmentRegion_t region, bool crumbs, int seed, fragmentHeat_t heat = UNBURNT_FRAGMENT, bool transient = false, int pelletVolley = -1,
                            const char *sourceRig = NULL, int missing = 0, bool mandible = false, bool organs = false ) {
	if ( CoopScenery::Fragments( point, dir, inherited, solidVolume, limit, region, crumbs, seed, heat, transient, sourceRig, missing, mandible, organs ) ) return limit;
	// A phase rupture retains its original blood trails on the first flight.
	const bool charred = heat != UNBURNT_FRAGMENT && heat != PHASE_FRAGMENT;
	if ( solidVolume < 0.25f ) return 0;
	const float density = crumbs ? solidVolume / 1.8f : limit * idMath::Sqrt( solidVolume / 1850.0f );
	const int planned = organs ? 3 : idMath::ClampInt( crumbs ? 1 : 3, limit, int( density + 0.5f ) );
	// Shared across the entire fight, including fragments restored in mid-flight.
	// The cheaper particle plumes still play when a chain explosion fills this budget.
	const int slots = Min( planned, SpentCasings::AvailableFleshSlots() );
	const int count = gameLocal.world ? gameLocal.world->TakeFragmentSlots(slots) : slots;
	if ( count <= 0 ) return 0;
	int spawned = 0;
	idRandom random( seed ^ gameLocal.time );
	float weights[24], totalWeight = 0.0f;
	assert( planned <= 24 );
	// Higher impact energy breaks up the two large lobes. Normalise
	// the weights before the existing shared pool culls excess pieces.
	const float energy=idMath::ClampFloat(0,1,(inherited.LengthSqr()/Square(200.f))+(limit-6)*.039f);
	for ( int i = 0; i < planned; ++i ) {
		const float tier = i < 2 ? 3.36f-energy*1.82f : ( i < (planned + 1) / 2 ? 1.2f : 0.31f+energy*.48f );
		weights[i] = tier * (0.72f + 0.55f * random.RandomFloat());
		totalWeight += weights[i];
	}
	using namespace SpentCasings;
	static const fragmentChoice_t compact[] = {
		{ HEAD_CHIP, HEAD_TISSUE }, { ARM_CHIP, ARM_TISSUE }, { SMALL_CHIP, SHARED_TISSUE }, { LEG_CHIP, LEG_TISSUE },
		{ FLESH_LOBE, SHARED_TISSUE }, { FLESH_CHIP, SHARED_TISSUE }, { FLESH_WEDGE, SHARED_TISSUE },
		{ FLESH_KNOT, SHARED_TISSUE }, { FLESH_CARTILAGE_NUB, SHARED_TISSUE },
		{ FLESH_BICEP_BUNDLE, ARM_TISSUE }, { FLESH_WRIST_CUFF, ARM_TISSUE },
		{ FLESH_CALF_BELLY, LEG_TISSUE }, { FLESH_PATELLA, LEG_TISSUE },
		{ FLESH_ELBOW_HOOK, ARM_TISSUE }, { FLESH_PALM_FAN, ARM_TISSUE },
		{ FLESH_HEEL_BLOCK, LEG_TISSUE }, { FLESH_FEMUR_HEAD, LEG_TISSUE },
		{ FLESH_SKULL_PLATE, HEAD_TISSUE }, { FLESH_CHEEK_PAD, HEAD_TISSUE }
	};
	static const fragmentChoice_t slender[] = {
		{ FLESH_SHRED, SHARED_TISSUE }, { FLESH_SLIVER, SHARED_TISSUE }, { FLESH_FIBER, SHARED_TISSUE },
		{ FLESH_FLAKE, SHARED_TISSUE }, { FLESH_SPLIT, SHARED_TISSUE }, { FLESH_FASCIA_RIBBON, SHARED_TISSUE },
		{ FLESH_ULNA_SPLINT, ARM_TISSUE }, { FLESH_FOREARM_TENDON, ARM_TISSUE },
		{ FLESH_TIBIA_SPIKE, LEG_TISSUE }, { FLESH_HAMSTRING_STRIP, LEG_TISSUE },
		{ FLESH_RADIUS_FLAKE, ARM_TISSUE }, { FLESH_TRICEPS_TAIL, ARM_TISSUE },
		{ FLESH_FIBULA_NEEDLE, LEG_TISSUE }, { FLESH_QUAD_LEAF, LEG_TISSUE },
		{ FLESH_JAW_ARC, HEAD_TISSUE }, { FLESH_TEMPLE_SHARD, HEAD_TISSUE }
	};
	fragmentChoice_t shapes[FLESH_MODEL_COUNT];
	const int compactCount = ShuffleFragmentShapes( compact, region, crumbs, random, shapes );
	const int slenderCount = ShuffleFragmentShapes( slender, region, crumbs, random, shapes + compactCount );
	const int prominent = Min( compactCount, Max( 2, (planned + 1) / 2 ) );
	idVec3 right, across;
	dir.NormalVectors( right, across );
	const float phase = random.RandomFloat() * idMath::TWO_PI;
	idVec3 up = -gameLocal.GetGravity();
	up.Normalize();
	idVec3 lateral = dir.Cross( up );
	if ( heat == PLASMA_CANNON_FRAGMENT && lateral.Normalize() < 0.05f ) lateral = right;
	idDict args;
	SpentCasings::SetFleshFlightArgs( args );
	if ( gameLocal.isClient ) args.SetBool( "clientside", true );
	if ( pelletVolley >= 0 ) args.SetInt("reprisal_fragment_volley",pelletVolley);
	if ( heat != UNBURNT_FRAGMENT ) args.Set( "shader", SpentCasings::charredMaterial );
	const bool shatteredLimb = !crumbs && region != HEAD_TISSUE;
	fleshModel_t details[3];
	idRandom detailRng(seed ^ (gameLocal.time>>2) ^ 0x37a9);
	const int unique=sourceRig && heat==UNBURNT_FRAGMENT && !crumbs ?
		DistinctFragments(sourceRig,missing,region,detailRng,details) : 0;
	for ( int i = 0; i < count; ++i ) {
		// Exhaust unused shapes before repeating one, even for the double barrel.
		const int draw = i % ( compactCount + slenderCount );
		int slot = draw;
		if ( draw >= prominent ) {
			slot = draw < prominent + slenderCount ? compactCount + draw - prominent : draw - slenderCount;
		}
		// Distribute signature pieces between the large and medium shares.
		const int detail=i<=4 && !(i&1) ? i/2 : -1;
		fleshModel_t kind = mandible && !i ? FLESH_JAW_ARC : shapes[slot].model;
		const bool specific=detail>=0 && detail<unique && SpentCasings::FleshVolume(details[detail])>0;
		if ( specific ) {
			kind=details[detail];
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Remnant %s on %s\n",SpentCasings::FleshModel(kind),sourceRig);
		}
		if ( organs ) kind=i==0 ? REM_TORN_LOOP : i==1 ? FLESH_LOBE : REM_MUSCLE_ROSETTE;
		const float reference = SpentCasings::FleshVolume( kind );
		if ( reference <= 0.0f ) continue;
		const float share = mandible && !i ? Max(14.f,solidVolume*weights[i]/totalWeight) : solidVolume * weights[i] / totalWeight;
		const float scale = idMath::Pow( share / reference, 1.0f / 3.0f );
		args.Set( "model", SpentCasings::FleshModel( kind ) );
		if ( (!crumbs || (mandible && !i)) && g_goreExtras.GetBool() ) {
			const bool bone=kind==FLESH_ULNA_SPLINT || kind==FLESH_FEMUR_HEAD || kind==FLESH_PATELLA ||
				kind==FLESH_SKULL_PLATE || kind==FLESH_TIBIA_SPIKE || kind==FLESH_RADIUS_FLAKE ||
				kind==FLESH_JAW_ARC || kind==FLESH_FIBULA_NEEDLE || kind==REM_CHEST_ARC ||
				kind==REM_IMP_CLUTCHES || kind==REM_COMMANDO_SPURS;
			const bool metal=kind==REM_SECURITY_PAULDRONS || kind==REM_SECURITY_BRACE || kind==REM_COMMANDO_BAND;
			args.SetInt("reprisal_debris_audio",metal ? idWorldspawn::ARMOR_CONTACT :
				bone ? idWorldspawn::BONE_CONTACT : idWorldspawn::SOFT_CONTACT);
		}
		args.SetFloat( "reprisal_fragment_scale", scale );
		args.SetFloat( "mass", idMath::ClampFloat( 0.04f, 4.0f, share * 0.006f ) );
		args.SetBool( "reprisal_fragment_wet", !charred && i % (shatteredLimb ? 2 : 3) == 0 );
		// The larger pieces carry more blood; fine chips leave scattered drops.
		args.SetBool( "reprisal_fragment_pool", (charred || crumbs) ? i % 3 == 0 : i % 3 != 2 );
		// Spread floor traces and mesh batching across frames after a group kill.
		if ( charred && !transient ) args.SetFloat( "fuse", 1.0f + 0.028f * ((seed * 7 + i * 5) & 15) );
		args.Set( "smoke_fly", !charred && ( i % 4 ) == 0 ? "reprisal_chunk_trail" : "" );
		float sn, cs;
		idMath::SinCos( phase + idMath::TWO_PI * ( i + 0.18f * random.CRandomFloat() ) / count, sn, cs );
		const idVec3 radial = right * cs + across * sn;
		idVec3 velocity;
		if ( heat == PLASMA_CANNON_FRAGMENT ) {
			// Alternate the lateral kick so even a small burst opens on both sides of the shot.
			const float side = ((i + seed) & 1) ? 1.0f : -1.0f;
			velocity = inherited + side * lateral * (280.0f + 120.0f * random.RandomFloat()) +
				dir * (40.0f + 45.0f * random.RandomFloat()) + up * (95.0f + 65.0f * random.RandomFloat());
		} else {
			velocity = inherited + dir * (55.0f + 148.0f * random.RandomFloat()) +
				radial * (45.0f + 134.0f * random.RandomFloat()) + up * (52.0f + 80.0f * random.RandomFloat());
		}
		// Let two heavier parts tumble to either side of the body. The
		// remaining pieces still take the full flight and explosion impulse.
		const bool nearBody=!organs && specific && detail<2 && region==SHARED_TISSUE;
		idMat3 orientation=radial.ToMat3();
		if ( nearBody ) {
			idVec3 flank=dir.Cross(up);
			if ( flank.Normalize()<.05f ) flank=up.ToMat3()[1];
			const float side=detail ? -1.0f : 1.0f;
			velocity=flank*(side*(44+detailRng.RandomFloat()*26))+
			         dir*(25.0f+detailRng.RandomFloat()*44.0f)+up*(38+detailRng.RandomFloat()*28);
			orientation=idAngles(detailRng.CRandomFloat()*19,detailRng.RandomFloat()*360,
			                     detailRng.CRandomFloat()*18).ToMat3();
			args.SetInt("reprisal_remnant_time",gameLocal.time);
		} else if ( organs ) {
			// Heavy soft tissue folds out of the opening instead of flying
			// at the velocity of pellet fragments. Reuse normal debris sleep.
			velocity=inherited+dir*(20.f+9.f*i)+radial*14.f-up*(15.f+9.f*i);
			args.SetInt("reprisal_remnant_time",gameLocal.time);
			args.SetBool("reprisal_fragment_wet",true);
		} else if ( unique && (i==1 || i==3) ) args.Delete("reprisal_remnant_time");
		idDebris *fragment = static_cast<idDebris *>( gameLocal.SpawnEntityType( idDebris::Type, &args, gameLocal.isClient ) );
		if ( !fragment ) break;
		if ( gameLocal.isClient ) fragment->fl.coopNetworkSync = false;
		fragment->Create( NULL, point, orientation );
		fragment->Launch();
		if ( transient && gameLocal.isClient ) fragment->CS_PostEventMS( &EV_Remove, 900 );
		else if ( transient ) fragment->PostEventMS( &EV_Remove, 900 );
		if ( mandible && !i ) velocity = dir*85.f + radial*49.f + up*52.f;
		fragment->GetPhysics()->SetLinearVelocity( velocity );
		const float tumble=5.0f+9.0f*random.RandomFloat();
		fragment->GetPhysics()->SetAngularVelocity(nearBody ? (up*(detail ? -tumble : tumble)+radial*1.6f) : radial*tumble);
		if ( charred && i == 0 && gameLocal.world ) gameLocal.world->StartCharredRemains( *fragment, false );
		++spawned;
	}
	return spawned;
}

namespace corpseGore {
void ReplayFragments( const idVec3 &point, const idVec3 &dir, const idVec3 &inherited, float volume, int limit, int region,
                      bool crumbs, int seed, int heat, bool transient, const char *rig, int missing, bool mandible, bool organs ) {
	ThrowFragments( point, dir, inherited, volume, limit, static_cast<fragmentRegion_t>( region ), crumbs, seed,
	                static_cast<fragmentHeat_t>( heat ), transient, -1, rig, missing, mandible, organs );
}
}

float idCorpsePiece::TissueVolume() {
	float volume;
	if ( spawnArgs.GetFloat( "reprisal_piece_volume", "0", volume ) ) return volume;
	// Loose limbs saved by earlier releases still have their full frozen pose.
	renderEntity_t pose = renderEntity;
	pose.blood = NULL;
	idRenderModel *snapshot = pose.hModel ? pose.hModel->InstantiateDynamicModel( &pose, NULL, NULL ) : NULL;
	const int part = -int( pose.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] );
	volume = 0.0f;
	if ( snapshot ) {
		const idBounds bounds = TissueBounds( *snapshot );
		if ( !bounds.IsCleared() ) {
			spawnArgs.SetVector( "reprisal_piece_center", bounds.GetCenter() );
			volume = TissueVolumeOf( *snapshot, bounds, part == 0 || part == HEAD || part == SECOND_HEAD );
		}
	}
	delete snapshot;
	spawnArgs.SetFloat( "reprisal_piece_volume", volume );
	return volume;
}

void idCorpsePiece::Shatter( const idVec3 &point, const idVec3 &dir, const char *damageName ) {
	if ( spawnArgs.GetBool("reprisal_pinky_loose") ) { pinkyLegs::BreakLoose(*this,point,dir); return; }
	if ( IsHidden() || !spawnArgs.GetBool( "remakeCorpse" ) || !spawnArgs.GetBool( "bleed", "1" ) ) return;
	idVec3 carried = rigid.GetLinearVelocity();
	carried.Truncate( 85.0f );
	const int mask = -static_cast<int>( renderEntity.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] );
	fragmentRegion_t region = HEAD_TISSUE;
	if ( mask != 0 && mask != HEAD && mask != SECOND_HEAD ) {
		// Resolve the frozen mesh through its original rig, including loose
		// limbs from saves created before the anatomical palettes existed.
		idStr rig = renderEntity.hModel->Name();
		rig.Replace( "models/remake/gore/", "models/md5/" );
		const idDict *profile = gameLocal.FindEntityDefDict( va( "remake_gore/%s", rig.c_str() ), false );
		const int proximal = mask & (2 * LAST_PART - 1);
		region = FragmentRegion( mask, profile ? profile->GetString( va( "root%d", proximal ? proximal : mask ) ) : "" );
	}
	const float volume = TissueVolume();
	const idVec3 center = rigid.GetOrigin() + spawnArgs.GetVector( "reprisal_piece_center" ) * rigid.GetAxis();
	if ( gameLocal.world ) gameLocal.world->QueueGoreCue(center,
		region == HEAD_TISSUE ? idWorldspawn::GORE_CRUSH : idWorldspawn::GORE_SHATTER);
	Hide();
	rigid.SetContents( 0 );
	rigid.UnlinkClip();
	rigid.PutToRest();
	PostEventMS( &EV_Remove, 0 );
	const bool stomp = !idStr::Icmp(damageName,"damage_reprisal_stomp");
	const bool heavy=stomp || !idStr::Icmp(damageName,"damage_shotgun_double") ||
		idStr::FindText(damageName,"rocket",false)>=0 || idStr::FindText(damageName,"grenade",false)>=0;
	const idDict *impact=heavy?NULL:gameLocal.FindEntityDefDict(damageName,false);
	const float energy=heavy?1.f:idMath::ClampFloat(0,1,(impact?impact->GetFloat("damage","15"):15.f)*.014f+
		carried.LengthFast()*.003f);
	const int count=idMath::ClampInt(8,24,8+int(16*energy));
	const fragmentHeat_t heat = FragmentHeat( damageName );
	// Counter downward finishers with a rebound. A rising hook carries
	// fragments across the face, so keep the launch velocity along the swing.
	const idVec3 drift = carried * 0.55f - dir * (stomp && dir.z < 0.f ? 124.0f : 0.f);
	const int pieces = ThrowFragments( center, dir, drift, volume * 0.90f, heat == UNBURNT_FRAGMENT ? count : 5, region, false, entityNumber, heat, false, -1,
	                region==SHARED_TISSUE ? NULL : renderEntity.hModel->Name() );
	if ( heat==UNBURNT_FRAGMENT && gameLocal.world ) gameLocal.world->Mist(center,dir,int(energy*80));
	if ( stomp && g_debugDamage.GetBool() ) gameLocal.Printf("Stomp fragments %d\n", pieces);
	if ( heat != UNBURNT_FRAGMENT ) return;
	const idVec3 burst = point.Compare( rigid.GetOrigin(), 0.01f ) ? center : point;
	corpseGore::EmitDrops( "reprisal_flesh_burst", burst, dir, entityNumber );
	corpseGore::EmitDrops( "reprisal_blood_ribbon", burst, dir, entityNumber ^ 977 );
	if ( gameLocal.world ) {
		gameLocal.world->SprayBlood( this, center, dir, idWorldspawn::SEVER_SPRAY );
		if ( region != HEAD_TISSUE && volume > 0.0f ) {
			const idVec3 gravity = rigid.GetGravityNormal();
			const float radius = idMath::ClampFloat( 12.0f, 30.0f, 1.8f * idMath::Pow( volume, 1.0f / 3.0f ) );
			gameLocal.world->PoolBlood( center - gravity * 3.0f, gravity, radius, entityNumber ^ gameLocal.time, 112.0f );
		}
	}
}

bool idCorpsePiece::Collide( const trace_t &collision, const idVec3 &velocity ) {
	// A fast heel strike may bounce before EvaluateContacts builds the resting list.
	if ( collision.c.normal * rigid.GetGravityNormal() < -0.71f ) floorImpact = true;
	if ( !gameLocal.world || - (velocity * collision.c.normal) < 42.0f ||
	     gameLocal.time >= spawnArgs.GetInt( "reprisal_piece_wet_until" ) ) return false;
	// Only catch fresh blast limbs, on verified solid, stationary world faces.
	// Use the original rigid body's rest state. Shots can dislodge it and the
	// release event survives saves without changing gravity or collision masks.
	const idVec3 &normal = collision.c.normal;
	const bool cling = gameLocal.time < spawnArgs.GetInt("reprisal_blast_contact") &&
		collision.c.entityNum == ENTITYNUM_WORLD && collision.c.material && collision.c.material->IsDrawn() &&
		(collision.c.material->GetContentFlags() & CONTENTS_SOLID) && idMath::Fabs(normal*rigid.GetGravityNormal()) < .24f &&
		-(velocity*normal) > 61.f && !rigid.HasGroundContacts() && g_goreExtras.GetBool() &&
		!spawnArgs.FindKey("reprisal_dragon_loose") && !spawnArgs.GetInt("reprisal_burn_grade");
	if ( gameLocal.world->StainPieceImpact( collision.c, velocity, rigid.GetGravityNormal(), entityNumber ) ||
	     (cling && !g_decals.GetBool() && g_bloodEffects.GetBool()) ) {
		if ( cling ) {
			spawnArgs.Delete("reprisal_blast_contact");
			spawnArgs.Delete("reprisal_piece_wet_until");
			spawnArgs.SetBool("reprisal_wall_hold",true);
			idVec3 push = normal;
			PostEventMS(&EV_ShedPiece,660+(entityNumber*173+gameLocal.time)%780,push);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Blast limb caught %s\n",GetName());
			return true;
		}
		spawnArgs.Delete( "reprisal_piece_wet_until" );
	}
	return false;
}

void idCorpsePiece::Event_ShedPiece( idVec3 &normal ) {
	if ( !spawnArgs.FindKey("reprisal_wall_hold") ) return;
	spawnArgs.Delete("reprisal_wall_hold");
	if ( IsHidden() || GetBindMaster() || spawnArgs.FindKey("reprisal_club_owner") ||
	     rigid.GetLinearVelocity().LengthSqr()>=Square(26.f) ) return;
	const idVec3 &down = rigid.GetGravityNormal();
	rigid.SetLinearVelocity(normal*28.f+down*33.f);
	rigid.SetAngularVelocity(down.Cross(normal)*3.1f);
	if ( gameLocal.world && g_bloodEffects.GetBool() && g_goreExtras.GetBool() )
		gameLocal.world->DropBlood(rigid.GetOrigin(),down*63.f,down,entityNumber);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Blast limb released %s\n",GetName());
}

void idCorpsePiece::Event_PiecePool( int attempt ) {
	if ( spawnArgs.GetBool("reprisal_pinky_loose") ) return;
	if ( IsHidden() || !g_bloodEffects.GetBool() || !g_decals.GetBool() || !gameLocal.world ) return;
	// The zero offset also supports pending events in saves from before cut anchors.
	const idVec3 cut = rigid.GetOrigin() + spawnArgs.GetVector("reprisal_piece_outlet") * rigid.GetAxis();
	const bool waist = spawnArgs.GetBool("reprisal_split_waist");
	const float radius = waist ? 24.f : idMath::ClampFloat( 7.0f, 16.0f, rigid.GetBounds().GetRadius() );
	const bool charred = spawnArgs.GetInt("reprisal_burn_grade") > 0 || spawnArgs.FindKey("reprisal_dragon_loose");
	if ( !gameLocal.world->PoolBelowWound(*this, cut, waist ? MODEL_IMP_WAIST : 0, radius, charred) && attempt < 100 )
		PostEventMS( &EV_PiecePool, 600, attempt + 1 );
}

void idCorpsePiece::Present() {
	const bool changed = (thinkFlags & TH_UPDATEVISUALS) != 0 || !combat;
	idEntity::Present();
	if ( !gameLocal.isClient && changed && modelDefHandle >= 0 && !IsHidden() && !spawnArgs.GetBool("remake_launcher_debris") ) {
		if ( !combat ) combat = new idClipModel( modelDefHandle );
		combat->Link( gameLocal.clip, this, 0, renderEntity.origin, renderEntity.axis, modelDefHandle );
	}
}

void idCorpsePiece::AddDamageEffect( const trace_t &hit, const idVec3 &velocity, const char *damageName ) {
	if ( spawnArgs.GetBool("reprisal_pinky_loose") ) return;
	if ( !g_bloodEffects.GetBool() || !damageName || !*damageName ) return;
	const idDict *damage = gameLocal.FindEntityDefDict( damageName, false );
	if ( !damage ) return;
	const int type = hit.c.material ? hit.c.material->GetSurfaceType() : SURFTYPE_NONE;
	if ( type != SURFTYPE_NONE && type != SURFTYPE_FLESH ) {
		idEntity::AddDamageEffect( hit, velocity, damageName );
		return;
	}
	const char *mark = damage->GetString( "mtr_wound_flesh" );
	idVec3 dir = velocity;
	if ( *mark && dir.Normalize() > 0.0f ) {
		ProjectOverlay( hit.c.point, dir, corpseGore::FleshWoundSize( damageName ), mark );
		if ( gameLocal.world ) gameLocal.world->SprayBlood( this, hit.c.point, dir, idWorldspawn::BULLET_SPRAY );
	}
}

bool idCorpsePiece::Init( idEntity *source, idRenderModel *mesh, int part, const idVec3 &dir, bool throwPiece ) {
	if ( !mesh || mesh->IsDefaultModel() ) return false;
	const renderEntity_t &original = *source->GetRenderEntity();
	idAnimator *anim = source->GetAnimator();
	idJointMat *pose = original.joints;
	renderEntity.numJoints = original.numJoints;
	if ( anim ) {
		anim->CreateFrame( gameLocal.time, false );
		anim->GetJoints( &renderEntity.numJoints, &pose );
	}
	if ( !pose || mesh->NumJoints() != renderEntity.numJoints ) return false;
	frozenJoints = static_cast<idJointMat *>( Mem_Alloc16( sizeof(idJointMat) * renderEntity.numJoints ) );
	memcpy( frozenJoints, pose, sizeof(idJointMat) * renderEntity.numJoints );
	renderEntity.hModel = mesh;
	renderEntity.joints = frozenJoints;
	renderEntity.callback = NULL;
	renderEntity.customSkin = original.customSkin;
	memcpy( renderEntity.shaderParms, original.shaderParms, sizeof(renderEntity.shaderParms) );
	renderEntity.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] = -part;
	renderEntity.shaderParms[SHADERPARM_TIME_OF_DEATH] = 0;
	const bool metal = spawnArgs.GetBool("remake_launcher_debris");
	if ( metal ) renderEntity.shaderParms[9] = renderEntity.shaderParms[10] = 0;
	idRenderModel *snapshot = mesh->InstantiateDynamicModel( &renderEntity, NULL, NULL );
	if ( !snapshot ) return false;
	// A detached pelvis and legs need the long-axis collision and ground
	// tipping used by individual limbs. A square box can balance upright.
	const bool limb = !metal && part > 0 && part != HEAD && part != SECOND_HEAD;
	idVec3 extremes[6];
	idBounds bounds = metal ? snapshot->Bounds( NULL ) : TissueBounds( *snapshot, limb ? extremes : NULL );
	if ( !metal ) spawnArgs.SetFloat( "reprisal_piece_volume", TissueVolumeOf( *snapshot, bounds, part == 0 || part == HEAD || part == SECOND_HEAD ) );
	if ( bounds.IsCleared() || bounds.GetRadius( bounds.GetCenter() ) < 0.5f ) { delete snapshot; return false; }
	const idVec3 center = bounds.GetCenter();
	idClipModel *limbClip = NULL;
	if ( limb && (part & MODEL_IMP_WAIST) ) {
		// Feet in a wide stance must not form a stable flat base. Use the
		// long dimension of the pair instead of the diagonal to a single toe.
		idVec3 half = bounds[1]-center;
		int longest = 0;
		for ( int i=1; i<3; ++i ) if ( half[i]>half[longest] ) longest=i;
		limbAxis.Zero();
		limbAxis[longest] = 1;
		for ( int i=0; i<3; ++i ) half[i]=Max(1.0f,half[i]*(i==longest ? .92f : .76f));
		idTraceModel hull;
		if ( !(part&MODEL_BLAST_WAIST) || !WaistHull(hull,*snapshot,center,half,limbAxis) )
			hull.SetupDodecahedron(idBounds(-half,half));
		limbClip=new idClipModel(hull);
	} else if ( limb ) {
		limbClip=LimbClipModel(*snapshot,extremes,center,limbAxis);
	}
	delete snapshot;
	for ( int j = 0; j < renderEntity.numJoints; ++j )
		frozenJoints[j].SetTranslation( frozenJoints[j].ToVec3() - center );
	bounds.TranslateSelf( -center );
	renderEntity.bounds = bounds;
	idVec3 extent = bounds[1] * 0.80f;
	for ( int i = 0; i < 3; ++i ) extent[i] = Max( 1.0f, extent[i] );
	rigid.SetSelf( this );
	rigid.SetClipModel( limbClip ? limbClip : new idClipModel( idTraceModel( idBounds( -extent, extent ) ) ), 0.06f );
	rigid.SetOrigin( original.origin + center * original.axis );
	rigid.SetAxis( original.axis );
	rigid.SetGravity( gameLocal.GetGravity() );
	rigid.SetFriction( .55f, .65f, .8f );
	rigid.SetBouncyness( .13f );
	rigid.SetContents( metal ? 0 : CONTENTS_CORPSE );
	rigid.SetClipMask( CONTENTS_SOLID | CONTENTS_MOVEABLECLIP );
	SetPhysics( &rigid );
	idVec3 velocity = source->GetPhysics()->GetLinearVelocity();
	if ( limbClip ) {
		const idVec3 up = -rigid.GetGravityNormal();
		idVec3 outward = rigid.GetOrigin() - source->GetPhysics()->GetAbsBounds().GetCenter();
		outward -= up * (outward * up);
		if ( outward.Normalize() < 0.01f ) outward = dir;
		// If a dying actor overlaps a wall, clear the clip along the shot path.
		if ( part & MODEL_BLAST_WAIST ) {
			idVec3 horizontal = dir - up * ( dir * up );
			if ( horizontal.Normalize() > 0.05f ) outward = horizontal;
		}
		ClearLimbOverlap( outward, (part & MODEL_BLAST_WAIST) != 0 );
		if ( !(part & MODEL_BLAST_WAIST) ) velocity += dir * (throwPiece ? 115.0f : 20.0f) + outward * 32.0f + up * (throwPiece ? 27.0f : 16.0f);
		tipUntil = gameLocal.time + 3500;
		spawnArgs.Set( "reprisal_limb_axis", limbAxis.ToString(8) );
		spawnArgs.SetInt( "reprisal_limb_tip_until", tipUntil );
	} else if ( throwPiece ) {
		velocity += dir * 115.0f - rigid.GetGravityNormal() * 27.0f;
		rigid.SetAngularVelocity( idVec3( gameLocal.random.CRandomFloat(), gameLocal.random.CRandomFloat(), gameLocal.random.CRandomFloat() ) * 6.0f );
	}
	if ( !(part & MODEL_BLAST_WAIST) ) rigid.SetLinearVelocity( velocity );
	if ( limbClip && rigid.GetGravityNormal().LengthSqr() > 0 ) {
		if ( !(part & MODEL_BLAST_WAIST) ) TipLimb( -rigid.GetGravityNormal(), 3.8f );
		if ( part & MODEL_IMP_WAIST ) BecomeActive(TH_THINK);
	}
	spawnArgs.SetBool( "remakeCorpse", !metal );
	if ( !metal && gameLocal.world ) gameLocal.world->RememberRemains(*this,true);
	spawnArgs.SetBool( "bleed", !metal );
	if ( !metal ) SetModelBlood( original.blood );
	return true;
}

// Keep the parent's clock if a limb is removed or split during a burn.
// Call only for pieces that survived the initial shatter test.
static void InheritBurn( const idEntity &source, idEntity &piece ) {
	if ( pinkyLegs::IsLooseLeg(*piece.GetRenderEntity()) ) return;
	const int grade = source.spawnArgs.GetInt("reprisal_burn_grade");
	if ( grade ) {
		corpseGore::SetBurnGrade(piece,grade);
		piece.spawnArgs.Delete("reprisal_piece_wet_until");
	}
	const int start = Max(source.spawnArgs.GetInt("reprisal_dragon_loose","-1"),source.spawnArgs.GetInt("reprisal_dragon_hit","-1"));
	if ( gameLocal.world && start >= 0 && gameLocal.time - start < corpseGore::DRAGON_FLAME_MS ) gameLocal.world->IgniteRemains(piece,start);
}

static void WriteCorpsePose( const renderEntity_t &pose, idSaveGame *save ) {
	save->WriteInt( pose.numJoints );
	for ( int i = 0; i < pose.numJoints; ++i ) {
		save->WriteMat3( pose.joints[i].ToMat3() );
		save->WriteVec3( pose.joints[i].ToVec3() );
	}
}

static void ReadCorpsePose( renderEntity_t &pose, idRestoreGame *save ) {
	save->ReadInt( pose.numJoints );
	if ( !pose.hModel || pose.numJoints != pose.hModel->NumJoints() )
		gameLocal.Error( "Invalid saved corpse mesh or pose" );
	pose.joints = pose.numJoints ? static_cast<idJointMat *>( Mem_Alloc16( sizeof(idJointMat) * pose.numJoints ) ) : NULL;
	for ( int i = 0; i < pose.numJoints; ++i ) {
		idMat3 axis;
		idVec3 pos;
		save->ReadMat3( axis );
		save->ReadVec3( pos );
		pose.joints[i].SetRotation( axis );
		pose.joints[i].SetTranslation( pos );
	}
	pose.callback = NULL;
}

void idCorpsePiece::Save( idSaveGame *save ) const {
	save->WriteStaticObject( rigid );
	WriteCorpsePose( renderEntity, save );
}

void idCorpsePiece::Restore( idRestoreGame *save ) {
	save->ReadStaticObject( rigid );
	RestorePhysics( &rigid );
	ReadCorpsePose( renderEntity, save );
	frozenJoints = renderEntity.joints;
	if ( pinkyLegs::IsLooseLeg(renderEntity) ) {
		spawnArgs.SetBool( "reprisal_pinky_loose", true );
		spawnArgs.Delete( "reprisal_piece_wet_until" );
	}
	tipUntil = spawnArgs.GetInt( "reprisal_limb_tip_until" );
	const int part = -int( renderEntity.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] );
	if ( ((part & MODEL_IMP_WAIST) && tipUntil > gameLocal.time) || spawnArgs.FindKey("reprisal_club_owner") ) BecomeActive(TH_THINK);
	if ( !spawnArgs.GetVector( "reprisal_limb_axis", "0 0 0", limbAxis ) && renderEntity.hModel &&
	     part > 0 && !(part & MODEL_IMP_WAIST) && part != HEAD && part != SECOND_HEAD && !spawnArgs.GetBool( "remake_launcher_debris" ) ) {
		idRenderModel *snapshot = renderEntity.hModel->InstantiateDynamicModel( &renderEntity, NULL, NULL );
		if ( snapshot ) {
			idVec3 ends[6];
			const idBounds bounds = TissueBounds( *snapshot, ends );
			idClipModel *clip = bounds.IsCleared() ? NULL : LimbClipModel( *snapshot, ends, vec3_origin, limbAxis );
			if ( clip ) {
				const idVec3 velocity = rigid.GetLinearVelocity();
				const int contents = rigid.GetContents();
				rigid.SetClipModel( clip, 0.06f );
				rigid.SetContents( contents );
				rigid.SetLinearVelocity( velocity );
				tipUntil = gameLocal.time + 3500;
				spawnArgs.Set( "reprisal_limb_axis", limbAxis.ToString(8) );
				spawnArgs.SetInt( "reprisal_limb_tip_until", tipUntil );
			}
			delete snapshot;
		}
	}
	spawnArgs.SetBool( "bleed", !spawnArgs.GetBool("remake_launcher_debris") && !spawnArgs.GetBool("reprisal_pinky_loose") );
	UpdateVisuals();
}

// A mover must release the original actor in the same physics step. Retain
// only its posed render model for the duration of the retail burn material.
class idCrushedRemains : public idEntity {
public:
	CLASS_PROTOTYPE( idCrushedRemains );
	idCrushedRemains() : smoke( NULL ), smokeStart( 0 ), smokeOrigin( vec3_origin ) {}
	~idCrushedRemains() { FreeModelDef(); Mem_Free16( renderEntity.joints ); }
	static void Capture( idEntity &source, bool emit, float burnRate );
	void Save( idSaveGame *save ) const;
	void Restore( idRestoreGame *save );
	virtual void Think();
private:
	const idDeclParticle *smoke;
	int smokeStart;
	idVec3 smokeOrigin;
	void StartBurn( idEntity &source );
};

CLASS_DECLARATION( idEntity, idCrushedRemains )
END_CLASS

void idCrushedRemains::Capture( idEntity &source, bool emit, float burnRate ) {
	if ( source.IsHidden() ) return;
	idAnimator *anim = source.GetAnimator();
	if ( anim && anim->ModelHandle() ) anim->CreateFrame( gameLocal.time, false );
	source.UpdateVisuals();
	const renderEntity_t &pose = *source.GetRenderEntity();
	if ( !pose.hModel || pose.hModel->IsDefaultModel() || (pose.numJoints > 0 && !pose.joints) ) return;

	idDict args;
	args.SetVector( "origin", pose.origin );
	args.SetMatrix( "rotation", pose.axis );
	args.SetBool( "noclipmodel", true );
	CopyTorsoKeys( source.spawnArgs, args );
	idCrushedRemains *copy = static_cast<idCrushedRemains *>( gameLocal.SpawnEntityType( Type, &args ) );
	if ( !copy ) return;
	renderEntity_t &visual = copy->renderEntity;
	visual.hModel = pose.hModel;
	visual.bounds = pose.bounds;
	visual.customSkin = pose.customSkin;
	visual.customShader = declManager->FindMaterial( CORPSE_BURN_SHADER );
	visual.suppressSurfaceInViewID = pose.suppressSurfaceInViewID;
	visual.allowSurfaceInViewID = pose.allowSurfaceInViewID;
	visual.noShadow = true;
	memcpy( visual.shaderParms, pose.shaderParms, sizeof(visual.shaderParms) );
	visual.shaderParms[SHADERPARM_CORPSE_BURN_RATE] = burnRate;
	visual.shaderParms[SHADERPARM_TIME_OF_DEATH] = Max( 1, gameLocal.time ) * .001f;
	visual.numJoints = pose.numJoints;
	if ( pose.numJoints ) {
		const int bytes = sizeof(idJointMat) * pose.numJoints;
		visual.joints = static_cast<idJointMat *>( Mem_Alloc16( bytes ) );
		memcpy( visual.joints, pose.joints, bytes );
	}
	copy->GetPhysics()->SetContents( 0 );
	copy->GetPhysics()->SetClipMask( 0 );
	copy->SetModelBlood( pose.blood );
	copy->Present();
	if ( emit ) copy->StartBurn( source );
	// Give the native smoke and the slowest visible skin time to finish.
	copy->PostEventMS( &EV_Remove, Max( 3400, int( 1000.0f / burnRate ) + 100 ) );
}

void idCrushedRemains::StartBurn( idEntity &source ) {
	const idDict *fx = &source.spawnArgs;
	const char *original = fx->GetString( "reprisal_corpse_class" );
	if ( *original ) {
		const idDict *def = gameLocal.FindEntityDefDict( original, false );
		if ( def ) fx = def;
	}
	const bool piece = source.IsType( idCorpsePiece::Type );
	idStr spec = fx->GetString( "smoke_burnParticleSystem", piece ? "burn_trite.prt" : "burn_imp.prt" );
	smokeOrigin = source.GetPhysics()->GetAbsBounds().GetCenter();
	int dash = spec.Find( '-' );
	if ( dash > 0 && source.IsType( idAnimatedEntity::Type ) ) {
		idAnimatedEntity &animated = static_cast<idAnimatedEntity &>( source );
		jointHandle_t j = animated.GetAnimator()->GetJointHandle( spec.c_str() + dash + 1 );
		idMat3 axis;
		if ( j != INVALID_JOINT ) animated.GetJointWorldTransform( j, gameLocal.time, smokeOrigin, axis );
	}
	if ( dash > 0 ) spec.CapLength( dash );
	smoke = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, spec, false ) );
	smokeStart = gameLocal.time;
	if ( smoke ) {
		BecomeActive( TH_THINK );
		gameLocal.smokeParticles->EmitSmoke( smoke, smokeStart, (entityNumber & 255) / 256.0f, smokeOrigin, mat3_identity );
	}
	StartSoundShader( declManager->FindSound( fx->GetString( "snd_burn", piece ? "monster_demon_tick_burn" : "monster_demon_archvile_burn" ) ),
		SND_CHANNEL_BODY, 0, false, NULL );
}

void idCrushedRemains::Think() {
	if ( smoke && gameLocal.time > smokeStart &&
	     !gameLocal.smokeParticles->EmitSmoke( smoke, smokeStart, (entityNumber & 255) / 256.0f, smokeOrigin, mat3_identity ) ) {
		smoke = NULL;
		BecomeInactive( TH_THINK );
	}
	Present();
}

void idCrushedRemains::Save( idSaveGame *save ) const {
	WriteCorpsePose( renderEntity, save );
	save->WriteParticle( smoke );
	save->WriteInt( smokeStart );
	save->WriteVec3( smokeOrigin );
}

void idCrushedRemains::Restore( idRestoreGame *save ) {
	ReadCorpsePose( renderEntity, save );
	save->ReadParticle( smoke );
	save->ReadInt( smokeStart );
	save->ReadVec3( smokeOrigin );
	UpdateVisuals();
}

static int Threshold( bool demon, int bit ) {
	if ( bit == HEAD || bit == SECOND_HEAD ) return demon ? 36 : 28;
	if ( bit == 8 || bit == 16 ) return demon ? 56 : 42;
	return demon ? 45 : 34;
}

bool idCorpsePiece::SplitJoint( const idVec3 &point, const idVec3 &dir, int clipId, const char *damageName, float scale ) {
	const int upper = -int( renderEntity.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] );
	if ( upper <= 0 || upper > LAST_PART || !renderEntity.hModel ) return false;
	idStr rig = renderEntity.hModel->Name();
	rig.Replace( "models/remake/gore/", "models/md5/" );
	const idDict *profile = gameLocal.FindEntityDefDict( va( "remake_gore/%s", rig.c_str() ), false );
	const int lower = profile ? profile->GetInt( va( "child%d", upper ) ) : 0;
	if ( !lower ) return false;
	int joint = CLIPMODEL_ID_TO_JOINT_HANDLE( clipId );
	if ( clipId >= 0 ) {
		modelTrace_t hit;
		if ( modelDefHandle < 0 || !gameRenderWorld->ModelTrace( hit, modelDefHandle, point - dir * 12.0f, point + dir * 24.0f, 0 ) ) return false;
		joint = hit.jointNumber;
	}
	if ( joint < 0 || joint >= renderEntity.numJoints || profile->GetInt( renderEntity.hModel->GetJoints()[joint].name ) != lower ) return false;
	const idDict *damage = gameLocal.FindEntityDefDict( damageName, false );
	if ( !damage ) return false;
	const float total = spawnArgs.GetFloat( "reprisal_joint_damage" ) + damage->GetFloat( "damage" ) * scale;
	spawnArgs.SetFloat( "reprisal_joint_damage", total );
	if ( total < Threshold( profile->GetBool( "limbsOnly" ), upper ) ) return true;
	idCorpsePiece *segments[2] = {};
	for ( int i = 0; i < 2; ++i ) {
		segments[i] = static_cast<idCorpsePiece *>( gameLocal.SpawnEntityType( idCorpsePiece::Type ) );
		if ( !segments[i] || !segments[i]->Init( this, renderEntity.hModel, i ? lower : upper | lower, dir, i != 0 ) ) {
			delete segments[0]; delete segments[1];
			return false;
		}
	}
	const jointHandle_t root = renderEntity.hModel->GetJointHandle( profile->GetString( va( "root%d", lower ) ) );
	const idVec3 cut = root == INVALID_JOINT ? point : renderEntity.origin + frozenJoints[root].ToVec3() * renderEntity.axis;
	for ( idCorpsePiece *segment : segments ) {
		idPhysics *physics = segment->GetPhysics();
		segment->spawnArgs.SetVector( "reprisal_piece_outlet", (cut - physics->GetOrigin()) * physics->GetAxis().Transpose() );
		segment->spawnArgs.SetInt( "reprisal_piece_wet_until", gameLocal.time + 2800 );
		if ( g_goreExtras.GetBool() && !g_performanceMode.GetBool() ) segment->spawnArgs.SetInt("rp_air_tail",gameLocal.time+345);
		InheritBurn(*this,*segment);
		segment->PostEventMS( &EV_PiecePool, 700, 0 );
	}
	corpseGore::EmitDrops( "reprisal_blood_ribbon", cut, dir, entityNumber );
	if ( gameLocal.world ) gameLocal.world->QueueGoreCue(cut, idWorldspawn::GORE_SEVER);
	Hide();
	rigid.SetContents( 0 );
	rigid.UnlinkClip();
	PostEventMS( &EV_Remove, 0 );
	return true;
}

namespace corpseGore {

static const char *BurnMaterial( int grade ) {
	static const char *const skins[] = { "models/reprisal/scorch/charred_skin_1",
		"models/reprisal/scorch/charred_skin_2", "models/reprisal/scorch/charred_skin_3",
		SpentCasings::charredMaterial };
	return skins[idMath::ClampInt(1,4,grade)-1];
}

int DragonBurnGrade( int age ) {
	// Keep the initial skin for the first quarter and finish charring as the flames subside.
	return idMath::ClampInt(0,4,age / (DRAGON_FLAME_MS / 4));
}

static void SetSurfaceGrade( idEntity &surface, int grade ) {
	idDict &args = surface.spawnArgs;
	const int old = args.GetInt("reprisal_burn_grade");
	if ( grade <= old || surface.IsHidden() ) return;
	// Saves predating graded burns use the final material directly.
	const char *prior = args.GetString("shader");
	if ( !old && !idStr::Icmp(prior, SpentCasings::charredMaterial) ) {
		args.SetInt("reprisal_burn_grade",4);
		return;
	}
	if ( !args.FindKey("reprisal_burn_prior_shader") ) args.Set("reprisal_burn_prior_shader",prior);
	const char *name = BurnMaterial(grade);
	args.SetInt("reprisal_burn_grade",grade);
	args.Set("shader",name);
	surface.GetRenderEntity()->customShader = declManager->FindMaterial(name);
	surface.UpdateVisuals();
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Burn grade %d on %s at %d\n",grade,surface.GetName(),gameLocal.time);
}

void SetBurnGrade( idEntity &remains, int grade ) {
	if ( !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() || remains.IsHidden() || grade < 1 ||
	     remains.spawnArgs.GetBool("reprisal_pinky_loose") || remains.spawnArgs.GetBool("remake_launcher_debris") ) return;
	grade = Min(4,grade);
	if ( remains.spawnArgs.GetInt("reprisal_burn_grade") >= grade ) return;
	SetSurfaceGrade(remains,grade);
	CoopScenery::Wounds(&remains);
	if ( remains.IsType(idAFEntity_Base::Type) ) {
		idEntity *head = static_cast<idAFEntity_Base &>(remains).CorpseHead();
		if ( head ) SetSurfaceGrade(*head,grade);
	}
}

// Only the visual state changes on a dead target. No extra damage or AF impulses.
void HeatPhaseRemains( idEntity *target ) {
	if ( !target || !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() ) return;
	idEntity *remains = IsDetachedLimb(target) ? target : Corpse(target);
	if ( !remains || remains->IsHidden() || remains->spawnArgs.GetInt("reprisal_burn_grade") >= 4 ) return;
	if ( !IsDetachedLimb(remains) && !remains->spawnArgs.GetBool("bleed") && !remains->spawnArgs.GetBool("remakeCorpse") &&
	     !Profile(static_cast<idAFEntity_Base *>(remains)) ) return;
	SetBurnGrade(*remains,remains->spawnArgs.GetInt("reprisal_burn_grade")+1);
}

void PrecacheBodyMedia( idAFEntity_Base *body ) {
	const idRenderModel *model = body->GetAnimator()->ModelHandle();
	if ( !gameLocal.isMultiplayer && model && strstr( model->Name(), "/zsec_" ) ) {
		for ( const char *name : vestPieces ) {
			const idDict *piece = gameLocal.FindEntityDefDict( name, false );
			if ( piece ) renderModelManager->CheckModel( piece->GetString("model") );
		}
	}
	if ( !CoopScenery::Gore() || !g_bloodEffects.GetBool() ) return;
	const idDict *profile = Profile( body );
	if ( !profile ) return;
	renderModelManager->CheckModel( profile->GetString( "mesh" ) );
	if ( profile->FindKey("axeRight") ) {
		renderModelManager->CheckModel(profile->GetString("axeRight"));
		renderModelManager->CheckModel(profile->GetString("axeLeft"));
		if ( profile->FindKey("axeVertical") ) renderModelManager->CheckModel(profile->GetString("axeVertical"));
	}
	pinkyLegs::Precache( *body );
	for ( int i=1; i<=4; ++i ) declManager->FindMaterial(BurnMaterial(i));
	declManager->FindMaterial( ModelWoundMaterial(WOUND_HEAT) );
	declManager->FindMaterial( ModelWoundMaterial(WOUND_BEAM) );
	for ( int i = WOUND_GAUSS; i < WOUND_TYPE_COUNT; ++i )
		declManager->FindMaterial( ModelWoundMaterial(static_cast<modelWoundType_t>(i)) );
	declManager->FindType( DECL_PARTICLE, "reprisal_enamel", false );
	declManager->FindType( DECL_PARTICLE, "reprisal_gauss_puncture", false );
	declManager->FindSound( "smallpanel_impact" );
	declManager->FindSound( "reprisal_wound_sizzle" );
	declManager->FindType( DECL_PARTICLE, "reprisal_remains_cinders", false );
	declManager->FindSound( "reprisal_remains_crackle" );
	declManager->FindType( DECL_PARTICLE, "reprisal_wound_ash", false );
	declManager->FindType( DECL_PARTICLE, "reprisal_plasma_contact", false );
	SpentCasings::PrecacheFlesh();
}

// Evaluate contacts on the posed skin before damage changes the actor to a ragdoll.
bool HasSawSeam( idAI &victim ) {
	const idDict *profile = Profile(&victim);
	if ( !profile || !profile->GetBool("sawWaist") ) return false;
	const char *def = victim.GetEntityDefName();
	return !idStr::Icmpn(def,"monster_zombie",14) || !idStr::Icmpn(def,"monster_demon_imp",17) ||
		!idStr::Icmpn(victim.spawnArgs.GetString("scriptobject"),"monster_zombie",14);
}

// Only a directly struck, still living upper body can use the split mesh.
// Splash, props held away from the torso and further pellets use normal damage.
bool UpperBodyContact( idAI &body, const idProjectile &shot, const char *damage, int joint, idVec3 dir ) {
	if ( (idStr::Icmp(damage,"damage_shotgun_double") && idStr::Icmp(damage,"damage_rocketDirect")) ||
	     gameLocal.isMultiplayer || !g_bloodEffects.GetBool() || body.IsHidden() || gameLocal.inCinematic ||
	     body.cinematic || idAI::UsesRetailDeath(&body) || body.spawnArgs.GetBool("boss") ||
	     body.spawnArgs.FindKey("reprisal_boss_label") || !HasSawSeam(body) ) return false;
	const trace_t *tr=shot.DirectDamageContact();
	if ( !tr || (body.spawnArgs.GetInt(MASK_KEY)&MODEL_IMP_WAIST) ) return false;
	if ( tr->c.entityNum!=body.entityNumber )
		return body.CorpseHead() && tr->c.entityNum==body.CorpseHead()->entityNumber;
	const bool rocket=!idStr::Icmp(damage,"damage_rocketDirect");
	idVec3 point=tr->c.point;
	idAnimator *rig=body.GetAnimator();
	if ( body.GetModelDefHandle()>=0 && dir.Normalize()>.01f ) {
		const idVec3 start=rocket ? tr->endpos : point;
		modelTrace_t skin;
		if ( gameRenderWorld->ModelTrace(skin,body.GetModelDefHandle(),start-dir*22,start+dir*44,0) ) {
			const char *material=skin.material ? skin.material->GetName() : "";
			if ( strstr(material,"/weapons/") || strstr(material,"shield") || strstr(material,"sheild") ) return false;
			point=skin.point;
			joint=skin.jointNumber;
		}
	}
	const char *group=body.GetDamageGroup(joint);
	if ( !idStr::Icmp(group,"head") ) return true;
	if ( !idStr::Icmp(group,"legs") ) return false;
	const bool heavy=rig->GetJointHandle("spine_1")!=INVALID_JOINT;
	const jointHandle_t waist=rig->GetJointHandle(heavy ? "spine_1" : "Waist");
	const jointHandle_t chest=rig->GetJointHandle(heavy ? "spine_4" : "Chest");
	idVec3 a,b;
	idMat3 axis;
	if ( waist<0 || chest<0 || !body.GetJointWorldTransform(waist,gameLocal.time,a,axis) ||
	     !body.GetJointWorldTransform(chest,gameLocal.time,b,axis) ) return false;
	idVec3 up=b-a;
	const float span=up.Normalize();
	if ( span<.01f ) return false;
	const float seam=!idStr::Icmp(body.spawnArgs.GetString("scriptobject"),"monster_demon_imp") ? 0.0f : .28f*span;
	const float height=(point-a)*up;
	if ( height<seam ) return false;
	const idVec3 radial=point-a-up*height;
	return radial.LengthSqr()<=Square(heavy ? 26.0f : 20.0f);
}

// Run after the normal death callback so map targets, drops and the kill
// counter see exactly one death. Leave the normal corpse if any mesh is absent.
bool BurstUpperBody( idAI &victim, const idProjectile &shot, const char *damage, idVec3 dir ) {
	if ( !victim.KeepsCorpse() || victim.IsHidden() || !victim.IsActiveAF() || dir.Normalize()<.01f ) return false;
	const int old=victim.spawnArgs.GetInt(MASK_KEY);
	const idDict *profile=Profile(&victim);
	if ( !profile || !profile->GetBool("sawWaist") || (old&MODEL_IMP_WAIST) ) return false;
	idRenderModel *mesh=renderModelManager->CheckModel(profile->GetString("mesh"));
	if ( !mesh || mesh->IsDefaultModel() ) return false;

	// Measure the remaining *upper* skin in the actual pose. The integrated
	// head and any previous limb losses are already accounted for by the mask.
	idVec3 center;
	float volume=PosedVolume(victim,mesh,old|MODEL_IMP_WAIST|MODEL_IMP_LEGS,false,&center);
	if ( volume<32.0f ) return false;
	if ( !(old&HEAD) && victim.CorpseHead() ) volume+=PartVolume(victim,*profile,mesh,HEAD);
	idCorpsePiece *base=static_cast<idCorpsePiece *>(gameLocal.SpawnEntityType(idCorpsePiece::Type));
	if ( !base ) return false;
	const int part=MODEL_BLAST_WAIST|MODEL_IMP_WAIST|(old&MODEL_IMP_LEGS);
	if ( !base->Init(&victim,mesh,part,dir,false) ) { delete base; return false; }
	const int desk=victim.spawnArgs.GetInt("reprisal_test_desk");
	if ( desk ) base->spawnArgs.SetInt("reprisal_test_desk",desk);
	base->spawnArgs.SetInt("reprisal_piece_wet_until",gameLocal.time+3200);
	base->PostEventMS(&EV_PiecePool,750,0);
	idPhysics *physics=base->GetPhysics();
	const idVec3 up=-physics->GetGravityNormal();
	const bool rocket=!idStr::Icmp(damage,"damage_rocketDirect");
	// Killed() has already applied TipKilledRagdoll to the original articulated body.
	base->LaunchWaist( dir, victim.GetPhysics()->GetLinearVelocity(), rocket );
	if ( shot.PelletVolley()>=0 ) base->spawnArgs.SetInt("reprisal_waist_volley",shot.PelletVolley());

	const int seed=victim.entityNumber ^ gameLocal.time;
	const int count=idMath::ClampInt(10,24,idMath::Ftoi(.245f*idMath::Sqrt(volume)+.5f));
	const idVec3 drift=dir*(rocket?130.0f:60.0f);
	const int pieces=ThrowFragments(center,dir,drift,volume,count,SHARED_TISSUE,false,seed,
	                                UNBURNT_FRAGMENT,false,shot.PelletVolley(),mesh->Name(),old);
	if ( gameLocal.world ) {
		gameLocal.world->QueueGoreCue(center, idWorldspawn::GORE_BURST);
		gameLocal.world->BurstWallBlood(victim,center);
		gameLocal.world->SprayBlood(&victim,center,dir,idWorldspawn::SEVER_SPRAY);
		gameLocal.world->DropBlood(center,-dir*170+up*70,-up,seed);
	}
	EmitDrops("reprisal_flesh_burst",center,dir,seed);
	EmitDrops("reprisal_blast_stream",center,up-dir*.56f,seed^609);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Upper burst %s %s volume=%.1f pieces=%d/%d lower=%d\n",
		victim.GetName(),damage,volume,pieces,count,base->entityNumber);
	// The original actor must remain available to scripts that reference it.
	// Use the same non-solid, reusable state as a dispersed corpse.
	victim.spawnArgs.SetBool("reprisal_gauss_dispersed",true);
	victim.GetPhysics()->DisableClip();
	victim.GetPhysics()->PutToRest();
	victim.HideActor(true);
	return true;
}

bool SawWaistHit( idAI &victim, jointHandle_t joint, const idVec3 &point ) {
	idAnimator *rig = victim.GetAnimator();
	if ( joint < 0 || joint >= rig->NumJoints() ) return false;
	const char *name = rig->GetJointName(joint);
	const bool heavy = rig->GetJointHandle("spine_1") != INVALID_JOINT;
	const bool demon = !idStr::Icmp(rig->ModelHandle()->Name(),"models/md5/monsters/imp/imp.md5mesh");
	const bool torso = !idStr::Icmp(name,"Waist") || (heavy && !idStr::Icmp(name,"lolegs")) || !idStr::Icmp(name,"Hips") ||
		!idStr::Icmp(name,"Body") || !idStr::Icmp(name,"Chest");
	if ( !torso && (demon || (idStr::Icmp(name,"Body2") && idStr::Icmp(name,"Belly") &&
	     idStr::Icmp(name,"spine_1") && idStr::Icmp(name,"spine_2") && idStr::Icmp(name,"spine_3") &&
	     idStr::Icmp(name,"Back_shirt") && idStr::Icmp(name,"L_shirt") && idStr::Icmp(name,"R_shirt"))) ) return false;
	idVec3 waist, chest;
	idMat3 jointAxis;
	const jointHandle_t lower = rig->GetJointHandle(heavy ? "spine_1" : "Waist");
	const jointHandle_t upper = rig->GetJointHandle(heavy ? "spine_4" : "Chest");
	if ( lower < 0 || upper < 0 || !victim.GetJointWorldTransform(lower, gameLocal.time, waist, jointAxis) ||
	     !victim.GetJointWorldTransform(upper, gameLocal.time, chest, jointAxis) ) return false;
	idVec3 up = chest - waist;
	const idVec3 offset = point - (waist + up * (demon ? 0.0f : .28f));
	const float band = demon ? 5.0f : idMath::ClampFloat(5.0f,7.5f,.64f * up.Length());
	return up.Normalize() > .01f && idMath::Fabs(offset*up) <= band && offset.LengthSqr() <= Square(demon ? 17.0f : 20.0f);
}

bool SawBladeCut( idAI &victim, const idPlayer &owner, const idVec3 &heel, const idVec3 &tip,
                  const idVec3 &bladeSide, float reach, int lane ) {
	const int handle = victim.GetModelDefHandle();
	idVec3 forward = tip - heel;
	if ( handle < 0 || forward.Normalize() < 0.01f ) return false;
	const idVec3 eye = owner.GetEyePosition();
	// The stock melee reach extends past the first-person teeth. Continue the
	// same blade line only as far as the already accepted melee contact allows.
	const float remaining = reach - (heel - eye) * forward;
	if ( remaining <= 0 ) return false;
	modelTrace_t hit;
	if ( !gameRenderWorld->ModelTrace( hit, handle, heel, heel + remaining * forward, 0.0f, true ) ||
	     hit.jointNumber == INVALID_JOINT || (hit.point - eye).LengthSqr() > reach * reach ) return false;
	trace_t wall;
	gameLocal.clip.TracePoint( wall, eye, hit.point, MASK_SOLID, &owner );
	if ( wall.fraction < 1.0f && gameLocal.GetTraceEntity(wall) != &victim ) return false;

	const jointHandle_t joint = static_cast<jointHandle_t>(hit.jointNumber);
	if ( joint < 0 || joint >= victim.GetAnimator()->NumJoints() ) return false;
	const char *jointName = victim.GetAnimator()->GetJointName(joint);
	const bool atWaist = SawWaistHit( victim, joint, hit.point );
	if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Saw blade %d on %s at %s joint %s waist %d\n",
		lane + 1, victim.GetName(), hit.point.ToString(1), jointName, atWaist);
	if ( !g_decals.GetBool() ) return atWaist;

	// Track the previous point in its own joint frame: a moving actor can
	// turn between two teeth samples without the stripe sliding off its skin.
	idDict &args = victim.spawnArgs;
	const char *const times[] = { "reprisal_saw_time0", "reprisal_saw_time1" };
	const char *const points[] = { "reprisal_saw_point0", "reprisal_saw_point1" };
	const char *const joints[] = { "reprisal_saw_joint0", "reprisal_saw_joint1" };
	const char *const normals[] = { "reprisal_saw_normal0", "reprisal_saw_normal1" };
	const int last = args.GetInt( times[lane], "-1000" );
	idVec3 start = hit.point;
	bool joined = false;
	if ( gameLocal.time >= last && gameLocal.time - last <= 180 ) {
		idVec3 origin;
		idMat3 axis;
		const jointHandle_t previous = static_cast<jointHandle_t>(args.GetInt(joints[lane], "-1"));
		if ( victim.GetJointWorldTransform(previous, gameLocal.time, origin, axis) &&
		     hit.normal * (args.GetVector(normals[lane]) * axis) > 0.65f ) {
			const idVec3 p = origin + args.GetVector(points[lane]) * axis;
			if ( (hit.point-p).LengthSqr() <= 14.0f * 14.0f ) { start = p; joined = true; }
		}
	}
	idVec3 markAxis = hit.point - start;
	markAxis -= hit.normal * (markAxis * hit.normal);
	const float travel = markAxis.Normalize();
	if ( joined && travel < 0.35f ) { args.SetInt(times[lane], gameLocal.time); return atWaist; }
	const int count = args.GetInt("reprisal_saw_strokes");
	if ( count >= 80 ) return atWaist;
	if ( travel < 0.35f ) {
		markAxis = hit.normal.Cross(bladeSide);
		if ( markAxis.Normalize() < 0.01f ) {
			idVec3 unused;
			hit.normal.NormalVectors( markAxis, unused );
		}
	}
	idVec3 u, v;
	hit.normal.NormalVectors( u, v );
	float angle = idMath::ATan(-(markAxis * v), markAxis * u);
	if ( angle < 0 ) angle += idMath::TWO_PI;
	const float length = Max(3.0f, travel + 2.4f);
	victim.ProjectOverlayRotated( (start + hit.point) * 0.5f, -hit.normal, length,
	                           ModelWoundMaterial(WOUND_SAW), angle, length / 1.55f );
	idVec3 origin;
	idMat3 axis;
	if ( victim.GetJointWorldTransform(static_cast<jointHandle_t>(hit.jointNumber), gameLocal.time, origin, axis) ) {
		args.SetInt(times[lane], gameLocal.time);
		args.SetInt(joints[lane], hit.jointNumber);
		args.SetVector(points[lane], (hit.point-origin) * axis.Transpose());
		args.SetVector(normals[lane], hit.normal * axis.Transpose());
	}
	args.SetInt("reprisal_saw_strokes", count + 1);
	return atWaist;
}

int AxeTorsoContact( idAI &victim, const trace_t &contact, const idVec3 &left ) {
	if ( victim.health<=0 || !victim.fl.takedamage || !g_bloodEffects.GetBool() || !HasSawSeam(victim) ||
	     victim.spawnArgs.GetBool("boss") || victim.spawnArgs.FindKey("reprisal_boss_label") ||
	     victim.spawnArgs.GetInt(MASK_KEY)&MODEL_IMP_WAIST ) return 0;
	const idDict *profile=Profile(&victim);
	if ( !profile || !profile->FindKey("axeRight") || !profile->FindKey("axeLeft") ) return 0;
	idAnimator *rig=victim.GetAnimator();
	const jointHandle_t joint=CLIPMODEL_ID_TO_JOINT_HANDLE(contact.c.id);
	if ( joint<0 || joint>=rig->NumJoints() ) return 0;
	const char *tag=rig->GetJointName(joint);
	const int part=profile->GetInt(tag);
	const char *zone=victim.GetDamageGroup(joint);
	if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Axe contact %s joint %s zone %s part %d\n",victim.GetName(),tag,zone,part);
	if ( part || !idStr::Icmp(zone,"head") || !idStr::Icmp(zone,"arms") || !idStr::Icmp(zone,"legs") ) return 0;
	const bool heavy=rig->GetJointHandle("spine_1")!=INVALID_JOINT;
	idVec3 pelvis,ribs;
	idMat3 jointAxis;
	const jointHandle_t waist=rig->GetJointHandle(heavy?"spine_1":"Waist");
	const jointHandle_t chest=rig->GetJointHandle(heavy?"spine_4":"Chest");
	if ( waist==INVALID_JOINT || chest==INVALID_JOINT ||
	     !victim.GetJointWorldTransform(waist,gameLocal.time,pelvis,jointAxis) ||
	     !victim.GetJointWorldTransform(chest,gameLocal.time,ribs,jointAxis) ) return 0;
	idVec3 up=ribs-pelvis;
	const float span=up.Normalize();
	const idVec3 delta=contact.c.point-pelvis;
	if ( span<.01f || delta*up< -4.f || delta*up>span+10.f || delta.LengthSqr()>Square(26.f) ) return 0;
	// The cut through the bind mesh must reverse when striking from behind.
	return (victim.GetRenderEntity()->axis[1]*left)<=0 ? 1 : -1;
}

static bool ZombieOrgans( const idAFEntity_Base &body ) {
	const char *def=body.GetEntityDefName();
	return !idStr::Icmpn(def,"monster_zombie",14) || !idStr::Icmpn(def,"monster_zsec_",13) ||
	       !idStr::Icmpn(body.spawnArgs.GetString("scriptobject"),"monster_zombie",14);
}

static void SpillOrgans( idAFEntity_Base &body, const idVec3 &point, const idVec3 &outward ) {
	if ( !CoopScenery::GoreRules() || !g_goreExtras.GetBool() || !g_bloodEffects.GetBool() ||
	     body.spawnArgs.GetBool("reprisal_spilled") || !ZombieOrgans(body) ||
	     (body.GetRenderEntity()->burnedParts & MODEL_BURN_TORSO) || !gameLocal.InPlayerPVS(&body) ) return;
	const idPlayer *viewer=gameLocal.GetLocalPlayer();
	if ( !gameLocal.isMultiplayer && (!viewer || (point-viewer->GetEyePosition()).LengthSqr()>Square(750.f)) ) return;
	idVec3 carry=body.GetPhysics()->GetLinearVelocity();
	carry.Truncate(36);
	body.spawnArgs.SetBool("reprisal_spilled",true);
	const int n=ThrowFragments(point,outward,carry,118.f,3,SHARED_TISSUE,false,body.entityNumber^569,
	                           UNBURNT_FRAGMENT,false,-1,NULL,0,false,true);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Organ fall %s count %d at %s\n",body.GetName(),n,point.ToString(1));
}

void CoopPieces(idAI &actor,int added,const idVec3 &direction);
// The bind mesh of each waist cut, in the order sent to the clients.
enum { SAW_CUT, AXE_RIGHT_CUT, AXE_LEFT_CUT, AXE_VERTICAL_CUT };
static const char *const axePlanes[] = { "mesh", "axeRight", "axeLeft", "axeVertical" };
static int AxePlane( const idAI &actor ) {
	const char *name = actor.spawnArgs.GetString("reprisal_axe_plane");
	for ( int i = AXE_RIGHT_CUT; i <= AXE_VERTICAL_CUT; ++i ) if ( !idStr::Icmp(name,axePlanes[i]) ) return i;
	return SAW_CUT;
}
void SplitSawWaist( idAI &victim, const idVec3 &side, int axe ) {
	if ( !victim.KeepsCorpse() || victim.IsHidden() ) return;
	const int old = victim.spawnArgs.GetInt(MASK_KEY);
	if ( old & MODEL_IMP_WAIST ) return;
	const idDict *profile = Profile(&victim);
	if ( !profile || !profile->GetBool("sawWaist") ) return;
	if ( gameLocal.isMultiplayer ) {
		// One clean cut, whose lower half travels like any other severed part.
		if ( !CoopScenery::Host() || !g_bloodEffects.GetBool() ) return;
		int plane = axe == 2 ? AXE_VERTICAL_CUT : axe > 0 ? AXE_RIGHT_CUT : axe < 0 ? AXE_LEFT_CUT : 0;
		if ( plane && !profile->FindKey(axePlanes[plane]) ) plane = 0;
		const bool upright = plane == AXE_VERTICAL_CUT;
		if ( plane ) victim.spawnArgs.Set("reprisal_axe_plane",axePlanes[plane]);
		if ( upright ) {
			// Separate faces have a different skeleton and shatter instead.
			if ( victim.CorpseHead() && !(old & HEAD) ) {
				const idVec3 face=victim.CorpseHead()->GetPhysics()->GetAbsBounds().GetCenter(), rise=-victim.GetPhysics()->GetGravityNormal();
				ThrowFragments(face,rise,vec3_origin,102.f,6,HEAD_TISSUE,false,victim.entityNumber^882);
				EmitDrops("reprisal_headshot_crown",face,rise,victim.entityNumber);
			}
			victim.StopSound(SND_CHANNEL_VOICE,true);
		}
		victim.spawnArgs.SetInt("coop_waist_side",upright ? old & MODEL_AXE_RIGHT : old & MODEL_IMP_LEGS);
		victim.spawnArgs.SetInt(MASK_KEY, old | MODEL_IMP_WAIST | (upright ? MODEL_AXE_VERTICAL | MODEL_AXE_RIGHT | HEAD : MODEL_IMP_LEGS));
		CoopPieces(victim,MODEL_IMP_WAIST,upright ? -victim.GetRenderEntity()->axis[1] : side);
		CoopScenery::Wounds(&victim);
		const jointHandle_t hip=victim.GetAnimator()->GetJointHandle("Waist");
		idVec3 seam=victim.GetPhysics()->GetAbsBounds().GetCenter(); idMat3 rot;
		if ( hip!=INVALID_JOINT ) victim.GetJointWorldTransform(hip,gameLocal.time,seam,rot);
		SpillOrgans(victim,seam+idVec3(0,0,2),victim.GetRenderEntity()->axis[0]);
		if ( gameLocal.world ) {
			gameLocal.world->QueueGoreCue(seam,idWorldspawn::GORE_BURST);
			gameLocal.world->SprayBlood(&victim,seam,side,idWorldspawn::SEVER_SPRAY);
			gameLocal.world->PoolBlood(seam,victim.GetPhysics()->GetGravityNormal(),24.f,victim.entityNumber,96.f);
		}
		ApplyAppearance(&victim);
		return;
	}
	const bool vertical=axe==2;
	const char *cut=vertical?"axeVertical":axe>0?"axeRight":axe<0?"axeLeft":"mesh";
	if ( !profile->FindKey(cut) ) return;
	idRenderModel *mesh = renderModelManager->CheckModel(profile->GetString(cut));
	if ( !mesh || mesh->IsDefaultModel() ) return;
	idCorpsePiece *lower = static_cast<idCorpsePiece *>(gameLocal.SpawnEntityType(idCorpsePiece::Type));
	if ( !lower ) return;
	const int part = MODEL_IMP_WAIST | (vertical ? MODEL_AXE_VERTICAL | (old & MODEL_AXE_RIGHT) : (old & MODEL_IMP_LEGS));
	if ( !lower->Init(&victim, mesh, part, side, false) ) { delete lower; return; }
	InheritBurn(victim,*lower);
	const int desk = victim.spawnArgs.GetInt( "reprisal_test_desk" );
	if ( desk ) lower->spawnArgs.SetInt( "reprisal_test_desk", desk );
	idPhysics *physics = lower->GetPhysics();
	const idVec3 up = -physics->GetGravityNormal();
	const idVec3 cutSide=vertical ? -victim.GetRenderEntity()->axis[1] : side;
	idVec3 outward = cutSide - up * (up * cutSide);
	if ( outward.Normalize() < .01f ) outward = up.ToMat3()[1];
	// A killing blow can put the ragdoll pelvis above 1200 units/s for
	// one frame. Do not copy that impulse a second time into the legs.
	idVec3 carry = physics->GetLinearVelocity();
	if ( axe ) carry.Truncate(80.f);
	physics->SetLinearVelocity(carry + outward * 68.0f + up * 18.0f);
	// Add to the shape-aware tipping velocity instead of overwriting it.
	physics->SetAngularVelocity(physics->GetAngularVelocity() + up.Cross(outward)*1.6f);
	if ( axe ) {
		// The halves immediately separate, so track two independent cut
		// points. The frozen pose is already centered on the lower rigid body.
		// Match the diagonal mesh plane generated by corpse_meshes.py.
		if ( gameLocal.world && g_bloodEffects.GetBool() && g_decals.GetBool() && !gameLocal.isMultiplayer ) {
			idAnimator *rig = victim.GetAnimator();
			const bool heavy = rig->GetJointHandle("spine_1") != INVALID_JOINT;
			const jointHandle_t hip = rig->GetJointHandle(heavy ? "spine_1" : "Waist");
			const jointHandle_t spine = rig->GetJointHandle(heavy ? "spine_4" : "Chest");
			const renderEntity_t &pose = *lower->GetRenderEntity();
			if ( pose.joints && hip >= 0 && hip < pose.numJoints && spine >= 0 && spine < pose.numJoints ) {
				const idVec3 pelvis = pose.joints[hip].ToVec3();
				const idJointMat &chest = pose.joints[spine];
				idVec3 rise = chest.ToVec3() - pelvis;
				const float length = rise.Normalize();
				const idVec3 seam = pelvis + rise * Max(4.5f,length*.84f);
				lower->spawnArgs.SetVector("reprisal_piece_outlet",seam);
				victim.TrackWaistPool(spine,(seam-chest.ToVec3()) * chest.ToMat3().Transpose());
			}
			lower->spawnArgs.SetBool("reprisal_split_waist",true);
			lower->PostEventMS(&EV_PiecePool,700,0);
		}
		victim.spawnArgs.Set("reprisal_axe_plane",cut);
		if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Axe split %s %s\n",victim.GetName(),cut);
	}
	if ( vertical ) {
		// Separate faces have a different skeleton. Fragment those at the
		// head, while integrated skulls follow both halves of the cut mesh.
		if ( victim.CorpseHead() && !(old & HEAD) ) {
			const idVec3 face=victim.CorpseHead()->GetPhysics()->GetAbsBounds().GetCenter();
			ThrowFragments(face,up,carry,102.f,6,HEAD_TISSUE,false,victim.entityNumber^882);
			EmitDrops("reprisal_headshot_crown",face,up,victim.entityNumber);
		}
		victim.StopSound(SND_CHANNEL_VOICE,false);
	}
	victim.spawnArgs.SetInt(MASK_KEY, old | MODEL_IMP_WAIST | (vertical ? MODEL_AXE_VERTICAL | MODEL_AXE_RIGHT | HEAD : MODEL_IMP_LEGS));
	const jointHandle_t waist=victim.GetAnimator()->GetJointHandle("Waist");
	idVec3 gut; idMat3 gutAxis;
	if ( waist!=INVALID_JOINT && victim.GetJointWorldTransform(waist,gameLocal.time,gut,gutAxis) ) {
		const idVec3 front=victim.GetRenderEntity()->axis[0];
		SpillOrgans(victim,gut+up*2.f+front*4.f,front);
		if ( gameLocal.world ) gameLocal.world->BloodChains(victim,*lower,waist,gut+up*(vertical?7.f:2.f)+front*2.35f,vertical);
	}
	if ( gameLocal.world ) gameLocal.world->QueueGoreCue(physics->GetAbsBounds().GetCenter(), idWorldspawn::GORE_BURST);
	ApplyAppearance(&victim);
	if ( victim.IsActiveAF() ) {
		// The torso must clear the severed pelvis before it can rest on it.
		// Move the entire articulated figure together, preserving its joint velocities.
		idPhysics_AF *rag = victim.GetAFPhysics();
		for ( int i=0; i<rag->GetNumBodies(); ++i ) {
			rag->SetLinearVelocity(rag->GetLinearVelocity(i) - outward*65.0f + up*16.0f,i);
		}
		rag->WakeUnsupportedCorpse();
	}
	if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Saw waist separated %s piece %d\n", victim.GetName(), lower->entityNumber);
}


// Preserve the animated hand-off to physics. Only change the damaged skin,
// leaving the pinned flame event in charge of the cooling phase.
void CharDragonVictim( idAI &body ) {
	const int grade = DragonBurnGrade(gameLocal.time - body.spawnArgs.GetInt("reprisal_dragon_hit"));
	if ( grade < 1 || grade <= body.spawnArgs.GetInt("reprisal_burn_grade") ||
	     !g_bloodEffects.GetBool() || !body.IsActiveAF() || body.IsHidden() ||
	     idAI::UsesRetailDeath(&body) || !body.KeepsCorpse() ) return;
	SetBurnGrade(body,grade);
	renderEntity_t &render = *body.GetRenderEntity();
	if ( (render.burnedParts & MODEL_BURN_TORSO) || !Profile(&body) ) return;
	render.burnedParts |= MODEL_BURN_TORSO;
	body.spawnArgs.SetInt("reprisal_burn_parts",render.burnedParts);
	if ( render.chestWound.radius > 0 ) {
		render.chestWound.charred = true;
		body.spawnArgs.SetBool("reprisal_chest_charred",true);
	}
	if ( render.bellyWound.radius > 0 ) {
		render.bellyWound.charred = true;
		body.spawnArgs.SetBool("reprisal_belly_charred",true);
	}
	ApplyAppearance(&body);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Dragon ragdoll %s burn=%d\n",body.GetName(),render.burnedParts);
}

void BurnCrushedBody( idEntity &body ) {
	if ( body.IsHidden() ) return;
	if ( !body.GetRenderEntity()->burnedParts ) QueueCrushImpact(body);
	const float rate = gameRenderWorld->CorpseBurnRate( body.GetModelDefHandle() );
	idCrushedRemains::Capture( body, true, rate );
	for ( idEntity *part = body.GetNextTeamEntity(); part; part = part->GetNextTeamEntity() ) {
		if ( part->GetBindMaster() == &body ) idCrushedRemains::Capture( *part, false, rate );
	}
}

void SmolderScrap( idEntity &piece ) {
	int until;
	if ( !piece.spawnArgs.GetInt("reprisal_hot_scrap","0",until) ) return;
	const int now=gameLocal.time;
	if ( now>=until ) {
		piece.spawnArgs.Delete("reprisal_hot_scrap");
		piece.spawnArgs.Delete("reprisal_scrap_tick");
		return;
	}
	if ( now<piece.spawnArgs.GetInt("reprisal_scrap_tick") ) return;
	piece.spawnArgs.SetInt("reprisal_scrap_tick",now+218);
	idPlayer *local=gameLocal.GetLocalPlayer();
	const idVec3 &p=piece.GetPhysics()->GetOrigin();
	if ( !local || piece.IsHidden() || (p-local->GetPhysics()->GetOrigin()).LengthSqr()>Square(850.f) ) return;
	const idDeclParticle *smoke=static_cast<const idDeclParticle *>(declManager->FindType(DECL_PARTICLE,"reprisal_phase_smoke",false));
	if ( smoke ) gameLocal.smokeParticles->EmitSmoke(smoke,now,idRandom(piece.entityNumber+now).RandomFloat(),p,mat3_identity);
}

void DropLauncher( idAFEntity_Base *body, int bit, const idVec3 &dir ) {
	idDict args;
	args.SetBool( "remake_launcher_debris", true );
	args.SetInt( "reprisal_hot_scrap", gameLocal.time+2260 );
	idCorpsePiece *piece = static_cast<idCorpsePiece *>( gameLocal.SpawnEntityType( idCorpsePiece::Type, &args ) );
	if ( !piece ) return;
	if ( !piece->Init( body, body->GetAnimator()->ModelHandle(), bit, dir, true ) ) { delete piece; return; }
	piece->PostEventMS( &EV_Remove, 3000 );
}

bool IsDetachedLimb( const idEntity *entity ) {
	return entity && entity->IsType( idCorpsePiece::Type ) && entity->spawnArgs.GetBool( "remakeCorpse" );
}

bool IsLooseFlesh( const idEntity *entity ) {
	return IsDetachedLimb( entity ) ||
	       ( entity->IsType( idDebris::Type ) && entity->spawnArgs.GetBool( "reprisal_flesh_fragment" ) );
}

void PushLimbAtContact( idEntity &piece, const idVec3 &contact, const idVec3 &deltaVelocity ) {
	idPhysics *physics = piece.GetPhysics();
	const idVec3 impulse = physics->GetMass() * deltaVelocity;
	impactInfo_t impact;
	physics->GetImpactInfo( 0, contact, &impact );
	idVec3 lever = impact.position;
	idVec3 spinAxis = impact.invInertiaTensor * lever.Cross( impulse );
	const float spin = spinAxis.Normalize();
	if ( spin > 0.001f ) {
		// Accumulating off-center pellets can otherwise spin a small limb too fast to follow.
		const float remaining = Max( 0.0f, 10.0f - physics->GetAngularVelocity() * spinAxis );
		if ( spin > remaining ) lever *= remaining / spin;
	}
	physics->ApplyImpulse( 0, contact - impact.position + lever, impulse );
}

float BlastExposure( const idVec3 &origin, float radius, const idVec3 &center, const idEntity *ignore ) {
	const float distanceSquared = (center - origin).LengthSqr();
	if ( radius <= 0.0f || distanceSquared >= radius * radius ) return 0.0f;
	trace_t cover;
	if ( gameLocal.clip.TracePoint( cover, origin, center, CONTENTS_SOLID, ignore ) ) return 0.0f;
	return 1.0f - idMath::Sqrt( distanceSquared ) / radius;
}

void PushBlastPieces( const idVec3 &origin, float radius, float speed, const idEntity *ignore ) {
	if ( speed <= 0.0f || radius <= 0.0f ) return;
	SpentCasings::WakeFleshFragments( origin, radius );

	// Zero-content flesh chips deliberately do not collide with actors or bullets.
	// Visit their entities and the limbs once, after any damage-induced separations.
	for ( idEntity *piece = gameLocal.spawnedEntities.Next(); piece; piece = piece->spawnNode.Next() ) {
		if ( piece == ignore || !IsLooseFlesh( piece ) || piece->IsHidden() ) continue;
		// Direct damage and its radius push run in the same game tick.
		if ( piece->spawnArgs.GetInt("reprisal_fall_time","-1")==gameLocal.time ||
		     piece->spawnArgs.GetInt("reprisal_remnant_time","-1")==gameLocal.time ) continue;
		idPhysics *physics = piece->GetPhysics();
		const idVec3 center = physics->GetOrigin() + physics->GetBounds().GetCenter() * physics->GetAxis();
		const float exposure = BlastExposure( origin, radius, center, piece );
		if ( exposure <= 0.0f ) continue;

		idVec3 dir = center - origin;
		const idVec3 up = -physics->GetGravityNormal();
		if ( dir.Normalize() < 0.01f ) dir = up.LengthSqr() > 0.0f ? up : idVec3( 0, 0, 1 );
		if ( dir * up > -0.5f ) dir += 0.65f * up;
		dir.Normalize();
		const float radiusOfPiece=physics->GetBounds().GetRadius(physics->GetBounds().GetCenter());
		const float transfer=radiusOfPiece>=5 && exposure>.33f ? 1.17f:1.f;
		const idVec3 impulse = dir * ( physics->GetMass() * speed * exposure * transfer );
		if ( transfer>1 && speed>85 && !piece->spawnArgs.GetInt("reprisal_burn_grade") )
			piece->spawnArgs.SetBool("reprisal_fragment_wet",true);

		// Strike off center for a tumble, limiting the induced angular speed on tiny chips.
		impactInfo_t impact;
		physics->GetImpactInfo( 0, center, &impact );
		idVec3 side, across;
		dir.NormalVectors( side, across );
		const float arm = Min( 5.0f, physics->GetBounds().GetRadius( physics->GetBounds().GetCenter() ) * 0.3f );
		idVec3 offset = (piece->entityNumber & 1 ? side : -side) * arm;
		const float spin = (impact.invInertiaTensor * offset.Cross( impulse )).Length();
		if ( spin > 10.0f ) offset *= 10.0f / spin;
		physics->ApplyImpulse( 0, center - impact.position + offset, impulse );
	}
}

bool AcceptsDamage( idEntity *target ) {
	if ( target && target->IsType( idCorpsePiece::Type ) && !target->IsHidden() && CoopScenery::Gore() &&
	     g_bloodEffects.GetBool() && target->spawnArgs.GetBool( "remakeCorpse" ) ) return true;
	idAFEntity_Base *body = Corpse( target );
	return body && Profile( body );
}

static bool MancubusModel( idAFEntity_Base &body ) {
	idAnimator *anim = body.GetAnimator();
	const idRenderModel *model = anim ? anim->ModelHandle() : NULL;
	return model && !idStr::IcmpPath( model->Name(), "models/md5/monsters/mancubus/james/mancubus.md5mesh" );
}

static const int cannonBreakDamage = 120;

static float CannonSoot( int lost ) {
	// Visible on the first hit. Retain the metal relief even at failure.
	return lost > 0 ? 0.36f + 0.45f * Min( lost, cannonBreakDamage ) / cannonBreakDamage : 0.0f;
}

static bool ReadCannonWear( idAFEntity_Base &body ) {
	if ( !MancubusModel( body ) ) return false;
	const idDict &args = body.spawnArgs;
	const char *broken = args.GetString( "reprisal_broken_cannon" );
	const int left = !idStr::Icmp( broken, "Lmissile" ) ? cannonBreakDamage : args.GetInt( "reprisal_limb_damage_2" );
	const int right = !idStr::Icmp( broken, "Rmissile" ) ? cannonBreakDamage : args.GetInt( "reprisal_limb_damage_4" );
	renderEntity_t &render = *body.GetRenderEntity();
	render.shaderParms[SHADERPARM_MD5_WEAR_LEFT] = CannonSoot( left );
	render.shaderParms[SHADERPARM_MD5_WEAR_RIGHT] = CannonSoot( right );
	return left > 0 || right > 0;
}

static idRenderModel *CappedHeadModel(idRenderModel *original);
static void SpillOrgans( idAFEntity_Base &body, const idVec3 &point, const idVec3 &outward );
static bool TravellingPart(int bit) { return bit==MODEL_IMP_WAIST || bit<=SECOND_HEAD || (bit>=FIRST_DISTAL && bit<=LAST_DISTAL); }
// Only server rigid bodies drive the transforms transmitted with the parent AI.
void CoopPieces(idAI &actor,int added,const idVec3 &direction) {
	if(!g_bloodEffects.GetBool() || !added || actor.IsHidden())return;
	const idDict *profile=Profile(&actor);
	if(!profile)return;
	idRenderModel *mesh=renderModelManager->CheckModel(profile->GetString("mesh"));
	if(!mesh || mesh->IsDefaultModel())return;
	actor.UpdateVisuals();
	for(int bit=1;bit<=MODEL_IMP_WAIST;bit<<=1){
		const bool waist=bit==MODEL_IMP_WAIST;
		if(!(added&bit) || !TravellingPart(bit) || (!waist && !profile->FindKey(va("root%d",bit))))continue;
		const int parent=profile->GetInt(va("parent%d",bit));
		if(parent && (actor.spawnArgs.GetInt(MASK_KEY)&parent))continue;
		idDict args;args.SetBool("clientside",true);
		idCorpsePiece *piece=static_cast<idCorpsePiece*>(gameLocal.SpawnEntityType(idCorpsePiece::Type,&args,true));
		if(!piece)continue;
		piece->fl.coopNetworkSync=false;
		piece->allowClientsideThink=true;
		idAFAttachment *head=bit==HEAD?actor.CorpseHead():NULL;
		idEntity *source=head?static_cast<idEntity*>(head):&actor;
		idRenderModel *pieceMesh=head?CappedHeadModel(head->GetAnimator()->ModelHandle()):mesh;
		if(waist){
			const int plane=AxePlane(actor);
			idRenderModel *cut=plane?renderModelManager->CheckModel(profile->GetString(axePlanes[plane])):NULL;
			if(cut && !cut->IsDefaultModel())pieceMesh=cut;
		}
		const int lost=waist?actor.spawnArgs.GetInt("coop_waist_side"):0;
		int pieceMask=head?0:waist?MODEL_IMP_WAIST|(AxePlane(actor)==AXE_VERTICAL_CUT?MODEL_AXE_VERTICAL:0)|lost:bit|(actor.spawnArgs.GetInt(MASK_KEY)&profile->GetInt(va("child%d",bit)));
		if(!piece->Init(source,pieceMesh,pieceMask,direction,true)){
			delete piece;continue;
		}
		actor.spawnArgs.SetInt(va("coop_piece_%d",bit),gameLocal.GetSpawnId(piece));
		piece->spawnArgs.SetBool("coop_live_piece",true);
		piece->GetPhysics()->SetContents(gameLocal.isServer?CONTENTS_CORPSE:0);
		piece->GetPhysics()->SetLinearVelocity(direction*115.f+idVec3(0,0,85));
		piece->GetPhysics()->SetAngularVelocity(idVec3(3,4,bit&10?5:-5));
		// The server retires pieces through the bounded remains queue.
#ifdef COOP_TEST
		if(getenv("COOP_FOCUS"))gameLocal.Printf("PIECE bit=%d pos=%s\n",bit,piece->GetPhysics()->GetOrigin().ToString());
#endif
	}
}

static idEntity *CoopPiece(const idAI &actor,int bit){
	idEntityPtr<idEntity> ref;
	if(!ref.SetSpawnId(actor.spawnArgs.GetInt(va("coop_piece_%d",bit))))return NULL;
	idEntity *e=ref.GetEntity();
	return e && e->IsType(idCorpsePiece::Type)?e:NULL;
}

void ReleasePieces(idAI &actor){
	for(int bit=1;bit<=MODEL_IMP_WAIST;bit<<=1){
		if(!(actor.spawnArgs.GetInt(MASK_KEY)&bit))continue;
		if(idEntity *e=CoopPiece(actor,bit))e->PostEventMS(&EV_Remove,0);
		actor.spawnArgs.Delete(va("coop_piece_%d",bit));
	}
}
void WritePieces(const idAI &actor,idBitMsgDelta &msg){
	const int cuts=actor.spawnArgs.GetInt(MASK_KEY);
	for(int bit=1;bit<=MODEL_IMP_WAIST;bit<<=1){
		if(!(cuts&bit) || !TravellingPart(bit))continue;
		idEntity *piece=CoopPiece(actor,bit);
		if(bit==MODEL_IMP_WAIST){
			msg.WriteBits(AxePlane(actor),2);
			msg.WriteInt(actor.spawnArgs.GetInt("coop_waist_side"));
		}
		msg.WriteBits(piece!=NULL,1);
		if(!piece)continue;
		const idVec3 p=piece->GetPhysics()->GetOrigin();
		const idCQuat q=piece->GetPhysics()->GetAxis().ToCQuat();
		for(int j=0;j<3;j++)msg.WriteFloat(p[j]);
		for(int j=0;j<3;j++)msg.WriteFloat(q[j]);
#ifdef COOP_TEST
		if(getenv("COOP_FOCUS") && !(gameLocal.framenum%30))gameLocal.Printf("POSE bit=%d pos=%s\n",bit,p.ToString());
#endif
	}
}
// The retained stump bleeds on the client that sees the fresh cut.
static void ClientCut(idAI &actor,int bit,const idVec3 &dir,idEntity *piece) {
	const idDict *profile=Profile(&actor);
	if(!profile || !g_bloodEffects.GetBool() || bit==MODEL_IMP_WAIST)return;
	const jointHandle_t root=actor.GetAnimator()->GetJointHandle(profile->GetString(va("root%d",bit)));
	idVec3 cut;idMat3 axis;
	if(root==INVALID_JOINT || !actor.GetJointWorldTransform(root,gameLocal.time,cut,axis))return;
	actor.BleedFromSever(bit,root,cut,dir);
	if(!piece)return;
	piece->StartSeverSpray(cut,dir);
	piece->PostEventMS(&EV_PiecePool,700,0);
}
void ReadPieces(idAI &actor,const idBitMsgDelta &msg,int added,const idVec3 &dir){
	const int cuts=actor.spawnArgs.GetInt(MASK_KEY);
	// The far half of an upright cut keeps its own arm and leg. Nothing bleeds there.
	if(cuts&MODEL_AXE_VERTICAL)added&=~(MODEL_AXE_RIGHT|HEAD);
	for(int bit=1;bit<=MODEL_IMP_WAIST;bit<<=1){
		if(!(cuts&bit) || !TravellingPart(bit))continue;
		if(bit==MODEL_IMP_WAIST){
			const int plane=msg.ReadBits(2),side=msg.ReadInt();
			actor.spawnArgs.SetInt("coop_waist_side",side);
			if(plane!=AxePlane(actor)){
				actor.spawnArgs.Set("reprisal_axe_plane",axePlanes[plane]);
				if(g_bloodEffects.GetBool())ApplyAppearance(&actor);
			}
		}
		if(!msg.ReadBits(1)){
			if(idEntity *e=CoopPiece(actor,bit))e->PostEventMS(&EV_Remove,0);
			if(added&bit)ClientCut(actor,bit,dir,NULL);
			continue;
		}
		idVec3 p;idCQuat q;
		for(int j=0;j<3;j++)p[j]=msg.ReadFloat();
		for(int j=0;j<3;j++)q[j]=msg.ReadFloat();
		if(!CoopPiece(actor,bit) && !actor.IsHidden())CoopPieces(actor,bit,dir);
		if(idEntity *piece=CoopPiece(actor,bit)){
			static_cast<idCorpsePiece*>(piece)->NetPose(p,q.ToMat3());
			if(added&bit)ClientCut(actor,bit,dir,piece);
#ifdef COOP_TEST
			if(getenv("COOP_FOCUS") && !(gameLocal.framenum%30))gameLocal.Printf("POSE bit=%d pos=%s\n",bit,piece->GetPhysics()->GetOrigin().ToString());
#endif
		}
	}
}

// Client: rebuild the visible wounds from the keys of the server.
void ShowWounds( idAI &actor ) {
	if ( !g_bloodEffects.GetBool() ) return;
	const int sealed = actor.spawnArgs.GetInt("reprisal_sealed_stumps") & actor.spawnArgs.GetInt("reprisal_stump_active");
	for ( int bits = sealed; bits; bits &= bits-1 ) actor.CauterizeStump(bits & -bits);
	ReadChestWound(actor.spawnArgs,*actor.GetRenderEntity());
	if ( idAFAttachment *head=actor.CorpseHead() ) {
		ReadChestWound(head->spawnArgs,*head->GetRenderEntity());
		head->UpdateVisuals();
	}
	ApplyAppearance(&actor);
	actor.UpdateVisuals();
}

void ApplyAppearance( idAFEntity_Base *body ) {
	if ( body->spawnArgs.MatchPrefix("reprisal_chest_") || body->spawnArgs.MatchPrefix("reprisal_belly_") ||
	     body->spawnArgs.MatchPrefix("reprisal_burn_") ) CoopScenery::Wounds( body );
	const int mask = body->spawnArgs.GetInt( MASK_KEY );
	const bool worn = ReadCannonWear( *body );
	body->GetRenderEntity()->hangingParts=body->spawnArgs.GetInt("reprisal_hanging");
	if ( !mask && !worn && !body->GetRenderEntity()->hangingParts && !body->GetRenderEntity()->HasTorsoWound() && !body->GetRenderEntity()->burnedParts ) return;
	const idDict *profile = Profile( body );
	if ( !profile ) return;
	const char *choice=body->spawnArgs.GetString("reprisal_axe_plane","mesh");
	idRenderModel *model = renderModelManager->CheckModel( profile->GetString( choice, profile->GetString("mesh") ) );
	if ( !model || model->IsDefaultModel() || model->NumJoints() != body->GetAnimator()->NumJoints() ) {
		body->UpdateVisuals();
		body->Present();
		return;
	}
	body->GetRenderEntity()->hModel = model;
	int visibleCuts = mask;
	if ( profile->GetBool( "launcherParts" ) ) {
		if ( body->spawnArgs.GetInt("remake_launcher_left_hp", "1") <= 0 ) visibleCuts |= 1;
		if ( body->spawnArgs.GetInt("remake_launcher_right_hp", "1") <= 0 ) visibleCuts |= 2;
	}
	body->GetRenderEntity()->shaderParms[SHADERPARM_MD5_CORPSE_PARTS] = visibleCuts;
	if ( body->GetRenderEntity()->blood ) body->SetModelBlood( body->GetRenderEntity()->blood );
	if ( ((mask & HEAD) || (body->GetRenderEntity()->burnedParts & MODEL_BURN_FRAME)) && body->CorpseHead() ) body->CorpseHead()->Hide();
	if ( mask ) {
		int missing = mask;
		for ( int child = FIRST_DISTAL; child <= LAST_DISTAL; child <<= 1 ) {
			if ( mask & profile->GetInt( va( "parent%d", child ) ) ) missing |= child;
		}
		DisableMissingBodies( body, *profile, missing );
	}
	body->UpdateVisuals();
	body->Present();
}

static idRenderModel *CappedHeadModel( idRenderModel *original ) {
	if ( !original || idStr::Icmpn(original->Name(), "models/md5/", 11) ) return original;
	const idDict *profile = gameLocal.FindEntityDefDict( va("remake_gore/%s", original->Name()), false );
	if ( !profile ) return original;
	idRenderModel *capped = renderModelManager->CheckModel( profile->GetString("mesh") );
	return capped && !capped->IsDefaultModel() && capped->NumJoints() == original->NumJoints() ? capped : original;
}

// Two independent contact sites stay in joint space across a pose change.
// Damage, headshot multipliers and the existing sever thresholds stay in charge.
void CranialContact( idAFEntity_Base &body, int part, const idVec3 &point, const idVec3 &dir, int damage ) {
	if ( !part && g_goreExtras.GetBool() && g_bloodEffects.GetBool() && CoopScenery::GoreRules() &&
	     damage>0 && body.GetAnimator() && body.GetModelDefHandle()>=0 && body.health>0 ) {
		const idDict *map=Profile(&body);
		if ( !map || map->GetBool("launcherParts") || body.GetRenderEntity()->skull[1].stage>=4 ) return;
		modelTrace_t sample;
		if ( !gameRenderWorld->ModelTrace(sample,body.GetModelDefHandle(),point-dir*13,point+dir*20,0) ||
		     sample.jointNumber<0 || sample.jointNumber>=body.GetAnimator()->NumJoints() ) return;
		part=map->GetInt(body.GetAnimator()->GetJointName(static_cast<jointHandle_t>(sample.jointNumber)));
		if ( part==HEAD || part==SECOND_HEAD ) return;
	}
	const bool limb=part==2 || part==4 || part==8 || part==16 || (part>=FIRST_DISTAL && part<=(1<<19));
	if ( limb && (damage<3 || body.spawnArgs.FindKey("reprisal_pinky_oil_damaged") ||
	     !idStr::Icmp(body.GetEntityDefName(),"monster_demon_mancubus") || !idStr::Icmp(body.GetEntityDefName(),"monster_demon_pinky")) ) return;
	if ( (body.spawnArgs.GetInt("reprisal_hanging")&part) || damage<=0 || (!limb && part!=HEAD && part!=SECOND_HEAD) || body.IsHidden() || !g_goreExtras.GetBool() ||
	     !g_bloodEffects.GetBool() || !CoopScenery::GoreRules() || (body.spawnArgs.GetInt(MASK_KEY)&part) ) return;
	idAnimatedEntity *skin=part==HEAD && body.CorpseHead() ? static_cast<idAnimatedEntity*>(body.CorpseHead()) : &body;
	if ( skin->IsHidden() || skin->GetModelDefHandle()<0 || skin->GetRenderEntity()->burnedParts &
	     (MODEL_BURN_INTEGRATED_HEAD|MODEL_BURN_SEPARATE_HEAD) ) return;
	renderEntity_t &render=*skin->GetRenderEntity();
	if ( render.skull[0].stage>=4 && render.skull[1].stage>=4 ) return;
	idVec3 aim=dir;
	if ( aim.Normalize()<.01f ) return;
	modelTrace_t sample;
	if ( !gameRenderWorld->ModelTrace(sample,skin->GetModelDefHandle(),point-aim*13,point+aim*20,0) ||
	     (sample.point-point).LengthSqr()>Square(19.f) ) return;
	int joint=sample.jointNumber;
	if ( joint<0 || joint>=skin->GetAnimator()->NumJoints() ) return;
	if ( skin==&body ) {
		const idDict *map=Profile(&body);
		if ( !map || map->GetInt(skin->GetAnimator()->GetJointName(static_cast<jointHandle_t>(joint)))!=part ) return;
	}
	idVec3 origin;
	idMat3 orientation;
	const idVec3 outward=sample.normal*aim>0 ? -sample.normal : sample.normal;
	int slot=-1;
	for ( int i=0;i<2;++i ) {
		const renderSkullCut_t &prev=render.skull[i];
		if ( !prev.stage ) { if ( slot<0 ) slot=i; continue; }
		if ( prev.part!=part || !skin->GetJointWorldTransform(static_cast<jointHandle_t>(prev.joint),gameLocal.time,origin,orientation) ) continue;
		if ( (origin+prev.point*orientation-sample.point).LengthSqr()<Square(4.5f) &&
		      ( (prev.normal*orientation)*outward>.15f || (prev.normal*orientation)*aim<-.4f ) ) { slot=i; break; }
	}
	if ( slot<0 || !skin->GetJointWorldTransform(static_cast<jointHandle_t>(joint),gameLocal.time,origin,orientation) ) return;
	renderSkullCut_t &target=render.skull[slot];
	if ( target.stage>=4 ) return;
	const idStr key=va("reprisal_skull%d_",slot);
	if ( !target.stage ) {
		target.joint=joint;
		target.part=part;
		target.point=(sample.point-origin)*orientation.Transpose();
		target.normal=outward*orientation.Transpose();
		skin->spawnArgs.SetVector(key+"point",target.point);
		skin->spawnArgs.SetVector(key+"normal",target.normal);
		skin->spawnArgs.SetInt(key+"part",target.part);
		skin->spawnArgs.SetInt(key+"joint",joint);
	}
	const int sum=Min(30,skin->spawnArgs.GetInt(key+"damage")+Min(25,damage));
	skin->spawnArgs.SetInt(key+"damage",sum);
	const idStr struck=skin->GetAnimator()->GetJointName(static_cast<jointHandle_t>(joint));
	bool jaw=struck.Find("jaw",false)>=0 || struck.Find("chin",false)>=0 || struck.Find("teeth",false)>=0;
	const char *script=body.spawnArgs.GetString("scriptobject");
	const bool faceShot=!limb && (!idStr::Icmp(script,"monster_demon_imp") || !idStr::Icmpn(script,"monster_zombie",14) ||
		!idStr::Icmpn(body.GetEntityDefName(),"monster_zsec_",13));
	// Use a local head-to-neck axis on a fallen body, not the world's Z.
	// The separate zombie heads and the imp use different jaw joint names.
	idVec3 chin,neck,forehead;
	auto bone = [](idAnimatedEntity &model,const char *name,idVec3 &p) {
		const jointHandle_t j=model.GetAnimator()->GetJointHandle(name);
		idMat3 a;
		return j>=0 && model.GetJointWorldTransform(j,gameLocal.time,p,a);
	};
	idVec3 vertical(0,0,1);
	if ( !limb && bone(body,"Head",forehead) && bone(body,"Neck",neck) ) {
		vertical=forehead-neck;
		if ( vertical.Normalize()<.1f ) vertical.Set(0,0,1);
	}
	const bool hasHinge=!limb && (bone(*skin,"Jaw",chin) || bone(*skin,"Jaw1",chin) ||
		bone(*skin,"Chin",chin) || bone(*skin,"LowerJaw",chin));
	if ( hasHinge ) {
		const idVec3 delta=sample.point-chin;
		jaw=jaw || (delta.LengthSqr()<Square(6.3f) && delta*vertical<1.38f && delta*vertical>-3.8f);
	} else if ( faceShot && bone(body,"Head",forehead) ) {
		const idVec3 delta=sample.point-forehead;
		jaw=jaw || (delta.LengthSqr()<Square(7.5f) && delta*vertical<.8f && delta*vertical>-4.7f);
	}
	if ( aim*outward>-.17f || (!body.IsActiveAF() && aim*body.GetRenderEntity()->axis[0]>.25f) ||
	     render.skull[0].stage==4 || render.skull[1].stage==4 ) jaw=false;
	const bool sever=faceShot && jaw && sum>=12;
	const int stage=limb ? (sum>=23 || damage>=19?8:sum>=17?3:sum>=12?2:1) : sever ? 4 : (sum>=19 ? (jaw ? 4 : 5) : (sum>=15 ? 3 : (sum>=10 ? 2 : 1)));
	if ( sever ) {
		// Move the final aperture to the actual mandibular hit even
		// when an earlier grazing bullet was higher on the cheek.
		target.joint=joint;
		target.point=(sample.point-origin-vertical*.32f)*orientation.Transpose();
		target.normal=outward*orientation.Transpose();
		skin->spawnArgs.SetVector(key+"point",target.point);
		skin->spawnArgs.SetVector(key+"normal",target.normal);
		skin->spawnArgs.SetInt(key+"joint",joint);
		if ( gameLocal.world ) gameLocal.world->QueueGoreCue(sample.point,idWorldspawn::GORE_CHEST);
	}
	if ( stage==target.stage ) return;
	if ( limb || sever ) {
		if ( limb ) {
			const idRenderModel *m=skin->GetRenderEntity()->hModel;
			if ( m && m->GetJoints() && joint>=0 && joint<m->NumJoints() ) {
				const idMD5Joint *base=m->GetJoints(), *parent=base[joint].parent;
				idVec3 pivot; idMat3 t;
				if ( parent && skin->GetJointWorldTransform(static_cast<jointHandle_t>(parent-base),gameLocal.time,pivot,t) &&
				     (origin-pivot).LengthSqr()>2.f ) { vertical=origin-pivot; vertical.Normalize(); }
			}
		}
		target.lengthAxis=vertical*orientation.Transpose();
		target.opened=gameLocal.time;
		skin->spawnArgs.SetVector(key+"length",target.lengthAxis);
		skin->spawnArgs.SetInt(key+"opened",target.opened);
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Tissue stage %s part=%i level=%i points=%i\n",body.GetName(),part,stage,sum);
	target.stage=stage;
	skin->spawnArgs.SetInt(key+"stage",stage);
	CoopScenery::Wounds(&body);
	skin->UpdateVisuals();
	if ( stage>=4 ) {
		ThrowFragments(sample.point+outward,outward,vec3_origin,limb?8.f:19.f,limb?2:4,
		               limb ? (part<=4?ARM_TISSUE:LEG_TISSUE) : HEAD_TISSUE,true,body.entityNumber^gameLocal.time,
		               UNBURNT_FRAGMENT,false,-1,NULL,0,sever);
		EmitDrops("reprisal_blood_ribbon",sample.point,outward,body.entityNumber);
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Cranial %s slot=%d stage=%d joint=%d at %s\n",body.GetName(),slot,stage,target.joint,sample.point.ToString(1));
}

// These rigs have integrated faces. Their shoulder and hydraulic masks use
// the same numeric bits as ordinary limb cuts, so this site is joint-only.
void FinisherTrauma( idAI &body, int kind, const idVec3 &point, const idVec3 &aim ) {
	if ( !CoopScenery::GoreRules() || !g_goreExtras.GetBool() || !g_bloodEffects.GetBool() ||
	     body.IsHidden() || body.GetModelDefHandle()<0 ) return;
	const bool eye=kind==idAI::GLORY_EYE, jaw=kind==idAI::GLORY_PINKY;
	const bool shatter=kind==idAI::GLORY_KNEE || kind==idAI::GLORY_REVENANT;
	const jointHandle_t joint=body.GetAnimator()->GetJointHandle(shatter?"Neck":jaw?"Chin":"Head");
	idVec3 origin; idMat3 axis;
	if ( joint==INVALID_JOINT || !body.GetJointWorldTransform(joint,gameLocal.time,origin,axis) ) return;
	idVec3 outward=-aim;
	if ( outward.Normalize()<.01f ) return;
	idVec3 contact=point;
	modelTrace_t sample;
	if ( gameRenderWorld->ModelTrace(sample,body.GetModelDefHandle(),point+outward*22,point-outward*18,0) &&
	     (sample.point-point).LengthSqr()<Square(eye?5.f:14.f) ) contact=sample.point;
	renderEntity_t &r=*body.GetRenderEntity();
	const int slot=r.skull[0].stage ? 1 : 0;
	renderSkullCut_t &site=r.skull[slot];
	site.joint=joint; site.part=0;
	site.point=(contact-origin)*axis.Transpose();
	site.normal=outward*axis.Transpose();
	site.stage=shatter ? 9 : eye ? 7 : (jaw ? 6 : 5);
	if ( shatter ) {
		idVec3 head; idMat3 rot;
		const jointHandle_t skull=body.GetAnimator()->GetJointHandle("Head");
		if ( skull!=INVALID_JOINT && body.GetJointWorldTransform(skull,gameLocal.time,head,rot) ) {
			site.point=((head-origin)*.15f)*axis.Transpose();
			site.normal=site.point;
			if ( site.normal.Normalize()<.001f ) site.normal.Set(0,0,1);
		}
	}
	const idStr key=va("reprisal_skull%d_",slot);
	body.spawnArgs.SetInt(key+"joint",joint);
	body.spawnArgs.SetInt(key+"part",0);
	body.spawnArgs.SetInt(key+"stage",site.stage);
	body.spawnArgs.SetVector(key+"point",site.point);
	body.spawnArgs.SetVector(key+"normal",site.normal);
	CoopScenery::Wounds(&body);
	body.UpdateVisuals();
	if ( shatter ) {
		const idVec3 up(0,0,1);
		ThrowFragments(point,up-outward*.48f,up*66-outward*70,320.f,9,HEAD_TISSUE,false,body.entityNumber^gameLocal.time);
		ThrowFragments(point,up+outward*.3f,up*60,21.f,5,HEAD_TISSUE,true,gameLocal.time^0x3591);
	} else ThrowFragments(contact+outward,outward,vec3_origin,jaw?105.f:35.f,eye?4:7,HEAD_TISSUE,true,body.entityNumber^gameLocal.time);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Finisher trauma %s stage %d at %s\n",body.GetName(),site.stage,contact.ToString(1));
}

static void ResetCranial( idEntity &entity, int part ) {
	for ( int i=0;i<2;++i ) {
		renderSkullCut_t &cut=entity.GetRenderEntity()->skull[i];
		if ( !cut.stage || (part && part!=cut.part) ) continue;
		cut=renderSkullCut_t();
		const idStr prefix=va("reprisal_skull%d_",i);
		while ( const idKeyValue *entry=entity.spawnArgs.MatchPrefix(prefix) ) entity.spawnArgs.Delete(entry->GetKey());
		entity.UpdateVisuals();
	}
}

static bool BallisticLimbShot( const char *damageName ) {
	return damageName && ( ShotgunDamage( damageName ) || !idStr::Icmpn( damageName, "damage_bullet_", 14 ) );
}

// Use one cut per limb. A shot anywhere on that limb can finish the tear.
static int HangingSite( const idAFEntity_Base &body, const idDict &profile, int upper ) {
	if ( upper==HEAD && profile.GetBool("integratedHead") ) return body.spawnArgs.GetInt("reprisal_hanging")&HEAD;
	if ( upper!=2 && upper!=4 && upper!=8 && upper!=16 ) return 0;
	return body.spawnArgs.GetInt("reprisal_hanging")&(upper|profile.GetInt(va("child%d",upper)));
}

static void PartialTear( idAFEntity_Base &body, const idDict &profile, int bit, int upper, const idVec3 &dir ) {
	if ( !g_goreExtras.GetBool() || !g_bloodEffects.GetBool() || !upper || HangingSite(body,profile,upper) ||
	     profile.GetBool("launcherParts") || MancubusModel(body) || pinkyLegs::IsLeg(body,upper) ||
	     (upper!=2 && upper!=4 && upper!=8 && upper!=16 &&
	      !(upper==HEAD && body.health<=0 && profile.GetBool("integratedHead") && !body.CorpseHead() &&
	        !body.spawnArgs.GetBool("boss") && !body.spawnArgs.GetInt("reprisal_gauss_dispersed"))) ) return;
	const jointHandle_t id=body.GetAnimator()->GetJointHandle(profile.GetString(va("root%d",bit)));
	idVec3 socket; idMat3 frame;
	if ( id==INVALID_JOINT || !body.GetJointWorldTransform(id,gameLocal.time,socket,frame) ) return;
	if ( bit==HEAD ) ResetCranial(body,HEAD);
	body.spawnArgs.SetInt("reprisal_hanging",body.spawnArgs.GetInt("reprisal_hanging")|bit);
	ApplyAppearance(&body);
	EmitDrops("reprisal_blood_ribbon",socket,dir,body.entityNumber^bit);
	if ( gameLocal.world ) {
		gameLocal.world->Mist(socket,dir,26);
		if ( GorePressure()==0 ) EmitDrops("reprisal_blood_ribbon",socket+idVec3(0,0,-1.7f),idVec3(0,0,-1),gameLocal.time^bit);
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Partial tear %s part %d\n",body.GetName(),bit);
}

static void Wound( idAFEntity_Base *body, const idDict &profile, int bit, float damage, const idVec3 &direction, const char *damageName, bool throwPiece = true, bool forceSever = false, bool crushHead = false, const idVec3 *contact = NULL, idCorpsePiece **held = NULL ) {
	if ( !bit || ( damage <= 0.0f && !forceSever ) ) return;
	int parent = bit >= FIRST_DISTAL ? profile.GetInt( va( "parent%d", bit ) ) : 0;
	if ( parent && !BallisticLimbShot( damageName ) ) { bit = parent; parent = 0; }
	const int hanging=HangingSite(*body,profile,parent?parent:bit);
	if ( hanging && !forceSever && BallisticLimbShot(damageName) ) {
		bit=hanging;
		parent=bit>=FIRST_DISTAL ? profile.GetInt(va("parent%d",bit)) : 0;
		forceSever=true;
	}
	// Also covers legacy decapitate-on-kill defs and direct contacts without a joint.
	if ( (bit == HEAD || bit == SECOND_HEAD) &&
	     (ConventionalBlastDirect( damageName ) || ConventionalBlastSplash( damageName )) ) return;
	if ( pinkyLegs::IsLeg(*body,bit) ) {
		pinkyLegs::DamageLeg( *body, bit, damage, forceSever, direction );
		return;
	}
	const bool charred = IsThermalBreakDamage( damageName );
	if ( charred && !forceSever ) return;
	const int oldMask = body->spawnArgs.GetInt( MASK_KEY );
	if ( oldMask & (bit | parent) ) return;
	const char *jointName = profile.GetString( va( "root%d", bit ) );
	jointHandle_t root = body->GetAnimator()->GetJointHandle( jointName );
	if ( root == INVALID_JOINT ) return;
	idAFAttachment *head = bit == HEAD ? body->CorpseHead() : NULL;
	if ( bit == HEAD && !head && !profile.GetBool( "integratedHead" ) ) return;
	if ( head && ( head->IsHidden() || !idStr::Icmp( body->spawnArgs.GetString("def_head"), "head_stump" ) ) ) return;
	const idStr key = va( "remake_wound_%d", bit );
	const float total = body->spawnArgs.GetFloat( key ) + damage;
	body->spawnArgs.SetFloat( key, total );
	const char *meshName = profile.GetString( "mesh" );
	const bool demon = profile.GetBool( "limbsOnly" ) || strstr( meshName, "/imp/" ) || strstr( meshName, "/maggot3/" );
	if ( !forceSever && total < Threshold( demon, parent ? parent : bit ) ) {
		const int upper=parent?parent:bit;
		if ( body->health<=0 && damage>=16 && BallisticLimbShot(damageName) && g_goreExtras.GetBool() &&
		     !profile.GetBool("launcherParts") && (upper==2 || upper==4 || upper==8 || upper==16) ) {
			const jointHandle_t id=body->GetAnimator()->GetJointHandle(profile.GetString(va("root%d",bit)));
			idVec3 at; idMat3 m;
			if ( id!=INVALID_JOINT && body->GetJointWorldTransform(id,gameLocal.time,at,m) ) {
				CranialContact(*body,bit,contact?*contact:at,direction,Max(19,int(damage)));
				body->spawnArgs.SetInt("reprisal_fracture_part",upper==2?1:upper==4?2:upper==8?3:4);
				body->spawnArgs.SetInt("reprisal_fracture_ms",gameLocal.time);
				body->spawnArgs.SetFloat("reprisal_fracture_twist",idMath::ClampFloat(.52f,1.f,damage/33.f));
			}
		}
		if ( BallisticLimbShot(damageName) && total>=.58f*Threshold(demon,upper) )
			PartialTear(*body,profile,bit,upper,direction);
		return;
	}

	idRenderModel *model = head ? CappedHeadModel(head->GetAnimator()->ModelHandle()) : renderModelManager->CheckModel( meshName );
	if ( !model ) return;
	idVec3 dir = direction;
	if ( dir.Normalize() < .01f ) dir = -body->GetPhysics()->GetGravityNormal();
	if ( gameLocal.isMultiplayer ) {
		if ( !body->IsType(idAI::Type) ) return;
		idAI &actor=*static_cast<idAI*>(body);
		const bool neck=bit==HEAD || bit==SECOND_HEAD;
		const bool shatter=crushHead || !idStr::Icmp(damageName,"damage_reprisal_slug") ||
			(ShotgunDamage(damageName) && !parent && !(oldMask & profile.GetInt(va("child%d",bit))));
		idVec3 cut; idMat3 rot;
		if ( !body->GetJointWorldTransform(root,gameLocal.time,cut,rot) ) return;
		idVec3 center=contact && crushHead ? *contact : cut;
		const float volume=PartVolume(*body,profile,renderModelManager->CheckModel(meshName),bit,contact && crushHead ? NULL : &center);
		if ( neck || bit==2 || bit==4 || bit==8 || bit==16 ) {
			ResetCranial(*body,bit);
			if ( head ) ResetCranial(*head,bit);
		}
		if ( hanging ) body->spawnArgs.SetInt("reprisal_hanging",body->spawnArgs.GetInt("reprisal_hanging")&~hanging);
		body->spawnArgs.SetInt(MASK_KEY,oldMask|bit);
		body->spawnArgs.Delete(key);
		if ( neck && HeadMissing(body) ) body->StopSound(SND_CHANNEL_VOICE,true);
		if ( shatter ) {
			const char *rig=head ? NULL : meshName;
			ThrowFragments(center,dir,vec3_origin,Max(60.f,volume*.9f),16,FragmentRegion(bit,jointName),false,
			               body->entityNumber,UNBURNT_FRAGMENT,false,-1,rig);
			if ( gameLocal.world ) {
				gameLocal.world->QueueGoreCue(center,neck?idWorldspawn::GORE_CRUSH:idWorldspawn::GORE_SHATTER);
				gameLocal.world->Mist(center,dir,60);
			}
		} else {
			CoopPieces(actor,bit,dir);
			if ( gameLocal.world ) gameLocal.world->QueueGoreCue(cut,neck?idWorldspawn::GORE_DECAP:idWorldspawn::GORE_SEVER);
			ThrowFragments(cut,dir,vec3_origin,Max(3.f,volume*.012f),6,FragmentRegion(bit,jointName),true,body->entityNumber^bit);
		}
		EmitDrops("reprisal_blood_ribbon",cut,dir,body->entityNumber^bit);
		if ( gameLocal.world ) gameLocal.world->SprayBlood(body,cut,dir,idWorldspawn::SEVER_SPRAY);
		ApplyAppearance(body);
		return;
	}
	idCorpsePiece *piece = static_cast<idCorpsePiece *>( gameLocal.SpawnEntityType( idCorpsePiece::Type ) );
	if ( !piece ) return;
	const int pieceMask = bit | (oldMask & profile.GetInt( va( "child%d", bit ) ));
	if ( !piece->Init( head ? static_cast<idAnimatedEntity *>(head) : body, model, head ? 0 : pieceMask, dir, throwPiece ) ) {
		delete piece;
		return;
	}
	if ( held ) *held=piece;
	if ( (parent==2 || parent==4) && !idStr::Icmp(body->GetEntityDefName(),"monster_demon_mancubus") )
		piece->spawnArgs.SetInt("reprisal_hot_scrap",gameLocal.time+2390);
	// The pistol is a surface of the same mesh as the forearm. The loose limb
	// uses the stock empty-hand skin while a separate collectible pistol falls.
	if ( body->health > 0 && (bit == 4 || parent == 4) && body->IsType( idAI::Type ) && static_cast<idAI*>(body)->CanLosePistol() )
		piece->SetSkin( declManager->FindSkin( body->spawnArgs.GetString( "skin_dropDeath" ) ) );
	const int desk = body->spawnArgs.GetInt("reprisal_test_desk");
	if ( desk ) piece->spawnArgs.SetInt("reprisal_test_desk", desk);
	const int priorDistalCut = pieceMask & ~bit;
	if ( priorDistalCut ) {
		const int active = body->spawnArgs.GetInt("reprisal_stump_active");
		const int pending = body->spawnArgs.GetInt("reprisal_stump_pool_pending", va("%d",active));
		body->spawnArgs.SetInt("reprisal_stump_active", active & ~priorDistalCut);
		body->spawnArgs.SetInt("reprisal_stump_pool_pending", pending & ~priorDistalCut);
	}
	if ( bit==HEAD || bit==SECOND_HEAD || bit==2 || bit==4 || bit==8 || bit==16 ) {
		ResetCranial(*body,bit);
		if ( head ) ResetCranial(*head,bit);
	}
	if ( hanging ) {
		const int rest=body->spawnArgs.GetInt("reprisal_hanging")&~hanging;
		if ( rest ) body->spawnArgs.SetInt("reprisal_hanging",rest);
		else body->spawnArgs.Delete("reprisal_hanging");
	}
	body->spawnArgs.SetInt( MASK_KEY, oldMask | bit );
	if ( (bit==HEAD || bit==SECOND_HEAD) && HeadMissing(body) ) {
		body->StopSound(SND_CHANNEL_VOICE,false);
		if ( head ) head->StopSound(SND_CHANNEL_VOICE,false);
	}
	body->spawnArgs.Delete( key );
	ApplyAppearance( body );
	if ( body->IsActiveAF() ) body->GetAFPhysics()->WakeUnsupportedCorpse();
	if ( charred ) {
		piece->Shatter( piece->GetPhysics()->GetOrigin(), dir, damageName );
		return;
	}
	const bool slug = !idStr::Icmp( damageName, "damage_reprisal_slug" );
	const bool shattered = crushHead || slug || (ShotgunDamage( damageName ) && !parent && !priorDistalCut) ||
	                       !idStr::Icmp( damageName, "damage_reprisal_imp_orb_grip" );
	if ( shattered ) {
		// AF separation can move the skull on the fatal tick. Keep every jet,
		// fragment and the positional crunch at the tracked animation contact.
		if ( crushHead && contact ) {
			const idPhysics *physics = piece->GetPhysics();
			piece->spawnArgs.SetVector("reprisal_piece_center", (*contact - physics->GetOrigin()) * physics->GetAxis().Transpose());
		}
		if ( slug && g_debugDamage.GetBool() ) gameLocal.Printf("Slug fragments %s part=%d\n",body->GetName(),bit);
		piece->Shatter( piece->GetPhysics()->GetOrigin(), dir, damageName );
	} else {
		piece->spawnArgs.SetInt( "reprisal_piece_wet_until", gameLocal.time + 2800 );
		if ( throwPiece && !held && !profile.GetBool("launcherParts") && !pinkyLegs::IsLeg(*body,parent?parent:bit) &&
		     g_goreExtras.GetBool() && !g_performanceMode.GetBool() && GorePressure()<2 )
			piece->spawnArgs.SetInt("rp_air_tail",gameLocal.time+402);
		InheritBurn(*body,*piece);
		if ( bit != HEAD && bit != SECOND_HEAD && throwPiece && !held && damageName && g_goreExtras.GetBool() &&
		     !pinkyLegs::IsLeg(*body,parent?parent:bit) && !profile.GetBool("launcherParts") &&
		     (ConventionalBlastSplash(damageName) || ConventionalBlastDirect(damageName)) ) {
			piece->spawnArgs.SetInt("reprisal_blast_contact",gameLocal.time+980);
		}
		piece->PostEventMS( &EV_PiecePool, 700, 0 );
	}
	idVec3 cut; idMat3 axis;
	if ( body->GetJointWorldTransform( root, gameLocal.time, cut, axis ) ) {
		if ( !shattered ) {
			// Blade contact and the neck separation have different origins.
			const bool neck = bit == HEAD || bit == SECOND_HEAD;
			if ( gameLocal.world ) {
				gameLocal.world->QueueGoreCue( cut, neck ? idWorldspawn::GORE_DECAP : idWorldspawn::GORE_SEVER );
			}
			piece->StartSeverSpray( cut, dir );
			const idPhysics *physics = piece->GetPhysics();
			piece->spawnArgs.SetVector( "reprisal_piece_outlet", (cut - physics->GetOrigin()) * physics->GetAxis().Transpose() );
			if ( bit != HEAD && bit != SECOND_HEAD && !idStr::Icmpn( damageName, "damage_bullet_", 14 ) ) {
				const float volume = piece->TissueVolume();
				const float crumbs = volume * 0.012f;
				piece->spawnArgs.SetFloat( "reprisal_piece_volume", volume - crumbs );
				ThrowFragments( cut, dir, vec3_origin, crumbs, 6, FragmentRegion( bit, jointName ), true, body->entityNumber ^ bit );
				EmitDrops( "reprisal_blood_ribbon", cut, dir, body->entityNumber ^ bit );
			}
		}
		body->BleedFromSever( bit, root, cut, dir );
		axis = dir.ToMat3();
		idEntityFx::StartFx( "fx/remake_sever", &cut, &axis, NULL, false );
		if ( !shattered && gameLocal.world ) gameLocal.world->SprayBlood( body, cut, dir, idWorldspawn::SEVER_SPRAY );
	}
}

void FieldTrauma(idAI &actor,int mode) {
	if ( !actor.spawnArgs.GetInt("reprisal_test_desk") || actor.health<=0 || !g_bloodEffects.GetBool() ) return;
	const idDict *profile=Profile(&actor);
	if ( !profile ) return;
	const idVec3 dir=-actor.GetRenderEntity()->axis[0];
	if ( mode==37 ) {
		Wound(&actor,*profile,2,23,dir,"damage_bullet_machinegun");
		return;
	}
	if ( mode==36 ) {
		const jointHandle_t id=actor.GetAnimator()->GetJointHandle("Luparm");
		idVec3 at; idMat3 axis;
		if ( id>=0 && actor.GetJointWorldTransform(id,gameLocal.time,at,axis) ) {
			at.z-=4.2f;
			CranialContact(actor,2,at,dir,24);
			actor.spawnArgs.SetInt("reprisal_fracture_part",1);
			actor.spawnArgs.SetInt("reprisal_fracture_ms",gameLocal.time);
			actor.spawnArgs.SetFloat("reprisal_fracture_twist",.94f);
		}
	} else {
		const idVec3 chest=actor.GetPhysics()->GetOrigin()+idVec3(0,0,47)-dir*12;
		if ( gameLocal.world ) gameLocal.world->Mist(chest,-dir,90);
		ThrowFragments(chest,-dir,dir*105,86,8,SHARED_TISSUE,true,actor.entityNumber^gameLocal.time);
		EmitDrops("reprisal_blood_ribbon",chest,-dir,gameLocal.time);
	}
	actor.health=1;
	actor.Damage(gameLocal.world,gameLocal.world,dir,"damage_bullet_machinegun",1.f,INVALID_JOINT);
}

// One real limb throughout the rip, swing and release. A canceled grip falls free.
bool TakeImpArm( idAI &actor, idPlayer &player, int start, int strike ) {
	const idDict *profile=Profile(&actor);
	if ( !profile || !g_bloodEffects.GetBool() || !actor.health || idStr::Icmp(actor.spawnArgs.GetString("scriptobject"),"monster_demon_imp") ||
	     (actor.spawnArgs.GetInt(MASK_KEY)&(4|(1<<17))) ) return false;
	idCorpsePiece *held=NULL;
	Wound(&actor,*profile,4,0,actor.GetRenderEntity()->axis[0],"damage_reprisal_stomp",false,true,false,NULL,&held);
	if ( !held ) return false;
	held->spawnArgs.SetInt("reprisal_club_owner",gameLocal.GetSpawnId(&player));
	held->spawnArgs.SetInt("reprisal_club_start",start);
	held->spawnArgs.SetInt("reprisal_club_hit",strike);
	held->GetPhysics()->SetContents(0);
	held->GetPhysics()->PutToRest();
	held->BecomeActive(TH_THINK);
	return true;
}

bool HeadMissing( idAFEntity_Base *body ) {
	if ( body->GetRenderEntity()->skull[0].stage==9 || body->GetRenderEntity()->skull[1].stage==9 ) return true;
	if ( !idStr::Icmp(body->spawnArgs.GetString("def_head"), "head_stump") ) return true;
	const int mask = body->spawnArgs.GetInt( MASK_KEY );
	if ( !(mask & HEAD) ) return false;
	const idDict *profile = Profile( body );
	return !profile || !profile->FindKey("root32") || (mask & SECOND_HEAD) != 0;
}

bool GloryHeadPoint( idAI &actor, idVec3 &point ) {
	if ( HeadMissing(&actor) ) return false;
	if ( !idStr::Icmp(actor.spawnArgs.GetString("scriptobject"),"monster_demon_maggot") ) {
		// The sight line goes between the two heads. A mid-neck aim point
		// must follow both joints, even when they bob in opposite phases.
		idVec3 l,r; idMat3 axis;
		const jointHandle_t left = actor.GetAnimator()->GetJointHandle("Lhead");
		const jointHandle_t right = actor.GetAnimator()->GetJointHandle("Rhead");
		if ( left==INVALID_JOINT || right==INVALID_JOINT || (actor.spawnArgs.GetInt(MASK_KEY)&(HEAD|SECOND_HEAD)) ||
		     !actor.GetJointWorldTransform(left,gameLocal.time,l,axis) ||
		     !actor.GetJointWorldTransform(right,gameLocal.time,r,axis) ) return false;
		point=(l+r)*.5f+actor.GetRenderEntity()->axis[0]*2.7f;
		return true;
	}
	const idDict *profile = Profile( &actor );
	if ( !profile ) return false;
	if ( idAFAttachment *face = actor.CorpseHead() ) {
		if ( face->IsHidden() || !face->GetAnimator()->ModelHandle() ) return false;
		// The pistol guard's head mesh has geometry far outside the skull.
		// Prefer a joint on the attached face over its dynamic model bounds.
		const idVec3 anchor = face->GetRenderEntity()->origin;
		const jointHandle_t skull = face->GetAnimator()->GetJointHandle("head");
		idMat3 axis;
		if ( skull != INVALID_JOINT && face->GetJointWorldTransform(skull,gameLocal.time,point,axis) &&
		     (point-anchor).LengthSqr() < Square(16.f) && (point-anchor).LengthSqr() > Square(3.f) ) return true;
		point = anchor + actor.GetRenderEntity()->axis[0]*5.5f - actor.GetPhysics()->GetGravityNormal()*7.8f;
		return true;
	}
	// Resolve the visible head only on input, not for every actor every tick.
	idRenderModel *mesh = renderModelManager->CheckModel( profile->GetString("mesh") );
	return mesh && PartVolume(actor,*profile,mesh,HEAD,&point) > .0f;
}

// Use the struck face, never the centre of the attacker's screen. Limit
// repeated hits on the same actor and share the existing particle budget.
void ToothImpact( idEntity *surface, const idVec3 &contact, const idVec3 &dir, bool shield, bool finisher ) {
	if ( !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() || !g_goreExtras.GetBool() ||
	     !gameLocal.world || gameLocal.inCinematic ) return;
	idEntity *target=WoundBody(surface);
	if ( !target || !target->IsType(idAI::Type) || target->IsHidden() || target->health<=0 ||
	     target->spawnArgs.GetBool("boss") || !target->fl.takedamage ||
	     gameLocal.time<target->spawnArgs.GetInt("reprisal_dental_next") ) return;
	idAI &victim=*static_cast<idAI*>(target);
	const char *name=victim.GetEntityDefName();
	if ( idStr::Icmpn(name,"monster_zombie_",15) && idStr::Icmpn(name,"monster_zsec_",13) &&
	     idStr::Icmpn(name,"monster_demon_imp",17) ) return;
	idVec3 face;
	if ( !GloryHeadPoint(victim,face) ) return;
	const idVec3 up=-victim.GetPhysics()->GetGravityNormal();
	const idVec3 mouth=face-up*2.35f;
	const idVec3 offset=contact-mouth;
	// Hull hits are in front of the visible face. Test the height and
	// lateral offset as well as the distance along the striking arm.
	if ( !finisher && (offset.LengthSqr()>Square(26.f) || idMath::Fabs(offset*up)>(shield?11.f:8.f) ||
	     idMath::Fabs(offset*dir.Cross(up))>(shield?12.f:8.f) || dir*victim.GetRenderEntity()->axis[0]>.4f) ) return;
	const int count=target->spawnArgs.GetInt("reprisal_dental_hits");
	if ( count>=3 ) return;
	target->spawnArgs.SetInt("reprisal_dental_next",gameLocal.time+390);
	target->spawnArgs.SetInt("reprisal_dental_hits",count+1);
	idVec3 side=dir.Cross(up);
	if ( side.Normalize()<.1f ) side=victim.GetRenderEntity()->axis[1];
	const float sign=shield?1.f:-1.f;
	EmitDrops("reprisal_enamel",mouth-dir*2.8f,side*sign+up*.54f-dir*.26f,target->entityNumber^count);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Teeth %s shield=%d finish=%d\n",target->GetName(),shield,finisher);
}

void ReleaseGuardArmor( idAI &actor, const idVec3 &point, const idVec3 &forward ) {
	const idVec3 up(0,0,1), side(-forward.y,forward.x,0);
	const idVec3 normal=-forward;
	ThrowVestChips(actor,point-up*13.f,normal,side,1,true);
	ThrowVestChips(actor,point-up*17.f,normal,-side,1,true);
	for ( int i=0;i<6;++i ) {
		const idStr name=va("reprisal_torn_helmet_%d",i);
		if ( gameLocal.FindEntity(name) ) continue;
		idDict args;
		args.Set("classname","debris_reprisal_riot_cap");
		args.Set("name",name);
		const int desk=actor.spawnArgs.GetInt("reprisal_test_desk");
		if ( desk ) args.SetInt("reprisal_test_desk",desk);
		const idVec3 origin=point+up*5+side*2;
		args.SetVector("origin",origin);
		idEntity *hat=NULL;
		if ( !gameLocal.SpawnEntityDef(args,&hat) || !hat ) return;
		if ( !hat->IsType(idDebris::Type) ) { hat->PostEventMS(&EV_Remove,0); return; }
		idDebris *chip=static_cast<idDebris*>(hat);
		chip->Create(&actor,origin,normal.ToMat3());
		chip->Launch();
		chip->GetPhysics()->SetLinearVelocity(side*101+forward*48+up*146);
		chip->GetPhysics()->SetAngularVelocity(forward*8+side*12);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Guard helmet released %s\n",actor.GetName());
		return;
	}
}

void FinishSecondHead( idAI &actor ) {
	const idDict *profile=Profile(&actor);
	if ( !profile || !g_bloodEffects.GetBool() || !profile->FindKey("root32") || (actor.spawnArgs.GetInt(MASK_KEY)&SECOND_HEAD) ) return;
	const jointHandle_t right=actor.GetAnimator()->GetJointHandle("Rhead");
	idVec3 p; idMat3 axis;
	if ( right==INVALID_JOINT || !actor.GetJointWorldTransform(right,gameLocal.time,p,axis) ) return;
	const idVec3 direction=actor.GetRenderEntity()->axis[1]-.65f*idVec3(0,0,1);
	Wound(&actor,*profile,SECOND_HEAD,0.f,direction,"damage_reprisal_stomp",false,true,true,&p);
	EmitDrops("reprisal_headshot_crown",p,idVec3(0,0,1),actor.entityNumber^gameLocal.time);
	actor.StartSoundShader(declManager->FindSound("fist_impact_flesh"),SND_CHANNEL_BODY3,0,false,NULL);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Maggot return beat at %d\n",gameLocal.time);
}

void CrushGloryHead( idAI &actor, const idVec3 &point, const idVec3 &direction ) {
	if ( actor.health > 0 || !g_bloodEffects.GetBool() || HeadMissing(&actor) ) return;
	if ( !Corpse(&actor) ) return;
	const idDict *profile = Profile( &actor );
	if ( !profile ) return;
	const idVec3 down(0,0,-1);
	// The existing piece path handles head hiding, fragment volume, blood and
	// the shared debris budget. Force fragmentation instead of dropping a whole head.
	Wound(&actor,*profile,HEAD,0.f,direction,"damage_reprisal_stomp",false,true,true,&point);
	if ( profile->FindKey("root32") && (actor.spawnArgs.GetInt(MASK_KEY)&HEAD) ) {
		if ( actor.spawnArgs.GetInt("reprisal_pull_motion")==idAI::PULL_TWINS ) {
			actor.spawnArgs.SetInt("reprisal_second_crush",gameLocal.time+133);
			actor.BecomeActive(TH_THINK);
			return;
		}
		// Both cuts share the existing volume, sound and particle budgets.
		idVec3 other = direction - actor.GetRenderEntity()->axis[1]*.55f;
		other.Normalize();
		Wound(&actor,*profile,SECOND_HEAD,0.f,other,"damage_reprisal_stomp",false,true,true,&point);
	}
	if ( !HeadMissing(&actor) ) return;
	const int seed = actor.entityNumber ^ gameLocal.time;
	EmitDrops("reprisal_headshot_crown",point,-down,seed);
	if ( gameLocal.world ) gameLocal.world->PoolBlood(point-down*2.f,down,21.f,seed,96.f);
}

void AxeImpact( idAI &victim, const trace_t &hit, const idVec3 &forward, const idVec3 &left, int plane ) {
	if ( !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() || victim.IsHidden() || !victim.spawnArgs.GetBool("bleed") ) return;
	const bool lethal=victim.health<=0;
	const idVec3 point=hit.c.point;
	EmitDrops("reprisal_blood_ribbon",point,forward+left*.42f,victim.entityNumber^gameLocal.time);
	if ( gameLocal.world ) {
		gameLocal.world->SprayBlood(&victim,point,forward,lethal ? idWorldspawn::SEVER_SPRAY : idWorldspawn::CHEST_SPRAY);
		if ( lethal && g_goreExtras.GetBool() ) gameLocal.world->BurstWallBlood(victim,point);
	}
	if ( !lethal || !Corpse(&victim) || victim.spawnArgs.GetBool("boss") || victim.spawnArgs.FindKey("reprisal_boss_label") ) return;
	const idDict *profile=Profile(&victim);
	if ( !profile ) return;
	const int before=victim.spawnArgs.GetInt(MASK_KEY);
	if ( plane && !(before & MODEL_IMP_WAIST) ) {
		SplitSawWaist(victim,left,plane);
		if ( victim.spawnArgs.GetInt(MASK_KEY) & MODEL_IMP_WAIST ) return;
	}
	// A killing contact on a limb separates it. A killing torso hit takes
	// the head. Pick the nearest available limb on rigs without a head cut.
	const jointHandle_t joint=CLIPMODEL_ID_TO_JOINT_HANDLE(hit.c.id);
	int part=joint>=0 && joint<victim.GetAnimator()->NumJoints() ? profile->GetInt(victim.GetAnimator()->GetJointName(joint)) : 0;
	if ( part && !(before&part) ) Wound(&victim,*profile,part,0,forward,"damage_reprisal_fireaxe",true,true);
	if ( before==victim.spawnArgs.GetInt(MASK_KEY) && !profile->GetBool("limbsOnly") )
		SeverHeads(&victim,forward,"damage_reprisal_fireaxe");
	if ( before==victim.spawnArgs.GetInt(MASK_KEY) ) {
		int closest=0; float best=1e9f;
		for ( int bit=2;bit<=16;bit*=2 ) {
			if ( (before&bit) || (profile->GetBool("launcherParts") && bit==2) ) continue;
			const char *tag=profile->GetString(va("root%d",bit));
			if ( !*tag ) continue;
			const jointHandle_t anchor=victim.GetAnimator()->GetJointHandle(tag);
			idVec3 q; idMat3 axis;
			if ( anchor==INVALID_JOINT || !victim.GetJointWorldTransform(anchor,gameLocal.time,q,axis) ) continue;
			if ( (q-point).LengthSqr()<best ) { best=(q-point).LengthSqr(); closest=bit; }
		}
		if ( closest ) Wound(&victim,*profile,closest,0,forward,"damage_reprisal_fireaxe",true,true);
	}
	if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Axe fatal %s mask %d to %d\n",victim.GetName(),before,victim.spawnArgs.GetInt(MASK_KEY));
}

void SeverHeads( idAFEntity_Base *body, const idVec3 &direction, const char *damageName ) {
	if ( !Corpse( body ) ) return;
	const idDict *profile = Profile( body );
	if ( !profile ) return;
	Wound( body, *profile, HEAD, 0.0f, direction, damageName, true, true );
	if ( profile->FindKey( "root32" ) ) Wound( body, *profile, SECOND_HEAD, 0.0f, direction, damageName, true, true );
}

static bool CoopFatalLimb( idEntity *target, bool aimedShot ) {
	return aimedShot && gameLocal.isServer && gameLocal.gameType == GAME_COOP && g_bloodEffects.GetBool() &&
		target && target->IsType(idAI::Type) && target->health <= 0 && !target->IsHidden() && !target->spawnArgs.GetBool("boss");
}

static void FatalWound( idAFEntity_Base *body, const idDict &profile, int bit, const idVec3 &dir,
                        int excess, bool throwPiece, bool aimedShot, const char *damageName ) {
	// A direct killing round can take the limb even if it spent its last point
	// of damage on health. Head and blast wounds retain their own thresholds.
	const bool severLimb = aimedShot && bit && bit != HEAD && bit != SECOND_HEAD;
	if ( gameLocal.isMultiplayer ) {
		// Only detachable regions defined by the active mesh profile.
		if ( CoopScenery::Host() && idStr::Icmp(damageName,"damage_bullet_pistol") && !IsThermalBreakDamage(damageName) && CoopFatalLimb(body,aimedShot) && bit &&
		     profile.FindKey(va("root%d",bit)) ) Wound( body, profile, bit, 0.0f, dir, damageName, throwPiece, true );
		return;
	}
	Wound( body, profile, bit, excess, dir, damageName, throwPiece, severLimb );
}

void FatalHit( idAFEntity_Base *body, int location, const idVec3 &dir, int excess, bool throwPiece, bool aimedShot, const char *damageName ) {
	if ( (!CoopFatalLimb(body,aimedShot) && !Corpse(body)) || location < 0 || location >= body->GetAnimator()->NumJoints() ) return;
	const idDict *profile = Profile( body );
	if ( profile ) FatalWound( body, *profile, profile->GetInt(body->GetAnimator()->GetJointName(static_cast<jointHandle_t>(location))),
	                           dir, excess, throwPiece, aimedShot, damageName );
}

static int HitPart( idAFEntity_Base *body, const idDict &profile, idEntity *target,
					const idVec3 &point, const idVec3 &dir, int clipId, bool requireSurface = false ) {
	if ( target == body->CorpseHead() ) return HEAD;
	idAnimator *anim = body->GetAnimator();
	jointHandle_t joint = CLIPMODEL_ID_TO_JOINT_HANDLE( clipId );
	if ( clipId >= 0 && body->GetModelDefHandle() >= 0 ) {
		modelTrace_t surface;
		const float depth = requireSurface ? Max( 16.0f, 2.0f * body->GetPhysics()->GetAbsBounds().GetRadius() ) : 16.0f;
		if ( gameRenderWorld->ModelTrace( surface, body->GetModelDefHandle(), point-dir*12.0f, point+dir*depth, 0.0f ) )
			joint = static_cast<jointHandle_t>(surface.jointNumber);
	}
	if ( joint >= 0 && joint < anim->NumJoints() ) return profile.GetInt( anim->GetJointName( joint ) );

	if ( requireSurface ) return 0;

	// A physical ragdoll contact can name a rigid body without a render triangle.
	// Find the nearest skeletal segment, allowing chest/waist hits to stay on the torso.
	float best = 24.0f*24.0f;
	int bit = 0;
	const idMD5Joint *joints = anim->ModelHandle()->GetJoints();
	anim->CreateFrame( gameLocal.time, false );
	const renderEntity_t &render = *body->GetRenderEntity();
	const idVec3 local = (point-render.origin)*render.axis.Transpose();
	for ( int j = 1; j < anim->NumJoints(); ++j ) {
		if ( !joints[j].parent ) continue;
		const int p = int(joints[j].parent-joints);
		const idVec3 start = render.joints[p].ToVec3(), end = render.joints[j].ToVec3();
		const idVec3 segment = end-start;
		const float along = idMath::ClampFloat( 0, 1, ((local-start)*segment)/Max(.001f,segment.LengthSqr()) );
		const float distance = (local-start-segment*along).LengthSqr();
		if ( distance < best ) { best=distance; bit=profile.GetInt(joints[j].name); }
	}
	return bit;
}

// Use the struck joint (or actual surface trace) and only the damage paid in HP.
void CoopWound(idAI &actor,const idProjectile &shot,int location,int damage,const idVec3 &dir,const char *name){
	if(!BallisticLimbShot(name) || !idStr::Icmp(name,"damage_bullet_pistol") || !g_bloodEffects.GetBool() || damage<=0 || actor.cinematic ||
	   actor.IsHidden() || actor.spawnArgs.GetBool("boss") || actor.spawnArgs.GetBool("big_monster"))return;
	const idDict *profile=Profile(&actor);
	if(!profile)return;
	int part=0;
	if(location>=0 && location<actor.GetAnimator()->NumJoints())
		part=profile->GetInt(actor.GetAnimator()->GetJointName(static_cast<jointHandle_t>(location)));
	const trace_t *tr=shot.DirectDamageContact();
	if(!part && tr && tr->c.entityNum==actor.entityNumber)
		part=HitPart(&actor,*profile,&actor,tr->c.point,dir,tr->c.id,true);
	const int upper=part>=FIRST_DISTAL?profile->GetInt(va("parent%d",part)):part;
	if(upper!=2 && upper!=4 && upper!=8 && upper!=16)return;
	if((actor.spawnArgs.GetInt(MASK_KEY)&(upper|part)) || !profile->FindKey(va("root%d",part)))return;
	const idStr key=va("reprisal_limb_damage_%d",upper);
	const int total=Min(65535,actor.spawnArgs.GetInt(key)+damage);
	actor.spawnArgs.SetInt(key,total);
	// A shambler that loses a leg falls and keeps crawling after the nearest marine.
	if(upper>=8 && actor.health>0 && actor.CanCrawl() && actor.AllowsLimbWound()) {
		if(total<Min(Threshold(false,upper),Max(1,actor.spawnArgs.GetInt("health","80")*65/100)))return;
		actor.spawnArgs.SetInt(MASK_KEY,actor.spawnArgs.GetInt(MASK_KEY)|part);
		CoopPieces(actor,part,dir);
		ApplyAppearance(&actor);
		actor.BeginCrawl(upper==8);
		return;
	}
	if(total<Threshold(profile->GetBool("limbsOnly"),upper))return;
	// Preserve the casting arm on an imp and leg support until a lethal hit.
	if(upper>=8 || idStr::Icmp(actor.GetEntityDefName(),"monster_demon_imp") ||
	   (actor.spawnArgs.GetInt(MASK_KEY)&(2|4|(1<<16)|(1<<17))))return;
	actor.spawnArgs.SetInt(MASK_KEY,actor.spawnArgs.GetInt(MASK_KEY)|part);
	CoopPieces(actor,part,dir);
	ApplyAppearance(&actor);
}

int LivingLimbContact( idAI &actor, const trace_t &hit, const idVec3 &dir, const char *damageName ) {
	if ( !g_bloodEffects.GetBool() || !BallisticLimbShot( damageName ) || !actor.CanTakeLimbWound() ) return 0;
	const bool pistol = actor.CanLosePistol();
	const bool cannon = !idStr::Icmp( actor.GetEntityDefName(), "monster_demon_mancubus" );
	if ( cannon && actor.spawnArgs.FindKey( "reprisal_broken_cannon" ) ) return 0;
	// Preserve the final casting hand. The remaining hand owns both
	// the missile create/launch events and the melee animation.
	const bool spare=g_goreExtras.GetBool() && !actor.cinematic &&
		(!idStr::Icmp(actor.GetEntityDefName(),"monster_demon_imp") ||
		 !idStr::Icmp(actor.spawnArgs.GetString("scriptobject"),"monster_zombie"));
	if ( !pistol && !cannon && !spare && !actor.CanCrawl() ) return 0;
	if ( pistol && hit.c.material && !idStr::Icmpn( hit.c.material->GetName(), "models/weapons/", 15 ) ) return 0;
	const idDict *profile = Profile( &actor );
	if ( !profile ) return 0;
	const int bit = HitPart( &actor, *profile, &actor, hit.c.point, dir, hit.c.id, true );
	const int upper = bit >= FIRST_DISTAL ? profile->GetInt( va( "parent%d", bit ) ) : bit;
	if ( actor.spawnArgs.GetInt( MASK_KEY ) & (bit | upper) ) return 0;
	if ( cannon ) return ( bit >= FIRST_DISTAL && (upper == 2 || upper == 4) ) ? bit : 0;
	if ( spare && !idStr::Icmp(actor.GetEntityDefName(),"monster_demon_imp") ) {
		if ( actor.spawnArgs.GetInt(MASK_KEY)&(2|4|(1<<16)|(1<<17)) ) return 0;
		return upper==2 || upper==4 ? bit : 0;
	}
	if ( spare && upper==2 ) return bit;
	if ( pistol ? upper != 4 : ( (upper != 8 && upper != 16) || !actor.CanCrawl() ) ) return 0;
	return bit;
}

void WoundLivingLimb( idAI &actor, int part, int healthLost, const idVec3 &dir, const char *damageName ) {
	const idDict *profile = Profile( &actor );
	if ( !profile || healthLost <= 0 || !actor.CanTakeLimbWound() ) return;
	// Accumulate the health actually lost on this side of the rig. The final
	// contact determines the cut, e.g. below the knee or at the hip.
	const int upper = part >= FIRST_DISTAL ? profile->GetInt( va( "parent%d", part ) ) : part;
	const bool cannon = !idStr::Icmp( actor.GetEntityDefName(), "monster_demon_mancubus" );
	const idStr key = va( "reprisal_limb_damage_%d", upper );
	const bool overload=cannon && (actor.CannonPrimed(upper==4) || (actor.spawnArgs.GetBool("reprisal_response_trial") && actor.spawnArgs.GetInt("reprisal_demo_socket")==5));
	const int total = actor.spawnArgs.GetInt( key ) + healthLost;
	const int percent = upper == 4 ? 50 : 65;
	const int threshold = cannon ? cannonBreakDamage : Min( Threshold(false,upper), Max( 1, actor.spawnArgs.GetInt("health","80") * percent / 100 ) );
	actor.spawnArgs.SetInt( key, total );
	if ( cannon ) {
		if ( total>=threshold/2 && total-healthLost<threshold/2 ) {
			actor.spawnArgs.SetInt("rp_leak",gameLocal.time+3680);
			actor.spawnArgs.SetInt("rp_leak_side",upper);
		}
		// The stock mesh groups both arms together. Switch once on first damage,
		// then only update the shader parameters. A detached piece inherits them.
		if ( total < threshold && actor.GetRenderEntity()->hModel == actor.GetAnimator()->ModelHandle() ) {
			ApplyAppearance( &actor );
		} else {
			ReadCannonWear( actor );
			actor.UpdateVisuals();
		}
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Mancubus wear %s %s %d/%d soot %.2f\n",
			actor.GetName(), upper == 2 ? "left" : "right", total, threshold, CannonSoot( total ) );
	}
	const int hanging=HangingSite(actor,*profile,upper);
	if ( hanging ) part=hanging;
	// Do not defer crawls, disarms, explosive cuts or a scripted response.
	if ( !hanging && !cannon && total>=threshold && total-healthLost==0 &&
	     healthLost<=threshold*1.35f && actor.health>0 && !actor.CanLosePistol() &&
	     (upper==2 || upper==4) && !actor.spawnArgs.GetBool("reprisal_response_trial") &&
	     g_goreExtras.GetBool() && g_goreQuality.GetInteger()>0 && !actor.cinematic &&
	     (!idStr::Icmp(actor.GetEntityDefName(),"monster_demon_imp") ||
	      !idStr::Icmp(actor.spawnArgs.GetString("scriptobject"),"monster_zombie")) ) {
		PartialTear(actor,*profile,part,upper,dir);
		if ( HangingSite(actor,*profile,upper) ) return;
	}
	if ( !hanging && total < threshold && !overload ) {
		if ( !cannon && total>=.50f*threshold ) PartialTear(actor,*profile,part,upper,dir);
		return;
	}
	Wound( &actor, *profile, part, healthLost, dir, damageName, true, true );
	if ( actor.spawnArgs.GetInt( MASK_KEY ) & part ) {
		actor.spawnArgs.Delete( key );
		if ( cannon ) {
			const char *side = upper == 2 ? "Lmissile" : "Rmissile";
			actor.spawnArgs.Set( "reprisal_broken_cannon", side );
			actor.spawnArgs.SetInt("rp_leak",gameLocal.time+4920);
			actor.spawnArgs.SetInt("rp_leak_side",upper);
			idVec3 point=actor.GetPhysics()->GetAbsBounds().GetCenter();
			idMat3 axis;
			const jointHandle_t joint = actor.GetAnimator()->GetJointHandle( upper == 2 ? "Lloarm" : "Rloarm" );
			if ( joint != INVALID_JOINT && actor.GetJointWorldTransform( joint, gameLocal.time, point, axis ) )
				idEntityFx::StartFx( "fx/remake_launcher_hit", &point, &axis, NULL, false );
			actor.StartSoundShader( declManager->FindSound( "remake_launcher_break" ), SND_CHANNEL_ITEM, 0, false, NULL );
			if ( g_debugDamage.GetBool() ) gameLocal.Printf( "%s lost %s\n", actor.GetName(), side );
			actor.BreakMechanism(upper==2?2:3,point,gameLocal.GetLocalPlayer(),overload);
			if ( overload && actor.health>0 ) actor.DemonResponse(5,point,dir);
		} else if ( (upper==2 || upper==4) && !idStr::Icmp(actor.GetEntityDefName(),"monster_demon_imp") ) {
			actor.DemonResponse(upper==4?3:4,actor.GetPhysics()->GetOrigin(),dir);
		} else if ( upper == 4 ) actor.DisarmPistol( dir );
		else if ( upper==8 || upper==16 ) actor.BeginCrawl( upper == 8 );
	}
}

static void SetPlasmaBurn( idEntity &entity, int part, bool plasma ) {
	renderEntity_t &render = *entity.GetRenderEntity();
	if ( plasma ) render.plasmaBurns |= part;
	else render.plasmaBurns &= ~part;
	entity.spawnArgs.SetInt( "reprisal_burn_plasma", render.plasmaBurns );
}

static void ReadTorsoSlot( const idDict &args, const char *prefix, renderTorsoWound_t &wound ) {
	wound = renderTorsoWound_t();
	wound.radius = args.GetFloat( va("%sradius", prefix) );
	if ( wound.radius <= 0.0f ) return;
	wound.joint = args.GetInt( va("%sjoint", prefix), "-1" );
	wound.point = args.GetVector( va("%spoint", prefix) );
	wound.normal = args.GetVector( va("%snormal", prefix) );
	wound.depth = args.GetFloat( va("%sdepth", prefix) );
	wound.surface = args.GetInt( va("%ssurface", prefix), "-1" );
	wound.triangle = args.GetInt( va("%striangle", prefix), "-1" );
	wound.barycentric = args.GetVector( va("%sbarycentric", prefix) );
	wound.charred = args.GetBool( va("%scharred", prefix) );
	wound.fullTorso = args.GetBool( va("%storso", prefix) );
	if ( wound.fullTorso ) {
		wound.frontStage = idMath::ClampInt( 0, 3, args.GetInt(va("%sfront_stage",prefix)) );
		wound.backStage = idMath::ClampInt( 0, 3, args.GetInt(va("%sback_stage",prefix)) );
		wound.frontEntries = idMath::ClampInt( 0, 3, args.GetInt(va("%sfront_entries",prefix), wound.frontStage == 1 ? "1" : "0") );
		wound.backEntries = idMath::ClampInt( 0, 3, args.GetInt(va("%sback_entries",prefix), wound.backStage == 1 ? "1" : "0") );
		// Earlier builds stored a single flag for a wound that was already open on both sides.
		const bool oldPair = args.GetBool( va("%spaired", prefix) );
		wound.sides = args.GetInt( va("%ssides", prefix), oldPair ? "3" : "0" ) & TORSO_BOTH;
		wound.through = wound.sides == TORSO_BOTH && args.GetBool( va("%sthrough", prefix) );
		if ( wound.through ) {
			wound.frontStage = wound.backStage = 0;
			wound.frontEntries = wound.backEntries = 0;
		}
	}
	wound.height = args.GetFloat( va("%sheight", prefix) );
	wound.up = args.GetVector( va("%sup", prefix) );
}

void ReadChestWound( const idDict &args, renderEntity_t &render ) {
	// Recycled actors copy the wound dictionary to a new head attachment.
	const int grade = args.GetInt("reprisal_burn_grade");
	if ( grade > 0 && !render.customShader ) render.customShader = declManager->FindMaterial(BurnMaterial(grade));
	render.sealedStumps = args.GetInt( "reprisal_sealed_stumps" );
	render.hangingParts=args.GetInt("reprisal_hanging");
	render.plasmaBurns = args.GetInt( "reprisal_burn_plasma" );
	render.burnedParts = args.GetInt( "reprisal_burn_parts" );
	// A burn grade is a whole-actor shader override. It must not replace
	// Delta's ragdoll skin, including on corpses restored from an old save.
	if ( render.burnedParts & MODEL_BURN_FRAME ) {
		render.customShader=NULL;
		render.customSkin=NULL;
	}
	if ( render.burnedParts & MODEL_BURN_SEPARATE_HEAD ) render.hModel = CappedHeadModel( render.hModel );
	render.burnPositiveX = args.GetInt( "reprisal_burn_pos_x" );
	render.burnPositiveY = args.GetInt( "reprisal_burn_pos_y" );
	ReadTorsoSlot( args, "reprisal_chest_", render.chestWound );
	ReadTorsoSlot( args, "reprisal_belly_", render.bellyWound );
	for ( int i=0;i<2;++i ) {
		renderSkullCut_t &site=render.skull[i];
		const idStr key=va("reprisal_skull%d_",i);
		site.stage=idMath::ClampInt(0,9,args.GetInt(key+"stage"));
		if ( !site.stage ) continue;
		site.part=args.GetInt(key+"part");
		site.joint=args.GetInt(key+"joint");
		site.normal=args.GetVector(key+"normal");
		site.point=args.GetVector(key+"point");
		site.lengthAxis=args.GetVector(key+"length");
		site.opened=args.GetInt(key+"opened");
	}
}

// Only a changed ragdoll is submitted again. Sleeping bodies retain their support plane.
void UpdateTorsoSupport( idAFEntity_Base &body, renderEntity_t &render ) {
	if ( !render.joints || !body.IsActiveAF() ) return;
	const idVec3 &down = body.GetPhysics()->GetGravityNormal();
	body.GetAnimator()->CreateFrame( gameLocal.time, false );
	for ( renderTorsoWound_t *wound : { &render.chestWound, &render.bellyWound } ) {
		wound->support.Zero();
		if ( wound->radius <= 0 || wound->joint < 0 || wound->joint >= render.numJoints ) continue;
		const idJointMat &joint = render.joints[wound->joint];
		const idVec3 center = render.origin + (joint.ToVec3() + joint*wound->point) * render.axis;
		const float span = Max(wound->radius,wound->height) + wound->depth + 2.0f;
		trace_t floor;
		if ( gameLocal.clip.TracePoint(floor, center-down*span, center+down*span, MASK_SOLID, &body) &&
		     floor.fraction > 0.0f && floor.c.normal*down < -0.5f ) {
			const idMat3 inverse = render.axis.Transpose();
			wound->support = floor.c.normal * inverse;
			wound->support.FitThroughPoint( (floor.c.point-render.origin) * inverse );
		}
	}
}

static jointHandle_t FindChestLandmark( idAnimator *anim, const char *primary, const char *alternate ) {
	const jointHandle_t joint = anim->GetJointHandle( primary );
	return joint != INVALID_JOINT ? joint : anim->GetJointHandle( alternate );
}

// Anchor to the actual skinned triangle. A vertex can be weighted by several
// joints, so its displacement during an AF fall is not a single rigid transform.
static bool ResolveChestAnchor( idAFEntity_Base *body, const idDict &profile, chestWound_t &wound, idJointMat *bindPose = NULL ) {
	idAnimator *anim = body->GetAnimator();
	renderEntity_t pose = *body->GetRenderEntity();
	if ( bindPose ) {
		pose.numJoints = anim->NumJoints();
		pose.joints = bindPose;
	} else {
		anim->CreateFrame( gameLocal.time, false );
		anim->GetJoints( &pose.numJoints, &pose.joints );
	}
	idRenderModel *partitioned = renderModelManager->CheckModel( profile.GetString( "mesh" ) );
	if ( partitioned && !partitioned->IsDefaultModel() && partitioned->NumJoints() == pose.numJoints )
		pose.hModel = partitioned;
	if ( !pose.hModel || !pose.joints || pose.hModel->NumJoints() != pose.numJoints ) return false;
	pose.chestWound.joint = wound.joint;
	pose.chestWound.point = wound.point;
	pose.chestWound.normal = wound.normal;
	pose.chestWound.radius = wound.radius;
	pose.chestWound.depth = wound.depth;
	pose.chestWound.height = wound.height;
	pose.chestWound.up = wound.up;
	pose.chestWound.fullTorso = true;
	pose.chestWound.charred = wound.charred;
	pose.chestWound.surface = wound.surface;
	pose.chestWound.triangle = wound.triangle;
	pose.chestWound.barycentric = wound.barycentric;
	if ( !pose.hModel->AnchorTorsoWound( pose, pose.chestWound ) ) return false;
	wound.point = pose.chestWound.point;
	wound.normal = pose.chestWound.normal;
	wound.surface = pose.chestWound.surface;
	wound.triangle = pose.chestWound.triangle;
	wound.barycentric = pose.chestWound.barycentric;
	return true;
}

// The Maggot carries both heads ahead of its breast and has a third, offset arm.
// Fit its pectorals between the two rib joints, below the two neck sockets.
static bool FitPairedBreast( idAFEntity_Base *body, const idDict &profile, idJointMat *rest, chestWound_t &wound ) {
	idAnimator *anim = body->GetAnimator();
	const jointHandle_t l = anim->GetJointHandle( "Lchest" ), r = anim->GetJointHandle( "Rchest" );
	const jointHandle_t ln = anim->GetJointHandle( "Lneck" ), rn = anim->GetJointHandle( "Rneck" );
	if ( l == INVALID_JOINT || r == INVALID_JOINT || ln == INVALID_JOINT || rn == INVALID_JOINT ) return false;
	const idVec3 breast = (rest[l].ToVec3() + rest[r].ToVec3()) * 0.5f;
	const idVec3 collar = (rest[ln].ToVec3() + rest[rn].ToVec3()) * 0.5f;
	idVec3 side = rest[l].ToVec3() - rest[r].ToVec3();
	const float width = side.Normalize();
	idVec3 up = collar - breast;
	up -= side * (side * up);
	const float length = up.Normalize();
	if ( width < 1.0f || length < 1.0f ) return false;
	const idVec3 normal = side.Cross( up );
	const idMat3 inverse = rest[l].ToMat3().Transpose();
	wound.joint = l;
	wound.radius = 0.85f * width;
	wound.height = Min( wound.radius, 0.52f * length );
	wound.depth = 0.58f * wound.height;
	wound.normal = normal * inverse;
	wound.up = up * inverse;
	wound.point = (breast + normal * width - rest[l].ToVec3()) * inverse;
	wound.surface = wound.triangle = -1;
	wound.barycentric.Zero();
	return ResolveChestAnchor( body, profile, wound, rest );
}

static void StoreTorsoFit( idDict &args, const chestWound_t &wound, const char *prefix ) {
	args.SetInt( va("%sjoint", prefix), wound.joint );
	args.Set( va("%spoint", prefix), wound.point.ToString( 7 ) );
	args.SetFloat( va("%sradius", prefix), wound.radius );
	args.SetFloat( va("%sdepth", prefix), wound.depth );
	args.SetBool( va("%storso", prefix), true );
	args.SetFloat( va("%sheight", prefix), wound.height );
	args.Set( va("%sup", prefix), wound.up.ToString( 8 ) );
	args.Set( va("%snormal", prefix), wound.normal.ToString( 8 ) );
	if ( wound.surface >= 0 && wound.triangle >= 0 ) {
		args.SetInt( va("%ssurface", prefix), wound.surface );
		args.SetInt( va("%striangle", prefix), wound.triangle );
		args.Set( va("%sbarycentric", prefix), wound.barycentric.ToString( 8 ) );
	}
}

// Work in the rig's rest pose. Firing angle, idle animation and the fatal
// pellet cannot change which part of this model's breast is removed.
static bool FitTorsoCavity( idAFEntity_Base *body, const idDict &profile, jointHandle_t chest, jointHandle_t left,
		jointHandle_t right, idJointMat *bindPose, chestWound_t &wound ) {
	if ( profile.GetInt( "Rneck" ) == SECOND_HEAD && FitPairedBreast( body, profile, bindPose, wound ) ) return true;
	idAnimator *anim = body->GetAnimator();
	idVec3 side = bindPose[left].ToVec3() - bindPose[right].ToVec3();
	float width = side.Normalize();
	if ( width < 4.0f ) {
		// The maintenance zombie separates its real and placeholder sockets.
		left = anim->GetJointHandle( "Lshldr" );
		right = anim->GetJointHandle( "Rshldr" );
		if ( left == INVALID_JOINT || right == INVALID_JOINT ) return false;
		side = bindPose[left].ToVec3() - bindPose[right].ToVec3();
		width = side.Normalize();
		if ( width < 4.0f ) return false;
	}
	idVec3 forward = side.Cross( idVec3( 0, 0, 1 ) );
	if ( forward.Normalize() < 0.01f ) return false;
	idVec3 up = forward.Cross( side );
	const idVec3 shoulders = (bindPose[left].ToVec3() + bindPose[right].ToVec3()) * 0.5f;
	const idVec3 spine = bindPose[chest].ToVec3();
	jointHandle_t waist = FindChestLandmark( anim, "Waist", "spine_1" );
	if ( waist == INVALID_JOINT ) waist = FindChestLandmark( anim, "Hips", "organic_spine_1" );
	idVec3 lower = waist != INVALID_JOINT ? bindPose[waist].ToVec3() : spine - up * width * 0.65f;
	const bool horizontalSpine = (shoulders-spine) * up < 0.0f && waist != INVALID_JOINT;
	if ( horizontalSpine ) {
		// Pinky carries its chest underneath a horizontal spine.
		const jointHandle_t hips = anim->GetJointHandle( "Hips" );
		if ( hips != INVALID_JOINT ) lower = bindPose[hips].ToVec3();
	}
	idVec3 longAxis = shoulders - lower;
	longAxis -= side * (longAxis * side);
	if ( longAxis.Normalize() > 0.1f && (horizontalSpine || longAxis*up > 0.5f) ) {
		// Fit the sternum between the waist and shoulder sockets. This includes
		// a forward-leaning uniform or breastplate in the rest-pose fit.
		forward = side.Cross( longAxis ) + forward * (horizontalSpine ? 0.25f : 0.0f);
		forward.Normalize();
		up = forward.Cross( side );
	}
	idVec3 center = horizontalSpine ? (spine+shoulders)*0.5f :
	                spine + up * Max( 0.0f, (shoulders-spine) * up ) * 0.24f;
	center += side * ((shoulders - center) * side);
	const float span = idMath::Fabs( (shoulders-lower) * up );
	wound.height = idMath::ClampFloat( width * 0.42f, width * 0.96f, span * 0.47f );
	wound.radius = Max( width * 0.48f, wound.height * 0.76f );
	wound.depth = Min( wound.radius * 0.90f, wound.height * 0.75f );
	wound.joint = chest;
	const idMat3 chestAxis = bindPose[chest].ToMat3();
	const idMat3 inverse = chestAxis.Transpose();
	wound.normal = forward * inverse;
	wound.up = up * inverse;
	// Starting outside also selects the outer layer of a Z-Sec vest.
	wound.point = (center + forward * (width * 1.25f) - spine) * inverse;
	if ( ResolveChestAnchor( body, profile, wound, bindPose ) ) {
		const float skinDepth = (spine + wound.point * chestAxis - center) * forward;
		if ( skinDepth > 0.0f )
			wound.depth = idMath::ClampFloat( width * 0.20f, width * 0.56f, skinDepth * 0.85f );
	} else {
		wound.point = (center + forward * (width * 0.42f) - spine) * inverse;
	}
	return true;
}

static int TorsoImpactSide( const idVec3 &forward, const idVec3 &offset, const idVec3 &normal, const idVec3 &direction ) {
	// Use the struck triangle on a flank or at grazing incidence. A head-on
	// trace also stays on its entry side when it hits the rim of an existing wound.
	const float entry = -(direction * forward);
	if ( idMath::Fabs(entry) >= 0.55f ) return entry > 0.0f ? TORSO_FRONT : TORSO_BACK;
	const float facing = normal * forward;
	if ( idMath::Fabs(facing) >= 0.25f ) return facing > 0.0f ? TORSO_FRONT : TORSO_BACK;
	return offset * forward >= 0.0f ? TORSO_FRONT : TORSO_BACK;
}

// The pendulous abdomen has its own joint below the Mancubus's waist. Build a
// body-relative frame so the same patch of skin can be hit after the AF falls.
static bool DescribeAbdomen( idAFEntity_Base &body, const idVec3 &point, const idVec3 &normal,
		const idVec3 &shotDirection, chestWound_t &wound, bool allSides = false ) {
	idAnimator *anim = body.GetAnimator();
	const jointHandle_t belly = anim->GetJointHandle( "Belly" );
	idVec3 origin, left, right, waist;
	idMat3 bellyAxis, unused;
	if ( !body.GetJointWorldTransform( belly, gameLocal.time, origin, bellyAxis ) ||
	     !body.GetJointWorldTransform( anim->GetJointHandle("Lupleg"), gameLocal.time, left, unused ) ||
	     !body.GetJointWorldTransform( anim->GetJointHandle("Rupleg"), gameLocal.time, right, unused ) ||
	     !body.GetJointWorldTransform( anim->GetJointHandle("Waist"), gameLocal.time, waist, unused ) ) return false;
	idVec3 side = left-right;
	const float width = side.Normalize();
	idVec3 up = waist - 0.5f*(left+right);
	up -= side*(up*side);
	const float rise = up.Normalize();
	if ( width < 4.0f || rise < 2.0f ) return false;
	const idVec3 forward = side.Cross( up );
	const idVec3 center = origin + up*(0.27f*rise);
	const idVec3 offset = point-center;
	const float x = offset*side / (0.50f*width);
	const float y = offset*up / (0.37f*width);
	if ( x*x + y*y > 1.0f || (!allSides && (offset*forward < -2.0f || normal*forward < 0.15f || shotDirection*forward > 0.05f)) ) return false;
	const idMat3 inverse = bellyAxis.Transpose();
	wound.joint = belly;
	if ( allSides ) wound.side = TorsoImpactSide( forward, offset, normal, shotDirection );
	wound.normal = forward*inverse;
	wound.up = up*inverse;
	wound.radius = 0.34f*width;
	wound.height = 0.30f*width;
	wound.depth = 0.21f*width;
	wound.point = (center + forward*(0.72f*width) - origin)*inverse;
	wound.surface = wound.triangle = -1;
	wound.barycentric.Zero();
	return true;
}

// One timestamp per weapon and one for the hands. Materials interpolate on
// the existing overlays; no new entities, evolving bitmaps or frame decals.
void StainGear( idPlayer &actor, const char *weapon, float lateral ) {
	if ( !CoopScenery::GoreRules() || !g_decals.GetBool() || !g_goreExtras.GetBool() || !g_bloodEffects.GetBool() ) return;
	idDict &args=actor.spawnArgs;
	if ( gameLocal.time<args.GetInt("reprisal_next_hand_mark") ) return;
	args.SetInt("reprisal_next_hand_mark",gameLocal.time+260);
	auto layer=[&](const char *key) {
		// Record a signed direction in view space once per actual projection.
		// Re-equipping and loading rebuild the same four clustered streaks.
		const int layer=args.GetInt(key);
		if ( layer<4 ) args.SetFloat(va("%s_bearing_%d",key,layer),idMath::ClampFloat(-1,1,lateral));
		args.SetInt(key,Min(4,layer+1));
		args.SetInt(va("%s_wet",key),gameLocal.time);
	};
	layer("reprisal_hand_stains");
	if ( !weapon || !*weapon || !idStr::Icmp(weapon,"weapon_fists") ) return;
	if ( !idStr::Icmp(weapon,"weapon_chainsaw") || !idStr::Icmp(weapon,"weapon_fireaxe") ) {
		const idStr slot=va("rp_wear_%s",weapon);
		args.SetInt(slot.c_str(),Min(360,args.GetInt(slot.c_str())+18));
	}
	if ( !idStr::Icmp(weapon,"weapon_chainsaw") ) layer("reprisal_saw_stains");
	else {
		const idStr key=va("reprisal_spray_%s",weapon);
		layer(key);
	}
}

float GearMoisture( const idPlayer &actor, const char *key ) {
	const int t=actor.spawnArgs.GetInt(va("%s_wet",key),"-1");
	if ( t<0 ) return 0;
	// Front-load the flow, then let the film oxidise more slowly.
	const float age=Max(0,gameLocal.time-t)*.001f;
	const float run=Min(1.f,age/3.2f);
	const int level=actor.spawnArgs.GetInt(key);
	// Thin spray oxidises first. Thick layers stay wet longer.
	const float dry=idMath::ClampFloat(0,1,(age-3.2f)/(29.0f+level*6.4f));
	return .36f*(1.f-run)*(1.f-run)+.64f*(1.f-dry*dry*(3-2*dry));
}

void OpenGripWound( idAI &actor ) {
	if ( !g_bloodEffects.GetBool() || !MancubusModel(actor) ) return;
	const jointHandle_t id=actor.GetAnimator()->GetJointHandle("Belly");
	idVec3 o; idMat3 m;
	if ( id==INVALID_JOINT || !actor.GetJointWorldTransform(id,gameLocal.time,o,m) ) return;
	const idVec3 n=actor.GetRenderEntity()->axis[0];
	chestWound_t w={};
	if ( DescribeAbdomen(actor,o+n*12.f+idVec3(0,0,3),n,-n,w,true) ) {
		w.impactPoint=w.point;
		w.impactNormal=w.normal;
		w.side=TORSO_FRONT;
		w.radius*=1.08f;
		OpenChestWound(&actor,w,"damage_reprisal_stomp");
	}
	EmitDrops("reprisal_blood_ribbon",o+n*22.f,n,gameLocal.time);
}

// The shoulder and waist sockets give the rib cage its forward and up axes
// even when a dead or recycled Mancubus is lying on its back or its side.
static bool MancubusBreastContact( idAFEntity_Base &body, const modelTrace_t &hit, const idVec3 &dir,
		jointHandle_t chest, jointHandle_t left, jointHandle_t right, bool allSides, int &entrySide ) {
	idVec3 sternum, l, r, waist;
	idMat3 axis;
	if ( !body.GetJointWorldTransform(chest, gameLocal.time, sternum, axis) ||
	     !body.GetJointWorldTransform(left, gameLocal.time, l, axis) ||
	     !body.GetJointWorldTransform(right, gameLocal.time, r, axis) ||
	     !body.GetJointWorldTransform(body.GetAnimator()->GetJointHandle("Waist"), gameLocal.time, waist, axis) ) return false;
	idVec3 side = l-r;
	const float width = side.Normalize();
	idVec3 up = 0.5f*(l+r)-waist;
	up -= side*(up*side);
	if ( width < 4.0f || up.Normalize() < 2.0f ) return false;
	const idVec3 forward = side.Cross( up );
	const idVec3 delta = hit.point-sternum;
	if ( allSides ) entrySide = TorsoImpactSide( forward, delta, hit.normal, dir );
	const float x = delta*side/(0.54f*width);
	const float y = (delta*up - 0.04f*width)/(0.37f*width);
	return x*x+y*y <= 1.0f && (allSides || (delta*forward >= -2.0f && hit.normal*forward >= 0.15f && dir*forward < 0.05f));
}

// Pinky's long horizontal spine puts the head and front legs in the path of a
// frontal bore. Place the two exits on the flanks just behind the shoulders.
static bool FitSoulFlanks( idAFEntity_Base &body, const idDict &profile, idJointMat *rest,
		jointHandle_t chest, jointHandle_t left, jointHandle_t right, chestWound_t &fit ) {
	idAnimator *anim = body.GetAnimator();
	const jointHandle_t abdomen=anim->GetJointHandle("Abdomen"), hips=anim->GetJointHandle("Hips");
	if ( abdomen<0 || hips<0 ) return false;
	idVec3 side=rest[left].ToVec3()-rest[right].ToVec3();
	const float width=side.Normalize();
	const idVec3 base=rest[chest].ToVec3();
	idVec3 up=base-rest[abdomen].ToVec3();
	up-=side*(side*up);
	if ( width<4 || up.Normalize()<1 ) return false;
	const idVec3 center=base+0.09f*(rest[abdomen].ToVec3()-base)+0.50f*(rest[hips].ToVec3()-base);
	const idMat3 local=rest[chest].ToMat3().Transpose();
	fit.joint=chest;
	fit.normal=side*local;
	fit.up=up*local;
	fit.radius=0.235f*width;
	fit.height=0.30f*width;
	fit.depth=0.45f*width;
	fit.point=(center+side*(width*0.9f)-base)*local;
	if ( !ResolveChestAnchor(&body,profile,fit,rest) ) return false;
	const float extent=(base+fit.point*rest[chest].ToMat3()-center)*side;
	if ( extent>0.0f ) fit.depth=0.89f*extent;
	return true;
}

static bool MeasureBreast( idAFEntity_Base &body, const idDict &profile, jointHandle_t chest, jointHandle_t left,
		jointHandle_t right, chestWound_t &wound, bool soul = false ) {
	idAnimator *anim = body.GetAnimator();
	if ( !anim->ModelDef() ) return false;
	int count = 0;
	idJointMat *rest = NULL;
	idBounds bounds;
	anim->ModelDef()->SetupJoints( &count, &rest, bounds, false );
	wound.surface = wound.triangle = -1;
	wound.barycentric.Zero();
	const bool flank = soul && anim->GetJointHandle("Neck_Flesh") != INVALID_JOINT;
	const bool fit = rest && count == anim->NumJoints() &&
		( (flank && FitSoulFlanks(body,profile,rest,chest,left,right,wound)) ||
		  FitTorsoCavity( &body, profile, chest, left, right, rest, wound ) );
	Mem_Free16( rest );
	return fit;
}

static bool TorsoLandmarks( idAnimator *anim, jointHandle_t &chest, jointHandle_t &left, jointHandle_t &right ) {
	chest = FindChestLandmark( anim, "Chest", "spine_3" );
	left = FindChestLandmark( anim, "Luparm", "Lshldr" );
	right = FindChestLandmark( anim, "Ruparm", "Ruparm1" );
	if ( chest == INVALID_JOINT ) {
		chest = anim->GetJointHandle( "organic_spine_3" );
		left = anim->GetJointHandle( "organic_uparm" );
		right = anim->GetJointHandle( "organic_stub_2" );
	}
	return chest != INVALID_JOINT && left != INVALID_JOINT && right != INVALID_JOINT;
}

void RestoreTorsoFit( idAFEntity_Base *body ) {
	renderEntity_t &render = *body->GetRenderEntity();
	if ( body->spawnArgs.FindKey("reprisal_vest_missing") )
		render.shaderParms[SHADERPARM_MD5_WEAR_LEFT]=-float(body->spawnArgs.GetInt("reprisal_vest_missing") & 7);
	idAnimator *anim = body->GetAnimator();
	// A save made before the wear effect has the damage counters but may
	// still be using the original single metal surface.
	if ( (ReadCannonWear( *body ) || render.hangingParts) && render.hModel == anim->ModelHandle() ) {
		const idDict *profile = Profile( body );
		idRenderModel *split = profile ? renderModelManager->CheckModel( profile->GetString( "mesh" ) ) : NULL;
		if ( split && !split->IsDefaultModel() && split->NumJoints() == anim->NumJoints() ) render.hModel = split;
	}
	// RC3 saved a Mancubus abdomen under the chest keys. Keep its exact
	// triangle, dimensions, and scorch material when opening up the old slot.
	if ( render.chestWound.radius > 0.0f && render.bellyWound.radius <= 0.0f && MancubusModel(*body) &&
	     render.chestWound.joint == anim->GetJointHandle("Belly") ) {
		idDict &args = body->spawnArgs;
		const idKeyValue *key;
		while ( (key = args.MatchPrefix("reprisal_chest_")) != NULL ) {
			const idStr oldKey = key->GetKey(), value = key->GetValue();
			args.Delete( oldKey );
			args.Set( va("reprisal_belly_%s", oldKey.c_str() + strlen("reprisal_chest_")), value );
		}
		if ( render.plasmaBurns & MODEL_BURN_CHEST ) {
			render.plasmaBurns = (render.plasmaBurns & ~MODEL_BURN_CHEST) | MODEL_BURN_BELLY;
			args.SetInt( "reprisal_burn_plasma", render.plasmaBurns );
		}
		ReadChestWound( args, render );
		body->UpdateVisuals();
	}
	// Early versions could save the incoming ray as the direction of a full chest
	// wound. Refit it to the anatomical frame once, including a bent or prone Marine.
	if ( !render.chestWound.fullTorso || !anim->ModelDef() ) return;
	const bool oldDirection = !render.chestWound.charred && !body->spawnArgs.FindKey( "reprisal_chest_paired" ) &&
	                          !body->spawnArgs.FindKey( "reprisal_chest_sides" );
	const idDict *profile = Profile( body );
	if ( !profile ) return;
	const bool oldMaggot = profile->GetInt("Rneck") == SECOND_HEAD && render.chestWound.joint == anim->GetJointHandle("Chest");
	if ( !oldDirection && !oldMaggot ) return;
	jointHandle_t chest, left, right;
	chestWound_t wound = {};
	wound.charred = render.chestWound.charred;
	if ( TorsoLandmarks(anim,chest,left,right) && MeasureBreast(*body,*profile,chest,left,right,wound) ) {
		StoreTorsoFit( body->spawnArgs, wound, "reprisal_chest_" );
		int sides = render.chestWound.sides;
		if ( oldDirection ) {
			idVec3 origin;
			idMat3 oldAxis, newAxis;
			sides = TORSO_FRONT;
			if ( body->GetJointWorldTransform((jointHandle_t)render.chestWound.joint,gameLocal.time,origin,oldAxis) &&
			     body->GetJointWorldTransform(wound.joint,gameLocal.time,origin,newAxis) &&
			     (render.chestWound.normal*oldAxis) * (wound.normal*newAxis) < 0.0f ) sides = TORSO_BACK;
		}
		body->spawnArgs.SetInt( "reprisal_chest_sides", sides );
		ReadChestWound( body->spawnArgs, render );
		body->UpdateVisuals();
	}
}

static bool MancubusHeadJoint( idAnimator &anim, int joint ) {
	if ( joint < 0 || joint >= anim.NumJoints() ) return false;
	for ( const idMD5Joint *j = &anim.ModelHandle()->GetJoints()[joint]; j; j = j->parent ) {
		if ( !idStr::Icmp(j->name, "Loneck") ) return true;
	}
	return false;
}

static bool CanOpenTorsoSlot( const renderTorsoWound_t &slot, bool ballistic, bool expandScorch = true ) {
	return slot.radius <= 0.0f || (ballistic && (slot.fullTorso ? slot.sides != TORSO_BOTH : slot.charred && expandScorch));
}

static bool FitTorsoHit( idAFEntity_Base &body, const idDict &profile, const renderTorsoWound_t &slot,
		const modelTrace_t &skin, const idVec3 &dir, jointHandle_t chest, jointHandle_t left, jointHandle_t right,
		bool abdomen, bool ballistic, chestWound_t &wound ) {
	if ( ballistic && slot.fullTorso ) {
		// More pellets can reach this point in the same frame. Reuse the saved
		// fit and reject a repeat before rebuilding the model or emitting debris.
		wound.joint = (jointHandle_t)slot.joint;
		wound.normal = slot.normal;
		wound.radius = slot.radius;
		wound.height = slot.height;
		wound.depth = slot.depth;
	} else if ( !(abdomen ? ResolveChestAnchor(&body,profile,wound) : MeasureBreast(body,profile,chest,left,right,wound)) ) {
		return false;
	}
	if ( !ballistic ) return true;
	idVec3 origin;
	idMat3 axis;
	if ( !body.GetJointWorldTransform(wound.joint,gameLocal.time,origin,axis) ) return false;
	if ( !wound.side ) wound.side = TorsoImpactSide( wound.normal*axis, skin.point-origin, skin.normal, dir );
	const int previousSides = slot.sides ? slot.sides : TORSO_FRONT;
	if ( slot.fullTorso && (previousSides & wound.side) ) return false;
	wound.impactPoint = (skin.point-origin)*axis.Transpose();
	wound.impactNormal = skin.normal*axis.Transpose();
	return true;
}

// Resolve a low buckshot entry in the animated abdomen rather than
// projecting every hole to the breastbone. The same test applies to a
// fallen body, with the waist to chest vector replacing world up.
static bool ZombieBellyHit( idAFEntity_Base &body, const modelTrace_t &skin, const idVec3 &dir, chestWound_t &w ) {
	if ( !ZombieOrgans(body) || body.spawnArgs.GetInt(MASK_KEY)&MODEL_IMP_WAIST ) return false;
	idAnimator *rig=body.GetAnimator();
	const jointHandle_t waist=rig->GetJointHandle("Waist"), chest=rig->GetJointHandle("Chest");
	idVec3 base,top; idMat3 axis,chestAxis;
	if ( waist<0 || chest<0 || !body.GetJointWorldTransform(waist,gameLocal.time,base,axis) ||
	     !body.GetJointWorldTransform(chest,gameLocal.time,top,chestAxis) ) return false;
	idVec3 up=top-base;
	const float span=up.Normalize();
	idVec3 delta=skin.point-base;
	const float h=delta*up;
	if ( span<4 || h < -2.f || h>span*.69f || (delta-up*h).LengthSqr()>Square(14.f) ) return false;
	idVec3 normal=skin.normal-up*(up*skin.normal);
	if ( normal.Normalize()<.45f || normal*dir>-.27f ) return false;
	const idMat3 inv=axis.Transpose();
	w.joint=waist;
	w.abdomen=true;
	w.surface=w.triangle=-1;
	w.point=w.impactPoint=delta*inv;
	w.normal=w.impactNormal=normal*inv;
	w.up=up*inv;
	w.side=TORSO_FRONT;
	w.radius=4.75f; w.height=4.2f; w.depth=4.5f;
	return true;
}

static bool FitMancubusShot( idAFEntity_Base &body, const idDict &profile, const modelTrace_t &skin, const idVec3 &dir,
		float chipDamage, chestWound_t &wound, bool allSides, bool expandScorch = false ) {
	idAnimator *anim = body.GetAnimator();
	if ( !skin.material ) return false;
	const char *material = skin.material->GetName();
	const bool torsoPlate = allSides && !idStr::Icmp( material, "models/monsters/mancubus/mancubus_metal" );
	if ( (!torsoPlate && idStr::Icmp(material, "models/monsters/mancubus/mancubus")) ||
	     skin.jointNumber < 0 || skin.jointNumber >= anim->NumJoints() ||
	     profile.GetInt(anim->GetJointName(static_cast<jointHandle_t>(skin.jointNumber))) || MancubusHeadJoint(*anim, skin.jointNumber) ) return false;

	const bool abdomen = DescribeAbdomen( body, skin.point, skin.normal, dir, wound, allSides );
	const renderEntity_t &render = *body.GetRenderEntity();
	const renderTorsoWound_t &slot = abdomen ? render.bellyWound : render.chestWound;
	if ( !CanOpenTorsoSlot( slot, allSides, expandScorch ) ) return false;
	const jointHandle_t chest = anim->GetJointHandle("Chest"), left = anim->GetJointHandle("Luparm"), right = anim->GetJointHandle("Ruparm");
	if ( !abdomen && !MancubusBreastContact(body, skin, dir, chest, left, right, allSides, wound.side) ) return false;
	if ( allSides && slot.fullTorso && ((slot.sides ? slot.sides : TORSO_FRONT) & wound.side) ) return false;
	if ( chipDamage > 0.0f ) {
		const char *key = abdomen ? (wound.side == TORSO_BACK ? "reprisal_belly_back_damage" : "reprisal_belly_damage") :
		                           (wound.side == TORSO_BACK ? "reprisal_chest_back_damage" : "reprisal_chest_damage");
		const float damage = body.spawnArgs.GetFloat(key) + chipDamage;
		body.spawnArgs.SetFloat( key, damage );
		if ( damage < 45.0f ) return false;
	}
	return FitTorsoHit( body, profile, slot, skin, dir, chest, left, right, abdomen, allSides, wound );
}

bool OpenShotMancubusTorso( idEntity *target, const trace_t &contact, const idVec3 &dir, const char *damageName, float scale ) {
	if ( !target || scale <= 0.0f || !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() || target->IsHidden() ||
	     !target->IsType(idAFEntity_Base::Type) ) return false;
	idAFEntity_Base *body = static_cast<idAFEntity_Base *>(target);
	const renderEntity_t &render = *body->GetRenderEntity();
	const bool ballistic = BallisticTorsoDamage(damageName);
	const bool expandScorch = ballistic && Corpse(body) == body;
	if ( (!CanOpenTorsoSlot(render.chestWound,ballistic,expandScorch) && !CanOpenTorsoSlot(render.bellyWound,ballistic,expandScorch)) ||
	     !MancubusModel(*body) || body->GetModelDefHandle() < 0 || (body->health <= 0 && !Corpse(body)) ) return false;
	// The lowered head can cover the breast of a fallen Mancubus. A second
	// trace from its physics hull must not reclassify that head hit as a rib.
	if ( contact.c.id < 0 && MancubusHeadJoint(*body->GetAnimator(), CLIPMODEL_ID_TO_JOINT_HANDLE(contact.c.id)) ) return false;
	const bool bullet = !idStr::Icmpn( damageName, "damage_bullet_", 14 );
	if ( !bullet && !ballistic ) return false;
	const idDict *profile = Profile( body );
	modelTrace_t hit;
	if ( !profile || !gameRenderWorld->ModelTrace(hit, body->GetModelDefHandle(), contact.c.point-dir*24.0f, contact.c.point+dir*56.0f, 0) ) return false;
	const float chip = (bullet || body->health > 0) ? gameLocal.FindEntityDefDict(damageName)->GetFloat("damage")*scale : 0.0f;
	chestWound_t wound = {};
	return FitMancubusShot( *body, *profile, hit, dir, chip, wound, ballistic, expandScorch ) && OpenChestWound( body, wound, damageName );
}

static bool ImpModel( idAFEntity_Base &body ) {
	idAnimator *anim = body.GetAnimator();
	return anim && anim->ModelHandle() && !idStr::IcmpPath(anim->ModelHandle()->Name(), "models/md5/monsters/imp/imp.md5mesh");
}

int ImpChestLimit( idAFEntity_Base &body, const char *damageName ) {
	if ( !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() || body.GetRenderEntity()->chestWound.through ) return 0;
	const bool heavy = BallisticTorsoDamage(damageName);
	const bool light = !idStr::Icmp(damageName,"damage_bullet_pistol") || !idStr::Icmp(damageName,"damage_bullet_machinegun") ||
	                   !idStr::Icmp(damageName,"damage_bullet_chaingun");
	return (heavy || light) && ImpModel(body) ? (heavy ? 3 : 1) : 0;
}

bool DamageImpChest( idAFEntity_Base &body, const trace_t &hit, const idVec3 &direction, int damage, int limit, const idProjectile &shot ) {
	if ( damage <= 0 || body.IsHidden() || body.GetModelDefHandle() < 0 ||
	     body.GetRenderEntity()->shaderParms[SHADERPARM_MD5_CORPSE_PARTS] < 0.0f ) return false;
	idAnimator *anim = body.GetAnimator();
	jointHandle_t chest, left, right;
	if ( !TorsoLandmarks(anim,chest,left,right) ) return false;
	const idDict *profile = Profile( &body );
	if ( !profile ) return false;
	auto limbOrHead = [&](int joint) {
		if ( joint < 0 || joint >= anim->NumJoints() ) return false;
		const char *name = anim->GetJointName(static_cast<jointHandle_t>(joint));
		if ( profile->GetInt(name) ) return true;
		for ( const idMD5Joint *j = &anim->ModelHandle()->GetJoints()[joint]; j; j = j->parent ) {
			if ( j->name.Find("neck",false)>=0 || j->name.Find("head",false)>=0 || j->name.Find("jaw",false)>=0 ) return true;
		}
		return false;
	};
	if ( hit.c.id < 0 && limbOrHead(CLIPMODEL_ID_TO_JOINT_HANDLE(hit.c.id)) ) return false;
	const renderTorsoWound_t &slot = body.GetRenderEntity()->chestWound;
	chestWound_t fit = {};
	if ( slot.fullTorso ) {
		fit.joint = (jointHandle_t)slot.joint; fit.point = slot.point; fit.normal = slot.normal; fit.up = slot.up;
		fit.radius = slot.radius; fit.height = slot.height; fit.depth = slot.depth;
	} else if ( !MeasureBreast(body,*profile,chest,left,right,fit) ) return false;
	idVec3 origin;
	idMat3 axis;
	if ( !body.GetJointWorldTransform(fit.joint,gameLocal.time,origin,axis) ) return false;
	const idVec3 normal = fit.normal*axis, up = fit.up*axis, lateral = normal.Cross(up);
	const float incidence = direction*normal;
	if ( idMath::Fabs(incidence) < 0.30f ) return false;
	const bool back = incidence > 0;
	const int side = back ? TORSO_BACK : TORSO_FRONT;
	const int old = back ? slot.backStage : slot.frontStage;
	const idVec3 plane = origin + fit.point*axis - normal*(back ? 1.5f*fit.depth : 0.0f);
	const float travel = (plane-hit.c.point)*normal / incidence;
	if ( idMath::Fabs(travel) > 46.0f ) return false;
	const idVec3 local = hit.c.point + direction*travel - plane;
	if ( Square(local*lateral / (fit.radius*1.25f)) + Square(local*up / (fit.height*1.2f)) > 1.0f ) return false;
	const bool charred = slot.charred || (body.GetRenderEntity()->burnedParts & MODEL_BURN_TORSO);
	const int existingEntries = back ? slot.backEntries : slot.frontEntries;
	const bool addEntry = !charred && old <= 1 && existingEntries < 3;
	if ( (old >= limit && !addEntry) || (!old && slot.fullTorso && (slot.sides & side)) ) return false;
	modelTrace_t skin;
	if ( gameRenderWorld->ModelTrace(skin,body.GetModelDefHandle(),hit.c.point-direction*18.0f,
	     hit.c.point+direction*32.0f,0) && limbOrHead(skin.jointNumber) ) return false;
	idDict &args = body.spawnArgs;
	if ( addEntry ) {
		const char *entryKey = back ? "reprisal_chest_back_entries" : "reprisal_chest_front_entries";
		const int entries = Min(3,Max(existingEntries,args.GetInt(entryKey))+1);
		args.SetInt( entryKey, entries );
		if ( old == 1 ) {
			renderTorsoWound_t &wound = body.GetRenderEntity()->chestWound;
			(back ? wound.backEntries : wound.frontEntries) = static_cast<byte>(entries);
			body.UpdateVisuals();
		}
	}
	if ( old >= limit ) return true;
	const char *damageKey = back ? "reprisal_chest_back_pellets" : "reprisal_chest_front_pellets";
	static const int stageDamage[] = { 0, 12, 48, 108 };
	static const int stageFragments[] = { 0, 5, 8, 11 };
	const int total = Min(stageDamage[limit], args.GetInt(damageKey) + damage);
	args.SetInt( damageKey, total );
	int stage = old;
	while ( stage < limit && total >= stageDamage[stage+1] ) ++stage;
	if ( stage <= old ) return true;
	if ( !slot.fullTorso ) StoreTorsoFit( args, fit, "reprisal_chest_" );
	args.SetInt( "reprisal_chest_sides", (slot.fullTorso ? slot.sides : 0) | side );
	args.SetInt( back ? "reprisal_chest_back_stage" : "reprisal_chest_front_stage", stage );
	if ( charred ) args.SetBool("reprisal_chest_charred",true);
	ReadChestWound( args, *body.GetRenderEntity() );
	ApplyAppearance( &body );
	idVec3 carried = body.GetPhysics()->GetLinearVelocity();
	carried.Truncate(85.0f);
	const idVec3 outward = back ? -normal : normal;
	const idVec3 outlet = plane+local+outward*1.25f;
	if ( !charred ) {
		ChestImpactBlood( body, outlet, outward, stage );
		if ( gameLocal.world ) gameLocal.world->Mist(outlet,outward,Max(damage,stage*17));
	}
	for ( int n = old+1; n <= stage; ++n ) {
		ThrowFragments( outlet, outward, carried, Max(20.0f,fit.radius*fit.height*fit.depth*0.095f*n),
		                stageFragments[n], SHARED_TISSUE, true, body.entityNumber ^ (side<<7) ^ (n*193),
		                charred ? CHARRED_FRAGMENT : UNBURNT_FRAGMENT, false, shot.PelletVolley() );
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Imp chest %s side %d damage %d stage %d -> %d\n",body.GetName(),side,total,old,stage);
	return true;
}

bool OpenShotCorpseTorso( idEntity *target, const trace_t &contact, const idVec3 &dir, const char *damageName, float scale, const idProjectile &shot ) {
	if ( !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() || scale <= 0.0f || !target || target->IsHidden() ) return false;
	idAFEntity_Base *body = Corpse( target );
	if ( !body || body != target || body->GetModelDefHandle() < 0 ) return false;
	const int impLimit = ImpChestLimit(*body,damageName);
	if ( impLimit ) {
		const int points = gameLocal.FindEntityDefDict(damageName)->GetInt("damage");
		return DamageImpChest(*body,contact,dir,(int)(points*scale),impLimit,shot);
	}
	if ( MancubusModel(*body) ) return OpenShotMancubusTorso( body, contact, dir, damageName, scale );
	const renderTorsoWound_t &slot = body->GetRenderEntity()->chestWound;
	if ( !BallisticTorsoDamage(damageName) ) return false;
	// A later shot to the waist is still valid after the chest opens.
	// Keep the fast rejection for subsequent pellets on the same wound.
	const bool canHitBelly=ShotgunDamage(damageName) && ZombieOrgans(*body) &&
		body->GetRenderEntity()->bellyWound.radius<=0.f && !(body->spawnArgs.GetInt(MASK_KEY)&MODEL_IMP_WAIST);
	bool canHitChest=CanOpenTorsoSlot(slot,true);
	if ( slot.fullTorso && slot.sides && slot.joint >= 0 ) {
		// All pellets in a head-on burst enter the same face. A later one
		// can skip the skinned trace once that face is already open.
		idVec3 origin;
		idMat3 axis;
		if ( body->GetJointWorldTransform((jointHandle_t)slot.joint,gameLocal.time,origin,axis) ) {
			const float entry = -((slot.normal*axis)*dir);
			if ( idMath::Fabs(entry) >= 0.80f && (slot.sides & (entry > 0.0f ? TORSO_FRONT : TORSO_BACK)) ) canHitChest=false;
		}
	}
	if ( !canHitChest && !canHitBelly ) return false;
	const idDict *profile = Profile( body );
	idAnimator *anim = body->GetAnimator();
	modelTrace_t hit;
	if ( !profile || !gameRenderWorld->ModelTrace( hit, body->GetModelDefHandle(), contact.c.point-dir*20.0f,
			contact.c.point+dir*36.0f, 0 ) || !hit.material || hit.jointNumber < 0 || hit.jointNumber >= anim->NumJoints() ) return false;
	const char *material = hit.material->GetName();
	if ( strstr(material,"/weapons/") || strstr(material,"shield") || strstr(material,"sheild") ) return false;
	const idStr struck = anim->GetJointName( static_cast<jointHandle_t>(hit.jointNumber) );
	if ( profile->GetInt(struck) || (struck.Find("chest",false)<0 && struck.Find("rib",false)<0 &&
	     struck.Find("spine",false)<0 && idStr::Icmp(struck,"Shoulders") && idStr::Icmp(struck,"Waist") && idStr::Icmp(struck,"Belly")) ) return false;
	jointHandle_t chest, left, right;
	chestWound_t wound = {};
	if ( !TorsoLandmarks(anim,chest,left,right) ) return false;
	if ( canHitBelly && ZombieBellyHit(*body,hit,dir,wound) )
		return OpenChestWound(body,wound,damageName);
	if ( !canHitChest || !FitTorsoHit( *body, *profile, slot, hit, dir, chest, left, right, false, true, wound ) ) return false;
	return OpenChestWound( body, wound, damageName );
}

bool ChestContact( idAI *body, const idProjectile &projectile, idVec3 shotDirection, const char *damageName, chestWound_t &wound ) {
	const bool rocket = !idStr::Icmp( damageName, "damage_rocketDirect" );
	const bool bfg = projectile.IsType( idBFGProjectile::Type ) &&
		(!idStr::Icmp( damageName, "damage_bfg" ) || !idStr::Icmp( damageName, "damage_bfgFreq" ));
	wound.charred = bfg || !idStr::Icmp( damageName, "damage_plasmablast" );
	const bool heavy = rocket || wound.charred || ShotgunDamage( damageName );
	if ( (!heavy && (idStr::Icmpn( damageName, "damage_bullet_", 14 ) || !MancubusModel( *body ))) ||
	     body->IsHidden() || !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() || idAI::UsesRetailDeath( body ) ||
	     body->GetModelDefHandle() < 0 ) return false;
	const bool ballistic = BallisticTorsoDamage( damageName );
	const renderEntity_t &render = *body->GetRenderEntity();
	const bool canHitChest=CanOpenTorsoSlot(render.chestWound,ballistic);
	const bool canHitBelly=ShotgunDamage(damageName) && ZombieOrgans(*body) && render.bellyWound.radius<=0.f;
	if ( !canHitChest && !canHitBelly && (!MancubusModel(*body) || !CanOpenTorsoSlot(render.bellyWound,ballistic)) ) return false;
	const idDict *profile = Profile( body );
	if ( !profile ) return false;

	const trace_t *contact = projectile.DirectDamageContact();
	const bool direct = contact && contact->c.entityNum == body->entityNumber;
	const idBounds &bounds = body->GetPhysics()->GetAbsBounds();
	idVec3 entry, end;
	if ( direct ) {
		// A solid hull can meet the orb before its ray reaches the animated skin.
		// A rocket's six-unit hull can touch on a corner. Classify the flight
		// line first, then use that corner if the centerline grazed past the skin.
		const idVec3 hit = rocket ? contact->endpos : contact->c.point;
		entry = hit - shotDirection * 24.0f;
		end = hit + shotDirection * Max( 32.0f, bounds.GetRadius( bounds.GetCenter() ) );
	} else if ( bfg && static_cast<const idBFGProjectile &>( projectile ).BeamIsDamaging( body ) ) {
		// The visible tether ends at the target bounds' center. CanDamage can
		// find an alternate exposed point, which does not move the actual beam.
		entry = projectile.GetPhysics()->GetOrigin();
		end = bounds.GetCenter();
		shotDirection = end - entry;
		if ( shotDirection.Normalize() < 0.01f ) return false;
	} else {
		return false;
	}
	modelTrace_t skin;
	if ( !gameRenderWorld->ModelTrace( skin, body->GetModelDefHandle(), entry, end, 0 ) ) {
		if ( !rocket || !direct ) return false;
		const idVec3 corner = contact->c.point - contact->endpos;
		if ( !gameRenderWorld->ModelTrace( skin, body->GetModelDefHandle(), entry + corner, end + corner, 0 ) ) return false;
	}
	if ( !skin.material ) return false;
	if ( !direct ) {
		trace_t obstruction;
		gameLocal.clip.TracePoint( obstruction, entry, skin.point, MASK_SHOT_RENDERMODEL, &projectile );
		if ( obstruction.fraction < 1.0f && obstruction.c.entityNum != body->entityNumber ) return false;
	}
	const char *material = skin.material->GetName();
	if ( strstr( material, "/weapons/" ) || strstr( material, "shield" ) || strstr( material, "sheild" ) ) return false;
	idAnimator *anim = body->GetAnimator();
	if ( skin.jointNumber < 0 || skin.jointNumber >= anim->NumJoints() ) return false;
	if ( direct && !wound.charred && MancubusModel(*body) )
		return FitMancubusShot( *body, *profile, skin, shotDirection, 0.0f, wound, ballistic, ballistic );
	if ( !heavy || (!canHitChest && !canHitBelly) ) return false;
	wound.joint = static_cast<jointHandle_t>( skin.jointNumber );
	const idStr struck( anim->GetJointName( wound.joint ) );
	if ( profile->GetInt( struck ) || struck.Find( "neck", false ) >= 0 || struck.Find( "head", false ) >= 0 ||
	     struck.Find( "jaw", false ) >= 0 || struck.Find( "spike", false ) >= 0 || struck.Find( "backspine", false ) >= 0 ) return false;

	if ( canHitBelly && ZombieBellyHit(*body,skin,shotDirection,wound) ) return true;
	if ( !canHitChest ) return false;
	// Measure the breast between the posed upper-arm sockets. The shared 'Shoulders'
	// joint also weights the middle of the ribcage on the imp and maggot.
	jointHandle_t chest, left, right;
	if ( !TorsoLandmarks(anim,chest,left,right) ) return false;
	// Sabaoth's other shoulder is part of his chassis.
	if ( chest == anim->GetJointHandle("organic_spine_3") && idStr::Icmp(body->GetDamageGroup(wound.joint), "chest") ) return false;
	idVec3 base, l, r;
	idMat3 axis;
	if ( !body->GetJointWorldTransform( chest, gameLocal.time, base, axis ) ||
	     !body->GetJointWorldTransform( left, gameLocal.time, l, axis ) ||
	     !body->GetJointWorldTransform( right, gameLocal.time, r, axis ) ) return false;
	if ( (l-r).LengthSqr() < 16.0f ) {
		// The maintenance zombie's nominal upper-arm sockets can coincide.
		left = anim->GetJointHandle( "Lshldr" );
		right = anim->GetJointHandle( "Rshldr" );
		if ( !body->GetJointWorldTransform( left, gameLocal.time, l, axis ) ||
		     !body->GetJointWorldTransform( right, gameLocal.time, r, axis ) ) return false;
	}
	idVec3 side = l - r;
	const float width = side.Normalize();
	if ( width < 4.0f ) return false;
	const idVec3 shoulders = (l + r) * 0.5f;
	idVec3 forward = body->viewAxis[0] - side * (body->viewAxis[0] * side);
	if ( forward.Normalize() < 0.01f ) return false;
	const idVec3 up = forward.Cross( side );
	const idVec3 offset = skin.point - base;
	const float shoulderHeight = (shoulders - base) * up;
	const float height = offset * up;
	const bool pectoralJoint = struck.Find( "chest", false ) >= 0 || struck.Find( "rib", false ) >= 0;
	if ( anim->GetJointHandle( "Neck_Flesh" ) != INVALID_JOINT ) {
		// Pinky's fleshy ribcage runs below and outside its forward arm sockets.
		// Its authored chest group separates this surface from the hindquarters.
		if ( !pectoralJoint || idStr::Icmp( body->GetDamageGroup( wound.joint ), "chest" ) ) return false;
	} else if ( !pectoralJoint || !BallisticTorsoDamage(damageName) ) {
		if ( idMath::Fabs( (skin.point - shoulders) * side ) > width * 0.68f ) return false;
		if ( shoulderHeight > width * 0.18f ) {
			if ( height < -width * 0.16f || height > shoulderHeight + width * 0.09f ) return false;
		} else if ( !pectoralJoint && idStr::Icmp( struck, "Shoulders" ) && struck.Find( "spine_", false ) < 0 ) {
			// A crouched or four-legged rig has no reliable vertical sternum interval.
			return false;
		}
	}

	return FitTorsoHit( *body, *profile, render.chestWound, skin, shotDirection, chest, left, right, false, ballistic, wound );
}

void OpenExtractionWound(idAI &actor,const idVec3 &point,const idVec3 &forward) {
	if(!Corpse(&actor) || actor.IsHidden() || !g_bloodEffects.GetBool()) return;
	const idDict *profile=Profile(&actor);
	jointHandle_t chest,left,right;
	if(!profile || !TorsoLandmarks(actor.GetAnimator(),chest,left,right)) return;
	chestWound_t w={};
	modelTrace_t hit;
	if(actor.GetModelDefHandle()>=0 && gameRenderWorld->ModelTrace(hit,actor.GetModelDefHandle(),point-forward*12,point+forward*20,0) &&
		FitTorsoHit(actor,*profile,actor.GetRenderEntity()->chestWound,hit,forward,chest,left,right,false,true,w))
		OpenChestWound(&actor,w,"damage_reprisal_stomp");
	if(!g_skipFX.GetBool() && GorePressure()<2) EmitDrops("reprisal_blood_ribbon",point,-forward,gameLocal.time);
}

bool OpenChestWound( idAFEntity_Base *body, chestWound_t wound, const char *damageName ) {
	if ( !body || (!Corpse(body) && (body->health <= 0 || !MancubusModel(*body))) ) return false;
	const bool abdomen = wound.abdomen || (MancubusModel(*body) && wound.joint == body->GetAnimator()->GetJointHandle("Belly"));
	const renderEntity_t &render = *body->GetRenderEntity();
	const renderTorsoWound_t &existing = abdomen ? render.bellyWound : render.chestWound;
	const bool ballistic = wound.side != 0;
	if ( !CanOpenTorsoSlot(existing,ballistic,Corpse(body)==body) ) return false;
	const int previousSides = existing.fullTorso ? (existing.sides ? existing.sides : TORSO_FRONT) : 0;
	if ( ballistic && (previousSides & wound.side) ) return false;
	wound.charred |= existing.charred || (render.burnedParts & MODEL_BURN_TORSO) != 0;
	idVec3 origin, center, normal;
	idMat3 axis;
	if ( !body->GetJointWorldTransform(wound.joint,gameLocal.time,origin,axis) ) return false;
	idDict &args = body->spawnArgs;
	const char *prefix = abdomen ? "reprisal_belly_" : "reprisal_chest_";
	if ( !existing.fullTorso ) {
		const idDict *profile = Profile( body );
		if ( !profile ) return false;
		const bool anchored = ResolveChestAnchor( body, *profile, wound );
		center = origin + wound.point * axis;
		normal = wound.normal * axis;
		if ( !anchored ) {
			body->UpdateVisuals();
			body->Present();
		}
		modelTrace_t skin;
		const float reach = Max( 12.0f, wound.radius * 2.7f );
		if ( !anchored && gameRenderWorld->ModelTrace( skin, body->GetModelDefHandle(), center + normal * reach, center - normal * reach, 0 ) &&
		     skin.jointNumber >= 0 && skin.jointNumber < body->GetAnimator()->NumJoints() && skin.normal * normal > 0.3f &&
		     !profile->GetInt( body->GetAnimator()->GetJointName( static_cast<jointHandle_t>( skin.jointNumber ) ) ) ) {
			center = skin.point;
		}
		wound.point = (center - origin) * axis.Transpose();
		StoreTorsoFit( args, wound, prefix );
	}
	args.SetInt( va("%ssides",prefix), previousSides | wound.side );
	if ( ballistic ) {
		center = origin + wound.impactPoint * axis;
		normal = wound.impactNormal * axis;
	}
	if ( wound.charred ) {
		args.SetBool( va("%scharred",prefix), true );
		if ( !existing.charred ) SetPlasmaBurn( *body, abdomen ? MODEL_BURN_BELLY : MODEL_BURN_CHEST, !idStr::Icmp(damageName,"damage_plasmablast") );
	}
	ReadChestWound( args, *body->GetRenderEntity() );
	// Partitioning isolates the torso from arms crossing it as the ragdoll folds.
	ApplyAppearance( body );
	if ( wound.charred ) return true;

	const idVec3 outlet = center + normal * 1.25f;
	const int seed = body->entityNumber ^ (int(wound.joint) << 6);
	const bool shotgun = ShotgunDamage( damageName );
	if ( shotgun && wound.abdomen ) SpillOrgans(*body,outlet,normal);
	if ( shotgun || !idStr::Icmp( body->GetAnimator()->GetJointName(wound.joint), "Belly" ) ) {
		// Integral of (1-profile^2)^2 over the exposed tissue (profile < 0.79), excluding the folded skin rim.
		const float depth = Min( wound.depth, 0.86f*Min(wound.radius,wound.height) );
		const float volume = 1.34917f * wound.radius * wound.height * depth;
		idVec3 carried = body->GetPhysics()->GetLinearVelocity();
		carried.Truncate( 85.0f );
		ThrowFragments( outlet, normal, carried, volume, shotgun ? 9 : 5, SHARED_TISSUE, true, seed );
	}
	if ( abdomen && gameLocal.world ) gameLocal.world->QueueGoreCue(outlet, idWorldspawn::GORE_CHEST);
	if ( abdomen ) EmitDrops( "reprisal_blood_ribbon", outlet, normal, seed );
	else ChestImpactBlood( *body, outlet, normal, 3 );
	if ( gameLocal.world ) gameLocal.world->SprayBlood( body, outlet, normal, abdomen ? idWorldspawn::SEVER_SPRAY : idWorldspawn::CHEST_SPRAY );
	return true;
}

// The same joint-space fit survives the switch to articulated physics and
// is copied with the torso when a map recycles an AI slot.
bool BeginSoulImpact( idAI &body ) {
	if ( !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() || body.IsHidden() || idAI::UsesRetailDeath(&body) ||
	     (body.health <= 0 && !body.KeepsCorpse()) || body.spawnArgs.GetBool("boss") || body.spawnArgs.FindKey("reprisal_boss_label") ||
	     body.spawnArgs.GetBool("reprisal_portal_baron") || !idStr::Icmpn(body.GetEntityDefName(),"monster_boss_",13) ) return false;
	const idDict *profile = Profile(&body);
	jointHandle_t chest, left, right;
	chestWound_t fit = {};
	if ( !profile || !TorsoLandmarks(body.GetAnimator(),chest,left,right) ||
	     !MeasureBreast(body,*profile,chest,left,right,fit,true) ) {
		// Creatures with no ribcage still get an impact, without cutting arbitrary geometry.
		return body.spawnArgs.GetBool("bleed");
	}
	idDict &args = body.spawnArgs;
	// Replace a previous shallow burn or bullet wound, including its mesh anchor.
	if ( fit.surface < 0 || fit.triangle < 0 ) {
		args.Delete("reprisal_chest_surface");
		args.Delete("reprisal_chest_triangle");
		args.Delete("reprisal_chest_barycentric");
	}
	StoreTorsoFit( args, fit, "reprisal_chest_" );
	args.SetInt( "reprisal_chest_sides", TORSO_BOTH );
	args.SetBool( "reprisal_chest_through", true );
	args.Delete( "reprisal_chest_charred" );
	ReadChestWound( args, *body.GetRenderEntity() );
	ApplyAppearance( &body );
	body.TrackChestPool();
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Soul tunnel %s joint %d radius %.2f height %.2f depth %.2f\n",
		body.GetName(),int(fit.joint),fit.radius,fit.height,fit.depth);
	return true;
}

bool SoulChestFrame( idAI &body, idVec3 &center, idVec3 &normal, float &halfDepth ) {
	const renderTorsoWound_t &cut = body.GetRenderEntity()->chestWound;
	idVec3 origin;
	idMat3 axis;
	if ( !cut.through || body.IsHidden() || cut.joint < 0 || cut.joint >= body.GetAnimator()->NumJoints() ||
	     !body.GetJointWorldTransform((jointHandle_t)cut.joint,gameLocal.time,origin,axis) ) return false;
	normal = cut.normal*axis;
	if ( normal.Normalize() < 0.01f ) return false;
	halfDepth = idMath::ClampFloat(2.0f,20.0f,cut.depth*1.12f);
	center = origin + cut.point*axis - normal*halfDepth;
	return true;
}

void SoulChestBurst( idAI &body, const idVec3 &center, const idVec3 &normal, float halfDepth, int pulse ) {
	if ( !g_bloodEffects.GetBool() || !CoopScenery::GoreRules() ) return;
	// Spend the wall, floor and ceiling trace budget once. Moving fragments
	// can still trail droplets and settle in pools during the following pulses.
	if ( !pulse && gameLocal.world ) {
		gameLocal.world->QueueGoreCue(center, idWorldspawn::GORE_BURST);
		gameLocal.world->BlastBlood(body,center,"damage_soulblast");
	}
	const idPlayer *viewer = gameLocal.GetLocalPlayer();
	if ( !viewer || !gameLocal.InPlayerPVS(&body) || (center-viewer->GetEyePosition()).LengthSqr()>Square(1600.0f) ) return;
	const int seed = (body.entityNumber<<8) ^ (pulse*137);
	idVec3 side, up;
	normal.NormalVectors(side,up);
	float sn, cs;
	idMath::SinCos(2.4f*pulse,sn,cs);
	const idVec3 spoke = side*cs+up*sn;
	idVec3 drift = body.GetPhysics()->GetLinearVelocity();
	drift.Truncate(72.0f);
	const bool detailed = g_goreExtras.GetBool() && (center-viewer->GetEyePosition()).LengthSqr() < Square(950.0f);
	if ( detailed && !pulse && gameLocal.world ) {
		gameLocal.world->BurstWallBlood(body,center);
		// A shared fan for both exits also leaves a mark in a long open hallway.
		gameLocal.world->SprayBlood(&body,center,-normal,idWorldspawn::CHEST_SPRAY);
		gameLocal.world->SprayBlood(&body,center,normal,idWorldspawn::CHEST_SPRAY);
	}
	int pieces = 0;
	for ( int i=0; i<2; ++i ) {
		const float sign = i ? -1.0f : 1.0f;
		const idVec3 outlet = center + normal*(sign*(halfDepth+0.9f));
		idVec3 jet = sign*(normal + spoke*(pulse ? 0.86f : 0.28f));
		jet.Normalize();
		if ( !pulse ) ChestImpactBlood(body,outlet,jet,3);
		else EmitDrops( pulse==3 ? "reprisal_blood_ribbon" : "reprisal_stump_side_stream", outlet,jet,seed^i );
		if ( detailed || !pulse ) {
			const int budget = detailed ? (pulse==0 ? 3 : pulse==3 ? 1 : 2) : 2;
			const float volume = idMath::ClampFloat( 7.0f, 35.0f, halfDepth*halfDepth*0.68f );
			pieces += ThrowFragments(outlet,jet,drift+spoke*(sign*45.0f),volume*(1.0f-0.18f*pulse),
			                         budget,SHARED_TISSUE,true,seed^(i*471));
		}
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Soul burst %s pulse %d fragments %d at %s\n",body.GetName(),pulse,pieces,center.ToString(1));
}

int HeadContact( idAI *body, idEntity *target, const trace_t &hit, const idVec3 &dir, bool forOptic ) {
	if ( body->health <= 0 || body->IsHidden() || (!forOptic && (!g_bloodEffects.GetBool() || idAI::UsesRetailDeath( body ))) ) return 0;
	if ( target != body ) return target == body->CorpseHead() && !target->IsHidden() &&
		idStr::Icmp( body->spawnArgs.GetString( "def_head" ), "head_stump" ) ? HEAD : 0;
	jointHandle_t joint = CLIPMODEL_ID_TO_JOINT_HANDLE( hit.c.id );
	if ( hit.c.id >= 0 && body->GetModelDefHandle() >= 0 ) {
		modelTrace_t modelHit;
		if ( gameRenderWorld->ModelTrace( modelHit, body->GetModelDefHandle(), hit.c.point - dir * 16.0f, hit.c.point + dir * 32.0f, 0 ) )
			joint = static_cast<jointHandle_t>( modelHit.jointNumber );
	}
	idAnimator *anim = body->GetAnimator();
	if ( joint < 0 || joint >= anim->NumJoints() ) return 0;
	const idDict *profile = Profile( body );
	const int bit = profile ? profile->GetInt( anim->GetJointName( joint ) ) : 0;
	if ( profile && ( profile->GetBool( "integratedHead" ) || body->CorpseHead() ) ) {
		if ( bit == HEAD || ( bit == SECOND_HEAD && profile->FindKey( "root32" ) ) ) return bit;
		return 0;
	}
	if ( bit ) return 0; // A mapped limb takes precedence over a shared neck ancestor.
	// Some retail damage zones include the chest and both shoulders. Verify the
	// joint's ancestry before treating it as a head that has no detachable mesh.
	const idMD5Joint *j = anim->ModelHandle()->GetJoints() + joint;
	for ( ; j; j = j->parent ) {
		if ( j->name.Find( "head", false ) >= 0 || j->name.Find( "neck", false ) >= 0 ||
		     j->name.Find( "jaw", false ) >= 0 || j->name.Find( "skull", false ) >= 0 ) return -1;
	}
	return 0;
}

void LethalHeadshot( idAI *body, int part, const trace_t &hit, const idVec3 &dir, const char *damageName ) {
	idVec3 normal = hit.c.normal;
	if ( normal * dir > 0.0f ) normal = -normal;
	const idVec3 point = hit.c.point + normal * 3.0f - dir * 1.5f;
	const int seed = ( body->entityNumber << 8 ) ^ gameLocal.time;
	EmitDrops( "reprisal_headshot_crown", point, normal - dir * 0.45f, seed );
	EmitDrops( "reprisal_headshot_exit", point, dir - body->GetPhysics()->GetGravityNormal() * 0.2f, seed ^ 137 );
	const bool shotgun = ShotgunDamage( damageName );
	// A glancing killing hit can spare the last strip of neck tissue.
	// Keep shotguns, scripted finishers and high-energy dismemberment intact.
	if ( !shotgun && part==HEAD && BallisticLimbShot(damageName) && Corpse(body) &&
	     !(body->spawnArgs.GetInt(MASK_KEY)&HEAD) && !body->CorpseHead() && idMath::Fabs(normal*dir)<.76f ) {
		const idDict *map=Profile(body);
		if ( map && map->GetBool("integratedHead") ) PartialTear(*body,*map,HEAD,HEAD,dir);
	}
	if ( shotgun && part > 0 && Corpse( body ) ) {
		const idDict *profile = Profile( body );
		if ( profile ) Wound( body, *profile, part, 0.0f, dir, damageName, true, true );
	}
	// A shotgun-shattered head already supplied its physical fragments and stains.
	if ( !shotgun || part <= 0 || !(body->spawnArgs.GetInt( MASK_KEY ) & part) ) {
		// An intact head gets a shallow surface wound. Avoid throwing another
		// head's worth of debris, including when a separate head is already loose.
		if ( part <= 0 || !(body->spawnArgs.GetInt( MASK_KEY ) & part) ) {
			const idDict *profile = part > 0 ? Profile( body ) : NULL;
			const float crumbs = profile ? PartVolume( *body, *profile, renderModelManager->CheckModel( profile->GetString("mesh") ), part ) * 0.008f : 2.0f;
			ThrowFragments( point, dir, vec3_origin, crumbs, shotgun ? 6 : 4, HEAD_TISSUE, true, seed );
		}
		if ( gameLocal.world ) gameLocal.world->SprayBlood( body, point, dir, idWorldspawn::SEVER_SPRAY );
	}
}

void FatalContact( idEntity *target, const idVec3 &point, const idVec3 &dir, int clipId, int excess, bool throwPiece, bool aimedShot, const char *damageName ) {
	idEntity *owner=target;
	if(gameLocal.gameType==GAME_COOP && target && target->IsType(idAFAttachment::Type))owner=static_cast<idAFAttachment*>(target)->GetBody();
	idAFEntity_Base *body = CoopFatalLimb(owner,aimedShot) ? static_cast<idAFEntity_Base*>(owner) : Corpse( target );
	if ( !body ) return;
	const idDict *profile = Profile( body );
	if ( profile ) FatalWound( body, *profile, HitPart(body,*profile,target,point,dir,clipId,aimedShot), dir, excess, throwPiece, aimedShot, damageName );
}

// Called once for a live enemy killed by the player's kick or shield. A solid
// hull gives a broad contact, so anchor the burst to the posed skin if possible.
void FatalMelee( idAI &actor, const trace_t &hit, const idVec3 &swing, const idVec3 &forward,
                 int previousMask, bool bash, bool powered ) {
	if ( actor.health > 0 || !Corpse( &actor ) || gameLocal.inCinematic || !actor.spawnArgs.GetBool( "bleed", "1" ) ) return;
	idVec3 point = hit.c.point, normal = hit.c.normal;
	WoundSurface( &actor, &actor, point - swing * 20.0f, hit.c.point, swing, &hit.c.normal, point, normal );
	const idVec3 up = -actor.GetPhysics()->GetGravityNormal();
	const int seed = (actor.entityNumber << 8) ^ gameLocal.time;
	const idVec3 side = forward.Cross( up );
	const idVec3 contact = point - forward * 2.0f;
	ContactBurst( &actor, "remake_blood_shotgun", contact, normal + up * 0.4f, forward, seed );
	if ( powered || bash ) {
		EmitDrops( "reprisal_blood_ribbon", contact, side + up * 0.42f, seed ^ 71 );
		EmitDrops( "reprisal_blood_ribbon", contact, -side + up * 0.42f, seed ^ 195 );
	}

	// Berserk may already have taken a limb on this hit. Never duplicate that
	// cut, pick a head, or disturb a scripted boss's death animation.
	const int mask = actor.spawnArgs.GetInt( MASK_KEY );
	const idDict *profile = Profile( &actor );
	int part = 0;
	idVec3 out = forward;
	if ( profile && mask == previousMask && !actor.GetBindMaster() &&
	     !actor.spawnArgs.GetBool( "boss" ) && !actor.spawnArgs.FindKey( "reprisal_boss_label" ) &&
	     !actor.spawnArgs.GetBool( "reprisal_portal_baron" ) && idStr::Icmpn( actor.GetEntityDefName(), "monster_boss_", 13 ) ) {
		float nearest = idMath::INFINITY;
		for ( int bit = 2; bit <= LAST_PART; bit <<= 1 ) {
			if ( bit == SECOND_HEAD || (mask & bit) || pinkyLegs::IsLeg( actor, bit ) ) continue;
			const char *jointName = profile->GetString( va( "root%d", bit ) );
			if ( !*jointName ) continue;
			const jointHandle_t joint = actor.GetAnimator()->GetJointHandle( jointName );
			idVec3 root; idMat3 axis;
			if ( joint == INVALID_JOINT || !actor.GetJointWorldTransform( joint, gameLocal.time, root, axis ) ) continue;
			const idVec3 delta = root - point;
			const float distance = delta.LengthSqr();
			if ( distance >= nearest ) continue;
			nearest = distance;
			part = bit;
			out = forward * .55f + up * (bash ? .48f : .32f) + side * (delta * side < 0.0f ? -1.0f : 1.0f);
		}
		if ( part ) Wound( &actor, *profile, part, 0.0f, out, "damage_player_kick", true, true );
	}
	// A detached piece already supplies its own spray and ground marks.
	const int added = actor.spawnArgs.GetInt( MASK_KEY ) & ~previousMask;
	if ( !added && gameLocal.world ) gameLocal.world->SprayBlood( &actor, point, forward, idWorldspawn::HEAVY_SPRAY );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Fatal melee %s %s sever=%d prior=%d at %s\n",
		bash ? "bash" : ( powered ? "power" : "kick" ), actor.GetName(), added, previousMask, point.ToString(1) );
}

bool BerserkMelee( idPlayer &attacker, idEntity *target, const trace_t &hit, const idVec3 &swing,
				  const idVec3 &push, float scale, bool kick ) {
	if ( !attacker.PowerUpActive( BERSERK ) || !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() ||
	     !target || target->IsHidden() || scale <= 0.0f ) return false;
	idEntity *owner = WoundBody( target );
	if ( !owner || owner->IsHidden() || !owner->IsType( idAFEntity_Base::Type ) ) return false;
	idAFEntity_Base *body = static_cast<idAFEntity_Base *>( owner );
	if ( target != body && target != body->CorpseHead() ) return false;
	idAI *actor = body->IsType( idAI::Type ) ? static_cast<idAI *>( body ) : NULL;
	const bool alive = actor && actor->health > 0;
	if ( actor && ( actor->team == attacker.team || idAI::UsesRetailDeath( actor ) ) ) return false;
	if ( alive ? !body->fl.takedamage : !Corpse( target ) ) return false;
	const idDict *profile = Profile( body );
	if ( !profile ) return false;

	// Resolve the struck surface on the incoming pose, before damage can start the ragdoll.
	const int part = HitPart( body, *profile, target, hit.c.point, swing, hit.c.id, true );
	const char *damage = kick ? "damage_reprisal_berserk_kick" : "damage_reprisal_berserk_fists";
	if ( alive ) {
		const int before = body->health;
		idEntityPtr<idAFEntity_Base> victim;
		victim = body;
		idEntity *receiver = kick ? body : target;
		receiver->Damage( &attacker, &attacker, push, damage, scale, kick ? INVALID_JOINT : hit.c.id );
		body = victim.GetEntity();
		if ( !body || body->IsHidden() || body->health >= before ) return true;
	}
	if ( !part || ( body->spawnArgs.GetInt( MASK_KEY ) & part ) ) return true;
	const bool head = part == HEAD || part == SECOND_HEAD;
	// Keep the living head and the anatomy used by a scripted boss phase until death.
	if ( alive && body->health > 0 && ( head || body->spawnArgs.FindKey( "reprisal_boss_label" ) ) ) return true;
	if ( alive && body->health <= 0 && !Corpse( body ) ) return true;
	Wound( body, *profile, part, 0.0f, swing, damage, true, true, head );
	return true;
}

static bool ToreFlesh( idAFEntity_Base &body, int oldMask ) {
	int added = body.spawnArgs.GetInt(MASK_KEY) & ~oldMask;
	if ( (added & (8|16)) && pinkyLegs::IsLeg(body,8) ) added &= ~(8|16);
	return added != 0;
}

// Preserve limb masks and existing articulated bodies. No duplicate corpse.
// Skeleton conversion is attached to the existing smoke budget. A model
// without a slot still gets the final skin and never keeps an active thinker.
void AshStep( idEntity &remains, const idVec3 &center, bool close ) {
	if ( !remains.IsType(idAFEntity_Base::Type) ) return;
	idAFEntity_Base *body=static_cast<idAFEntity_Base*>(&remains);
	idDict &args=body->spawnArgs;
	const int due=args.GetInt("rp_ash_due");
	if ( body->health>0 || body->IsHidden() || (args.GetInt(MASK_KEY)&MODEL_IMP_WAIST) ) {
		args.Delete("rp_ash_due");
		return;
	}
	const bool final=gameLocal.time>=due;
	if ( !final && args.GetBool("rp_ash_peel") ) return;
	if ( !final ) {
		args.SetBool("rp_ash_peel",true);
		SetBurnGrade(*body,4);
	} else {
		args.Delete("rp_ash_due");
		args.Delete("rp_ash_peel");
		args.SetInt("reprisal_burn_parts",MODEL_BURN_FRAME|MODEL_BURN_SKELETON|MODEL_BURN_TORSO);
		SetBurnGrade(*body,4);
		args.Delete("shader");
		ReadChestWound(args,*body->GetRenderEntity());
		ApplyAppearance(body);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Burning skeleton %s\n",body->GetName());
	}
	if ( !close || !g_goreExtras.GetBool() || g_performanceMode.GetBool() || g_skipFX.GetBool() || GorePressure() ) return;
	const idVec3 normal=final?idVec3(.51f,-.21f,.54f):idVec3(-.57f,.44f,.49f);
	EmitDrops("reprisal_wound_ash",center,normal,body->entityNumber^due);
	if ( g_chunkLimit.GetInteger()>0 ) {
		ThrowFragments(center,normal,vec3_origin,final?14.f:10.f,2,SHARED_TISSUE,true,
			body->entityNumber^gameLocal.time,CHARRED_FRAGMENT,true);
	}
}

static bool AshSkeleton(idAFEntity_Base *body) {
	if ( !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() || !body || body->health>0 || body->IsHidden() ) return false;
	if ( body->spawnArgs.FindKey("rp_ash_due") ) return true;
	const char *type=body->GetEntityDefName();
	if ( g_goreExtras.GetBool() && !gameLocal.inCinematic &&
	     !body->spawnArgs.GetBool("boss") && !body->spawnArgs.FindKey("reprisal_boss_label") &&
	     !(body->spawnArgs.GetInt(MASK_KEY)&MODEL_IMP_WAIST) &&
	     (!idStr::Icmpn(type,"monster_zombie_",15) || !idStr::Icmpn(type,"monster_zsec_",13) ||
	      !idStr::Icmp(type,"monster_demon_imp")) ) {
		idAnimator *rig=body->GetAnimator();
		bool fits=rig && rig->GetJointHandle("hips")>=0 && rig->GetJointHandle("chest")>=0 &&
			(rig->GetJointHandle("head")>=0 || rig->GetJointHandle("headcontrol")>=0);
		for ( const char *j : {"Luparm","Ruparm","Lloarm","Rloarm","Lhand","Rhand","Lupleg","Rupleg","Lloleg","Rloleg","Lankle_r","Rankle_r"} )
			if ( fits && rig->GetJointHandle(j)<0 ) fits=false;
		if ( fits && gameEdit && gameEdit->ANIM_GetModelFromEntityDef("env_ragdoll_skeleton2") &&
		     gameEdit->ANIM_GetAnimFromEntityDef("env_ragdoll_skeleton2","af_pose") &&
		     declManager->FindSkin("skins/monsters/skeleton/skragdoll2",false) ) {
			body->spawnArgs.Delete("reprisal_hanging");
			if ( gameLocal.world ) gameLocal.world->StartCharredRemains(*body,true);
			if ( !g_performanceMode.GetBool() && !GorePressure() && !g_skipFX.GetBool() &&
			     body->spawnArgs.GetInt("reprisal_smolder_until")>gameLocal.time+1560 ) {
				body->spawnArgs.SetInt("rp_ash_due",gameLocal.time+990);
				SetBurnGrade(*body,3);
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Scorch to bone %s\n",body->GetName());
			} else AshStep(*body,vec3_origin,false);
			return true;
		}
	}
	return false;
}

bool Hit( idEntity *target, const idVec3 &point, const idVec3 &dir, const char *damageName, float scale, int clipId, bool throwPiece ) {
	if ( scale > 0.0f && CoopScenery::GoreRules() && g_bloodEffects.GetBool() && IsDetachedLimb( target ) &&
	     !target->IsHidden() && BallisticLimbShot( damageName ) &&
	     static_cast<idCorpsePiece *>( target )->SplitJoint( point, dir, clipId, damageName, scale ) ) return true;
	// A shotgun can shatter a part as it separates from the body. A later shot
	// at a loose limb moves its existing rigid body, after leaving the usual wound.
	if ( IsThermalBreakDamage( damageName ) && IsDetachedLimb( target ) && CoopScenery::GoreRules() && g_bloodEffects.GetBool() && scale > 0.0f ) {
		static_cast<idCorpsePiece *>( target )->Shatter( point, dir, damageName );
		return true;
	}
	if ( IsDetachedLimb( target ) && CoopScenery::GoreRules() && g_bloodEffects.GetBool() &&
	     scale > 0.0f && damageName && ( ShotgunDamage( damageName ) || ConventionalBlastDirect( damageName ) ) ) return true;
	idAFEntity_Base *body = Corpse( target );
	if ( !body || !damageName || !*damageName ) return false;
	if ( (body->GetRenderEntity()->burnedParts & MODEL_BURN_FRAME) || body->spawnArgs.FindKey("rp_ash_due") ) return true;
	if ( IsThermalBreakDamage( damageName ) ) {
		const idDict *profile = Profile( body );
		if ( scale > 0.0f && (profile || body->spawnArgs.GetBool("bleed")) ) {
			const bool bolt = !idStr::Icmp(damageName,"damage_plasmablast");
			if ( profile && g_goreExtras.GetBool() ) {
				const bool high=!idStr::Icmp(damageName,"damage_reprisal_gauss") || !idStr::Icmp(damageName,"damage_bfg");
				if ( bolt && gameLocal.time>=body->spawnArgs.GetInt("reprisal_next_scorch") ) {
					body->spawnArgs.SetInt("reprisal_next_scorch",gameLocal.time+45);
					body->spawnArgs.SetInt("reprisal_scorches",Min(5,1+body->spawnArgs.GetInt("reprisal_scorches")));
				}
				if ( (high || (bolt && body->spawnArgs.GetInt("reprisal_scorches")==5)) && AshSkeleton(body) ) return true;
			}
			SetBurnGrade(*body,bolt ? body->spawnArgs.GetInt("reprisal_burn_grade")+1 : 4);
		}
		if ( profile && scale > 0.0f ) {
			const int prior = body->spawnArgs.GetInt(MASK_KEY);
			Wound( body, *profile, HitPart( body, *profile, target, point, dir, clipId ), 0.0f, dir, damageName, true, true );
			if ( gameLocal.world && BFGDamage(damageName) && ToreFlesh(*body,prior) )
				gameLocal.world->BlastBlood( *body, point, damageName );
		}
		return true;
	}
	if ( scale > 0.0f && DirectBlast( target, point, damageName ) ) return true;
	const idDict *profile = Profile( body );
	if ( !profile ) return false;
	// Pellets arriving after the killing pellet still belong to this shot.
	const idDict *damage = gameLocal.FindEntityDefDict( damageName, false );
	if ( damage ) {
		const int bit=HitPart(body,*profile,target,point,dir,clipId);
		const float points=damage->GetFloat("damage")*scale;
		Wound(body,*profile,bit,points,dir,damageName,throwPiece);
		if ( BallisticLimbShot(damageName) && points>0 ) CranialContact(*body,bit,point,dir,int(points));
	}
	return true;
}

// Called only after death resolution, or for an existing articulated corpse.
static void SeverBlastLimbs( idAFEntity_Base *body, const idDict &profile, const idVec3 &origin, const char *damageName ) {
	const idVec3 center = body->GetPhysics()->GetAbsBounds().GetCenter();
	const idVec3 up = -body->GetPhysics()->GetGravityNormal();
	idVec3 dir = center - origin;
	if ( dir.Normalize() < 0.01f ) dir = up;
	const int seed = body->entityNumber;
	const int missing = body->spawnArgs.GetInt( MASK_KEY );
	for ( int bit = 2; bit <= LAST_PART; bit <<= 1 ) {
		if ( bit == SECOND_HEAD || (missing & bit) ) continue;
		const char *root = profile.GetString( va( "root%d", bit ) );
		if ( !*root ) continue;
		const jointHandle_t joint = body->GetAnimator()->GetJointHandle( root );
		idVec3 point;
		idMat3 axis;
		if ( joint == INVALID_JOINT || !body->GetJointWorldTransform( joint, gameLocal.time, point, axis ) ) continue;
		idVec3 out = point - origin + (point - center) * 1.4f;
		if ( out.Normalize() < 0.01f ) out = dir;
		Wound( body, profile, bit, 0.0f, out, damageName, true, true );
		if ( !(body->spawnArgs.GetInt( MASK_KEY ) & bit) || pinkyLegs::IsLeg(*body,bit) ) continue;
		EmitDrops( "reprisal_blast_stream", point, out, seed ^ bit );
		if ( gameLocal.world ) gameLocal.world->DropBlood( point, out * 220.0f, -up, seed ^ bit );
	}
	// Further blasts can push this ragdoll without duplicating limbs or their blood effects.
	if ( !ToreFlesh(*body,missing) ) return;
	if ( gameLocal.world ) {
		gameLocal.world->QueueGoreCue(center, idWorldspawn::GORE_BURST);
		gameLocal.world->BlastBlood( *body, center, damageName );
		gameLocal.world->SprayBlood( body, center, dir, idWorldspawn::SEVER_SPRAY );
	}
}

// A confirmed phase kill is a single burst. Sample each piece in the final pose
// and emit burnt fragments directly, without simulating whole detached limbs.
static void PhaseRupture( idAFEntity_Base &body, const idDict *profile, const idVec3 &point, const idVec3 &beam ) {
	const idVec3 up = -body.GetPhysics()->GetGravityNormal();
	const idVec3 center = body.GetPhysics()->GetAbsBounds().GetCenter();
	const int seed = (body.entityNumber << 8) ^ gameLocal.time;
	const int old = body.spawnArgs.GetInt(MASK_KEY);
	const int budget = Min(32, SpentCasings::AvailableFleshSlots());
	const int marks = gameLocal.world ? gameLocal.world->GetWorldBloodCount() : 0;
	int added = 0, retired = 0, debris = 0, fragmentParts = 0;
	idRenderModel *mesh = profile ? renderModelManager->CheckModel(profile->GetString("mesh")) : NULL;
	if ( mesh && !mesh->IsDefaultModel() && mesh->NumJoints() == body.GetAnimator()->NumJoints() ) {
		// Share the per-kill limit across every remaining root. In particular
		// the Maggot's second head and third arm come after both legs.
		int remaining = 0;
		for ( int bit = 1; bit <= LAST_PART; bit <<= 1 ) {
			if ( !(old & bit) && profile->FindKey(va("root%d",bit)) && !pinkyLegs::IsLeg(body,bit) ) ++remaining;
		}
		for ( int bit = 1; bit <= LAST_PART; bit <<= 1 ) {
			if ( old & bit ) continue;
			const char *jointName = profile->GetString(va("root%d",bit));
			if ( !*jointName ) continue;
			const jointHandle_t root = body.GetAnimator()->GetJointHandle(jointName);
			idVec3 cut;
			idMat3 axis;
			if ( root == INVALID_JOINT || !body.GetJointWorldTransform(root,gameLocal.time,cut,axis) ) continue;
			if ( bit == HEAD ) {
				const idAFAttachment *head = body.CorpseHead();
				if ( head ? head->IsHidden() || !idStr::Icmp(body.spawnArgs.GetString("def_head"),"head_stump")
				          : !profile->GetBool("integratedHead") ) continue;
			}
			if ( pinkyLegs::IsLeg(body,bit) ) {
				pinkyLegs::DamageLeg(body,bit,0.0f,true,beam);
				continue;
			}
			const int share = Max(3, (budget - debris) / Max(1,remaining));
			--remaining;
			const int priorCut = old & profile->GetInt(va("child%d",bit));
			retired |= priorCut;
			added |= bit;
			body.spawnArgs.Delete(va("remake_wound_%d",bit));
			idVec3 origin = cut;
			const float volume = budget - debris >= 3 ? PartVolume(body,*profile,mesh,bit,&origin,priorCut) : 0.0f;
			const fragmentRegion_t region = FragmentRegion(bit,jointName);
			// Spread out from the body, even when the beam is almost vertical.
			idVec3 radial = origin - center;
			radial -= up * (radial * up);
			if ( radial.Normalize() < 0.1f ) radial.Zero();
			idVec3 out = radial + beam * 0.48f + up * (region == HEAD_TISSUE ? 1.15f : 0.38f);
			if ( out.Normalize() < 0.01f ) out = up;
			if ( volume > 0.0f ) {
				const int limit = Min(share,region == LEG_TISSUE ? 9 : 7);
				const int count = ThrowFragments(origin,out,radial*88.0f + up*38.0f,volume*0.88f,limit,region,false,seed^bit,PHASE_FRAGMENT);
				if ( count ) fragmentParts |= bit;
				debris += count;
			}
			EmitDrops("reprisal_blast_stream",cut,out,seed^bit);
			if ( gameLocal.world ) gameLocal.world->DropBlood(cut,out*260.0f,-up,seed^bit);
		}
	}
	if ( retired ) {
		const int active = body.spawnArgs.GetInt("reprisal_stump_active");
		const int pending = body.spawnArgs.GetInt("reprisal_stump_pool_pending",va("%d",active));
		body.spawnArgs.SetInt("reprisal_stump_active",active & ~retired);
		body.spawnArgs.SetInt("reprisal_stump_pool_pending",pending & ~retired);
	}
	if ( added ) {
		// Mechanical legs may already have updated the mask. Refit the entire
		// remaining torso once, including all heads and any prior partial cuts.
		body.spawnArgs.SetInt(MASK_KEY,body.spawnArgs.GetInt(MASK_KEY) | added);
		ApplyAppearance(&body);
		if ( body.IsActiveAF() ) body.GetAFPhysics()->WakeUnsupportedCorpse();
	} else if ( !profile ) {
		debris = ThrowFragments(center,beam,vec3_origin,650.0f,8,SHARED_TISSUE,false,seed,PHASE_FRAGMENT);
	}
	if ( gameLocal.world ) {
		gameLocal.world->QueueGoreCue(center, idWorldspawn::GORE_BURST);
		gameLocal.world->BlastBlood( body, center, "damage_bfgFreq" );
	}
	EmitDrops("reprisal_flesh_burst",point,-beam,seed^137);
	idVec3 side = beam.Cross(up);
	if ( side.Normalize() < 0.01f ) side = up.ToMat3()[1];
	for ( int sign : { -1, 1 } )
		EmitDrops("reprisal_blood_ribbon",point,side*float(sign)+up*.4f,seed^(sign*313));
	if ( gameLocal.world ) gameLocal.world->SprayBlood(&body,point,beam,idWorldspawn::SEVER_SPRAY);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Phase rupture %s prior=%d parts=%d chunks=%d debris=%d marks=%d\n",
		body.GetName(),old,added,fragmentParts,debris,gameLocal.world ? gameLocal.world->GetWorldBloodCount()-marks : 0);
}

static void ExposeScorchedRibs( idAFEntity_Base &body, const idDict &profile ) {
	if ( !g_goreExtras.GetBool() || body.IsHidden() || body.spawnArgs.GetBool("boss") ||
	     body.spawnArgs.GetInt(MASK_KEY)&MODEL_IMP_WAIST || body.GetRenderEntity()->chestWound.through ) return;
	idAnimator *rig=body.GetAnimator();
	jointHandle_t chest,left,right;
	chestWound_t fit={};
	if ( !rig || !TorsoLandmarks(rig,chest,left,right) ||
	     !MeasureBreast(body,profile,chest,left,right,fit) ) return;
	// Keep the far shell intact. Use the same anatomical fit as the
	// ballistic opening even if the projectile entered through a limb.
	idDict &args=body.spawnArgs;
	fit.depth*=.84f;
	if ( fit.surface<0 || fit.triangle<0 ) {
		args.Delete("reprisal_chest_surface");
		args.Delete("reprisal_chest_triangle");
		args.Delete("reprisal_chest_barycentric");
	}
	StoreTorsoFit(args,fit,"reprisal_chest_");
	// Open both sides from one fit, with the original closed core
	// separating them even when the corpse falls on its chest.
	args.SetInt("reprisal_chest_sides",TORSO_BOTH);
	args.Delete("reprisal_chest_front_stage");
	args.Delete("reprisal_chest_back_stage");
	args.Delete("reprisal_chest_through");
	args.SetBool("reprisal_chest_charred",true);
	args.SetInt("reprisal_burn_parts",args.GetInt("reprisal_burn_parts")|MODEL_BURN_SKELETON|MODEL_BURN_TORSO);
	ReadChestWound(args,*body.GetRenderEntity());
	ApplyAppearance(&body);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Scorched ribs %s radius %.2f height %.2f\n",body.GetName(),fit.radius,fit.height);
}

void ThermalKill( idAI *actor, const idEntity &inflictor, idVec3 direction, const char *damageName, int location ) {
	if ( !actor || actor->IsHidden() || actor->health > 0 || !actor->DeathConfirmed() ||
	     !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() ) return;
	if ( direction.Normalize() < 0.01f ) direction = -actor->GetPhysics()->GetGravityNormal();
	idAFEntity_Base *body = Corpse( actor );
	const idDict *profile = body ? Profile( body ) : NULL;
	const idVec3 *contact = inflictor.IsType(idWeapon::Type) && !idStr::Icmp(damageName,"damage_bfgFreq") ?
		static_cast<const idWeapon &>(inflictor).PhaseBeamContact() : NULL;
	const idVec3 point = contact ? *contact : inflictor.GetPhysics()->GetOrigin();
	const bool phase = contact && body && !gameLocal.inCinematic && !actor->spawnArgs.GetBool("boss") &&
		!actor->spawnArgs.FindKey("reprisal_boss_label") && !actor->spawnArgs.GetBool("reprisal_portal_baron") &&
		idStr::Icmpn(actor->GetEntityDefName(),"monster_boss_",13) && (profile || actor->spawnArgs.GetBool("bleed","1"));
	if ( !profile && !phase ) {
		// The Seeker and bosses own their scripted deaths. Small demons that
		// normally dissolve only shed short-lived cinders.
		const char *type = actor->GetEntityDefName();
		if ( !idStr::Icmpn( type, "monster_boss_", 13 ) || actor->spawnArgs.GetBool( "reprisal_portal_baron" ) ) return;
		const bool dissolve = idAI::UsesRetailDeath( actor );
		if ( !dissolve && (!body || !actor->spawnArgs.GetBool( "bleed", "1" )) ) return;
		const idBounds bounds = actor->GetPhysics()->GetAbsBounds();
		const idVec3 size = bounds[1] - bounds[0];
		const float volume = idMath::ClampFloat( 150.0f, 1600.0f, 0.06f * size.x * size.y * size.z );
		ThrowFragments( bounds.GetCenter(), direction, vec3_origin, volume, 5, SHARED_TISSUE, false, actor->entityNumber, FragmentHeat( damageName ), dissolve );
		if ( dissolve ) return;
		if ( gameLocal.world && BFGDamage(damageName) ) gameLocal.world->BlastBlood( *body, bounds.GetCenter(), damageName );
	}
	SmolderContact( *body, point, -direction, false );
	const bool bolt = !idStr::Icmp( damageName, "damage_plasmablast" );
	int part = 0;
	if ( bolt && profile ) {
		if ( location >= 0 && location < body->GetAnimator()->NumJoints() )
			part = profile->GetInt( body->GetAnimator()->GetJointName( static_cast<jointHandle_t>(location) ) );
		if ( part >= FIRST_DISTAL ) part = profile->GetInt( va( "parent%d", part ) );
		// A centre-mass kill breaks the nearest attachment, leaving the rest of the silhouette intact.
		if ( !part ) {
			float nearest = idMath::INFINITY;
			for ( int bit = 1; bit <= LAST_PART; bit <<= 1 ) {
				const char *root = profile->GetString( va( "root%d", bit ) );
				if ( !*root || (body->spawnArgs.GetInt(MASK_KEY) & bit) ) continue;
				const jointHandle_t joint = body->GetAnimator()->GetJointHandle( root );
				idVec3 pos; idMat3 axis;
				if ( joint == INVALID_JOINT || !body->GetJointWorldTransform( joint, gameLocal.time, pos, axis ) ) continue;
				const float distance = (pos-point).LengthSqr();
				if ( distance < nearest ) { nearest = distance; part = bit; }
			}
		}
	}
	// Only the primary impact or an extreme point-blank blast consumes the flesh.
	const bool core=!idStr::Icmp(damageName,"damage_bfg") || !idStr::Icmp(damageName,"damage_reprisal_gauss") ||
		(!idStr::Icmp(damageName,"damage_bfgSplash") && actor->health<=-80 &&
		 (point-body->GetPhysics()->GetAbsBounds().GetCenter()).LengthSqr()<Square(92.f));
	if ( core && !phase && profile && AshSkeleton(body) ) return;
	if ( profile && !idStr::Icmp(damageName,"damage_reprisal_gauss") ) ExposeScorchedRibs(*body,*profile);
	SetBurnGrade(*body,bolt ? 2 : 4);
	if ( gameLocal.world ) gameLocal.world->StartCharredRemains( *body, true );
	if ( phase ) {
		PhaseRupture(*body,profile,point,direction);
		return;
	}
	if ( !profile ) return;
	const int prior = body->spawnArgs.GetInt(MASK_KEY);
	for ( int bit = 1; bit <= LAST_PART; bit <<= 1 ) {
		if ( (!bolt || part == bit) && profile->FindKey( va( "root%d", bit ) ) )
			Wound( body, *profile, bit, 0.0f, direction, damageName, true, true );
	}
	if ( gameLocal.world && BFGDamage(damageName) && ToreFlesh(*body,prior) ) {
		const idVec3 center = body->GetPhysics()->GetAbsBounds().GetCenter();
		gameLocal.world->QueueGoreCue(center, idWorldspawn::GORE_BURST);
		gameLocal.world->BlastBlood( *body, center, damageName );
	}
}

bool DirectBlast( idEntity *target, const idVec3 &origin, const char *damageName ) {
	if ( !ConventionalBlastDirect( damageName ) ) return false;
	idAFEntity_Base *body = Corpse( target );
	const idDict *profile = body ? Profile( body ) : NULL;
	if ( !profile ) return false;
	SeverBlastLimbs( body, *profile, origin, damageName );
	return true;
}

static void BlastParts( idAFEntity_Base *body, const idDict &profile, const idVec3 &origin, const idDict &damage, float amount ) {
	const float radius = Max( 1.0f, damage.GetFloat("radius","50") );
	const int prior = body->spawnArgs.GetInt(MASK_KEY);
	const char *damageName = damage.GetString( "classname" );
	for ( int bit = 1; bit <= LAST_PART; bit <<= 1 ) {
		const jointHandle_t j = body->GetAnimator()->GetJointHandle( profile.GetString(va("root%d",bit)) );
		idVec3 pos; idMat3 axis;
		if ( j == INVALID_JOINT || !body->GetJointWorldTransform(j,gameLocal.time,pos,axis) ) continue;
		const idVec3 dir = pos - origin;
		const float proximity = Max( 0.0f, 1.0f - dir.Length() / radius );
		Wound( body, profile, bit, amount * proximity, dir, damageName );
	}
	if ( gameLocal.world && ConventionalBlastSplash(damageName) && idStr::Icmp(damageName,"damage_explodingbarrel") && ToreFlesh(*body,prior) )
		gameLocal.world->BlastBlood( *body, body->GetPhysics()->GetAbsBounds().GetCenter(), damageName );
}

bool FatalBlast( idEntity *target, const idVec3 &origin, const idDict &damage, int excess, float scale ) {
	idAFEntity_Base *body = Corpse( target );
	const idDict *profile = body ? Profile(body) : NULL;
	if ( !profile ) return false;
	const char *damageName = damage.GetString( "classname" );
	if ( IsThermalBreakDamage( damageName ) ) return true;
	if ( ConventionalBlastSplash( damageName ) && scale >= 0.35f ) SeverBlastLimbs( body, *profile, origin, damageName );
	else if ( excess > 0 ) BlastParts( body, *profile, origin, damage, excess );
	return true;
}

bool Blast( idEntity *target, const idVec3 &origin, const char *damageName, float scale ) {
	if ( scale > 0.0f && ConventionalBlastSplash( damageName ) && target && target->IsType( idCorpsePiece::Type ) &&
	     target->spawnArgs.GetBool( "remakeCorpse" ) && CoopScenery::GoreRules() && g_bloodEffects.GetBool() ) {
		// The subsequent physics pass throws the severed limb intact.
		return true;
	}
	idAFEntity_Base *body = Corpse( target );
	const idDict *profile = body ? Profile(body) : NULL;
	if ( !profile ) return false;
	if ( IsThermalBreakDamage( damageName ) ) return true;
	// A separate head is enumerated by the same radius query as its body.
	if ( target == body ) {
		const idDict *damage = gameLocal.FindEntityDefDict( damageName, false );
		if ( ConventionalBlastSplash( damageName ) && scale >= 0.35f ) SeverBlastLimbs( body, *profile, origin, damageName );
		else if ( damage ) BlastParts( body, *profile, origin, *damage, damage->GetFloat("damage") * scale );
	}
	return true;
}

void CopyWounds( const idAFEntity_Base *source, idDict &args ) {
	const idKeyValue *kv = NULL;
	while ( (kv=source->spawnArgs.MatchPrefix("remake_wound_",kv)) != NULL )
		args.Set( kv->GetKey(), kv->GetValue() );
	kv = NULL;
	while ( (kv = source->spawnArgs.MatchPrefix( "reprisal_stump_", kv )) != NULL )
		args.Set( kv->GetKey(), kv->GetValue() );
	kv = NULL;
	while ( (kv = source->spawnArgs.MatchPrefix( "reprisal_pinky_oil_", kv )) != NULL )
		args.Set( kv->GetKey(), kv->GetValue() );
	args.SetInt( MASK_KEY, source->spawnArgs.GetInt(MASK_KEY) );
	if ( source->spawnArgs.FindKey("reprisal_hanging") ) args.SetInt("reprisal_hanging",source->spawnArgs.GetInt("reprisal_hanging"));
	if ( source->spawnArgs.FindKey("reprisal_burn_prior_shader") ) args.Set("shader",source->spawnArgs.GetString("shader",SpentCasings::charredMaterial));
	if ( source->spawnArgs.FindKey("reprisal_sealed_stumps") ) args.SetInt( "reprisal_sealed_stumps", source->spawnArgs.GetInt("reprisal_sealed_stumps") );
	CopyTorsoKeys( source->spawnArgs, args );
	kv = NULL;
	while ( (kv = source->spawnArgs.MatchPrefix( "reprisal_burn_", kv )) != NULL )
		args.Set( kv->GetKey(), kv->GetValue() );
	if ( !idStr::Icmp( source->GetEntityDefName(), "monster_demon_mancubus" ) ) {
		for ( const char *key : { "reprisal_limb_damage_2", "reprisal_limb_damage_4", "reprisal_broken_cannon" } ) {
			const idKeyValue *entry = source->spawnArgs.FindKey( key );
			if ( entry ) args.Set( key, entry->GetValue() );
		}
	}
	static const char *const podKeys[] = { "remake_launcher_left_hp", "remake_launcher_right_hp" };
	for ( const char *key : podKeys ) {
		if ( source->spawnArgs.FindKey(key) ) args.SetInt( key, source->spawnArgs.GetInt(key) );
	}
}

void Reset( idAFEntity_Base *body ) {
	if ( body->spawnArgs.FindKey("reprisal_vest_missing") ) {
		body->GetRenderEntity()->shaderParms[SHADERPARM_MD5_WEAR_LEFT]=0;
		body->UpdateVisuals();
	}
	if ( MancubusModel( *body ) ) {
		renderEntity_t &render = *body->GetRenderEntity();
		render.shaderParms[SHADERPARM_MD5_WEAR_LEFT] = render.shaderParms[SHADERPARM_MD5_WEAR_RIGHT] = 0.0f;
		render.hModel = body->GetAnimator()->ModelHandle();
		body->UpdateVisuals();
	}
	body->spawnArgs.Delete( "reprisal_broken_cannon" );
	for ( const char *prefix : { "reprisal_limb_damage_", "reprisal_saw_", "reprisal_trail_", "reprisal_palm_", "reprisal_dragon_", "reprisal_hook_", "reprisal_vent_", "reprisal_rupture_", "reprisal_injury_" } ) {
		while ( const idKeyValue *entry = body->spawnArgs.MatchPrefix( prefix ) ) body->spawnArgs.Delete( entry->GetKey() );
	}
	while ( const idKeyValue *entry = body->spawnArgs.MatchPrefix("reprisal_pinky_oil_") ) body->spawnArgs.Delete( entry->GetKey() );
	body->spawnArgs.Delete( "reprisal_sealed_stumps" );
	body->spawnArgs.Delete("reprisal_hanging");
	body->GetRenderEntity()->hangingParts=0;
	body->GetRenderEntity()->sealedStumps = 0;
	while ( const idKeyValue *entry = body->spawnArgs.MatchPrefix("reprisal_vest_") ) body->spawnArgs.Delete( entry->GetKey() );
	idEntity *surfaces[] = { body, body->CorpseHead() };
	for ( idEntity *surface : surfaces ) {
		if ( !surface ) continue;
		surface->spawnArgs.Delete("reprisal_burn_grade");
		const idKeyValue *prior = surface->spawnArgs.FindKey( "reprisal_burn_prior_shader" );
		if ( prior ) {
			const idStr shader = prior->GetValue();
			if ( shader.Length() ) surface->spawnArgs.Set( "shader", shader );
			else surface->spawnArgs.Delete( "shader" );
			surface->GetRenderEntity()->customShader = shader.Length() ? declManager->FindMaterial( shader ) : NULL;
			surface->spawnArgs.Delete( "reprisal_burn_prior_shader" );
			surface->UpdateVisuals();
		}
		surface->spawnArgs.Delete( "reprisal_burn_plasma" );
		surface->GetRenderEntity()->plasmaBurns = 0;
		if ( !surface->GetRenderEntity()->burnedParts ) continue;
		surface->spawnArgs.Delete( "reprisal_burn_parts" );
		surface->spawnArgs.Delete( "reprisal_burn_pos_x" );
		surface->spawnArgs.Delete( "reprisal_burn_pos_y" );
		surface->GetRenderEntity()->burnedParts = 0;
		surface->GetRenderEntity()->burnPositiveX = surface->GetRenderEntity()->burnPositiveY = 0;
		if ( surface->GetAnimator() ) surface->GetRenderEntity()->hModel = surface->GetAnimator()->ModelHandle();
		surface->UpdateVisuals();
	}
	const bool hadTorsoWounds = body->GetRenderEntity()->HasTorsoWound();
	for ( const char *prefix : { "reprisal_chest_", "reprisal_belly_" } ) {
		const idKeyValue *key;
		while ( (key = body->spawnArgs.MatchPrefix(prefix)) != NULL ) body->spawnArgs.Delete( key->GetKey() );
	}
	if ( hadTorsoWounds ) {
		body->GetRenderEntity()->chestWound = renderTorsoWound_t();
		body->GetRenderEntity()->bellyWound = renderTorsoWound_t();
		body->GetRenderEntity()->hModel = body->GetAnimator()->ModelHandle();
		body->UpdateVisuals();
	}
	body->SetModelBlood( NULL );
	if ( body->CorpseHead() ) body->CorpseHead()->SetModelBlood( NULL );
	if ( body->spawnArgs.GetInt(MASK_KEY) ) {
		body->GetRenderEntity()->hModel = body->GetAnimator()->ModelHandle();
		body->GetRenderEntity()->shaderParms[SHADERPARM_MD5_CORPSE_PARTS] = 0;
		body->spawnArgs.Delete(MASK_KEY);
		idPhysics_AF *physics = body->GetAFPhysics();
		for ( int i=0;i<physics->GetNumClipModels();++i ) {
			const idStr contents=va("remake_body_contents_%d",i),clip=va("remake_body_clip_%d",i);
			if ( body->spawnArgs.FindKey(contents) ) {
				physics->SetContents(body->spawnArgs.GetInt(contents),i);
				physics->GetBody(i)->SetClipMask(body->spawnArgs.GetInt(clip));
				body->spawnArgs.Delete(contents); body->spawnArgs.Delete(clip);
			}
		}
		body->UpdateVisuals();
	}
	ResetCranial(*body,0);
	if ( body->CorpseHead() ) ResetCranial(*body->CorpseHead(),0);
	while ( const idKeyValue *entry = body->spawnArgs.MatchPrefix( "remake_wound_" ) ) body->spawnArgs.Delete( entry->GetKey() );
}
}

static bool BurnSurface( idEntity *target, const idVec3 &point, const idVec3 &normal,
                         int jointNumber, modelWoundType_t type, float size ) {
	idEntity *owner = WoundBody( target );
	if ( !g_bloodEffects.GetBool() || !owner || !owner->IsType( idAFEntity_Base::Type ) ) return true;
	idAFEntity_Base *body = static_cast<idAFEntity_Base *>( owner );
	const idDict *profile = Profile( body );
	idAnimator *anim = target->GetAnimator();
	if ( !profile || !anim || jointNumber < 0 || jointNumber >= anim->NumJoints() ) return true;
	const jointHandle_t joint = static_cast<jointHandle_t>( jointNumber );
	const bool separateHead = target != body && target == body->CorpseHead();
	int part = separateHead ? MODEL_BURN_SEPARATE_HEAD : profile->GetInt( anim->GetJointName( joint ) );
	if ( !part && !body->CorpseHead() ) {
		// Some demon rigs keep the head in the torso mesh for ballistic damage.
		for ( const idMD5Joint *j = &anim->ModelHandle()->GetJoints()[joint]; j; j = j->parent ) {
			if ( j->name.Find("head",false) >= 0 || j->name.Find("jaw",false) >= 0 ||
			     j->name.Find("skull",false) >= 0 || j->name.Find("neck",false) >= 0 ) {
				part = MODEL_BURN_INTEGRATED_HEAD;
				break;
			}
		}
	}
	renderEntity_t &render = *target->GetRenderEntity();
	idDict &args = target->spawnArgs;
	if ( !part && target == body && !(render.burnedParts & MODEL_BURN_TORSO) && Corpse(body) == body ) {
		render.burnedParts |= MODEL_BURN_TORSO;
		args.SetInt( "reprisal_burn_parts", render.burnedParts );
		if ( render.chestWound.radius > 0.0f ) {
			render.chestWound.charred = true;
			args.SetBool("reprisal_chest_charred",true);
			if ( type == WOUND_PLASMA && corpseGore::ImpModel(*body) )
				corpseGore::SetPlasmaBurn(*body,MODEL_BURN_CHEST,true);
		}
		if ( render.bellyWound.radius > 0.0f ) { render.bellyWound.charred = true; args.SetBool("reprisal_belly_charred",true); }
		corpseGore::ApplyAppearance( body );
		if ( gameLocal.world && !args.FindKey("reprisal_char_pool_end") && !args.FindKey("reprisal_smolder_until") )
			gameLocal.world->StartCharredRemains( *body, true );
	}
	if ( type == WOUND_BEAM ) return true;
	if ( part && ( render.burnedParts & part ) ) return false;
	corpseGore::chestWound_t region = {};
	const bool abdomen = !part && corpseGore::MancubusModel(*body) &&
		(joint == anim->GetJointHandle("Belly") || corpseGore::DescribeAbdomen(*body, point, normal, -normal, region));
	renderTorsoWound_t &wound = abdomen ? render.bellyWound : render.chestWound;
	const char *prefix = abdomen ? "reprisal_belly_" : "reprisal_chest_";
	const int torsoBit = abdomen ? MODEL_BURN_BELLY : MODEL_BURN_CHEST;
	if ( !part && wound.radius > 0.0f ) {
		if ( wound.charred ) {
			if ( type == WOUND_PLASMA && !(render.plasmaBurns & torsoBit) && corpseGore::ImpModel(*body) ) {
				corpseGore::SetPlasmaBurn( *target, torsoBit, true );
				target->UpdateVisuals();
			}
			const int j = wound.joint;
			if ( !render.joints || j < 0 || j >= render.numJoints ) return false;
			const idJointMat &pose = render.joints[j];
			const idVec3 center = render.origin + (pose.ToVec3() + pose * wound.point) * render.axis;
			return (point-center).LengthSqr() > Square(wound.radius * 1.40f);
		}
		args.SetBool( va("%scharred", prefix), true );
		wound.charred = true;
		corpseGore::SetPlasmaBurn( *target, torsoBit, type == WOUND_PLASMA );
		target->UpdateVisuals();
		return true;
	}
	idVec3 origin;
	idMat3 jointAxis;
	if ( !static_cast<idAnimatedEntity *>( target )->GetJointWorldTransform( joint, gameLocal.time, origin, jointAxis ) ) return true;
	const idVec3 localNormal = normal * jointAxis.Transpose();
	corpseGore::SetPlasmaBurn( *target, part ? part : torsoBit, type == WOUND_PLASMA );
	if ( part ) {
		// Record which side faced the hit in the bind pose, so neither the
		// following animation nor a ragdoll rotation turns the burn around.
		idMat3 bindAxis = mat3_identity;
		const idRenderModel *model = anim->ModelHandle();
		const idMD5Joint *skeleton = model->GetJoints();
		const idJointQuat *bind = model->GetDefaultPose();
		for ( const idMD5Joint *j = &skeleton[joint]; j; j = j->parent )
			bindAxis *= bind[j - skeleton].q.ToMat3();
		const idVec3 face = localNormal * bindAxis;
		render.burnedParts |= part;
		if ( face.x >= 0 ) render.burnPositiveX |= part;
		if ( face.y >= 0 ) render.burnPositiveY |= part;
		args.SetInt( "reprisal_burn_parts", render.burnedParts );
		args.SetInt( "reprisal_burn_pos_x", render.burnPositiveX );
		args.SetInt( "reprisal_burn_pos_y", render.burnPositiveY );
	} else {
		// A compact cavity at the actual contact follows its skin triangle.
		const float radius = idMath::ClampFloat( 4.0f, 13.0f, size * 0.49f );
		args.SetInt( va("%sjoint", prefix), joint );
		args.Set( va("%spoint", prefix), ((point - origin) * jointAxis.Transpose()).ToString( 6 ) );
		args.Set( va("%snormal", prefix), localNormal.ToString( 7 ) );
		args.SetFloat( va("%sradius", prefix), radius );
		args.SetFloat( va("%sdepth", prefix), radius * (type == WOUND_BFG ? 0.91f : 0.79f) );
		args.SetBool( va("%scharred", prefix), true );
		args.SetBool( va("%storso", prefix), false );
		corpseGore::ReadChestWound( args, render );
	}
	if ( separateHead ) {
		render.hModel = corpseGore::CappedHeadModel( render.hModel );
		target->UpdateVisuals();
		target->Present();
	} else {
		corpseGore::ApplyAppearance( body );
	}
	if ( !part && render.hModel && render.hModel->AnchorTorsoWound( render, wound ) ) {
		args.SetInt( va("%ssurface", prefix), wound.surface );
		args.SetInt( va("%striangle", prefix), wound.triangle );
		args.Set( va("%sbarycentric", prefix), wound.barycentric.ToString( 8 ) );
		args.Set( va("%spoint", prefix), wound.point.ToString( 6 ) );
		args.Set( va("%snormal", prefix), wound.normal.ToString( 7 ) );
		target->UpdateVisuals();
	}
	return true;
}
