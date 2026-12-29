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
#include "framework/FileSystem.h"
#include "idlib/geometry/JointTransform.h"

#include "gamesys/SysCvar.h"
#include "script/Script_Thread.h"

#include "WorldSpawn.h"
#include "ai/AI.h"
#include "Misc.h"
#include "Mover.h"
#include "Light.h"
#include "SmokeParticles.h"
#include "Player.h"
#include "AFEntity.h"
#include "SpentCasings.h"
#include "renderer/ModelManager.h"
#include "CorpseGore.h"
#include "Moveable.h"

/*
================
idWorldspawn

Worldspawn class.  Each map has one worldspawn which handles global spawnargs.
Every map should have exactly one worldspawn.
================
*/
static const idEventDef EV_Smolder( "<reprisalSmolder>", "evdd" );
static const idEventDef EV_CharredPool( "<reprisalCharredPool>", "ed" );
static const idEventDef EV_PipeVent( "<reprisalPipeVent>", "vvd" );
static const idEventDef EV_PhaseSmoke( "<reprisalPhaseSmoke>", "evd" );
static const idEventDef EV_BurnRemains( "<reprisalBurnRemains>", "e" );

CLASS_DECLARATION( idEntity, idWorldspawn )
	EVENT( EV_Smolder, idWorldspawn::Event_Smolder )
	EVENT( EV_CharredPool, idWorldspawn::Event_CharredPool )
	EVENT( EV_PipeVent, idWorldspawn::Event_Vent )
	EVENT( EV_PhaseSmoke, idWorldspawn::Event_PhaseSmoke )
	EVENT( EV_BurnRemains, idWorldspawn::Event_BurnRemains )
	EVENT( EV_Remove,				idWorldspawn::Event_Remove )
	EVENT( EV_SafeRemove,			idWorldspawn::Event_Remove )
END_CLASS

namespace {
	// Append only. The first two indices are already stored in existing saves.
	enum { IMPACT_BULLET, IMPACT_GLASS, IMPACT_PHASE, IMPACT_MIRROR, NUM_IMPACTS };
	const char *const bulletMaterials[NUM_IMPACTS] = {
		"textures/decals/bulleth02", "textures/decals/testbulletglass1", "models/reprisal/modules/epd_scorch",
		"reprisal/washroom/fracture"
	};
}

#include "Ballistics.inl"
#include "FieldEffects.inl"
#include "UtilityZones.inl"

static void PrecacheImpactMedia() {
	CacheBallistics();
	if ( !gameLocal.isMultiplayer ) {
		// Avoid parsing the first reflected report or post-shot plume during combat.
		static const char *const reports[]={"reprisal_room","reprisal_hall","reprisal_outdoor"};
		for ( const char *report : reports )
			declManager->FindSound(report);
		if ( g_decals.GetBool() ) declManager->FindMaterial("models/reprisal/trace/wear");
		declManager->FindType(DECL_PARTICLE,"reprisal_barrel_vapour",false);
		declManager->FindType( DECL_PARTICLE, "reprisal_phase_sparks", false );
		declManager->FindType( DECL_PARTICLE, "reprisal_phase_smoke", false );
	}
	if ( !gameLocal.isMultiplayer && g_decals.GetBool() ) declManager->FindMaterial( bulletMaterials[IMPACT_PHASE] );
	if ( gameLocal.isMultiplayer || !g_bloodEffects.GetBool() ) return;
	idWorldspawn::CacheAftermath();
	// Preload the local Delta Labs ragdoll and its skin on level load/restore.
	if ( gameEdit ) {
		gameEdit->ANIM_GetModelFromEntityDef("env_ragdoll_skeleton2");
		gameEdit->ANIM_GetAnimFromEntityDef("env_ragdoll_skeleton2","af_pose");
		declManager->FindSkin("skins/monsters/skeleton/skragdoll2",false);
	}
	// Load the fragment geometry and its reference volumes before the first kill.
	for ( int i = 0; i < SpentCasings::FLESH_MODEL_COUNT; ++i ) {
		SpentCasings::FleshVolume( static_cast<SpentCasings::fleshModel_t>( i ) );
	}
	const char *const particles[] = {
		"rp_falling_embers", "rp_wide_mist", "reprisal_cooling_coals", "reprisal_fragment_fire", "reprisal_dragon_burn", "reprisal_dragon_smolder",
		"remake_blood_hit", "remake_blood_pellet", "remake_blood_shotgun", "remake_blood_jet",
		"reprisal_stump_stream", "reprisal_stump_side_stream", "reprisal_stump_tail", "reprisal_stump_drip", "reprisal_chest_puncture", "reprisal_chest_rupture", "reprisal_blood_ribbon",
		"reprisal_blast_plume", "reprisal_blast_stream", "reprisal_flesh_burst",
		"remake_blood_arc", "remake_blood_blast", "reprisal_blood_chaingun", "remake_blood_sever", "remake_blood_trail", "reprisal_remains_wisp"
	};
	for ( const char *particle : particles ) declManager->FindType( DECL_PARTICLE, particle, false );
	if ( !g_decals.GetBool() ) return;
	const char *const materials[] = { "models/remake/gore/world_spray",
		"models/reprisal/gore/damp_spray", "models/reprisal/gore/damp_smear", "models/reprisal/gore/damp_drops",
		"models/reprisal/gore/damp_fan", "models/reprisal/gore/damp_skid", "models/reprisal/gore/damp_pool", "models/remake/gore/world_smear", "models/remake/gore/world_drops",
		"models/remake/gore/shot_fan", "models/remake/gore/impact_skid", "models/remake/gore/settled_pool", "models/reprisal/gore/chest_seep", "models/remake/gore/charred_pool", "models/remake/gore/trite_ichor", "models/remake/gore/impact_blood" };
	for ( const char *material : materials ) declManager->FindMaterial( material );
	declManager->FindMaterial( "textures/decals/handprint01" );
	declManager->FindMaterial( "textures/decals/handprint02" );
}

/*
================
idWorldspawn::Spawn
================
*/
void idWorldspawn::Spawn( void ) {
	idStr				scriptname;
	idThread			*thread;
	const function_t	*func;
	const idKeyValue	*kv;

	assert( gameLocal.world == NULL );
	gameLocal.world = this;
	PrecacheImpactMedia();
	bootPrintCount = lastWetUntil = 0;

	g_gravity.SetFloat( spawnArgs.GetFloat( "gravity", va( "%f", DEFAULT_GRAVITY ) ) );

	// Campaign movement keeps fatigue enabled on every map.
	if ( gameLocal.isMultiplayer && spawnArgs.GetBool( "no_stamina" ) ) {
		pm_stamina.SetFloat( 0.0f );
	}

	// load script
	scriptname = gameLocal.GetMapName();
	scriptname.SetFileExtension( ".script" );
	if ( fileSystem->ReadFile( scriptname, NULL, NULL ) > 0 ) {
		gameLocal.program.CompileFile( scriptname );

		// call the main function by default
		func = gameLocal.program.FindFunction( "main" );
		if ( func != NULL ) {
			thread = new idThread( func );
			thread->DelayedStart( 0 );
		}
	}

	// call any functions specified in worldspawn
	kv = spawnArgs.MatchPrefix( "call" );
	while( kv != NULL ) {
		func = gameLocal.program.FindFunction( kv->GetValue() );
		if ( func == NULL ) {
			gameLocal.Error( "Function '%s' not found in script for '%s' key on worldspawn", kv->GetValue().c_str(), kv->GetKey().c_str() );
		}

		thread = new idThread( func );
		thread->DelayedStart( 0 );
		kv = spawnArgs.MatchPrefix( "call", kv );
	}
}

namespace {
	int BloodCell( float coordinate ) {
		return static_cast<int>( idMath::Floor( coordinate / 96.0f ) );
	}

	int BloodCellKey( int x, int y ) {
		return x * 31 + y * 127;
	}

	int BulletCell( float x ) { return static_cast<int>( idMath::Floor( x / 16.0f ) ); }
	int BulletKey( int x, int y, int z, int entity ) { return x * 31 + y * 127 + z * 521 + entity; }
}

void idWorldspawn::WriteMark( idSaveGame *file, const SurfaceMark &mark ) {
	mark.surface.Save( file );
	file->WriteVec3( mark.point );
	file->WriteVec3( mark.normal );
	file->WriteFloat( mark.size );
	file->WriteFloat( mark.angle );
	file->WriteInt( mark.sprite );
}

void idWorldspawn::ReadMark( idRestoreGame *file, SurfaceMark &mark ) {
	mark.surface.Restore( file );
	file->ReadVec3( mark.point );
	file->ReadVec3( mark.normal );
	file->ReadFloat( mark.size );
	file->ReadFloat( mark.angle );
	file->ReadInt( mark.sprite );
}

/*
=================
idWorldspawn::Save
=================
*/
void idWorldspawn::Save( idSaveGame *savefile ) const {
	savefile->WriteInt( bloodMarks.Num() );
	for ( int i = 0; i < bloodMarks.Num(); ++i ) {
		const BloodMark &mark = bloodMarks[i];
		WriteMark( savefile, mark );
		savefile->WriteInt( mark.wetUntil );
	}
	SpentCasings::Save( savefile );
	savefile->WriteInt( bulletHoles.Num() );
	for ( int i = 0; i < bulletHoles.Num(); ++i ) WriteMark( savefile, bulletHoles[i] );
}

/*
=================
idWorldspawn::Restore
=================
*/
void idWorldspawn::Restore( idRestoreGame *savefile ) {
	assert( gameLocal.world == this );
	PrecacheImpactMedia();
	bloodMarks.Clear();
	bloodMarkCells.Clear();
	bloodWorldCells.Clear();
	bootPrintCount = lastWetUntil = 0;
	if ( savefile->GetInternalSavegameVersion() >= 5 ) {
		int count;
		savefile->ReadInt( count );
		const bool withBoots = savefile->GetInternalSavegameVersion() >= 7;
		if ( count < 0 || count > MAX_BLOOD_MARKS + ( withBoots ? MAX_BOOT_PRINTS : 0 ) ) savefile->Error( "Invalid world blood mark count" );
		bloodMarks.SetNum( count );
		for ( int i = 0; i < count; ++i ) {
			BloodMark &mark = bloodMarks[i];
			ReadMark( savefile, mark );
			mark.wetUntil = 0;
			if ( withBoots ) savefile->ReadInt( mark.wetUntil );
			if ( mark.sprite < 0 || mark.sprite >= ( withBoots ? NUM_BLOOD_SPRITES : FIRST_BOOT ) || !( mark.size > 0 && mark.size <= (mark.sprite==BLOOD_FAN ? 156.0f : 96.0f) ) ) {
				savefile->Error( "Invalid world blood projection" );
			}
			if ( IsBootPrint( mark.sprite ) ) ++bootPrintCount;
		}
		if ( bootPrintCount > MAX_BOOT_PRINTS || GetWorldBloodCount() > MAX_BLOOD_MARKS ) savefile->Error( "Invalid world blood budgets" );
	}
	SpentCasings::Restore( savefile );
	bulletHoles.Clear();
	bulletCells.Clear();
	if ( savefile->GetInternalSavegameVersion() >= 9 ) {
		int count;
		savefile->ReadInt( count );
		if ( count < 0 || count > MAX_BULLET_HOLES ) savefile->Error( "Invalid bullet hole count" );
		bulletHoles.SetNum( count );
		for ( int i = 0; i < count; ++i ) {
			SurfaceMark &mark = bulletHoles[i];
			ReadMark( savefile, mark );
			if ( mark.sprite < 0 || mark.sprite >= NUM_IMPACTS || !( mark.size > 0 && mark.size <= 96 ) ) savefile->Error( "Invalid impact mark" );
		}
	}

	g_gravity.SetFloat( spawnArgs.GetFloat( "gravity", va( "%f", DEFAULT_GRAVITY ) ) );

	// Campaign movement keeps fatigue enabled on every map.
	if ( gameLocal.isMultiplayer && spawnArgs.GetBool( "no_stamina" ) ) {
		pm_stamina.SetFloat( 0.0f );
	}
}

/*
================
idWorldspawn::~idWorldspawn
================
*/
idWorldspawn::~idWorldspawn() {
	if ( fxPending ) TickBallistics(true);
	ClearAftermath();
	if ( stuck.Num() ) UpdateBloodPieces(true);
	if ( gameLocal.world == this ) {
		SpentCasings::Clear();
		gameLocal.world = NULL;
	}
}

/*
================
idWorldspawn::Event_Remove
================
*/
void idWorldspawn::Event_Remove( void ) {
	gameLocal.Error( "Tried to remove world" );
}

namespace {
	const char *const bloodSprites[] = {
		"models/remake/gore/world_spray", "models/remake/gore/world_smear", "models/remake/gore/world_drops"
	};
}

void idWorldspawn::ProjectBlood( const BloodMark &mark ) {
	if ( mark.sprite >= FIRST_CLAW ) {
		const int step=mark.sprite-FIRST_CLAW;
		ProjectMark(mark,va("models/reprisal/trace/claw_%d",step/2),.36f,.5f,1.25f,idRenderWorld::PERMANENT_DECAL,(step&1)!=0);
		return;
	}
	if ( mark.sprite >= WALL_LEFT_PALM ) {
		const bool drag = mark.sprite >= WALL_LEFT_DRAG;
		const bool right = mark.sprite == WALL_RIGHT_PALM || mark.sprite == WALL_RIGHT_DRAG;
		ProjectMark( mark, drag ? "textures/decals/handprint02" : "textures/decals/handprint01",
		             0.5f, drag ? 0.64f : 0.5f, 0.65f, idRenderWorld::PERMANENT_DECAL, right );
		return;
	}
	const bool boot = IsBootPrint( mark.sprite );
	const int bootIndex = mark.sprite - FIRST_BOOT;
	const char *shader;
	if ( boot ) shader = va( "models/remake/gore/boot_%s_%d", ( bootIndex & 1 ) ? "right" : "left", bootIndex / 2 );
	else if ( mark.sprite == BLOOD_FAN ) shader = "models/remake/gore/shot_fan";
	else if ( mark.sprite == CRAWL_LEFT_PALM ) shader = "textures/decals/handprint01";
	else if ( mark.sprite == CRAWL_RIGHT_PALM ) shader = "textures/decals/handprint02";
	else if ( mark.sprite == BLOOD_SKID || mark.sprite == CRAWL_DRAG ) shader = "models/remake/gore/impact_skid";
	else if ( mark.sprite == BLOOD_POOL ) shader = "models/remake/gore/settled_pool";
	else if ( mark.sprite == CHARRED_POOL ) shader = "models/remake/gore/charred_pool";
	else if ( mark.sprite == BLOOD_TRITE ) shader = "models/remake/gore/trite_ichor";
	else if ( mark.sprite == OIL_DROP || mark.sprite == OIL_SKID ) shader = "models/reprisal/pinky/oil";
	else shader = bloodSprites[mark.sprite];
	const float halfHeight = mark.sprite == OIL_SKID ? 0.18f : (mark.sprite == BLOOD_SKID || mark.sprite == CRAWL_DRAG) ? 0.24f : ( mark.sprite == 1 ? 0.32f : 0.5f );
	ProjectMark( mark, shader, boot ? 0.25f : 0.5f, halfHeight, 1.25f );
	// A temporary glint shares the original winding and expires in the
	// renderer. The dark base never gets reprojected while the mark ages.
	// Use the original save's wet clock to avoid freshening old blood.
	if ( !g_goreExtras.GetBool() || !g_decals.GetBool() || g_goreQuality.GetInteger()<1 || !mark.wetUntil ) return;
	const bool pool=mark.sprite==BLOOD_POOL;
	if ( !pool && mark.sprite>=3 && mark.sprite!=BLOOD_SKID && mark.sprite!=BLOOD_FAN ) return;
	const int born=mark.wetUntil-(pool?3:1)*WET_TIME;
	if ( born<0 || born>gameLocal.time || gameLocal.time-born>=(pool?90000:45000) ) return;
	const int load=GorePressure();
	if ( load>=3 || (!pool && load>=2) ) return;
	const char *glint=pool?"pool":mark.sprite==BLOOD_FAN?"fan":mark.sprite==BLOOD_SKID?"skid":
		mark.sprite==0?"spray":mark.sprite==1?"smear":"drops";
	// Keep the expensive fading set finite at a constant firing rate.
	const char *budget=pool ? "reprisal_gloss_pool":"reprisal_gloss_tick";
	const int interval=(pool?680:305)*(g_goreQuality.GetInteger()==1?2:1)*(load+1);
	if ( born-spawnArgs.GetInt(budget,"-90000")<interval ) return;
	spawnArgs.SetInt(budget,born);
	ProjectMark(mark,va("models/reprisal/gore/damp_%s",glint),.5f,halfHeight,1.25f,born);
}

void idWorldspawn::ProjectMark( const SurfaceMark &mark, const char *shader, float halfWidth, float halfHeight, float depth, int startTime, bool mirror ) const {
	idEntity *surface = mark.surface.GetEntity();
	if ( !surface || ( surface != this && surface->GetModelDefHandle() < 0 ) ) return;
	idVec3 center = mark.point, into = -mark.normal;
	idVec3 left, down;
	into.NormalVectors( left, down );
	float s, c;
	idMath::SinCos( mark.angle, s, c );
	idVec3 u = ( left * c - down * s ) * ( mark.size * halfWidth );
	idVec3 v = ( left * -s - down * c ) * ( mark.size * halfHeight );
	if ( surface != this ) {
		const renderEntity_t &entity = *surface->GetRenderEntity();
		center = entity.origin + center * entity.axis;
		into *= entity.axis;
		u *= entity.axis;
		v *= entity.axis;
	}
	// A shallow volume clips the mark to the contacted face, even around thin walls.
	const idVec3 front = center - depth * into, back = center + depth * into;
	idFixedWinding winding;
	const float s0 = mirror ? 1.0f : 0.0f, s1 = 1.0f - s0;
	winding += idVec5( back + u + v, idVec2( s1, 1 ) );
	winding += idVec5( back - u + v, idVec2( s0, 1 ) );
	winding += idVec5( back - u - v, idVec2( s0, 0 ) );
	winding += idVec5( back + u - v, idVec2( s1, 0 ) );
	const idMaterial *material = declManager->FindMaterial( shader );
	if ( surface == this ) {
		gameRenderWorld->ProjectDecalOntoWorld( winding, front, true, depth * 0.5f, material, startTime );
	} else {
		gameRenderWorld->ProjectDecal( surface->GetModelDefHandle(), winding, front, true, depth * 0.5f, material, startTime );
	}
}

void idWorldspawn::IndexBlood( int index ) {
	const BloodMark &mark = bloodMarks[index];
	idEntity *surface = mark.surface.GetEntity();
	if ( !surface ) return;
	const int key = BloodCellKey( BloodCell( mark.point.x ), BloodCell( mark.point.y ) );
	bloodMarkCells.Add( key, index );
	const renderEntity_t *entity = surface->GetRenderEntity();
	const idVec3 point = surface == this ? mark.point : entity->origin + mark.point * entity->axis;
	bloodWorldCells.Add( BloodCellKey( BloodCell( point.x ), BloodCell( point.y ) ), index );
	lastWetUntil = Max( lastWetUntil, mark.wetUntil );
}

template<class Mark>
static void DropMissingSurfaces( idList<Mark> &marks ) {
	int kept = 0;
	for ( int i = 0; i < marks.Num(); ++i ) {
		if ( !marks[i].surface.GetEntity() ) continue;
		if ( kept != i ) marks[kept] = marks[i];
		++kept;
	}
	marks.SetNum( kept, false );
}

void idWorldspawn::RefreshSurfaceMarks( bool reproject ) {
	if(!reproject && spawnArgs.FindKey("rp_zones")) {
		if(gameLocal.time>=spawnArgs.GetInt("rp_zones")) spawnArgs.Delete("rp_zones");
		else {
			UtilityTick(*this);
			if(gameLocal.time<spawnArgs.GetInt("rp_env_end0") && !g_skipFX.GetBool() &&
			   gameLocal.time>=spawnArgs.GetInt("rp_floor_fx")) {
				spawnArgs.SetInt("rp_floor_fx",gameLocal.time+(GorePressure()?212:112));
				const idVec3 o=spawnArgs.GetVector("rp_env_at0");
				const idVec3 d=idAngles(0,float((gameLocal.time/7)%360),0).ToForward();
				trace_t tr; gameLocal.clip.TracePoint(tr,o,o+d*98,MASK_SOLID,NULL);
				const idVec3 mid=(o+tr.endpos)*.5f+idVec3(0,0,5);
				Streak(o,mid,1.42f,118);Streak(mid,tr.endpos,1.18f,114);
				if(!GorePressure())Spray("rp_short",mid,idVec3(0,0,1));
			}
		}
	}
	if ( fxPending ) TickBallistics(reproject);
	if ( !reproject && pendingGore != GORE_CUE_COUNT ) PlayGoreCue();
	if ( reproject ) {
		ClearAftermath();
		spawnArgs.Delete("reprisal_gloss_tick");
		spawnArgs.Delete("reprisal_gloss_pool");
	}
	// A split can outlive the last trail, especially below an open sky.
	// Retire its render handles even when there are no ceiling drips.
	else if ( trails.Num() || drips.Num() || tissueLinks.Num() || spawnArgs.FindKey("rp_crush_at") ) UpdateAftermath();
	if ( stuck.Num() ) UpdateBloodPieces(reproject);
	if ( !reproject && !marksNeedCleanup ) return;
	// A group of destroyed objects releases its decal slots in a single pass.
	// On restore the surfaces now have the transforms needed to project the marks.
	marksNeedCleanup = false;
	DropMissingSurfaces( bloodMarks );
	DropMissingSurfaces( bulletHoles );
	memset( markedSurfaces, 0, sizeof( markedSurfaces ) );
	bloodMarkCells.Clear();
	bloodWorldCells.Clear();
	bootPrintCount = 0;
	lastWetUntil = 0;
	for ( int i = 0; i < bloodMarks.Num(); ++i ) {
		markedSurfaces[bloodMarks[i].surface.GetEntityNum()] = true;
		if ( IsBootPrint( bloodMarks[i].sprite ) ) ++bootPrintCount;
		else IndexBlood( i );
		if ( reproject ) ProjectBlood( bloodMarks[i] );
	}
	bulletCells.Clear();
	phaseScorches = 0;
	for ( int i = 0; i < bulletHoles.Num(); ++i ) {
		const SurfaceMark &mark = bulletHoles[i];
		if ( mark.sprite == IMPACT_PHASE ) ++phaseScorches;
		const idVec3 &p = mark.point;
		markedSurfaces[mark.surface.GetEntityNum()] = true;
		bulletCells.Add( BulletKey( BulletCell( p.x ), BulletCell( p.y ), BulletCell( p.z ), mark.surface.GetEntityNum() ), i );
		if ( reproject ) ProjectMark( mark, bulletMaterials[mark.sprite], 0.5f, 0.5f, 2.0f );
	}
}

// Use the existing saved impact list and the render mesh for edge clipping.
// Shotgun pellets on one sheet share a single crack and a single sound.
bool idWorldspawn::HitMirror(const contactInfo_t &hit,bool melee) {
	if(!hit.material || gameLocal.isMultiplayer || idStr::Icmp(hit.material->GetName(),"textures/washroom/mirror"))return false;
	const int now=gameLocal.time;
	if(now<spawnArgs.GetInt("rp_glass_next"))return true;
	spawnArgs.SetInt("rp_glass_next",now+82);
	RoundSound("rp_mirror_chip",hit.point+hit.normal);
	if(!g_decals.GetBool())return true;
	const int n=spawnArgs.GetInt("rp_mirror_marks");
	if(n>=32)return true;
	const int before=bulletHoles.Num();
	StoreImpactMark(hit,melee?39.f:25.f+(n%3)*3.f,IMPACT_MIRROR);
	if(bulletHoles.Num()!=before) {
		spawnArgs.SetInt("rp_mirror_marks",n+1);
		if(g_debugDamage.GetBool())gameLocal.Printf("Mirror crack %d at %s %s\n",n+1,hit.point.ToString(1),melee?"melee":"shot");
	}
	return true;
}

bool idWorldspawn::AddBulletHole( const contactInfo_t &hit, float size, const char *material ) {
	if(hit.material && !idStr::Icmp(hit.material->GetName(),"textures/washroom/mirror"))return true;
	if ( gameLocal.isMultiplayer || !g_decals.GetBool() || !( size > 0 && size <= 96 ) ) return false;
	if ( !idStr::IcmpPath( material, bulletMaterials[IMPACT_BULLET] ) ) return StoreImpactMark( hit, size, IMPACT_BULLET );
	if ( !idStr::IcmpPath( material, bulletMaterials[IMPACT_GLASS] ) ) return StoreImpactMark( hit, size, IMPACT_GLASS );
	return false;
}

void idWorldspawn::AddPhaseScorch( const contactInfo_t &hit ) {
	// All three effects share the beam trace. Transient effects keep working
	// even on a previously sampled patch or after the saved mark budget fills.
	const int now = gameLocal.time;
	if ( gameLocal.isMultiplayer || now < nextPhaseScorch ||
	     hit.entityNum < 0 || hit.entityNum >= MAX_GENTITIES ) return;
	nextPhaseScorch = now + 48;
	if ( !hit.material || (hit.material->GetSurfaceFlags() & SURF_NOIMPACT) ||
	     hit.material->GetSurfaceType() == SURFTYPE_FLESH || hit.normal.LengthSqr() < 0.9f ) return;
	idEntity *surface = gameLocal.entities[hit.entityNum];
	if ( !surface ) return;
	const renderEntity_t &model = *surface->GetRenderEntity();
	if ( surface != this && (surface->GetModelDefHandle() < 0 || model.callback || !model.hModel ||
	     model.hModel->IsDynamicModel() != DM_STATIC || surface->IsHidden() || surface->spawnArgs.GetBool("remakeCorpse")) ) return;
	const int oldCount = phaseScorches;
	if ( g_decals.GetBool() && phaseScorches < MAX_PHASE_SCORCHES && bulletHoles.Num() < MAX_BULLET_HOLES )
		StoreImpactMark( hit, 30.0f, IMPACT_PHASE );
	const idPlayer *viewer = gameLocal.GetLocalPlayer();
	if ( !viewer || (hit.point - viewer->GetEyePosition()).LengthSqr() > Square(1600.0f) ) return;
	const idVec3 point = hit.point + hit.normal * 1.8f;
	const bool burst = now >= nextPhaseSpark;
	if ( burst ) {
		nextPhaseSpark = now + 92;
		idMat3 axis;
		axis[2] = hit.normal;
		hit.normal.NormalVectors(axis[0], axis[1]);
		const idDeclParticle *p = static_cast<const idDeclParticle *>(declManager->FindType(DECL_PARTICLE,"reprisal_phase_sparks",false));
		if ( p ) gameLocal.smokeParticles->EmitSmoke(p, now, ((now*17u)&255)/256.0f, point, axis);
	}
	// Denser sampling while drawing a line, fewer puffs on a stationary spot.
	if ( now >= nextPhaseSmoke || (burst && oldCount != phaseScorches) ) {
		nextPhaseSmoke = now + 225;
		// Store the outlet in the same model space as the permanent mark.
		idVec3 local = surface == this ? point : (point - model.origin) * model.axis.Transpose();
		PostEventMS(&EV_PhaseSmoke, 87, surface, local, 3);
	}
}

// A ruptured pipe or panel vents along its surface normal. There are only
// three contact tests per leak. No permanent triggers or searches for actors.
void RP_DemoZone(const idVec3 &at,const idVec3 &n,bool arc) {
	UtilityZone(at,n,arc,true);
	if(arc) {
		idLight::DemonPresence(at,true);
		corpseGore::EmitDrops("reprisal_fuse_arc",at,n,gameLocal.time);
	}
	else { idVec3 outlet=at,normal=n; gameLocal.world->PostEventMS(&EV_PipeVent,0,outlet,normal,26); }
}
static void UtilityPulse(const idVec3 &at,const idVec3 &n,bool arc) {
    if(gameLocal.inCinematic || gameLocal.isMultiplayer) return;
    trace_t ray;
    if(!gameLocal.clip.TracePoint(ray,at,at+n*(arc?122.f:105.f),MASK_SHOT_BOUNDINGBOX,NULL)) return;
    idEntity *e=gameLocal.GetTraceEntity(ray);
    if(!e || !e->IsType(idAI::Type) || !e->fl.takedamage || e->health<=0 || e->IsHidden()) return;
    idAI &a=*static_cast<idAI*>(e);
    idPlayer *p=gameLocal.GetLocalPlayer();
    if(!p || a.GetEnemy()!=p || a.spawnArgs.GetBool("boss") || a.spawnArgs.FindKey("reprisal_boss_label") ||
       a.spawnArgs.GetBool("reprisal_ally") || a.spawnArgs.GetBool("reprisal_portal_baron") ||
       a.spawnArgs.GetInt("rp_scorched_again")>gameLocal.time || !a.CanTakeLimbWound() || a.AttackInterrupted()) return;
    a.spawnArgs.SetInt("rp_scorched_again",gameLocal.time+1580);
    if(a.UtilityReaction(arc) && g_debugDamage.GetBool())
        gameLocal.Printf("Utility flinch %s %s\n",a.GetName(),arc?"electric":"steam");
}
void idWorldspawn::HitUtility( const contactInfo_t &hit ) {
	if ( gameLocal.isMultiplayer || gameLocal.inCinematic || g_skipFX.GetBool() || !hit.material ||
	     (gameLocal.time<nextVent && gameLocal.time<nextCircuit) ) return;
	const char *mat = hit.material->GetName();
	// Only decoration. Never touch a readable screen, mission controller,
	// moving door, breakable, camera or bound prop.
	idEntity *hitProp=gameLocal.entities[hit.entityNum];
	bool shorted=false;
	if ( hitProp && hitProp!=this && hitProp->IsType(idStaticEntity::Type) &&
	     !hitProp->GetBindMaster() && !hitProp->targets.Num() && !hitProp->fl.takedamage &&
	     !hitProp->spawnArgs.GetBool("reprisal_shorted") &&
	     !hitProp->spawnArgs.MatchPrefix("gui") && !hitProp->spawnArgs.MatchPrefix("target") &&
	     !hitProp->spawnArgs.MatchPrefix("call") && !hitProp->GetRenderEntity()->gui[0] &&
	     !hitProp->GetRenderEntity()->gui[1] && !hitProp->GetRenderEntity()->gui[2] ) {
		const idStr model=hitProp->spawnArgs.GetString("model");
		const bool monitor=hitProp->spawnArgs.GetBool("reprisal_lab_monitor") || model.Find("/monitors/",false)>=0 || model.Find("/com/modconsole",false)>=0 ||
			model.Find("/guiobjects/flatmonitor/",false)>=0 || model.Find("/cpu/boxmonitor",false)>=0 ||
			model.Find("/filler/monitorflip",false)>=0 || model.Find("/cpu/smallguimonitor",false)>=0;
		const bool bulb=hitProp->spawnArgs.GetBool("reprisal_lab_lamp") || model.Find("/lights/doublegood/",false)>=0 || model.Find("/lights/cagelight/",false)>=0 ||
			model.Find("/misc/emerlight.",false)>=0;
		if ( monitor || bulb ) {
			hitProp->SetSkin(declManager->FindSkin("skins/reprisal/dead_screen"));
			hitProp->spawnArgs.SetBool("reprisal_shorted",true);
			hitProp->UpdateVisuals();
			if ( bulb ) idLight::DarkenFitting(hit.point+hit.normal*1.6f,hitProp);
			shorted=true;
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Shattered prop %s\n",hitProp->GetName());
		}
	}
	const bool breaker=(hitProp && hitProp->spawnArgs.GetBool("reprisal_lab_box")) ||
        idStr::FindText(mat,"elec_box",false)>=0 || idStr::FindText(mat,"electricalbox",false)>=0 ||
        idStr::FindText(mat,"breakerbox",false)>=0;
    const bool box=shorted || breaker;
	if ( box ? gameLocal.time<nextCircuit : gameLocal.time<nextVent ) return;
	idEntity *surface = gameLocal.entities[hit.entityNum];
	if ( !surface || (surface!=this && (surface->GetBindMaster() || !surface->IsType(idStaticEntity::Type))) ) return;
	if ( !box ) {
		const bool tube = surface->spawnArgs.GetBool("reprisal_lab_tube") || idStr::FindText(mat,"tecpipe",false)>=0 || idStr::FindText(mat,"superpipes",false)>=0 ||
		                  idStr::FindText(mat,"reactorpipe",false)>=0 || idStr::FindText(mat,"hotpipe",false)>=0 || idStr::FindText(mat,"steampipe",false)>=0 ||
		                  (surface!=this && idStr::FindText(surface->spawnArgs.GetString("model"),"/pipes/",false)>=0);
		if ( !tube || idStr::FindText(mat,"braid",false)>=0 || idStr::FindText(mat,"_fin",false)>=0 ) return;
	}
	idVec3 normal = hit.normal;
	if ( normal.Normalize()<.9f ) return;
	idVec3 outlet = hit.point+normal*2.2f;
	const int now = gameLocal.time;
	if ( box ) {
		nextCircuit = now+1800;
        if(FullBallistics()) {
            Spray("rp_short",outlet,normal);
            if(shorted) Spray("rp_glass",outlet,normal);
            if(breaker && !shorted && GorePressure()<2) {
                idVec3 across,up; normal.NormalVectors(across,up);
                for(int side=-1;side<=1;++side){
                    const idVec3 v=normal*(side?34.f:61.f)+across*(side*32.f)+up*float(4-side*9);
                    trace_t tr; gameLocal.clip.TracePoint(tr,outlet,outlet+v,MASK_SOLID,NULL);
                    idVec3 elbow=outlet+(tr.endpos-outlet)*.43f+up*float(side*6+5);
                    Streak(outlet,elbow,1.33f,77);
                    Streak(elbow,tr.endpos,.92f,95);
                }
                Glow(outlet+normal*4,true);
            }
        }
        if(breaker && !shorted) { UtilityZone(outlet,normal,true,hitProp->spawnArgs.GetBool("reprisal_lab_box")); UtilityPulse(outlet,normal,true); }
		idLight::DemonPresence(outlet,true);
		const idDeclParticle *fx = static_cast<const idDeclParticle *>(declManager->FindType(DECL_PARTICLE,"reprisal_fuse_arc",false));
		idMat3 axis;
		axis[2]=normal; normal.NormalVectors(axis[0],axis[1]);
		if ( fx ) gameLocal.smokeParticles->EmitSmoke(fx,now,(now&255)/256.f,outlet,axis);
	} else {
		Leak *freeSlot = NULL;
		for ( Leak &leak : leaks ) {
			if ( now>=leak.until ) freeSlot=&leak;
			else if ( (leak.point-outlet).LengthSqr()<Square(58.f) ) return;
		}
		if ( !freeSlot ) return;
		freeSlot->point = outlet;
		freeSlot->until = now+2950;
		UtilityZone(outlet,normal,false);
		nextVent = now+420;
		if ( FullBallistics() ) Spray("rp_pressure",outlet,normal);
		Event_Vent(outlet,normal,26);
	}
	const idSoundShader *sound = declManager->FindSound(box?"electrical_sparks":"theedge2_steamblasts",false);
	if ( sound && gameSoundWorld ) {
		const soundShaderParms_t parms = {};
		idSoundEmitter *emitter=gameSoundWorld->AllocSoundEmitter();
		emitter->UpdateEmitter(outlet,0,&parms);
		emitter->StartSound(sound,SND_CHANNEL_ANY,((now*11)&255)/256.f);
		emitter->Free(false);
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Utility %s %s at %s\n",box?"arc":"steam",mat,outlet.ToString(1));
}

void idWorldspawn::Event_Vent( idVec3 &outlet, idVec3 &normal, int remaining ) {
	const idPlayer *viewer=gameLocal.GetLocalPlayer();
	if ( !viewer || gameLocal.inCinematic || g_skipFX.GetBool() ||
	     (viewer->GetEyePosition()-outlet).LengthSqr()>Square(1450.f) ) return;
	const char *name = remaining>6 ? "reprisal_pressure_jet" : "reprisal_pressure_fade";
    if(remaining==24 || remaining==17 || remaining==10) UtilityPulse(outlet,normal,false);
    if((remaining==21 || remaining==9) && FullBallistics() && GorePressure()<2)
        Spray("rp_pressure",outlet+normal*6.f,normal+idVec3(0,0,.26f));
	const idDeclParticle *steam=static_cast<const idDeclParticle *>(declManager->FindType(DECL_PARTICLE,name,false));
	if ( !steam ) return;
	idMat3 axis;
	axis[2]=normal; normal.NormalVectors(axis[0],axis[1]);
	gameLocal.smokeParticles->EmitSmoke(steam,gameLocal.time,((gameLocal.time*17u)&255)/256.f,outlet,axis);
	if ( remaining>1 ) PostEventMS(&EV_PipeVent,remaining>6 ? 75 : 126,outlet,normal,remaining-1);
}

void idWorldspawn::Event_PhaseSmoke( idEntity *surface, idVec3 &local, int puffs ) {
	if ( !surface || (surface != this && (surface->IsHidden() || surface->GetModelDefHandle() < 0)) ) return;
	const renderEntity_t &model = *surface->GetRenderEntity();
	const idVec3 point = surface == this ? local : model.origin + local * model.axis;
	const idPlayer *viewer = gameLocal.GetLocalPlayer();
	if ( !viewer || (point - viewer->GetEyePosition()).LengthSqr() > Square(1200.0f) ) return;
	const idDeclParticle *p = static_cast<const idDeclParticle *>(declManager->FindType(DECL_PARTICLE,"reprisal_phase_smoke",false));
	if ( p ) gameLocal.smokeParticles->EmitSmoke(p, gameLocal.time, ((gameLocal.time*23u)&255)/256.0f, point, mat3_identity);
	if ( puffs > 1 ) PostEventMS(&EV_PhaseSmoke, 284, surface, local, puffs-1);
}

bool idWorldspawn::StoreImpactMark( const contactInfo_t &hit, float size, int sprite ) {
	if ( hit.entityNum < 0 || hit.entityNum >= MAX_GENTITIES ) return false;
	idEntity *surface = gameLocal.entities[hit.entityNum];
	if ( !surface ) return false;
	SurfaceMark mark;
	mark.surface = surface;
	mark.point = hit.point;
	mark.normal = hit.normal;
	if ( surface != this ) {
		const renderEntity_t &entity = *surface->GetRenderEntity();
		if ( surface->GetModelDefHandle() < 0 || entity.callback || !entity.hModel || entity.hModel->IsDynamicModel() != DM_STATIC ) return false;
		const idMat3 inverse = entity.axis.Transpose();
		mark.point = ( mark.point - entity.origin ) * inverse;
		mark.normal *= inverse;
	}
	// Suppress overlapping scorch samples and coincident pellet holes. Other faces
	// of the same crate and a second wall behind the first keep their own marks.
	const float radius = sprite == IMPACT_MIRROR ? 5.f : sprite == IMPACT_PHASE ? size * 0.36f : Min( 2.0f, size * 0.2f );
	const idVec3 &p = mark.point;
	for ( int z = BulletCell( p.z - radius ); z <= BulletCell( p.z + radius ); ++z ) {
		for ( int y = BulletCell( p.y - radius ); y <= BulletCell( p.y + radius ); ++y ) {
			for ( int x = BulletCell( p.x - radius ); x <= BulletCell( p.x + radius ); ++x ) {
				const int cell = BulletKey( x, y, z, hit.entityNum );
				for ( int i = bulletCells.First( cell ); i != -1; i = bulletCells.Next( i ) ) {
					const SurfaceMark &old = bulletHoles[i];
					const idVec3 d = p - old.point;
					if ( old.surface.GetSpawnId() == mark.surface.GetSpawnId() && old.sprite == sprite && old.normal * mark.normal > 0.98f &&
							idMath::Fabs( d * old.normal ) < 0.6f && d.LengthSqr() < radius * radius ) return true;
				}
			}
		}
	}
	if ( bulletHoles.Num() >= MAX_BULLET_HOLES ) return false;
	mark.size = size;
	// Avoid advancing the gameplay RNG when sweeping the beam across scenery.
	mark.angle = sprite == IMPACT_MIRROR ? (bulletHoles.Num()%29)*2.399963f :
	               sprite == IMPACT_PHASE ? ( phaseScorches % 32 ) * (idMath::TWO_PI * 13.0f / 32.0f)
	                                   : gameLocal.random.RandomFloat() * idMath::TWO_PI;
	mark.sprite = sprite;
	const int index = bulletHoles.Append( mark );
	if ( sprite == IMPACT_PHASE ) {
		++phaseScorches;
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "EPD scorch %d on %s at %s\n", phaseScorches, surface->GetName(), p.ToString(1) );
	}
	markedSurfaces[hit.entityNum] = true;
	bulletCells.Add( BulletKey( BulletCell( p.x ), BulletCell( p.y ), BulletCell( p.z ), hit.entityNum ), index );
	ProjectMark( mark, bulletMaterials[sprite], 0.5f, 0.5f, 2.0f );
	return true;
}

int idWorldspawn::NearbyBlood( const BloodMark &mark ) const {
	// Check in surface-local space so the same patch stays covered on a moving door.
	const bool wall = mark.sprite >= WALL_LEFT_PALM;
	const float radius = ( wall ? 0.85f : 0.38f ) * mark.size;
	for ( int y = BloodCell( mark.point.y - radius ); y <= BloodCell( mark.point.y + radius ); ++y ) {
		for ( int x = BloodCell( mark.point.x - radius ); x <= BloodCell( mark.point.x + radius ); ++x ) {
			for ( int i = bloodMarkCells.First( BloodCellKey( x, y ) ); i != -1; i = bloodMarkCells.Next( i ) ) {
				const BloodMark &old = bloodMarks[i];
				if ( mark.sprite==BLOOD_FAN && mark.size>=130.0f && old.size<130.0f ) continue;
				// A settling pool or a contact streak can overlie the earlier airborne drops.
				if ( wall ? (old.sprite < WALL_LEFT_PALM || old.sprite >= FIRST_CLAW) :
				     (mark.sprite >= BLOOD_FAN || old.sprite >= BLOOD_FAN) && old.sprite != mark.sprite ) continue;
				const float separation = wall ? radius : Min( radius, 0.38f * old.size );
				const idVec3 offset = old.point - mark.point;
				// One world model can contain several closely spaced stair treads.
				if ( old.surface.GetSpawnId() == mark.surface.GetSpawnId() && old.normal * mark.normal > 0.96f &&
				     idMath::Fabs( offset * old.normal ) <= 1.25f && offset.LengthSqr() < separation * separation ) return i;
			}
		}
	}
	return -1;
}

bool idWorldspawn::TraceBloodSurface( const idVec3 &from, const idVec3 &to, BloodMark &mark, bool *blocked, bool splash ) const {
	// Trace visible geometry. Clip hulls of grates and trim often differ from their visible faces.
	modelTrace_t hit;
	const bool touched = gameRenderWorld->TraceDecalSurface( hit, from, to );
	if ( blocked ) *blocked = touched;
	if ( !touched ||
		 !hit.material || !hit.entity || !hit.entity->hModel ||
		 hit.entity->weaponDepthHack || hit.entity->allowSurfaceInViewID ) return false;
	mark.paintable=hit.material->AllowOverlays();
	mark.face=WET_DEFAULT;
	if ( splash || mark.paintable ) {
		const char *name=hit.material->GetName();
		const auto named=[&](const char *part){ return idStr::FindText(name,part,false)>=0; };
		const surfTypes_t type=hit.material->GetSurfaceType();
		if ( type==SURFTYPE_GLASS || named("glass") || named("windowpane") ) mark.face=WET_GLASS;
		else if ( named("grate") || named("grating") || named("grill") || named("floor_mesh") ) mark.face=WET_GRATE;
		else if ( type==SURFTYPE_STONE || named("concrete") || named("cement") || named("/concr") ) mark.face=WET_CONCRETE;
	}
	if ( !mark.paintable && (!splash || (mark.face!=WET_GRATE && mark.face!=WET_GLASS)) ) return false;
	idEntity *surface = gameLocal.world;
	if ( !hit.entity->hModel->IsStaticWorldModel() ) {
		const int number = hit.entity->entityNum;
		if ( number < 0 || number >= MAX_GENTITIES ) return false;
		surface = gameLocal.entities[number];
		if ( !surface || surface->GetModelDefHandle() < 0 || surface->GetRenderEntity()->hModel != hit.entity->hModel ) return false;
	}
	mark.surface = surface;
	mark.point = hit.point;
	mark.normal = hit.normal;
	if ( surface != this ) {
		const idMat3 inverse = hit.entity->axis.Transpose();
		mark.point = ( hit.point - hit.entity->origin ) * inverse;
		mark.normal *= inverse;
	}
	return true;
}

// Brief pieces on fresh sever marks are render-only. Validate the path
// against the same painted face once, including trim, gaps and ledges.
void idWorldspawn::AddBloodPieces( const BloodMark &mark, int count ) {
	if ( stuck.Num()>=24 || mark.surface.GetEntity()!=this ) return;
	idVec3 gravity=gameLocal.GetGravity();
	if ( gravity.Normalize()<.01f || gravity*mark.normal>.45f ) return;
	const idVec3 n=mark.normal;
	idVec3 down=gravity-n*(n*gravity);
	const float grade=down.Normalize();
	idVec3 side;
	if ( grade<.12f ) n.NormalVectors(down,side);
	else side=n.Cross(down);
	const bool wall=grade>.56f;
	idRandom rng(gameLocal.time^(GetWorldBloodCount()*73));
	static const SpentCasings::fleshModel_t shapes[] = {
		SpentCasings::FLESH_CHIP, SpentCasings::FLESH_KNOT, SpentCasings::FLESH_SHRED,
		SpentCasings::FLESH_WEDGE, SpentCasings::FLESH_SLIVER
	};
	auto supported = [&](const idVec3 &p) {
		BloodMark face;
		return TraceBloodSurface(p+n*1.8f,p-n*2.0f,face) && face.surface.GetEntity()==this &&
		       face.normal*n>.97f && (face.point-p).LengthSqr()<.48f;
	};
	for ( int i=0; i<count && stuck.Num()<24; ++i ) {
		const idVec3 start=mark.point+side*((i-.5f*(count-1))*6.4f+rng.CRandomFloat()*1.8f)+down*(rng.CRandomFloat()*4.5f);
		if ( !supported(start) ) continue;
		idVec3 move=vec3_origin;
		if ( wall ) {
			const idVec3 step=(down+side*(rng.CRandomFloat()*.09f))*(2.4f+1.6f*rng.RandomFloat());
			const int steps=4+rng.RandomInt(5);
			for ( int j=0; j<steps; ++j ) {
				if ( !supported(start+move+step) ) break;
				move+=step;
			}
		}
		idRenderModel *model=renderModelManager->CheckModel(SpentCasings::FleshModel(shapes[rng.RandomInt(5)]));
		if ( !model || model->IsDefaultModel() ) continue;
		BloodPiece &bit=stuck.Alloc();
		bit.handle=-1;
		bit.model=model;
		bit.point=start;
		bit.travel=move;
		bit.axis=idAngles(0,0,rng.RandomFloat()*360).ToMat3()*n.ToMat3();
		bit.start=gameLocal.time+80+rng.RandomInt(390);
		bit.duration=2200+rng.RandomInt(2400);
		bit.last=-1;
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Blood chip %s slide %.1f\n",start.ToString(1),move.Length());
	}
}

void idWorldspawn::UpdateBloodPieces( bool clear ) {
	const int now=gameLocal.time;
	if ( !clear && now<nextChipUpdate ) return;
	nextChipUpdate=now+32+16*GorePressure();
	for ( int i=stuck.Num()-1; i>=0; --i ) {
		BloodPiece &bit=stuck[i];
		const int age=now-bit.start;
		if ( clear || age>=11500 || !g_decals.GetBool() || !g_bloodEffects.GetBool() ) {
			if ( bit.handle>=0 ) gameRenderWorld->FreeEntityDef(bit.handle);
			stuck.RemoveIndex(i);
			continue;
		}
		if ( bit.last>=0 && age<10300 && (bit.last>=bit.duration || bit.travel.LengthSqr()<.01f) ) continue;
		const float t=idMath::ClampFloat(0,1,age/float(bit.duration));
		const float slide=t*t*(3-2*t);
		renderEntity_t e={};
		e.entityNum=RENDER_ENTITY_DECORATION;
		e.hModel=bit.model;
		e.noShadow=e.noSelfShadow=true;
		e.bounds=e.hModel->Bounds();
		e.axis=bit.axis;
		const float sink=idMath::ClampFloat(0,1,(age-10300)/1200.0f);
		e.origin=bit.point+bit.travel*slide-e.bounds.GetCenter()*e.axis+e.axis[0]*(.26f-sink*e.bounds.GetRadius());
		e.shaderParms[0]=e.shaderParms[1]=e.shaderParms[2]=e.shaderParms[3]=1.0f;
		if ( bit.handle<0 ) bit.handle=gameRenderWorld->AddEntityDef(&e);
		else gameRenderWorld->UpdateEntityDef(bit.handle,&e);
		bit.last=Max(0,age);
	}
}

bool idWorldspawn::TraceBlood( const idVec3 &origin, idVec3 direction, float reach, float size, int sprite, idRandom &random, bool fragments ) {
	if ( direction.Normalize() == 0 ) return false;
	BloodMark mark;
	bool blocked;
	if ( !TraceBloodSurface( origin, origin + reach * direction, mark, &blocked, true ) ) return blocked;
	mark.size = size;
	mark.sprite = sprite;
	const bool painted=StoreBlood( mark, direction, random );
	if ( painted && fragments && mark.paintable && mark.face!=WET_GRATE ) AddBloodPieces(mark,2);
	return painted;
}

// A monster hull can touch the wall at its feet or a corner. Find the
// actual rendered surface behind the shoulders, then trace the slide on it.
void idWorldspawn::WallImpact( const idVec3 &center, const idVec3 &normal, const idVec3 &down, int seed, idAI *actor, const idVec3 *velocity ) {
	if ( gameLocal.isMultiplayer || !g_decals.GetBool() || !g_bloodEffects.GetBool() ||
	     GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() || idMath::Fabs(normal * down) > .40f ) return;
	idRandom rng( seed ^ gameLocal.time );
	BloodMark hit;
	if ( !TraceBloodSurface( center + normal * 4.0f, center - normal * 52.0f, hit ) ) return;
	idEntity *surface = hit.surface.GetEntity();
	if ( !surface || (surface != this && !surface->IsType(idStaticEntity::Type) &&
	     !surface->IsType(idMover::Type) && !surface->IsType(idMover_Binary::Type)) ) return;
	const idVec3 n = surface == this ? hit.normal : hit.normal * surface->GetRenderEntity()->axis;
	if ( n * normal < .82f ) return;
	idVec3 slide = down - n * (down * n);
	slide.Normalize();
	const idVec3 gravitySlide=slide;
	float runout=0;
	if ( velocity && g_goreExtras.GetBool() ) {
		// Transfer follows the tangent of an oblique impact before gravity
		// takes over. Never follow a normal impulse into the adjoining room.
		const idVec3 tangent=*velocity-n*(*velocity*n);
		runout=idMath::ClampFloat(0,1,(tangent.Length()-32.f)/242.f);
		slide+=tangent*(runout/148.f);
		if ( slide.Normalize()<.01f ) slide=gravitySlide;
	}
	int printed=0;
	if ( actor && actor->health < actor->spawnArgs.GetInt("health","1") &&
	     !actor->GetRenderEntity()->burnedParts && actor->spawnArgs.GetBool("bleed","1") &&
	     gameLocal.time>=actor->spawnArgs.GetInt("reprisal_injury_transfer") ) {
		// Project the last visible pose. Never request an AF update from inside a
		// physics collision. Each patch must land on the same side of this wall.
		const renderEntity_t &pose=*actor->GetRenderEntity();
		const int cuts=actor->spawnArgs.GetInt("remake_sever_mask");
		const idVec3 wall=surface==this ? hit.point : surface->GetRenderEntity()->origin+hit.point*surface->GetRenderEntity()->axis;
		auto imprint = [&](const char *name,int bit,float size,int sprite) {
			if ( !pose.joints || (cuts & bit) || GetWorldBloodCount()>=g_bloodMarkLimit.GetInteger() ) return;
			const int joint=actor->GetAnimator()->GetJointHandle(name);
			if ( joint<0 || joint>=pose.numJoints ) return;
			const idVec3 part=pose.origin+pose.joints[joint].ToVec3()*pose.axis;
			const float distance=(part-wall)*n;
			if ( distance < -6 || distance > 29 || (part-wall).LengthSqr()>Square(45.0f) ) return;
			const idVec3 contact=part-n*distance;
			BloodMark patch;
			if ( !TraceBloodSurface(contact+n*5,contact-n*4,patch) || patch.surface.GetEntity()!=surface ||
			     patch.normal*hit.normal<.94f || idMath::Fabs((patch.point-hit.point)*hit.normal)>2.0f ) return;
			patch.sprite=sprite;
			patch.size=size;
			if ( StoreBlood(patch,slide,rng) ) ++printed;
		};
		imprint("chest",0,26,1);
		imprint("Luparm",2,13,1);
		imprint("Ruparm",4,13,1);
		imprint("hips",0,19,0);
		imprint("head",1,12,0);
		if ( g_goreExtras.GetBool() ) {
			// A palm or bent knee transfers blood only if it actually reaches this wall.
			imprint("Lhand",2|(1<<16),11,WALL_LEFT_PALM);
			imprint("Rhand",4|(1<<17),11,WALL_RIGHT_PALM);
			imprint("Lloleg",8,11,0);
			imprint("Rloleg",16,11,0);
		}
		if ( printed ) {
			actor->spawnArgs.SetInt("reprisal_injury_transfer",gameLocal.time+1150);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Body transfer %s on %s marks=%d\n",actor->GetName(),surface->GetName(),printed);
		}
	}
	hit.size = (printed ? 29.0f : 46.0f) + rng.RandomFloat() * 9.0f;
	hit.sprite = BLOOD_FAN;
	StoreBlood( hit, slide, rng );
	BloodMark streak;
	const idVec3 mid = center + slide * (15.0f+6.f*runout);
	if ( TraceBloodSurface( mid + normal * 4.0f, mid - normal * 52.0f, streak ) &&
	     streak.surface.GetEntity() == surface && streak.normal * hit.normal > .93f ) {
		streak.sprite = BLOOD_SKID;
		streak.size = 49.0f+15.f*runout;
		StoreBlood( streak, slide, rng );
		if ( runout>.32f && GorePressure()==0 && printed && GetWorldBloodCount()<g_bloodMarkLimit.GetInteger() ) {
			const idVec3 tail=mid+slide*18.f+gravitySlide*8.f;
			BloodMark end;
			if ( TraceBloodSurface(tail+n*4,tail-n*52,end) && end.surface.GetEntity()==surface &&
			     end.normal*hit.normal>.96f && idMath::Fabs((end.point-hit.point)*hit.normal)<1.9f ) {
				end.sprite=BLOOD_SKID;
				end.size=23.f+runout*7.f;
				idVec3 pull=gravitySlide+slide*.58f;
				pull.Normalize();
				StoreBlood(end,pull,rng);
			}
		}
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Wall stain %s at %s\n", surface->GetName(), hit.point.ToString(1) );
}

// Called at intervals of actual chest travel. Recheck the visible face at
// each sample, so an opening below a panel cannot stain the wall behind it.
void idWorldspawn::SlideMark( const idVec3 &p, const idVec3 &out, int surface, int index, float drift ) {
	if ( !g_decals.GetBool() || !g_bloodEffects.GetBool() || GetWorldBloodCount()>=g_bloodMarkLimit.GetInteger() ) return;
	BloodMark skid;
	if ( !TraceBloodSurface(p+out*4,p-out*5,skid) || skid.surface.GetEntityNum()!=surface ) return;
	idEntity *e=skid.surface.GetEntity();
	if ( !e || (e==this ? skid.normal : skid.normal*e->GetRenderEntity()->axis)*out<.94f ) return;
	idRandom rng(gameLocal.time ^ (index*179));
	skid.sprite=BLOOD_SKID;
	skid.size=Max(12.f,34.f-2.3f*index);
	idVec3 streak=idVec3(-out.y,out.x,0)*drift-idVec3(0,0,1);
	streak.Normalize();
	if ( StoreBlood(skid,streak,rng) && g_debugDamage.GetBool() )
		gameLocal.Printf("Slide mark %d at %s\n",index,p.ToString(1));
}

// Mark the far side of the glass, in leaf space. Only retain a print
// where the whole palm lies on the same pane, clear of the frame.
bool idWorldspawn::GlassPrint(const idVec3 &eye,const idVec3 &forward,idEntity &pane) {
	if ( !g_decals.GetBool() || !g_bloodEffects.GetBool() || !g_goreExtras.GetBool() ||
	     pane.spawnArgs.GetBool("rp_inside_print") || GetWorldBloodCount()>=g_bloodMarkLimit.GetInteger() ) return false;
	const idVec3 up(0,0,1), side=up.Cross(forward);
	for ( int i=0; i<3; ++i ) {
		const idVec3 from=eye+side*(i==0?0.f:i==1?11.f:-11.f)-up*(i==0?0.f:8.f);
		modelTrace_t seen;
		if ( !gameRenderWorld->TraceDecalSurface(seen,from,from+forward*228) || !seen.material ||
		     !seen.entity || seen.entity->entityNum!=pane.entityNumber ||
		     (seen.material->GetSurfaceType()!=SURFTYPE_GLASS && idStr::FindText(seen.material->GetName(),"glass",false)<0) ) continue;
		const idVec3 n=seen.normal;
		if ( idMath::Fabs(n.z)>.17f ) continue;
		BloodMark mark;
		if ( !TraceBloodSurface(seen.point-n*14,seen.point+n*1,mark,NULL,true) ||
		     mark.surface.GetEntity()!=&pane || mark.face!=WET_GLASS ) continue;
		const idVec3 spot=pane.GetRenderEntity()->origin+mark.point*pane.GetRenderEntity()->axis;
		bool fits=true;
		for ( int j=0;j<4;++j ) {
			const idVec3 t=spot+((j&2)?side:up)*((j&1)?5.f:-5.f);
			BloodMark check;
			if ( !TraceBloodSurface(t-n*2,t+n*2,check,NULL,true) || check.surface.GetEntity()!=&pane ||
			     check.face!=WET_GLASS ) { fits=false; break; }
		}
		if ( !fits ) continue;
		idRandom seed(pane.entityNumber*33);
		mark.sprite=(pane.entityNumber&1)?WALL_LEFT_PALM:WALL_RIGHT_PALM;
		mark.size=13.f;
		mark.paintable=true;
		if ( !StoreBlood(mark,up+.2f*side,seed) ) continue;
		pane.spawnArgs.SetBool("rp_inside_print",true);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Inside glass %s\n",pane.GetName());
		return true;
	}
	return false;
}

// Called by the existing door trigger. No AI-wide search and no transfer
// to the wall behind an open doorway. StoreBlood anchors to the sliding leaf.
void idWorldspawn::WipeDoor( idAI &actor, idEntity &door, const idVec3 &center, int axis ) {
	const int now=gameLocal.time;
	if ( gameLocal.isMultiplayer || gameLocal.inCinematic || !g_decals.GetBool() || !g_bloodEffects.GetBool() ||
	     !g_goreExtras.GetBool() || actor.health<=0 || actor.health>=actor.spawnArgs.GetInt("health") ||
	     actor.IsHidden() || actor.IsActiveAF() || !actor.spawnArgs.GetBool("bleed","1") ||
	     now<actor.spawnArgs.GetInt("reprisal_door_hand") || GetWorldBloodCount()>=g_bloodMarkLimit.GetInteger() ) return;
	const char *kind=actor.GetEntityDefName();
	if ( idStr::FindText(kind,"zombie",false)<0 && idStr::FindText(kind,"zsec",false)<0 &&
	     idStr::FindText(kind,"imp",false)<0 && idStr::FindText(kind,"commando",false)<0 ) return;
	const idBounds &bounds=actor.GetPhysics()->GetAbsBounds();
	const float height=bounds[1].z-bounds[0].z;
	const idVec3 body=bounds.GetCenter();
	if ( height<40.f || idMath::Fabs(center[axis]-body[axis])>62.f ) return;
	actor.spawnArgs.SetInt("reprisal_door_hand",now+168);
	idVec3 forward=vec3_origin;
	forward[axis]=center[axis]<body[axis] ? -1.f : 1.f;
	const idVec3 up(0,0,1), side=forward.Cross(up);
	const int missing=actor.spawnArgs.GetInt("remake_sever_mask");
	idRandom random(now^actor.entityNumber);
	for ( int i=0; i<2; ++i ) {
		const bool right=(actor.entityNumber^i)&1;
		if ( missing&(right?(4|(1<<17)):(2|(1<<16))) ) continue;
		// When the panels part, reach towards the travelling edge. The
		// visible leaf must still be there, not a fully opened gap.
		const float reach = static_cast<idDoor&>(door).IsOpen() ? 26.f : 14.f;
		const idVec3 palm=body+up*(height*.19f)+side*(right?reach:-reach);
		BloodMark mark;
		if ( !TraceBloodSurface(palm,palm+forward*63.f,mark) ) continue;
		idEntity *hit=mark.surface.GetEntity();
		if ( !hit || !hit->IsType(idDoor::Type) ||
		     static_cast<idDoor*>(hit)->GetMoveMaster()!=static_cast<idDoor*>(&door)->GetMoveMaster() ) continue;
		if ( (mark.normal*hit->GetRenderEntity()->axis)*forward>-.6f ) continue;
		mark.sprite=(i ? WALL_LEFT_PALM : WALL_LEFT_DRAG)+(right?1:0);
		mark.size=13.8f+random.CRandomFloat();
		if ( !StoreBlood(mark,up+side*(right?-.19f:.19f),random) ) continue;
		actor.spawnArgs.SetInt("reprisal_door_hand",now+2150);
		door.spawnArgs.SetInt("reprisal_door_mark",now+4300);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Door handprint %s on %s\n",actor.GetName(),hit->GetName());
		return;
	}
}

bool idWorldspawn::LeaveWallPalm( const idVec3 &palm, const idVec3 &outward, const idVec3 &up, const idVec3 &motion, bool right, int seed ) {
	if ( GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) return false;
	// Begin just inboard of the knuckles in case the animation intersects the wall.
	BloodMark mark;
	if ( !TraceBloodSurface( palm - outward * 6.0f, palm + outward * 8.0f, mark ) ) return false;
	idEntity *surface = mark.surface.GetEntity();
	if ( surface != this && !surface->IsType( idStaticEntity::Type ) && !surface->IsType( idMover::Type ) &&
	     !surface->IsType( idMover_Binary::Type ) ) return false;
	const idMat3 local = surface == this ? mat3_identity : surface->GetRenderEntity()->axis.Transpose();
	if ( idMath::Fabs( mark.normal * (up * local) ) > 0.28f || mark.normal * (outward * local) > -0.38f ) return false;
	idRandom random( seed );
	const idVec3 tangent = motion - up * (motion * up);
	const bool drag = motion * up < -3.0f || ( tangent.LengthSqr() > 25.0f && random.RandomFloat() < 0.55f );
	mark.size = 13.5f + random.CRandomFloat();
	mark.sprite = (drag ? WALL_LEFT_DRAG : WALL_LEFT_PALM) + (right ? 1 : 0);
	idVec3 fingers = up;
	if ( drag ) fingers -= tangent * (0.48f / Max( 1.0f, tangent.Length() ));
	return StoreBlood( mark, fingers, random );
}

bool idWorldspawn::StoreBlood( BloodMark &mark, idVec3 travel, idRandom &random ) {
	const bool fresh = mark.sprite<3 || mark.sprite==BLOOD_FAN || mark.sprite==BLOOD_POOL || mark.sprite==BLOOD_SKID;
	if ( !mark.paintable ) {
		if ( fresh ) ReactWetFace(mark);
		return fresh;
	}
	const bool wall = mark.sprite >= WALL_LEFT_PALM;
	mark.wetUntil = wall || (mark.sprite >= BLOOD_TRITE && mark.sprite <= CHARRED_POOL) ? 0 : gameLocal.time + (mark.sprite == BLOOD_POOL ? 3 : 1) * WET_TIME;
	const int old = NearbyBlood( mark );
	if ( old >= 0 ) {
		if ( wall ) return false;
		bloodMarks[old].wetUntil = mark.wetUntil;
		lastWetUntil = Max( lastWetUntil, mark.wetUntil );
		return true;
	}
	if ( GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) return true;
	mark.angle = random.RandomFloat() * idMath::TWO_PI;
	if ( mark.sprite == 1 || mark.sprite == BLOOD_SKID || mark.sprite == BLOOD_FAN || mark.sprite == OIL_SKID || mark.sprite >= CRAWL_DRAG ) {
		if ( mark.surface.GetEntity() != this ) travel *= mark.surface.GetEntity()->GetRenderEntity()->axis.Transpose();
		// A grazing jet leaves the elongated sprite along its travel over the surface.
		idVec3 left, down;
		( -mark.normal ).NormalVectors( left, down );
		const float u = travel * left, v = travel * down;
		if ( wall ) {
			// The fingers point toward t=0. Compensate for the tilt in the two original prints.
			const float tilt = mark.sprite >= WALL_LEFT_DRAG ? 0.12f : 0.39f;
			const bool right = mark.sprite == WALL_RIGHT_PALM || mark.sprite == WALL_RIGHT_DRAG;
			mark.angle = idMath::ATan( u, v ) + (right ? tilt : -tilt) + 0.21f * random.CRandomFloat();
		} else if ( u * u + v * v > 0.06f ) mark.angle = idMath::ATan( -v, u ) + 0.16f * random.CRandomFloat();
	}
	const int index = bloodMarks.Append( mark );
	markedSurfaces[mark.surface.GetEntityNum()] = true;
	IndexBlood( index );
	ProjectBlood( mark );
	if ( fresh && mark.face!=WET_DEFAULT ) ReactWetFace(mark);
	if ( wall && g_debugDamage.GetBool() ) gameLocal.Printf( "Wall palm %d on %s at %s\n",
		mark.sprite - WALL_LEFT_PALM, mark.surface.GetEntity()->GetName(), mark.point.ToString(1) );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Blood splat %d on %s at %s normal %s\n",
		index, mark.surface.GetEntity()->name.c_str(), mark.point.ToString( 1 ), mark.normal.ToString( 2 ) );
	return true;
}

bool idWorldspawn::WetCellsNear( const idVec3 &p, idEntity *localSurface ) const {
	const idHashIndex &cells = localSurface ? bloodMarkCells : bloodWorldCells;
	for ( int y = BloodCell( p.y - 48 ); y <= BloodCell( p.y + 48 ); ++y ) {
		for ( int x = BloodCell( p.x - 48 ); x <= BloodCell( p.x + 48 ); ++x ) {
			for ( int i = cells.First( BloodCellKey( x, y ) ); i != -1; i = cells.Next( i ) ) {
				const BloodMark &mark = bloodMarks[i];
				if ( mark.wetUntil <= gameLocal.time ) continue;
				idEntity *owner = mark.surface.GetEntity();
				if ( !owner || ( localSurface && owner != localSurface ) ) continue;
				idVec3 center = mark.point;
				if ( !localSurface && owner != this ) {
					const renderEntity_t &object = *owner->GetRenderEntity();
					center = object.origin + center * object.axis;
				}
				if ( ( p - center ).LengthSqr() <= Square( 0.5f * mark.size + 8.0f ) ) return true;
			}
		}
	}
	return false;
}

int idWorldspawn::WetBootSteps( const idVec3 &sole, const idVec3 &up, idEntity *ground ) const {
	if ( lastWetUntil <= gameLocal.time ) return 0;
	if ( !WetCellsNear( sole, NULL ) ) {
		// Lifts can carry a stain away from its original world cell.
		if ( ground == this || !ground ) return 0;
		const renderEntity_t &platform = *ground->GetRenderEntity();
		if ( !WetCellsNear( ( sole - platform.origin ) * platform.axis.Transpose(), ground ) ) return 0;
	}
	BloodMark foot;
	if ( !TraceBloodSurface( sole + up * 6.0f, sole - up * 12.0f, foot ) ) return 0;
	idEntity *surface = foot.surface.GetEntity();
	const idVec3 localUp = surface == this ? up : up * surface->GetRenderEntity()->axis.Transpose();
	if ( foot.normal * localUp < 0.65f ) return 0;

	int load = 0;
	for ( int y = BloodCell( foot.point.y - 48 ); y <= BloodCell( foot.point.y + 48 ); ++y ) {
		for ( int x = BloodCell( foot.point.x - 48 ); x <= BloodCell( foot.point.x + 48 ); ++x ) {
			for ( int i = bloodMarkCells.First( BloodCellKey( x, y ) ); i != -1; i = bloodMarkCells.Next( i ) ) {
				const BloodMark &mark = bloodMarks[i];
				if ( mark.wetUntil <= gameLocal.time || mark.surface.GetSpawnId() != foot.surface.GetSpawnId() ||
						mark.normal * foot.normal < 0.93f ) continue;
				const idVec3 offset = foot.point - mark.point;
				if ( idMath::Fabs( offset * mark.normal ) > 2.0f || offset.LengthSqr() > Square( 0.46f * mark.size ) ) continue;
				// The smear is elongated along its projection axis. Its empty corners do not wet a boot.
				if ( mark.sprite == 1 || mark.sprite == BLOOD_SKID ) {
					idVec3 left, down;
					( -mark.normal ).NormalVectors( left, down );
					float s, c;
					idMath::SinCos( mark.angle, s, c );
					const float u = offset * ( left * c - down * s ) / ( 0.46f * mark.size );
					const float width = mark.sprite == BLOOD_SKID ? 0.20f : 0.28f;
					const float v = offset * ( left * s + down * c ) / ( width * mark.size );
					if ( u * u + v * v > 1.0f ) continue;
				}
				load = Max( load, (mark.sprite == BLOOD_POOL || mark.size >= 68.0f) ? 6 : ( mark.size >= 48.0f ? 5 : 4 ) );
			}
		}
	}
	return load;
}

bool idWorldspawn::LeaveBootPrint( const idVec3 &sole, const idVec3 &up, idVec3 forward, bool right, int fade, bool claw ) {
	if ( bootPrintCount >= MAX_BOOT_PRINTS ) return false;
	BloodMark mark;
	if ( !TraceBloodSurface( sole + up * 6.0f, sole - up * 12.0f, mark ) ) return false;
	idEntity *surface = mark.surface.GetEntity();
	const idVec3 localUp = surface == this ? up : up * surface->GetRenderEntity()->axis.Transpose();
	if ( mark.normal * localUp < 0.65f ) return false;
	if ( surface != this ) forward *= surface->GetRenderEntity()->axis.Transpose();
	idVec3 left, down;
	( -mark.normal ).NormalVectors( left, down );
	// In the original sole texture the toes point toward the top (t = 0).
	mark.angle = idMath::ATan( forward * left, forward * down );
	mark.size = claw ? 20.0f : 16.5f;
	mark.sprite = (claw ? FIRST_CLAW : FIRST_BOOT) + 2 * fade + ( right ? 1 : 0 );
	mark.wetUntil = 0;
	bloodMarks.Append( mark );
	markedSurfaces[mark.surface.GetEntityNum()] = true;
	++bootPrintCount;
	if ( claw && g_debugDamage.GetBool() ) gameLocal.Printf("Claw print %d fade=%d at %s\n",int(right),fade,sole.ToString(1));
	ProjectBlood( mark );
	return true;
}

void idWorldspawn::DropBlood( const idVec3 &origin, const idVec3 &velocity, const idVec3 &gravity, int seed ) {
	if ( !g_decals.GetBool() || !g_bloodEffects.GetBool() || GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) return;
	idRandom random( seed ^ gameLocal.time );
	TraceBlood( origin, velocity * 0.22f + gravity * 92.0f, 132.0f, 18.0f + 12.0f * random.RandomFloat(), 2, random );
}

bool idWorldspawn::StainPieceImpact( const contactInfo_t &hit, const idVec3 &velocity, const idVec3 &gravity, int seed ) {
	if ( !g_decals.GetBool() || !g_bloodEffects.GetBool() || gameLocal.isMultiplayer ) return false;
	BloodMark mark;
	// The rigid hull may touch a grate or trim before the visible surface.
	if ( !TraceBloodSurface( hit.point + hit.normal * 4.0f, hit.point - hit.normal * 6.0f, mark ) ) return false;
	idEntity *surface = mark.surface.GetEntity();
	const idVec3 normal = surface == this ? mark.normal : mark.normal * surface->GetRenderEntity()->axis;
	if ( normal * hit.normal < 0.72f ) return false;
	idVec3 slide = velocity - normal * ( velocity * normal );
	const float slideSpeed = slide.Normalize();
	if ( slideSpeed < 18.0f ) {
		slide = gravity - normal * ( gravity * normal );
		slide.Normalize();
	}
	idRandom random( seed ^ gameLocal.time );
	mark.size = idMath::ClampFloat( 28.0f, 76.0f, 28.0f + slideSpeed * 0.14f );
	mark.sprite = BLOOD_SKID;
	const bool stored=StoreBlood(mark,slide,random);
	if ( stored && mark.paintable && surface==this && idMath::Fabs(normal*gravity)<.24f &&
	     -velocity*normal>175.f && mark.face!=WET_GRATE && g_goreExtras.GetBool() &&
	     !g_performanceMode.GetBool() && GorePressure()==0 ) AddBloodPieces(mark,2);
	return stored;
}

bool idWorldspawn::FindPoolFloor( const idVec3 &from, const idVec3 &gravity, float distance, BloodMark &mark ) const {
	if ( !TraceBloodSurface( from, from + gravity * distance, mark ) ) return false;
	idEntity *surface = mark.surface.GetEntity();
	const idVec3 normal = surface == this ? mark.normal : mark.normal * surface->GetRenderEntity()->axis;
	return normal * -gravity >= 0.72f;
}

static float WoundPoolSize( float radius, float maxSize, idRandom &random ) {
	return idMath::ClampFloat( 20.0f, maxSize, 18.0f + radius * 1.65f + 8.0f * random.RandomFloat() );
}

void idWorldspawn::StorePool( BloodMark &mark, float radius, int seed, bool charred, float maxSize ) {
	idRandom random( seed );
	mark.size = WoundPoolSize( radius, maxSize, random );
	mark.sprite = charred ? CHARRED_POOL : BLOOD_POOL;
	StoreBlood( mark, vec3_origin, random );
}

void idWorldspawn::CrawlMark( const idVec3 &from, const idVec3 &gravity, const idVec3 &travel, bool palm, bool right ) {
	if ( GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) return;
	BloodMark mark;
	if ( !FindPoolFloor( from - gravity*5, gravity, palm ? 16.0f : 30.0f, mark ) ) return;
	idRandom rng( gameLocal.time ^ int(from.x*23) );
	mark.sprite = palm ? (right ? CRAWL_RIGHT_PALM : CRAWL_LEFT_PALM) : CRAWL_DRAG;
	mark.size = palm ? 9.0f : 23.0f + 3.0f*rng.RandomFloat();
	StoreBlood( mark, travel, rng );
}

bool idWorldspawn::PlaceMachineOil( const idVec3 &from, const idVec3 &gravity, const idVec3 &travel, bool skid ) {
	if ( gameLocal.isMultiplayer || !g_decals.GetBool() || !g_bloodEffects.GetBool() || GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) return false;
	BloodMark mark;
	if ( !FindPoolFloor(from, gravity, skid ? 10.0f : 88.0f, mark) ) return false;
	idRandom rng( gameLocal.time ^ int(from.x * 17.0f) );
	mark.sprite = skid ? OIL_SKID : OIL_DROP;
	mark.size = skid ? 27.0f : 7.0f + rng.RandomFloat() * 4.0f;
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Pinky oil %s at %s\n", skid ? "skid" : "drop", mark.point.ToString(1) );
	return StoreBlood( mark, travel, rng );
}

void idWorldspawn::StainTriteDeath( const idEntity &source, const idVec3 &shot ) {
	if ( gameLocal.isMultiplayer || !g_decals.GetBool() || !g_bloodEffects.GetBool() || GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) return;
	const idVec3 center = source.GetPhysics()->GetAbsBounds().GetCenter();
	const idVec3 gravity = source.GetPhysics()->GetGravityNormal();
	idRandom random( source.entityNumber ^ gameLocal.time );
	BloodMark mark;
	if ( FindPoolFloor( center, gravity, 192.0f, mark ) ) {
		mark.sprite = BLOOD_TRITE;
		mark.size = 27.0f + 9.0f * random.RandomFloat();
		StoreBlood( mark, gravity, random );
	}
	idVec3 spray = shot - gravity * ( shot * gravity );
	if ( spray.Normalize() > 0.1f && TraceBloodSurface( center, center + spray * 64.0f, mark ) ) {
		mark.sprite = BLOOD_TRITE;
		mark.size = 14.0f + 6.0f * random.RandomFloat();
		StoreBlood( mark, spray, random );
	}
}

void idWorldspawn::PoolBlood( const idVec3 &center, const idVec3 &gravity, float radius, int seed, float fall, bool charred ) {
	if ( !g_decals.GetBool() || !g_bloodEffects.GetBool() || gameLocal.isMultiplayer || GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) return;
	BloodMark mark;
	if ( FindPoolFloor( center, gravity, Max(fall, radius + 9.0f), mark ) ) StorePool( mark, radius, seed, charred );
}

bool idWorldspawn::PoolBelowWound( idEntity &source, const idVec3 &outlet, int part, float radius, bool charred, bool *hasFloor ) {
	if ( hasFloor ) *hasFloor = false;
	if ( !g_decals.GetBool() || !g_bloodEffects.GetBool() || gameLocal.isMultiplayer || GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) return true;
	idPhysics *physics = source.GetPhysics();
	const idVec3 gravity = physics->GetGravityNormal();
	const bool chest = part == CHEST_POOL_PART;
	// Keep the waist and any pre-existing chest wound on independent clocks.
	const bool large = chest || part == MODEL_IMP_WAIST;
	const char *stepKey = chest ? "reprisal_chest_pool_step" : "reprisal_stump_waist_step";
	const idStr since = chest ? "reprisal_chest_pool_since" : va("reprisal_stump_pool_since_%d",part);
	const bool supported = physics->IsAtRest() || physics->HasGroundContacts();
	BloodMark mark;
	bool found = supported && FindPoolFloor( outlet - gravity * 4.0f, gravity, radius + 20.0f, mark );
	if ( !found && large && supported ) {
		// A prone wound can be below the floor skin. Start just above a nearby supporting contact,
		// keeping the ray beneath the wound even when a foot is on another stair.
		float nearest = Square(radius);
		const contactInfo_t *support = NULL;
		for ( int i = 0; i < physics->GetNumContacts(); ++i ) {
			const contactInfo_t &contact = physics->GetContact(i);
			if ( contact.entityNum == source.entityNumber || contact.normal * gravity > -0.72f ) continue;
			const idVec3 delta = contact.point - outlet;
			const float height = delta * gravity;
			const float lateral = (delta - gravity*height).LengthSqr();
			if ( lateral < nearest && idMath::Fabs(height) < radius+16.0f ) { nearest = lateral; support = &contact; }
		}
		if ( support ) {
			const float toPlane = (support->point-outlet)*support->normal / (gravity*support->normal);
			const idVec3 above = outlet + gravity*(toPlane-6.0f);
			found = FindPoolFloor( above, gravity, 12.0f, mark );
		}
	}
	if ( !found ) {
		if ( large ) source.spawnArgs.Delete(stepKey);
		source.spawnArgs.Delete( since );
		return false;
	}
	// Compare floor-local points so a resting body on a lift can bleed there.
	if ( hasFloor ) *hasFloor = true;
	const idStr ground = chest ? "reprisal_chest_pool_ground" : va("reprisal_stump_pool_ground_%d",part);
	const idStr point = chest ? "reprisal_chest_pool_point" : va("reprisal_stump_pool_point_%d",part);
	int restingSince;
	if ( !source.spawnArgs.GetInt( since, "-1", restingSince ) ||
	     source.spawnArgs.GetInt( ground ) != mark.surface.GetSpawnId() ||
	     (source.spawnArgs.GetVector(point) - mark.point).LengthSqr() > Square(2.5f) ) {
		if ( large ) source.spawnArgs.Delete(stepKey);
		source.spawnArgs.SetInt( since, gameLocal.time );
		source.spawnArgs.SetInt( ground, mark.surface.GetSpawnId() );
		source.spawnArgs.SetVector( point, mark.point );
		return false;
	}
	const int seed = source.entityNumber ^ (part * 197);
	const int settled = gameLocal.time - restingSince;
	if ( settled < 2000 ) {
		if ( large && !charred ) {
			const int step = settled >= 1250 ? 2 : settled >= 650 ? 1 : 0;
			if ( step > source.spawnArgs.GetInt(stepKey) ) {
				idRandom random(seed);
				mark.size = WoundPoolSize(radius,96.0f,random) * (step == 1 ? 0.40f : 0.73f);
				mark.angle = random.RandomFloat() * idMath::TWO_PI;
				ProjectMark( mark, "models/reprisal/gore/chest_seep", 0.5f, 0.5f, 1.25f, gameLocal.time );
				source.spawnArgs.SetInt(stepKey,step);
				if ( g_debugDamage.GetBool() ) gameLocal.Printf( "%s seep %s step %d at %s\n", chest ? "Chest" : "Waist", source.GetName(), step, mark.point.ToString(1) );
			}
		}
		return false;
	}
	StorePool( mark, radius, seed, charred, large ? 96.0f : 78.0f );
	// When the cut has settled, a smaller pool can spread onto the adjoining floor.
	if ( !large && !charred && GetWorldBloodCount() < g_bloodMarkLimit.GetInteger() ) {
		idVec3 center = mark.point;
		if ( mark.surface.GetEntity() != this ) {
			const renderEntity_t &surface = *mark.surface.GetEntity()->GetRenderEntity();
			center = surface.origin + center * surface.axis;
		}
		idRandom random( seed );
		idVec3 right, forward;
		gravity.NormalVectors( right, forward );
		float sn, cs;
		idMath::SinCos( random.RandomFloat() * idMath::TWO_PI, sn, cs );
		const idVec3 spread = ( right * cs + forward * sn ) * ( 12.0f + 0.65f * radius );
		const idVec3 from = center - gravity * 5.0f;
		for ( int sign = 1; sign >= -1; sign -= 2 ) {
			const idVec3 to = from + sign * spread;
			trace_t path;
			gameLocal.clip.TracePoint( path, from, to, MASK_SOLID, &source );
			BloodMark edge;
			if ( path.fraction < 1.0f || !FindPoolFloor( to, gravity, 10.0f, edge ) ||
			     edge.surface.GetSpawnId() != mark.surface.GetSpawnId() || edge.normal * mark.normal < 0.96f ||
			     idMath::Fabs( ( edge.point - mark.point ) * mark.normal ) > 2.5f ) continue;
			StorePool( edge, radius * 0.45f, seed ^ 971 );
			break;
		}
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Wound pool %s part %d at %s on %s\n", source.name.c_str(), part,
		mark.point.ToString(1), mark.surface.GetEntity()->name.c_str() );
	return true;
}

static idVec3 SmolderOrigin( const idEntity &source ) {
	const idPhysics *physics = source.GetPhysics();
	if ( physics->IsType( idPhysics_AF::Type ) ) return physics->GetOrigin() - physics->GetGravityNormal() * 4.0f;
	return physics->GetAbsBounds().GetCenter();
}

// Detached limbs and copied bodies have no AI think loop. One saved event
// follows the actual piece, including when its rigid body is sleeping.
void idWorldspawn::IgniteRemains( idEntity &part, int startTime ) {
	if ( gameLocal.isMultiplayer || !g_bloodEffects.GetBool() || part.IsHidden() ||
	     part.spawnArgs.GetBool("reprisal_pinky_loose") || part.spawnArgs.GetBool("remake_launcher_debris") ) return;
	if ( part.spawnArgs.FindKey("reprisal_dragon_loose") ) return;
	part.spawnArgs.SetInt("reprisal_dragon_loose", startTime < 0 ? gameLocal.time : startTime);
	part.spawnArgs.Delete("reprisal_piece_wet_until");
	part.spawnArgs.Delete("reprisal_fragment_wet");
	Event_BurnRemains(&part);
}

void idWorldspawn::Event_BurnRemains( idEntity *part ) {
	if ( !part || !part->spawnArgs.FindKey("reprisal_dragon_loose") ) return;
	const int now = gameLocal.time;
	const int age = now - part->spawnArgs.GetInt("reprisal_dragon_loose");
	if ( part->IsHidden() || age < 0 || !g_bloodEffects.GetBool() || gameLocal.isMultiplayer ) {
		part->spawnArgs.Delete("reprisal_dragon_loose");
		return;
	}
	const bool small = part->spawnArgs.GetBool("reprisal_flesh_fragment");
	const int grade = corpseGore::DragonBurnGrade(age);
	corpseGore::SetBurnGrade(*part,grade);
	const bool cooling = grade == 4;
	const idPlayer *viewer = gameLocal.GetLocalPlayer();
	const idVec3 up = -part->GetPhysics()->GetGravityNormal();
	const idVec3 center = SmolderOrigin(*part) + up * (small ? 1.0f : 2.4f);
	if ( now >= flameWindow ) { flameWindow = now + 90; flameCount = 0; }
	// Budget only the visible particles. Every piece reaches the final material.
	if ( viewer && !gameLocal.inCinematic && flameCount < 7 &&
	     (center-viewer->GetEyePosition()).LengthSqr() < Square(850.0f) && gameLocal.InPlayerPVS(part) ) {
		const char *fx = cooling ? "reprisal_remains_wisp" : small ? "reprisal_fragment_fire" : "reprisal_dragon_burn";
		corpseGore::EmitDrops(fx,center,up,part->entityNumber*173);
		++flameCount;
	}
	if ( age < corpseGore::DRAGON_REMAINS_END_MS ) PostEventMS(&EV_BurnRemains, cooling ? 263 : (small ? 157 : 116), part);
	else part->spawnArgs.Delete("reprisal_dragon_loose");
}

void idWorldspawn::StartCharredRemains( idEntity &source, bool torso ) {
	if ( gameLocal.isMultiplayer || !g_bloodEffects.GetBool() ) return;
	const int now = gameLocal.time;
	if ( torso && g_decals.GetBool() && !source.spawnArgs.FindKey( "reprisal_char_pool_end" ) ) {
		const int deadline = now + 15000;
		source.spawnArgs.SetInt( "reprisal_char_pool_end", deadline );
		PostEventMS( &EV_CharredPool, 700 + (source.entityNumber % 8) * 37, &source, deadline );
	}
	const idPlayer *viewer = gameLocal.GetLocalPlayer();
	const idVec3 center = SmolderOrigin( source );
	if ( !viewer || (center - viewer->GetEyePosition()).LengthSqr() > Square( 850.0f ) ) return;
	// Absolute deadlines survive saves with the existing world dictionary and event queue.
	// Settling fragments hand their remaining time to the floor and can still be batched.
	for ( int i = 0; i < 10; ++i ) {
		const idStr slot = va( "reprisal_smolder_slot_%d", i );
		if ( spawnArgs.GetInt( slot ) > now ) continue;
		const int until = now + 3200;
		spawnArgs.SetInt( slot, until );
		source.spawnArgs.SetInt( "reprisal_smolder_until", until );
		PostEventMS( &EV_Smolder, 1 + (source.entityNumber % 7) * 23, &source, vec3_origin, until, 0 );
		break;
	}
}

void idWorldspawn::Event_Smolder( idEntity *anchor, idVec3 &local, int until, int floor ) {
	if ( !anchor || gameLocal.time >= until || !g_bloodEffects.GetBool() ) return;
	if ( !floor && (anchor->IsHidden() || anchor->spawnArgs.GetInt( "reprisal_smolder_until" ) != until) ) return;
	const idPhysics *physics = anchor->GetPhysics();
	const idVec3 point = floor ? physics->GetOrigin() + local * physics->GetAxis() : SmolderOrigin( *anchor );
	const idPlayer *viewer = gameLocal.GetLocalPlayer();
	if ( !floor && anchor->spawnArgs.FindKey("rp_ash_due") && anchor->spawnArgs.GetInt("rp_ash_due")-gameLocal.time<=690 )
		corpseGore::AshStep(*anchor,point,viewer && (point-viewer->GetEyePosition()).LengthSqr()<Square(495.f) && gameLocal.InPlayerPVS(anchor));
	if ( viewer && (point - viewer->GetEyePosition()).LengthSqr() <= Square( 850.0f ) && (floor || gameLocal.InPlayerPVS( anchor )) ) {
		// Skeletons briefly burn on the existing, capped smoke timer.
		// No added light or thinker. Late pulses emit only the cooling plume.
		if ( !floor && until-gameLocal.time>1720 && g_goreExtras.GetBool() &&
		     anchor->GetRenderEntity() && ((anchor->GetRenderEntity()->burnedParts & MODEL_BURN_FRAME) || anchor->spawnArgs.FindKey("rp_ash_due")) && GorePressure()<2 ) {
			const auto *flame=static_cast<const idDeclParticle*>(declManager->FindType(DECL_PARTICLE,"reprisal_dragon_burn",false));
			if ( flame ) gameLocal.smokeParticles->EmitSmoke(flame,gameLocal.time,((anchor->entityNumber+gameLocal.time)&255)/256.f,point,mat3_identity,GoreParticleBudget());
		}
		const int left=until-gameLocal.time;
		if ( !floor && left>640 && g_goreExtras.GetBool() && !g_skipFX.GetBool() &&
		     GorePressure()<2 && (point-viewer->GetEyePosition()).LengthSqr()<Square(480.f) &&
		     (left>1560 || ((anchor->entityNumber+left/350)&1)) ) {
			if ( GorePressure()==0 && g_goreQuality.GetInteger()>=2 && left>1100 &&
				     gameLocal.time>=spawnArgs.GetInt("rp_embers_next") ) {
					spawnArgs.SetInt("rp_embers_next",gameLocal.time+205);
					corpseGore::EmitDrops("rp_falling_embers",point,idVec3(0,0,1),anchor->entityNumber^left);
				}
				const auto *spots=static_cast<const idDeclParticle*>(declManager->FindType(DECL_PARTICLE,"reprisal_cooling_coals",false));
			if ( spots ) gameLocal.smokeParticles->EmitSmoke(spots,gameLocal.time,((anchor->entityNumber^left)&255)/256.f,point,mat3_identity,GoreParticleBudget());
		}
		const idDeclParticle *puff = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, "reprisal_remains_wisp", false ) );
		if ( puff ) gameLocal.smokeParticles->EmitSmoke( puff, gameLocal.time, ((until ^ gameLocal.time) & 255) / 256.0f, point, mat3_identity, GoreParticleBudget() );
	}
	PostEventMS( &EV_Smolder, 350, anchor, local, until, floor );
}

void idWorldspawn::Event_CharredPool( idEntity *source, int until ) {
	if ( !source || source->IsHidden() || source->spawnArgs.GetInt( "reprisal_char_pool_end" ) != until ) return;
	// An open chest already owns its pool and follows the exact wound anchor.
	if ( source->IsType(idAnimatedEntity::Type) && static_cast<idAnimatedEntity *>(source)->TrackChestPool() ) {
		source->spawnArgs.Delete("reprisal_char_pool_end");
		return;
	}
	const idPhysics *physics = source->GetPhysics();
	const idVec3 down = physics->GetGravityNormal();
	const idVec3 center = SmolderOrigin( *source );
	idVec3 outlet = center;
	float nearest = idMath::INFINITY;
	// A ragdoll's union of rotated clip boxes can extend below the floor.
	// Use a supporting contact near its trunk to start the visible-surface trace.
	for ( int i = 0; i < physics->GetNumContacts(); ++i ) {
		const contactInfo_t &hit = physics->GetContact( i );
		if ( hit.normal * down > -0.72f || hit.entityNum == source->entityNumber ) continue;
		const idVec3 offset = hit.point - center;
		const float lateral = (offset - down * (offset * down)).LengthSqr();
		if ( lateral < nearest ) {
			nearest = lateral;
			outlet = hit.point - down * 3.0f;
		}
	}
	if ( gameLocal.time < until && !PoolBelowWound( *source, outlet, -1, 21.0f, true ) ) {
		PostEventMS( &EV_CharredPool, 650, source, until );
	} else {
		source->spawnArgs.Delete( "reprisal_char_pool_end" );
	}
}

void idWorldspawn::TransferCharredRemains( idEntity &source, idEntity &anchor, bool floor ) {
	// A scripted spawn can recycle the AI before its Dragon's Breath trail ends.
	if ( !floor ) {
		const int start = Max(source.spawnArgs.GetInt("reprisal_dragon_hit","-1"),source.spawnArgs.GetInt("reprisal_dragon_loose","-1"));
		if ( start >= 0 && gameLocal.time - start < corpseGore::DRAGON_REMAINS_END_MS ) IgniteRemains(anchor,start);
	}
	const int until = source.spawnArgs.GetInt( "reprisal_smolder_until" );
	if ( until > gameLocal.time ) {
		const idPhysics *to = anchor.GetPhysics();
		const idVec3 point = SmolderOrigin( source );
		idVec3 local = (point - to->GetOrigin()) * to->GetAxis().Transpose();
		source.spawnArgs.Delete( "reprisal_smolder_until" );
		if ( !floor ) anchor.spawnArgs.SetInt( "reprisal_smolder_until", until );
		PostEventMS( &EV_Smolder, 350, &anchor, local, until, static_cast<int>(floor) );
	}
	const int poolEnd = source.spawnArgs.GetInt( "reprisal_char_pool_end" );
	if ( !floor && poolEnd > gameLocal.time ) {
		source.spawnArgs.Delete( "reprisal_char_pool_end" );
		anchor.spawnArgs.SetInt( "reprisal_char_pool_end", poolEnd );
		PostEventMS( &EV_CharredPool, 650, &anchor, poolEnd );
	}
}

void idWorldspawn::SprayImpactSurface( const idVec3 &origin, idVec3 direction, float reach, bool heavy, int satelliteCount, idRandom &random, bool fragments ) {
	direction.Normalize();
	BloodMark center;
	if ( !TraceBloodSurface( origin, origin + reach * direction, center, NULL, true ) ) return;
	center.sprite = heavy ? BLOOD_FAN : 0;
	center.size = ( heavy ? 80.0f : 64.0f ) + 16.0f * random.RandomFloat();
	if ( StoreBlood( center, direction, random ) && fragments ) AddBloodPieces(center,3);
	if ( satelliteCount == 0 || GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) return;

	idVec3 point = center.point, normal = center.normal;
	if ( center.surface.GetEntity() != this ) {
		const renderEntity_t &surface = *center.surface.GetEntity()->GetRenderEntity();
		point = surface.origin + point * surface.axis;
		normal *= surface.axis;
	}
	idVec3 across, down;
	normal.NormalVectors( across, down );
	const float phase = random.RandomFloat() * idMath::TWO_PI;
	for ( int i = 0; i < satelliteCount && GetWorldBloodCount() < g_bloodMarkLimit.GetInteger(); ++i ) {
		float sine, cosine;
		idMath::SinCos( phase + i * ( idMath::TWO_PI / satelliteCount ) + 0.35f * random.CRandomFloat(), sine, cosine );
		const float ring = heavy ? 31.0f + 32.0f * random.RandomFloat() : 24.0f + 21.0f * random.RandomFloat();
		const float radius = ( i & 1 ) ? ring * 1.45f : ring;
		// Each droplet must have a clear path from the wound, even at a doorway or crate edge.
		const idVec3 ray = point + radius * ( across * cosine + down * ( 0.8f * sine ) ) - normal * 2.0f - origin;
		const float size = ( heavy ? 23.0f : 16.0f ) + 13.0f * random.RandomFloat();
		TraceBlood( origin, ray, Min( reach, ray.Length() ), size, i == 0 ? 1 : 2, random );
	}
}

// One radial spray per torn body. The larger sheets and finer jets share
// their directions with the surface traces. No new debris physics or events.
// Wall hits are picked at the height of the burst. Keep the best face in each
// direction instead of painting once per pellet, fragment, or piece of trim.
void idWorldspawn::BurstWallBlood( idEntity &source, const idVec3 &center ) {
	if ( gameLocal.isMultiplayer || !g_decals.GetBool() || !g_bloodEffects.GetBool() ||
	     GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() || source.IsHidden() ) return;
	const int now=gameLocal.time;
	if ( now < source.spawnArgs.GetInt("reprisal_wall_splash_until") ) return;
	source.spawnArgs.SetInt("reprisal_wall_splash_until",now+180);
	CeilingBlood(source,center);
	const idVec3 up=-source.GetPhysics()->GetGravityNormal();
	idVec3 a,b;
	up.NormalVectors(a,b);
	struct Face { BloodMark hit; idVec3 normal; float score; };
	Face faces[4];
	int count=0;
	const float range=128.0f;
	// Keep a full circle of wall samples, even during heavy frame drops.
	// Six directions still put a ray within 30 degrees of each wall.
	const int samples = g_goreQuality.GetInteger()<0 || GorePressure()>=3 ? 4 : GorePressure()==2 ? 6 : GorePressure()==1 ? 8 : 12;
	for ( int i=0; i<samples; ++i ) {
		const float angle=i*(idMath::TWO_PI/samples);
		const idVec3 dir=a*idMath::Cos(angle)+b*idMath::Sin(angle);
		BloodMark hit = {};
		if ( !TraceBloodSurface(center,center+dir*range,hit,NULL,true) ) continue;
		idEntity *surface=hit.surface.GetEntity();
		idVec3 normal=hit.normal, point=hit.point;
		if ( surface!=this ) {
			if ( !surface || !surface->IsType(idStaticEntity::Type) ) continue;
			const renderEntity_t *model=surface->GetRenderEntity();
			normal*=model->axis;
			point=model->origin+point*model->axis;
		}
		const float incidence=-(normal*dir);
		if ( incidence<.78f || idMath::Fabs(normal*up)>.33f ) continue;
		const float score=(point-center).Length()+range*(1.0f-incidence);
		int j=0;
		while ( j<count && normal*faces[j].normal<.86f ) ++j;
		if ( j==count ) {
			if ( count==4 ) continue;
			++count;
		} else if ( score>=faces[j].score ) continue;
		faces[j].hit=hit;
		faces[j].normal=normal;
		faces[j].score=score;
	}
	idRandom rng( (source.entityNumber*139)^now );
	for ( int i=0; i<count && GetWorldBloodCount()<g_bloodMarkLimit.GetInteger(); ++i ) {
		BloodMark &mark=faces[i].hit;
		mark.sprite=BLOOD_FAN;
		mark.size=138.0f+18.0f*rng.RandomFloat();
		const int before=bloodMarks.Num();
		StoreBlood(mark,-faces[i].normal,rng);
		if ( before==bloodMarks.Num() ) continue;
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Burst wall %s at %s normal %s size %.0f\n",
			source.GetName(),mark.point.ToString(1),faces[i].normal.ToString(2),mark.size);
	}
}

void idWorldspawn::BlastBlood( idEntity &source, const idVec3 &center, const char *damageName ) {
	if ( gameLocal.isMultiplayer || !g_bloodEffects.GetBool() || source.IsHidden() ) return;
	const int now = gameLocal.time;
	if ( now >= blastWindow ) { blastWindow = now + 180; blastCount = 0; }
	const idPlayer *viewer = gameLocal.GetLocalPlayer();
	const bool visible = viewer && (center-viewer->GetEyePosition()).LengthSqr() < Square(1600.0f) &&
	                     gameLocal.InPlayerPVS( &source );
	// Environmental barrels retain their original four ribbons and limb marks.
	const bool barrel = !idStr::Icmp( damageName, "damage_explodingbarrel" );
	const bool decals = !barrel && g_decals.GetBool() && GetWorldBloodCount() < g_bloodMarkLimit.GetInteger();
	if ( (!visible && !decals) || blastCount >= 8 ) return;
	if ( decals && (!idStr::Icmp(damageName,"damage_rocketDirect") || !idStr::Icmp(damageName,"damage_rocketSplash")) )
		BurstWallBlood(source,center);
	// Crowds share a short-lived budget. Detached parts and scorch damage are independent.
	static const int fullPlumes[] = { 1, 2, 3, 4 };
	const bool full = visible && !barrel && g_goreQuality.GetInteger()>=0 && GorePressure()<3 && blastCount < fullPlumes[idMath::ClampInt(0,3,g_goreQuality.GetInteger()-GorePressure())];
	++blastCount;
	const int before = GetWorldBloodCount();
	const int seed = source.entityNumber * 137;
	idRandom scatter( now ^ seed ), marks( now ^ seed ^ 313 );
	const idVec3 up = -source.GetPhysics()->GetGravityNormal();
	idVec3 side, across;
	up.NormalVectors( side, across );
	const float phase = scatter.RandomFloat() * idMath::TWO_PI;
	const int jets = barrel ? 4 : (full ? 8 : 3);
	if ( full && g_goreExtras.GetBool() && g_goreQuality.GetInteger()>GorePressure() &&
	     blastCount<=2 && now>=spawnArgs.GetInt("reprisal_aerosol_at") &&
	     (center-viewer->GetEyePosition()).LengthSqr()<Square(710.f) ) {
		spawnArgs.SetInt("reprisal_aerosol_at",now+180+GorePressure()*140);
		corpseGore::EmitDrops("reprisal_aerosol",center+up*4,up,seed+7);
	}
	if ( full || barrel ) corpseGore::EmitDrops( "reprisal_blast_plume", center, up, seed );
	if ( full ) {
		corpseGore::EmitDrops( "reprisal_blast_stream", center, up + side * scatter.CRandomFloat() * 0.38f, seed ^ 79 );
		if ( decals && !CeilingBlood(source,center) ) TraceBlood( center, up + across * 0.22f, 182.0f, 52.0f, 2, marks );
	}
	for ( int i = 0; i < jets; ++i ) {
		float sn, cs;
		idMath::SinCos( phase + i * (idMath::TWO_PI / jets) + 0.16f * scatter.CRandomFloat(), sn, cs );
		const idVec3 radial = side * cs + across * sn;
		const float rise = barrel ? 0.32f + 0.30f * scatter.RandomFloat() :
		                   ((i & 1) ? 0.54f : 0.04f) + 0.23f * scatter.CRandomFloat();
		const idVec3 jet = radial + up * rise;
		if ( visible ) {
			const char *effect = full && (i % 4 == 0) ? "reprisal_blast_stream" : "reprisal_blood_ribbon";
			corpseGore::EmitDrops( effect, center + up * (rise * 6.0f), jet, seed ^ (i + 17) );
		}
		if ( !decals || GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) continue;
		const float reach = 188.0f + 84.0f * marks.RandomFloat();
		const float size = 51.0f + 29.0f * marks.RandomFloat();
		// In the open, carry the spray down to the floor. Every ray starts
		// inside the burst, so the first solid surface occludes the stain.
		if ( !TraceBlood( center, jet, reach, size, BLOOD_FAN, marks ) )
			TraceBlood( center, radial - up * (0.32f + 0.41f * marks.RandomFloat()), reach, size, 1, marks );
		if ( full ) TraceBlood( center, radial + up * (rise - 0.26f), reach, size * 0.59f, 2, marks );
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Blast spray %s %s jets=%d visible=%d marks=%d\n",
		source.GetName(), damageName, jets, visible, GetWorldBloodCount() - before );
}

void idWorldspawn::SprayBlood( idEntity *source, const idVec3 &origin, const idVec3 &direction, bloodSpray_t kind ) {
	if ( !source || gameLocal.isMultiplayer || !g_bloodEffects.GetBool() || !g_decals.GetBool() ||
	     GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) return;
	if ( source->IsType( idAFAttachment::Type ) ) {
		idEntity *body = static_cast<idAFAttachment *>( source )->GetBody();
		if ( body ) source = body;
	}
	// Close, non-lethal contacts can spatter the current weapon too.
	if ( g_goreExtras.GetBool() && source->IsType(idAI::Type) && source->health>0 &&
	     !source->spawnArgs.GetBool("reprisal_bench_target") ) {
		idPlayer *p=gameLocal.GetLocalPlayer();
		if ( p && p->health>0 && !gameLocal.inCinematic && !p->objectiveSystemOpen ) {
			const idVec3 delta=origin-p->GetEyePosition();
			if ( delta.LengthSqr()<Square(kind==BULLET_SPRAY?83.f:128.f) && p->viewAngles.ToForward()*delta>6.f &&
			     gameLocal.time>=p->spawnArgs.GetInt("reprisal_next_hand_mark") ) {
				trace_t channel;
				gameLocal.clip.TracePoint(channel,p->GetEyePosition(),origin,MASK_SOLID,p);
				if ( channel.fraction>=.995f || gameLocal.GetTraceEntity(channel)==source ) {
					const idStr equipped=p->EquippedGunName();
					corpseGore::StainGear(*p,equipped,(delta*p->viewAngles.ToMat3()[1])/Max(15.f,delta.LengthFast()*.62f));
				}
			}
		}
	}
	const bool severed = kind == SEVER_SPRAY || kind == CHEST_SPRAY;
	const bool heavy = kind != BULLET_SPRAY;
	if ( kind == SEVER_SPRAY ) CeilingBlood(*source,origin);
	const int now = gameLocal.time;
	if ( !severed ) {
		// The projectile and the actor's wound callback can report the same contact.
		if ( source->spawnArgs.GetInt( "reprisal_last_blood_contact", "-1" ) == now ) return;
		source->spawnArgs.SetInt( "reprisal_last_blood_contact", now );
	}

	idRandom random( now ^ ( source->entityNumber << 8 ) ^ GetWorldBloodCount() );
	const idVec3 gravity = source->GetPhysics()->GetGravityNormal();
	idVec3 forward = direction;
	if ( forward.Normalize() < 0.01f ) forward = -gravity;
	idVec3 side, vertical;
	forward.NormalVectors( side, vertical );
	const float reach = severed ? 400.0f : ( heavy ? 365.0f : 312.0f );
	const idVec3 alongFloor = forward - gravity * ( forward * gravity );

	if ( !heavy && now - source->spawnArgs.GetInt( "remake_last_world_blood", "-200" ) < 100 ) {
		// Intervening automatic rounds still paint one small splash. Drops fall when they miss a wall.
		const idVec3 spray = forward + side * ( 0.76f * random.CRandomFloat() ) + vertical * ( 0.49f * random.CRandomFloat() );
		const float size = 19.0f + 15.0f * random.RandomFloat();
		if ( !TraceBlood( origin, spray, reach, size, 2, random ) )
			TraceBlood( origin, gravity + alongFloor * ( 0.5f + random.RandomFloat() ), 200.0f, size, 2, random );
		return;
	}
	if ( !severed ) source->spawnArgs.SetInt( "remake_last_world_blood", now );
	// Pieces from the same explosion each leave a central splash, with one shared outer plume.
	const bool full = !severed || source->spawnArgs.GetInt( "reprisal_last_sever_fan", "-1" ) != now;
	if ( severed && full ) source->spawnArgs.SetInt( "reprisal_last_sever_fan", now );
	const idVec3 wallSpray = forward + side * ( 0.24f * random.CRandomFloat() ) + vertical * ( 0.15f * random.CRandomFloat() );
	// Keep the main strike on every victim. Share only the secondary
	// projection work between victims of the same volley.
	GoreParticleBudget();
	static const int density[] = { 25, 55, 100, 100 };
	const int percent = density[burstTier];
	const int satellites = full ? Min(sprayLeft, ((severed?14:heavy?9:5)*percent+50)/100) : 0;
	sprayLeft -= satellites;
	const bool spatters = full && kind==SEVER_SPRAY && satellites;
	SprayImpactSurface( origin, wallSpray, reach, heavy, satellites, random, spatters );
	const idVec3 floorSpray = gravity + alongFloor * ( 0.4f + random.RandomFloat() ) + side * ( 0.62f * random.CRandomFloat() );
	TraceBlood( origin, floorSpray, 220.0f, ( heavy ? 69.0f : 51.0f ) + 21.0f * random.RandomFloat(), 1, random, spatters );
	if ( !full || !sprayLeft || GetWorldBloodCount() >= g_bloodMarkLimit.GetInteger() ) return;

	idVec3 lateral, tangent;
	gravity.NormalVectors( lateral, tangent );
	const float phase = random.RandomFloat() * idMath::TWO_PI;
	const int rays = Min(sprayLeft, ((severed?16:heavy?10:6)*percent+50)/100);
	sprayLeft -= rays;
	for ( int i = 0; i < rays && GetWorldBloodCount() < g_bloodMarkLimit.GetInteger(); ++i ) {
		float sine, cosine;
		idMath::SinCos( phase + i * ( idMath::TWO_PI / rays ) + 0.23f * random.CRandomFloat(), sine, cosine );
		const idVec3 radial = lateral * cosine + tangent * sine;
		const float travel = ( heavy ? 55.0f : 33.0f ) + 79.0f * random.RandomFloat();
		const idVec3 rise = radial * travel - gravity * ( 13.0f + 31.0f * random.RandomFloat() );
		const float size = 24.0f + 23.0f * random.RandomFloat();
		if ( !TraceBlood( origin, rise, rise.Length(), size, 2, random ) ) {
			const idVec3 fall = radial * ( 19.0f + 35.0f * random.RandomFloat() ) + gravity * 124.0f;
			TraceBlood( origin + rise, fall, fall.Length(), size, i & 1 ? 1 : 2, random );
		}
	}
	if ( heavy || random.RandomInt( 3 ) == 0 ) {
		const idVec3 highSpray = -gravity + alongFloor * 0.38f + side * ( 0.53f * random.CRandomFloat() );
		TraceBlood( origin, highSpray, heavy ? 155.0f : 107.0f, 22.0f + 15.0f * random.RandomFloat(), 2, random );
	}
	if ( severed ) {
		if ( kind == SEVER_SPRAY && !source->spawnArgs.GetInt("remake_sever_mask") && !source->spawnArgs.GetBool("remakeCorpse") )
			PoolBlood( origin, gravity, 29.0f, source->entityNumber ^ now, 155.0f );
		for ( int i = 0; i < 4; ++i ) {
			const float spread = ( (i & 1) ? 1.0f : -1.0f ) * ( 0.28f + 1.05f * random.RandomFloat() );
			TraceBlood( origin, forward + side * spread + vertical * random.CRandomFloat(), reach, 28 + 24 * random.RandomFloat(), 2, random );
		}
	}
}
