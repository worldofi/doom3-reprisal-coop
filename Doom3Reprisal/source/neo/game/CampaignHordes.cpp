#include "sys/platform.h"
#include "framework/CampaignSkill.h"
#include "framework/CampaignPlus.h"
#include "Game_local.h"
#include "Item.h"
#include "Player.h"
#include "WorldSpawn.h"
#include "Misc.h"
#include "Mover.h"
#include "BrittleFracture.h"
#include "Trigger.h"
#include "Target.h"
#include "Fx.h"
#include "ai/AI.h"
#include "ai/AAS.h"
#include "gamesys/SysCvar.h"
#include "tools/compilers/aas/AASFile.h"
#include "CampaignHordes.h"
#include "CorpseGore.h"
#include "Light.h"

namespace {

enum HeavyFamily { LIGHT, REVENANT, HELL_KNIGHT, MANCUBUS, ARCH_VILE, COMMANDO, PINKY, NUM_FAMILIES };

HeavyFamily GetHeavyFamily( const idDict &definition ) {
	static const char *const names[] = { "", "monster_demon_revenant", "monster_demon_hellknight",
	                                    "monster_demon_mancubus", "monster_demon_archvile", "monster_zombie_commando",
	                                    "monster_demon_pinky" };
	const char *script = definition.GetString( "scriptobject" );
	const char *classname = definition.GetString( "classname" );
	for ( int i = REVENANT; i < NUM_FAMILIES; ++i ) {
		const int len = idStr::Length( names[i] );
		if ( ( !idStr::Icmpn( script, names[i], len ) && ( !script[len] || script[len] == '_' ) ) ||
		     ( !idStr::Icmpn( classname, names[i], len ) && ( !classname[len] || classname[len] == '_' ) ) )
			return static_cast<HeavyFamily>( i );
	}
	return LIGHT;
}

struct EntryPoint {
	idStr name;
	idStr monster;
	idVec3 origin;
	float yaw;
	idBounds bounds;
	idAAS *aas;
	bool canTeleport;
	HeavyFamily family = LIGHT;
	bool portalOnly = false;
	bool alternateCommando = false;
};

// The save dictionary is authoritative on load and on scripted overrides.
struct Progress {
	int spawned = 0;
	int limit = 0;
	int due = 0;
	int expires = 0;
};

struct Wave {
	idStr anchor;
	idVec3 origin;
	idStr saveKey;
	idStr portalKey;
	int counts[6];
	idList<EntryPoint> entries;
	idList<EntryPoint> shieldLanes;
	idStr shieldKey;
	int nextShieldCheck = 0;
	mutable idStr lastProgressText;
	mutable Progress lastProgress;
};

// Geometry and the parsed cache are rebuilt on every new map and restore.
idList<Wave> waves;
// The bonus Berserk waves run alongside the retail trigger and kill-counter chain.
// All mutable phase/arrival information lives in the normal save dictionaries.
const char *const berserkAnchor = "monster_demon_hellknight_9";
const char *const berserkPhaseKey = "remake_berserk_phase";
const char *const warningFx = "fx/remake_berserk_flank_warning";
const char *const independentArenaKey = "remake_berserk_reserves";
enum ArenaPhase { ARENA_OFF, FRONT, WARNING, FLANK, KNIGHT, FINISHED };
int berserkWave = -1;
idList<EntryPoint> frontLanes, flankLanes;
idList<EntryPoint> knightLanes;
idVec3 warningOrigin;
idStr mapName;
EntryPoint reserveImp;
bool hasReserveImp;
const char *const heavySpacingKey = "reprisal_reserve_lights_due";
const char *const heavyUntilKey = "reprisal_reserve_heavy_until";
const char *const heavyOriginKey = "reprisal_reserve_heavy_origin";
const float encounterRadius = 1600.0f;
const int heavySpacingWindow = 25000;
const char *const commandoTurn = "reprisal_next_reserve_commando";
int nextCheck;
idEntityPtr<idAI> exitCaller;
int nextExitScan, exitCueAt;
int hiddenActorFrame = -1;
struct ActorFootprint {
	const idEntity *actor;
	idBounds bounds;
};
idList<ActorFootprint> hiddenActorBounds;
const int liveCap[] = { 0, 0, 7, 10, 14, 18 };
const int arrivalTime[] = { 0, 0, 1700, 1400, 1100, 900 };
const int encounterIdle = 8000;
const float arrivalClearance = 512.0f;
const float waveRadius = 1450.0f;
const int walkFlags = TFL_WALK | TFL_AIR;

bool ReadProgress( const Wave &wave, Progress &progress ) {
	const char *value = gameLocal.world->spawnArgs.GetString( wave.saveKey );
	if ( !*value ) return false;
	// Both the music and encounter controllers poll these same values.
	// Compare the text, never an address into the mutable key/value pool.
	if ( wave.lastProgressText.Cmp(value) != 0 ) {
		Progress parsed;
		if ( sscanf( value, "%d %d %d %d", &parsed.spawned, &parsed.limit, &parsed.due, &parsed.expires ) != 4 ) return false;
		wave.lastProgress = parsed;
		wave.lastProgressText = value;
	}
	progress = wave.lastProgress;
	return true;
}

void StoreProgress( const Wave &wave, const Progress &p ) {
	wave.lastProgressText = va( "%d %d %d %d", p.spawned, p.limit, p.due, p.expires );
	wave.lastProgress = p;
	gameLocal.world->spawnArgs.Set( wave.saveKey, wave.lastProgressText );
}

int Skill() {
	return CampaignSkill::Tier( g_skill.GetInteger() );
}

bool PlusRun() {
	const idPlayer *player = gameLocal.GetLocalPlayer();
	return !gameLocal.isMultiplayer && player && player->spawnArgs.GetBool( "rp_ng_plus" );
}

static int EncounterPercent(bool wave) {
	if (gameLocal.isMultiplayer || CampaignSkill::OneLife(g_skill.GetInteger())) return 100;
	const int style=cvarSystem->GetCVarInteger("g_campaignStyle");
	if (style==2) return wave?0:25;
	return style==1?cvarSystem->GetCVarInteger(wave?"g_campaignWaves":"g_campaignResidents"):100;
}
int WaveSkill() { return PlusRun() ? Max( 2, Skill() ) : Skill(); }

int Tickets( const Wave &wave ) {
	const bool scripted = berserkWave >= 0 && &wave == &waves[berserkWave];
	const int base=CampaignPlus::ReserveLimit( Skill(), wave.counts, !scripted && PlusRun() );
	return scripted?base:(base*EncounterPercent(true)+50)/100;
}

bool Playing( const idPlayer *player ) {
	return player && gameLocal.world && !gameLocal.isMultiplayer && !gameLocal.inCinematic &&
	       !gameLocal.GetCamera() && !player->GetPrivateCameraView() && !player->spectating &&
	       !player->IsHidden() && player->health > 0 && g_monsters.GetBool();
}

// Follow only relays whose next activation can actually release a closed door.
bool ReleasesDoor( const idEntity &source, int depth ) {
	if ( depth > 4 ) return false;
	const bool togglesLock = source.IsType( idTarget_LockDoor::Type );
	for ( int i = 0; i < source.targets.Num(); ++i ) {
		idEntity *target = source.targets[i].GetEntity();
		if ( !target ) continue;
		if ( target->IsType( idDoor::Type ) ) {
			idDoor *door = static_cast<idDoor *>( target );
			if ( door->IsLocked() || (!togglesLock && !door->IsOpen() && door->spawnArgs.GetBool( "no_touch" )) ) return true;
		} else if ( !togglesLock ) {
			const bool ready = target->IsType( idTrigger_Count::Type ) &&
			                   static_cast<idTrigger_Count *>( target )->OneActivationLeft();
			const bool relay = target->IsType( idTrigger_Multi::Type ) &&
			                   static_cast<idTrigger_Multi *>( target )->CanRelayExit( gameLocal.time );
			if ( (ready || relay || target->IsType( idTarget_LockDoor::Type )) && ReleasesDoor( *target, depth + 1 ) ) return true;
		}
	}
	return false;
}

void CheckExitCaller( idPlayer *player ) {
	if ( gameLocal.time < nextExitScan || !mapName.Length() ) return;
	nextExitScan = gameLocal.time + 700;
	idAI *last = NULL;
	if ( Playing( player ) && !player->objectiveSystemOpen ) {
		for ( idActor *actor = player->enemyList.Next(); actor; actor = actor->enemyNode.Next() ) {
			if ( !actor->IsType( idAI::Type ) || actor->health <= 0 || actor->IsHidden() ||
			     (actor->GetPhysics()->GetOrigin() - player->GetPhysics()->GetOrigin()).LengthSqr() > Square( encounterRadius ) ) continue;
			if ( last ) { last = NULL; break; }
			last = static_cast<idAI *>( actor );
		}
	}
	if ( !last || !ReleasesDoor( *last, 0 ) || player->CanSee( last, false ) || last->CanSee( player, false ) ) {
		exitCaller = NULL;
		return;
	}
	if ( exitCaller.GetEntity() != last ) {
		exitCaller = last;
		exitCueAt = gameLocal.time + 6500;
		return;
	}
	if ( gameLocal.time < exitCueAt || gameLocal.time < last->spawnArgs.GetInt( "reprisal_exit_call_after" ) ) return;
	const char *key = *last->spawnArgs.GetString( "snd_chatter_combat" ) ? "snd_chatter_combat" : "snd_sight";
	last->StartSound( key, SND_CHANNEL_VOICE, 0, false, NULL );
	last->spawnArgs.SetInt( "reprisal_exit_call_after", gameLocal.time + 22000 );
}

// Fixed encounters use ordinary map actors. Their AI and deaths follow the retail save path.
void PlaceMapGuards( idMapFile &map, const idDict &catalog, const char *prefix, const char *fixedClass ) {
	for ( const idKeyValue *row = catalog.MatchPrefix( prefix ); row; row = catalog.MatchPrefix( prefix, row ) ) {
		const char *name = row->GetKey().c_str() + idStr::Length( prefix );
		if ( !*name || map.FindEntity(name) ) continue;
		// Stable subset on map entry. No retail actor or scripted wave is removed.
		unsigned int hash=2166136261u;
		for (const char *k=name;*k;k++) hash=(hash^static_cast<unsigned char>(*k))*16777619u;
		if (int(hash%100)>=EncounterPercent(false)) continue;
		idVec3 origin;
		float yaw;
		char type[96];
		const char *classname = fixedClass;
		if ( fixedClass ) {
			if ( sscanf(row->GetValue(), "%f %f %f %f", &origin.x, &origin.y, &origin.z, &yaw) != 4 ) continue;
		} else {
			if ( sscanf(row->GetValue(), "%95s %f %f %f %f", type, &origin.x, &origin.y, &origin.z, &yaw) != 5 ) {
				gameLocal.Warning( "Invalid resident placement %s", name );
				continue;
			}
			const idDict *def = gameLocal.FindEntityDefDict( type, false );
			if ( !def || idStr::Icmpn(type, "monster_", 8) || idStr::Icmp(def->GetString("spawnclass"), "idAI") ) {
				gameLocal.Warning( "Invalid resident monster %s for %s", type, name );
				continue;
			}
			classname = type;
		}
		idMapEntity *placed = new idMapEntity;
		placed->epairs.Set( "classname", classname );
		placed->epairs.Set( "name", name );
		placed->epairs.SetVector( "origin", origin );
		placed->epairs.SetFloat( "angle", yaw );
		if ( !fixedClass ) {
			// Optional "wake <resident>" binds the existing map trigger to
			// a preplaced actor. No extra spawn, script, or wave ticket.
			const char *gateName=catalog.GetString(va("wake %s",name));
			idMapEntity *gate=*gateName?map.FindEntity(gateName):NULL;
			if ( gate && !idStr::Icmp(gate->epairs.GetString("classname"),"trigger_once") ) {
				placed->epairs.SetBool("trigger",true);
				placed->epairs.Set("anim","idle");
				placed->epairs.SetBool("rp_wait_for_gate",true);
				gate->epairs.Set(va("target_rp_%s",name),name);
			} else {
				placed->epairs.SetBool("ambush",true);
			}
			// Only optional, unscripted residents on the campaign floor.
			// A map gate, the lift escort and the morgue scene own their actors.
			if ( !gate && !idStr::Icmp(classname,"monster_zombie_maint") &&
			     (!idStr::Icmp(name,"reprisal_post_enpro_01") ||
			      !idStr::Icmp(name,"reprisal_post_recycling1_02") || !idStr::Icmp(name,"reprisal_post_delta5_02") ||
			      !idStr::Icmp(name,"reprisal_post_site3_04")) )
				placed->epairs.SetBool("rp_feign_pending",true);
			if ( !idStr::Icmp(classname,"monster_zsec_machinegun") )
				placed->epairs.SetBool("reprisal_grenadier",true);
			if ( !gate && !idStr::Icmp(classname,"monster_demon_imp") && !idStr::Icmpn(name,"reprisal_post_",14) && !strstr(name,"hell") && !strstr(name,"caverns") )
				placed->epairs.SetBool("reprisal_perch",true);
		}
		map.AddEntity( placed );
	}
}

void PlaceCampaignGuards( idMapFile &map, const idDict &catalog ) {
	const char *replace = catalog.GetString( "plasma replace" );
	idMapEntity *guard = *replace ? map.FindEntity( replace ) : NULL;
	if ( guard ) {
		const char *type = guard->epairs.GetString( "classname" );
		if ( !idStr::Icmp( type, "monster_zsec_machinegun" ) || !idStr::Icmp( type, "monster_zsec_shotgun" ) ) {
			guard->epairs.Set( "classname", "monster_zsec_plasma" );
			if ( catalog.GetBool( "plasma rifle drop" ) ) {
				guard->epairs.Set( "def_dropDeathItem9", "moveable_item_plasmagun" );
				guard->epairs.SetInt( "reprisal_cell_drop_one_in", 1 );
			}
		}
	}
	PlaceMapGuards( map, catalog, "plasma guard ", "monster_zsec_plasma" );
	PlaceMapGuards( map, catalog, "resident ", NULL );
}

bool ResolveMonster( EntryPoint &entry ) {
	const idDict *definition = gameLocal.FindEntityDefDict( entry.monster, false );
	if ( !definition || idStr::Icmp( definition->GetString( "spawnclass" ), "idAI" ) ) return false;

	idVec3 size;
	if ( !definition->GetVector( "mins", NULL, entry.bounds[0] ) || !definition->GetVector( "maxs", NULL, entry.bounds[1] ) ) {
		if ( !definition->GetVector( "size", NULL, size ) ) return false;
		entry.bounds[0].Set( -0.5f * size.x, -0.5f * size.y, 0 );
		entry.bounds[1].Set( 0.5f * size.x, 0.5f * size.y, size.z );
	}
	entry.family = GetHeavyFamily( *definition );
	entry.aas = gameLocal.GetAAS( definition->GetString( "use_aas" ) );
	entry.canTeleport = !entry.monster.IcmpPrefix( "monster_demon_" );
	return entry.aas && entry.aas->GetSettings();
}

bool ReadEntry( idMapFile &map, const char *token, EntryPoint &entry, const idDict *catalog = NULL ) {
	idStr site = token;
	const int separator = site.Find( '@' );
	if ( separator >= 0 ) {
		entry.monster = site.c_str() + separator + 1;
		site.CapLength( separator );
	}
	idMapEntity *source = map.FindEntity( site );
	const char *coords = catalog ? catalog->GetString( va( "point %s", site.c_str() ) ) : "";
	if ( catalog && !*coords ) coords = catalog->GetString( va( "berserk_point %s", site.c_str() ) );
	if ( *coords ) {
		if ( !entry.monster.Length() || sscanf( coords, "%f %f %f %f", &entry.origin.x, &entry.origin.y, &entry.origin.z, &entry.yaw ) != 4 ) return false;
	} else {
		if ( !source || !source->epairs.GetVector( "origin", NULL, entry.origin ) ) return false;
		idMat3 rotation;
		entry.yaw = source->epairs.GetMatrix( "rotation", NULL, rotation ) ? rotation.ToAngles().yaw : source->epairs.GetFloat( "angle" );
	}
	entry.name = site;
	if ( !entry.monster.Length() ) entry.monster = source->epairs.GetString( "classname" );
	if ( entry.monster.IcmpPrefix( "monster_" ) ) return false;
	return ResolveMonster( entry );
}

// Measure the gap between both collision hulls, also reserving the space
// the player is about to run through. Looking the other way grants no exception.
bool HasArrivalClearance( const idBounds &actorBounds, const idPlayer *player, float clearance ) {
	const idPhysics *physics = player->GetPhysics();
	idVec3 travel = physics->GetLinearVelocity(); // one second of horizontal travel
	travel.z = 0;
	travel.Truncate( 320.0f );
	idBounds playerPath = physics->GetAbsBounds();
	playerPath.AddBounds( physics->GetAbsBounds() + travel );
	idVec3 gap;
	for ( int i = 0; i < 3; ++i ) {
		gap[i] = Max( 0.0f, Max( playerPath[0][i] - actorBounds[1][i], actorBounds[0][i] - playerPath[1][i] ) );
	}
	return gap.LengthSqr() >= Square( clearance );
}

bool BehindCover( const idVec3 &eye, const idVec3 &point, const idPlayer *player ) {
	trace_t hit;
	if ( !gameLocal.clip.TracePoint( hit, eye, point, MASK_OPAQUE, player ) ) return false;
	if ( hit.c.entityNum == ENTITYNUM_WORLD ) return true;
	idEntity *obstacle = gameLocal.entities[hit.c.entityNum];
	if ( !obstacle || obstacle->IsHidden() || obstacle->GetBindMaster() ) return false;
	if ( obstacle->IsType( idDoor::Type ) ) {
		return !static_cast<idDoor *>( obstacle )->IsOpen();
	}
	return obstacle->IsType( idStaticEntity::Type );
}

bool HasArrivalCover( const idBounds &body, idPlayer *player ) {
	const idVec3 eye = player->GetEyePosition();
	const renderView_t *view = player->GetRenderView();
	const bool separateCamera = view && ( view->vieworg - eye ).LengthSqr() > Square( 16.0f );
	const idVec3 center = body.GetCenter();
	const idVec3 extent = ( body[1] - center ) * 0.95f;
	// Check the center and the full silhouette. A post that happens to cover
	// the center, a passing actor or a crate rolling across the view is not cover.
	for ( int i = -1; i < 8; ++i ) {
		idVec3 point = center;
		if ( i >= 0 ) {
			for ( int j = 0; j < 3; ++j ) point[j] += ( i & ( 1 << j ) ) ? extent[j] : -extent[j];
		}
		if ( !BehindCover( eye, point, player ) ||
		     ( separateCamera && !BehindCover( view->vieworg, point, player ) ) ) return false;
	}
	return true;
}

bool FindFloor( const idVec3 &point, idVec3 &floor ) {
	trace_t hit;
	if ( !gameLocal.clip.TracePoint( hit, point + idVec3( 0, 0, 24 ), point - idVec3( 0, 0, 80 ), MASK_SOLID, NULL ) ||
	     hit.c.normal.z < 0.68f ) return false;
	if ( hit.c.entityNum != ENTITYNUM_WORLD ) {
		idEntity *support = gameLocal.entities[hit.c.entityNum];
		if ( !support || !support->IsType( idStaticEntity::Type ) || support->GetBindMaster() ) return false;
	}
	floor = hit.endpos;
	return true;
}

// A trigger-controlled monster unlinks its collision model while hidden. Keep its footprint
// free so an added wave cannot prevent the map's original actor from becoming solid.
bool BlocksHiddenActor( const idBounds &body, const idEntity *ignore = NULL ) {
	if ( hiddenActorFrame != gameLocal.framenum ) {
		hiddenActorFrame = gameLocal.framenum;
		hiddenActorBounds.SetNum( 0, false );
		for ( idEntity *ent = gameLocal.spawnedEntities.Next(); ent; ent = ent->spawnNode.Next() ) {
			if ( ent->health <= 0 || !ent->IsType( idAI::Type ) ) continue;
			if ( !ent->IsHidden() && ent->GetPhysics()->GetContents() ) continue;
			const idPhysics *physics = ent->GetPhysics();
			ActorFootprint &footprint = hiddenActorBounds.Alloc();
			footprint.actor = ent;
			footprint.bounds.FromTransformedBounds( physics->GetBounds(), physics->GetOrigin(), physics->GetAxis() );
		}
	}
	for ( int i = 0; i < hiddenActorBounds.Num(); ++i ) {
		if ( hiddenActorBounds[i].actor != ignore && body.IntersectsBounds( hiddenActorBounds[i].bounds ) ) return true;
	}
	return false;
}

// A terminal room cannot supply an unseen patrol. Count distinct neighboring
// areas so two pieces of one door do not qualify as two separate approaches.
bool HasThroughEntrance( const idVec3 &center ) {
	const int area = gameRenderWorld->PointInArea( center );
	if ( area < 0 ) return false;
	int first = -1;
	for ( int i = 0; i < gameRenderWorld->NumPortalsInArea( area ); ++i ) {
		const exitPortal_t portal = gameRenderWorld->GetPortal( area, i );
		const int other = portal.areas[0] == area ? portal.areas[1] : portal.areas[0];
		if ( other < 0 || other == area ) continue;
		if ( first >= 0 && other != first ) return true;
		first = other;
	}
	return false;
}

// A portal in a pocket must be visible both when the effect starts and when
// the reserve arrives. Check the effect above the floor, not just a limb.
bool CanSeeArrivalFx( idPlayer *player, const renderView_t &view, const idVec3 &point ) {
	const idVec3 delta = point - view.vieworg;
	const float depth = delta * view.viewaxis[0];
	if ( depth <= 0 || idMath::Fabs( delta * view.viewaxis[1] ) > depth * idMath::Tan( DEG2RAD( view.fov_x * .5f ) ) ||
	     idMath::Fabs( delta * view.viewaxis[2] ) > depth * idMath::Tan( DEG2RAD( view.fov_y * .5f ) ) ) return false;
	trace_t trace;
	return !gameLocal.clip.TracePoint( trace, view.vieworg, point, MASK_OPAQUE, player );
}

// Exclude the whole lower reactor rescue route, including both doors,
// the elevator landing and the scientist's office. The upper floor
// occupies the same XY coordinates and is deliberately left alone.
bool OnRescueRoute( const idBounds &body ) {
	return mapName=="alphalabs4" &&
		body.IntersectsBounds(idBounds(idVec3(66,-2112,-576),idVec3(1270,-1024,-364)));
}

struct Approach {
	int travel;
	idVec3 direction;
};

const char *CheckEntry( const EntryPoint &entry, idPlayer *player, int side, idVec3 &spawn, bool &teleport,
                        bool arena = false, Approach *approach = NULL, bool roomPortal = false ) {
	idVec3 floor;
	if ( !FindFloor( entry.origin, floor ) ) return "floor";
	const idAASSettings *settings = entry.aas->GetSettings();
	if ( side ) {
		const float spacing = idMath::ClampFloat( 48.0f, 110.0f, entry.bounds[1].y - entry.bounds[0].y + 12.0f );
		const idVec3 offset = idAngles( 0, entry.yaw, 0 ).ToMat3()[1] * ( spacing * side );
		idVec3 otherFloor;
		if ( !FindFloor( entry.origin + offset, otherFloor ) ||
		     idMath::Fabs( otherFloor.z - floor.z ) > settings->maxStepHeight ) return "separate floor";
		const idVec3 lift( 0, 0, settings->maxStepHeight + 1.0f );
		trace_t partition;
		if ( gameLocal.clip.TraceBounds( partition, floor + lift, otherFloor + lift,
		     idBounds( idVec3( -2, -2, 0 ), idVec3( 2, 2, entry.bounds[1].z * 0.5f ) ),
		     CONTENTS_SOLID | CONTENTS_MONSTERCLIP, NULL ) ) return "partition";
		idVec3 middle;
		if ( !FindFloor( entry.origin + offset * 0.5f, middle ) ||
		     idMath::Fabs( middle.z - floor.z ) > settings->maxStepHeight ) return "gap";
		floor = otherFloor;
	}
	// A center point can sit below a stair or a sloping floor under the edge of the body.
	const idVec3 foot = floor - idVec3( 0, 0, entry.bounds[0].z );
	trace_t footing;
	if ( !gameLocal.clip.TraceBounds( footing, foot + idVec3( 0, 0, settings->maxStepHeight ),
	     foot - idVec3( 0, 0, 3 ), entry.bounds, MASK_MONSTERSOLID, NULL ) ||
	     footing.c.normal.z < 0.68f ) return "no footing";
	if ( footing.c.entityNum != ENTITYNUM_WORLD ) {
		idEntity *support = gameLocal.entities[footing.c.entityNum];
		if ( !support || !support->IsType( idStaticEntity::Type ) || support->GetBindMaster() ) return "occupied";
	}
	spawn = footing.endpos + idVec3( 0, 0, 1 );
	const idVec3 actorOrigin = spawn + idVec3( 0, 0, CM_CLIP_EPSILON );
	const idBounds body = entry.bounds + actorOrigin;
	if ( OnRescueRoute(body) ) return "reactor rescue";
	// The fallback search can also propose free space around the player.
	// Keep every Z-Sec candidate on the corridor side of the waste room.
	if ( mapName=="alphalabs3" && !entry.monster.IcmpPrefix("monster_zsec_") &&
	     body.IntersectsBounds(idBounds(idVec3(1888,-504,-296),idVec3(2528,652,-48))) ) return "disposal floor";
	// The Berserk room is narrow enough that the general reserve exclusion
	// can cover every doorway at once when the player stands in the middle.
	const bool baron = arena && entry.monster == "monster_demon_baron_of_hell";
	const bool flank = arena && gameLocal.world->spawnArgs.GetInt( berserkPhaseKey ) == FLANK;
	const float clearance = (baron || flank) ? 192.0f : roomPortal ? 384.0f : arrivalClearance;
	if ( !HasArrivalClearance( body, player, clearance ) ) return "player clearance";
	if ( ( spawn - player->GetPhysics()->GetOrigin() ).LengthSqr() > Square( encounterRadius ) ) return "distance";
	trace_t block;
	if ( gameLocal.clip.TraceBounds( block, actorOrigin, actorOrigin, entry.bounds, MASK_MONSTERSOLID, NULL ) ||
	     BlocksHiddenActor( body ) ) return "occupied";

	idBounds search = settings->boundingBoxes[0];
	search[0].z = -32;
	search[1].z = 32;
	const int from = entry.aas->PointReachableAreaNum( spawn, search, AREA_REACHABLE_WALK );
	int to;
	idVec3 goal;
	player->GetAASLocation( entry.aas, goal, to );
	// The player retains its last walkable AAS area while riding a lift or after a teleport.
	// A route ending in a distant room cannot bring this reserve into the current fight.
	const idVec3 &playerOrigin = player->GetPhysics()->GetOrigin();
	if ( !to || ( goal - playerOrigin ).LengthSqr() > Square( 128.0f ) ) {
		idVec3 ground;
		if ( !FindFloor( playerOrigin, ground ) || idMath::Fabs( ground.z - playerOrigin.z ) > 48 ) return "player off route";
		to = entry.aas->PointReachableAreaNum( ground, search, AREA_REACHABLE_WALK );
		if ( !to ) return "player off route";
		goal = ground;
		entry.aas->PushPointIntoAreaNum( to, goal );
		const idVec3 step( 0, 0, settings->maxStepHeight + 1 );
		trace_t clip;
		if ( ( goal - ground ).LengthSqr() > Square( 48.0f ) ||
		     gameLocal.clip.TracePoint( clip, ground + step, goal + step, CONTENTS_SOLID | CONTENTS_MONSTERCLIP, player ) ) return "player off route";
	}
	if ( !from || !to ) return "route";
	const int routed = entry.aas->TravelTimeToGoalArea( from, spawn, to, walkFlags );
	if ( from != to && !routed ) return "route";
	// AAS costs are hundredths of a second at its reference walking speed (300 units/s).
	// Its route excludes travel inside the destination area and is zero within one area.
	const float direct = ( goal - spawn ).Length() / 3.0f;
	const int travel = Max( routed, idMath::Ftoi( direct ) );
	if ( !arena ) {
		if ( travel > 430 || travel > direct * 1.65f + 55.0f ) return "long approach";
		const int here = gameRenderWorld->PointInArea( player->GetEyePosition() );
		const int there = gameRenderWorld->PointInArea( body.GetCenter() );
		if ( here < 0 || there < 0 || !gameRenderWorld->AreasAreConnected( here, there, PS_BLOCK_AIR ) ) return "closed approach";
	}

	if ( baron ) {
		aasPath_t path;
		if ( !entry.aas->WalkPathToGoal( path, from, spawn, to, goal, TFL_WALK | TFL_AIR ) ) return "no exit";
		idVec3 step = path.moveGoal - spawn;
		step.z = 0;
		const float distance = step.Normalize();
		if ( distance < 1.0f ) return "no exit";
		idVec3 landing;
		if ( !FindFloor( spawn + step * Min( 96.0f, distance ), landing ) ||
		     idMath::Fabs( landing.z - floor.z ) > settings->maxStepHeight ) return "exit floor";
		// Sweep his shoulders, head and torso through the first step of the
		// actual route. A valid AAS area can still lie inside a moving wall.
		idBounds hull = entry.bounds;
		hull[0].z += settings->maxStepHeight;
		if ( gameLocal.clip.TraceBounds( block, spawn, landing + idVec3( 0, 0, 1.0f - entry.bounds[0].z ),
		     hull, MASK_MONSTERSOLID, NULL ) ) return "blocked exit";
	}

	const renderView_t *view = player->GetRenderView();
	if ( !view ) return "no view";
	const bool portalOnly = entry.portalOnly || !HasThroughEntrance( body.GetCenter() );
	const idVec3 toEntry = body.GetCenter() - player->GetEyePosition();
	const idVec3 facing = idAngles( 0, player->viewAngles.yaw, 0 ).ToForward();
	if ( !baron && !flank && ( !arena || portalOnly ) && ( toEntry.x * facing.x + toEntry.y * facing.y ) <= 0 ) return "behind player";
	if ( portalOnly && !entry.canTeleport ) return "dead end";
	teleport = roomPortal || portalOnly || !HasArrivalCover( body, player );
	if ( teleport && !entry.canTeleport ) return "exposed";
	if ( teleport && ( !arena || portalOnly ) &&
	     !CanSeeArrivalFx( player, *view, spawn + idVec3( 0, 0, Min( 40.0f, entry.bounds[1].z * .55f ) ) ) ) {
		// An authored return corridor can turn a corner. The stock effect includes
		// a positional sound. A closed air portal or a rear approach still vetoes it.
		const int here = gameRenderWorld->PointInArea( player->GetEyePosition() );
		const int there = gameRenderWorld->PointInArea( body.GetCenter() );
		if ( roomPortal || ( !baron && !flank && !entry.portalOnly ) || here < 0 || there < 0 ||
		     !gameRenderWorld->AreasAreConnected( here, there, PS_BLOCK_AIR ) ) return "portal not visible";
	}
	if ( approach ) {
		// Looking back along the navigation path identifies the doorway by the player.
		// Two spawn points around the same distant bend share an approach.
		aasPath_t path;
		idVec3 direction = spawn - goal;
		if ( from != to && entry.aas->WalkPathToGoal( path, to, goal, from, spawn, walkFlags ) &&
		     ( path.moveGoal - goal ).LengthSqr() > Square( 24.0f ) ) direction = path.moveGoal - goal;
		direction.z = 0;
		direction.Normalize();
		approach->direction = direction;
		approach->travel = travel;
	}
	return NULL;
}

// A short history shared by neighboring waves prevents a rapid kill from buying
// another heavy immediately. Like the wave tickets, it survives the normal save.
int LightsDue( const idPlayer &player ) {
	const idDict &world = gameLocal.world->spawnArgs;
	if ( world.GetInt( heavyUntilKey ) <= gameLocal.time ) return 0;
	return ( world.GetVector( heavyOriginKey ) - player.GetPhysics()->GetOrigin() ).LengthSqr() <= Square( encounterRadius )
	       ? world.GetInt( heavySpacingKey ) : 0;
}

void RecordArrival( HeavyFamily family, const idPlayer &player ) {
	idDict &world = gameLocal.world->spawnArgs;
	if ( family != LIGHT ) {
		world.SetInt( heavySpacingKey, Skill() <= 3 ? 2 : 1 );
		world.SetInt( heavyUntilKey, gameLocal.time + heavySpacingWindow );
		world.SetVector( heavyOriginKey, player.GetPhysics()->GetOrigin() );
	} else {
		const int due = LightsDue( player );
		if ( due > 0 ) world.SetInt( heavySpacingKey, due - 1 );
	}
}

// Ordinary waves and the scripted arena share the same allowance. A spawn
// can also allocate a head, weapon or effect in addition to the actor.
struct ArrivalBudget {
	int arrivals = 0;
	int living = -1;
	int nearbyReserves = 0;
	int entities = 0;
	int heavyCount = 0;
	bool inCombat = false;
	int byFamily[NUM_FAMILIES] = {};

	void Count( idPlayer *player ) {
		living = nearbyReserves = entities = heavyCount = 0;
		inCombat = false;
		memset( byFamily, 0, sizeof( byFamily ) );
		for ( idEntity *ent = gameLocal.spawnedEntities.Next(); ent; ent = ent->spawnNode.Next() ) {
			++entities;
			if ( ent->health <= 0 || !ent->IsType( idAI::Type ) ) continue;
			idAI *actor = static_cast<idAI *>( ent );
			const bool reserve = actor->spawnArgs.GetBool( "remake_horde_reinforcement" ) || !actor->name.IcmpPrefix( "remake_horde_" );
			if ( reserve ) ++living;
			if ( !player || actor->team == player->team ||
			     ( actor->GetPhysics()->GetOrigin() - player->GetPhysics()->GetOrigin() ).LengthSqr() > Square( encounterRadius ) ) continue;
			if ( reserve ) ++nearbyReserves;
			if ( !inCombat && actor->GetEnemy() == player && !actor->IsHidden() && !actor->fl.isDormant &&
			     ( actor->GetPhysics()->GetOrigin() - player->GetPhysics()->GetOrigin() ).LengthSqr() < Square( 1050.0f ) &&
			     gameLocal.InPlayerPVS( actor ) ) inCombat = true;
			const HeavyFamily family = GetHeavyFamily( actor->spawnArgs );
			if ( family == LIGHT ) continue;
			if ( actor->IsHidden() && !( reserve && actor->spawnArgs.GetInt( "reprisal_reserve_emerge" ) ) ) continue;
			if ( !reserve && actor->GetEnemy() != player &&
			     ( actor->spawnArgs.GetBool( "trigger" ) || !gameLocal.InPlayerPVS( actor ) ) ) continue;
			++byFamily[family];
			++heavyCount;
		}
	}

	bool Available( idPlayer *player ) {
		if ( arrivals >= 2 ) return false;
		if ( living < 0 ) Count( player );
		// Two isolated survivors from earlier rooms need not take slots away
		// from the current fight. Keep a map-wide ceiling as well.
		const int cap = liveCap[WaveSkill()];
		return nearbyReserves < cap && living < cap + 2 && entities < ENTITYNUM_WORLD - 64;
	}

	bool ReplaceHeavy( HeavyFamily family, const idPlayer &player ) const {
		return family != LIGHT && ( byFamily[family] || heavyCount >= ( WaveSkill() == 2 ? 1 : 2 ) || LightsDue( player ) > 0 );
	}

	void Spawned() {
		++arrivals;
		living = -1;
	}
};

bool SpawnReserve( const EntryPoint &entry, const Wave &wave, int spawned, idPlayer *player, const idVec3 &point, bool teleport, bool arena = false, const char *name = NULL ) {
	// Only copy the archetype and placement. Kill targets, boss switches and
	// key/item overrides belong to the original combatant.
	idDict args;
	args.Set( "classname", entry.monster );
	args.Set( "name", name ? name : va( "remake_horde_%s_%d", arena ? "berserk" : wave.anchor.c_str(), spawned + 1 ) );
	args.SetBool( "remake_horde_reinforcement", true );
	if ( !arena && !idStr::Icmp(entry.monster,"monster_zsec_machinegun") && (spawned%3)==0 )
		args.SetBool("reprisal_grenadier",true);
	args.SetVector( "origin", point );
	args.SetFloat( "angle", entry.yaw );
	args.Set( "enemy", player->name );
	const bool rush = arena && spawned < 3;
	if ( teleport && !rush ) {
		// The portal effect is shared, but only some demon rigs have an arrival animation.
		const idDict *def = gameLocal.FindEntityDefDict( entry.monster, false );
		const idDeclModelDef *model = static_cast<const idDeclModelDef *>( declManager->FindType( DECL_MODELDEF, def->GetString( "model" ), false ) );
		if ( model && model->HasAnim( "teleport" ) ) args.Set( "trigger_anim", "teleport" );
	}
	idEntity *ent = NULL;
	if ( !gameLocal.SpawnEntityDef( args, &ent ) || !ent || !ent->IsType( idAI::Type ) ) return false;
	if ( !arena ) RecordArrival( entry.family, *player );
	if ( entry.alternateCommando ) gameLocal.world->spawnArgs.SetBool( commandoTurn, entry.monster == reserveImp.monster );
	idAI *actor = static_cast<idAI *>( ent );
	if ( teleport ) actor->BeginReservePortal( rush );
	else actor->ActivateSpawn( player, rush );
	hiddenActorFrame = -1;
	return true;
}

// Both variants use the same covered entry lane. Check clearance and navigation
// against the body that will actually spawn, including after a save is restored.
const EntryPoint *ReserveVariant( const EntryPoint &site, bool impTurn, const ArrivalBudget &budget, const idPlayer &player, EntryPoint &variant ) {
	if ( !( site.alternateCommando && impTurn ) && !budget.ReplaceHeavy( site.family, player ) ) return &site;
	if ( !hasReserveImp ) return NULL;
	variant = site;
	variant.monster = reserveImp.monster;
	variant.bounds = reserveImp.bounds;
	variant.aas = reserveImp.aas;
	variant.canTeleport = reserveImp.canTeleport;
	variant.family = reserveImp.family;
	return &variant;
}

struct RecentArrival {
	idVec3 point, direction;
	int time;

	bool Read( const char *key ) {
		direction.z = 0;
		return sscanf( gameLocal.world->spawnArgs.GetString( key ), "%d %f %f %f %f %f", &time,
		               &point.x, &point.y, &point.z, &direction.x, &direction.y ) == 6 &&
		       time <= gameLocal.time && gameLocal.time - time < 8000;
	}

	float Penalty( const idVec3 &spawn, const idVec3 &heading ) const {
		const float distance = ( spawn - point ).LengthSqr();
		if ( distance > Square( 1900.0f ) ) return 0;
		const float alignment = heading.x * direction.x + heading.y * direction.y;
		return 240.0f * Max( 0.0f, alignment - 0.30f ) + 90.0f * Max( 0.0f, 1.0f - distance / Square( 320.0f ) );
	}
};

const char *const lastApproach = "reprisal_last_approach";
const char *const previousApproach = "reprisal_previous_approach";

struct ArrivalChoice {
	RecentArrival recent[2];
	int count = 0;
	float score = 1e9f;
	EntryPoint entry;
	idVec3 point, direction;
	int travel = 0;
	bool teleport = false;
	bool partner;

	explicit ArrivalChoice( bool requireFlank = false ) : partner( requireFlank ) {
		if ( recent[count].Read( lastApproach ) ) ++count;
		if ( recent[count].Read( previousApproach ) ) ++count;
	}

	const char *Consider( const EntryPoint &site, idPlayer *player, int side, float cost, bool roomPortal = false ) {
		Approach approach;
		idVec3 spawn;
		bool portal;
		const char *reason = CheckEntry( site, player, side, spawn, portal, false, &approach, roomPortal );
		if ( reason ) return reason;
		if ( partner && ( site.family != LIGHT || !count || (spawn - recent[0].point).LengthSqr() < Square( 320.0f ) ||
		     approach.direction * recent[0].direction > 0.60f ) ) return "same approach";
		cost += approach.travel;
		if ( count > 0 ) cost += recent[0].Penalty( spawn, approach.direction );
		if ( count > 1 ) cost += 0.55f * recent[1].Penalty( spawn, approach.direction );
		if ( cost < score ) {
			score = cost;
			entry = site;
			point = spawn;
			direction = approach.direction;
			travel = approach.travel;
			teleport = portal;
		}
		return NULL;
	}
};

bool SameOrOpenNeighbor( int here, int there ) {
	if ( here < 0 || there < 0 ) return false;
	if ( here == there ) return true;
	for ( int i = 0; i < gameRenderWorld->NumPortalsInArea( here ); ++i ) {
		const exitPortal_t p = gameRenderWorld->GetPortal( here, i );
		if ( !(p.blockingBits & PS_BLOCK_AIR) && (p.areas[0] == there || p.areas[1] == there) ) return true;
	}
	return false;
}

const char *const squadShield = "monster_zsec_shield";

bool IsSquadGunner( const char *type ) {
	return !idStr::Icmp( type, "monster_zsec_pistol" ) || !idStr::Icmp( type, "monster_zsec_shotgun" ) ||
	       !idStr::Icmp( type, "monster_zsec_machinegun" ) || !idStr::Icmp( type, "monster_zsec_plasma" );
}

void ReadShieldSquad( Wave &wave, idMapFile &map, const idDict &catalog ) {
	if ( !catalog.GetBool( va( "shield squad %s", wave.anchor.c_str() ) ) ) return;
	EntryPoint shield;
	const idStr source = wave.anchor + "@" + squadShield;
	if ( !ReadEntry( map, source, shield, &catalog ) ) return;
	wave.shieldKey = "remake_horde_shield_" + wave.anchor;
	wave.shieldLanes.Append( shield );
	for ( int i = 0; i < wave.entries.Num(); ++i ) {
		const EntryPoint &lane = wave.entries[i];
		if ( !IsSquadGunner( lane.monster ) || lane.name == wave.anchor ) continue;
		shield.name = lane.name;
		shield.origin = lane.origin;
		shield.yaw = lane.yaw;
		wave.shieldLanes.Append( shield );
	}
}

bool NeedsShield( const idPlayer &player, const idVec3 &origin, const Wave *unstarted = NULL ) {
	const int area = gameRenderWorld->PointInArea( origin + idVec3( 0, 0, 36 ) );
	bool member = !unstarted;
	int gunners = 0;
	for ( idActor *actor = player.enemyList.Next(); actor; actor = actor->enemyNode.Next() ) {
		if ( actor->health <= 0 || actor->IsHidden() || actor->fl.isDormant || actor->team == player.team ) continue;
		const idVec3 delta = actor->GetPhysics()->GetOrigin() - origin;
		if ( delta.LengthSqr() > Square( 560.0f ) || idMath::Fabs( delta.z ) > 112.0f ||
		     !SameOrOpenNeighbor( area, gameRenderWorld->PointInArea( actor->GetEyePosition() ) ) ) continue;
		const char *type = actor->GetEntityDefName();
		if ( !idStr::Icmp( type, squadShield ) ) return false;
		if ( !IsSquadGunner( type ) ) continue;
		++gunners;
		if ( !member ) {
			for ( int i = 0; i < unstarted->shieldLanes.Num(); ++i ) {
				if ( actor->name == unstarted->shieldLanes[i].name ) { member = true; break; }
			}
		}
	}
	return member && gunners >= 2;
}

bool ShieldPending( const Wave &wave ) {
	return wave.shieldLanes.Num() != 0 && !gameLocal.world->spawnArgs.GetBool( wave.shieldKey );
}

void MatchShieldPair( Wave &wave, const Progress &progress, idPlayer &player ) {
	if ( wave.shieldKey.IsEmpty() || !progress.spawned || gameLocal.time < wave.nextShieldCheck ||
	     !gameLocal.world->spawnArgs.GetBool(wave.shieldKey) ) return;
	wave.nextShieldCheck = gameLocal.time + 1200;
	idEntity *shield = gameLocal.FindEntity( wave.shieldKey );
	if ( !shield || !shield->IsType(idAI::Type) || shield->health <= 0 || shield->IsHidden() ||
	     shield->spawnArgs.FindKey("reprisal_pair_peer") || shield->spawnArgs.GetInt("reprisal_pair_retry") > gameLocal.time ||
	     (shield->GetPhysics()->GetOrigin() - player.GetPhysics()->GetOrigin()).LengthSqr() > Square(1050.0f) ) return;
	// Only existing tickets from this shield's own wave may join. The names also
	// identify reinforcements already present in an older save.
	const int tickets = Min( progress.spawned, progress.limit );
	for ( int i = 1; i <= tickets; ++i ) {
		idEntity *member = gameLocal.FindEntity( va("remake_horde_%s_%d", wave.anchor.c_str(), i) );
		if ( !member || !member->IsType(idAI::Type) || idStr::Icmp(member->GetEntityDefName(), "monster_zsec_machinegun") ) continue;
		if ( static_cast<idAI *>(shield)->TryFormWaveShieldPair(*static_cast<idAI *>(member), player) ) return;
	}
}

void ReinforceSquad( Wave &wave, idPlayer *player, ArrivalBudget &budget, bool started = true ) {
	if ( gameLocal.time < wave.nextShieldCheck ) return;
	wave.nextShieldCheck = gameLocal.time + 850;
	for ( int i = 0; i < wave.shieldLanes.Num(); ++i ) {
		const EntryPoint &lane = wave.shieldLanes[i];
		if ( !NeedsShield( *player, lane.origin, started ? NULL : &wave ) ) continue;
		if ( !budget.Available( player ) ) return;
		const int sides[] = { 0, 1, -1 };
		for ( int side : sides ) {
			idVec3 point;
			bool teleport;
			if ( CheckEntry( lane, player, side, point, teleport ) ) continue;
			if ( SpawnReserve( lane, wave, 0, player, point, false, false, wave.shieldKey ) ) {
				gameLocal.world->spawnArgs.SetBool( wave.shieldKey, true );
				budget.Spawned();
				return;
			}
		}
	}
}

bool ChooseArrival( const Wave &wave, int spawned, idPlayer *player, const ArrivalBudget &budget, ArrivalChoice &choice ) {
	const bool impTurn = !gameLocal.world->spawnArgs.GetBool( commandoTurn );
	const int num = wave.entries.Num(), first = spawned % num;
	EntryPoint variant;
	const EntryPoint *roster = ReserveVariant( wave.entries[first], impTurn, budget, *player, variant );
	if ( !roster ) return false;
	EntryPoint site = *roster;
	const int side = (spawned & 1) ? 1 : -1;
	for ( int i = 0; i < num; ++i ) {
		const EntryPoint &lane = wave.entries[(first + i) % num];
		site.name = lane.name;
		site.origin = lane.origin;
		site.yaw = lane.yaw;
		const char *reason = choice.Consider( site, player, 0, 0 );
		if ( reason && ( !strcmp( reason, "occupied" ) || !strcmp( reason, "player clearance" ) || !strcmp( reason, "exposed" ) ) ) {
			if ( choice.Consider( site, player, side, 4 ) ) choice.Consider( site, player, -side, 4 );
		}
	}
	// Supplement the authored entrances inside this fight. Only a light demon
	// with a visible portal cue can use the two closer marks.
	if ( !site.portalOnly ) {
		site.name = "room";
		const idVec3 origin = player->GetPhysics()->GetOrigin();
		const int here = gameRenderWorld->PointInArea( player->GetEyePosition() );
		static const float yawOffsets[] = { -65, 65, -28, 28, -34, 34 };
		static const float angleVariation[] = { 0, 7, -7 };
		const int probes = site.canTeleport && site.family == LIGHT ? 6 : 4;
		for ( int i = 0; i < probes; ++i ) {
			const int j = (i + spawned) % probes;
			const float yaw = player->viewAngles.yaw + yawOffsets[j] + angleVariation[spawned % 3];
			const bool closePortal = j >= 4;
			const float radius = closePortal ? 480.0f : ( (spawned + j) & 1 ) ? 650.0f : 760.0f;
			site.origin = origin + idAngles( 0, yaw, 0 ).ToForward() * radius;
			site.yaw = yaw + 180.0f;
			if ( ( site.origin - wave.origin ).LengthSqr() > Square( 1000.0f ) ||
			     !SameOrOpenNeighbor( here, gameRenderWorld->PointInArea( site.origin + idVec3( 0, 0, 32 ) ) ) ) continue;
			choice.Consider( site, player, 0, closePortal ? 78.0f : 25.0f, closePortal );
		}
	}
	// A human needs cover and a heavy needs more headroom. When the scheduled
	// body cannot fit, keep the wave moving using a legal original pairing.
	if ( choice.entry.monster.IsEmpty() ) {
		for ( int i = 1; i < num; ++i ) {
			const EntryPoint *backup = ReserveVariant( wave.entries[(first + i) % num], impTurn, budget, *player, variant );
			if ( backup ) choice.Consider( *backup, player, 0, 0 );
		}
	}
	return !choice.entry.monster.IsEmpty();
}

bool Dispatch( const Wave &wave, int spawned, idPlayer *player, const ArrivalBudget &budget, bool partner, bool &light ) {
	ArrivalChoice choice( partner );
	if ( !ChooseArrival( wave, spawned, player, budget, choice ) ) return false;
	light = choice.entry.family == LIGHT;
	if ( !SpawnReserve( choice.entry, wave, spawned, player, choice.point, choice.teleport ) ) return false;
	idDict &world = gameLocal.world->spawnArgs;
	const idStr previous = world.GetString( lastApproach );
	if ( previous.Length() ) world.Set( previousApproach, previous );
	world.Set( lastApproach, va( "%d %.1f %.1f %.1f %.3f %.3f", gameLocal.time,
	           choice.point.x, choice.point.y, choice.point.z, choice.direction.x, choice.direction.y ) );
	return true;
}

void Start( const Wave &wave ) {
	Progress p;
	p.limit = Tickets( wave );
	p.due = gameLocal.time + 1000;
	p.expires = gameLocal.time + encounterIdle;
	StoreProgress( wave, p );
}

void ReadArenaLanes( idMapFile &map, const idDict &catalog, const char *key, idList<EntryPoint> &lanes ) {
	for ( const char *at = catalog.GetString( key ); *at; ) {
		at += strspn( at, " \t\r\n" );
		const int length = static_cast<int>( strcspn( at, " \t\r\n" ) );
		if ( !length ) break;
		EntryPoint entry;
		if ( !ReadEntry( map, idStr( at, 0, length ), entry, &catalog ) ) {
			gameLocal.Warning( "Invalid Berserk arena entry in %s: %.*s", key, length, at );
			lanes.Clear();
			return;
		}
		lanes.Append( entry );
		at += length;
	}
}

const char *ArenaActorName( int index ) {
	return va( "remake_horde_berserk_%d", index + 1 );
}

int ArenaLiving( int first, int end ) {
	int count = 0;
	for ( int i = first; i < end; ++i ) {
		idEntity *actor = gameLocal.FindEntity( ArenaActorName( i ) );
		if ( actor && actor->health > 0 ) ++count;
	}
	return count;
}

bool ArenaArrival( const Wave &wave, const idList<EntryPoint> &lanes, int index, int laneOffset, idPlayer *player ) {
	const int first = laneOffset % lanes.Num();
	const EntryPoint &archetype = lanes[first];
	for ( int side = 0; side < 3; ++side ) {
		for ( int i = 0; i < lanes.Num(); ++i ) {
			const EntryPoint &site = lanes[(first + i) % lanes.Num()];
			EntryPoint entry = archetype;
			entry.origin = site.origin;
			entry.yaw = site.yaw;
			idVec3 point;
			bool visible;
			if ( CheckEntry( entry, player, side == 2 ? -1 : side, point, visible, true ) ) continue;
			return SpawnReserve( entry, wave, index, player, point, visible, true );
		}
	}
	return false;
}

const char *const arenaExit = "trigger_relay_34";
const char *const transferredExit = "reprisal_baron_owns_exit";
const char *const restoredExit = "reprisal_baron_restored_wall";

// A save from an earlier build may already have run the exit's one-shot map sequence.
// Reuse the authored stones at their closed transforms until the living Baron dies.
void LegacyBerserkWall( bool create ) {
	idDict &world = gameLocal.world->spawnArgs;
	if ( world.GetBool( restoredExit ) == create ) return;
	idMapFile *map = gameLocal.GetLevelMap();
	if ( create && !map ) return;
	for ( int i = 0; i < 14; ++i ) {
		const idStr name = va( "reprisal_baron_seal_%d", i );
		if ( !create ) {
			idEntity *stone = gameLocal.FindEntity( name );
			if ( stone ) stone->PostEventMS( &EV_Remove, 0 );
			continue;
		}
		const char *original = i < 6 ? va( "bbrick2_mover%d", i + 1 ) : va( "bbrick2_moveable%d", i - 5 );
		const idMapEntity *brick = map->FindEntity( original );
		if ( !brick ) continue;
		idDict args;
		args.Set( "classname", "func_static" );
		args.Set( "name", name );
		args.Set( "model", brick->epairs.GetString( "model" ) );
		args.Set( "clipmodel", brick->epairs.GetString( "model" ) );
		args.Set( "origin", brick->epairs.GetString( "origin" ) );
		args.SetMatrix( "rotation", brick->epairs.GetMatrix( "rotation", "1 0 0 0 1 0 0 0 1" ) );
		args.SetBool( "solid", true );
		gameLocal.SpawnEntityDef( args );
	}
	if ( create ) world.SetBool( restoredExit, true );
	else world.Delete( restoredExit );
}

bool BerserkExitOpened() {
	idEntity *stone = gameLocal.FindEntity( "bbrick2_mover3" );
	return stone && idMath::Fabs( stone->GetPhysics()->GetAxis().ToAngles().yaw ) > 1.0f;
}

void CheckAlreadyOpenExit( const idPlayer &player ) {
	// Never rebuild the wall on top of a player in the opening or beyond it.
	if ( player.GetPhysics()->GetAbsBounds()[1].x < 696.0f && BerserkExitOpened() ) LegacyBerserkWall( true );
}

void SetExitTarget( idEntity *owner, idEntity *relay, bool enable ) {
	if ( !owner || !relay ) return;
	for ( int i = 0; i < owner->targets.Num(); ++i ) {
		if ( owner->targets[i].GetEntity() != relay ) continue;
		if ( !enable ) owner->targets.RemoveIndex( i );
		return;
	}
	if ( enable ) {
		idEntityPtr<idEntity> target;
		target = relay;
		owner->targets.Append( target );
	}
}


void TransferBerserkExit( idEntity *baron ) {
	idEntity *relay = gameLocal.FindEntity( arenaExit );
	if ( !relay ) return;
	gameLocal.world->spawnArgs.SetBool( transferredExit, true );
	SetExitTarget( gameLocal.FindEntity( "monster_demon_hellknight_5" ), relay, false );
	SetExitTarget( baron, relay, !BerserkExitOpened() );
}


void UpdateArena( const Wave &wave, Progress &p, idPlayer *player, ArenaPhase phase, ArrivalBudget &budget ) {
	if ( phase == FINISHED || gameLocal.time < p.due ) return;
	idDict &world = gameLocal.world->spawnArgs;
	if ( phase == KNIGHT ) {
		idEntity *knight = gameLocal.FindEntity( ArenaActorName( p.limit - 1 ) );
		if ( !knight || knight->health <= 0 ) {
			world.SetInt( berserkPhaseKey, FINISHED );
			LegacyBerserkWall( false );
			if ( !knight && !BerserkExitOpened() ) {
				idEntity *relay = gameLocal.FindEntity( arenaExit );
				if ( relay ) relay->PostEventMS( &EV_Activate, 1, player );
			}
		}
		return;
	}
	if ( phase == FRONT && p.spawned == 3 ) {
		if ( gameLocal.time < p.expires && ArenaLiving( 0, 3 ) > 1 ) return;
		world.SetInt( berserkPhaseKey, WARNING );
		idEntityFx::StartFx( warningFx, &warningOrigin, &mat3_identity, NULL, false );
		p.due = gameLocal.time + 1600;
		StoreProgress( wave, p );
		return;
	}
	if ( phase == WARNING ) {
		world.SetInt( berserkPhaseKey, FLANK );
		phase = FLANK;
	}
	const bool finalKnight = phase == FLANK && p.spawned == p.limit - 1;
	if ( finalKnight && ArenaLiving( 3, p.spawned ) > 1 ) return;
	if ( !budget.Available( player ) ) return;
	const idList<EntryPoint> &lanes = finalKnight ? knightLanes : phase == FRONT ? frontLanes : flankLanes;
	const int laneOffset = finalKnight ? 0 : phase == FRONT ? p.spawned : p.spawned - 3;
	if ( !ArenaArrival( wave, lanes, p.spawned, laneOffset, player ) ) return;
	budget.Spawned();
	++p.spawned;
	if ( finalKnight ) {
		world.SetInt( berserkPhaseKey, KNIGHT );
		TransferBerserkExit( gameLocal.FindEntity( ArenaActorName( p.spawned - 1 ) ) );
	}
	p.due = gameLocal.time + ( phase == FRONT ? 160 : 440 );
	if ( phase == FRONT && p.spawned == 3 ) p.expires = gameLocal.time + 8000;
	StoreProgress( wave, p );
}

}

namespace CampaignHordes {

bool IsCampaignMap() {
	return waves.Num() != 0 || mapName == "mars_city1";
}

// Only the extra off-screen Marine callouts belong to the initial outbreak.
bool MarineRadioAllowed() {
	return !mapName.Icmp("mc_underground") || !mapName.Icmp("mars_city2") || !mapName.Icmp("admin");
}

bool ReservedActorAt( const idBounds &body ) {
	return BlocksHiddenActor( body );
}

// The hazardous waste crane is a player route, not a spawn point. Test a
// full box against the player's swept path and camera, and require an AAS
// exit to the junction at the top of the stairs, even if the player is on a lift.
static bool DisposalEntry( const idAI &actor, const idVec3 &foot, const idBounds &body ) {
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( !Playing(p) || p->objectiveSystemOpen || !HasArrivalClearance(body,p,432.f) ||
	     !HasArrivalCover(body,p) ) return false;
	idAAS *aas=gameLocal.GetAAS(actor.spawnArgs.GetString("use_aas"));
	if ( !aas || !aas->GetSettings() ) return false;
	idBounds search=aas->GetSettings()->boundingBoxes[0];
	search[0].z=-14; search[1].z=18;
	const int start=aas->PointReachableAreaNum(foot,search,AREA_REACHABLE_WALK);
	const int exit=aas->PointReachableAreaNum(idVec3(2752,154,-223),search,AREA_REACHABLE_WALK);
	return start && exit && (start==exit || aas->TravelTimeToGoalArea(start,foot,exit,walkFlags)>0);
}

bool CanEmerge( const idAI &actor ) {
	const idPhysics *physics = actor.GetPhysics();
	const idVec3 &origin = physics->GetOrigin();
	const idMat3 &axis = physics->GetAxis();
	if ( gameLocal.clip.Contents( origin, physics->GetClipModel(), axis, MASK_MONSTERSOLID, &actor ) ) return false;
	idBounds body;
	body.FromTransformedBounds( physics->GetBounds(), origin, axis );
	if ( actor.spawnArgs.GetBool("remake_horde_reinforcement") && OnRescueRoute(body) ) return false;
	return !BlocksHiddenActor( body, &actor ) &&
	       (!actor.spawnArgs.FindKey("rp_disposal_role") || DisposalEntry(actor,origin,body));
}

bool FindAnotherPortal( const idAI &actor, idPlayer *player, idVec3 &point, float &yaw ) {
	if ( !Playing( player ) ) return false;
	// The persistent entity name identifies its encounter in both old and new saves.
	const idStr &name = actor.name;
	const char *prefix = "remake_horde_";
	const int start = idStr::Length( prefix ), end = name.Last( '_' );
	if ( name.IcmpPrefix( prefix ) || end <= start ) return false;
	const idStr anchor = name.Mid( start, end - start );
	const bool arena = anchor == "berserk";
	const idList<EntryPoint> *lanes = NULL;
	if ( arena ) {
		const int slot = atoi( name.c_str() + end + 1 );
		if ( slot <= 3 ) lanes = &frontLanes;
		else if ( !idStr::Icmp( actor.GetEntityDefName(), "monster_demon_baron_of_hell" ) ) lanes = &knightLanes;
		else lanes = &flankLanes;
	} else {
		for ( int i = 0; i < waves.Num(); ++i ) if ( waves[i].anchor == anchor ) {
			lanes = &waves[i].entries;
			break;
		}
	}
	EntryPoint entry;
	entry.monster = actor.GetEntityDefName();
	if ( !lanes || !ResolveMonster( entry ) ) return false;
	for ( int side = 0; side < 3; ++side ) {
		for ( int i = 0; i < lanes->Num(); ++i ) {
			const EntryPoint &site = (*lanes)[i];
			entry.origin = site.origin;
			entry.yaw = site.yaw;
			entry.portalOnly = site.portalOnly;
			bool visible;
			if ( !CheckEntry( entry, player, side == 2 ? -1 : side, point, visible, arena ) ) {
				yaw = entry.yaw;
				hiddenActorFrame = -1;
				return true;
			}
		}
	}
	return false;
}

// Only retail vent meshes and untargeted marine props are candidates.
static int nextPassage=0;
static float lastWarp=0;
static idList<idVec3> ducts;
static idList<idStr> fallen;
static idList<idStr> walkPast;
static bool WalkPastSite(const char *name) {
	// Audited, unreferenced stock props. Exclude the morgue, scripted bodies,
	// multiplayer, add-on maps, the lab surgery sequence and boss entrances.
	static const struct { const char *map, *body; } sites[]={
		{"alphalabs1","env_ragdoll_marine3_2"}, {"alphalabs1","env_ragdoll_marine1_1"},
		{"alphalabs3","env_ragdoll_marine1_4"}, {"comm1","env_ragdoll_marine1_3"},
		{"delta1","env_ragdoll_marine1_3"}, {"delta1","env_ragdoll_marine1_4"},
		{"delta2a","env_ragdoll_marine2_1"}
	};
	for (const auto &s:sites) if (mapName==s.map && !idStr::Icmp(name,s.body)) return true;
	return false;
}
static int suspenseTick;
static idList<idStr> omens;
static int omenTick, omenCursor;
void Clear() {
	ducts.Clear(); fallen.Clear(); walkPast.Clear(); suspenseTick=0;
	nextPassage=0; lastWarp=0; cvarSystem->SetCVarFloat("s_rpWarp",0);
	omens.Clear(); omenTick=omenCursor=0;
	hiddenActorFrame = -1;
	hiddenActorBounds.Clear();
	waves.Clear();
	berserkWave = -1;
	frontLanes.Clear();
	flankLanes.Clear();
	knightLanes.Clear();
	mapName.Clear();
	nextCheck = nextExitScan = exitCueAt = 0;
	exitCaller = NULL;
}

void LoadMap( idMapFile &map ) {
	Clear();
	idStr path = map.GetName();
	path.BackSlashesToSlashes();
	// The session can pass "maps/game/name.map" into LoadMap, which appends
	// its own extension before parsing. Normalize either form of GetName().
	if ( path.CheckExtension( ".map" ) ) path.StripFileExtension();
	if ( gameLocal.isMultiplayer || path.IcmpPrefix( "maps/game/" ) ) return;
	path.ExtractFileBase( mapName );
	if ( path.Icmp( va( "maps/game/%s", mapName.c_str() ) ) ) {
		mapName.Clear();
		return;
	}
	const idDict *catalog = gameLocal.FindEntityDefDict( va( "remake_horde_%s", mapName.c_str() ), false );
	if ( !catalog ) return;
	if ( mapName=="admin" || !mapName.Icmpn("alphalabs",9) || mapName=="enpro" || mapName=="comm1" ||
	     mapName=="delta1" || mapName=="delta2a" || mapName=="delta3" || mapName=="recycling1" ) {
		for ( int i=1;i<map.GetNumEntities();++i ) {
			const idDict &a=map.GetEntity(i)->epairs;
			if ( a.GetBool("hide") || a.GetBool("start_off") || a.FindKey("bind") || a.MatchPrefix("target") ) continue;
			if ( !idStr::Icmp(a.GetString("model"),"models/mapobjects/utility/vent/vent.lwo") )
				ducts.Append(a.GetVector("origin"));
			const char *key=a.GetString("classname");
			if ( (!idStr::Icmp(key,"env_ragdoll_marine1") || !idStr::Icmp(key,"env_ragdoll_marine2") ||
			      !idStr::Icmp(key,"env_ragdoll_marine3") || !idStr::Icmp(key,"env_ragdoll_marine4")) && *a.GetString("name") )
			{
				const char *name=a.GetString("name");
				bool targeted=false;
				for (int j=1;j<map.GetNumEntities() && !targeted;++j) {
					const idDict &data=map.GetEntity(j)->epairs;
					for (const idKeyValue *t=data.MatchPrefix("target");t;t=data.MatchPrefix("target",t))
						if (!t->GetValue().Icmp(name)) { targeted=true; break; }
				}
				if (!targeted) {
					if (WalkPastSite(name)) walkPast.Append(name);
					else fallen.Append(name);
				}
			}
		}
	}
	const bool varyCommandos = mapName == "monorail" || mapName == "delta1" || mapName == "delta2a" ||
	                           mapName == "delta2b" || mapName == "delta3" || mapName == "delta4" || mapName == "delta5";
	reserveImp.monster = "monster_demon_imp";
	hasReserveImp = ResolveMonster( reserveImp );
	for ( const idKeyValue *row = catalog->MatchPrefix( "wave " ); row; row = catalog->MatchPrefix( "wave ", row ) ) {
		// Keep the optional site@class pair intact (the console lexer treats @
		// as punctuation, even in its keep-as-strings mode).
		idStrList values;
		for ( const char *at = row->GetValue().c_str(); *at; ) {
			at += strspn( at, " \t\r\n" );
			const int length = static_cast<int>( strcspn( at, " \t\r\n" ) );
			if ( !length ) break;
			values.Append( idStr( at, 0, length ) );
			at += length;
		}
		Wave wave;
		wave.anchor = row->GetKey().c_str() + 5;
		wave.saveKey = "remake_horde_wave_" + wave.anchor;
		wave.portalKey = wave.saveKey + "_portal";
		bool valid = values.Num() >= 7;
		for ( int skill = 0; skill < 6; ++skill ) {
			const char *count = skill < values.Num() ? values[skill].c_str() : "";
			wave.counts[skill] = atoi( count );
			valid = valid && idStr::IsNumeric( count ) && wave.counts[skill] >= 0;
		}
		if ( !valid ) {
			gameLocal.Warning( "Invalid horde counts for %s/%s", mapName.c_str(), wave.anchor.c_str() );
			continue;
		}
		for ( int i = 6; i < values.Num(); ++i ) {
			EntryPoint entry;
			if ( ReadEntry( map, values[i].c_str(), entry, catalog ) ) {
				entry.portalOnly = catalog->GetBool( va( "portals %s", wave.anchor.c_str() ) );
				entry.alternateCommando = varyCommandos && hasReserveImp && !entry.monster.IcmpPrefix( "monster_zombie_commando" );
				wave.entries.Append( entry );
			}
			else gameLocal.Warning( "Invalid horde lane %s/%s: %s", mapName.c_str(), wave.anchor.c_str(), values[i].c_str() );
		}
		if ( !wave.entries.Num() ) continue;
		idMapEntity *anchor = map.FindEntity( wave.anchor );
		if ( !anchor || !anchor->epairs.GetVector( "origin", NULL, wave.origin ) ) wave.origin = wave.entries[0].origin;
		ReadShieldSquad( wave, map, *catalog );
		const int index = waves.Append( wave );
		if ( mapName == "hell1" && wave.anchor == berserkAnchor && catalog->FindKey( "berserk_front" ) ) {
			ReadArenaLanes( map, *catalog, "berserk_front", frontLanes );
			ReadArenaLanes( map, *catalog, "berserk_flank", flankLanes );
			ReadArenaLanes( map, *catalog, "berserk_knight", knightLanes );
			if ( frontLanes.Num() == 3 && flankLanes.Num() >= 4 &&
			     knightLanes.Num() && catalog->GetVector( "berserk_warning", NULL, warningOrigin ) ) {
				berserkWave = index;
				declManager->FindType( DECL_FX, warningFx, false );
			}
		}
	}
	PlaceCampaignGuards( map, *catalog );
	for ( int i=1;i<map.GetNumEntities();++i ) {
		const idDict &a=map.GetEntity(i)->epairs;
		const char *kind=a.GetString("classname");
		if ( idStr::Icmpn(kind,"monster_demon_",14) || a.GetBool("cinematic") || a.GetBool("boss") ||
		     !*a.GetString("name") || a.GetBool("hide") || a.GetBool("teleport") ) continue;
		omens.Append(a.GetString("name"));
	}
	if ( omens.Num() ) {
		declManager->FindSound("rp_omen_death",false);
		declManager->FindSound("rp_omen_life",false);
		declManager->FindSound("rp_hall_roar",false);
		declManager->FindSound("rp_hall_round",false);
		if ( MarineRadioAllowed() ) declManager->FindSound("rp_hall_radio",false);
		declManager->FindSound("rp_omen_help",false);
	}
}

static void PlaceSupplyGroup( const idDict &catalog, const char *prefix ) {
	for ( const idKeyValue *row = catalog.MatchPrefix( prefix ); row; row = catalog.MatchPrefix( prefix, row ) ) {
		const char *key = row->GetKey().c_str() + idStr::Length( prefix );
		char kind[64];
		idVec3 origin;
		float yaw;
		if ( sscanf( row->GetValue(), "%63s %f %f %f %f", kind, &origin.x, &origin.y, &origin.z, &yaw ) != 5 ) {
			gameLocal.Warning( "Invalid campaign supply %s/%s", mapName.c_str(), key );
			continue;
		}
		const bool ammo = !idStr::Icmpn( kind, "ammo_", 5 );
		const bool aid = !idStr::Icmp( kind, "item_medkit" ) || !idStr::Icmp( kind, "item_medkit_small" ) ||
		                 !idStr::Icmp( kind, "item_armor_shard" ) || !idStr::Icmp( kind, "item_armor_security" );
		if ( !ammo && !aid ) {
			gameLocal.Warning( "Unknown campaign supply type %s in %s/%s", kind, mapName.c_str(), key );
			continue;
		}
		const idStr name = va( ammo ? "reprisal_ammo_%s" : "reprisal_aid_%s", key );
		idEntity *placed = gameLocal.FindEntity( name );
		if ( placed ) {
			idVec3 previous;
			if ( placed->IsType( idItem::Type ) && catalog.GetVector( va( "previous %s", key ), NULL, previous ) ) {
				static_cast<idItem *>( placed )->RelocateMapPickup( previous, origin );
			}
			continue;
		}
		if ( gameLocal.world->spawnArgs.GetBool( name ) ) continue;
		const idDict *def = gameLocal.FindEntityDefDict( kind, false );
		if ( !def || ( ammo && !def->MatchPrefix( "inv_ammo_" ) ) ) continue;
		idDict args;
		args.Set( "name", name );
		args.Set( "classname", kind );
		args.SetVector( "origin", origin );
		args.SetFloat( "angle", yaw );
		if ( gameLocal.SpawnEntityDef( args ) ) {
			// The marker outlives its pickup, including in a save made after collection.
			gameLocal.world->spawnArgs.SetBool( name, true );
		}
	}
}

static const char *const supplyGroups[] = { "supply ", "violence supply ", "nightmare supply ", "ultra supply " };

static bool SuppliesEnabled( int group ) {
	switch ( group ) {
		case 0: return true;
		case 1: return Skill() >= CampaignSkill::Tier( CampaignSkill::UltraViolence );
		case 2: return Skill() >= CampaignSkill::Tier( CampaignSkill::Nightmare );
		case 3: return gameLocal.IsUltraNightmare() || gameLocal.IsReaper();
		default: return false;
	}
}

void PlaceSupplies() {
	if ( gameLocal.isMultiplayer || !gameLocal.world || mapName.IsEmpty() ) return;
	const idDict *catalog = gameLocal.FindEntityDefDict( va( "remake_horde_%s", mapName.c_str() ), false );
	if ( !catalog ) return;
	for ( int i = 0; i < 4; ++i ) {
		if ( SuppliesEnabled( i ) ) PlaceSupplyGroup( *catalog, supplyGroups[i] );
	}
}

// This ladder console releases one floor grate, a Trite and an independent map relay.
void WarnLadderVent( idEntity &terminal, idEntity *activator ) {
	if ( gameLocal.isMultiplayer || mapName != "alphalabs2" || terminal.name != "func_static_5089" ) return;
	idEntity *cover = gameLocal.FindEntity( "moveable_base_15" );
	idEntity *trite = gameLocal.FindEntity( "monster_demon_trite_19" );
	if ( !cover || cover->IsHidden() || !cover->GetRenderEntity()->hModel ||
	     !trite || !trite->IsType( idAI::Type ) || trite->health <= 0 || !trite->IsHidden() ) return;

	int coverTarget = -1, triteTarget = -1;
	for ( int i = 0; i < terminal.targets.Num(); ++i ) {
		if ( terminal.targets[i].GetEntity() == cover ) coverTarget = i;
		if ( terminal.targets[i].GetEntity() == trite ) triteTarget = i;
	}
	if ( coverTarget < 0 || triteTarget < 0 ) return;

	idDict args;
	args.Set( "classname", "func_shaking" );
	args.Set( "name", "reprisal_al2_rattling_grate" );
	args.Set( "model", cover->spawnArgs.GetString( "model" ) );
	args.SetVector( "origin", cover->GetPhysics()->GetOrigin() );
	args.SetMatrix( "rotation", cover->GetPhysics()->GetAxis() );
	args.Set( "shake", "165 28 85" );
	args.SetFloat( "period", 0.19f );
	idEntity *rattle = NULL;
	if ( !gameLocal.SpawnEntityDef( args, &rattle ) || !rattle ) return;
	rattle->GetPhysics()->SetContents( 0 );
	rattle->GetPhysics()->SetClipMask( 0 );
	cover->Hide();
	rattle->StartSoundShader( declManager->FindSound( "al2_maggot_rattlecage" ), SND_CHANNEL_BODY, 0, false, NULL );

	// These target references and both pending events survive a mid-rattle save.
	// The panel's other target still fires immediately. The original cover supplies the launch physics.
	rattle->targets.Append( terminal.targets[coverTarget] );
	rattle->targets.Append( terminal.targets[triteTarget] );
	terminal.targets.RemoveIndex( Max( coverTarget, triteTarget ) );
	terminal.targets.RemoveIndex( Min( coverTarget, triteTarget ) );
	const int warningMS = 950;
	rattle->PostEventMS( &EV_ActivateTargets, warningMS, activator );
	rattle->PostEventMS( &EV_Remove, warningMS );
}

void ConfigureUndergroundVent() {
	if ( mapName != "mc_underground" || !gameLocal.world || gameLocal.world->spawnArgs.GetBool( "reprisal_vent_configured" ) ) return;
	idEntity *crawler = gameLocal.FindEntity( "monster_zombie_maint_bald_3" );
	idEntity *skull = gameLocal.FindEntity( "underground_hallway_skulls_3" );
	idEntity *cue = gameLocal.FindEntity( "boxskull1_hole_speaker" );
	if ( !crawler || !crawler->IsType( idAI::Type ) || !skull || !skull->GetAnimator() || !cue ) return;
	gameLocal.world->spawnArgs.SetBool( "reprisal_vent_configured", true );
	// In an older save the skull may already have reached the vent or the zombie may be attacking.
	const idAnimBlend *flight = skull->GetAnimator()->CurrentAnim( ANIMCHANNEL_ALL );
	const idAnimBlend *torso = crawler->GetAnimator()->CurrentAnim( ANIMCHANNEL_TORSO );
	if ( crawler->health <= 0 || static_cast<idAI *>( crawler )->GetEnemy() ||
	     ( torso->AnimNum() && !idStr::Icmp( torso->AnimName(), "crawl_n_getup" ) ) ||
	     ( !skull->IsHidden() && flight->AnimNum() && flight->GetFrameNumber( gameLocal.time ) >= 60 ) ) return;
	crawler->spawnArgs.SetBool( "reprisal_vent_wait", true );
	skull->spawnArgs.SetBool( "reprisal_vent_skull", true );
	cue->spawnArgs.SetBool( "reprisal_vent_impact", true );
}

void VentSkullArrived() {
	idEntity *crawler = gameLocal.FindEntity( "monster_zombie_maint_bald_3" );
	if ( !crawler || !crawler->spawnArgs.GetBool( "reprisal_vent_wait" ) ) return;
	crawler->spawnArgs.Delete( "reprisal_vent_wait" );
	if ( !crawler->spawnArgs.GetBool( "reprisal_vent_requested" ) ) return;
	crawler->spawnArgs.Delete( "reprisal_vent_requested" );
	if ( crawler->health > 0 ) crawler->ProcessEvent( &EV_Activate, gameLocal.GetLocalPlayer() );
}

void ConfigureAdministrationBreach() {
	if ( gameLocal.isMultiplayer || mapName != "admin" || !g_monsters.GetBool() ) return;
	idEntity *relay = gameLocal.FindEntity( "clipsonground" );
	idEntity *debris = gameLocal.FindEntity( "func_static_8" );
	if ( !relay || !debris || !debris->IsHidden() || relay->spawnArgs.FindKey( "reprisal_breach_armed" ) ) return;

	// Old saves placed both AI at level start. Retire only untouched actors
	// still waiting behind the intact door. Preserve kills and actors already hurt.
	if ( relay->spawnArgs.GetBool( "remake_breach_prepared" ) ) {
		for ( int i = 1; i <= 2; ++i ) {
			const idStr key = va( "target_remake_breach_%d", i );
			const char *name = relay->spawnArgs.GetString( key );
			if ( !*name ) continue;
			idEntity *actor = gameLocal.FindEntity( name );
			if ( actor && actor->IsType( idAI::Type ) && actor->health > 0 &&
			     actor->health == actor->spawnArgs.GetInt( "health" ) && actor->spawnArgs.FindKey( "remake_breach_exit" ) ) {
				actor->PostEventMS( &EV_Remove, 0 );
			} else {
				relay->spawnArgs.SetBool( name, true );
				if ( actor && actor->health > 0 ) continue;
			}
			relay->spawnArgs.Delete( key );
		}
		relay->FindTargets();
	}
	if ( Skill() < 2 ) return;
	if ( !gameLocal.program.FindType( "remake_admin_breach_imp" ) )
		gameLocal.program.CompileFile( "script/remake_admin_breach.script" );
	relay->spawnArgs.SetBool( "reprisal_breach_armed", true );
}

void ReleaseAdministrationImps( idEntity &relay, idEntity *activator ) {
	// This retail relay runs three seconds into the door tear, after the player
	// visited the locked Alpha Labs entrance and crossed the lobby on the way back.
	relay.spawnArgs.SetBool( "reprisal_breach_armed", false );
	if ( Skill() < 2 || !g_monsters.GetBool() ) return;
	static const struct { idVec3 origin, exit; } lanes[] = {
		{ idVec3( 340, -390, 2 ), idVec3( 182, -397, 1 ) },
		{ idVec3( 445, -333, 2 ), idVec3( 188, -422, 1 ) }
	};
	EntryPoint imp;
	imp.monster = "monster_demon_imp";
	if ( !ResolveMonster( imp ) ) return;
	for ( int i = 0; i < ( Skill() == 2 ? 1 : 2 ); ++i ) {
		const idStr name = va( "remake_admin_breach_imp_%d", i + 1 );
		if ( gameLocal.FindEntity( name ) || relay.spawnArgs.GetBool( name ) ) continue;
		const idVec3 origin = lanes[i].origin + idVec3( 0, 0, CM_CLIP_EPSILON );
		trace_t block;
		if ( gameLocal.clip.TraceBounds( block, origin, origin, imp.bounds, MASK_MONSTERSOLID, NULL ) ||
		     BlocksHiddenActor( imp.bounds + origin ) ) continue;
		idDict args;
		args.Set( "name", name );
		args.Set( "classname", "monster_demon_imp" );
		args.Set( "scriptobject", "remake_admin_breach_imp" );
		args.SetVector( "origin", lanes[i].origin );
		args.SetVector( "remake_breach_exit", lanes[i].exit );
		args.SetFloat( "angle", 180 );
		idEntity *actor = NULL;
		if ( gameLocal.SpawnEntityDef( args, &actor ) && actor ) {
			actor->PostEventMS( &EV_Activate, 1, activator );
		}
	}
}

void BerserkPickup( const char *itemName, idPlayer *player ) {
	if ( Skill() < 2 || berserkWave < 0 || idStr::Icmp( itemName, "powerup_berserk_1" ) || !Playing( player ) ) return;
	idDict &world = gameLocal.world->spawnArgs;
	const Wave &wave = waves[berserkWave];
	if ( world.FindKey( berserkPhaseKey ) ) return;
	world.SetBool( independentArenaKey, true );
	Progress p;
	p.limit = Tickets( wave );
	p.due = gameLocal.time;
	world.SetInt( berserkPhaseKey, FRONT );
	TransferBerserkExit( NULL );
	CheckAlreadyOpenExit( *player );
	// The bonus flank owns this reserve budget. The west imp keeps its own map triggers.
	world.Set( "remake_horde_wave_monster_demon_imp_19", "0 0 0 0" );
	StoreProgress( wave, p );
	nextCheck = 0;
}

// Early versions hid map actors and swallowed their activation events. Repair
// only a save carrying those flags. Never revive a dead actor or re-fire a map
// trigger (which would advance doors, counters and scripts a second time).
static void RestoreLegacyArena( idPlayer *player ) {
	if ( !player || berserkWave < 0 || !gameLocal.world ) return;
	idDict &world = gameLocal.world->spawnArgs;
	if ( !world.GetInt( berserkPhaseKey ) || world.GetBool( independentArenaKey ) ) return;
	struct LegacyEntry { const char *actor; const char *source; bool showWhileWaiting; };
	static const LegacyEntry legacy[] = {
		{ "monster_demon_imp_9", "trigger_once_32", false },
		{ "monster_demon_imp_10", "trigger_once_32", false },
		{ "monster_demon_imp_11", "trigger_once_32", false },
		{ "monster_demon_imp_19", "trigger_once_45", false },
		{ berserkAnchor, "trigger_once_36", true },
		{ "monster_demon_imp_14", "monster_demon_imp_19", false },
		{ "monster_demon_imp_13", berserkAnchor, false },
		{ "monster_demon_imp_12", "monster_demon_imp_13", false }
	};
	for ( const LegacyEntry &entry : legacy ) {
		idEntity *actor = gameLocal.FindEntity( entry.actor );
		if ( !actor ) continue;
		actor->spawnArgs.Delete( "remake_berserk_fighting" );
		if ( !actor->spawnArgs.GetBool( "remake_berserk_held" ) ) continue;
		actor->spawnArgs.Delete( "remake_berserk_held" );
		if ( actor->health <= 0 ) continue;
		if ( entry.showWhileWaiting && actor->IsHidden() ) actor->Show();
		idEntity *source = gameLocal.FindEntity( entry.source );
		if ( !source || ( source->IsType( idAI::Type ) && source->health <= 0 ) ) {
			actor->PostEventMS( &EV_Activate, 0, player );
		}
	}
	// The old wave already counted some originals as arrivals. Retire only
	// that bonus sequence so the save does not repeat it or duplicate its boss.
	world.SetBool( independentArenaKey, true );
	world.SetInt( berserkPhaseKey, FINISHED );
	world.Delete( waves[berserkWave].portalKey );
}

// Older saves have wave deadlines and actors in spawn order, but no mix keys.
// Recover only a recent ordinary wave (or a surviving heavy); never change an
// actor already committed to a lane, including one still inside its portal.
static void RestoreHeavySpacing( idPlayer &player ) {
	idDict &world = gameLocal.world->spawnArgs;
	if ( world.FindKey( heavyUntilKey ) || Skill() < 2 ) return;
	const char *const prefix = "remake_horde_";
	idEntity *lastHeavy = NULL;
	int lights = 0;
	for ( idEntity *ent = gameLocal.spawnedEntities.Next(); ent; ent = ent->spawnNode.Next() ) {
		if ( !ent->IsType( idAI::Type ) || ent->name.IcmpPrefix( prefix ) || !ent->name.IcmpPrefix( "remake_horde_berserk_" ) ) continue;
		if ( ( ent->spawnArgs.GetVector( "origin" ) - player.GetPhysics()->GetOrigin() ).LengthSqr() > Square( encounterRadius ) ) continue;
		if ( GetHeavyFamily( ent->spawnArgs ) != LIGHT ) {
			lastHeavy = ent;
			lights = 0;
		} else if ( lastHeavy ) {
			++lights;
		}
	}
	const int due = ( Skill() <= 3 ? 2 : 1 ) - lights;
	if ( !lastHeavy || due <= 0 ) return;
	const char *anchor = lastHeavy->name.c_str() + idStr::Length( prefix );
	const char *ordinal = strrchr( anchor, '_' );
	if ( !ordinal || !idStr::IsNumeric( ordinal + 1 ) ) return;
	const char *key = va( "remake_horde_wave_%.*s", static_cast<int>( ordinal - anchor ), anchor );
	Progress progress;
	if ( sscanf( world.GetString( key ), "%d %d %d %d", &progress.spawned, &progress.limit, &progress.due, &progress.expires ) != 4 ) return;
	const int lastArrival = progress.expires - encounterIdle;
	int until = lastArrival + heavySpacingWindow;
	if ( until <= gameLocal.time || lastArrival > gameLocal.time ) {
		if ( lastHeavy->health <= 0 ) return;
		until = gameLocal.time + heavySpacingWindow;
	}
	world.SetInt( heavySpacingKey, due );
	world.SetInt( heavyUntilKey, until );
	world.SetVector( heavyOriginKey, player.GetPhysics()->GetOrigin() );
}

// Older saves may still have the two idle guards waiting along the
// scientist's path. Only reposition the original untouched, idle actors
// at load time, and only if their later trigger is still present.
static void RestoreReactorRoute() {
	if ( mapName!="alphalabs4" ) return;
	const idDict *catalog=gameLocal.FindEntityDefDict("remake_horde_alphalabs4",false);
	if ( !catalog ) return;
	for ( const idKeyValue *rule=catalog->MatchPrefix("wake "); rule; rule=catalog->MatchPrefix("wake ",rule) ) {
		const char *name=rule->GetKey().c_str()+5;
		idEntity *e=gameLocal.FindEntity(name);
		idEntity *gate=gameLocal.FindEntity(rule->GetValue());
		if ( !e || !gate || !e->IsType(idAI::Type) || e->health<=0 || e->IsHidden() || e->GetBindMaster() ||
		     e->spawnArgs.GetBool("trigger") || e->health<e->spawnArgs.GetInt("health") ||
		     static_cast<idAI*>(e)->GetEnemy() || !OnRescueRoute(e->GetPhysics()->GetAbsBounds()) ) continue;
		char type[96]; idVec3 mark,ground; float yaw;
		const char *spec=catalog->GetString(va("resident %s",name));
		if ( sscanf(spec,"%95s %f %f %f %f",type,&mark.x,&mark.y,&mark.z,&yaw)!=5 ||
		     idStr::Icmp(type,e->GetEntityDefName()) || !FindFloor(mark,ground) || idMath::Fabs(ground.z-mark.z)>6 ) continue;
		const idPhysics *phys=e->GetPhysics();
		if ( gameLocal.clip.Contents(mark,phys->GetClipModel(),phys->GetAxis(),MASK_MONSTERSOLID,e) ||
		     BlocksHiddenActor(phys->GetBounds()+mark,e) ) continue;
		e->SetOrigin(mark);
		e->spawnArgs.SetVector("origin",mark);
		e->spawnArgs.SetFloat("angle",yaw);
		e->spawnArgs.SetBool("trigger",true);
		e->spawnArgs.SetBool("rp_wait_for_gate",true);
		gate->spawnArgs.Set(va("target_rp_%s",name),name);
		gate->FindTargets();
	}
}

static const char *const disposalNames[]={"monster_zsec_machinegun_5","monster_zsec_machinegun_6"};

// Older saves contain the two original names but give them a fixed post
// at the crane. Migrate only unexposed actors. Never move a combatant.
static void RestoreDisposalEscort() {
	if ( mapName!="alphalabs3" || Skill()<2 ) return;
	idEntity *lead=gameLocal.FindEntity(disposalNames[0]), *rear=gameLocal.FindEntity(disposalNames[1]);
	idEntity *call=gameLocal.FindEntity("monster_zsec_shotgun_1");
	if ( !lead || !rear || !call || !lead->IsType(idAI::Type) || !rear->IsType(idAI::Type) ||
	     !call->IsType(idAI::Type) || idStr::Icmp(lead->GetEntityDefName(),squadShield) ||
	     idStr::Icmp(rear->GetEntityDefName(),"monster_zsec_machinegun") ||
	     idStr::Icmp(call->GetEntityDefName(),"monster_zsec_shotgun") ||
	     call->spawnArgs.GetBool("rp_disposal_call") ) return;
	bool migrated=false;
	for ( int i=0;i<2;++i ) {
		idEntity *a=i?rear:lead;
		if ( a->health<=0 || !a->IsHidden() || a->spawnArgs.FindKey("rp_disposal_role") ||
		     idStr::Icmp(a->spawnArgs.GetString("reprisal_pair_peer"),disposalNames[1-i]) ) continue;
		a->spawnArgs.Delete("reprisal_pair_peer");
		a->spawnArgs.Delete("reprisal_pair_shield");
		a->spawnArgs.Delete("reprisal_pair_stage");
		a->spawnArgs.SetInt("rp_disposal_role",i+1);
		migrated=true;
	}
	if ( migrated ) {
		call->spawnArgs.SetBool("rp_disposal_call",true);
		if ( !call->IsHidden() && call->health>0 && !gameLocal.world->spawnArgs.FindKey("rp_disposal_at") )
			gameLocal.world->spawnArgs.SetInt("rp_disposal_at",gameLocal.time+260);
	}
}

static void UpdateDisposalEscort( idPlayer &player ) {
	idDict &world=gameLocal.world->spawnArgs;
	const int start=world.GetInt("rp_disposal_at","-1");
	const int age=gameLocal.time-start;
	if ( start<0 || age<0 || age>16200 ) return;
	idAI *squad[2]={NULL,NULL};
	for ( int i=0;i<2;++i ) {
		idEntity *a=gameLocal.FindEntity(disposalNames[i]);
		if ( !a || !a->IsType(idAI::Type) || a->health<=0 || a->spawnArgs.GetInt("rp_disposal_role")!=i+1 ) continue;
		idAI &guard=*static_cast<idAI*>(a);
		squad[i]=&guard;
		if ( !guard.IsHidden() || guard.spawnArgs.GetBool("rp_disposal_release") || age>9500 ) continue;
		if ( i && squad[0] && (squad[0]->IsHidden() || gameLocal.time-squad[0]->spawnArgs.GetInt("rp_disposal_exit")<630) ) continue;
		// Primary lane behind the stairwell. The fallback stays on the
		// same side of the junction, beyond the crates. No room probes.
		for ( int lane=0;lane<2;++lane ) {
			const idVec3 at=lane?idVec3(2980,i?714.f:625.f,-288):idVec3(2752,i?711.f:628.f,-288);
			idVec3 floor;
			if ( !FindFloor(at,floor) || idMath::Fabs(floor.z-at.z)>6.f ) continue;
			const idPhysics *physics=guard.GetPhysics();
			const idVec3 foot=floor+idVec3(0,0,1.f-physics->GetBounds()[0].z);
			idBounds box;
			box.FromTransformedBounds(physics->GetBounds(),foot,physics->GetAxis());
			if ( gameLocal.clip.Contents(foot,physics->GetClipModel(),physics->GetAxis(),MASK_MONSTERSOLID,&guard) ||
			     BlocksHiddenActor(box,&guard) || !DisposalEntry(guard,foot,box) ) continue;
			guard.SetOrigin(foot);
			hiddenActorFrame=-1;
			guard.spawnArgs.SetVector("origin",foot);
			guard.spawnArgs.SetFloat("angle",lane?180.f:270.f);
			guard.spawnArgs.SetInt("rp_disposal_exit",gameLocal.time);
			guard.spawnArgs.SetBool("rp_disposal_release",true);
			guard.ProcessEvent(&EV_Activate,&player);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Disposal escort %s via %s\n",guard.GetName(),foot.ToString(1));
			break;
		}
	}
	// Start in pursuit. Form a pair only after both guards reach a spot
	// with a line of fire, enough room to peek and two safe walk paths.
	if ( squad[0] && squad[1] && !squad[0]->IsHidden() && !squad[1]->IsHidden() &&
	     !squad[0]->spawnArgs.FindKey("reprisal_pair_peer") && !squad[1]->spawnArgs.FindKey("reprisal_pair_peer") &&
	     squad[0]->TryFormWaveShieldPair(*squad[1],player) )
		world.SetInt("rp_disposal_at",-1);
}

// The glass corridor is a scripted, inaccessible set. Older saves can
// contain a ceiling ambush directly on the third marine's corner and a
// feigning zombie beside his stop marker. Retire only those placements.
// No scripted triggers, kills, pickups or encounter counters are fired.
static void ClearLegacyBravoLane() {
	if ( mapName!="alphalabs2" ) return;
	bool removedImp=false;
	const idBounds lane( idVec3(-3140,974,164), idVec3(-2510,1200,334) );
	for ( int i=0; i<2; ++i ) {
		idEntity *e=gameLocal.FindEntity(i?"reprisal_post_alphalabs2_02":"reprisal_post_alphalabs2_01");
		if ( !e || !e->IsType(idAI::Type) || e->GetBindMaster() ||
		     idStr::Icmp(e->GetEntityDefName(),i?"monster_zombie_maint":"monster_demon_imp") ||
		     !lane.ContainsPoint(e->spawnArgs.GetVector("origin")) ||
		     !lane.ContainsPoint(e->GetPhysics()->GetOrigin()) ) continue;
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Clearing Bravo route %s\n",e->GetName());
		if(!i)removedImp=true;
		e->PostEventMS(&EV_Remove,0);
	}
	// An in-progress save can have the last runner waiting for an
	// obstacle which is no longer there. Let his own path script continue
	// to the next marker when he is already at the blocked bend.
	if(!removedImp)return;
	idEntity *runner=gameLocal.FindEntity("char_marine_helmet_p90_3");
	idEntity *bend=gameLocal.FindEntity("path_corner_17");
	if(!runner || !bend || !runner->IsType(idAI::Type) || runner->health<=0 ||
	   idStr::Icmp(runner->GetEntityDefName(),"alphalabs2_marine_helmet_p90") ||
	   (runner->GetPhysics()->GetOrigin()-bend->GetPhysics()->GetOrigin()).LengthSqr()>Square(68.f))return;
	// Discard the saved obstacle-avoidance loop too. The stock idle
	// state resumes current_path, including the look back and exit trigger.
	int *path=reinterpret_cast<int*>(runner->scriptObject.GetVariable("current_path",ev_entity));
	idEntity *next=gameLocal.FindEntity("marine3path2");
	const function_t *idle=runner->scriptObject.GetFunction("state_Idle");
	if(!path || *path!=bend->entityNumber+1 || !next || !idle ||
	   idStr::Icmp(bend->spawnArgs.GetString("target"),next->GetName()))return;
	const idEventDef *stop=idEventDef::FindEvent("stopMove");
	if(stop)runner->ProcessEvent(stop);
	*path=next->entityNumber+1;
	static_cast<idAI*>(runner)->SetState(idle);
	if(g_debugDamage.GetBool())gameLocal.Printf("Bravo runner resumed at %s\n",next->GetName());
}

void RestoreEncounters( idPlayer *player ) {
	if ( !player || !gameLocal.world || gameLocal.isMultiplayer ) return;
	// Pre-2.0 saves may already contain the optional helper. Only remove that
	// encounter's own actor, without firing kill/drop events or touching the
	// original NPCs, hostile guards or the range's opt-in target helpers.
	if ( (mapName=="enpro" || mapName=="comm1") && gameLocal.world->spawnArgs.GetBool("reprisal_rescue_done") ) {
		for ( idEntity *e=gameLocal.spawnedEntities.Next(); e; e=e->spawnNode.Next() ) {
			if ( !e->IsType(idAI::Type) || !e->spawnArgs.GetBool("reprisal_ally") ||
			     e->spawnArgs.GetInt("reprisal_test_desk") || idStr::Icmp(e->spawnArgs.GetString("classname"),"monster_zsec_machinegun") ||
			     idStr::Icmp(e->spawnArgs.GetString("skin"),"skins/reprisal/security") ) continue;
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Retiring legacy campaign helper %s\n", e->GetName());
			e->PostEventMS(&EV_Remove, 0);
		}
	}
	ClearLegacyBravoLane();
	RestoreDisposalEscort();
	RestoreReactorRoute();
	RestoreLegacyArena( player );
	if ( berserkWave >= 0 && Skill() >= 2 ) {
		// Earlier saves can contain a rushing imp whose animation scripts never started.
		// Resume just the missing channels, preserving the combat state and attack timers.
		for ( int i = 0; i < 3; ++i ) {
			idEntity *imp = gameLocal.FindEntity( ArenaActorName( i ) );
			if ( !imp || !imp->IsType( idAI::Type ) || imp->health <= 0 || imp->IsHidden() ||
			     !imp->spawnArgs.GetBool( "remake_horde_reinforcement" ) ||
			     idStr::Icmp( imp->spawnArgs.GetString( "scriptobject" ), "monster_demon_imp" ) ) continue;
			idAI *actor = static_cast<idAI *>( imp );
			if ( !*actor->GetAnimState( ANIMCHANNEL_TORSO ) ) actor->SetAnimState( ANIMCHANNEL_TORSO, "Torso_Idle", 0 );
			if ( !*actor->GetAnimState( ANIMCHANNEL_LEGS ) ) actor->SetAnimState( ANIMCHANNEL_LEGS, "Legs_Idle", 0 );
		}
	}
	RestoreHeavySpacing( *player );
	idDict &world = gameLocal.world->spawnArgs;
	const int tier = Skill();
	for ( int i = 0; i < waves.Num(); ++i ) {
		const Wave &wave = waves[i];
		// Old builds emitted an unbound FX before selecting the final lane.
		int ordinal, deadline;
		idVec3 origin;
		if ( sscanf( world.GetString( wave.portalKey ), "%d %d %f %f %f", &ordinal, &deadline, &origin.x, &origin.y, &origin.z ) == 5 ) {
			for ( idEntity *e = gameLocal.spawnedEntities.Next(); e; e = e->spawnNode.Next() ) {
				if ( e->IsType( idEntityFx::Type ) && !e->GetBindMaster() &&
				     !idStr::Icmpn( e->spawnArgs.GetString( "fx" ), "fx/teleporter", 13 ) &&
				     ( e->GetPhysics()->GetOrigin() - origin ).LengthSqr() < 0.01f ) e->PostEventMS( &EV_Remove, 0 );
			}
			world.Delete( wave.portalKey );
		}
		Progress p;
		if ( !ReadProgress( wave, p ) || !p.limit ) continue;
		p.limit = Tickets( wave );
		if ( i != berserkWave ) p.expires = Min( p.expires, gameLocal.time + encounterIdle );
		bool activeBaron = false;
		if ( i == berserkWave && p.limit && p.spawned > 0 ) {
			// A save can have spent its spawn budget while the last actor still has two lives.
			idEntity *last = gameLocal.FindEntity( ArenaActorName( p.spawned - 1 ) );
			activeBaron = last && last->health > 0 && last->spawnArgs.GetInt( "reprisal_baron_phase" ) > 0;
			if ( activeBaron ) {
				p.limit = p.spawned;
				world.SetInt( berserkPhaseKey, KNIGHT );
			}
		}
		if ( !p.limit || ( p.spawned >= p.limit && !ShieldPending( wave ) ) ) {
			p.expires = 0;
			if ( i == berserkWave && !activeBaron ) world.SetInt( berserkPhaseKey, FINISHED );
		}
		StoreProgress( wave, p );
	}
	if ( berserkWave >= 0 ) {
		const int phase = world.GetInt( berserkPhaseKey );
		if ( phase > ARENA_OFF && phase < FINISHED ) {
			Progress p;
			idEntity *baron = phase == KNIGHT && ReadProgress( waves[berserkWave], p ) && p.spawned > 0
				? gameLocal.FindEntity( ArenaActorName( p.spawned - 1 ) ) : NULL;
			TransferBerserkExit( baron );
			CheckAlreadyOpenExit( *player );
		} else {
			LegacyBerserkWall( false );
			if ( tier < 2 && world.GetBool( transferredExit ) ) {
				world.Delete( transferredExit );
				idEntity *relay = gameLocal.FindEntity( arenaExit );
				idEntity *knight = gameLocal.FindEntity( "monster_demon_hellknight_5" );
				if ( knight && knight->health > 0 ) SetExitTarget( knight, relay, true );
				else if ( relay && !BerserkExitOpened() ) relay->PostEventMS( &EV_Activate, 1, player );
			}
		}
	}
	if ( tier > 2 ) return;
	idEntity *relay = mapName == "admin" ? gameLocal.FindEntity( "clipsonground" ) : NULL;
	if ( relay ) {
		if ( tier < 2 ) relay->spawnArgs.Delete( "target_remake_breach_1" );
		relay->spawnArgs.Delete( "target_remake_breach_2" );
		relay->FindTargets();
	}
	for ( idEntity *e = gameLocal.spawnedEntities.Next(); e; e = e->spawnNode.Next() ) {
		if ( e->health <= 0 || !e->IsType( idAI::Type ) ) continue;
		const bool extra = tier < 2 && ( ( !PlusRun() && !e->name.IcmpPrefix( "remake_horde_" ) ) || e->name == "remake_admin_breach_imp_1" );
		if ( extra || e->name == "remake_admin_breach_imp_2" ) e->PostEventMS( &EV_Remove, 0 );
	}
}

void Engaged( const idAI *actor, idPlayer *player ) {
	if ( WaveSkill() < 2 || !waves.Num() || !Playing( player ) || actor->IsHidden() ||
	     ( actor->GetPhysics()->GetOrigin() - player->GetPhysics()->GetOrigin() ).LengthSqr() > Square( encounterRadius ) ) return;
	for ( int i = 0; i < waves.Num(); ++i ) {
		const Wave &wave = waves[i];
		if ( i != berserkWave && !wave.anchor.Icmp( actor->name ) && !gameLocal.world->spawnArgs.FindKey( wave.saveKey ) ) {
			Start( wave );
			break;
		}
	}
}

bool ArrivalPending( const idPlayer &player ) {
	if ( WaveSkill() < 2 ) return false;
	const idVec3 origin = player.GetPhysics()->GetOrigin();
	for ( int i = 0; i < waves.Num(); ++i ) {
		Progress p;
		const Wave &wave = waves[i];
		if ( !ReadProgress( wave, p ) || p.spawned >= p.limit || p.due > gameLocal.time + 2100 ) continue;
		if ( i == berserkWave ) {
			const int phase = gameLocal.world->spawnArgs.GetInt( berserkPhaseKey );
			if ( phase >= FRONT && phase <= FLANK && (warningOrigin - origin).LengthSqr() <= Square(1600.0f) ) return true;
			continue;
		}
		if ( p.expires <= gameLocal.time || ( wave.origin - origin ).LengthSqr() > Square( waveRadius ) ) continue;
		for ( int j = 0; j < wave.entries.Num(); ++j ) {
			if ( (wave.entries[j].origin - origin).LengthSqr() <= Square(1250.0f) ) return true;
		}
	}
	return false;
}

static void HallNoise( const idVec3 &at, const char *shader, bool arc, int owner ) {
	idDict a;
	a.SetVector("origin",at);
	if ( owner ) a.SetInt("reprisal_test_desk",owner);
	idEntity *e=gameLocal.SpawnEntityType(idStaticEntity::Type,&a);
	if ( e ) {
		e->StartSoundShader(declManager->FindSound(shader),SND_CHANNEL_BODY,0,false,NULL);
		e->PostEventMS(&EV_Remove,3400);
	}
	if ( arc ) {
		a.Set("_color",".38 .55 .79");
		a.Set("light_radius","132 132 108");
		a.SetBool("noshadows",true);
		idLight *flash=static_cast<idLight*>(gameLocal.SpawnEntityType(idLight::Type,&a));
		if ( flash ) { flash->FadeOut(.21f); flash->PostEventMS(&EV_Remove,300); }
		corpseGore::EmitDrops("reprisal_phase_sparks",at,idVec3(0,0,-1),gameLocal.time);
	}
}

// A low exit in front of the grille, with a clear path away from the vent.
// Never move, hide or fire a retail trigger, door or vent cover.
static bool DuctMouth( const idVec3 &at, const idPlayer &p, idVec3 &spot ) {
	const idVec3 up(0,0,1);
	idVec3 dir=p.GetPhysics()->GetOrigin()-at; dir.z=0;
	if ( dir.Normalize()<72 ) return false;
	const idBounds box(idVec3(-24,-24,0),idVec3(24,24,41));
	for ( int i=0;i<5;++i ) {
		const idVec3 face=dir*idAngles(0,(i%2?1:-1)*((i+1)/2)*41.f,0).ToMat3();
		const idVec3 start=at+face*34+up*30;
		trace_t tr;
		gameLocal.clip.TracePoint(tr,start,start-up*189,MASK_SOLID,NULL);
		if ( tr.fraction==1 || tr.c.normal.z<.89f || tr.c.entityNum!=ENTITYNUM_WORLD ) continue;
		const idVec3 floor=tr.endpos+up*1.5f;
		if ( (p.GetPhysics()->GetOrigin()-floor).LengthSqr()<Square(125.f) ) continue;
		gameLocal.clip.TraceBounds(tr,floor,floor+face*56,box,MASK_MONSTERSOLID|CONTENTS_BODY|CONTENTS_CORPSE,NULL);
		if ( tr.fraction<1 ) continue;
		// Keep the full emergence stride supported and visible, even at a ledge.
		const idVec3 exit=floor+face*56;
		if ( (p.GetPhysics()->GetOrigin()-exit).LengthSqr()<Square(112.f) ) continue;
		gameLocal.clip.TracePoint(tr,exit+up*4,exit-up*12,MASK_SOLID,NULL);
		if ( tr.fraction==1 || tr.c.normal.z<.89f || tr.c.entityNum!=ENTITYNUM_WORLD ) continue;
		gameLocal.clip.TracePoint(tr,p.GetEyePosition(),floor+up*15,MASK_SOLID,&p);
		if ( tr.fraction<1 ) continue;
		gameLocal.clip.TracePoint(tr,floor+up*20,at+face*22,MASK_SOLID,NULL);
		if ( tr.fraction<1 && (tr.endpos-at).LengthSqr()>Square(39.f) ) continue;
		spot=floor; return true;
	}
	return false;
}

static bool SendTrite( idPlayer &p, const idVec3 &at, int owner ) {
	idVec3 floor;
	if ( !DuctMouth(at,p,floor) ) return false;
	idDict a; a.Set("classname","monster_demon_trite");
	a.SetVector("origin",floor);
	a.SetFloat("angle",(floor-at).ToYaw());
	if ( owner ) a.SetInt("reprisal_test_desk",owner);
	idEntity *e=NULL;
	if ( !gameLocal.SpawnEntityDef(a,&e) || !e || !e->IsType(idAI::Type) ) return false;
	static_cast<idAI*>(e)->ActivateSpawn(&p);
	static_cast<idAI*>(e)->EmergeFromDuct();
	HallNoise(at,"sact1_vent_05s_open",false,owner);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Vent exit %s at %s\n",e->GetName(),floor.ToString(1));
	return true;
}

#include "FieldWhispers.inl"
#include "Crossing.inl"

// A close pass followed by separation is required. The player can inspect
// the body or back away watching it without triggering the ambush.
static bool PassedBody(idPlayer &p,idDict &story,int now) {
	if (!walkPast.Num() || story.GetBool("reprisal_woke_once") || p.fl.notarget ||
	    !cvarSystem->GetCVarBool("g_horrorFX") || !p.GetPhysics()->HasGroundContacts()) return false;
	const idVec3 foot=p.GetPhysics()->GetOrigin();
	for(int i=0;i<walkPast.Num();++i) {
		idEntity *e=gameLocal.FindEntity(walkPast[i]);
		if (!e || !e->IsType(idAFEntity_Base::Type) || e->IsHidden() || e->GetBindMaster() ||
		    e->targets.Num() || e->spawnArgs.GetBool("reprisal_wake_spent") ||
		    e->spawnArgs.GetBool("reprisal_resurrected") || e->spawnArgs.GetInt("remake_sever_mask") ||
		    !e->GetPhysics()->IsAtRest()) continue;
		const idVec3 center=e->GetPhysics()->GetAbsBounds().GetCenter();
		idVec3 dir=center-foot;
		if (idMath::Fabs(dir.z)>38 || dir.LengthSqr()>Square(220.f)) continue;
		dir.z=0;
		const float dist=dir.Normalize();
		trace_t tr;
		if(gameLocal.clip.TracePoint(tr,p.GetEyePosition(),center,MASK_SOLID,&p) && tr.c.entityNum!=e->entityNumber) continue;
		suspenseTick=now+125;
		if (dist<81) {
			e->spawnArgs.SetInt("rp_pass_until",now+1750);
			continue;
		}
		if (dist>183 || e->spawnArgs.GetInt("rp_pass_until")<=now || dir*p.viewAngles.ToForward()>-.23f ||
			dir*p.GetPhysics()->GetLinearVelocity()>-18) continue;
		e->spawnArgs.Delete("rp_pass_until");
		if (!idAI::WakeMarine(*static_cast<idAFEntity_Base*>(e),p)) continue;
		story.SetBool("reprisal_woke_once",true);
		story.SetInt("reprisal_hush_due",now+18000);
		if(g_debugDamage.GetBool()) gameLocal.Printf("Walk-past wake %s distance %.0f\n",e->GetName(),dist);
		return true;
	}
	return false;
}

#include "CampaignHorror.inl"
static void Suspense( idPlayer &p ) {
	idDict &story=gameLocal.world->spawnArgs;
	const int now=gameLocal.time;
	suspenseTick=now+470;
	if ( story.GetInt("reprisal_hush_due")>now || !Playing(&p) || p.objectiveSystemOpen ||
	     p.noclip || gameLocal.world->spawnArgs.GetBool("no_Weapons") ) return;
	const idVec3 foot=p.GetPhysics()->GetOrigin();
	const bool queued=story.FindKey("reprisal_hush_action")!=NULL;
	for ( idEntity *e=gameLocal.activeEntities.Next();e;e=e->activeNode.Next() ) {
		if ( !e->IsType(idAI::Type) || e->health<=0 || e->IsHidden() || e->fl.isDormant ||
		     static_cast<idAI*>(e)->GetEnemy()!=&p || (e->GetPhysics()->GetOrigin()-foot).LengthSqr()>Square(888.f) ) continue;
		story.SetInt("reprisal_hush_due",now+8500);
		story.Delete("reprisal_hush_action"); return;
	}
	if ( queued ) {
		const int op=story.GetInt("reprisal_hush_action");
		story.Delete("reprisal_hush_action");
		const idVec3 at=story.GetVector("reprisal_hush_at");
		story.SetInt("reprisal_hush_due",now+12500);
		if ( (at-foot).LengthSqr()>Square(520.f) ) return;
		if ( op==1 ) {
			if ( SendTrite(p,at,0) ) story.SetBool("reprisal_duct_used",true);
		} else {
			idEntityPtr<idEntity> ref;
			if ( ref.SetSpawnId(story.GetInt("reprisal_wake_id")) && ref.GetEntity() &&
			     ref.GetEntity()->IsType(idAFEntity_Base::Type) && idAI::WakeMarine(*static_cast<idAFEntity_Base*>(ref.GetEntity()),p) )
				story.SetBool("reprisal_woke_once",true);
		}
		return;
	}
	if (PassedBody(p,story,now)) return;
	if(SlipAway(p,story,now))return;
	idVec3 site; int action=0;
	if ( !story.GetBool("reprisal_duct_used") ) for ( int i=0;i<ducts.Num();i++ ) {
		const idVec3 delta=foot-ducts[i];
		if ( delta.LengthSqr()>Square(385.f) || delta.LengthSqr()<Square(205.f) ||
		     idMath::Fabs(delta.z)>155 || !DuctMouth(ducts[i],p,site) ) continue;
		site=ducts[i]; action=1; break;
	}
	if ( !action && !story.GetBool("reprisal_woke_once") ) for ( int i=0;i<fallen.Num();++i ) {
		idEntity *body=gameLocal.FindEntity(fallen[i]);
		if ( !body || !body->IsType(idAFEntity_Base::Type) || body->IsHidden() || body->GetBindMaster() ||
		     body->targets.Num() || body->spawnArgs.GetBool("reprisal_wake_spent") || !body->GetPhysics()->IsAtRest() ||
		     (!story.GetBool("rp_body_dragged") && body->spawnArgs.GetInt("rp_body_seen")>now && ducts.Num()) ) continue;
		site=body->GetPhysics()->GetAbsBounds().GetCenter();
		idVec3 delta=site-p.GetEyePosition();
		const float range=delta.Normalize();
		if ( range<123 || range>306 || delta*p.viewAngles.ToForward()<.61f ) continue;
		trace_t tr; gameLocal.clip.TracePoint(tr,p.GetEyePosition(),site,MASK_SOLID,&p);
		if ( tr.fraction<1 ) continue;
		body->spawnArgs.SetBool("reprisal_wake_spent",true);
		story.SetInt("reprisal_wake_id",gameLocal.GetSpawnId(body)); action=2; break;
	}
	if ( action ) {
		if ( !story.GetBool("reprisal_power_event") && !g_skipFX.GetBool() ) {
			idLight::PulseCluster(site,false,true);
			story.SetBool("reprisal_power_event",true);
		}
		story.SetInt("reprisal_hush_action",action);
		story.SetInt("reprisal_hush_due",now+(action==1?880:1320));
		story.SetVector("reprisal_hush_at",site);
		const bool lure=action==1 && cvarSystem->GetCVarBool("g_horrorFX") && !story.GetBool("rp_mimic");
		if(lure)story.SetBool("rp_mimic",true);
		HallNoise(site,lure?"rp_omen_help":action==1?"al2_maggot_rattlecage":"whispers_01",false,0);
		return;
	}
	// The sound bed only visits new ground and never alters the map lights.
	if ( !story.FindKey("reprisal_echo_due") ) story.SetInt("reprisal_echo_due",now+20100);
	if ( now<story.GetInt("reprisal_echo_due") ||
	     (story.FindKey("reprisal_echo_last") && (foot-story.GetVector("reprisal_echo_last")).LengthSqr()<Square(290.f)) ) return;
	const int index=story.GetInt("reprisal_echo_ix");
	story.SetInt("reprisal_echo_due",now+30100+(now%11089));
	story.SetVector("reprisal_echo_last",foot);
	story.SetInt("reprisal_echo_ix",index+1);
	idVec3 start=p.GetEyePosition();
	idVec3 toward=idAngles(-19,p.viewAngles.yaw+(index%2?59:-72),0).ToForward();
	trace_t tr; gameLocal.clip.TracePoint(tr,start,start+toward*302,MASK_SOLID,&p);
	if ( (tr.endpos-start).LengthSqr()<Square(55.f) ) return;
	HallNoise(tr.endpos-toward*5,index%3==0?"shaky_metal_bangs":index%3==1?"whispers_02":"pinkyscrape1",
		index%3==0 && tr.fraction<1,0);
}

void TestAtmosphere( idPlayer &p, idEntity &cue, int owner ) {
	const int choice=cue.spawnArgs.GetInt("reprisal_demo_event");
	const idVec3 at=cue.GetPhysics()->GetOrigin();
	if ( choice==1 ) SendTrite(p,at,owner);
	else if ( choice==2 && cue.IsType(idAFEntity_Base::Type) ) idAI::WakeMarine(*static_cast<idAFEntity_Base*>(&cue),p);
	else HallNoise(at,"shaky_metal_bangs",true,owner);
}

void Update( idPlayer *player ) {
	if ( player && gameLocal.world && !gameLocal.isMultiplayer ) Passage(*player);
	if ( player && gameLocal.world && omens.Num() && gameLocal.time>=omenTick ) ApproachingDemons(*player);
	if (player && gameLocal.world && !gameLocal.isMultiplayer) {
		idDict &s=gameLocal.world->spawnArgs;
		if(s.FindKey("rp_drag_id") && gameLocal.time>=s.GetInt("rp_drag_tick"))PullIntoDark(*player,s);
		if((ducts.Num() || fallen.Num() || walkPast.Num()) && gameLocal.time>=suspenseTick)Suspense(*player);
	}
	CheckExitCaller( player );
	if ( WaveSkill() < 2 || !waves.Num() || gameLocal.time < nextCheck || !Playing( player ) || player->objectiveSystemOpen ) return;
	const ArenaPhase phase = berserkWave >= 0 ? static_cast<ArenaPhase>( gameLocal.world->spawnArgs.GetInt( berserkPhaseKey ) ) : ARENA_OFF;
	nextCheck = gameLocal.time + ( phase > ARENA_OFF && phase < KNIGHT ? 160 : 400 );
	if ( mapName=="alphalabs3" ) UpdateDisposalEscort(*player);
	ArrivalBudget budget;
	if ( phase != ARENA_OFF ) {
		Progress arena;
		if ( ReadProgress( waves[berserkWave], arena ) ) UpdateArena( waves[berserkWave], arena, player, phase, budget );
	}
	for ( int i = 0; i < waves.Num(); ++i ) {
		if ( i == berserkWave && phase != ARENA_OFF ) continue;
		const Wave &wave = waves[i];
		Progress p;
		if ( !ReadProgress( wave, p ) ) {
			if ( i == berserkWave ) continue;
			if ( ShieldPending( wave ) && (wave.origin - player->GetPhysics()->GetOrigin()).LengthSqr() <= Square( waveRadius ) ) {
				ReinforceSquad( waves[i], player, budget, false );
			}
			idEntity *original = gameLocal.FindEntity( wave.anchor );
			if ( original && original->health > 0 && original->IsType( idAI::Type ) ) {
				idAI *ai = static_cast<idAI *>( original );
				if ( ai->GetEnemy() == player && !ai->IsHidden() &&
				     ( ai->GetPhysics()->GetOrigin() - player->GetPhysics()->GetOrigin() ).LengthSqr() <= Square( encounterRadius ) ) Start( wave );
			}
			continue;
		}
		MatchShieldPair( waves[i], p, *player );
		if ( !p.expires || !p.limit ) continue;
		const bool pendingShield = ShieldPending( wave );
		if ( p.spawned >= p.limit && !pendingShield ) continue;
		if ( ( wave.origin - player->GetPhysics()->GetOrigin() ).LengthSqr() > Square( waveRadius ) || gameLocal.time >= p.expires ) {
			p.expires = 0;
			StoreProgress( wave, p );
			continue;
		}
		if ( pendingShield ) ReinforceSquad( waves[i], player, budget );
		if ( p.spawned >= p.limit || gameLocal.time < p.due ) continue;
		const bool available = budget.Available( player );
		if ( budget.inCombat ) p.expires = gameLocal.time + encounterIdle;
		if ( !available ) {
			if ( budget.inCombat ) StoreProgress( wave, p );
			continue;
		}
		bool light;
		if ( Dispatch( wave, p.spawned, player, budget, false, light ) ) {
			budget.Spawned();
			++p.spawned;
			int spacing = arrivalTime[WaveSkill()];
			if ( PlusRun() ) spacing = spacing * 9 / 10;
			// Spend two existing tickets together only when two distinct approaches
			// are open. Pay back the second interval before the next group.
			if ( light && Skill() >= 3 && p.spawned % 3 == 1 && p.spawned < p.limit &&
			     budget.Available( player ) && budget.inCombat && Dispatch( wave, p.spawned, player, budget, true, light ) ) {
				budget.Spawned();
				++p.spawned;
				spacing *= 2;
			}
			p.due = gameLocal.time + spacing;
		} else {
			// A player guarding the entry should not trigger a full lane search
			// every arena tick. Retry at normal encounter cadence.
			p.due = gameLocal.time + 750;
		}
		StoreProgress( wave, p );
	}
}

// Inspect live placements on demand only. This also works with add-on catalogs.
// An actor may have moved, died or been removed by a script since map load.
static void AuditPlacements() {
	const idDict *catalog = gameLocal.FindEntityDefDict( va( "remake_horde_%s", mapName.c_str() ), false );
	const char *const prefixes[] = { "resident ", "plasma guard " };
	int found = 0, missing = 0, inactive = 0, blocked = 0, unreachable = 0;
	for ( int i = 0; catalog && i < 2; ++i ) {
		const char *prefix = prefixes[i];
		for ( const idKeyValue *row = catalog->MatchPrefix( prefix ); row; row = catalog->MatchPrefix( prefix, row ) ) {
			const char *name = row->GetKey().c_str() + idStr::Length( prefix );
			idEntity *actor = gameLocal.FindEntity( name );
			if ( !actor || !actor->IsType( idAI::Type ) ) {
				gameLocal.Printf( "audit absent %s %s\n", mapName.c_str(), name );
				++missing;
				continue;
			}
			++found;
			if ( actor->health <= 0 || actor->IsHidden() ) {
				++inactive;
				continue;
			}
			const idPhysics *physics = actor->GetPhysics();
			const idVec3 origin = physics->GetOrigin();
			// Inset the collision box to ignore contact with floors and door frames.
			const idBounds box = physics->GetBounds().Expand( -1.f );
			trace_t hit;
			const bool solid = !box.IsCleared() &&
				gameLocal.clip.TraceBounds( hit, origin, origin, box, MASK_MONSTERSOLID, actor );
			const idAAS *aas = gameLocal.GetAAS( actor->spawnArgs.GetString( "use_aas" ) );
			bool area = false;
			if ( aas && aas->GetSettings() ) {
				idBounds search = aas->GetSettings()->boundingBoxes[0];
				search[0].z = -32;
				search[1].z = 32;
				area = aas->PointReachableAreaNum( origin, search, AREA_REACHABLE_WALK ) != 0;
			}
			if ( solid ) ++blocked;
			if ( !area ) ++unreachable;
			if ( solid || !area ) {
				gameLocal.Printf( "audit placement %s %s at (%s) hit=%d walk=%d perch=%d\n",
					mapName.c_str(), name, origin.ToString(), solid ? hit.c.entityNum : -1,
					int(area), int(actor->spawnArgs.GetBool( "reprisal_perch" )) );
			}
		}
	}
	// Pickups have a persistent world key after the player takes them. A
	// missing entity alone is not evidence that the spawn failed.
	int supplies = 0, unplaced = 0;
	for ( int i = 0; catalog && i < 4; ++i ) {
		if ( !SuppliesEnabled( i ) ) continue;
		const char *prefix = supplyGroups[i];
		for ( const idKeyValue *row = catalog->MatchPrefix( prefix ); row; row = catalog->MatchPrefix( prefix, row ) ) {
			++supplies;
			const char *key = row->GetKey().c_str() + idStr::Length( prefix );
			const bool ammo = !row->GetValue().IcmpPrefix( "ammo_" );
			const idStr name = va( ammo ? "reprisal_ammo_%s" : "reprisal_aid_%s", key );
			if ( !gameLocal.world->spawnArgs.GetBool( name ) && !gameLocal.FindEntity( name ) ) {
				++unplaced;
				gameLocal.Printf( "audit supply %s %s\n", mapName.c_str(), name.c_str() );
			}
		}
	}
	if ( gameLocal.spawnedEntityCount != gameLocal.spawnedEntities.Num() )
		gameLocal.Warning( "Entity counter mismatch on %s", mapName.c_str() );
	gameLocal.Printf( "audit map=%s catalog=%d actors=%d missing=%d inactive=%d blocked=%d noarea=%d supplies=%d unplaced=%d entities=%d\n",
		mapName.c_str(), int(catalog != NULL), found, missing, inactive, blocked, unreachable, supplies, unplaced,
		gameLocal.spawnedEntities.Num() );
}

void Status( const idCmdArgs &args ) {
	if ( !gameLocal.world ) return;
	if ( args.Argc() == 2 && !idStr::Icmp( args.Argv(1), "audit" ) ) AuditPlacements();
	int budget = 0, spawned = 0;
	idPlayer *player = gameLocal.GetLocalPlayer();
	for ( int i = 0; i < waves.Num(); ++i ) {
		const Wave &wave = waves[i];
		Progress p;
		const bool started = ReadProgress( wave, p );
		const int limit = started ? p.limit : Tickets( wave );
		budget += limit;
		spawned += p.spawned;
		if ( args.Argc() > 1 && wave.anchor.Icmp( args.Argv(1) ) ) continue;
		const char *state = !started ? "waiting" : p.spawned >= limit ? "done" : p.expires ? "active" : "expired";
		if ( i == berserkWave && gameLocal.world->spawnArgs.GetInt( berserkPhaseKey ) && p.spawned < limit ) state = "active";
		gameLocal.Printf( "wave %s spawned=%d limit=%d state=%s\n", wave.anchor.c_str(), p.spawned, limit, state );
		if ( i == berserkWave && args.Argc() > 1 ) {
			const char *const names[] = { "waiting", "front", "warning", "flank", "knight", "done" };
			const int phase = gameLocal.world->spawnArgs.GetInt( berserkPhaseKey );
			if ( player ) {
				for ( int j = 0; j < knightLanes.Num(); ++j ) {
					const EntryPoint &entry = knightLanes[j];
					bool exposed;
					idVec3 point;
					const char *left = CheckEntry( entry, player, -1, point, exposed, true );
					const char *right = CheckEntry( entry, player, 1, point, exposed, true );
					const char *middle = CheckEntry( entry, player, 0, point, exposed, true );
					gameLocal.Printf( "  knight %s center=%s left=%s right=%s\n", entry.name.c_str(),
					                  middle ? middle : exposed ? "portal" : "clear", left ? left : "clear", right ? right : "clear" );
				}
			}
			const int front = Min( 3, p.spawned );
			const int flank = Max( 0, Min( p.spawned, limit - 1 ) - 3 );
			gameLocal.Printf( "berserk phase=%s front=%d flank=%d frontAlive=%d flankAlive=%d\n",
				names[idMath::ClampInt( 0, FINISHED, phase )], front, flank, ArenaLiving( 0, front ), ArenaLiving( 3, 3 + flank ) );
		}
		if ( args.Argc() > 1 && player ) {
			if ( i != berserkWave ) {
				ArrivalBudget current;
				current.Count( player );
				ArrivalChoice next;
				if ( ChooseArrival( wave, p.spawned, player, current, next ) ) {
					gameLocal.Printf( "  next %s via %s at (%s) route=%d direction=(%s) %s\n", next.entry.monster.c_str(),
					                  next.entry.name.c_str(), next.point.ToString(), next.travel, next.direction.ToString(),
					                  next.teleport ? "portal" : "covered" );
				}
			}
			for ( int j = 0; j < wave.entries.Num(); ++j ) {
				const EntryPoint &e = wave.entries[j];
				bool teleport;
				idVec3 point;
				const char *reason = CheckEntry( e, player, 0, point, teleport );
				gameLocal.Printf( "  lane %s %s (%s) %s\n", e.name.c_str(), e.monster.c_str(), e.origin.ToString(), reason ? reason : teleport ? "portal" : "clear" );
				if ( reason && ( !strcmp( reason, "occupied" ) || !strcmp( reason, "player clearance" ) || !strcmp( reason, "exposed" ) ) ) {
					const char *left = CheckEntry( e, player, 1, point, teleport );
					const char *right = CheckEntry( e, player, -1, point, teleport );
					gameLocal.Printf( "    left=%s right=%s\n", left ? left : "clear", right ? right : "clear" );
				}
			}
		}
	}
	ArrivalBudget current;
	current.Count( NULL );
	gameLocal.Printf( "horde %s skill=%d waves=%d budget=%d spawned=%d alive=%d\n", mapName.c_str(), Skill(), waves.Num(), budget, spawned, current.living );
}

}
