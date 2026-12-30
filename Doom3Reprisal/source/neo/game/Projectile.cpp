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

#include "sys/platform.h"
#include "renderer/ModelManager.h"

#include "gamesys/SysCvar.h"
#include "script/Script_Thread.h"
#include "ai/AI.h"
#include "Player.h"
#include "BrittleFracture.h"
#include "Mover.h"
#include "Moveable.h"
#include "SmokeParticles.h"

#include "Projectile.h"
#include "StationLife.h"

#include "CorpseGore.h"
#include "CoopScenery.h"
#include "renderer/PelletTrace.h"
#include "PinkyLegs.h"
#include "Misc.h"
#include "CampaignBosses.h"
#include "SpentCasings.h"
#include "WorldSpawn.h"

/*
===============================================================================

	idProjectile

===============================================================================
*/


static const char *const REFLECTED_IMP_FIREBALL = "reprisal_reflected_imp_fireball";
static const int BFG_DAMAGE_FREQUENCY			= 333;
static const float BOUNCE_SOUND_MIN_VELOCITY	= 200.0f;
static const float BOUNCE_SOUND_MAX_VELOCITY	= 400.0f;

const idEventDef EV_Explode( "<explode>", NULL );
const idEventDef EV_Fizzle( "<fizzle>", NULL );
const idEventDef EV_RadiusDamage( "<radiusdmg>", "e" );
const idEventDef EV_GetProjectileState( "getProjectileState", NULL, 'd' );

CLASS_DECLARATION( idEntity, idProjectile )
	EVENT( EV_Explode,				idProjectile::Event_Explode )
	EVENT( EV_Fizzle,				idProjectile::Event_Fizzle )
	EVENT( EV_Touch,				idProjectile::Event_Touch )
	EVENT( EV_RadiusDamage,			idProjectile::Event_RadiusDamage )
	EVENT( EV_GetProjectileState,	idProjectile::Event_GetProjectileState )
END_CLASS

/*
================
idProjectile::idProjectile
================
*/
idProjectile::idProjectile( void ) {
	directDamageContact = NULL;
	owner				= NULL;
	lightDefHandle		= -1;
	thrust				= 0.0f;
	thrust_end			= 0;
	smokeFly			= NULL;
	smokeFlyTime		= 0;
	state				= SPAWNED;
	lightOffset			= vec3_zero;
	lightStartTime		= 0;
	lightEndTime		= 0;
	lightColor			= vec3_zero;
	state				= SPAWNED;
	damagePower			= 1.0f;
	memset( &projectileFlags, 0, sizeof( projectileFlags ) );
	memset( &renderLight, 0, sizeof( renderLight ) );

	// note: for net_instanthit projectiles, we will force this back to false at spawn time
	fl.networkSync		= true;
	fl.coopNetworkSync = true;

	netSyncPhysics		= false;
	//added for coop
	selfClientside		= true;
}

/*
================
idProjectile::Spawn
================
*/
void idProjectile::Spawn( void ) {
	physicsObj.SetSelf( this );
	physicsObj.SetClipModel( new idClipModel( GetPhysics()->GetClipModel() ), 1.0f );
	physicsObj.SetContents( 0 );
	physicsObj.SetClipMask( 0 );
	physicsObj.PutToRest();
	SetPhysics( &physicsObj );

	selfClientside = spawnArgs.GetBool( "self_clientside", "1" ); //added for Coop
}

/*
================
idProjectile::Save
================
*/
void idProjectile::Save( idSaveGame *savefile ) const {

	owner.Save( savefile );

	projectileFlags_s flags = projectileFlags;
	LittleBitField( &flags, sizeof( flags ) );
	savefile->Write( &flags, sizeof( flags ) );

	savefile->WriteFloat( thrust );
	savefile->WriteInt( thrust_end );

	savefile->WriteRenderLight( renderLight );
	savefile->WriteInt( (int)lightDefHandle );
	savefile->WriteVec3( lightOffset );
	savefile->WriteInt( lightStartTime );
	savefile->WriteInt( lightEndTime );
	savefile->WriteVec3( lightColor );

	savefile->WriteParticle( smokeFly );
	savefile->WriteInt( smokeFlyTime );

	savefile->WriteInt( (int)state );

	savefile->WriteFloat( damagePower );

	savefile->WriteStaticObject( physicsObj );
	savefile->WriteStaticObject( thruster );
}

/*
================
idProjectile::Restore
================
*/
void idProjectile::Restore( idRestoreGame *savefile ) {
	piercedActors.Clear();
	for ( const idKeyValue *entry = spawnArgs.MatchPrefix( "reprisal_gauss_hit_" ); entry;
	      entry = spawnArgs.MatchPrefix( "reprisal_gauss_hit_", entry ) )
		piercedActors.Append( atoi( entry->GetValue() ) );
	suctionStuck = spawnArgs.GetBool( "reprisal_suction_stuck" );
	passedGlass.Clear();
	for ( const idKeyValue *pane = spawnArgs.MatchPrefix( "reprisal_glass_pass_" ); pane;
	      pane = spawnArgs.MatchPrefix( "reprisal_glass_pass_", pane ) ) {
		passedGlass.Append( atoi( pane->GetValue() ) );
	}

	owner.Restore( savefile );

	savefile->Read( &projectileFlags, sizeof( projectileFlags ) );
	LittleBitField( &projectileFlags, sizeof( projectileFlags ) );

	savefile->ReadFloat( thrust );
	savefile->ReadInt( thrust_end );

	savefile->ReadRenderLight( renderLight );
	savefile->ReadInt( (int &)lightDefHandle );
	// DG: enforce getting fresh handle, else this may be tied to an unrelated light!
	if ( lightDefHandle != -1 ) {
		lightDefHandle = gameRenderWorld->AddLightDef( &renderLight );
	}

	savefile->ReadVec3( lightOffset );
	savefile->ReadInt( lightStartTime );
	savefile->ReadInt( lightEndTime );
	savefile->ReadVec3( lightColor );

	savefile->ReadParticle( smokeFly );
	savefile->ReadInt( smokeFlyTime );

	savefile->ReadInt( (int &)state );

	savefile->ReadFloat( damagePower );

	savefile->ReadStaticObject( physicsObj );
	RestorePhysics( &physicsObj );
	if ( state==LAUNCHED && gameLocal.world ) {
		roundStart=physicsObj.GetOrigin();
		roundFX=gameLocal.world->BeginRound(GetEntityDefName(),owner.GetEntity(),true);
	}
	if ( state == LAUNCHED && spawnArgs.GetBool( "reprisal_gauss" ) && CoopScenery::GoreRules() ) {
		spawnArgs.SetBool( "reprisal_pierces_actors", true );
		gaussFieldRadius = spawnArgs.GetFloat( "gauss_field_radius", "128" );
		if ( !spawnArgs.FindKey( "reprisal_gauss_start" ) ) spawnArgs.SetVector( "reprisal_gauss_start", physicsObj.GetOrigin() );
	} else if ( state == LAUNCHED && CoopScenery::GoreRules() && !idStr::Icmp( GetEntityDefName(), "projectile_plasmablast" ) &&
	            owner.GetEntity() && owner.GetEntity()->IsType( idPlayer::Type ) ) {
		// Older saves already store the remaining count, including zero after the second bounce.
		plasmaBouncesLeft = idMath::ClampInt( -1, MAX_PLASMA_BOUNCES, spawnArgs.GetInt( "reprisal_plasma_bounce", "-1" ) );
	}

	savefile->ReadStaticObject( thruster );
	thruster.SetPhysics( &physicsObj );

	// Older saves identify an outgoing parry by its new owner and straight flight.
	if ( !gameLocal.isMultiplayer && !idStr::Icmp( GetEntityDefName(), "projectile_impfireball" ) &&
	     !spawnArgs.FindKey( REFLECTED_IMP_FIREBALL ) ) {
		const idEntity *shooter = owner.GetEntity();
		const bool returned = state == LAUNCHED && shooter && shooter->IsType( idPlayer::Type ) &&
		                      spawnArgs.GetFloat( "gravity" ) > 0.0f && physicsObj.GetGravity().LengthSqr() == 0.0f;
		spawnArgs.SetBool( REFLECTED_IMP_FIREBALL, returned );
	}

	// Original saves may already contain an imp in the middle of a throw.
	if ( savefile->GetInternalSavegameVersion() < 3 && state == CREATED && GetBindMaster() &&
			!gameLocal.isMultiplayer && GetBindJoint() != INVALID_JOINT ) EnableHeldFireballTarget();

	if ( smokeFly != NULL ) {
		idVec3 dir;
		dir = physicsObj.GetLinearVelocity();
		dir.NormalizeFast();
		gameLocal.smokeParticles->EmitSmoke( smokeFly, gameLocal.time, gameLocal.random.RandomFloat(), GetPhysics()->GetOrigin(), GetPhysics()->GetAxis() );
	}
}

/*
================
idProjectile::GetOwner
================
*/
bool idProjectile::LooseGrenade() const {
	if ( gameLocal.isMultiplayer || state!=LAUNCHED || IsHidden() || suctionStuck || GetBindMaster() ||
	     spawnArgs.GetBool("reprisal_suction_stuck") || gameLocal.time<spawnArgs.GetInt("reprisal_boot_ready") ) return false;
	const char *kind=GetEntityDefName();
	return !idStr::Icmp(kind,"projectile_grenade") || !idStr::Icmpn(kind,"projectile_grenade_",19) ||
	       spawnArgs.GetBool("reprisal_kickable_grenade");
}

void idProjectile::BootGrenade( idPlayer &marine, const idVec3 &velocity ) {
	if ( !LooseGrenade() ) return;
	// Never relaunch: the existing event retains the cooked fuse, damage
	// and contact settings. Transfer credit and the clip owner together.
	const bool returned=owner.GetEntity()!=&marine;
	// A returned flushing grenade should carry the full kick impulse.
	spawnArgs.Delete("rp_flush_round");
	if ( returned ) {
		owner=&marine;
		physicsObj.GetClipModel()->SetOwner(&marine);
		marine.AddProjectilesFired(1);
	}
	spawnArgs.SetInt("reprisal_boot_ready",gameLocal.time+260);
	spawnArgs.SetInt("reprisal_frag_alarm",gameLocal.time+960);
	spawnArgs.SetInt("reprisal_frag_rolls",0);
	physicsObj.Activate();
	physicsObj.SetLinearVelocity(velocity);
	physicsObj.SetAngularVelocity(velocity.Cross(physicsObj.GetGravityNormal())*.034f);
	BecomeActive(TH_PHYSICS|TH_THINK);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Grenade kicked returned=%d speed=%.0f\n",returned,velocity.Length());
}

idEntity *idProjectile::GetOwner( void ) const {
	return owner.GetEntity();
}

void idProjectile::EnableHeldFireballTarget() {
	idEntity *imp = GetBindMaster();
	if ( gameLocal.isMultiplayer || state != CREATED || !imp || imp != owner.GetEntity() ||
			idStr::Icmp( GetEntityDefName(), "projectile_impfireball" ) ||
			idStr::Icmp( imp->spawnArgs.GetString( "scriptobject" ), "monster_demon_imp" ) ) return;
	// A small shot-only clip follows the existing particle and joint. Movement and
	// splash damage must not trip a precision target in the imp's hand.
	fl.takedamage = false;
	physicsObj.SetContents( CONTENTS_RENDERMODEL );
	physicsObj.SetClipMask( 0 );
}

bool idProjectile::BurstHeldFireball( idEntity *shooter, const idVec3 &direction ) {
	if ( state != CREATED || !GetBindMaster() || GetBindMaster() != owner.GetEntity() ||
			!GetBindMaster()->IsType( idAI::Type ) || idStr::Icmp( GetEntityDefName(), "projectile_impfireball" ) ) return false;
	idAI *imp = static_cast<idAI *>( GetBindMaster() );
	const jointHandle_t hand = GetBindJoint();
	if ( hand == INVALID_JOINT || imp->health <= 0 || !imp->fl.takedamage || imp->IsHidden() ) return false;
	const idDict *grenade = gameLocal.FindEntityDefDict( "projectile_grenade", false );
	if ( !grenade || !imp->BreakHeldFireball( this ) ) return false;

	trace_t burst = {};
	burst.endpos = physicsObj.GetOrigin();
	burst.endAxis = physicsObj.GetAxis();
	burst.c.point = burst.endpos;
	// A rupture in free space has no impact plane. Explode keeps the blast centered on the orb.
	burst.c.normal.Zero();
	burst.c.entityNum = ENTITYNUM_WORLD;
	Unbind();
	owner = shooter;

	// Use the local grenade's blast, sound and smoke while retaining the fireball's orange flash.
	static const char *const grenadeKeys[] = { "def_splash_damage", "model_detonate", "snd_explode", "detonation_axis", "debris_count" };
	for ( const char *key : grenadeKeys ) {
		spawnArgs.Set( key, grenade->GetString( key ) );
	}
	// Nearby actors receive the radial blast. Its holder takes one localized hit at the throwing hand.
	Explode( burst, imp );
	imp->Damage( this, shooter, direction, "damage_reprisal_imp_orb_grip", 1.0f, hand );
	return true;
}

/*
================
idProjectile::Create
================
*/
void idProjectile::Create( idEntity *owner, const idVec3 &start, const idVec3 &dir ) {
	idDict		args;
	idStr		shaderName;
	idVec3		light_color;
	idVec3		light_offset;
	idVec3		tmp;
	idMat3		axis;

	Unbind();
	if ( !idStr::Icmp( GetEntityDefName(), "projectile_impfireball" ) ) spawnArgs.SetBool( REFLECTED_IMP_FIREBALL, false );

	// align z-axis of model with the direction
	axis = dir.ToMat3();
	tmp = axis[2];
	axis[2] = axis[0];
	axis[0] = -tmp;

	physicsObj.SetOrigin( start );
	physicsObj.SetAxis( axis );

	physicsObj.GetClipModel()->SetOwner( owner );

	this->owner = owner;
	if ( owner && owner->IsType(idAI::Type) ) {
		const int desk = owner->spawnArgs.GetInt("reprisal_test_desk");
		if ( desk ) spawnArgs.SetInt("reprisal_test_desk", desk);
	}

	memset( &renderLight, 0, sizeof( renderLight ) );
	shaderName = spawnArgs.GetString( "mtr_light_shader" );
	if ( *(const char *)shaderName ) {
		renderLight.shader = declManager->FindMaterial( shaderName, false );
		renderLight.pointLight = true;
		renderLight.lightRadius[0] =
		renderLight.lightRadius[1] =
		renderLight.lightRadius[2] = spawnArgs.GetFloat( "light_radius" );
		spawnArgs.GetVector( "light_color", "1 1 1", light_color );
		renderLight.shaderParms[0] = light_color[0];
		renderLight.shaderParms[1] = light_color[1];
		renderLight.shaderParms[2] = light_color[2];
		renderLight.shaderParms[3] = 1.0f;
	}

	spawnArgs.GetVector( "light_offset", "0 0 0", lightOffset );

	lightStartTime = 0;
	lightEndTime = 0;
	smokeFlyTime = 0;

	damagePower = 1.0f;

	UpdateVisuals();

	state = CREATED;

	if ( spawnArgs.GetBool( "net_fullphysics" ) ) {
		netSyncPhysics = true;
	}
}

/*
=================
idProjectile::~idProjectile
=================
*/
idProjectile::~idProjectile() {
	StopSound( SND_CHANNEL_ANY, false );
	FreeLightDef();
}

/*
=================
idProjectile::FreeLightDef
=================
*/
void idProjectile::FreeLightDef( void ) {
	if ( lightDefHandle != -1 ) {
		gameRenderWorld->FreeLightDef( lightDefHandle );
		lightDefHandle = -1;
	}
}

static bool IsShotgunPellet( const char *projectile ) {
	return !idStr::Icmpn( projectile, "projectile_bullet_shotgun", sizeof( "projectile_bullet_shotgun" ) - 1 );
}

int idProjectile::PelletVolley() const {
	if ( !IsShotgunPellet(GetEntityDefName()) ) return -1;
	int launchTime;
	if ( spawnArgs.GetInt("reprisal_pellet_volley","-1",launchTime) ) return launchTime;
	// Pellets already in flight in older saves retain their absolute thrust deadline.
	return thrust_end - SEC2MS(spawnArgs.GetFloat("thrust_end"));
}

static bool IsPlayerGrenade( const idEntity *shooter, const char *kind ) {
	return CoopScenery::Gore() && shooter && shooter->IsType( idPlayer::Type ) && !idStr::Icmp( kind, "projectile_grenade" );
}

/*
=================
idProjectile::Launch
=================
*/
void idProjectile::Launch( const idVec3 &start, const idVec3 &dir, const idVec3 &pushVelocity, const float timeSinceFire, const float launchPower, const float dmgPower ) {
	float			fuse;
	float			endthrust;
	idVec3			velocity;
	idAngles		angular_velocity;
	float			linear_friction;
	float			angular_friction;
	float			contact_friction;
	float			bounce;
	float			mass;
	float			speed;
	float			gravity;
	idVec3			gravVec;
	idVec3			tmp;
	idMat3			axis;
	int				contents;
	int				clipMask;

	if ( CoopScenery::Gore() && IsShotgunPellet(GetEntityDefName()) ) spawnArgs.SetInt("reprisal_pellet_volley",gameLocal.time);

	// allow characters to throw projectiles during cinematics, but not the player
	if ( owner.GetEntity() && !owner.GetEntity()->IsType( idPlayer::Type ) ) {
		cinematic = owner.GetEntity()->cinematic;
	} else {
		cinematic = false;
	}

	const bool gauss = spawnArgs.GetBool( "reprisal_gauss" );
	if ( gauss && CoopScenery::Gore() ) {
		spawnArgs.SetBool( "reprisal_pierces_actors", true );
		gaussFieldRadius = spawnArgs.GetFloat( "gauss_field_radius", "128" );
		spawnArgs.SetVector( "reprisal_gauss_start", start );
	} else if ( CoopScenery::Gore() && !idStr::Icmp( GetEntityDefName(), "projectile_plasmablast" ) &&
	            owner.GetEntity() && owner.GetEntity()->IsType( idPlayer::Type ) &&
	            static_cast<idPlayer *>( owner.GetEntity() )->HasWeaponModule( "reprisal_plasma_ricochet_owned" ) ) {
		plasmaBouncesLeft = MAX_PLASMA_BOUNCES;
		spawnArgs.SetInt( "reprisal_plasma_bounce", plasmaBouncesLeft );
	}

	thrust				= spawnArgs.GetFloat( "thrust" );
	endthrust			= spawnArgs.GetFloat( "thrust_end" );

	spawnArgs.GetVector( "velocity", "0 0 0", velocity );

	speed = velocity.Length() * launchPower;

	if (g_fastMonsters.GetBool() && owner.GetEntity() && owner.GetEntity()->IsType(idAI::Type) && static_cast<idAI*>(owner.GetEntity())->team == 1) {
		speed *= FM_PROJECTILE_SPEED_MULTIPLIER;
	}

	damagePower = dmgPower;

	spawnArgs.GetAngles( "angular_velocity", "0 0 0", angular_velocity );

	linear_friction		= spawnArgs.GetFloat( "linear_friction" );
	angular_friction	= spawnArgs.GetFloat( "angular_friction" );
	contact_friction	= spawnArgs.GetFloat( "contact_friction" );
	bounce				= spawnArgs.GetFloat( "bounce" );
	mass				= spawnArgs.GetFloat( "mass" );
	gravity				= spawnArgs.GetFloat( "gravity" );
	fuse				= spawnArgs.GetFloat( "fuse" );

	projectileFlags.detonate_on_world	= spawnArgs.GetBool( "detonate_on_world" );
	projectileFlags.detonate_on_actor	= spawnArgs.GetBool( "detonate_on_actor" );
	const float contactFraction = spawnArgs.GetFloat( "remake_contact_fraction" );
	bool detonateOnTrigger = spawnArgs.GetBool( "detonate_on_trigger" );
	const bool playerGrenade = IsPlayerGrenade( owner.GetEntity(), GetEntityDefName() );
	const bool suction = playerGrenade && spawnArgs.GetBool( "reprisal_suction" );
	if ( playerGrenade ) {
		speed *= spawnArgs.GetFloat( "campaign_throw_scale", "1.5" );
		bounce = spawnArgs.GetFloat( "campaign_throw_bounce", ".22" );
		contact_friction = spawnArgs.GetFloat( "campaign_throw_friction", ".48" );
	}
	if ( contactFraction > 0.0f && CoopScenery::GoreRules() && owner.GetEntity() && owner.GetEntity()->IsType( idPlayer::Type ) ) {
		// Only a late release arms general impact detonation. An equipped grenade also checks enemy hits in Collide().
		const bool contact = launchPower >= HANDGRENADE_BASE_POWER + fuse * contactFraction;
		projectileFlags.detonate_on_actor = contact;
		projectileFlags.detonate_on_world = contact;
		detonateOnTrigger = detonateOnTrigger && contact;
	}
	if ( suction ) {
		projectileFlags.detonate_on_world = projectileFlags.detonate_on_actor = false;
		detonateOnTrigger = false;
	}
	projectileFlags.randomShaderSpin	= spawnArgs.GetBool( "random_shader_spin" );

	if ( mass <= 0 ) {
		gameLocal.Error( "Invalid mass on '%s'\n", GetEntityDefName() );
	}

	thrust *= mass;
	thrust_end = SEC2MS( endthrust ) + gameLocal.time;

	lightStartTime = 0;
	lightEndTime = 0;

	if ( health ) {
		fl.takedamage = true;
	}

	gravVec = gameLocal.GetGravity();
	gravVec.NormalizeFast();

	Unbind();

	// align z-axis of model with the direction
	axis = dir.ToMat3();
	tmp = axis[2];
	axis[2] = axis[0];
	axis[0] = -tmp;

	contents = 0;
	clipMask = MASK_SHOT_RENDERMODEL;
	if ( detonateOnTrigger ) {
		contents |= CONTENTS_TRIGGER;
	}
	if ( !spawnArgs.GetBool( "no_contents" ) ) {
		contents |= CONTENTS_PROJECTILE;
		clipMask |= CONTENTS_PROJECTILE;
	}

	roundStart=start;
	roundFX=gameLocal.world ? gameLocal.world->BeginRound(GetEntityDefName(),owner.GetEntity()) : 0;
	// don't do tracers on client, we don't know origin and direction
	if ( spawnArgs.GetBool( "tracers" ) && gameLocal.random.RandomFloat() > 0.5f && !(roundFX&idWorldspawn::ROUND_HOSTILE) ) {
		SetModel( spawnArgs.GetString( "model_tracer" ) );
		projectileFlags.isTracer = true;
	}

	physicsObj.SetMass( mass );
	physicsObj.SetFriction( linear_friction, angular_friction, contact_friction );
	if ( contact_friction == 0.0f ) {
		physicsObj.NoContact();
	}
	physicsObj.SetBouncyness( bounce );
	physicsObj.SetGravity( gravVec * gravity );
	physicsObj.SetContents( contents );
	physicsObj.SetClipMask( clipMask );
	idVec3 throwDir = axis[2];
	if ( playerGrenade && launchPower > 0 ) {
		// A small upward component improves level throws without deflecting a vertical one.
		throwDir -= (gravVec - throwDir * (throwDir*gravVec)) * spawnArgs.GetFloat( "campaign_throw_lift", ".14" );
		throwDir.Normalize();
	}
	physicsObj.SetLinearVelocity( throwDir * speed + pushVelocity );
	if(!gameLocal.isMultiplayer && owner.GetEntity() && owner.GetEntity()->IsType(idPlayer::Type) &&
	   (!idStr::Icmp(GetEntityDefName(),"projectile_rocket") || spawnArgs.GetBool("reprisal_rocket_guidance"))) {
		trace_t threat; gameLocal.clip.TracePoint(threat,start,start+throwDir*1500.f,MASK_SHOT_BOUNDINGBOX,owner.GetEntity());
		idEntity *e=threat.fraction<1?gameLocal.GetTraceEntity(threat):NULL;
		if(e && e->IsType(idAI::Type)) static_cast<idAI*>(e)->WarnIncomingRocket(start,physicsObj.GetLinearVelocity());
	}
	physicsObj.SetAngularVelocity( angular_velocity.ToAngularVelocity() * axis );
	physicsObj.SetOrigin( start );
	physicsObj.SetAxis( axis );

	thruster.SetPosition( &physicsObj, 0, idVec3( GetPhysics()->GetBounds()[ 0 ].x, 0, 0 ) );

	if ( !gameLocal.isClient || this->clientsideNode.InList() ) {
		if ( fuse <= 0 ) {
			if (gameLocal.isClient) {
				CS_PostEventMS( &EV_Remove, spawnArgs.GetInt( "remove_time", "1500" ) );
			} else {
				// run physics for 1 second
				RunPhysics();
				PostEventMS( &EV_Remove, spawnArgs.GetInt( "remove_time", "1500" ) );
			}
		} else if ( spawnArgs.GetBool( "detonate_on_fuse" ) ) {
			if ( !suction || launchPower <= 0 ) fuse -= timeSinceFire;
			if ( fuse < 0.0f ) {
				fuse = 0.0f;
			}
			if (gameLocal.isClient) {
				CS_PostEventSec( &EV_Explode, fuse );
			} else {
				PostEventSec( &EV_Explode, fuse );
			}
		} else {
			fuse -= timeSinceFire;
			if ( fuse < 0.0f ) {
				fuse = 0.0f;
			}
			if (gameLocal.isClient) {
				CS_PostEventSec( &EV_Fizzle, fuse );
			} else {
				PostEventSec( &EV_Fizzle, fuse );
			}
		}
	}

	if ( projectileFlags.isTracer ) {
		StartSound( "snd_tracer", SND_CHANNEL_BODY, 0, false, NULL );
	} else {
		StartSound( "snd_fly", SND_CHANNEL_BODY, 0, false, NULL );
	}

	smokeFlyTime = 0;
	const char *smokeName = spawnArgs.GetString( "smoke_fly" );
	if ( *smokeName != '\0' ) {
		smokeFly = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, smokeName ) );
		if ( gameLocal.isClient && this->clientsideNode.InList()  ) {
			smokeFlyTime = gameLocal.realClientTime;
		} else {
			smokeFlyTime = gameLocal.time;
		}
	}
	if ( gauss && CoopScenery::Gore() ) {
		const char *flashName = spawnArgs.GetString( "smoke_launch" );
		const idDeclParticle *flash = *flashName ? static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, flashName, false ) ) : NULL;
		if ( flash ) gameLocal.smokeParticles->EmitSmoke( flash, gameLocal.time, gameLocal.random.RandomFloat(), start, physicsObj.GetAxis() );
	}

	// used for the plasma bolts but may have other uses as well
	if ( projectileFlags.randomShaderSpin ) {
		float f = gameLocal.random.RandomFloat();
		f *= 0.5f;
		renderEntity.shaderParms[SHADERPARM_DIVERSITY] = f;
	}


	if (gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased() && this->clientsideNode.InList()) {
		RunPhysics(); //run physics atleast once
	}
	UpdateVisuals();

	state = LAUNCHED;
	if ( playerGrenade && fuse>.16f ) {
		spawnArgs.SetInt("reprisal_frag_alarm",gameLocal.time+Min(1920,int(fuse*1000)));
		spawnArgs.SetInt("reprisal_frag_scan",gameLocal.time+174);
		spawnArgs.SetInt("reprisal_frag_rolls",0);
		BecomeActive(TH_THINK);
	}
}

/*
================
idProjectile::Think
================
*/
void idProjectile::Think( void ) {
	if ( state==LAUNCHED && physicsObj.GetGravity().z<0 && spawnArgs.FindKey("rp_high_arc") ) {
		idVec3 direction=physicsObj.GetLinearVelocity();
		if ( direction.Normalize()>1 ) {
			const idMat3 aim=direction.ToMat3();
			physicsObj.SetAxis(idMat3(-aim[2],aim[1],aim[0]));
		}
	}
	if ( spawnArgs.FindKey("reprisal_frag_alarm") && gameLocal.time>=spawnArgs.GetInt("reprisal_frag_scan") ) {
		const int now=gameLocal.time;
		int count=spawnArgs.GetInt("reprisal_frag_rolls");
		if ( state!=LAUNCHED || now>=spawnArgs.GetInt("reprisal_frag_alarm") || count>=3 || IsHidden() ) {
			spawnArgs.Delete("reprisal_frag_alarm");
		} else {
			spawnArgs.SetInt("reprisal_frag_scan",now+118);
			const idVec3 start=physicsObj.GetOrigin();
			idVec3 look=physicsObj.GetLinearVelocity()*.31f+physicsObj.GetGravity()*.048f; look.Truncate(210);
			trace_t end; gameLocal.clip.TracePoint(end,start,start+look,MASK_SOLID,this);
			idEntity *nearby[MAX_GENTITIES];
			const int size=gameLocal.clip.EntitiesTouchingBounds(idBounds(end.endpos).Expand(208.f),CONTENTS_BODY,nearby,MAX_GENTITIES);
			for ( int i=0;i<size && count<3;++i ) {
				idEntity *e=nearby[i];
				if ( !e->IsType(idAI::Type) || e->health<=0 || e->fl.isDormant ||
				     (e->GetPhysics()->GetOrigin()-end.endpos).LengthSqr()>Square(208.f) ) continue;
				if ( static_cast<idAI*>(e)->DiveFromFrag(end.endpos) ) ++count;
			}
			spawnArgs.SetInt("reprisal_frag_rolls",count);
		}
	}

	if ( thinkFlags & TH_THINK ) {
		if ( thrust && ( gameLocal.time < thrust_end ) ) {
			// evaluate force
			thruster.SetForce( GetPhysics()->GetAxis()[ 0 ] * thrust );
			thruster.Evaluate( gameLocal.time );
		}
	}

	// Attached charges have no collision body of their own. Keep the timer alive even
	// if the animated host is removed, gibbed, teleported or replaced with another entity.
	if ( suctionStuck ) {
		FollowSuctionSurface();
	} else if ( state == LAUNCHED && CoopScenery::GoreRules() &&
	            !idStr::Icmp( GetEntityDefName(), "projectile_bullet_shotgun_double" ) &&
	            owner.GetEntity() && owner.GetEntity()->IsType( idPlayer::Type ) ) {
		idScopedPelletTrace pellet;
		RunPhysics();
	} else {
		RunPhysics();
	}

	if ( state==LAUNCHED && (roundFX&idWorldspawn::ROUND_HOSTILE) && gameLocal.world ) {
		gameLocal.world->RoundSegment(roundFX,roundStart,physicsObj.GetOrigin());
		roundStart=physicsObj.GetOrigin();
	}
	Present();

	// add the particles
	if ( smokeFly != NULL && smokeFlyTime && !IsHidden() ) {
		idVec3 dir = -GetPhysics()->GetLinearVelocity();
		dir.Normalize();
		if ( !gameLocal.smokeParticles->EmitSmoke( smokeFly, smokeFlyTime, gameLocal.random.RandomFloat(), GetPhysics()->GetOrigin(), dir.ToMat3() ) ) {
			smokeFlyTime = gameLocal.time;
		}
	}

	// add the light
	if ( renderLight.lightRadius.x > 0.0f && g_projectileLights.GetBool() ) {
		renderLight.origin = GetPhysics()->GetOrigin() + GetPhysics()->GetAxis() * lightOffset;
		renderLight.axis = GetPhysics()->GetAxis();
		if ( ( lightDefHandle != -1 ) ) {
			if ( lightEndTime > 0 && gameLocal.time <= lightEndTime + gameLocal.GetMSec() ) {
				idVec3 color( 0, 0, 0 );
				if ( gameLocal.time < lightEndTime ) {
					float frac = ( float )( gameLocal.time - lightStartTime ) / ( float )( lightEndTime - lightStartTime );
					color.Lerp( lightColor, color, frac );
				}
				renderLight.shaderParms[SHADERPARM_RED] = color.x;
				renderLight.shaderParms[SHADERPARM_GREEN] = color.y;
				renderLight.shaderParms[SHADERPARM_BLUE] = color.z;
			}
			gameRenderWorld->UpdateLightDef( lightDefHandle, &renderLight );
		} else {
			lightDefHandle = gameRenderWorld->AddLightDef( &renderLight );
		}
	}
}

bool idProjectile::CanBeParried() const {
	const idEntity *thrower = owner.GetEntity();
	return (!gameLocal.isMultiplayer || (gameLocal.isServer && gameLocal.gameType == GAME_COOP)) && state == LAUNCHED &&
	       !idStr::Icmp( GetEntityDefName(), "projectile_impfireball" ) && thrower && thrower->IsType( idAI::Type ) &&
	       !idStr::Icmp( thrower->spawnArgs.GetString( "scriptobject" ), "monster_demon_imp" );
}

// Keep the live projectile and its original fuse. Both owners change so the
// thrower can be hit and a kill is credited to the defending player.
void idProjectile::ReflectProjectile( idPlayer &defender, const idVec3 &impactOrigin ) {
	spawnArgs.SetBool( REFLECTED_IMP_FIREBALL, true );
	owner = &defender;
	physicsObj.GetClipModel()->SetOwner( &defender );
	defender.AddProjectilesFired( 1 );
	const idVec3 &eye = defender.firstPersonViewOrigin;
	const idVec3 &forward = defender.firstPersonViewAxis[0];
	trace_t aim;
	gameLocal.clip.TracePoint( aim, eye, eye + forward * MAX_WORLD_SIZE, MASK_SHOT_RENDERMODEL, &defender );
	idVec3 outgoing = aim.endpos - impactOrigin;
	if ( aim.fraction == 0.0f || outgoing.Normalize() < 0.01f ) {
		outgoing = forward;
	}
	const idMat3 axis = outgoing.ToMat3();
	physicsObj.SetOrigin( impactOrigin );
	physicsObj.SetAxis( idMat3( -axis[2], axis[1], axis[0] ) );
	physicsObj.SetGravity( vec3_origin );
	physicsObj.SetAngularVelocity( vec3_origin );
	physicsObj.SetLinearVelocity( outgoing * GetVelocity( &spawnArgs ).Length() );
#ifdef COOP_TEST
	if(getenv("COOP_FOCUS")) gameLocal.Printf("FOCUS reflected owner=%d speedForward=%g\n",owner.GetEntity()->entityNumber,physicsObj.GetLinearVelocity()*forward);
#endif
	UpdateVisuals();
}

// Both direct damage and splash use this bonus for enemies of the defender.
float idProjectile::ParryDamageScale( const idEntity *target ) const {
	if ( !target || !target->IsType( idAI::Type ) || !spawnArgs.GetBool( REFLECTED_IMP_FIREBALL ) ) return 1.0f;
	const idEntity *defender = owner.GetEntity();
	if ( !defender || !defender->IsType( idPlayer::Type ) ) return 1.0f;
	return static_cast<const idAI *>( target )->team != static_cast<const idPlayer *>( defender )->team ? 3.0f : 1.0f;
}

static float CorpseShotSpeed( const char *projectile ) {
	if ( !idStr::Icmp( projectile, "projectile_bullet_pistol" ) ) return 56.0f;
	if ( !idStr::Icmp( projectile, "projectile_bullet_machinegun" ) ) return 44.0f;
	if ( !idStr::Icmp( projectile, "projectile_chaingunbullet" ) ) return 48.0f;
	if ( IsShotgunPellet( projectile ) ) return 23.0f;
	if ( !idStr::Icmp( projectile, "projectile_plasmablast" ) ) return 24.0f;
	return 0.0f;
}

static void PushShotLimb( idEntity &piece, const idPlayer &shooter, const trace_t &hit, idVec3 dir, const char *projectile ) {
	const bool pellet = IsShotgunPellet( projectile );
	const idPhysics *physics = piece.GetPhysics();
	const idVec3 up = -physics->GetGravityNormal();
	const bool pistolChip = piece.IsType( idDebris::Type ) && !idStr::Icmp( projectile, "projectile_bullet_pistol" );
	// Tiny chips need a short hop to clear floor friction before they can slide.
	float speed = pistolChip ? 85.0f : 0.78f * CorpseShotSpeed( projectile );
	float limit = 2.0f * speed;
	if ( pellet ) {
		const float distance = ( hit.c.point - shooter.GetEyePosition() ).Length();
		const float close = idMath::ClampFloat( 0.0f, 1.0f, ( 256.0f - distance ) / 176.0f );
		const bool doubleBarrel = !idStr::Icmp( projectile, "projectile_bullet_shotgun_double" );
		speed = 8.0f + 54.0f * close;
		limit = 56.0f + ( doubleBarrel ? 354.0f : 284.0f ) * close;
	}
	if ( up.LengthSqr() > 0.0f && ( physics->IsAtRest() || physics->HasGroundContacts() ) ) {
		// Looking down at the floor should send the part away from the shooter.
		dir -= up * Min( 0.0f, dir * up );
		if ( dir.Normalize() < 0.01f ) dir = shooter.firstPersonViewAxis[1].Cross( up );
		dir += up * ( ( pellet || pistolChip ) ? 0.52f : 0.16f );
		dir.Normalize();
	}
	// Count only pellets that actually connect. Keep existing momentum from other forces.
	speed = Min( speed, limit - physics->GetLinearVelocity() * dir );
	if ( speed <= 0 ) return;
	const float radius=physics->GetBounds().GetRadius(physics->GetBounds().GetCenter());
	const bool large=radius>=4.f || corpseGore::IsDetachedLimb(&piece);
	if ( large && (physics->IsAtRest() || physics->HasGroundContacts()) ) {
		dir+=up*idMath::ClampFloat(.1f,.42f,radius*.024f);
		dir.Normalize();
		speed=Min(speed*1.28f,limit);
	}
	corpseGore::PushLimbAtContact(piece,hit.c.point,dir*speed);
	if ( large && gameLocal.world && g_goreExtras.GetBool() && speed>24 && !piece.spawnArgs.GetInt("reprisal_burn_grade") &&
	     gameLocal.time>=piece.spawnArgs.GetInt("reprisal_piece_kicked") ) {
		piece.spawnArgs.SetInt("reprisal_piece_kicked",gameLocal.time+260);
		piece.spawnArgs.SetBool("reprisal_fragment_wet",true);
		corpseGore::EmitDrops("reprisal_stump_drip",hit.c.point,dir+up,piece.entityNumber);
	}
}

bool idProjectile::TraceFleshImpact( const idVec3 &start, const idVec3 &end, trace_t &collision ) const {
	if ( !SpentCasings::HasFleshFragments() || spawnArgs.GetBool( "reprisal_pierces_actors" ) || !owner.GetEntity() || !owner.GetEntity()->IsType( idPlayer::Type ) ) return false;
	const char *name = GetEntityDefName();
	if ( idStr::Icmp( name, "projectile_bullet_pistol" ) && !IsShotgunPellet( name ) ) return false;
	idVec3 dir = end - start;
	const float length = dir.Normalize();
	if ( length < 0.001f ) return false;
	idVec3 stop = collision.fraction < 1.0f ? collision.endpos : end;
	if ( collision.fraction < 1.0f && ( collision.c.contents & CONTENTS_SOLID ) ) {
		// The bullet box stops before the surface. Its center ray can still meet a
		// thin shard lying in that gap. Limit the extension against actual cover.
		const float extra = Min( ( collision.c.point - stop ) * dir, ( end - stop ) * dir );
		if ( extra > 0.0f ) {
			trace_t cover;
			gameLocal.clip.TracePoint( cover, stop, stop + dir * extra, physicsObj.GetClipMask(), this );
			stop += dir * Min( extra, cover.fraction * extra + CM_CLIP_EPSILON );
		}
	}
	idVec3 point, normal;
	idDebris *piece = SpentCasings::TraceFleshFragment( start, stop, point, normal, PelletVolley() );
	if ( !piece ) return false;

	// Deliver exactly one ordinary projectile collision, including for a settled
	// render-only fragment. Nothing behind this triangle receives this bullet.
	collision.fraction = idMath::ClampFloat( 0.0f, 1.0f, ( point - start ) * dir / length );
	collision.endpos = point;
	collision.endAxis = physicsObj.GetAxis();
	collision.c = contactInfo_t();
	collision.c.type = CONTACT_TRMVERTEX;
	collision.c.entityNum = piece->entityNumber;
	collision.c.point = point;
	collision.c.normal = normal;
	collision.c.dist = point * normal;
	collision.c.contents = CONTENTS_CORPSE;
	const idRenderModel *model = piece->GetRenderEntity()->hModel;
	if ( model && model->NumBaseSurfaces() ) collision.c.material = model->Surface( 0 )->shader;
	return true;
}

// Both the projectile and the rigid-body solver can push the same target.
bool idProjectile::SuppressesImpactImpulse( idEntity *target ) const {
	if ( !owner.GetEntity() || !owner.GetEntity()->IsType( idPlayer::Type ) ) return false;
	if ( !gameLocal.isMultiplayer && CorpseShotSpeed( GetEntityDefName() ) > 0 &&
	     ( ( target && corpseGore::IsLooseFlesh( target ) ) || idAFEntity_Base::ImpactRagdoll( target ) ) ) return true;
	if ( idStr::Icmp( GetEntityDefName(), "projectile_plasmablast" ) ) return false;
	if ( target && target->IsType( idAFAttachment::Type ) )
		target = static_cast<idAFAttachment *>( target )->GetBody();
	return target && ( target->IsType( idActor::Type ) || target->spawnArgs.GetBool( "remakeCorpse" ) ||
		( target->IsType( idAFEntity_Base::Type ) && target->spawnArgs.GetBool( "bleed" ) ) );
}

// Give a prone AF one coherent roll per close blast. Bodies moving together
// keep their joint constraints and the later pellets still react at the point of contact.
static void RollShotgunCorpse( idAFEntity_Base &corpse, const idPlayer &shooter, const idVec3 &hit, bool doubleBarrel ) {
	const int now = gameLocal.time;
	if ( now - corpse.spawnArgs.GetInt( "reprisal_last_shotgun_roll", "-1000" ) < 120 ) return;
	const float range = ( hit - shooter.GetEyePosition() ).Length();
	const float close = idMath::ClampFloat( 0.0f, 1.0f, ( 245.0f - range ) / 170.0f );
	if ( close <= 0.0f ) return;
	idPhysics_AF &af = *corpse.GetAFPhysics();
	const idVec3 up = -af.GetGravityNormal();
	const idVec3 center = af.GetOrigin();
	idVec3 longest = vec3_origin;
	for ( int i = 0; i < af.GetNumBodies(); ++i ) {
		if ( !af.GetContents( i ) ) continue;
		const idVec3 limb = af.GetOrigin( i ) - center;
		if ( limb.LengthSqr() > longest.LengthSqr() ) longest = limb;
	}
	idVec3 axis = longest - up * ( longest * up );
	if ( axis.LengthSqr() < 0.48f * longest.LengthSqr() || axis.Normalize() < 3.0f ) return;
	corpse.spawnArgs.SetInt( "reprisal_last_shotgun_roll", now );
	// Raise the struck side. A centered hit rolls away from the shooter.
	const idVec3 side = up.Cross( axis );
	float lever = ( hit - center ) * side;
	if ( idMath::Fabs( lever ) < 1.0f ) lever = ( shooter.GetEyePosition() - center ) * side;
	if ( lever < 0.0f ) axis = -axis;
	const float weight = idMath::ClampFloat( 0.40f, 1.15f, 150.0f / Max( 1.0f, af.GetMass() ) );
	const float rate = ( doubleBarrel ? 16.0f : 13.5f ) * close * weight;
	const float lift = ( doubleBarrel ? 265.0f : 228.0f ) * close * weight;
	const float delta = Max( 0.0f, rate - af.GetAngularVelocity() * axis );
	const idVec3 omega = axis * delta;
	const idVec3 carry = up * Max( 0.0f, lift - af.GetLinearVelocity() * up );
	for ( int i = 0; i < af.GetNumBodies(); ++i ) {
		if ( !af.GetContents( i ) ) continue;
		const idVec3 offset = af.GetOrigin( i ) - center;
		af.SetLinearVelocity( af.GetLinearVelocity( i ) + carry + omega.Cross( offset ), i );
		const idVec3 spin = af.GetAngularVelocity( i );
		af.SetAngularVelocity( spin + axis * Max( 0.0f, rate - spin * axis ), i );
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Shotgun roll %s rate %.2f lift %.1f\n", corpse.name.c_str(), rate, lift );
}

void idProjectile::TipKilledRagdoll( idPhysics_AF &ragdoll, const idVec3 &impactDirection ) const {
	const idEntity *shooter = owner.GetEntity();
	const char *projectile = GetEntityDefName();
	if ( !shooter || !shooter->IsType( idPlayer::Type ) || !ragdoll.IsPushable() ) return;
	if ( CorpseShotSpeed( projectile ) == 0.0f && idStr::Icmp( projectile, "projectile_rocket" ) && !spawnArgs.GetBool( "reprisal_rocket_guidance" ) && !IsType( idBFGProjectile::Type ) ) return;

	const idVec3 up = -ragdoll.GetGravityNormal();
	idVec3 away = impactDirection - up * ( impactDirection * up );
	if ( away.Normalize() < 0.01f ) {
		const idVec3 offset = ragdoll.GetOrigin() - shooter->GetPhysics()->GetOrigin();
		away = offset - up * ( offset * up );
		if ( away.Normalize() < 0.01f ) return;
	}
	float bottom = idMath::INFINITY, top = -idMath::INFINITY;
	for ( int i = 0; i < ragdoll.GetNumBodies(); ++i ) {
		if ( !ragdoll.GetContents( i ) ) continue;
		const float height = ragdoll.GetOrigin( i ) * up;
		bottom = Min( bottom, height );
		top = Max( top, height );
	}
	if ( top <= bottom ) return;

	const bool shotgun = IsShotgunPellet( projectile );
	float closeBlast = 0.0f;
	if ( shotgun ) {
		const float distance = ( ragdoll.GetOrigin() - static_cast<const idPlayer *>( shooter )->GetEyePosition() ).LengthFast();
		closeBlast = idMath::ClampFloat( 0.0f, 1.0f, ( 208.0f - distance ) / ( 208.0f - 64.0f ) );
	}
	const float weight = idMath::ClampFloat( 0.45f, 1.2f, 180.0f / Max( 1.0f, ragdoll.GetMass() ) );
	// The lethal pellet tips the whole ragdoll once. Other pellets keep their local reaction.
	const bool doubleBarrel = !idStr::Icmp( projectile, "projectile_bullet_shotgun_double" );
	const float blastWeight = idMath::ClampFloat( 0.48f, 1.15f, weight );
	const float tipRate = Min( 4.5f + 1.2f * closeBlast, ( 185.0f + ( doubleBarrel ? 185.0f : 145.0f ) * closeBlast ) * weight / ( top - bottom ) );
	const float slide = shotgun ? ( doubleBarrel ? 54.0f + 251.0f * closeBlast : 38.0f + 192.0f * closeBlast ) * blastWeight : 0.0f;
	const float lift = ( doubleBarrel ? 60.0f : 40.0f ) * closeBlast * blastWeight;
	const idVec3 turnAxis = up.Cross( away );
	// Tip around the feet in the direction of impact. Keep sideways movement,
	// vertical velocity and any stronger momentum from the shot or explosion.
	for ( int i = 0; i < ragdoll.GetNumBodies(); ++i ) {
		if ( !ragdoll.GetContents( i ) ) continue;
		const float speed = slide + tipRate * ( ragdoll.GetOrigin( i ) * up - bottom );
		const idVec3 velocity = ragdoll.GetLinearVelocity( i );
		ragdoll.SetLinearVelocity( velocity + away * Max( 0.0f, speed - velocity * away ) +
			up * ( lift > 0.0f ? Max( 0.0f, lift - velocity * up ) : 0.0f ), i );
		const idVec3 spin = ragdoll.GetAngularVelocity( i );
		ragdoll.SetAngularVelocity( spin + turnAxis * Max( 0.0f, tipRate - spin * turnAxis ), i );
	}
}

// A separate head shares its actor's hit record. A bound actor (notably the
// Guardian's damageable core) has its own health and its own spawn ID.
static idEntity *PiercingBody( idEntity *ent ) {
	return ent && ent->IsType( idAFAttachment::Type ) ? static_cast<idAFAttachment *>(ent)->GetBody() : ent;
}

// A penetrating shot can overlap several clips or joints belonging to the same victim.
void idProjectile::FilterPenetratedModels( idClipModel **models, int count ) const {
	const bool throughActors = spawnArgs.GetBool( "reprisal_pierces_actors" );
	if ( !throughActors && !passedGlass.Num() ) return;
	for ( int i = 0; i < count; ++i ) {
		idEntity *ent = models[i] ? models[i]->GetEntity() : NULL;
		if ( !ent ) continue;
		if ( throughActors ) {
			idEntity *body = PiercingBody( ent );
			// Non-actor props bound to a pierced monster should pass with it.
			if ( body && !body->IsType( idAI::Type ) && body->GetBindMaster() && body->GetBindMaster()->IsType( idAI::Type ) )
				body = body->GetBindMaster();
			const bool deadAI = body && body->IsType( idAI::Type ) && body->health <= 0;
			const bool contactingCorpse = deadAI && IsShotgunPellet( GetEntityDefName() ) && idAFEntity_Base::ImpactRagdoll( body );
			if ( corpseGore::IsLooseFlesh( ent ) || (deadAI && !contactingCorpse) ||
			     (body && piercedActors.FindIndex( gameLocal.GetSpawnId( body ) ) >= 0) ) {
				models[i] = NULL;
				continue;
			}
		}
		if ( passedGlass.FindIndex( gameLocal.GetSpawnId( ent ) ) >= 0 ) models[i] = NULL;
	}
}

bool idProjectile::PassActor( const trace_t &hit ) {
	if ( state != LAUNCHED || !spawnArgs.GetBool( "reprisal_pierces_actors" ) ) return false;
	idEntity *ent = gameLocal.entities[hit.c.entityNum];
	idEntity *body = PiercingBody( ent );
	if ( !body || !owner.GetEntity() || !owner.GetEntity()->IsType( idPlayer::Type ) ) return false;
	const bool corpsePellet = IsShotgunPellet( GetEntityDefName() ) && idAFEntity_Base::ImpactRagdoll( body );
	if ( !corpsePellet ) {
		if ( !body->IsType( idAI::Type ) || body->health <= 0 || !ent->fl.takedamage ) return false;
		idAI *ai = static_cast<idAI *>( body );
		if ( ai->team == static_cast<idPlayer *>(owner.GetEntity())->team && ai->GetEnemy() != owner.GetEntity() ) return false;
	}
	if ( hit.c.material && ( hit.c.material->GetSurfaceFlags() & SURF_NOIMPACT ) ) return false;
	const int id = gameLocal.GetSpawnId( body );
	// A successful pass must add a new exclusion before the physics retrace.
	// If a custom clip still reports a spent hit, stop without applying damage twice.
	if ( piercedActors.FindIndex( id ) >= 0 ) {
		Fizzle();
		return false;
	}
	if ( Impact( hit, physicsObj.GetLinearVelocity(), true ) ) return false;
	spawnArgs.SetInt( va( "reprisal_gauss_hit_%d", piercedActors.Num() ), id );
	piercedActors.Append( id );
	return true;
}

// Trace parallel to the bolt through the animated target. The lane can move
// sideways only as far as the edge of the discharge.
static bool TraceGaussLane( modelTrace_t &hit, int modelHandle, const idVec3 &aim, const idVec3 &start,
                           const idVec3 &end, const idVec3 &forward, float radius ) {
	idVec3 offset = aim - start;
	offset -= forward * (offset * forward);
	offset.Truncate( radius );
	return gameRenderWorld->ModelTrace( hit, modelHandle, start + offset, end + offset, 0.0f );
}

void idProjectile::SweepGaussField( const idVec3 &start, const idVec3 &end ) {
	if ( state != LAUNCHED || !owner.GetEntity() || !owner.GetEntity()->IsType( idPlayer::Type ) ) return;
	idVec3 forward = end - start;
	const float length = forward.Normalize();
	if ( length < CM_CLIP_EPSILON ) return;
	const float first = start * forward;
	const idPlayer *player = static_cast<const idPlayer *>( owner.GetEntity() );
	const idVec3 legStart = spawnArgs.GetVector( "reprisal_gauss_start" );
	idBounds bounds( start );
	bounds.AddPoint( end );
	bounds.ExpandSelf( gaussFieldRadius );
	idEntity *nearby[MAX_GENTITIES];
	const int count = gameLocal.clip.EntitiesTouchingBounds( bounds, CONTENTS_BODY | CONTENTS_RENDERMODEL, nearby, MAX_GENTITIES );
	for ( int i = 0; i < count; ++i ) {
		if ( !nearby[i]->IsType( idAI::Type ) ) continue;
		idAI *ai = static_cast<idAI *>( nearby[i] );
		const int modelHandle = ai->GetModelDefHandle();
		if ( ai->health <= 0 || !ai->fl.takedamage || ai->IsHidden() || modelHandle < 0 ||
		     ( ai->team == player->team && ai->GetEnemy() != player ) ||
		     piercedActors.FindIndex( gameLocal.GetSpawnId( ai ) ) >= 0 ) continue;

		const idBounds &actorBounds = ai->GetPhysics()->GetAbsBounds();
		float nearEnd, farEnd;
		actorBounds.AxisProjection( forward, nearEnd, farEnd );
		if ( farEnd < first || nearEnd > first + length ) continue;
		idVec3 head, chest;
		ai->GetAIAimTargets( ai->GetPhysics()->GetOrigin(), head, chest );
		const idVec3 aims[] = { chest, actorBounds.GetCenter(), head };
		for ( int j = 0; j < 3; ++j ) {
			modelTrace_t surface;
			if ( !TraceGaussLane( surface, modelHandle, aims[j], start, end, forward, gaussFieldRadius ) ) continue;
			// A clear centerline alone cannot reach through a partition or a closed door.
			trace_t cover;
			const idVec3 axisPoint = start + forward * ((surface.point - start) * forward);
			gameLocal.clip.TracePoint( cover, axisPoint, surface.point, MASK_SOLID, this );
			if ( cover.fraction < 1.0f && cover.c.entityNum != ai->entityNumber ) continue;
			gameLocal.clip.TracePoint( cover, legStart, surface.point, MASK_SOLID, this );
			if ( cover.fraction < 1.0f && cover.c.entityNum != ai->entityNumber ) continue;

			trace_t hit = {};
			hit.fraction = surface.fraction;
			hit.endAxis = physicsObj.GetAxis();
			hit.endpos = hit.c.point = surface.point;
			hit.c.type = CONTACT_TRMVERTEX;
			hit.c.normal = surface.normal;
			hit.c.dist = surface.normal * surface.point;
			hit.c.material = surface.material;
			hit.c.contents = surface.material->GetContentFlags();
			hit.c.entityNum = ai->entityNumber;
			hit.c.id = JOINT_HANDLE_TO_CLIPMODEL_ID( surface.jointNumber );
			if ( PassActor( hit ) ) break;
		}
	}
}

bool idProjectile::PassGlass( const trace_t &hit ) {
	idEntity *ent = gameLocal.entities[hit.c.entityNum];
	if ( !ent || !ent->IsType( idBrittleFracture::Type ) || !CoopScenery::Gore() || state != LAUNCHED ) return false;
	idBrittleFracture *pane = static_cast<idBrittleFracture *>( ent );
	if ( !pane->IsBreakableGlass() ) return false;
	const char *kind = GetEntityDefName();
	idEntity *shooter = owner.GetEntity();
	const bool grenade = IsPlayerGrenade( shooter, kind );
	if ( !grenade && idStr::Icmpn( kind, "projectile_bullet_", sizeof( "projectile_bullet_" ) - 1 ) &&
	     idStr::Icmp( kind, "projectile_chaingunbullet" ) && idStr::Icmp( kind, "projectile_sentry_bullet" ) ) return false;
	const int paneId = gameLocal.GetSpawnId( pane );
	if ( passedGlass.FindIndex( paneId ) >= 0 ) return false;
	const idVec3 velocity = physicsObj.GetLinearVelocity();
	// PassGlass runs before bounce, contact detonation and suction. Retrying
	// this same motion step preserves the fuse and hits obstacles beyond the pane.
	if ( grenade && !pane->BreakForGrenade( *this, *shooter, hit, velocity * physicsObj.GetMass() ) ) return false;
	spawnArgs.SetInt( va( "reprisal_glass_pass_%d", passedGlass.Num() ), paneId );
	passedGlass.Append( paneId );
	if ( grenade ) {
		if ( g_debugWeapon.GetBool() ) gameLocal.Printf( "Grenade through %s at %s suction=%d\n",
			pane->GetName(), hit.c.point.ToString(1), spawnArgs.GetBool("reprisal_suction") );
		return true;
	}

	idVec3 dir = velocity;
	dir.Normalize();
	if ( roundFX && gameLocal.world ) gameLocal.world->RoundImpact(roundFX,hit.c,dir,true);
	const char *damage = spawnArgs.GetString( "def_damage" );
	if ( pane->fl.takedamage && *damage ) {
		float scale = damagePower ? damagePower : 1.0f;
		if ( shooter && shooter->IsType( idPlayer::Type ) ) scale *= static_cast<idPlayer *>( shooter )->PowerUpModifier( PROJECTILE_DAMAGE );
		pane->Damage( this, shooter, dir, damage, scale, INVALID_JOINT );
	}
	if ( spawnArgs.GetBool( "impact_damage_effect", "1" ) ) {
		pane->AddDamageEffect( hit, velocity, damage );
		AddDefaultDamageEffect( hit, velocity );
	}
	pane->ApplyImpulse( this, hit.c.id, hit.c.point, velocity * physicsObj.GetMass() );
	return true;
}

/*
=================
idProjectile::Collide
=================
*/
bool idProjectile::Collide( const trace_t &collision, const idVec3 &velocity ) {
	return Impact( collision, velocity, false );
}

static void SuctionFrame( idEntity *host, int joint, idVec3 &origin, idMat3 &axis ) {
	if ( joint >= 0 && host->IsType( idAnimatedEntity::Type ) ) {
		idAnimatedEntity *animated = static_cast<idAnimatedEntity *>( host );
		if ( joint < animated->GetAnimator()->NumJoints() &&
		     animated->GetJointWorldTransform( static_cast<jointHandle_t>(joint), gameLocal.time, origin, axis ) ) return;
	}
	origin = host->GetPhysics()->GetOrigin();
	axis = host->GetPhysics()->GetAxis();
}

void idProjectile::StickToSurface( idEntity *host, const trace_t &hit, idVec3 direction ) {
	const idVec3 rest = hit.endpos + .2f*hit.c.normal;
	physicsObj.SetLinearVelocity( vec3_origin );
	physicsObj.SetAngularVelocity( vec3_origin );
	physicsObj.SetOrigin( rest );
	physicsObj.SetAxis( hit.endAxis );
	physicsObj.SetContents( 0 );
	physicsObj.SetClipMask( 0 );
	physicsObj.SetGravity( vec3_origin );
	physicsObj.PutToRest();
	suctionStuck = true;
	spawnArgs.SetBool( "reprisal_suction_stuck", true );
	if ( host != gameLocal.world ) {
		int joint = hit.c.id < 0 ? CLIPMODEL_ID_TO_JOINT_HANDLE(hit.c.id) : INVALID_JOINT;
		if ( joint < 0 && host->IsType( idAnimatedEntity::Type ) && host->GetModelDefHandle() >= 0 ) {
			modelTrace_t sample;
			direction.Normalize();
			if ( gameRenderWorld->ModelTrace( sample, host->GetModelDefHandle(), hit.c.point-direction*8,
			     hit.c.point+direction*20, 0 ) ) joint = sample.jointNumber;
		}
		idVec3 origin; idMat3 axis;
		SuctionFrame( host, joint, origin, axis );
		spawnArgs.SetInt( "reprisal_suction_host", gameLocal.GetSpawnId(host) );
		spawnArgs.SetInt( "reprisal_suction_joint", joint );
		spawnArgs.SetVector( "reprisal_suction_point", (rest-origin)*axis.Transpose() );
		spawnArgs.SetMatrix( "reprisal_suction_axis", hit.endAxis*axis.Transpose() );
		BecomeActive( TH_THINK );
	}
	UpdateVisuals();
	StartSound( "snd_bounce", SND_CHANNEL_BODY2, 0, false, NULL );
}

void idProjectile::FollowSuctionSurface() {
	if ( state != LAUNCHED ) return;
	const int id = spawnArgs.GetInt( "reprisal_suction_host" );
	if ( !id ) return;
	idEntityPtr<idEntity> host;
	host.SetSpawnId( id );
	idEntity *target = host.GetEntity();
	if ( !target || target->IsHidden() ) {
		spawnArgs.Delete( "reprisal_suction_host" );
		return;
	}
	idVec3 origin; idMat3 axis;
	SuctionFrame( target, spawnArgs.GetInt("reprisal_suction_joint"), origin, axis );
	const idVec3 next = origin + spawnArgs.GetVector("reprisal_suction_point")*axis;
	const idMat3 turned = spawnArgs.GetMatrix("reprisal_suction_axis")*axis;
	if ( next == physicsObj.GetOrigin() && turned == physicsObj.GetAxis() ) return;
	physicsObj.SetOrigin( next );
	physicsObj.SetAxis( turned );
	UpdateVisuals();
}

bool idProjectile::Impact( const trace_t &collision, const idVec3 &velocity, bool piercing ) {
	idEntity	*ent;
	idEntity	*ignore;
	const char	*damageDefName;
	idVec3		dir;
	float		push;
	float		damageScale;

	if ( state == EXPLODED || state == FIZZLED ) {
		return true;
	}

	// predict the explosion
	if ( gameLocal.isClient ) {
		if ( ClientPredictionCollide( this, spawnArgs, collision, velocity, !spawnArgs.GetBool( "net_instanthit" ) ) ) {
			AddDefaultDamageEffect( collision, collision.c.normal ); //added for coop
			ent = gameLocal.entities[ collision.c.entityNum ];
			ignore = NULL;
			if (gameLocal.mpGame.IsGametypeCoopBased() && g_clientsideDamage.GetBool() && clientsideNode.InList() && ent &&
				((owner.GetEntity() && owner.GetEntity()->entityNumber == gameLocal.localClientNum && ent->IsType(idAI::Type))
				|| (ent->entityNumber == gameLocal.localClientNum ))
			) {
				if ( !projectileFlags.detonate_on_actor ) {
					Explode( collision, NULL );
					return true;
				}

				damageDefName = spawnArgs.GetString( "def_damage" );

				// if the hit entity takes damage
				if ( ent->fl.takedamage ) {
					if ( damagePower ) {
						damageScale = damagePower;
					} else {
						damageScale = 1.0f;
					}

					if ( damageDefName[0] != '\0' ) {
						ent->Damage( this, owner.GetEntity(), dir, damageDefName, damageScale, CLIPMODEL_ID_TO_JOINT_HANDLE( collision.c.id ), true );
						ignore = ent;
					}
				}
			}
			Explode( collision, ignore );
			return true;
		}

		// remove projectile when a 'noimpact' surface is hit
		if ( collision.c.material && ( collision.c.material->GetSurfaceFlags() & SURF_NOIMPACT ) ) {
			//no-impact surface or failed collision
			if (this->clientsideNode.InList()) {
				CS_PostEventMS( &EV_Remove, 0 );
			}
		}

		return false;
	}

	ent = gameLocal.entities[ collision.c.entityNum ];
	const bool fleshChip = ent && ent->IsType( idDebris::Type ) && ent->spawnArgs.GetBool( "reprisal_flesh_fragment" );
	if ( gameLocal.world && !fleshChip && collision.c.entityNum==ENTITYNUM_WORLD ) gameLocal.world->HitMirror(collision.c,false);
	// Some original gib surfaces use a visual-only noimpact shader. The triangle
	// here is the chip's own verified contact, so it still receives its impulse.
	if ( !fleshChip && collision.c.material && ( collision.c.material->GetSurfaceFlags() & SURF_NOIMPACT ) ) {
		PostEventMS( &EV_Remove, 0 );
		common->DPrintf( "Projectile collision no impact\n" );
		return true;
	}

	idEntity *body = ent->IsType( idAFAttachment::Type ) ? static_cast<idAFAttachment *>( ent )->GetBody() : ent;
	if ( body && body->IsType(idPlayer::Type) && spawnArgs.GetBool("reprisal_ally_round") ) {
		PostEventMS(&EV_Remove,0); return true;
	}
	if ( body && body == owner.GetEntity() ) {
		assert( 0 );
		return true;
	}


	// A short impact is an inert bounce. Re-check the current owner position
	// at each collision so a round returning off cover cannot arm at our feet.
	if ( CoopScenery::Gore() && !idStr::Icmp(GetEntityDefName(),"projectile_reprisal_rifle_grenade") ) {
		const float safe=spawnArgs.GetFloat("rp_safe_radius","200");
		const idEntity *shooter=owner.GetEntity();
		const bool armed=(collision.c.point-spawnArgs.GetVector("rp_breech")).LengthSqr()>=Square(safe) &&
			(!shooter || (collision.c.point-shooter->GetPhysics()->GetAbsBounds().GetCenter()).LengthSqr()>=Square(safe));
		if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Rifle grenade contact armed=%d distance=%.0f at=%s time=%d\n",int(armed),(collision.c.point-spawnArgs.GetVector("rp_breech")).Length(),collision.c.point.ToString(1),gameLocal.time);
		if ( !armed ) return false;
	}
	// A disarmed round has already bounced above. Intercept only frontal
    // mouth hits, before the optional adhesive fuse can attach to the face.
    if ( body && body->IsType(idAI::Type) && owner.GetEntity() && owner.GetEntity()->IsType(idPlayer::Type) &&
         (!idStr::Icmp(GetEntityDefName(),"projectile_grenade") || !idStr::Icmp(GetEntityDefName(),"projectile_reprisal_rifle_grenade")) &&
         static_cast<idAI*>(body)->CatchRound(*static_cast<idPlayer*>(owner.GetEntity()),collision.c.point,velocity) ) {
        Explode(collision,body);
        return true;
    }
    if ( spawnArgs.GetBool( "reprisal_suction" ) && state == LAUNCHED ) {
		if ( suctionStuck ) return true;
		if ( ent->IsType( idProjectile::Type ) ) return false;
		StickToSurface( ent, collision, velocity );
		return true;
	}

	// just get rid of the projectile when it hits a player in noclip
	if ( ent->IsType( idPlayer::Type ) && static_cast<idPlayer *>( ent )->noclip ) {
		PostEventMS( &EV_Remove, 0 );
		return true;
	}

	// direction of projectile
	dir = velocity;
	dir.Normalize();

	const bool playerOwned = owner.GetEntity() && owner.GetEntity()->IsType( idPlayer::Type );
	// A burst hitting the same piece of cover can force a relocation.
	// Keep just the last cluster on its owner. No AI scan per pellet,
	// no dependency on whether the cosmetic effects are enabled.
	if ( playerOwned && !gameLocal.isMultiplayer && (ent==gameLocal.world || ent->IsType(idStaticEntity::Type) ||
	     ent->IsType(idMoveable::Type) || ent->IsType(idBrittleFracture::Type)) &&
	     (idMath::Fabs(collision.c.normal.z)<.55f || ent->IsType(idBrittleFracture::Type)) ) {
		idDict &memory=owner.GetEntity()->spawnArgs;
		const int now=gameLocal.time, last=memory.GetInt("rp_cover_mark_ms","-1000");
		if ( now-last>52 ) {
			const bool repeat=now-last<675 && (collision.c.point-memory.GetVector("rp_cover_mark")).LengthSqr()<Square(42.f);
			memory.SetInt("rp_cover_mark_ms",now);
			memory.SetVector("rp_cover_mark",collision.c.point);
			memory.SetInt("rp_cover_pressure",(ent->IsType(idBrittleFracture::Type) || ent->health>0) ? 3 :
			              repeat?Min(5,memory.GetInt("rp_cover_pressure")+1):1);
		}
	}
	if ( ent->IsType(idStaticEntity::Type) && ent->spawnArgs.FindKey("reprisal_panel_hp") &&
	     (playerOwned || (owner.GetEntity() && owner.GetEntity()->IsType(idAI::Type))) ) {
		const idDict *hitDef=gameLocal.FindEntityDefDict(spawnArgs.GetString("def_damage"),false);
		const int damage=hitDef?hitDef->GetInt("damage","10"):10;
		if ( damage>0 ) static_cast<idStaticEntity*>(ent)->StrikeBarricade(damage,playerOwned);
	}
	if ( roundFX && gameLocal.world ) {
		if ( roundFX&idWorldspawn::ROUND_HOSTILE )
			gameLocal.world->RoundSegment(roundFX,roundStart,collision.c.point,ent==gameLocal.GetLocalPlayer());
		roundStart=collision.c.point;
		if ( ent==gameLocal.world || ent->IsType(idStaticEntity::Type) || ent->IsType(idMoveable::Type) ||
		     ent->IsType(idMover::Type) || ent->IsType(idBrittleFracture::Type) )
			gameLocal.world->RoundImpact(roundFX,collision.c,dir,ent->IsType(idBrittleFracture::Type));
	}
	if ( playerOwned && !fleshChip && gameLocal.world && !gameLocal.isClient && ent && !ent->IsType(idActor::Type) )
		Station::Hit(*ent,collision.c,dir);
	if ( (playerOwned || (roundFX&idWorldspawn::ROUND_HOSTILE)) && gameLocal.world && (ent == gameLocal.world || ent->IsType(idStaticEntity::Type)) )
		gameLocal.world->HitUtility(collision.c);
	if ( playerOwned && CoopScenery::Gore() && ( ent->IsType( idProjectile::Type ) || ent->IsType( idAI::Type ) ) ) {
		trace_t orbHit = collision;
		idProjectile *orb = ent->IsType( idProjectile::Type ) ? static_cast<idProjectile *>( ent ) :
			static_cast<idAI *>( ent )->HeldFireballOnShot( this, collision.endpos, dir, orbHit );
		if ( orb && orb->GetBindMaster() ) {
			const idDict *hitDamage = gameLocal.FindEntityDefDict( spawnArgs.GetString( "def_damage" ), false );
			idEntity *holder = orb->GetBindMaster();
			if ( hitDamage && hitDamage->GetInt( "damage" ) > 0 && orb->BurstHeldFireball( owner.GetEntity(), dir ) ) {
				SetOrigin( orbHit.endpos );
				SetAxis( collision.endAxis );
				GetPhysics()->UnlinkClip();
				// A rocket that triggers the orb still explodes around it. The holder already took the grip hit.
				Explode( orbHit, holder );
				return true;
			}
		}
	}

	damageDefName = spawnArgs.GetString( "def_damage" );
	damageScale = damagePower ? damagePower : 1.0f;
	if ( playerOwned ) {
		damageScale *= static_cast<idPlayer *>( owner.GetEntity() )->PowerUpModifier( PROJECTILE_DAMAGE );
		damageScale *= ParryDamageScale( body );
	}
	bool playerDamageApplied = false;
	if ( projectileFlags.detonate_on_actor && *damageDefName && ent->fl.takedamage &&
	     body && body->IsType( idPlayer::Type ) && static_cast<idPlayer *>( body )->GuardingWithShield() ) {
		idPlayer &defender = *static_cast<idPlayer *>( body );
		const int joint = ent == body ? CLIPMODEL_ID_TO_JOINT_HANDLE( collision.c.id ) :
			static_cast<idAFAttachment *>( ent )->GetDamageJoint();
		const idPlayer::shieldHit_t block = defender.DamageWithOrigin( this, owner.GetEntity(), dir, damageDefName,
			damageScale, joint, NULL, &collision.c.point, CanBeParried() );
		playerDamageApplied = true;
		if ( block == idPlayer::SHIELD_REFLECT ) {
			ReflectProjectile( defender, collision.endpos );
			return false;
		}
		if ( block == idPlayer::SHIELD_ABSORB ) {
			SetOrigin( collision.endpos );
			SetAxis( collision.endAxis );
			GetPhysics()->UnlinkClip();
			Explode( collision, body );
			return true;
		}
	}

	// projectiles can apply an additional impulse next to the rigid body physics impulse
	const bool noImpulse = SuppressesImpactImpulse( ent );
	idAFEntity_Base *fallen = playerOwned && (!gameLocal.isMultiplayer || (gameLocal.gameType==GAME_COOP && gameLocal.isServer &&
		body && body->IsType(idAI::Type))) ? idAFEntity_Base::ImpactRagdoll( ent ) : NULL;
	const float corpseSpeed = fallen ? CorpseShotSpeed( GetEntityDefName() ) : 0.0f;
	if ( noImpulse && damageScale > 0.0f && corpseGore::IsLooseFlesh( ent ) && !ent->IsHidden() &&
	     CorpseShotSpeed( GetEntityDefName() ) > 0.0f && !corpseGore::IsPlasmaDamage( damageDefName ) ) {
		// Do not propel the lower half with the remaining pellets of its own volley.
		const int volley=PelletVolley();
		if ( volley<0 || ent->spawnArgs.GetInt("reprisal_waist_volley","-1")!=volley )
			PushShotLimb( *ent, *static_cast<const idPlayer *>( owner.GetEntity() ), collision, dir, GetEntityDefName() );
	}
	if ( corpseSpeed > 0.0f ) {
		// A downward shot can slide a body along the floor. Its local hit still
		// follows the full projectile direction, including the downward force.
		const idVec3 gravity = fallen->GetAFPhysics()->GetGravityNormal();
		const idVec3 alongFloor = dir - gravity * ( dir * gravity );
		const bool pellet = IsShotgunPellet( GetEntityDefName() );
		if ( pellet ) RollShotgunCorpse( *fallen, *static_cast<const idPlayer *>( owner.GetEntity() ),
			collision.c.point, !idStr::Icmp( GetEntityDefName(), "projectile_bullet_shotgun_double" ) );
		// Once the blast has lifted a flank, subsequent pellets should not pin
		// the same joint back into the floor when the player aims downward.
		const bool rolling = pellet && gameLocal.time - fallen->spawnArgs.GetInt( "reprisal_last_shotgun_roll", "-1000" ) < 120;
		const idVec3 localDir = rolling ? dir - gravity * Max( 0.0f, dir * gravity ) : dir;
		fallen->PushRagdollAt( collision, localDir, pellet ? 36.0f : corpseSpeed, pellet ? 125.0f : 92.0f,
		                       alongFloor * (pellet ? 64.0f : 1.25f * corpseSpeed) );
	}
	if ( !noImpulse && spawnArgs.GetFloat( "push", "0", push ) && push > 0.0f ) {
		ent->ApplyImpulse( this, collision.c.id, collision.c.point, push * dir );
	}

	// MP: projectiles open doors
	if ( !gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isMultiplayer && ent->IsType( idDoor::Type ) && !static_cast< idDoor * >(ent)->IsOpen() && !ent->spawnArgs.GetBool( "no_touch" ) ) {
		ent->ProcessEvent( &EV_Activate , this );
	}

	if ( body && body->IsType( idActor::Type ) ) {
		if ( !projectileFlags.detonate_on_actor ) {
			if ( !playerOwned || !spawnArgs.GetBool( "reprisal_grenade_enemy_contact" ) ||
			     !body->IsType( idAI::Type ) || body->health <= 0 || body->IsHidden() ) return false;
			const idAI *ai = static_cast<const idAI *>( body );
			const idPlayer *thrower = static_cast<const idPlayer *>( owner.GetEntity() );
			if ( ai->team == thrower->team && ai->GetEnemy() != thrower ) return false;
		}
	} else {
		if ( plasmaBouncesLeft > 0 && !ent->IsType( idProjectile::Type ) &&
		     !corpseGore::IsLooseFlesh( ent ) && !ent->spawnArgs.GetBool( "bleed" ) && !ent->spawnArgs.GetBool( "remakeCorpse" ) &&
		     !( ent->GetBindMaster() && ent->GetBindMaster()->IsType( idActor::Type ) ) &&
		     !( collision.c.material && collision.c.material->GetSurfaceType() == SURFTYPE_FLESH ) &&
		     ( ent == gameLocal.world || ( collision.c.contents & ( CONTENTS_SOLID | CONTENTS_MOVEABLECLIP | CONTENTS_RENDERMODEL ) ) ) ) {
			const idVec3 &normal = collision.c.normal;
			const float approach = velocity * normal;
			if ( approach < 0.0f ) {
				--plasmaBouncesLeft;
				spawnArgs.SetInt( "reprisal_plasma_bounce", plasmaBouncesLeft );
				const idVec3 reflected = velocity - normal * ( 2.0f * approach );
				// Use a unit direction for the model. Keep the original bolt, owner and fuse.
				idVec3 forward = reflected;
				forward.Normalize();
				const idMat3 flight = forward.ToMat3();
				physicsObj.SetOrigin( collision.endpos + normal * CM_CLIP_EPSILON );
				physicsObj.SetAxis( idMat3( -flight[2], flight[1], flight[0] ) );
				physicsObj.SetAngularVelocity( vec3_origin );
				physicsObj.SetLinearVelocity( reflected );
				if ( *damageDefName && ent->fl.takedamage ) ent->Damage( this, owner.GetEntity(), dir, damageDefName, damageScale, INVALID_JOINT );
				if ( spawnArgs.GetBool( "impact_damage_effect" ) ) AddDefaultDamageEffect( collision, velocity );
				UpdateVisuals();
				return false;
			}
		}
		if ( !projectileFlags.detonate_on_world ) {
			// This throw is meant to drop just beyond the lip. The rigid-body
			// solver already reflected the normal velocity. Bleed tangential
			// energy on a solid floor so the first bounce does not cross a room.
			if ( collision.c.normal.z>.71f && spawnArgs.GetBool("rp_flush_round") &&
			     !playerOwned && (ent==gameLocal.world || ent->IsType(idStaticEntity::Type)) ) {
				const idVec3 n=collision.c.normal;
				const idVec3 reflected=physicsObj.GetLinearVelocity();
				const float lift=reflected*n;
				idVec3 roll=(reflected-n*lift)*.16f;
				roll.Truncate(53.f);
				physicsObj.SetLinearVelocity(roll+n*idMath::ClampFloat(0,43,lift));
				physicsObj.SetAngularVelocity(physicsObj.GetAngularVelocity()*.20f);
			}
			if ( !StartSound( "snd_ricochet", SND_CHANNEL_ITEM, 0, true, NULL ) ) {
				float len = velocity.Length();
				if ( len > BOUNCE_SOUND_MIN_VELOCITY ) {
					SetSoundVolume( len > BOUNCE_SOUND_MAX_VELOCITY ? 1.0f : idMath::Sqrt( len - BOUNCE_SOUND_MIN_VELOCITY ) * ( 1.0f / idMath::Sqrt( BOUNCE_SOUND_MAX_VELOCITY - BOUNCE_SOUND_MIN_VELOCITY ) ) );
					StartSound( "snd_bounce", SND_CHANNEL_ANY, 0, true, NULL );
				}
			}
			return false;
		}
	}

	if ( !piercing ) {
		SetOrigin( collision.endpos );
		SetAxis( collision.endAxis );
		GetPhysics()->UnlinkClip();
	}


	ignore = NULL;

	if ( playerOwned && ent == body && ent->IsType(idAI::Type) && damageDefName[0] && damageScale > 0.0f )
		static_cast<idAI *>(ent)->HitResurrectionPalm( collision, dir );

	if ( !spawnArgs.GetBool( "reprisal_gauss" ) && playerOwned && ent == body && ent->IsType( idAI::Type ) &&
	     ( static_cast<idAI *>( ent )->HitLauncher( static_cast<idPlayer *>( owner.GetEntity() ), collision, dir, damageDefName, damageScale ) ||
	       static_cast<idAI *>(ent)->HitGuardPlate(collision,dir,damageDefName,damageScale) ) ) {
		static_cast<idPlayer *>( owner.GetEntity() )->AddProjectileHits( 1 );
		// The housing absorbs the direct hit. An explosive round still splashes the carrier.
		Explode( collision, NULL );
		return true;
	}

	// Capture the mark on the actual impact pose, before a lethal hit or a later
	// pellet transfers those triangles from the body to a separate piece.
	const bool impactEffect = spawnArgs.GetBool( "impact_damage_effect" );
	const bool bfg = IsType( idBFGProjectile::Type );
	const bool thermalImpact = CoopScenery::GoreRules() && ( bfg || corpseGore::IsThermalBreakDamage( damageDefName ) );
	const bool protectedJoint = !gameLocal.isMultiplayer && ent == body && body->IsType( idAI::Type ) && collision.c.id < 0 &&
		static_cast<idAI *>( body )->GetDamageForLocation( 1, CLIPMODEL_ID_TO_JOINT_HANDLE( collision.c.id ) ) == 0;
	bool metalHit = false;
	bool vestHit = false;
	trace_t woundHit = collision;
	const bool sealedCut = playerOwned && CoopScenery::GoreRules() && damageScale > 0.0f &&
		!idStr::Icmp( GetEntityDefName(), "projectile_plasmablast" ) && corpseGore::SealPlasmaCut( ent, collision );
	const bool gaussPass = playerOwned && piercing && spawnArgs.GetBool("reprisal_gauss");
	if ( !protectedJoint && *damageDefName && damageScale > 0.0f && CoopScenery::GoreRules() ) {
		// Hardware, armor plates and energy scorches stay single-player only.
		const bool coop = gameLocal.isMultiplayer;
		if ( gaussPass ) {
			corpseGore::GaussImpact( ent, collision, dir );
		}
		metalHit = !coop && pinkyLegs::Impact( *ent, collision, dir, damageDefName, damageScale );
		// Only the primary projectile contact throws blood. Keep the existing scorch
		// and let the piercing shot's per-actor filter handle its wide sweep.
		if ( playerOwned && thermalImpact && !metalHit && impactEffect ) {
			if ( !idStr::Icmp( GetEntityDefName(), "projectile_plasmablast" ) )
				corpseGore::ShotSpray( ent, woundHit, dir, corpseGore::BULLET_HIT, entityNumber );
			else if ( gaussPass || ( bfg && !idStr::Icmp( damageDefName, "damage_bfg" ) ) )
				corpseGore::ShotSpray( ent, woundHit, dir, corpseGore::BLAST_HIT, entityNumber );
		}
		if ( !gaussPass && !metalHit && thermalImpact ) {
			if ( playerOwned && !sealedCut ) {
				corpseGore::ScorchImpact( ent, collision.c.point - dir * 18.0f, collision.c.point,
					bfg ? WOUND_BFG : WOUND_PLASMA, bfg ? 22.0f : 10.0f, &collision.c.normal, collision.c.id );
			}
		} else if ( !gaussPass && !metalHit && !( coop && ( !playerOwned || bfg || corpseGore::IsThermalBreakDamage( damageDefName ) ) ) ) {
			corpseGore::shotBlood_t kind = corpseGore::BULLET_HIT;
			if ( !idStr::Icmp( GetEntityDefName(), "projectile_chaingunbullet" ) ) kind = corpseGore::CHAINGUN_HIT;
			else if ( IsShotgunPellet( GetEntityDefName() ) ) kind = corpseGore::PELLET_HIT;
			else if ( *spawnArgs.GetString( "def_splash_damage" ) ) kind = corpseGore::BLAST_HIT;
			vestHit = !coop && playerOwned && ent == body && CorpseShotSpeed(GetEntityDefName()) > 0.0f &&
				corpseGore::VestImpact( ent, collision.c.point, dir );
			if ( !vestHit ) corpseGore::ShotSpray( ent, woundHit, dir, kind, entityNumber );
		}
	}
	const bool bloodImpact = impactEffect && !metalHit && !vestHit && !gaussPass && !thermalImpact && !protectedJoint && !gameLocal.isMultiplayer && !idAI::UsesRetailDeath( body ) &&
		(ent->spawnArgs.GetBool("bleed") || fallen || corpseGore::AcceptsDamage(ent));
	if ( bloodImpact ) ent->AddDamageEffect( woundHit, velocity, damageDefName );

	// Corpse hits spend damage on the struck part, without calling a second death.
	const bool throwPiece = !noImpulse || ( corpseSpeed > 0.0f && idStr::Icmp( GetEntityDefName(), "projectile_plasmablast" ) );
	const bool torsoOpened = playerOwned && !thermalImpact && !metalHit && !protectedJoint &&
		corpseGore::OpenShotCorpseTorso( ent, collision, dir, damageDefName, damageScale, *this );
	// Hardware already spent this round on its local integrity. A living Pinky still takes its ordinary actor damage.
	const bool spentOnHardware = metalHit && (ent->health <= 0 || !ent->IsType(idAI::Type));
	if ( spentOnHardware ) corpseGore::DirectBlast( ent, collision.c.point, damageDefName );
	const bool coopRemains=gameLocal.isServer && gameLocal.gameType==GAME_COOP && playerOwned &&
		!metalHit && body && body->health<=0 && body->IsType(idAI::Type) && damageScale>0 &&
		(!idStr::Icmpn(damageDefName,"damage_bullet_",14) || !idStr::Icmpn(GetEntityDefName(),"projectile_bullet_shotgun",25));
	if(coopRemains){
		if(fallen && corpseSpeed<=0)fallen->PushRagdollAt(collision,dir,38.f,100.f,dir*22.f);
		if(idStr::Icmp(GetEntityDefName(),"projectile_bullet_pistol"))
			corpseGore::FatalContact(ent,collision.c.point,dir,collision.c.id,0,true,true,damageDefName);
	}
	const bool hitCorpse = coopRemains || torsoOpened || spentOnHardware || (!metalHit &&
		corpseGore::Hit( ent, collision.c.point, dir, damageDefName, damageScale, collision.c.id, throwPiece ));
	if ( !hitCorpse && ent->fl.takedamage ) {
		if ( playerOwned && body != owner.GetEntity() && ent->IsType( idActor::Type ) ) {
			static_cast<idPlayer *>( owner.GetEntity() )->AddProjectileHits( 1 );
		}

		if ( damageDefName[0] != '\0' ) {
			const jointHandle_t joint = CLIPMODEL_ID_TO_JOINT_HANDLE( collision.c.id );
			const bool unlocated = ent == body && joint < 0 && ent->health > 0;
			const int beforeHit = ent->health;
			const renderEntity_t &torso = *(body ? body : ent)->GetRenderEntity();
			const bool hadChestWound = torso.chestWound.radius > 0.0f;
			const bool hadBellyWound = torso.bellyWound.radius > 0.0f;
			idAI *livingAI = playerOwned && CoopScenery::GoreRules() && !( gameLocal.isMultiplayer && corpseGore::IsThermalBreakDamage( damageDefName ) ) && !protectedJoint && !thermalImpact &&
				body && body->IsType( idAI::Type ) && body->health > 0 && CorpseShotSpeed( GetEntityDefName() ) > 0.0f ?
				static_cast<idAI *>( body ) : NULL;
			const int limbPart = livingAI && !gameLocal.isMultiplayer && ent == body ? corpseGore::LivingLimbContact( *livingAI, woundHit, dir, damageDefName ) : 0;
			const bool optic = livingAI && spawnArgs.GetBool( "reprisal_optic_pellet" );
			const int headPart = livingAI ? corpseGore::HeadContact( livingAI, ent, collision, dir, optic ) : 0;
			const int beforeHead = headPart>0 ? livingAI->health : 0;
			const float contactScale = optic && headPart ? 1.25f * damageScale : damageScale;
			// The Tyson corridor walker is a different entity from the staged killer.
			const bool gapShot=playerOwned && !gameLocal.isMultiplayer && body && body->health>0 &&
				!idStr::Icmp(body->GetName(),"marscity2_hallway_zombie_2") &&
				idStr::FindText(gameLocal.GetMapName(),"mars_city2",false)>=0 && gameLocal.FindEntity("marscity2_hallway_marine_1");
			if ( !playerDamageApplied ) {
				directDamageContact = &collision;
				ent->Damage( this, owner.GetEntity(), dir, damageDefName, contactScale, joint );
				directDamageContact = NULL;
			}
			if(gapShot && body->health<=0 && dir.x<-.2f && owner.GetEntity()) {
				idEntity *door=gameLocal.FindEntity("func_door_252");
				const idVec3 eye=static_cast<idPlayer*>(owner.GetEntity())->GetEyePosition();
				const idVec3 hit=collision.c.point;
				if(door && door->IsType(idDoor::Type) && static_cast<idDoor*>(door)->IsOpen() &&
				   eye.x>-3184 && eye.x<-2930 && eye.y>-3240 && eye.y<-2880 && hit.x<-3184) {
					const idVec3 through=hit+dir*((-3184.f-hit.x)/dir.x);
					// The solid door and adjoining walls have already clipped this projectile.
					if(through.y>-3124 && through.y<-3004 && through.z>=184 && through.z<294 &&
						!gameLocal.world->spawnArgs.GetBool("rp_holmes_scene")) {
						gameLocal.world->spawnArgs.SetBool("rp_holmes_saved",true);
						if(g_debugDamage.GetBool()) gameLocal.Printf("Rescue gap confirmed at %s\n",through.ToString(1));
					}
				}
			}
			if ( headPart>0 && livingAI->health<beforeHead )
				corpseGore::CranialContact(*livingAI,headPart,collision.c.point,dir,beforeHead-livingAI->health);
			if ( limbPart && livingAI->health > 0 && livingAI->health < beforeHit ) {
				corpseGore::WoundLivingLimb( *livingAI, limbPart, beforeHit - livingAI->health, dir, damageDefName );
				corpseGore::CranialContact(*livingAI,limbPart,collision.c.point,dir,beforeHit-livingAI->health);
			}
			// A wound from an earlier shot must not absorb a later lethal head or limb hit.
			if ( livingAI && !headPart && !limbPart && ent==body && livingAI->health>0 &&
			     beforeHit>livingAI->health && !idStr::Icmpn(damageDefName,"damage_bullet_",14) &&
			     gameLocal.time>=body->spawnArgs.GetInt("reprisal_skin_check") && g_goreQuality.GetInteger()>=2 ) {
				body->spawnArgs.SetInt("reprisal_skin_check",gameLocal.time+98);
				corpseGore::CranialContact(*livingAI,0,collision.c.point,dir,beforeHit-livingAI->health);
			}
			const bool openedTorso = (!hadChestWound && torso.chestWound.radius > 0.0f) ||
			                         (!hadBellyWound && torso.bellyWound.radius > 0.0f);
			if ( headPart && livingAI->health <= 0 && !openedTorso && g_bloodEffects.GetBool() && !idAI::UsesRetailDeath( livingAI ) ) {
				corpseGore::LethalHeadshot( livingAI, headPart, collision, dir, damageDefName );
			}
			if ( playerOwned && ent == body && ent->IsType( idAI::Type ) && ent->health > 0 && ent->health < beforeHit ) {
				if ( !gameLocal.isMultiplayer && !protectedJoint && !metalHit && livingAI && livingAI==ent )
					livingAI->DemonImpact(collision,dir,beforeHit-ent->health);
				if ( !protectedJoint && !metalHit && !gameLocal.isMultiplayer )
					static_cast<idAI *>(ent)->RecordWound(dir,beforeHit-ent->health,joint,limbPart,collision.c.point);
				if ( !gameLocal.isMultiplayer && livingAI && ent==livingAI && livingAI->health>0 && beforeHit>ent->health &&
				     !idStr::Icmpn(GetEntityDefName(),"projectile_bullet_shotgun",25) &&
				     !livingAI->spawnArgs.GetBool("reprisal_impact_dummy") && !livingAI->spawnArgs.GetBool("boss") &&
				     (!idStr::Icmp(livingAI->spawnArgs.GetString("scriptobject"),"monster_zombie") ||
				      !idStr::Icmp(livingAI->spawnArgs.GetString("scriptobject"),"monster_demon_imp") ||
				      !idStr::Icmpn(livingAI->GetEntityDefName(),"monster_zsec_",13)) &&
				     !livingAI->AttackInterrupted() && gameLocal.time>=livingAI->spawnArgs.GetInt("reprisal_brace_next") ) {
					idVec3 push=dir; push.z=0;
					if ( push.Normalize()>.35f ) {
						livingAI->spawnArgs.SetInt("reprisal_recoil_at",gameLocal.time);
						livingAI->spawnArgs.SetInt("reprisal_brace_next",gameLocal.time+1180);
						livingAI->spawnArgs.SetBool("reprisal_recoil_moving",false);
						livingAI->spawnArgs.SetVector("reprisal_recoil_dir",push);
					}
				}
				static_cast<idAI *>( ent )->ReactToBullet( static_cast<idPlayer *>( owner.GetEntity() ), joint, collision.c.point, dir );
			}
			if ( unlocated && !thermalImpact && !openedTorso && (ent->health < 0 || (playerOwned && ent->health == 0)) )
				corpseGore::FatalContact( ent, collision.c.point, dir, collision.c.id, -ent->health, !noImpulse, playerOwned, damageDefName );
			ignore = body && body->IsType( idPlayer::Type ) ? body : ent;
		}
	}

	// if the projectile causes a damage effect
	if ( impactEffect && !bloodImpact && !metalHit && !vestHit && !gaussPass ) {
		// if the hit entity has a special damage effect
		if ( fleshChip ) {
			// This decoration absorbed the shot above the floor; keep its impact on the piece.
			StartSound( "snd_flesh", SND_CHANNEL_BODY, 0, true, NULL );
		} else if ( !thermalImpact && !protectedJoint && ent->spawnArgs.GetBool( "bleed" ) ) {
			ent->AddDamageEffect( collision, velocity, damageDefName );
		} else {
			AddDefaultDamageEffect( collision, velocity );
		}
	}

	if ( piercing ) return false;
	Explode( collision, ignore );

	return true;
}

/*
=================
idProjectile::DefaultDamageEffect
=================
*/
void idProjectile::DefaultDamageEffect( idEntity *soundEnt, const idDict &projectileDef, const trace_t &collision, const idVec3 &velocity ) {
	const char *decal, *sound, *typeName;
	surfTypes_t materialType;

	if ( collision.c.material != NULL ) {
		materialType = collision.c.material->GetSurfaceType();
	} else {
		materialType = SURFTYPE_METAL;
	}

	// get material type name
	typeName = gameLocal.sufaceTypeNames[ materialType ];

	// play impact sound
	sound = projectileDef.GetString( va( "snd_%s", typeName ) );
	if ( *sound == '\0' ) {
		sound = projectileDef.GetString( "snd_metal" );
	}
	if ( *sound == '\0' ) {
		sound = projectileDef.GetString( "snd_impact" );
	}
	if ( *sound != '\0' ) {
		soundEnt->StartSoundShader( declManager->FindSound( sound ), SND_CHANNEL_BODY, 0, false, NULL );
	}

	// A ripple replaces the persistent hole on liquid surfaces.
	if ( materialType==SURFTYPE_LIQUID && soundEnt && soundEnt->IsType(idProjectile::Type) &&
	     static_cast<idProjectile*>(soundEnt)->roundFX ) return;
	// project decal
	decal = projectileDef.GetString( va( "mtr_detonate_%s", typeName ) );
	if ( *decal == '\0' ) {
		decal = projectileDef.GetString( "mtr_detonate" );
	}
	if ( *decal != '\0' ) {
		const float size = projectileDef.GetFloat( "decal_size", "6.0" );
		if ( !gameLocal.world || !gameLocal.world->AddBulletHole( collision.c, size, decal ) ) {
			gameLocal.ProjectDecal( collision.c.point, -collision.c.normal, 8.0f, true, size, decal );
		}
	}
}

/*
=================
idProjectile::AddDefaultDamageEffect
=================
*/
void idProjectile::AddDefaultDamageEffect( const trace_t &collision, const idVec3 &velocity ) {

	DefaultDamageEffect( this, spawnArgs, collision, velocity );

	if ( gameLocal.isServer && ((fl.networkSync && !gameLocal.mpGame.IsGametypeCoopBased()) || (fl.coopNetworkSync && gameLocal.mpGame.IsGametypeCoopBased())) ) {
		idBitMsg	msg;
		byte		msgBuf[MAX_EVENT_PARAM_SIZE];
		int			excludeClient;
		idVec3		collisionDirVec = vec3_zero; //added for coop to avoid crash

		if ( (collision.c.normal.LengthSqr() - 1.0f) < 0.01f) //Avoid crash in coop
		{
			collisionDirVec = collision.c.normal;
		}

		if ( spawnArgs.GetBool( "net_instanthit" ) ) {
			excludeClient = owner.GetEntityNum();
		} else {
			excludeClient = -1;
		}

		msg.Init( msgBuf, sizeof( msgBuf ) );
		msg.BeginWriting();
		msg.WriteFloat( collision.c.point[0] );
		msg.WriteFloat( collision.c.point[1] );
		msg.WriteFloat( collision.c.point[2] );
		//msg.WriteDir( collision.c.normal, 24 );
		msg.WriteDir( collisionDirVec, 24 ); //Avoid crash in coop
		msg.WriteInt( ( collision.c.material != NULL ) ? gameLocal.ServerRemapDecl( -1, DECL_MATERIAL, collision.c.material->Index() ) : -1 );
		msg.WriteFloat( velocity[0], 5, 10 );
		msg.WriteFloat( velocity[1], 5, 10 );
		msg.WriteFloat( velocity[2], 5, 10 );
		ServerSendEvent( EVENT_DAMAGE_EFFECT, &msg, false, excludeClient );
	}
}

/*
================
idProjectile::Killed
================
*/
void idProjectile::Killed( idEntity *inflictor, idEntity *attacker, int damage, const idVec3 &dir, int location ) {
	if ( spawnArgs.GetBool( "detonate_on_death" ) ) {
		trace_t collision;

		memset( &collision, 0, sizeof( collision ) );
		collision.endAxis = GetPhysics()->GetAxis();
		collision.endpos = GetPhysics()->GetOrigin();
		collision.c.point = GetPhysics()->GetOrigin();
		collision.c.normal.Set( 0, 0, 1 );
		Explode( collision, NULL );
		physicsObj.ClearContacts();
		physicsObj.PutToRest();
	} else {
		Fizzle();
	}
}

/*
================
idProjectile::Fizzle
================
*/
void idProjectile::Fizzle( void ) {

	if ( state == EXPLODED || state == FIZZLED ) {
		return;
	}

	StopSound( SND_CHANNEL_BODY, false );
	StartSound( "snd_fizzle", SND_CHANNEL_BODY, 0, false, NULL );

	// fizzle FX
	const char *psystem = spawnArgs.GetString( "smoke_fuse" );
	if ( psystem && *psystem ) {
//FIXME:SMOKE		gameLocal.particles->SpawnParticles( GetPhysics()->GetOrigin(), vec3_origin, psystem );
	}

	// we need to work out how long the effects last and then remove them at that time
	// for example, bullets have no real effects
	if ( smokeFly && smokeFlyTime ) {
		smokeFlyTime = 0;
	}

	fl.takedamage = false;
	physicsObj.SetContents( 0 );
	physicsObj.GetClipModel()->Unlink();
	physicsObj.PutToRest();

	Hide();
	FreeLightDef();

	state = FIZZLED;

	if ( gameLocal.isClient ) {
		if (gameLocal.mpGame.IsGametypeCoopBased() && clientsideNode.InList()) {
			CancelEvents( &EV_Fizzle );
			CS_PostEventMS( &EV_Remove, spawnArgs.GetInt( "remove_time", "1500" ) );
		}
		return;
	}

	CancelEvents( &EV_Fizzle );
	PostEventMS( &EV_Remove, spawnArgs.GetInt( "remove_time", "1500" ) );
}

void idProjectile::PresentBlastImpact( idEntity *target, const idVec3 &source, const idVec3 &aim, float bfgScorchSize, bool beam ) {
	idEntity *body = target && target->IsType( idAFAttachment::Type ) ? static_cast<idAFAttachment *>( target )->GetBody() : target;
	if ( !body ) return;
	// One visible detonation per victim, even when a separate head, a final BFG
	// tether and the splash all deliver damage. Spawn IDs survive save/load.
	const idStr key = va( "reprisal_blast_fx_%d", gameLocal.GetSpawnId( body ) );
	const corpseGore::shotBlood_t kind = beam ? corpseGore::BFG_BEAM_HIT : IsType( idBFGProjectile::Type ) ? corpseGore::BFG_HIT : corpseGore::BLAST_HIT;
	if ( !spawnArgs.GetBool( key ) && corpseGore::AreaImpact( target, source, aim, kind, entityNumber, bfgScorchSize ) )
		spawnArgs.SetBool( key, true );
}

/*
================
idProjectile::Event_RadiusDamage
================
*/
void idProjectile::Event_RadiusDamage( idEntity *ignore ) {
	const char *splash_damage = spawnArgs.GetString( "def_splash_damage" );
	if ( splash_damage[0] != '\0' ) {
		if (gameLocal.mpGame.IsGametypeCoopBased() && g_clientsideDamage.GetBool() && owner.GetEntity() &&
			(owner.GetEntity()->IsType(idAI::Type) || selfClientside) ) {
			gameLocal.RadiusDamage( physicsObj.GetOrigin(), this, owner.GetEntity(), ignore, this, splash_damage, damagePower, true );
		} else {
			gameLocal.RadiusDamage( physicsObj.GetOrigin(), this, owner.GetEntity(), ignore, this, splash_damage, damagePower );
		}
	}
}

/*
================
idProjectile::Event_RadiusDamage
================
*/
void idProjectile::Event_GetProjectileState( void ) {
	idThread::ReturnInt( state );
}

/*
================
idProjectile::SpawnDebris
================
*/
void idProjectile::SpawnDebris( void ) {

	// spawn debris entities
	int fxdebris = spawnArgs.GetInt( "debris_count" );
	if ( fxdebris ) {
		const idDict *debris = gameLocal.FindEntityDefDict( "projectile_debris", false );
		idDict newDebris;
		newDebris.Clear();

		if ( debris ) {

			newDebris.Copy(*debris);
			if (gameLocal.isClient) {
				newDebris.Set("clientside", "1");
			}

			int amount = gameLocal.random.RandomInt( fxdebris );
			for ( int i = 0; i < amount; i++ ) {
				idEntity *ent;
				idVec3 dir;
				dir.x = gameLocal.random.CRandomFloat() * 4.0f;
				dir.y = gameLocal.random.CRandomFloat() * 4.0f;
				dir.z = gameLocal.random.RandomFloat() * 8.0f;
				dir.Normalize();

				gameLocal.SpawnEntityDef( newDebris, &ent, false );
				if ( !ent || !ent->IsType( idDebris::Type ) ) {
					gameLocal.Error( "'projectile_debris' is not an idDebris" );
				}

				idDebris *debris = static_cast<idDebris *>(ent);
				debris->Create( owner.GetEntity(), physicsObj.GetOrigin(), dir.ToMat3() );
				debris->Launch();
			}
		}
		debris = gameLocal.FindEntityDefDict( "projectile_shrapnel", false );
		newDebris.Clear();

		if ( debris ) {
			newDebris.Copy(*debris);
			if (gameLocal.isClient) {
				newDebris.Set("clientside", "1");
			}

			int amount = gameLocal.random.RandomInt( fxdebris );
			for ( int i = 0; i < amount; i++ ) {
				idEntity *ent;
				idVec3 dir;
				dir.x = gameLocal.random.CRandomFloat() * 8.0f;
				dir.y = gameLocal.random.CRandomFloat() * 8.0f;
				dir.z = gameLocal.random.RandomFloat() * 8.0f + 8.0f;
				dir.Normalize();

				gameLocal.SpawnEntityDef( newDebris, &ent, false );
				if ( !ent || !ent->IsType( idDebris::Type ) ) {
					gameLocal.Error( "'projectile_shrapnel' is not an idDebris" );
				}

				idDebris *debris = static_cast<idDebris *>(ent);
				debris->Create( owner.GetEntity(), physicsObj.GetOrigin(), dir.ToMat3() );
				debris->Launch();
			}
		}
	}
}

/*
================
idProjectile::Explode
================
*/
void idProjectile::Explode( const trace_t &collision, idEntity *ignore ) {
	const char *fxname, *light_shader, *sndExplode;
	float		light_fadetime;
	idVec3		normal;
	int			removeTime;

	if ( state == EXPLODED || state == FIZZLED ) {
		return;
	}

	// stop sound
	StopSound( SND_CHANNEL_BODY2, false );

	// play explode sound
	switch ( ( int ) damagePower ) {
		case 2: sndExplode = "snd_explode2"; break;
		case 3: sndExplode = "snd_explode3"; break;
		case 4: sndExplode = "snd_explode4"; break;
		default: sndExplode = "snd_explode"; break;
	}
	StartSound( sndExplode, SND_CHANNEL_BODY, 0, true, NULL );

	// we need to work out how long the effects last and then remove them at that time
	// for example, bullets have no real effects
	if ( smokeFly && smokeFlyTime ) {
		smokeFlyTime = 0;
	}

	Hide();
	FreeLightDef();

	if ( spawnArgs.GetBool( "align_impact_to_surface" ) && collision.c.normal.LengthSqr() > 0.9f ) {
		// The expanding corona lies on the actual wall, floor or ceiling it touched.
		const idMat3 face = collision.c.normal.ToMat3();
		GetPhysics()->SetAxis( idMat3( face[1], face[2], face[0] ) );
	} else if ( spawnArgs.GetVector( "detonation_axis", "", normal ) ) {
		GetPhysics()->SetAxis( normal.ToMat3() );
	}
	GetPhysics()->SetOrigin( collision.endpos + 2.0f * collision.c.normal );

	// default remove time
	removeTime = spawnArgs.GetInt( "remove_time", "1500" );

	// change the model, usually to a PRT
	fxname = NULL;
	if ( g_testParticle.GetInteger() == TEST_PARTICLE_IMPACT ) {
		fxname = g_testParticleName.GetString();
	} else {
		fxname = spawnArgs.GetString( "model_detonate" );
	}

	int surfaceType = collision.c.material != NULL ? collision.c.material->GetSurfaceType() : SURFTYPE_METAL;
	if ( !( fxname && *fxname ) ) {
		if ( ( surfaceType == SURFTYPE_NONE ) || ( surfaceType == SURFTYPE_METAL ) || ( surfaceType == SURFTYPE_STONE ) ) {
			fxname = spawnArgs.GetString( "model_smokespark" );
		} else if ( surfaceType == SURFTYPE_RICOCHET ) {
			fxname = spawnArgs.GetString( "model_ricochet" );
		} else {
			fxname = spawnArgs.GetString( "model_smoke" );
		}
	}

	if ( fxname && *fxname ) {
		SetModel( fxname );
		renderEntity.shaderParms[SHADERPARM_RED] =
		renderEntity.shaderParms[SHADERPARM_GREEN] =
		renderEntity.shaderParms[SHADERPARM_BLUE] =
		renderEntity.shaderParms[SHADERPARM_ALPHA] = 1.0f;

		if ( gameLocal.isClient  && this->clientsideNode.InList()) {
			renderEntity.shaderParms[SHADERPARM_TIMEOFFSET] = -MS2SEC( gameLocal.realClientTime );
		} else {
			renderEntity.shaderParms[SHADERPARM_TIMEOFFSET] = -MS2SEC( gameLocal.time );
		}

		renderEntity.shaderParms[SHADERPARM_DIVERSITY] = gameLocal.random.CRandomFloat();
		Show();
		removeTime = ( removeTime > 3000 ) ? removeTime : 3000;
	}

	// explosion light
	light_shader = spawnArgs.GetString( "mtr_explode_light_shader" );
	if ( *light_shader ) {
		renderLight.shader = declManager->FindMaterial( light_shader, false );
		renderLight.pointLight = true;
		renderLight.lightRadius[0] =
		renderLight.lightRadius[1] =
		renderLight.lightRadius[2] = spawnArgs.GetFloat( "explode_light_radius" );
		spawnArgs.GetVector( "explode_light_color", "1 1 1", lightColor );
		renderLight.shaderParms[SHADERPARM_RED] = lightColor.x;
		renderLight.shaderParms[SHADERPARM_GREEN] = lightColor.y;
		renderLight.shaderParms[SHADERPARM_BLUE] = lightColor.z;
		renderLight.shaderParms[SHADERPARM_ALPHA] = 1.0f;

		if ( gameLocal.isClient  && this->clientsideNode.InList()) {
			renderLight.shaderParms[SHADERPARM_TIMEOFFSET] = -MS2SEC( gameLocal.realClientTime );
		} else {
			renderLight.shaderParms[SHADERPARM_TIMEOFFSET] = -MS2SEC( gameLocal.time );
		}

		light_fadetime = spawnArgs.GetFloat( "explode_light_fadetime", "0.5" );

		if ( gameLocal.isClient  && this->clientsideNode.InList()) {
			lightStartTime = gameLocal.realClientTime;
			lightEndTime = gameLocal.realClientTime + SEC2MS( light_fadetime );
		} else {
			lightStartTime = gameLocal.time;
			lightEndTime = gameLocal.time + SEC2MS( light_fadetime );
		}

		BecomeActive( TH_THINK );
	}

	fl.takedamage = false;
	physicsObj.SetContents( 0 );
	physicsObj.PutToRest();

	state = EXPLODED;

	if ( gameLocal.isClient ) {
		if (this->clientsideNode.InList()) {
			SpawnDebris();
			this->ClientPredictionThink();
			CancelEvents( &EV_Explode );
			CS_PostEventMS( &EV_Remove, removeTime );
		}

		// splash damage
		if ( !projectileFlags.noSplashDamage && gameLocal.mpGame.IsGametypeCoopBased() && g_clientsideDamage.GetBool() ) {
			float delay = spawnArgs.GetFloat( "delay_splash" );
			if ( delay ) {
				if ( removeTime < delay * 1000 ) {
					removeTime = ( delay + 0.10 ) * 1000;
				}
				CS_PostEventSec( &EV_RadiusDamage, delay, ignore );
			} else {
				Event_RadiusDamage( ignore );
			}
		}
		return;
	}

	// alert the ai
	gameLocal.AlertAI( owner.GetEntity() );

	// bind the projectile to the impact entity if necesary
	if ( gameLocal.entities[collision.c.entityNum] && spawnArgs.GetBool( "bindOnImpact" ) ) {
		Bind( gameLocal.entities[collision.c.entityNum], true );
	}

	// splash damage
	if ( !projectileFlags.noSplashDamage ) {
		float delay = spawnArgs.GetFloat( "delay_splash" );
		if ( delay ) {
			if ( removeTime < delay * 1000 ) {
				removeTime = ( delay + 0.10 ) * 1000;
			}
			PostEventSec( &EV_RadiusDamage, delay, ignore );
		} else {
			Event_RadiusDamage( ignore );
		}
	} else if ( IsType( idBFGProjectile::Type ) ) {
		// A BFG detonation on scenery or its fuse skips actor splash, but still throws loose flesh.
		const char *splash = spawnArgs.GetString( "def_splash_damage" );
		const float speed = corpseGore::DetachedBlastSpeed( splash, damagePower );
		const idDict *damage = speed > 0.0f ? gameLocal.FindEntityDefDict( splash, false ) : NULL;
		if ( damage ) corpseGore::PushBlastPieces( physicsObj.GetOrigin(), damage->GetFloat( "radius", "50" ), speed, this );
	}

	SpawnDebris();

	CancelEvents( &EV_Explode );
	PostEventMS( &EV_Remove, removeTime );
}

/*
================
idProjectile::GetVelocity
================
*/
idVec3 idProjectile::GetVelocity( const idDict *projectile ) {
	idVec3 velocity;

	projectile->GetVector( "velocity", "0 0 0", velocity );
	return velocity;
}

/*
================
idProjectile::GetGravity
================
*/
idVec3 idProjectile::GetGravity( const idDict *projectile ) {
	float gravity;

	gravity = projectile->GetFloat( "gravity" );
	return idVec3( 0, 0, -gravity );
}

/*
================
idProjectile::Event_Explode
================
*/
void idProjectile::Event_Explode( void ) {
	trace_t collision;
	if ( suctionStuck ) FollowSuctionSurface();

	memset( &collision, 0, sizeof( collision ) );
	collision.endAxis = GetPhysics()->GetAxis();
	collision.endpos = GetPhysics()->GetOrigin();
	collision.c.point = GetPhysics()->GetOrigin();
	collision.c.normal.Set( 0, 0, 1 );
	AddDefaultDamageEffect( collision, collision.c.normal );
	Explode( collision, NULL );
}

/*
================
idProjectile::Event_Fizzle
================
*/
void idProjectile::Event_Fizzle( void ) {
	Fizzle();
}

/*
================
idProjectile::Event_Touch
================
*/
void idProjectile::Event_Touch( idEntity *other, trace_t *trace ) {

	// Older saves can still contain a bouncing grenade with a trigger clip model.
	if ( IsHidden() || ( !projectileFlags.detonate_on_actor && spawnArgs.GetFloat( "remake_contact_fraction" ) > 0.0f ) ) {
		return;
	}

	if ( other != owner.GetEntity() ) {
		trace_t collision;

		memset( &collision, 0, sizeof( collision ) );
		collision.endAxis = GetPhysics()->GetAxis();
		collision.endpos = GetPhysics()->GetOrigin();
		collision.c.point = GetPhysics()->GetOrigin();
		collision.c.normal.Set( 0, 0, 1 );
		AddDefaultDamageEffect( collision, collision.c.normal );
		Explode( collision, NULL );
	}
}

/*
=================
idProjectile::ClientPredictionCollide
=================
*/
bool idProjectile::ClientPredictionCollide( idEntity *soundEnt, const idDict &projectileDef, const trace_t &collision, const idVec3 &velocity, bool addDamageEffect ) {
	idEntity *ent;

	// remove projectile when a 'noimpact' surface is hit
	if ( collision.c.material && ( collision.c.material->GetSurfaceFlags() & SURF_NOIMPACT ) ) {
		return false;
	}

	// get the entity the projectile collided with
	ent = gameLocal.entities[ collision.c.entityNum ];
	if ( ent == NULL ) {
		return false;
	}

	// don't do anything if hitting a noclip player
	if ( ent->IsType( idPlayer::Type ) && static_cast<idPlayer *>( ent )->noclip ) {
		return false;
	}

	if ( ent->IsType( idActor::Type ) || ( ent->IsType( idAFAttachment::Type ) && static_cast<const idAFAttachment*>(ent)->GetBody()->IsType( idActor::Type ) ) ) {
		if ( !projectileDef.GetBool( "detonate_on_actor" ) ) {
			return false;
		}
	} else {
		if ( !projectileDef.GetBool( "detonate_on_world" ) ) {
			return false;
		}
	}

	// if the projectile causes a damage effect
	if ( addDamageEffect && projectileDef.GetBool( "impact_damage_effect" ) ) {
		// if the hit entity does not have a special damage effect
		if ( !ent->spawnArgs.GetBool( "bleed" ) ) {
			// predict damage effect
			DefaultDamageEffect( soundEnt, projectileDef, collision, velocity );
		}
	}
	return true;
}

/*
================
idProjectile::ClientPredictionThink
================
*/
void idProjectile::ClientPredictionThink( void ) {
	if (gameLocal.mpGame.IsGametypeCoopBased() && clientsideNode.InList() && owner.GetEntity() && (owner.GetEntity()->IsType(idAI::Type) || owner.GetEntity()->entityNumber == gameLocal.localClientNum)) {
		return Think();
	}
	if ( !renderEntity.hModel && ((owner.GetEntity() && (owner.GetEntity()->entityNumber != gameLocal.localClientNum)) || !gameLocal.mpGame.IsGametypeCoopBased()) ) {
		return;
	}
	if ((owner.GetEntity() && (owner.GetEntity()->entityNumber != gameLocal.localClientNum)) && gameLocal.mpGame.IsGametypeCoopBased()) {
		thinkFlags |= TH_THINK;
	}

	Think();
}

/*
================
idProjectile::WriteToSnapshot
================
*/
void idProjectile::WriteToSnapshot( idBitMsgDelta &msg ) const {
	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		msg.WriteBits( owner.GetCoopId(), 32 );
	} else {
		msg.WriteBits( owner.GetSpawnId(), 32 );
	}
	
	msg.WriteBits( state, 3 );
	msg.WriteBits( fl.hidden, 1 );
	if ( gameLocal.mpGame.IsGametypeCoopBased() ) {
		msg.WriteBits( suctionStuck, 1 );
		if ( suctionStuck ) {
			const idCQuat q = physicsObj.GetAxis().ToCQuat();
			for ( int i = 0; i < 3; ++i ) msg.WriteFloat( q[i] );
		}
	}
	if ( netSyncPhysics ) {
		msg.WriteBits( 1, 1 );
		physicsObj.WriteToSnapshot( msg );
	} else {
		msg.WriteBits( 0, 1 );
		const idVec3 &origin	= physicsObj.GetOrigin();
		const idVec3 &velocity	= physicsObj.GetLinearVelocity();

		msg.WriteFloat( origin.x );
		msg.WriteFloat( origin.y );
		msg.WriteFloat( origin.z );

		msg.WriteDeltaFloat( 0.0f, velocity[0], RB_VELOCITY_EXPONENT_BITS, RB_VELOCITY_MANTISSA_BITS );
		msg.WriteDeltaFloat( 0.0f, velocity[1], RB_VELOCITY_EXPONENT_BITS, RB_VELOCITY_MANTISSA_BITS );
		msg.WriteDeltaFloat( 0.0f, velocity[2], RB_VELOCITY_EXPONENT_BITS, RB_VELOCITY_MANTISSA_BITS );
	}
}

/*
================
idProjectile::ReadFromSnapshot
================
*/
void idProjectile::ReadFromSnapshot( const idBitMsgDelta &msg ) {
	projectileState_t newState;

	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		owner.SetCoopId( msg.ReadBits( 32 ) );
	} else {
		owner.SetSpawnId( msg.ReadBits( 32 ) );
	}
	
	newState = (projectileState_t) msg.ReadBits( 3 );
	if ( msg.ReadBits( 1 ) ) {
		Hide();
	} else {
		Show();
	}

	bool stuck = false;
	idCQuat stuckTurn;
	if ( gameLocal.mpGame.IsGametypeCoopBased() ) {
		stuck = msg.ReadBits( 1 ) != 0;
		if ( stuck ) for ( int i = 0; i < 3; ++i ) stuckTurn[i] = msg.ReadFloat();
	}

	while( state != newState ) {
		switch( state ) {
			case SPAWNED: {
				Create( owner.GetEntity(), vec3_origin, idVec3( 1, 0, 0 ) );
				break;
			}
			case CREATED: {
				// the right origin and direction are required if you want bullet traces
				Launch( vec3_origin, idVec3( 1, 0, 0 ), vec3_origin );
				break;
			}
			case LAUNCHED: {
				if ( newState == FIZZLED ) {
					Fizzle();
				} else {
					trace_t collision;
					memset( &collision, 0, sizeof( collision ) );
					collision.endAxis = GetPhysics()->GetAxis();
					collision.endpos = GetPhysics()->GetOrigin();
					collision.c.point = GetPhysics()->GetOrigin();
					collision.c.normal.Set( 0, 0, 1 );
					Explode( collision, NULL );
				}
				break;
			}
			case FIZZLED:
			case EXPLODED: {
				StopSound( SND_CHANNEL_BODY2, false );
				gameEdit->ParseSpawnArgsToRenderEntity( &spawnArgs, &renderEntity );
				state = SPAWNED;
				break;
			}
		}
	}

	if ( msg.ReadBits( 1 ) ) {
		physicsObj.ReadFromSnapshot( msg );
	} else {
		idVec3 origin;
		idVec3 velocity;
		idVec3 tmp;
		idMat3 axis;

		origin.x = msg.ReadFloat();
		origin.y = msg.ReadFloat();
		origin.z = msg.ReadFloat();

		velocity.x = msg.ReadDeltaFloat( 0.0f, RB_VELOCITY_EXPONENT_BITS, RB_VELOCITY_MANTISSA_BITS );
		velocity.y = msg.ReadDeltaFloat( 0.0f, RB_VELOCITY_EXPONENT_BITS, RB_VELOCITY_MANTISSA_BITS );
		velocity.z = msg.ReadDeltaFloat( 0.0f, RB_VELOCITY_EXPONENT_BITS, RB_VELOCITY_MANTISSA_BITS );

		physicsObj.SetOrigin( origin );
		physicsObj.SetLinearVelocity( velocity );

		// align z-axis of model with the direction
		velocity.NormalizeFast();
		axis = velocity.ToMat3();
		tmp = axis[2];
		axis[2] = axis[0];
		axis[0] = -tmp;
		physicsObj.SetAxis( axis );

	}

	if ( stuck ) {
		if ( !suctionStuck ) {
			// Held by a surface on the server. Follow its pose and never roll on.
			physicsObj.SetContents( 0 );
			physicsObj.SetClipMask( 0 );
			physicsObj.SetGravity( vec3_origin );
		}
		physicsObj.SetLinearVelocity( vec3_origin );
		physicsObj.SetAngularVelocity( vec3_origin );
		physicsObj.SetAxis( stuckTurn.ToMat3() );
		physicsObj.PutToRest();
	}
	suctionStuck = stuck;

	if ( msg.HasChanged() ) {
		if (gameLocal.mpGame.IsGametypeCoopBased()) {
			owner.forceCoopEntity = true; //criminal hack
		}
		UpdateVisuals();
	}
}

/*
================
idProjectile::ClientReceiveEvent
================
*/
bool idProjectile::ClientReceiveEvent( int event, int time, const idBitMsg &msg ) {
	trace_t collision;
	idVec3 velocity;

	switch( event ) {
		case EVENT_DAMAGE_EFFECT: {
			memset( &collision, 0, sizeof( collision ) );
			collision.c.point[0] = msg.ReadFloat();
			collision.c.point[1] = msg.ReadFloat();
			collision.c.point[2] = msg.ReadFloat();
			collision.c.normal = msg.ReadDir( 24 );
			int index = gameLocal.ClientRemapDecl( DECL_MATERIAL, msg.ReadInt() );
			//start avoid crash in coop
			//!(index < 0 || index >= linearLists[ typeIndex ].Num())
			if (index != -1) {
				int declTypeCount = declManager->GetNumDecls(DECL_MATERIAL);
				if (index < 0 || index >= declTypeCount) {
					collision.c.material = NULL;
					common->Warning("[COOP] index declType out of range at idProjectile::ClientReceiveEvent\n");
				} else {
					collision.c.material = static_cast<const idMaterial *>( declManager->DeclByIndex( DECL_MATERIAL, index ) );
				}
			} else {
				collision.c.material = NULL;
			}
			//end avoid crash in coop
			//collision.c.material = ( index != -1 ) ? static_cast<const idMaterial *>( declManager->DeclByIndex( DECL_MATERIAL, index ) ) : NULL; //causing crash in coop
			velocity[0] = msg.ReadFloat( 5, 10 );
			velocity[1] = msg.ReadFloat( 5, 10 );
			velocity[2] = msg.ReadFloat( 5, 10 );
			DefaultDamageEffect( this, spawnArgs, collision, velocity );
			return true;
		}
		default:
			break;
	}

	return idEntity::ClientReceiveEvent( event, time, msg );
}

/*
===============================================================================

	idGuidedProjectile

===============================================================================
*/

CLASS_DECLARATION( idProjectile, idGuidedProjectile )
END_CLASS

/*
================
idGuidedProjectile::idGuidedProjectile
================
*/
idGuidedProjectile::idGuidedProjectile( void ) {
	enemy			= NULL;
	speed			= 0.0f;
	turn_max		= 0.0f;
	clamp_dist		= 0.0f;
	rndScale		= ang_zero;
	rndAng			= ang_zero;
	rndUpdateTime	= 0;
	angles			= ang_zero;
	burstMode		= false;
	burstDist		= 0;
	burstVelocity	= 0.0f;
	unGuided		= false;
}

/*
=================
idGuidedProjectile::~idGuidedProjectile
=================
*/
idGuidedProjectile::~idGuidedProjectile( void ) {
}

/*
================
idGuidedProjectile::Spawn
================
*/
void idGuidedProjectile::Spawn( void ) {
	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isClient) {
		rndScale = spawnArgs.GetAngles( "random", "15 15 0" );
		turn_max = spawnArgs.GetFloat( "turn_max", "180" ) / ( float )USERCMD_HZ;
		clamp_dist = spawnArgs.GetFloat( "clamp_dist", "256" );
		burstMode = spawnArgs.GetBool( "burstMode" );
		unGuided = false;
		burstDist = spawnArgs.GetFloat( "burstDist", "64" );
		burstVelocity = spawnArgs.GetFloat( "burstVelocity", "1.25" );
	}
	selfClientside = spawnArgs.GetBool( "self_clientside", "1" ); //added for Coop
}

/*
================
idGuidedProjectile::Save
================
*/
void idGuidedProjectile::Save( idSaveGame *savefile ) const {
	enemy.Save( savefile );
	savefile->WriteFloat( speed );
	savefile->WriteAngles( rndScale );
	savefile->WriteAngles( rndAng );
	savefile->WriteInt( rndUpdateTime );
	savefile->WriteFloat( turn_max );
	savefile->WriteFloat( clamp_dist );
	savefile->WriteAngles( angles );
	savefile->WriteBool( burstMode );
	savefile->WriteBool( unGuided );
	savefile->WriteFloat( burstDist );
	savefile->WriteFloat( burstVelocity );
}

/*
================
idGuidedProjectile::Restore
================
*/
void idGuidedProjectile::Restore( idRestoreGame *savefile ) {
	enemy.Restore( savefile );
	savefile->ReadFloat( speed );
	savefile->ReadAngles( rndScale );
	savefile->ReadAngles( rndAng );
	savefile->ReadInt( rndUpdateTime );
	savefile->ReadFloat( turn_max );
	savefile->ReadFloat( clamp_dist );
	savefile->ReadAngles( angles );
	savefile->ReadBool( burstMode );
	savefile->ReadBool( unGuided );
	savefile->ReadFloat( burstDist );
	savefile->ReadFloat( burstVelocity );
}


/*
================
idGuidedProjectile::GetSeekPos
================
*/
void idGuidedProjectile::GetSeekPos( idVec3 &out ) {
	idEntity *enemyEnt;
	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isClient) {
		enemyEnt = enemy.GetCoopEntity();
	} else {
		enemyEnt = enemy.GetEntity();
	}
	if ( enemyEnt ) {
		if ( spawnArgs.GetBool( "reprisal_rocket_guidance" ) ) {
			out = enemyEnt->GetPhysics()->GetAbsBounds().GetCenter();
			return;
		}
		if ( enemyEnt->IsType( idActor::Type ) ) {
			out = static_cast<idActor *>(enemyEnt)->GetEyePosition();
			out.z -= 12.0f;
		} else {
			out = enemyEnt->GetPhysics()->GetOrigin();
		}
	} else {
		out = GetPhysics()->GetOrigin() + physicsObj.GetLinearVelocity() * 2.0f;
	}
}

/*
================
idGuidedProjectile::Think
================
*/
void idGuidedProjectile::Think( void ) {
	idVec3		dir;
	idVec3		seekPos;
	idVec3		velocity;
	idVec3		nose;
	idVec3		tmp;
	idMat3		axis;
	idAngles	dirAng;
	idAngles	diff;
	float		dist;
	float		frac;
	int			i;

	if ( state == LAUNCHED && !unGuided && spawnArgs.GetBool( "reprisal_rocket_guidance" ) &&
	     ( !enemy.GetEntity() || enemy.GetEntity()->health <= 0 || enemy.GetEntity()->IsHidden() ) ) {
		unGuided = true;
	}
	if ( state == LAUNCHED && !unGuided ) {

		GetSeekPos( seekPos );

		if ( rndUpdateTime < gameLocal.time ) {
			rndAng[ 0 ] = rndScale[ 0 ] * gameLocal.random.CRandomFloat();
			rndAng[ 1 ] = rndScale[ 1 ] * gameLocal.random.CRandomFloat();
			rndAng[ 2 ] = rndScale[ 2 ] * gameLocal.random.CRandomFloat();
			rndUpdateTime = gameLocal.time + 200;
		}

		nose = physicsObj.GetOrigin();
		if ( !spawnArgs.GetBool( "reprisal_rocket_guidance" ) ) nose += 10.0f * physicsObj.GetAxis()[0];

		dir = seekPos - nose;
		dist = dir.Normalize();
		dirAng = dir.ToAngles();

		// make it more accurate as it gets closer
		frac = dist / clamp_dist;
		if ( frac > 1.0f ) {
			frac = 1.0f;
		}

		diff = dirAng - angles + rndAng * frac;

		// clamp the to the max turn rate
		diff.Normalize180();
		for( i = 0; i < 3; i++ ) {
			if ( diff[ i ] > turn_max ) {
				diff[ i ] = turn_max;
			} else if ( diff[ i ] < -turn_max ) {
				diff[ i ] = -turn_max;
			}
		}
		angles += diff;

		// make the visual model always points the dir we're traveling
		dir = angles.ToForward();
		velocity = dir * speed;

		if ( burstMode && dist < burstDist ) {
			unGuided = true;
			velocity *= burstVelocity;
		}

		physicsObj.SetLinearVelocity( velocity );

		// align z-axis of model with the direction
		axis = dir.ToMat3();
		tmp = axis[2];
		axis[2] = axis[0];
		axis[0] = -tmp;

		GetPhysics()->SetAxis( axis );
	}

	idProjectile::Think();
}

/*
=================
idGuidedProjectile::Launch
=================
*/
static idActor *GuidedPlayerTarget( idPlayer &player ) {
	trace_t trace;
	const idVec3 eye = player.GetEyePosition();
	gameLocal.clip.TracePoint( trace, eye, eye + player.viewAxis[0] * 1000.0f,
		MASK_SHOT_RENDERMODEL | CONTENTS_BODY, &player );
	idEntity *hit = trace.fraction < 1.0f ? gameLocal.GetTraceEntity( trace ) : NULL;
	if ( hit && hit->IsType( idActor::Type ) && static_cast<idActor *>( hit )->team != player.team ) {
		return static_cast<idActor *>( hit );
	}
	return player.EnemyWithMostHealth();
}

void idGuidedProjectile::Launch( const idVec3 &start, const idVec3 &dir, const idVec3 &pushVelocity, const float timeSinceFire, const float launchPower, float dmgPower ) {
	idProjectile::Launch( start, dir, pushVelocity, timeSinceFire, launchPower, dmgPower );
	if ( owner.GetEntity() ) {
		if ( owner.GetEntity()->IsType( idAI::Type ) ) {
			enemy = static_cast<idAI *>( owner.GetEntity() )->GetEnemy();
		} else if ( owner.GetEntity()->IsType( idPlayer::Type ) ) {
			idPlayer &player = *static_cast<idPlayer *>( owner.GetEntity() );
			const int releaseTarget = spawnArgs.GetInt( "reprisal_burst_target" );
			if ( releaseTarget ) enemy.SetSpawnId( releaseTarget );
			else enemy = spawnArgs.GetBool( "reprisal_rocket_guidance" ) ? player.RocketLockTarget() : GuidedPlayerTarget( player );
			if ( g_debugDamage.GetBool() && spawnArgs.GetInt("reprisal_feeder_volley") ) {
				gameLocal.Printf( "Feeder guided %d -> %s\n", entityNumber, enemy.GetEntity() ? enemy.GetEntity()->GetName() : "none" );
			}
		}
	}
	const idVec3 &vel = physicsObj.GetLinearVelocity();
	angles = vel.ToAngles();
	speed = vel.Length();
	if (g_fastMonsters.GetBool() && owner.GetEntity() && owner.GetEntity()->IsType(idAI::Type) && static_cast<idAI*>(owner.GetEntity())->team == 1) {
		speed *= FM_PROJECTILE_SPEED_MULTIPLIER;
	}
	rndScale = spawnArgs.GetAngles( "random", "15 15 0" );
	turn_max = spawnArgs.GetFloat( "turn_max", "180" ) / ( float )USERCMD_HZ;
	clamp_dist = spawnArgs.GetFloat( "clamp_dist", "256" );
	burstMode = spawnArgs.GetBool( "burstMode" );
	unGuided = false;
	burstDist = spawnArgs.GetFloat( "burstDist", "64" );
	burstVelocity = spawnArgs.GetFloat( "burstVelocity", "1.25" );
	UpdateVisuals();
}

//EXTRA FOR COOP

/*
================
idGuidedProjectile::ClientPredictionThink
================
*/
void idGuidedProjectile::ClientPredictionThink( void ) {
	if ( !renderEntity.hModel ) {
		return;
	}
	Think();
}

/*
================
idGuidedProjectile::WriteToSnapshot
================
*/
void idGuidedProjectile::WriteToSnapshot( idBitMsgDelta &msg ) const {
	idProjectile::WriteToSnapshot(msg);

	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		int enemyCoopId;
		enemyCoopId = (enemy.GetCoopEntity()) ? enemy.GetCoopId() : -1;
		msg.WriteInt(enemyCoopId);
	}
}

/*
================
idGuidedProjectile::ReadFromSnapshot
================
*/
void idGuidedProjectile::ReadFromSnapshot( const idBitMsgDelta &msg ) {
	if (!gameLocal.mpGame.IsGametypeCoopBased()) {
		idProjectile::ReadFromSnapshot(msg);
		return;
	}

	projectileState_t newState;

	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		owner.SetCoopId( msg.ReadBits( 32 ) );
	} else {
		owner.SetSpawnId( msg.ReadBits( 32 ) );
	}
	
	newState = (projectileState_t) msg.ReadBits( 3 );
	if ( msg.ReadBits( 1 ) ) {
		Hide();
	} else {
		Show();
	}

	while( state != newState ) {
		switch( state ) {
			case SPAWNED: {
				Create( owner.GetEntity(), vec3_origin, idVec3( 1, 0, 0 ) );
				break;
			}
			case CREATED: {
				// the right origin and direction are required if you want bullet traces
				Launch( vec3_origin, idVec3( 1, 0, 0 ), vec3_origin );
				break;
			}
			case LAUNCHED: {
				if ( newState == FIZZLED ) {
					Fizzle();
				} else {
					trace_t collision;
					memset( &collision, 0, sizeof( collision ) );
					collision.endAxis = GetPhysics()->GetAxis();
					collision.endpos = GetPhysics()->GetOrigin();
					collision.c.point = GetPhysics()->GetOrigin();
					collision.c.normal.Set( 0, 0, 1 );
					Explode( collision, NULL );
				}
				break;
			}
			case FIZZLED:
			case EXPLODED: {
				StopSound( SND_CHANNEL_BODY2, false );
				gameEdit->ParseSpawnArgsToRenderEntity( &spawnArgs, &renderEntity );
				state = SPAWNED;
				break;
			}
		}
	}

	if ( msg.ReadBits( 1 ) ) {
		physicsObj.ReadFromSnapshot( msg );
	} else {
		idVec3 origin;
		idVec3 velocity;
		idVec3 tmp;
		idMat3 axis;

		origin.x = msg.ReadFloat();
		origin.y = msg.ReadFloat();
		origin.z = msg.ReadFloat();

		velocity.x = msg.ReadDeltaFloat( 0.0f, RB_VELOCITY_EXPONENT_BITS, RB_VELOCITY_MANTISSA_BITS );
		velocity.y = msg.ReadDeltaFloat( 0.0f, RB_VELOCITY_EXPONENT_BITS, RB_VELOCITY_MANTISSA_BITS );
		velocity.z = msg.ReadDeltaFloat( 0.0f, RB_VELOCITY_EXPONENT_BITS, RB_VELOCITY_MANTISSA_BITS );

		physicsObj.SetOrigin( origin );
		physicsObj.SetLinearVelocity( velocity );

		// align z-axis of model with the direction
		velocity.NormalizeFast();
		axis = velocity.ToMat3();
		tmp = axis[2];
		axis[2] = axis[0];
		axis[0] = -tmp;
		physicsObj.SetAxis( axis );
	}

	//NEW For coop

	const idVec3 &vel = physicsObj.GetLinearVelocity();
	angles = vel.ToAngles();
	speed = vel.Length();

	int enemyCoopId;
	enemyCoopId = msg.ReadInt();
	if (enemyCoopId >= 0) {
		enemy.SetCoopId(enemyCoopId);
	}

	if ( msg.HasChanged() ) {
		UpdateVisuals();
	}
}


/*
===============================================================================

idSoulCubeMissile

===============================================================================
*/

CLASS_DECLARATION( idGuidedProjectile, idSoulCubeMissile )
END_CLASS

/*
================
idSoulCubeMissile::Spawn( void )
================
*/
void idSoulCubeMissile::Spawn( void ) {
	startingVelocity.Zero();
	endingVelocity.Zero();
	accelTime = 0.0f;
	launchTime = 0;
	killPhase = false;
	returnPhase = false;
	smokeKillTime = 0;
	smokeKill = NULL;
	selfClientside = spawnArgs.GetBool( "self_clientside", "1" ); //added for Coop
}

/*
=================
idSoulCubeMissile::~idSoulCubeMissile
=================
*/
idSoulCubeMissile::~idSoulCubeMissile() {
}

/*
================
idSoulCubeMissile::Save
================
*/
void idSoulCubeMissile::Save( idSaveGame *savefile ) const {
	savefile->WriteVec3( startingVelocity );
	savefile->WriteVec3( endingVelocity );
	savefile->WriteFloat( accelTime );
	savefile->WriteInt( launchTime );
	savefile->WriteBool( killPhase );
	savefile->WriteBool( returnPhase );
	savefile->WriteVec3( destOrg);
	savefile->WriteInt( orbitTime );
	savefile->WriteVec3( orbitOrg );
	savefile->WriteInt( smokeKillTime );
	savefile->WriteParticle( smokeKill );
}

/*
================
idSoulCubeMissile::Restore
================
*/
void idSoulCubeMissile::Restore( idRestoreGame *savefile ) {
	savefile->ReadVec3( startingVelocity );
	savefile->ReadVec3( endingVelocity );
	savefile->ReadFloat( accelTime );
	savefile->ReadInt( launchTime );
	savefile->ReadBool( killPhase );
	savefile->ReadBool( returnPhase );
	savefile->ReadVec3( destOrg);
	savefile->ReadInt( orbitTime );
	savefile->ReadVec3( orbitOrg );
	savefile->ReadInt( smokeKillTime );
	savefile->ReadParticle( smokeKill );
}

/*
================
idSoulCubeMissile::KillTarget
================
*/
void idSoulCubeMissile::KillTarget( const idVec3 &dir ) {
	idEntity	*ownerEnt;
	const char	*smokeName;
	idActor		*act;

	ReturnToOwner();
	if ( enemy.GetEntity() && enemy.GetEntity()->IsType( idActor::Type ) ) {
		act = static_cast<idActor*>( enemy.GetEntity() );
		if ( CampaignBosses::CyberCubeBlocked( *act ) ) {
			// Phase health at impact determines whether the cube spends its charge.
			idEntity *shooter = owner.GetEntity();
			if ( shooter && shooter->IsType( idPlayer::Type ) ) {
				idPlayer *player = static_cast<idPlayer *>( shooter );
				const idDict *cube = gameLocal.FindEntityDefDict( "weapon_soulcube", false );
				if ( cube && player->soulCubeProjectile.GetEntity() == this ) {
					const int cost = cube->GetInt( "ammoRequired" );
					for ( int i = 0; i < cost; ++i ) player->AddAIKill();
				}
			}
			return;
		}
		killPhase = true;
		orbitOrg = act->GetPhysics()->GetAbsBounds().GetCenter();
		orbitTime = gameLocal.time;
		smokeKillTime = 0;
		smokeName = spawnArgs.GetString( "smoke_kill" );
		if ( *smokeName != '\0' ) {
			smokeKill = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, smokeName ) );
			smokeKillTime = gameLocal.time;
		}
		ownerEnt = owner.GetEntity();
		if ( ( act->health > 0 ) && ownerEnt && ownerEnt->IsType( idPlayer::Type ) && ( ownerEnt->health > 0 ) && !act->spawnArgs.GetBool( "boss" ) ) {
			static_cast<idPlayer *>( ownerEnt )->GiveHealthPool( act->health );
		} else {
			common->Printf("Unable to give to the healthpool...\n");
		}
		if ( ownerEnt && ownerEnt->IsType( idPlayer::Type ) )
			corpseGore::AreaImpact( act, GetPhysics()->GetOrigin(), orbitOrg, corpseGore::SOUL_HIT, entityNumber );
		const int before = act->health;
		const bool playerHit = before > 0 && ownerEnt && ownerEnt->IsType(idPlayer::Type) && act->IsType(idAI::Type);
		act->Damage( this, owner.GetEntity(), dir,  spawnArgs.GetString( "def_damage" ), 1.0f, INVALID_JOINT );
		act->GetAFPhysics()->SetTimeScale( 0.25 );
		if ( playerHit && act->health < before && corpseGore::BeginSoulImpact(*static_cast<idAI*>(act)) ) {
			// ReturnToOwner already prepared the original flight speed and charge.
			// Only the visual contact is extended, never the damage or health award.
			spawnArgs.SetInt( "reprisal_soul_pulse", 1 );
			FollowSoulChest();
		}
		StartSound( "snd_explode", SND_CHANNEL_BODY, 0, false, NULL );
	}
}

// Keep the spinning cube on the moving sternum for four short beats. The
// original orbit clock and the next pulse in spawnArgs survive a mid-hit save.
bool idSoulCubeMissile::FollowSoulChest() {
	const int next = spawnArgs.GetInt("reprisal_soul_pulse");
	if ( !next ) return false;
	const int age = gameLocal.time - orbitTime;
	idEntity *target = enemy.GetEntity();
	idVec3 center, normal;
	float halfDepth;
	bool attached = age >= 0 && age < 520 && target && target->IsType(idAI::Type) && !target->IsHidden() && owner.GetEntity();
	if ( attached && target->GetRenderEntity()->chestWound.through ) {
		attached = corpseGore::SoulChestFrame(*static_cast<idAI*>(target),center,normal,halfDepth);
	} else if ( attached ) {
		// A Cacodemon has no sternum. Follow its collision body for the spray.
		const idBounds &bounds = target->GetPhysics()->GetAbsBounds();
		center = bounds.GetCenter();
		normal = target->GetPhysics()->GetAxis()[0];
		halfDepth = idMath::ClampFloat(2.0f,20.0f,(bounds[1].z-bounds[0].z)*0.25f);
	}
	if ( !attached ) {
		spawnArgs.Delete("reprisal_soul_pulse");
		spawnArgs.Delete("reprisal_soul_front");
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Soul release age %d\n",age);
		return false;
	}
	orbitOrg = center;
	if ( next == 1 ) spawnArgs.SetBool("reprisal_soul_front",(owner.GetEntity()->GetPhysics()->GetOrigin()-center)*normal >= 0.0f);
	if ( age >= (next-1)*130 && next<=4 ) {
		spawnArgs.SetInt("reprisal_soul_pulse",next+1);
		corpseGore::SoulChestBurst(*static_cast<idAI*>(target),center,normal,halfDepth,next-1);
	}
	const float phase = age*(idMath::PI/520.0f);
	const float facing = spawnArgs.GetBool("reprisal_soul_front") ? 1.0f : -1.0f;
	const idVec3 position = center + normal*(facing*halfDepth*(0.78f-1.42f*idMath::Sin(phase)));
	physicsObj.SetLinearVelocity( vec3_origin );
	// Close the last part of the homing radius smoothly on the way in.
	const float step = age < 66 ? idMath::ClampFloat(0.0f,1.0f,float(gameLocal.GetMSec())/(66-age)) : 1.0f;
	SetOrigin( physicsObj.GetOrigin() + (position-physicsObj.GetOrigin())*step );
	return true;
}

/*
================
idSoulCubeMissile::Think
================
*/
void idSoulCubeMissile::Think( void ) {
	float		pct;
	idVec3		seekPos;
	idEntity	*ownerEnt;

	if ( state == LAUNCHED ) {
		if ( killPhase ) {
			const bool embedded = FollowSoulChest();
			if ( smokeKill && gameLocal.time < orbitTime + 1500 ) {
				if ( !gameLocal.smokeParticles->EmitSmoke( smokeKill, smokeKillTime, gameLocal.random.CRandomFloat(), orbitOrg, mat3_identity ) ) {
					smokeKillTime = gameLocal.time;
				}
			}
			if ( embedded ) {
				idProjectile::Think();
				return;
			}
		} else  {
			if ( accelTime && gameLocal.time < launchTime + accelTime * 1000 ) {
				pct = ( gameLocal.time - launchTime ) / ( accelTime * 1000 );
				speed = ( startingVelocity + ( startingVelocity + endingVelocity ) * pct ).Length();
			}
		}
		idGuidedProjectile::Think();
		GetSeekPos( seekPos );
		if ( ( seekPos - physicsObj.GetOrigin() ).Length() < 32.0f ) {
			if ( returnPhase ) {
				StopSound( SND_CHANNEL_ANY, false );
				StartSound( "snd_return", SND_CHANNEL_BODY2, 0, false, NULL );
				Hide();
				PostEventSec( &EV_Remove, 2.0f );

				ownerEnt = owner.GetEntity();
				if ( ownerEnt && ownerEnt->IsType( idPlayer::Type ) ) {
					static_cast<idPlayer *>( ownerEnt )->SetSoulCubeProjectile( NULL );
				}

				state = FIZZLED;
			} else if ( !killPhase ){
				KillTarget( physicsObj.GetAxis()[0] );
			}
		}
	}
}

/*
================
idSoulCubeMissile::GetSeekPos
================
*/
void idSoulCubeMissile::GetSeekPos( idVec3 &out ) {
	if ( returnPhase && owner.GetEntity() && owner.GetEntity()->IsType( idActor::Type ) ) {
		idActor *act = static_cast<idActor*>( owner.GetEntity() );
		out = act->GetEyePosition();
		return;
	}
	if ( destOrg != vec3_zero ) {
		out = destOrg;
		return;
	}
	idGuidedProjectile::GetSeekPos( out );
}


/*
================
idSoulCubeMissile::Event_ReturnToOwner
================
*/
void idSoulCubeMissile::ReturnToOwner() {
	speed *= 0.65f;
	killPhase = false;
	returnPhase = true;
	smokeFlyTime = 0;
}


/*
=================
idSoulCubeMissile::Launch
=================
*/
void idSoulCubeMissile::Launch( const idVec3 &start, const idVec3 &dir, const idVec3 &pushVelocity, const float timeSinceFire, const float launchPower, float dmgPower ) {
	idVec3		newStart;
	idVec3		offs;
	idEntity	*ownerEnt;

	// push it out a little
	newStart = start + dir * spawnArgs.GetFloat( "launchDist" );
	offs = spawnArgs.GetVector( "launchOffset", "0 0 -4" );
	newStart += offs;
	idGuidedProjectile::Launch( newStart, dir, pushVelocity, timeSinceFire, launchPower, dmgPower );
	if ( enemy.GetEntity() == NULL || !enemy.GetEntity()->IsType( idActor::Type ) ) {
		destOrg = start + dir * 256.0f;
	} else {
		destOrg.Zero();
	}
	physicsObj.SetClipMask( 0 ); // never collide.. think routine will decide when to detonate
	startingVelocity = spawnArgs.GetVector( "startingVelocity", "15 0 0" );
	endingVelocity = spawnArgs.GetVector( "endingVelocity", "1500 0 0" );
	accelTime = spawnArgs.GetFloat( "accelTime", "5" );
	physicsObj.SetLinearVelocity( startingVelocity.Length() * physicsObj.GetAxis()[2] );
	launchTime = gameLocal.time;
	killPhase = false;
	UpdateVisuals();

	ownerEnt = owner.GetEntity();
	if ( ownerEnt && ownerEnt->IsType( idPlayer::Type ) ) {
		static_cast<idPlayer *>( ownerEnt )->SetSoulCubeProjectile( this );
	}

}

//EXTRA FOR COOP

/*
================
idSoulCubeMissile::ClientPredictionThink
================
*/
void idSoulCubeMissile::ClientPredictionThink( void ) {
	idProjectile::ClientPredictionThink();
}

/*
================
idSoulCubeMissile::WriteToSnapshot
================
*/
void idSoulCubeMissile::WriteToSnapshot( idBitMsgDelta &msg ) const {
	idProjectile::WriteToSnapshot(msg);
}

/*
================
idSoulCubeMissile::ReadFromSnapshot
================
*/
void idSoulCubeMissile::ReadFromSnapshot( const idBitMsgDelta &msg ) {
	idProjectile::ReadFromSnapshot(msg);
}


/*
===============================================================================

idBFGProjectile

===============================================================================
*/
const idEventDef EV_RemoveBeams( "<removeBeams>", NULL );

CLASS_DECLARATION( idProjectile, idBFGProjectile )
	EVENT( EV_RemoveBeams,		idBFGProjectile::Event_RemoveBeams )
END_CLASS


/*
=================
idBFGProjectile::idBFGProjectile
=================
*/
idBFGProjectile::idBFGProjectile() {
	memset( &secondModel, 0, sizeof( secondModel ) );
	secondModelDefHandle = -1;
	nextDamageTime = 0;
}

/*
=================
idBFGProjectile::~idBFGProjectile
=================
*/
idBFGProjectile::~idBFGProjectile() {
	FreeBeams();

	if ( secondModelDefHandle >= 0 ) {
		gameRenderWorld->FreeEntityDef( secondModelDefHandle );
		secondModelDefHandle = -1;
	}
}

/*
================
idBFGProjectile::Spawn
================
*/
void idBFGProjectile::Spawn( void ) {
	beamTargets.Clear();
	memset( &secondModel, 0, sizeof( secondModel ) );
	secondModelDefHandle = -1;
	const char *temp = spawnArgs.GetString( "model_two" );
	if ( temp && *temp ) {
		secondModel.hModel = renderModelManager->FindModel( temp );
		secondModel.bounds = secondModel.hModel->Bounds( &secondModel );
		secondModel.shaderParms[ SHADERPARM_RED ] =
		secondModel.shaderParms[ SHADERPARM_GREEN ] =
		secondModel.shaderParms[ SHADERPARM_BLUE ] =
		secondModel.shaderParms[ SHADERPARM_ALPHA ] = 1.0f;
		secondModel.noSelfShadow = true;
		secondModel.noShadow = true;
	}
	nextDamageTime = 0;
	damageFreq = NULL;
	selfClientside = spawnArgs.GetBool( "self_clientside", "1" ); //added for Coop
}

/*
================
idBFGProjectile::Save
================
*/
void idBFGProjectile::Save( idSaveGame *savefile ) const {
	int i;

	savefile->WriteInt( beamTargets.Num() );
	for ( i = 0; i < beamTargets.Num(); i++ ) {
		beamTargets[i].target.Save( savefile );
		savefile->WriteRenderEntity( beamTargets[i].renderEntity );
		savefile->WriteInt( beamTargets[i].modelDefHandle );
	}

	savefile->WriteRenderEntity( secondModel );
	savefile->WriteInt( secondModelDefHandle );
	savefile->WriteInt( nextDamageTime );
	savefile->WriteString( damageFreq );
}

/*
================
idBFGProjectile::Restore
================
*/
void idBFGProjectile::Restore( idRestoreGame *savefile ) {
	int i, num;

	savefile->ReadInt( num );
	beamTargets.SetNum( num );
	for ( i = 0; i < num; i++ ) {
		beamTargets[i].target.Restore( savefile );
		savefile->ReadRenderEntity( beamTargets[i].renderEntity );
		savefile->ReadInt( beamTargets[i].modelDefHandle );

		if ( beamTargets[i].modelDefHandle >= 0 ) {
			beamTargets[i].modelDefHandle = gameRenderWorld->AddEntityDef( &beamTargets[i].renderEntity );
		}
	}

	savefile->ReadRenderEntity( secondModel );
	savefile->ReadInt( secondModelDefHandle );
	savefile->ReadInt( nextDamageTime );
	savefile->ReadString( damageFreq );

	if ( secondModelDefHandle >= 0 ) {
		secondModelDefHandle = gameRenderWorld->AddEntityDef( &secondModel );
	}
}

/*
=================
idBFGProjectile::FreeBeams
=================
*/
void idBFGProjectile::FreeBeams() {
	for ( int i = 0; i < beamTargets.Num(); i++ ) {
		if ( beamTargets[i].modelDefHandle >= 0 ) {
			gameRenderWorld->FreeEntityDef( beamTargets[i].modelDefHandle );
			beamTargets[i].modelDefHandle = -1;
		}
	}

	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( player ) {
		player->playerView.EnableBFGVision( false );
	}
}

void idBFGProjectile::DamageWithBeam( idEntity *target, const char *damage, float scale, int location ) {
	idVec3 dir = target->GetPhysics()->GetOrigin() - GetPhysics()->GetOrigin();
	dir.Normalize();
	idEntity *previous = damagingBeamTarget;
	damagingBeamTarget = target;
	target->Damage( this, owner.GetEntity(), dir, damage, scale, location );
	damagingBeamTarget = previous;
}

/*
================
idBFGProjectile::Think
================
*/
void idBFGProjectile::Think( void ) {
	if ( state == LAUNCHED ) {

		// Limit cosmetic contact traces in crowds; the existing damage timer
		// still decides independently which actor receives a damage tick.
		const bool pulse = gameLocal.time > nextDamageTime;
		const float tickScale = spawnArgs.GetFloat( "reprisal_bfg_beam_scale", "1" );
		const bool playerBFG = CoopScenery::Gore() && owner.GetEntity() && owner.GetEntity()->IsType( idPlayer::Type );
		const bool playerTethers = playerBFG &&
			(g_bloodEffects.GetBool() || g_decals.GetBool()) && damageFreq && !idStr::Icmp(damageFreq,"damage_bfgFreq");
		const int first = beamTargets.Num() ? ((gameLocal.time / BFG_DAMAGE_FREQUENCY) * 6) % beamTargets.Num() : 0;
		// update beam targets
		for ( int i = 0; i < beamTargets.Num(); i++ ) {
			if ( beamTargets[i].target.GetEntity() == NULL ) {
				continue;
			}
			idPlayer *player = ( beamTargets[i].target.GetEntity()->IsType( idPlayer::Type ) ) ? static_cast<idPlayer*>( beamTargets[i].target.GetEntity() ) : NULL;
			idVec3 org = beamTargets[i].target.GetEntity()->GetPhysics()->GetAbsBounds().GetCenter();
			beamTargets[i].renderEntity.origin = GetPhysics()->GetOrigin();
			beamTargets[i].renderEntity.shaderParms[ SHADERPARM_BEAM_END_X ] = org.x;
			beamTargets[i].renderEntity.shaderParms[ SHADERPARM_BEAM_END_Y ] = org.y;
			beamTargets[i].renderEntity.shaderParms[ SHADERPARM_BEAM_END_Z ] = org.z;
			beamTargets[i].renderEntity.shaderParms[ SHADERPARM_RED ] =
			beamTargets[i].renderEntity.shaderParms[ SHADERPARM_GREEN ] =
			beamTargets[i].renderEntity.shaderParms[ SHADERPARM_BLUE ] =
			beamTargets[i].renderEntity.shaderParms[ SHADERPARM_ALPHA ] = 1.0f;
			if ( pulse && (playerBFG || gameLocal.time > nextDamageTime) ) {
				bool bfgVision = true;
				if ( damageFreq && *(const char *)damageFreq && beamTargets[i].target.GetEntity() && beamTargets[i].target.GetEntity()->CanDamage( GetPhysics()->GetOrigin(), org ) ) {
					if ( playerTethers && (i + beamTargets.Num() - first) % beamTargets.Num() < 6 ) {
						corpseGore::AreaImpact( beamTargets[i].target.GetEntity(), GetPhysics()->GetOrigin(), org, corpseGore::BFG_BEAM_HIT, entityNumber, 16.0f );
					}
					DamageWithBeam( beamTargets[i].target.GetEntity(), damageFreq, tickScale * ( damagePower ? damagePower : 1.0f ), INVALID_JOINT );
				} else {
					beamTargets[i].renderEntity.shaderParms[ SHADERPARM_RED ] =
					beamTargets[i].renderEntity.shaderParms[ SHADERPARM_GREEN ] =
					beamTargets[i].renderEntity.shaderParms[ SHADERPARM_BLUE ] =
					beamTargets[i].renderEntity.shaderParms[ SHADERPARM_ALPHA ] = 0.0f;
					bfgVision = false;
				}
				if ( player ) {
					player->playerView.EnableBFGVision( bfgVision );
				}
				if ( !playerBFG ) nextDamageTime = gameLocal.time + BFG_DAMAGE_FREQUENCY;
			}
			gameRenderWorld->UpdateEntityDef( beamTargets[i].modelDefHandle, &beamTargets[i].renderEntity );
		}
		if ( pulse ) nextDamageTime = gameLocal.time + BFG_DAMAGE_FREQUENCY;

		if ( secondModelDefHandle >= 0 ) {
			secondModel.origin = GetPhysics()->GetOrigin();
			gameRenderWorld->UpdateEntityDef( secondModelDefHandle, &secondModel );
		}

		idAngles ang;

		ang.pitch = ( gameLocal.time & 4095 ) * 360.0f / -4096.0f;
		ang.yaw = ang.pitch;
		ang.roll = 0.0f;
		SetAngles( ang );

		ang.pitch = ( gameLocal.time & 2047 ) * 360.0f / -2048.0f;
		ang.yaw = ang.pitch;
		ang.roll = 0.0f;
		secondModel.axis = ang.ToMat3();

		UpdateVisuals();
	}

	idProjectile::Think();
}

/*
=================
idBFGProjectile::Launch
=================
*/
void idBFGProjectile::Launch( const idVec3 &start, const idVec3 &dir, const idVec3 &pushVelocity, const float timeSinceFire, const float power, const float dmgPower ) {
	idProjectile::Launch( start, dir, pushVelocity, 0.0f, power, dmgPower );

	// dmgPower * radius is the target acquisition area
	// acquisition should make sure that monsters are not dormant
	// which will cut down on hitting monsters not actively fighting
	// but saves on the traces making sure they are visible
	// damage is not applied until the projectile explodes

	idEntity *	ent;
	idEntity *	entityList[ MAX_GENTITIES ];
	int			numListedEntities;
	idBounds	bounds;
	idVec3		damagePoint;

	float radius;
	spawnArgs.GetFloat( "damageRadius", "512", radius );
	bounds = idBounds( GetPhysics()->GetOrigin() ).Expand( radius );

	float beamWidth = spawnArgs.GetFloat( "beam_WidthFly" );
	const char *skin = spawnArgs.GetString( "skin_beam" );

	memset( &secondModel, 0, sizeof( secondModel ) );
	secondModelDefHandle = -1;
	const char *temp = spawnArgs.GetString( "model_two" );
	if ( temp && *temp ) {
		secondModel.hModel = renderModelManager->FindModel( temp );
		secondModel.bounds = secondModel.hModel->Bounds( &secondModel );
		secondModel.shaderParms[ SHADERPARM_RED ] =
		secondModel.shaderParms[ SHADERPARM_GREEN ] =
		secondModel.shaderParms[ SHADERPARM_BLUE ] =
		secondModel.shaderParms[ SHADERPARM_ALPHA ] = 1.0f;
		secondModel.noSelfShadow = true;
		secondModel.noShadow = true;
		secondModel.origin = GetPhysics()->GetOrigin();
		secondModel.axis = GetPhysics()->GetAxis();
		secondModelDefHandle = gameRenderWorld->AddEntityDef( &secondModel );
	}

	idVec3 delta( 15.0f, 15.0f, 15.0f );
	//physicsObj.SetAngularExtrapolation( extrapolation_t(EXTRAPOLATION_LINEAR|EXTRAPOLATION_NOSTOP), gameLocal.time, 0, physicsObj.GetAxis().ToAngles(), delta, ang_zero );

	// get all entities touching the bounds
	numListedEntities = gameLocal.clip.EntitiesTouchingBounds( bounds, CONTENTS_BODY, entityList, MAX_GENTITIES );
	for ( int e = 0; e < numListedEntities; e++ ) {
		ent = entityList[ e ];
		assert( ent );

		if ( ent == this || ent == owner.GetEntity() || ent->IsHidden() || !ent->IsActive() || !ent->fl.takedamage || ent->health <= 0 || !ent->IsType( idActor::Type ) ) {
			continue;
		}

		if ( !ent->CanDamage( GetPhysics()->GetOrigin(), damagePoint ) ) {
			continue;
		}

		if ( ent->IsType( idPlayer::Type ) ) {
			idPlayer *player = static_cast<idPlayer*>( ent );
			player->playerView.EnableBFGVision( true );
		}

		beamTarget_t bt;
		memset( &bt.renderEntity, 0, sizeof( renderEntity_t ) );
		bt.renderEntity.origin = GetPhysics()->GetOrigin();
		bt.renderEntity.axis = GetPhysics()->GetAxis();
		bt.renderEntity.shaderParms[ SHADERPARM_BEAM_WIDTH ] = beamWidth;
		bt.renderEntity.shaderParms[ SHADERPARM_RED ] = 1.0f;
		bt.renderEntity.shaderParms[ SHADERPARM_GREEN ] = 1.0f;
		bt.renderEntity.shaderParms[ SHADERPARM_BLUE ] = 1.0f;
		bt.renderEntity.shaderParms[ SHADERPARM_ALPHA ] = 1.0f;
		bt.renderEntity.shaderParms[ SHADERPARM_DIVERSITY] = gameLocal.random.CRandomFloat() * 0.75;
		bt.renderEntity.hModel = renderModelManager->FindModel( "_beam" );
		bt.renderEntity.callback = NULL;
		bt.renderEntity.numJoints = 0;
		bt.renderEntity.joints = NULL;
		bt.renderEntity.bounds.Clear();
		bt.renderEntity.customSkin = declManager->FindSkin( skin );
		bt.target = ent;
		bt.modelDefHandle = gameRenderWorld->AddEntityDef( &bt.renderEntity );
		beamTargets.Append( bt );
	}
	if ( numListedEntities ) {
		StartSound( "snd_beam", SND_CHANNEL_BODY2, 0, false, NULL );
	}
	damageFreq = spawnArgs.GetString( "def_damageFreq" );
	nextDamageTime = gameLocal.time + BFG_DAMAGE_FREQUENCY;
	UpdateVisuals();
}

/*
================
idProjectile::Event_RemoveBeams
================
*/
void idBFGProjectile::Event_RemoveBeams() {
	FreeBeams();
	UpdateVisuals();
}

/*
================
idProjectile::Explode
================
*/
void idBFGProjectile::Explode( const trace_t &collision, idEntity *ignore ) {
	int			i;
	idVec3		dmgPoint;
	float		beamWidth;
	float		damageScale;
	const char *damage;
	idPlayer *	player;
	idEntity *	ownerEnt;

	ownerEnt = owner.GetEntity();
	if ( ownerEnt && ownerEnt->IsType( idPlayer::Type ) ) {
		player = static_cast< idPlayer * >( ownerEnt );
	} else {
		player = NULL;
	}

	idEntity *directBody = ignore && ignore->IsType( idAFAttachment::Type ) ? static_cast<idAFAttachment *>( ignore )->GetBody() : ignore;
	beamWidth = spawnArgs.GetFloat( "beam_WidthExplode" );
	damage = spawnArgs.GetString( "def_damage" );

	for ( i = 0; i < beamTargets.Num(); i++ ) {
		if ( ( beamTargets[i].target.GetEntity() == NULL ) || ( ownerEnt == NULL ) ) {
			continue;
		}

		if ( !beamTargets[i].target.GetEntity()->CanDamage( GetPhysics()->GetOrigin(), dmgPoint ) ) {
			continue;
		}

		beamTargets[i].renderEntity.shaderParms[SHADERPARM_BEAM_WIDTH] = beamWidth;

		// if the hit entity takes damage
		if ( damagePower ) {
			damageScale = damagePower;
		} else {
			damageScale = 1.0f;
		}

		// if the projectile owner is a player
		if ( player ) {
			// if the projectile hit an actor
			if ( beamTargets[i].target.GetEntity()->IsType( idActor::Type ) ) {
				player->SetLastHitTime( gameLocal.time );
				player->AddProjectileHits( 1 );
				damageScale *= player->PowerUpModifier( PROJECTILE_DAMAGE );
			}
		}

		if ( damage[0] && ( beamTargets[i].target.GetEntity()->entityNumber > gameLocal.numClients - 1 ) ) {
			if ( player && beamTargets[i].target.GetEntity() != directBody && !idStr::Icmp(damage, "damage_bfg") ) {
				PresentBlastImpact( beamTargets[i].target.GetEntity(), GetPhysics()->GetOrigin(), dmgPoint, 18.0f, true );
			}
			DamageWithBeam( beamTargets[i].target.GetEntity(), damage, damageScale,
				collision.c.id < 0 ? CLIPMODEL_ID_TO_JOINT_HANDLE( collision.c.id ) : INVALID_JOINT );
		}
	}

	if ( secondModelDefHandle >= 0 ) {
		gameRenderWorld->FreeEntityDef( secondModelDefHandle );
		secondModelDefHandle = -1;
	}

	if ( ignore == NULL ) {
		projectileFlags.noSplashDamage = true;
	}

	if ( !gameLocal.isClient ) {
		if ( ignore != NULL ) {
			PostEventMS( &EV_RemoveBeams, 750 );
		} else {
			PostEventMS( &EV_RemoveBeams, 0 );
		}
	}

	return idProjectile::Explode( collision, ignore );
}


/*
===============================================================================

	idDebris

===============================================================================
*/

CLASS_DECLARATION( idEntity, idDebris )
EVENT( EV_Explode,			idDebris::Event_Explode )
EVENT( EV_Fizzle,			idDebris::Event_Fizzle )
END_CLASS

/*
================
idDebris::Spawn
================
*/
void idDebris::Spawn( void ) {
	owner = NULL;
	smokeFly = NULL;
	smokeFlyTime = 0;
}

/*
================
idDebris::Create
================
*/
void idDebris::Create( idEntity *owner, const idVec3 &start, const idMat3 &axis ) {
	Unbind();
	GetPhysics()->SetOrigin( start );
	GetPhysics()->SetAxis( axis );
	GetPhysics()->SetContents( 0 );
	this->owner = owner;
	smokeFly = NULL;
	smokeFlyTime = 0;
	sndBounce = NULL;
	UpdateVisuals();
}

/*
=================
idDebris::idDebris
=================
*/
idDebris::idDebris( void ) {
	owner = NULL;
	smokeFly = NULL;
	smokeFlyTime = 0;
	sndBounce = NULL;
}

/*
=================
idDebris::~idDebris
=================
*/
idDebris::~idDebris( void ) {
	SpentCasings::ForgetCase( *this );
	if ( spawnArgs.GetBool( "reprisal_flesh_fragment" ) ) SpentCasings::ForgetFleshFlight( *this );
	if ( scaledFleshModel ) {
		FreeModelDef();
		renderEntity.hModel = NULL;
		renderModelManager->FreeModel( scaledFleshModel );
	}
}

void idDebris::ApplyFragmentScale() {
	if ( spawnArgs.GetBool( "reprisal_flesh_fragment" ) ) SpentCasings::TrackFleshFlight( *this );
	const float scale = spawnArgs.GetFloat( "reprisal_fragment_scale", "1" );
	if ( scale == 1.0f || scaledFleshModel || !renderEntity.hModel ||
	     (!spawnArgs.GetBool("reprisal_flesh_fragment") && !spawnArgs.GetBool("reprisal_vest_fragment")) ) return;
	scaledFleshModel = SpentCasings::CreateScaledModel( *renderEntity.hModel, scale );
	renderEntity.hModel = scaledFleshModel;
	renderEntity.bounds = scaledFleshModel->Bounds();
	UpdateVisuals();
}

/*
=================
idDebris::Save
=================
*/
void idDebris::Save( idSaveGame *savefile ) const {
	owner.Save( savefile );

	savefile->WriteStaticObject( physicsObj );

	savefile->WriteParticle( smokeFly );
	savefile->WriteInt( smokeFlyTime );
	savefile->WriteSoundShader( sndBounce );
}

/*
=================
idDebris::Restore
=================
*/
void idDebris::Restore( idRestoreGame *savefile ) {
	if ( spawnArgs.GetBool("rp_spent_case") || spawnArgs.GetBool("reprisal_live_case") ) SpentCasings::TrackCase( *this );
	owner.Restore( savefile );

	savefile->ReadStaticObject( physicsObj );
	RestorePhysics( &physicsObj );

	savefile->ReadParticle( smokeFly );
	savefile->ReadInt( smokeFlyTime );
	savefile->ReadSoundShader( sndBounce );
	// In-flight fragments in older saves recorded a retail model path. Settled
	// fragments already use the stable indices in the SpentCasings model table.
	if ( spawnArgs.GetBool( "reprisal_flesh_fragment" ) ) {
		static const struct {
			const char *path;
			SpentCasings::fleshModel_t kind;
		} legacy[] = {
			{ "models/gibs/rup_arm_pork.lwo", SpentCasings::ARM_CHIP },
			{ "models/gibs/rup2_leg_pork.lwo", SpentCasings::SMALL_CHIP },
			{ "models/gibs/rup_leg_pork.lwo", SpentCasings::LEG_CHIP }
		};
		for ( const auto &entry : legacy ) {
			if ( idStr::IcmpPath( spawnArgs.GetString( "model" ), entry.path ) ) continue;
			const char *newModel = SpentCasings::FleshModel( entry.kind );
			spawnArgs.Set( "model", newModel );
			SetModel( newModel );
			break;
		}
	}
	ApplyFragmentScale();
}

/*
=================
idDebris::Launch
=================
*/
void idDebris::Launch( void ) {
	float		fuse;
	idVec3		velocity;
	idAngles	angular_velocity;
	float		linear_friction;
	float		angular_friction;
	float		contact_friction;
	float		bounce;
	float		mass;
	float		gravity;
	idVec3		gravVec;
	bool		randomVelocity;
	idMat3		axis;

	renderEntity.shaderParms[ SHADERPARM_TIMEOFFSET ] = -MS2SEC( gameLocal.time );

	spawnArgs.GetVector( "velocity", "0 0 0", velocity );
	spawnArgs.GetAngles( "angular_velocity", "0 0 0", angular_velocity );

	linear_friction		= spawnArgs.GetFloat( "linear_friction" );
	angular_friction	= spawnArgs.GetFloat( "angular_friction" );
	contact_friction	= spawnArgs.GetFloat( "contact_friction" );
	bounce				= spawnArgs.GetFloat( "bounce" );
	mass				= spawnArgs.GetFloat( "mass" );
	gravity				= spawnArgs.GetFloat( "gravity" );
	fuse				= spawnArgs.GetFloat( "fuse" );
	randomVelocity		= spawnArgs.GetBool ( "random_velocity" );

	if ( mass <= 0 ) {
		gameLocal.Error( "Invalid mass on '%s'\n", GetEntityDefName() );
	}

	if ( randomVelocity ) {
		velocity.x *= gameLocal.random.RandomFloat() + 0.5f;
		velocity.y *= gameLocal.random.RandomFloat() + 0.5f;
		velocity.z *= gameLocal.random.RandomFloat() + 0.5f;
	}

	if ( health ) {
		fl.takedamage = true;
	}

	gravVec = gameLocal.GetGravity();
	gravVec.NormalizeFast();
	axis = GetPhysics()->GetAxis();

	Unbind();

	physicsObj.SetSelf( this );

	// check if a clip model is set
	const char *clipModelName;
	idTraceModel trm;
	spawnArgs.GetString( "clipmodel", "", &clipModelName );
	if ( !clipModelName[0] ) {
		clipModelName = spawnArgs.GetString( "model" );		// use the visual model
	}

	// load the trace model
	ApplyFragmentScale();
	if ( spawnArgs.GetBool("reprisal_pinky_scrap") || spawnArgs.GetBool("reprisal_vest_fragment") ||
	     spawnArgs.GetBool( "reprisal_flesh_fragment" ) || !collisionModelManager->TrmFromModel( clipModelName, trm ) ) {
		// Irregular fragments bounce on a small box around their visible mesh.
		physicsObj.SetClipBox( renderEntity.bounds, 1.0f );
	} else {
		physicsObj.SetClipModel( new idClipModel( trm ), 1.0f );
	}

	physicsObj.GetClipModel()->SetOwner( owner.GetEntity() );
	physicsObj.SetMass( mass );
	physicsObj.SetFriction( linear_friction, angular_friction, contact_friction );
	if ( contact_friction == 0.0f ) {
		physicsObj.NoContact();
	}
	physicsObj.SetBouncyness( bounce );
	physicsObj.SetGravity( gravVec * gravity );
	physicsObj.SetContents( 0 );
	physicsObj.SetClipMask( MASK_SOLID | CONTENTS_MOVEABLECLIP );
	physicsObj.SetLinearVelocity( axis[ 0 ] * velocity[ 0 ] + axis[ 1 ] * velocity[ 1 ] + axis[ 2 ] * velocity[ 2 ] );
	physicsObj.SetAngularVelocity( angular_velocity.ToAngularVelocity() * axis );
	physicsObj.SetOrigin( GetPhysics()->GetOrigin() );
	physicsObj.SetAxis( axis );
	SetPhysics( &physicsObj );

	if ( !gameLocal.isClient  || this->clientsideNode.InList()  ) {
		if ( fuse <= 0 ) {
			// run physics for 1 second
			RunPhysics();

			if (gameLocal.isClient) {
				CS_PostEventMS( &EV_Remove, 0 );
			} else {
				PostEventMS( &EV_Remove, 0 );
			}

		} else if ( spawnArgs.GetBool( "detonate_on_fuse" ) ) {
			if ( fuse < 0.0f ) {
				fuse = 0.0f;
			}
			RunPhysics();

			if (gameLocal.isClient) {
				CS_PostEventSec( &EV_Explode, fuse );
			} else {
				PostEventSec( &EV_Explode, fuse );
			}
		} else {
			if ( fuse < 0.0f ) {
				fuse = 0.0f;
			}

			if (gameLocal.isClient) {
				CS_PostEventSec( &EV_Fizzle, fuse );
			} else {
				PostEventSec( &EV_Fizzle, fuse );
			}
		}
	}

	StartSound( "snd_fly", SND_CHANNEL_BODY, 0, false, NULL );

	smokeFly = NULL;
	smokeFlyTime = 0;
	const char *smokeName = spawnArgs.GetString( "smoke_fly" );
	if ( *smokeName != '\0' ) {
		smokeFly = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, smokeName ) );

		if (gameLocal.isClient && this->clientsideNode.InList()) {
			smokeFlyTime = gameLocal.realClientTime;
		} else {
			smokeFlyTime = gameLocal.time;
		}

		gameLocal.smokeParticles->EmitSmoke( smokeFly, smokeFlyTime, gameLocal.random.CRandomFloat(), GetPhysics()->GetOrigin(), GetPhysics()->GetAxis() );
	}

	const char *sndName = spawnArgs.GetString( "snd_bounce" );
	if ( *sndName != '\0' ) {
		sndBounce = declManager->FindSound( sndName );
	}

	UpdateVisuals();
}

/*
================
idDebris::Think
================
*/
void idDebris::Think( void ) {
	corpseGore::SmolderScrap(*this);

	// run physics
	RunPhysics();
	Present();

	if ( smokeFly && smokeFlyTime ) {
		if ( !gameLocal.smokeParticles->EmitSmoke( smokeFly, smokeFlyTime, gameLocal.random.CRandomFloat(), GetPhysics()->GetOrigin(), GetPhysics()->GetAxis() ) ) {
			smokeFlyTime = 0;
		}
	}
}

/*
================
idDebris::ClientPredictionThink
================
*/
void idDebris::ClientPredictionThink( void ) {

	// run physics
	RunPhysics();
	Present();

	if ( smokeFly && smokeFlyTime ) {
		if ( !gameLocal.smokeParticles->EmitSmoke( smokeFly, smokeFlyTime, gameLocal.random.CRandomFloat(), GetPhysics()->GetOrigin(), GetPhysics()->GetAxis()) ) {
			smokeFlyTime = 0;
		}
	}
}

/*
================
idDebris::Killed
================
*/
void idDebris::Killed( idEntity *inflictor, idEntity *attacker, int damage, const idVec3 &dir, int location ) {
	if ( spawnArgs.GetBool( "detonate_on_death" ) ) {
		Explode();
	} else {
		Fizzle();
	}
}

/*
=================
idDebris::Collide
=================
*/
bool idDebris::Collide( const trace_t &collision, const idVec3 &velocity ) {
	const float speed=-(velocity*collision.c.normal);
	if ( spawnArgs.GetBool("reprisal_live_case") && speed>27.f && !gameLocal.isMultiplayer ) {
		// First hard landing only. A shared limiter avoids a chorus of identical
		// impacts when a burst lands together or both guns eject in one tick.
		spawnArgs.Delete("reprisal_live_case");
		sndBounce=NULL;
		const int type=collision.c.material?collision.c.material->GetSurfaceType():SURFTYPE_NONE;
		idPlayer *p=gameLocal.GetLocalPlayer();
		if ( p && type!=SURFTYPE_LIQUID && type!=SURFTYPE_FLESH && gameLocal.time>=p->spawnArgs.GetInt("reprisal_case_next") && !cvarSystem->GetCVarBool("s_noSound") ) {
			const char *sound=(type==SURFTYPE_METAL || type==SURFTYPE_RICOCHET || type==SURFTYPE_GLASS)?"reprisal_metal":
				(type==SURFTYPE_CARDBOARD || type==SURFTYPE_WOOD || type==SURFTYPE_PLASTIC)?"reprisal_dull":"reprisal_hard";
			p->spawnArgs.SetInt("reprisal_case_next",gameLocal.time+78);
			StartSoundShader(declManager->FindSound(sound),SND_CHANNEL_BODY,0,false,NULL);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Case impact %s speed %.0f\n",sound,speed);
		}
	}
	if ( speed>48.f && gameLocal.world && g_goreExtras.GetBool() ) {
		const int cue=spawnArgs.GetInt("reprisal_debris_audio","-1");
		if ( cue>=0 || spawnArgs.GetBool("reprisal_vest_fragment") ) {
			if ( !spawnArgs.GetBool("reprisal_debris_hit") ) {
				gameLocal.world->ImpactCue(collision.c.point,cue<0?idWorldspawn::ARMOR_CONTACT:cue,speed);
				spawnArgs.SetBool("reprisal_debris_hit",true);
			}
		}
	}
	if ( spawnArgs.GetBool( "reprisal_fragment_wet" ) && gameLocal.world && -(velocity * collision.c.normal) > 45.0f &&
	     gameLocal.world->StainPieceImpact( collision.c, velocity, physicsObj.GetGravityNormal(), entityNumber ) ) {
		spawnArgs.Delete( "reprisal_fragment_wet" );
	}
	if ( sndBounce != NULL ) {
		StartSoundShader( sndBounce, SND_CHANNEL_BODY, 0, false, NULL );
	}
	sndBounce = NULL;
	return false;
}


/*
================
idDebris::Fizzle
================
*/
void idDebris::Fizzle( void ) {
	if ( IsHidden() ) {
		// already exploded
		return;
	}

	StopSound( SND_CHANNEL_ANY, false );
	StartSound( "snd_fizzle", SND_CHANNEL_BODY, 0, false, NULL );

	// fizzle FX
	const char *smokeName = spawnArgs.GetString( "smoke_fuse" );
	if ( *smokeName != '\0' ) {
		smokeFly = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, smokeName ) );
		smokeFlyTime = gameLocal.time;
		gameLocal.smokeParticles->EmitSmoke( smokeFly, smokeFlyTime, gameLocal.random.CRandomFloat(), GetPhysics()->GetOrigin(), GetPhysics()->GetAxis() );
	}

	fl.takedamage = false;
	physicsObj.SetContents( 0 );
	physicsObj.PutToRest();

	Hide();

	if ( gameLocal.isClient ) {
		if (this->clientsideNode.InList()) {
			CancelEvents( &EV_Fizzle );
			CS_PostEventMS( &EV_Remove, 0 );
		}
		return;
	}

	CancelEvents( &EV_Fizzle );
	PostEventMS( &EV_Remove, 0 );
}

/*
================
idDebris::Explode
================
*/
void idDebris::Explode( void ) {
	if ( IsHidden() ) {
		// already exploded
		return;
	}

	StopSound( SND_CHANNEL_ANY, false );
	StartSound( "snd_explode", SND_CHANNEL_BODY, 0, false, NULL );

	Hide();

	// these must not be "live forever" particle systems
	smokeFly = NULL;
	smokeFlyTime = 0;
	const char *smokeName = spawnArgs.GetString( "smoke_detonate" );
	if ( *smokeName != '\0' ) {
		smokeFly = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, smokeName ) );
		smokeFlyTime = gameLocal.time;
		gameLocal.smokeParticles->EmitSmoke( smokeFly, smokeFlyTime, gameLocal.random.CRandomFloat(), GetPhysics()->GetOrigin(), GetPhysics()->GetAxis() );
	}

	fl.takedamage = false;
	physicsObj.SetContents( 0 );
	physicsObj.PutToRest();

	if ( gameLocal.isClient ) {
		if (this->clientsideNode.InList()) {
			CancelEvents( &EV_Explode );
			CS_PostEventMS( &EV_Remove, 0 );
		}

		return;
	}


	CancelEvents( &EV_Explode );
	PostEventMS( &EV_Remove, 0 );
}

/*
================
idDebris::Event_Explode
================
*/
void idDebris::Event_Explode( void ) {
	if ( SpentCasings::FinishFlight( *this ) ) Explode();
	else PostEventMS( &EV_Explode, 250 );
}

/*
================
idDebris::Event_Fizzle
================
*/
void idDebris::Event_Fizzle( void ) {
	if ( SpentCasings::FinishFlight( *this ) ) Fizzle();
	else PostEventMS( &EV_Fizzle, 250 );
}
