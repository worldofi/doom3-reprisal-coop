// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "renderer/ModelManager.h"
#include "Game_local.h"
#include "AFEntity.h"
#include "CorpseGore.h"
#include "Projectile.h"
#include "WorldSpawn.h"
#include "ai/AI.h"
#include "gamesys/SysCvar.h"
#include "PinkyLegs.h"
#include <initializer_list>

namespace pinkyLegs {
namespace {
const int LEFT = 8, RIGHT = 16;
const char *const rig = "models/md5/monsters/pinky/pinky.md5mesh";
const char *const splitRig = "models/remake/gore/monsters/pinky/pinky.md5mesh";
const char *const scrap[] = { "debris_reprisal_pinky_piston", "debris_reprisal_pinky_clevis", "debris_reprisal_pinky_guard" };

bool HasRig( idAFEntity_Base &body ) {
	const idRenderModel *model = body.GetAnimator()->ModelHandle();
	return model && !idStr::Icmp( model->Name(), rig );
}

const idDict *Hardware() { return gameLocal.FindEntityDefDict( "reprisal_pinky_hydraulics", false ); }

bool Joint( idAFEntity_Base &body, int bit, const char *suffix, idVec3 &point, idMat3 &axis ) {
	const jointHandle_t joint = body.GetAnimator()->GetJointHandle( va("%c%s", bit == LEFT ? 'L' : 'R', suffix) );
	return joint != INVALID_JOINT && body.GetJointWorldTransform( joint, gameLocal.time, point, axis );
}

void SoundAt( const char *name, const idVec3 &where ) {
	const idSoundShader *sound = declManager->FindSound( name, false );
	if ( !sound ) return;
	const soundShaderParms_t parms = {};
	idSoundEmitter *emitter = gameSoundWorld->AllocSoundEmitter();
	emitter->UpdateEmitter( where, 0, &parms );
	emitter->StartSound( sound, SND_CHANNEL_ANY, gameLocal.random.RandomFloat() );
	emitter->Free( false );
}

void Chip( idEntity &owner, int index, const idVec3 &where, const idMat3 &pose, const idVec3 &direction ) {
	idDict args;
	args.Set( "classname", scrap[index] );
	if ( index!=1 ) args.SetInt("reprisal_hot_scrap",gameLocal.time+1640+index*155);
	idEntity *e = NULL;
	if ( !gameLocal.SpawnEntityDef(args, &e) || !e ) return;
	if ( !e->IsType(idDebris::Type) ) { e->PostEventMS(&EV_Remove, 0); return; }
	idDebris *chip = static_cast<idDebris *>( e );
	chip->Create( &owner, where, pose );
	chip->Launch();
	const idVec3 up = -owner.GetPhysics()->GetGravityNormal();
	idVec3 spread;
	spread.Set( gameLocal.random.CRandomFloat(), gameLocal.random.CRandomFloat(), gameLocal.random.CRandomFloat() );
	idVec3 carried = owner.GetPhysics()->GetLinearVelocity();
	carried.Truncate(100.0f);
	chip->GetPhysics()->SetLinearVelocity( carried + direction * (75 + 38 * index) + up * 95 + spread * 86 );
	chip->GetPhysics()->SetAngularVelocity( (spread + pose[1]) * 8.5f );
}

void Leak( idAFEntity_Base &body, int bit, const idVec3 &outlet, const idVec3 &normal ) {
	idDict &args = body.spawnArgs;
	const int wet = args.GetInt( "reprisal_pinky_oil_damaged" );
	if ( wet & bit ) return;
	args.SetInt( "reprisal_pinky_oil_damaged", wet | bit );
	args.SetInt( "reprisal_pinky_oil_dripping", args.GetInt("reprisal_pinky_oil_dripping") | bit );
	args.SetInt( va("reprisal_pinky_oil_drops_%d",bit), 3 );
	corpseGore::EmitDrops( "reprisal_pinky_oil_spray", outlet, normal, body.entityNumber ^ bit );
}
}

bool IsMetal( const idMaterial *surface ) {
	return surface && !idStr::Icmp( surface->GetName(), "models/monsters/pinky/pinky_metal" );
}

bool IsLeg( idAFEntity_Base &body, int part ) { return (part == LEFT || part == RIGHT) && HasRig(body); }

bool IsLooseLeg( const renderEntity_t &pose ) {
	const int part = -int(pose.shaderParms[SHADERPARM_MD5_CORPSE_PARTS]);
	return (part == LEFT || part == RIGHT) && pose.hModel && !idStr::Icmp( pose.hModel->Name(), splitRig );
}

void Precache( idAFEntity_Base &body ) {
	if ( !HasRig(body) ) return;
	for ( const char *name : scrap ) {
		const idDict *piece = gameLocal.FindEntityDefDict( name );
		if ( piece ) renderModelManager->CheckModel( piece->GetString("model") );
	}
	const idDict *def = Hardware();
	if ( !def ) return;
	for ( const char *key : { "snd_hit", "snd_break" } ) declManager->FindSound( def->GetString(key) );
	for ( const char *name : { "reprisal_pinky_metal_hit", "reprisal_pinky_metal_break", "reprisal_pinky_oil_spray" } )
		declManager->FindType( DECL_PARTICLE, name, false );
}

void BreakLoose( idEntity &piece, const idVec3 &point, const idVec3 &direction ) {
	if ( piece.IsHidden() ) return;
	idVec3 dir = direction;
	if ( dir.Normalize() < 0.01f ) dir = -piece.GetPhysics()->GetGravityNormal();
	const idMat3 axis = dir.ToMat3();
	for ( int i = 0; i < 3; ++i ) Chip( piece, i, point + axis[1] * (3.0f * (i-1)), axis, dir );
	corpseGore::EmitDrops( "reprisal_pinky_metal_break", point, dir, piece.entityNumber );
	const idDict *def = Hardware();
	if ( def ) SoundAt( def->GetString("snd_break"), point );
	piece.Hide();
	piece.GetPhysics()->SetContents( 0 );
	piece.GetPhysics()->UnlinkClip();
	piece.PostEventMS( &EV_Remove, 0 );
}

void DamageLeg( idAFEntity_Base &body, int bit, float damage, bool sever, const idVec3 &direction ) {
	idDict &args = body.spawnArgs;
	const int missing = args.GetInt( "remake_sever_mask" );
	if ( missing & bit ) return;
	const idDict *def = Hardware();
	if ( !def ) return;
	const idStr damageKey = va( "remake_wound_%d", bit );
	const float total = args.GetFloat(damageKey) + damage;
	if ( !sever && total < def->GetFloat("integrity","96") ) {
		args.SetFloat( damageKey, total );
		return;
	}
	idVec3 hip, knee, foot;
	idMat3 hipAxis, kneeAxis, footAxis;
	if ( !Joint(body,bit,"upleg",hip,hipAxis) || !Joint(body,bit,"loleg",knee,kneeAxis) ||
	     !Joint(body,bit,"ankle_r",foot,footAxis) ) return;
	const idDict *profile = gameLocal.FindEntityDefDict( va("remake_gore/%s",rig), false );
	const idRenderModel *model = profile ? renderModelManager->CheckModel( profile->GetString("mesh") ) : NULL;
	if ( !model || model->IsDefaultModel() || model->NumJoints() != body.GetAnimator()->NumJoints() ) return;

	idVec3 dir = direction;
	if ( dir.Normalize() < 0.01f ) dir = -body.GetPhysics()->GetGravityNormal();
	args.SetInt( "remake_sever_mask", missing | bit );
	args.Delete( damageKey );
	corpseGore::ApplyAppearance( &body );
	if ( body.IsActiveAF() ) body.GetAFPhysics()->WakeUnsupportedCorpse();
	Leak( body, bit, hip, dir );
	if ( body.IsType(idAI::Type) ) static_cast<idAI&>(body).BreakMechanism(bit==LEFT?4:5,hip,NULL,false);
	Chip( body, 0, (hip+knee)*0.5f, hipAxis, dir );
	Chip( body, 1, (knee+foot)*0.5f, kneeAxis, dir );
	Chip( body, 2, knee, footAxis, dir );
	corpseGore::EmitDrops( "reprisal_pinky_metal_break", knee, dir, body.entityNumber ^ bit );
	SoundAt( def->GetString("snd_break"), knee );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Pinky scrap %s leg %d at %s\n", body.GetName(), bit, knee.ToString(1) );
}

bool Impact( idEntity &target, const trace_t &hit, const idVec3 &dir, const char *damageName, float scale ) {
	if ( target.IsHidden() || !g_bloodEffects.GetBool() || !*damageName || scale <= 0 ) return false;
	idAFEntity_Base *body = target.IsType(idAFEntity_Base::Type) ? static_cast<idAFEntity_Base *>(&target) : NULL;
	if ( body ? !HasRig(*body) : !target.spawnArgs.GetBool("reprisal_pinky_loose") ) return false;
	const idDict *def = Hardware();
	if ( !def ) return false;
	const idDict *damage = gameLocal.FindEntityDefDict( damageName, false );
	const float points = damage ? damage->GetFloat("damage") * scale : 0.0f;
	if ( points <= 0 ) return false;
	modelTrace_t surface;
	int part = 0;
	if ( body ) {
		// Prefer the visible skin. A front arm crossing a hip intercepts the shot.
		bool found = gameRenderWorld->ModelTrace( surface, target.GetModelDefHandle(), hit.endpos-dir*36.0f, hit.endpos+dir*36.0f, 0, true );
		if ( !found ) found = gameRenderWorld->ModelTrace( surface, target.GetModelDefHandle(), hit.c.point-dir*22.0f, hit.c.point+dir*22.0f, 0, true );
		if ( !found || !IsMetal(surface.material) ) return false;
		if ( surface.jointNumber >= 0 && surface.jointNumber < body->GetAnimator()->NumJoints() ) {
			const idDict *profile = gameLocal.FindEntityDefDict( va("remake_gore/%s",rig), false );
			if ( profile ) part = profile->GetInt(body->GetAnimator()->GetJointName(static_cast<jointHandle_t>(surface.jointNumber)));
		}
	} else {
		// A detached Pinky leg from an older save consists entirely of metal.
		surface.point = hit.c.point;
		surface.normal = hit.c.normal;
		part = -int(target.GetRenderEntity()->shaderParms[SHADERPARM_MD5_CORPSE_PARTS]);
	}
	if ( part != LEFT && part != RIGHT ) part = 0; // the fixed metal hip housing
	const idStr sparkKey = va( "reprisal_pinky_oil_spark_%d", part );
	if ( gameLocal.time >= target.spawnArgs.GetInt(sparkKey) ) {
		const idVec3 outlet = surface.point + surface.normal * 0.9f;
		corpseGore::EmitDrops( "reprisal_pinky_metal_hit", outlet, surface.normal, target.entityNumber );
		SoundAt( def->GetString("snd_hit"), outlet );
		target.spawnArgs.SetInt( sparkKey, gameLocal.time + 80 );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Pinky metal %s leg %d at %s\n", target.GetName(), part, outlet.ToString(1) );
	}
	if ( !part || (body && body->health > 0 && (!body->fl.takedamage || gameLocal.inCinematic)) ) return true;
	if ( body ) {
		Leak( *body, part, surface.point, surface.normal );
		DamageLeg( *body, part, points, false, dir );
	} else {
		const float total = target.spawnArgs.GetFloat("reprisal_pinky_loose_damage") + points;
		target.spawnArgs.SetFloat( "reprisal_pinky_loose_damage", total );
		if ( total >= def->GetFloat("loose_integrity","36") ) BreakLoose( target, surface.point, dir );
	}
	return true;
}

void Footstep( idEntity &actor ) {
	const int dripping = actor.spawnArgs.GetInt("reprisal_pinky_oil_dripping");
	if ( !dripping || actor.health <= 0 || !gameLocal.world || !actor.IsType(idAFEntity_Base::Type) ) return;
	idAFEntity_Base &body = static_cast<idAFEntity_Base &>(actor);
	const idVec3 gravity = body.GetPhysics()->GetGravityNormal();
	const int missing = body.spawnArgs.GetInt("remake_sever_mask");
	for ( int bit : { LEFT, RIGHT } ) {
		if ( !(dripping & bit) ) continue;
		idVec3 point, previous;
		idMat3 axis;
		if ( !Joint(body,bit,(missing & bit) ? "upleg" : "ankle_r",point,axis) ) continue;
		const idStr last = va("reprisal_pinky_oil_step_%d",bit);
		if ( body.spawnArgs.GetVector(last,"0 0 0",previous) && (previous-point).LengthSqr() < Square(13.0f) ) continue;
		if ( !gameLocal.world->PlaceMachineOil( point - gravity, gravity, vec3_origin, false ) ) continue;
		body.spawnArgs.SetVector( last, point );
		const idStr countKey = va("reprisal_pinky_oil_drops_%d",bit);
		const int left = body.spawnArgs.GetInt(countKey)-1;
		body.spawnArgs.SetInt( countKey, left );
		if ( left <= 0 ) body.spawnArgs.SetInt("reprisal_pinky_oil_dripping",body.spawnArgs.GetInt("reprisal_pinky_oil_dripping") & ~bit);
	}
}

void Land( idAFEntity_Base &body, const contactInfo_t &contact, const idVec3 &velocity ) {
	const int wet = body.spawnArgs.GetInt("reprisal_pinky_oil_damaged");
	if ( !wet || body.spawnArgs.GetBool("reprisal_pinky_oil_skid") || !gameLocal.world ) return;
	const idVec3 up = -body.GetPhysics()->GetGravityNormal();
	if ( contact.normal * up < 0.55f || velocity.LengthSqr() < Square(27.0f) ) return;
	idVec3 left, right;
	idMat3 axis;
	if ( !Joint(body,LEFT,"upleg",left,axis) || !Joint(body,RIGHT,"upleg",right,axis) ) return;
	idVec3 across = left - right;
	if ( across.Normalize() < 0.1f || idMath::Fabs(across * up) < 0.34f ) return;
	if ( !(((wet & LEFT) && (left-contact.point).LengthSqr() < Square(34.0f)) ||
	       ((wet & RIGHT) && (right-contact.point).LengthSqr() < Square(34.0f))) ) return;
	idVec3 slide = velocity - up * (velocity * up);
	if ( slide.LengthSqr() < Square(8.0f) ) slide = across;
	if ( gameLocal.world->PlaceMachineOil( contact.point + up*3.0f, -up, slide, true ) )
		body.spawnArgs.SetBool( "reprisal_pinky_oil_skid", true );
}
}
