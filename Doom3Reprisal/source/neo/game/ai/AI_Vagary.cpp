/*
===========================================================================

Doom 3 GPL Source Code
Copyright (C) 1999-2011 id Software LLC, a ZeniMax Media company.

This file is part of the Doom 3 GPL Source Code ("Doom 3 Source Code").

Doom 3 Source Code is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Doom 3 Source Code is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Doom 3 Source Code.  If not, see <http://www.gnu.org/licenses/>.

In addition, the Doom 3 Source Code is also subject to certain additional terms. You should have received a copy of these additional terms immediately following the terms and conditions of the GNU General Public License which accompanied the Doom 3 Source Code.  If not, please request a copy in writing from id Software at the address below.

If you have questions concerning this license or the applicable additional terms, you may contact in writing id Software LLC, c/o ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.

===========================================================================
*/
/***********************************************************************

game/ai/AI_Vagary.cpp

Vagary specific AI code

***********************************************************************/

#include "sys/platform.h"
#include "script/Script_Thread.h"

#include "gamesys/SysCvar.h"
#include "Moveable.h"
#include "Misc.h"

#include "ai/Vagary.h"
#include "Player.h"
#include "WorldSpawn.h"
#include "Fx.h"
#include "CyberStompFx.h"

const idEventDef AI_Vagary_ChooseObjectToThrow( "vagary_ChooseObjectToThrow", "vvfff", 'e' );
const idEventDef AI_Vagary_ThrowObjectAtEnemy( "vagary_ThrowObjectAtEnemy", "ef" );

CLASS_DECLARATION( idAI, idAI_Vagary )
	EVENT( AI_Vagary_ChooseObjectToThrow,	idAI_Vagary::Event_ChooseObjectToThrow )
	EVENT( AI_Vagary_ThrowObjectAtEnemy,	idAI_Vagary::Event_ThrowObjectAtEnemy )
END_CLASS

namespace {

// The cast and its spawn IDs live in the entity dictionaries so an in-flight
// quicksave restores the exact same moveables and clock without a format change.
const char *const castKey = "reprisal_vagary_cast";
const char *const casterKey = "reprisal_volley_caster";
const char *const gapKey = "reprisal_volley_clear";
const char *const readyKey = "reprisal_volley_ready";
const char *const countKey = "reprisal_ring_count";
const char *const heldKey = "reprisal_ring_holder";
const char *const markKey = "reprisal_gravity_mark";
const char *const trapReady = "reprisal_gravity_ready";
const int pullMS=1000;
const int throwMS=1570;
const int gatherMS = 1350;
const int dischargeMS = 2550;
const float pickupRadius = 720.0f;

idEntity *ResolveEntity( int spawnId ) {
	idEntityPtr<idEntity> ref;
	ref.SetSpawnId( spawnId );
	return ref.GetEntity();
}

struct ringCandidate_t {
	idMoveable *prop;
	float yaw;
};

int CompareAzimuth( const ringCandidate_t *a, const ringCandidate_t *b ) {
	if ( a->yaw != b->yaw ) return a->yaw < b->yaw ? -1 : 1;
	return a->prop->entityNumber - b->prop->entityNumber;
}

bool LooseProp( const idEntity &ent ) {
	if ( !ent.IsType(idMoveable::Type) || ent.IsHidden() || ent.GetBindMaster() ||
	     ent.GetTeamMaster() || ent.GetNextTeamEntity() || ent.targets.Num() ||
	     ent.spawnArgs.MatchPrefix("curve_") ) return false;
	const idPhysics *body = ent.GetPhysics();
	return body->IsPushable() && (body->GetContents() & CONTENTS_SOLID) && !body->GetClipModel()->GetOwner() &&
	       (ent.spawnArgs.GetInt("health") <= 0 || ent.health > 0);
}

// A second crate behind the first belongs to the same pile. Trace past loose
// pieces one at a time, stopping at the first wall, closed door or fixed prop.
bool CanReachProp( const idAI &boss, const idMoveable &prop, const idVec3 &center, int nearbyCount ) {
	idVec3 start = boss.GetEyePosition();
	idVec3 direction = center - start;
	direction.Normalize();
	const idEntity *skip = &boss;
	for ( int i = 0; i <= nearbyCount; ++i ) {
		trace_t sight;
		gameLocal.clip.TracePoint( sight, start, center, MASK_OPAQUE | CONTENTS_SOLID, skip );
		if ( sight.fraction == 1.0f || sight.c.entityNum == prop.entityNumber ) return true;
		idEntity *blocker = gameLocal.entities[sight.c.entityNum];
		if ( !blocker || !LooseProp(*blocker) ) return false;
		if ( (center - sight.endpos) * direction < 0.5f ) return true;
		start = sight.endpos + direction * 0.5f;
		skip = blocker;
	}
	return false;
}

void FindFloorProps( const idAI &boss, idList<ringCandidate_t> &props ) {
	const idVec3 feet = boss.GetPhysics()->GetOrigin();
	const idBounds region( feet - idVec3(pickupRadius,pickupRadius,400), feet + idVec3(pickupRadius,pickupRadius,140) );
	idEntity *nearby[MAX_GENTITIES];
	const int count = gameLocal.clip.EntitiesTouchingBounds( region, CONTENTS_SOLID, nearby, MAX_GENTITIES );
	for ( int i = 0; i < count; ++i ) {
		idEntity *ent = nearby[i];
		if ( !LooseProp(*ent) || ResolveEntity(ent->spawnArgs.GetInt(heldKey)) ) continue;
		const idPhysics *body = ent->GetPhysics();
		const idBounds bounds = body->GetAbsBounds();
		const idVec3 center = bounds.GetCenter();
		const idVec3 size = bounds[1] - bounds[0];
		if ( (center - feet).LengthSqr() > Square(pickupRadius) || size.x > 128 || size.y > 128 || size.z > 140 ) continue;
		trace_t floor;
		gameLocal.clip.TracePoint( floor, center, idVec3(center.x,center.y,bounds[0].z - 38.0f), MASK_SOLID, ent );
		if ( floor.fraction == 1.0f || floor.c.normal.z < 0.45f ) continue;
		idMoveable *prop = static_cast<idMoveable *>(ent);
		if ( !CanReachProp(boss, *prop, center, count) ) continue;
		ringCandidate_t candidate = { prop, (center - feet).ToYaw() };
		props.Append( candidate );
	}
	props.Sort( CompareAzimuth );
}

float RingYaw( const idList<ringCandidate_t> &props, float playerYaw ) {
	// Match the circular order of the floor pieces to the ring. One lane covers
	// the player's position at the start of the tell, without tracking a dodge.
	const float step = 360.0f / props.Num();
	idVec3 average = vec3_origin;
	for ( int i = 0; i < props.Num(); ++i ) average += idAngles(0,props[i].yaw - i*step,0).ToForward();
	return playerYaw + idMath::Floor( idMath::AngleDelta(average.ToYaw(),playerYaw) / step + 0.5f ) * step;
}

void GuideProp( idMoveable &prop, const idVec3 &hub, float yaw, float radius, float height, int elapsed ) {
	idPhysics *body = prop.GetPhysics();
	const idVec3 center = body->GetAbsBounds().GetCenter();
	const idVec3 offset = center - hub;
	const float progress = idMath::ClampFloat( 0, 1, elapsed / float(gatherMS) );
	const float hover = idMath::ClampFloat( 0, 1, (elapsed - gatherMS) / float(dischargeMS - gatherMS) );
	const float targetYaw = yaw - 18.0f * (1.0f - hover);
	// Steer around the boss, even if every loose object started on one side.
	const float approach = offset.ToYaw() + idMath::ClampFloat( -42.0f, 42.0f, idMath::AngleDelta(targetYaw,offset.ToYaw()) );
	idVec3 target = hub + idAngles(0,approach,0).ToForward() * radius;
	target.z += height + 3.0f * idMath::Sin( elapsed * 0.004f + DEG2RAD(yaw) );
	idVec3 velocity = (target - center) * 7.5f;
	// Lift first so the near edges of a crate clear the floor before it slides.
	const float grip = idMath::ClampFloat( 0.12f, 1.0f, elapsed / 290.0f );
	velocity.x *= grip;
	velocity.y *= grip;
	velocity.Truncate( 770.0f );
	velocity -= body->GetGravity() * MS2SEC(gameLocal.GetMSec());
	body->SetLinearVelocity( velocity );
	body->SetAngularVelocity( idVec3(0.14f, 0.17f, 0.34f) * (0.45f + progress) );
}

}

// Place a throwable on fixed scenery with the same hull that will be used
// when the player pushes it or Vagary throws it.
bool idAI_Vagary::PlaceDebris( idDict &args, const idTraceModel &shape, const idVec3 &start, const idVec3 &end, float yaw, idEntity *piece ) {
	const idMat3 axis = idAngles( 0, yaw, 0 ).ToMat3();
	const idClipModel hull( shape );
	const int mask = MASK_SOLID | CONTENTS_MOVEABLECLIP | CONTENTS_BODY | CONTENTS_CORPSE;
	if ( gameLocal.clip.Contents( start, &hull, axis, mask, piece ) ) return false;
	trace_t floor;
	gameLocal.clip.Translation( floor, start, end, &hull, axis, mask, piece );
	if ( floor.fraction >= 1.0f || floor.c.normal.z < 0.65f ) return false;
	idEntity *support = gameLocal.entities[floor.c.entityNum];
	if ( support != gameLocal.world && ( !support || !support->IsType( idStaticEntity::Type ) ) ) return false;

	// A spike or carton corner can catch a ledge high above the floor.
	// Require support underneath the center of the prop as well.
	const idVec3 foot = floor.endpos + idVec3( 0, 0, shape.bounds[0].z );
	trace_t center;
	gameLocal.clip.TracePoint( center, foot + idVec3(0,0,2), foot - idVec3(0,0,3), mask, piece );
	if ( center.fraction >= 1.0f || center.c.normal.z < 0.65f ) return false;

	if ( !piece ) {
		args.SetVector( "origin", floor.endpos );
		args.SetFloat( "angle", yaw );
		args.SetBool( "nodrop", true );
		if ( !gameLocal.SpawnEntityDef( args, &piece ) || !piece ) return false;
	}
	idPhysics *body = piece->GetPhysics();
	if ( !body->GetClipModel()->IsEqual( shape ) ) {
		const float mass = body->GetMass();
		idClipModel *clip = new idClipModel( shape );
		clip->SetContents( body->GetContents() );
		clip->SetMaterial( body->GetClipModel()->GetMaterial() );
		body->SetClipModel( clip, 1.0f );
		body->SetMass( mass );
	}
	piece->SetOrigin( floor.endpos );
	body->PutToRest();
	return true;
}

void idAI_Vagary::PlaceArenaDebris() {
	idStr map = gameLocal.GetMapName();
	map.StripFileExtension();
	if ( gameLocal.isMultiplayer || map.Icmp( "maps/game/alphalabs4" ) || !gameLocal.world ) return;
	const bool stocked = gameLocal.world->spawnArgs.GetBool( "reprisal_vagary_arena_stocked" );
	idEntity *boss = gameLocal.FindEntity( "vagaryaftercin" );
	if ( !stocked && ( !boss || boss->health <= 0 ) ) return;

	// Along the webbed walls. Keep the southern doors, the marine's cinematic mark and the center clear.
	static const struct { int x, y, yaw; } sites[] = {
		{ -5582,-324, 18 }, { -5608,-436, 97 }, { -5580,-710,218 },
		{ -5484,-721, 63 }, { -5303,-637,148 }, { -5229,-469,294 },
		{ -5250,-358, 37 }, { -5570,-525,184 }
	};
	idEntity *sample = gameLocal.FindEntity( "moveable_base_6" );
	if ( !stocked && ( !sample || !sample->IsType( idMoveable::Type ) ) ) return;
	for ( int i = 0; i < int( sizeof(sites) / sizeof(sites[0]) ); ++i ) {
		const idStr name = va( "reprisal_vagary_rubble_%d", i + 1 );
		idEntity *piece = gameLocal.FindEntity( name );
		const idVec3 start( sites[i].x, sites[i].y, -224 );
		const idMat3 axis = idAngles( 0, sites[i].yaw, 0 ).ToMat3();
		if ( stocked ) {
			if ( !piece || !piece->IsType( idMoveable::Type ) || piece->IsHidden() || piece->GetBindMaster() ) continue;
			idPhysics *body = piece->GetPhysics();
			const idVec3 &at = body->GetOrigin();
			if ( !body->IsAtRest() || idMath::Fabs( at.x - start.x ) > 0.1f || idMath::Fabs( at.y - start.y ) > 0.1f ||
			     !body->GetAxis().Compare( axis, 0.001f ) || (at - piece->spawnArgs.GetVector( "origin" )).LengthSqr() > 9 ) continue;
		} else if ( piece ) {
			continue;
		}

		// The stock hull ends above the lowest spike. Size this throwable's hull
		// to its displayed model, including when a visual add-on supplies it.
		const renderEntity_t &render = *( piece ? piece : sample )->GetRenderEntity();
		if ( !render.hModel || render.hModel->IsDefaultModel() ) continue;
		idTraceModel shape;
		shape.SetupDodecahedron( render.hModel->Bounds( &render ) );
		if ( piece && piece->GetPhysics()->GetClipModel()->IsEqual( shape ) ) continue;
		idDict args;
		if ( !piece ) {
			args.Set( "classname", "moveable_base" );
			args.Set( "name", name );
			args.Set( "model", sample->spawnArgs.GetString( "model" ) );
			args.Set( "def_damage", sample->spawnArgs.GetString( "def_damage" ) );
			args.Set( "snd_bounce", sample->spawnArgs.GetString( "snd_bounce" ) );
			args.Set( "mass", sample->spawnArgs.GetString( "mass" ) );
			args.SetBool( "damageWhenActive", true );
		}
		PlaceDebris( args, shape, start, start - idVec3( 0,0,100 ), sites[i].yaw, piece );
	}
	gameLocal.world->spawnArgs.SetBool( "reprisal_vagary_arena_stocked", true );
}

void idAI_Vagary::Spawn() {
	if ( gameLocal.isMultiplayer ) return;
	gameLocal.FindEntityDef( "damage_reprisal_vagary_shard" );
	gameLocal.FindEntityDef( "damage_reprisal_vagary_prop" );
	gameLocal.FindEntityDef( "damage_reprisal_vagary_ring" );
	declManager->FindSound( "reprisal_vagary_lift" );
	declManager->FindSound( "reprisal_vagary_warning" );
	declManager->FindSound( "reprisal_vagary_break" );
	declManager->FindType( DECL_FX, "fx/reprisal_vagary_ring" );
	declManager->FindType( DECL_FX, "fx/reprisal_vagary_well" );
	declManager->FindMaterial("fx/reprisal/psi_front");
}

idAI_Vagary::~idAI_Vagary() {
	if ( spawnArgs.FindKey(markKey) ) CyberStompFx::Clear(*this);
	if ( gameLocal.GameState() == GAMESTATE_ACTIVE ) EndDebrisRing( false );
}

// Reserve a single loose, destructible piece. Keeping a real moveable
// preserves collision, directional shield blocks and the player's escape.
bool idAI_Vagary::StartGravityWell( idPlayer &p ) {
	const int now=gameLocal.time;
	idDict &room=gameLocal.world->spawnArgs;
	if ( !spawnArgs.FindKey(trapReady) ) {
		spawnArgs.SetInt(trapReady,now+2400);
		return false;
	}
	if ( now<spawnArgs.GetInt(trapReady) || now<room.GetInt(gapKey) ||
	     now<p.spawnArgs.GetInt("reprisal_big_tell_ready") || WaitState() ||
	     p.noclip || p.fl.notarget || !p.GetPhysics()->HasGroundContacts() ) return false;
	idEntity *other=ResolveEntity(room.GetInt(casterKey));
	if ( other && other!=this && other->spawnArgs.GetInt(castKey) ) return false;
	const idVec3 feet=p.GetPhysics()->GetOrigin(),base=GetPhysics()->GetOrigin();
	const float range=(feet-base).LengthFast();
	if ( range<184 || range>690 || idMath::Fabs(feet.z-base.z)>64 ) return false;
	trace_t floor;
	gameLocal.clip.TracePoint(floor,feet+idVec3(0,0,9),feet-idVec3(0,0,32),MASK_SOLID,&p);
	if ( floor.fraction>=1 || floor.c.normal.z<.67f ) return false;
	const idVec3 mark=floor.endpos;
	idVec3 dir=mark-base; dir.z=0; dir.Normalize();
	const idVec3 perch=base+dir*108+idVec3(0,0,83);
	idList<ringCandidate_t> props;
	FindFloorProps(*this,props);
	idMoveable *rubble=NULL;
	float best=Square(580.f);
	for ( int i=0;i<props.Num();++i ) {
		idMoveable &e=*props[i].prop;
		const idPhysics *body=e.GetPhysics();
		if ( e.IsType(idExplodingBarrel::Type) || body->GetLinearVelocity().LengthSqr()>Square(64.f) ||
		     e.spawnArgs.GetInt("reprisal_vagary_throw_until")>now || e.spawnArgs.GetInt("reprisal_ring_impact_until")>now ) continue;
		idVec3 pos=body->GetAbsBounds().GetCenter();
		const float cost=(pos-perch).LengthSqr();
		if ( cost>=best || (pos-feet).LengthSqr()<Square(100.f) ) continue;
		trace_t check;
		gameLocal.clip.TracePoint(check,pos+idVec3(0,0,10),perch,MASK_SOLID,&e);
		if ( check.fraction<1 ) continue;
		best=cost;
		rubble=&e;
	}
	if ( !rubble ) {
		spawnArgs.SetInt(trapReady,now+2300);
		return false;
	}
	const int owner=gameLocal.GetSpawnId(this);
	room.SetInt(casterKey,owner);
	spawnArgs.SetInt(castKey,now);
	spawnArgs.SetVector(markKey,mark);
	spawnArgs.SetVector("reprisal_gravity_perch",perch);
	spawnArgs.SetInt("reprisal_ring_prop_0",gameLocal.GetSpawnId(rubble));
	spawnArgs.SetInt(countKey,1);
	rubble->spawnArgs.SetInt(heldKey,owner);
	rubble->spawnArgs.Delete("reprisal_kick_until");
	rubble->spawnArgs.Delete("reprisal_kick_owner");
	p.spawnArgs.SetInt("reprisal_big_tell_ready",now+2600);
	StopMove(MOVE_STATUS_DONE);
	SetWaitState("");
	SetState("state_Combat");
	FaceEnemy();
	animator.ClearAllAnims(now,110);
	animator.CycleAnim(ANIMCHANNEL_ALL,animator.GetAnim("idle"),now,110);
	idEntityFx *glow=idEntityFx::StartFx("fx/reprisal_vagary_well",&mark,&mat3_identity,NULL,false);
	if ( glow ) spawnArgs.SetInt("reprisal_ring_glow",gameLocal.GetSpawnId(glow));
	StartSoundShader(declManager->FindSound("reprisal_vagary_lift"),SND_CHANNEL_BODY,0,false,NULL);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Vagary trap start %d prop %s at %s\n",now,rubble->GetName(),mark.ToString());
	return true;
}

// The warning and throw use the same fixed point. Only sample nearby
// physics bodies on each beat, never scan the room every render frame.
bool idAI_Vagary::UpdateGravityWell( idPlayer &p ) {
	const int age=gameLocal.time-spawnArgs.GetInt(castKey);
	idEntity *piece=ResolveEntity(spawnArgs.GetInt("reprisal_ring_prop_0"));
	if ( age<0 || age>=throwMS || !piece || !LooseProp(*piece) ||
	     piece->spawnArgs.GetInt(heldKey)!=gameLocal.GetSpawnId(this) ) return false;
	animator.ForceUpdate();
	const idVec3 mark=spawnArgs.GetVector(markKey),perch=spawnArgs.GetVector("reprisal_gravity_perch");
	const float r=CyberStompFx::trapRadius;
	const float wave=age<pullMS ? r : Max(7.f,r-(age-pullMS)*.38f);
	if ( age<1290 ) CyberStompFx::Wave(*this,mark,wave,CyberStompFx::GRAVITY_WELL);
	else CyberStompFx::Clear(*this);
	idPhysics *prop=piece->GetPhysics();
	const idVec3 center=prop->GetAbsBounds().GetCenter();
	idVec3 v=(perch-center)*6.7f;
	const float lift=idMath::ClampFloat(.08f,1.f,age/372.f);
	v.x*=lift; v.y*=lift;
	v.z+=14.f*idMath::Sin(age*.018f);
	v.Truncate(688.f);
	prop->SetLinearVelocity(v-prop->GetGravity()*MS2SEC(gameLocal.GetMSec()));
	prop->SetAngularVelocity(idVec3(.36f,-.79f,.24f));
	const bool pull=age>=pullMS && !spawnArgs.GetBool("reprisal_trap_pulled");
	if ( pull || (age<pullMS && age>=spawnArgs.GetInt("reprisal_rattle")) ) {
		spawnArgs.SetInt("reprisal_rattle",age+180);
		idEntity *touching[48];
		const int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(mark-idVec3(r,r,9),mark+idVec3(r,r,58)),
			CONTENTS_SOLID,touching,48);
		for ( int i=0;i<n;++i ) {
			idEntity *e=touching[i];
			if ( e==piece || !LooseProp(*e) || e->IsType(idExplodingBarrel::Type) || e->spawnArgs.GetInt(heldKey) ) continue;
			idPhysics *body=e->GetPhysics();
			if ( body->GetLinearVelocity().LengthSqr()>Square(90.f) ) continue;
			const idVec3 at=body->GetAbsBounds().GetCenter();
			idVec3 inward=mark-at; inward.z=0;
			if ( inward.Normalize()>r ) continue;
			trace_t path;
			gameLocal.clip.TracePoint(path,at,mark+idVec3(0,0,16),MASK_SOLID,e);
			if ( path.fraction<1 ) continue;
			body->SetAngularVelocity(idVec3((age/180)&1?-.7f:.7f,.36f,.25f));
			body->SetLinearVelocity(inward*(pull?96.f:3.f)+idVec3(0,0,pull?67:26));
		}
	}
	if ( pull ) {
		spawnArgs.SetBool("reprisal_trap_pulled",true);
		StartSoundShader(declManager->FindSound("reprisal_vagary_warning"),SND_CHANNEL_BODY2,0,false,NULL);
		const idVec3 feet=p.GetPhysics()->GetOrigin();
		idVec3 inward=mark-feet;
		const float z=idMath::Fabs(inward.z); inward.z=0;
		const float range=inward.Normalize();
		trace_t path;
		gameLocal.clip.TracePoint(path,feet+idVec3(0,0,22),mark+idVec3(0,0,22),MASK_SOLID,&p);
		const bool inside=range<r && z<48 && path.fraction>=1 && !p.noclip && !p.fl.notarget;
		if ( inside && range>2 ) {
			p.GetPhysics()->SetLinearVelocity(p.GetPhysics()->GetLinearVelocity()+inward*Min(119.f,range*3.f));
			if ( p.GetPhysics()->IsType(idPhysics_Player::Type) ) static_cast<idPhysics_Player*>(p.GetPhysics())->SetKnockBack(90);
		}
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Vagary pull %d inside %d range %.1f\n",age,int(inside),range);
	}
	return true;
}

bool idAI_Vagary::StartDebrisRing( const idPlayer &player ) {
	idDict &room = gameLocal.world->spawnArgs;
	if ( gameLocal.time < room.GetInt(gapKey) || gameLocal.time < spawnArgs.GetInt(readyKey) ) return false;
	idEntity *other = ResolveEntity( room.GetInt(casterKey) );
	if ( other && other != this && other->health > 0 && !other->IsHidden() && other->spawnArgs.GetInt(castKey) ) return false;

	idList<ringCandidate_t> props;
	FindFloorProps( *this, props );
	if ( !props.Num() ) return false;
	const int owner = gameLocal.GetSpawnId( this );
	room.SetInt( casterKey, owner );
	spawnArgs.SetInt( castKey, gameLocal.time );
	spawnArgs.SetInt( countKey, props.Num() );
	spawnArgs.SetFloat( "reprisal_ring_yaw", RingYaw(props,(player.GetPhysics()->GetOrigin()-GetPhysics()->GetOrigin()).ToYaw()) );
	for ( int i = 0; i < props.Num(); ++i ) {
		idMoveable &prop = *props[i].prop;
		spawnArgs.SetInt( va("reprisal_ring_prop_%d",i), gameLocal.GetSpawnId(&prop) );
		prop.spawnArgs.SetInt( heldKey, owner );
		prop.spawnArgs.Delete("rp_vagary_spent");
		prop.spawnArgs.Delete("reprisal_vagary_throw_until");
		prop.spawnArgs.Delete("reprisal_ring_impact_until");
		prop.spawnArgs.Delete("reprisal_ring_thrower");
		prop.spawnArgs.Delete( "reprisal_kick_until" );
		prop.spawnArgs.Delete( "reprisal_kick_owner" );
	}
	StopMove( MOVE_STATUS_DONE );
	SetWaitState( "" );
	SetState( "state_Combat" );
	FaceEnemy();
	animator.CycleAnim( ANIMCHANNEL_LEGS, animator.GetAnim("idle"), gameLocal.time, 120 );
	animator.PlayAnim( ANIMCHANNEL_TORSO, animator.GetAnim("range_attack"), gameLocal.time, 100 );
	// One shadowless light reveals the moving cover even in a dark arena.
	const idVec3 lightOrigin = GetPhysics()->GetOrigin() + idVec3(0,0,90);
	idEntityFx *glow = idEntityFx::StartFx( "fx/reprisal_vagary_ring", &lightOrigin, &mat3_identity, NULL, false );
	if ( glow ) spawnArgs.SetInt( "reprisal_ring_glow", gameLocal.GetSpawnId(glow) );
	StartSoundShader( declManager->FindSound("reprisal_vagary_lift"), SND_CHANNEL_BODY, 0, false, NULL );
	return true;
}

bool idAI_Vagary::UpdateDebrisRing() {
	const int count = spawnArgs.GetInt( countKey );
	const int elapsed = gameLocal.time - spawnArgs.GetInt( castKey );
	if ( !count || elapsed >= dischargeMS ) return false;
	const idVec3 hub = GetPhysics()->GetOrigin();
	const idBounds &bounds = GetPhysics()->GetAbsBounds();
	const float height = idMath::ClampFloat( 44, 72, (bounds[1].z - bounds[0].z) * 0.49f );
	const float radius = Max( 105.0f, (bounds[1].x - bounds[0].x) * 0.65f + 44.0f );
	const float yaw = spawnArgs.GetFloat( "reprisal_ring_yaw" );
	const int owner = gameLocal.GetSpawnId( this );
	int held = 0;
	for ( int i = 0; i < count; ++i ) {
		idEntity *ent = ResolveEntity( spawnArgs.GetInt(va("reprisal_ring_prop_%d",i)) );
		if ( !ent || ent->spawnArgs.GetInt(heldKey) != owner ) continue;
		if ( !LooseProp(*ent) ) { ent->spawnArgs.Delete(heldKey); continue; }
		const int band = count > 10 ? i % ((count + 9) / 10) : 0;
		GuideProp( *static_cast<idMoveable *>(ent), hub, yaw + 360.0f*i/count, radius + 26.0f*band,
		           height + 12.0f*(i%2) + 22.0f*band, elapsed );
		++held;
	}
	if ( !held ) return false;
	if ( elapsed >= dischargeMS - 490 && !spawnArgs.GetBool("reprisal_ring_warned") ) {
		spawnArgs.SetBool( "reprisal_ring_warned", true );
		StartSoundShader( declManager->FindSound("reprisal_vagary_warning"), SND_CHANNEL_BODY2, 0, false, NULL );
	}
	FaceEnemy();
	return true;
}

void idAI_Vagary::EndDebrisRing( bool release ) {
	if ( !spawnArgs.GetInt(castKey) ) return;
	const bool trap=spawnArgs.FindKey(markKey)!=NULL;
	if ( trap ) CyberStompFx::Clear(*this);
	const int count = spawnArgs.GetInt( countKey );
	const int owner = gameLocal.GetSpawnId( this );
	const idVec3 hub = GetPhysics()->GetOrigin();
	int launched = 0;
	for ( int i = 0; i < count; ++i ) {
		const idStr key = va( "reprisal_ring_prop_%d", i );
		idEntity *ent = ResolveEntity( spawnArgs.GetInt(key) );
		spawnArgs.Delete( key );
		if ( !ent || ent->spawnArgs.GetInt(heldKey) != owner ) continue;
		ent->spawnArgs.Delete( heldKey );
		if ( !LooseProp(*ent) ) continue;
		idPhysics *body = ent->GetPhysics();
		idVec3 outward = body->GetAbsBounds().GetCenter() - hub;
		const float elevation = outward.z;
		outward.z = 0;
		const float distance = outward.Normalize();
		if ( release ) {
			ent->spawnArgs.Delete("rp_vagary_spent");
			ent->spawnArgs.Delete("reprisal_vagary_throw_until");
			ent->spawnArgs.SetVector("rp_vagary_from",body->GetAbsBounds().GetCenter());
		}
		if ( trap && release && distance>46 && distance<255 && elevation>28 ) {
			// Aim through the marked point, allowing for gravity and flight time.
			const idVec3 to=spawnArgs.GetVector(markKey)+idVec3(0,0,27)-body->GetAbsBounds().GetCenter();
			const float flight=idMath::ClampFloat(.26f,.78f,to.Length()/850.f);
			body->SetLinearVelocity(to/flight-body->GetGravity()*(.5f*flight));
			body->SetAngularVelocity(idVec3(1.7f,-2.1f,1.3f));
			ent->spawnArgs.SetInt("reprisal_ring_thrower",owner);
			ent->spawnArgs.SetInt("reprisal_ring_impact_until",gameLocal.time+1180);
			++launched;
		} else if ( !trap && release && distance > 35 && distance < 280.0f + 26.0f*((count-1)/10) && elevation > 22 ) {
			body->SetLinearVelocity( 720.0f*outward + idVec3(0,0,42) );
			body->SetAngularVelocity( idVec3(-outward.y,outward.x,0.4f) * 2.2f );
			ent->spawnArgs.SetInt( "reprisal_ring_thrower", owner );
			ent->spawnArgs.SetInt( "reprisal_ring_impact_until", gameLocal.time + 1450 );
			++launched;
		} else {
			body->SetLinearVelocity( body->GetLinearVelocity() * 0.12f );
		}
	}
	if ( !count ) {
		// A save made by the previous release can contain a three-shard cast.
		for ( int i = 0; i < 3; ++i ) spawnArgs.Delete( va("reprisal_volley_shard%d",i) );
	}
	idEntity *glow = ResolveEntity( spawnArgs.GetInt("reprisal_ring_glow") );
	if ( glow && glow->IsType(idEntityFx::Type) ) {
		static_cast<idEntityFx *>(glow)->Stop();
		glow->PostEventMS( &EV_Remove, 0 );
	}
	spawnArgs.Delete( "reprisal_ring_glow" );
	if ( launched ) StartSoundShader( declManager->FindSound("reprisal_vagary_break"), SND_CHANNEL_BODY, 0, false, NULL );
	if ( gameLocal.world && gameLocal.world->spawnArgs.GetInt(casterKey) == owner ) {
		gameLocal.world->spawnArgs.Delete( casterKey );
		gameLocal.world->spawnArgs.SetInt( gapKey, gameLocal.time + 2200 );
	}
	spawnArgs.Delete( castKey );
	spawnArgs.Delete( countKey );
	spawnArgs.Delete( "reprisal_ring_yaw" );
	spawnArgs.Delete( "reprisal_ring_warned" );
	if ( trap ) {
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Vagary trap end %d launched %d\n",gameLocal.time,launched);
		spawnArgs.Delete(markKey);
		spawnArgs.Delete("reprisal_gravity_perch");
		spawnArgs.Delete("reprisal_trap_pulled");
		spawnArgs.Delete("reprisal_rattle");
		spawnArgs.SetInt(trapReady,gameLocal.time+(launched?12300:5700));
		animator.ForceUpdate();
	} else spawnArgs.SetInt( readyKey, gameLocal.time + 11500 );
	if ( health > 0 && !AI_DEAD && !IsHidden() ) {
		SetAnimState( ANIMCHANNEL_TORSO, "Torso_Idle", 3 );
		SetAnimState( ANIMCHANNEL_LEGS, "Legs_Idle", 3 );
	}
}

void idAI_Vagary::UpdateAIScript() {
	idPlayer *player = gameLocal.GetLocalPlayer();
	const bool combat = player && player->health > 0 && health > 0 && !AI_DEAD && !IsHidden() && !gameLocal.inCinematic && !gameLocal.GetCamera();
	if ( spawnArgs.GetInt(castKey) ) {
		const bool trap=spawnArgs.FindKey(markKey)!=NULL;
		const bool live=combat && (!trap || (GetEnemy()==player && !player->objectiveSystemOpen &&
			!player->GetInfluenceLevel() && !player->noclip && !player->fl.notarget && !player->IsHidden() && !bootPushUntil));
		if ( live && (trap ? UpdateGravityWell(*player) : UpdateDebrisRing()) ) return;
		EndDebrisRing(live && gameLocal.time-spawnArgs.GetInt(castKey)>=(trap?throwMS:dischargeMS));
	}
	if ( spawnArgs.GetInt("reprisal_volley_stagger") ) {
		spawnArgs.Delete( "reprisal_volley_stagger" );
		if ( combat ) {
			SetAnimState( ANIMCHANNEL_TORSO, "Torso_Idle", 3 );
			SetAnimState( ANIMCHANNEL_LEGS, "Legs_Idle", 3 );
		}
	}
	const int cap = spawnArgs.GetInt( "reprisal_boss_max_health" );
	if ( combat && cap > 0 && GetEnemy() == player && !player->objectiveSystemOpen &&
	     AI_ENEMY_VISIBLE && gameLocal.time >= nextSiteCheck && state &&
	     (state == GetScriptFunction("state_Combat") || state == GetScriptFunction("state_LostCombat")) ) {
		nextSiteCheck = gameLocal.time + 350;
		if ( health<=cap/2 && StartDebrisRing(*player) ) return;
		if ( !player->IsHidden() && !player->GetInfluenceLevel() && !bootPushUntil && StartGravityWell(*player) ) return;
	}
	idAI::UpdateAIScript();
}

void idAI_Vagary::Hide() {
	EndDebrisRing( false );
	idAI::Hide();
}

void idAI_Vagary::DormantBegin() {
	EndDebrisRing( false );
	idAI::DormantBegin();
}

void idAI_Vagary::Killed( idEntity *inflictor, idEntity *attacker, int damage, const idVec3 &dir, int location ) {
	EndDebrisRing( false );
	idAI::Killed( inflictor, attacker, damage, dir, location );
}

/*
================
idAI_Vagary::Event_ChooseObjectToThrow
================
*/
void idAI_Vagary::Event_ChooseObjectToThrow( const idVec3 &mins, const idVec3 &maxs, float speed, float minDist, float offset ) {
	idEntity *	ent;
	idEntity *	entityList[ MAX_GENTITIES ];
	int			numListedEntities;
	int			i, index;
	float		dist;
	idVec3		vel;
	idVec3		offsetVec( 0, 0, offset );
	idEntity	*enemyEnt = enemy.GetEntity();

	if ( !enemyEnt || spawnArgs.GetInt( castKey ) ) {
		idThread::ReturnEntity( NULL );
		return;
	}

	idVec3 enemyEyePos = lastVisibleEnemyPos + lastVisibleEnemyEyeOffset;
	const idBounds &myBounds = physicsObj.GetAbsBounds();
	idBounds checkBounds( mins, maxs );
	checkBounds.TranslateSelf( physicsObj.GetOrigin() );
	numListedEntities = gameLocal.clip.EntitiesTouchingBounds( checkBounds, -1, entityList, MAX_GENTITIES );

	index = gameLocal.random.RandomInt( numListedEntities );
	for ( i = 0; i < numListedEntities; i++, index++ ) {
		if ( index >= numListedEntities ) {
			index = 0;
		}
		ent = entityList[ index ];
		if ( !ent->IsType( idMoveable::Type ) ) {
			continue;
		}

		if ( ent->fl.hidden || ent->spawnArgs.GetInt(heldKey) ) {
			// don't throw hidden objects
			continue;
		}

		idPhysics *entPhys = ent->GetPhysics();
		const idVec3 &entOrg = entPhys->GetOrigin();
		dist = ( entOrg - enemyEyePos ).LengthFast();
		if ( dist < minDist ) {
			continue;
		}

		idBounds expandedBounds = myBounds.Expand( entPhys->GetBounds().GetRadius() );
		if ( expandedBounds.LineIntersection( entOrg, enemyEyePos ) ) {
			// ignore objects that are behind us
			continue;
		}

		if ( PredictTrajectory( entPhys->GetOrigin() + offsetVec, enemyEyePos, speed, entPhys->GetGravity(),
			entPhys->GetClipModel(), entPhys->GetClipMask(), MAX_WORLD_SIZE, NULL, enemyEnt, ai_debugTrajectory.GetBool() ? 4000 : 0, vel ) ) {
			idThread::ReturnEntity( ent );
			return;
		}
	}

	idThread::ReturnEntity( NULL );
}

/*
================
idAI_Vagary::Event_ThrowObjectAtEnemy
================
*/
void idAI_Vagary::Event_ThrowObjectAtEnemy( idEntity *ent, float speed ) {
	idVec3		vel;
	idEntity	*enemyEnt;
	idPhysics	*entPhys;

	if ( !ent || spawnArgs.GetInt( castKey ) || ent->spawnArgs.GetInt(heldKey) ) return;
	entPhys	= ent->GetPhysics();
	enemyEnt = enemy.GetEntity();
	if ( !enemyEnt ) {
		vel = ( viewAxis[ 0 ] * physicsObj.GetGravityAxis() ) * speed;
	} else {
		PredictTrajectory( entPhys->GetOrigin(), lastVisibleEnemyPos + lastVisibleEnemyEyeOffset, speed, entPhys->GetGravity(),
			entPhys->GetClipModel(), entPhys->GetClipMask(), MAX_WORLD_SIZE, NULL, enemyEnt, ai_debugTrajectory.GetBool() ? 4000 : 0, vel );
		vel *= speed;
	}

	entPhys->SetLinearVelocity( vel );

	if ( ent->IsType( idMoveable::Type ) ) {
		idMoveable *ment = static_cast<idMoveable*>( ent );
		const float impactWindow = 2.5f;
		ment->spawnArgs.Delete("reprisal_ring_impact_until");
		ment->spawnArgs.Delete("reprisal_ring_thrower");
		ment->spawnArgs.Delete("rp_vagary_spent");
		ment->spawnArgs.Delete("reprisal_kick_until");
		ment->spawnArgs.Delete("reprisal_kick_owner");
		ment->spawnArgs.SetInt("rp_vagary_owner",gameLocal.GetSpawnId(this));
		ment->spawnArgs.SetVector("rp_vagary_from",entPhys->GetAbsBounds().GetCenter());
		ment->spawnArgs.SetInt( "reprisal_vagary_throw_until", gameLocal.time + SEC2MS( impactWindow ) );
		ment->EnableDamage( true, impactWindow );
	}
}
