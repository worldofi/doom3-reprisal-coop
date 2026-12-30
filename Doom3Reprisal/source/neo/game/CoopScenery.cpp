#include "sys/platform.h"
#include "renderer/RenderWorld.h"
#include "renderer/ModelManager.h"
#include "framework/DeclSkin.h"
#include "sound/sound.h"
#include "framework/async/NetworkSystem.h"
#include "WorldSpawn.h"
#include "Game_local.h"
#include "Player.h"
#include "Light.h"
#include "Misc.h"
#include "Moveable.h"
#include "ai/AI.h"
#include "CorpseGore.h"
#include "CoopScenery.h"

namespace corpseGore {
	void ReplayFragments( const idVec3 &point, const idVec3 &dir, const idVec3 &inherited, float volume, int limit, int region,
	                      bool crumbs, int seed, int heat, bool transient, const char *rig, int missing, bool mandible, bool organs );
	void ShowWounds( idAI &actor );
	void ReplayScorch( idEntity &skin, const idVec3 &point, const idVec3 &normal, const idVec3 &dir, int type, float size, int joint, bool stamp, bool heat );
}

namespace CoopScenery {

enum { SPAWN, STATE, REMOVE, MAPSTATE, SOUND, DECAL, KEYS, GORE };
enum { DROPS, CUE, SPRAY, BURST, POOL, DROP, MIST, FRAGMENTS, CRAWL, REMAINS, SCORCH };
enum { CHANGED_POSE = 1, CHANGED_LOOK = 2, CHANGED_LIGHT = 4 };
static const char *trackKey = "coop_scenery";
static const char *watchKey = "coop_scenery_map";

static const char *playerKeys[] = {
	"rp_refresh", "rp_can_wait", "rp_drink_time", "rp_coffee_left", "rp_java_until", "rp_gift", "rp_offer",
	"rp_sit_id", "rp_sit_start", "rp_sit_at", "rp_sit_lift", "rp_sit_from", "rp_sit_base", "rp_sit_target", "rp_sit_entry", "rp_sit_yaw",
	"rp_lean_yaw", "rp_play", "rp_feed", "rp_started", "rp_feed_hint", "rp_slide_until", "rp_notice", "rp_notice_end", "rp_use_hint",
	"rp_damp", "reprisal_hand_stains", "reprisal_hand_stains_wet", "reprisal_visor_stains",
	"reprisal_suit_wear", "reprisal_helmet_owned", "reprisal_helmet_collected", "reprisal_helmet_start", "reprisal_helmet_equip_phase", "coop_suit",
	"reprisal_gauss_shots", "coop_epd_ms", "coop_rocket_target"
};
static const char *actorKeys[] = {
	"rp_react", "rp_react_time", "rp_react_lock", "rp_react_yaw", "rp_sitting_npc", "rp_armed_npc", "rp_reply_end",
	"rp_pane_start", "rp_pane_peer", "rp_pane_desk", "rp_pane_yaw", "rp_pane_pitch", "rp_pane_again", "rp_nod_start"
};

struct state_t {
	idVec3 origin = vec3_origin;
	idMat3 axis = mat3_identity;
	bool hidden = false;
	float alpha = 1.0f;
	idStr skin, model;
	idVec4 color = vec4_zero;
};
struct host_t {
	int id = 0;
	bool map = false;
	bool sent = false;
	bool loose = false;		// its pose already travels in snapshots
	int number = -1;
	idStr name;
	idEntityPtr<idEntity> ent;
	state_t last;
};
struct keyed_t {
	bool wounded = false;
	idEntityPtr<idEntity> ent;
	idDict last;
};
struct sound_t {
	idEntityPtr<idEntity> ent;
	idStr shader;
	int channel;
};
struct ghost_t {
	int id = 0;
	bool light = false;
	renderEntity_t model;
	renderLight_t lamp;
	qhandle_t handle = -1;
	idSoundEmitter *speaker = NULL;
	idVec3 from, to;
	idQuat turn, goal;
	int start = 0;
	bool moving = false;
	bool hidden = false;
	~ghost_t() {
		if ( handle >= 0 && gameRenderWorld ) {
			if ( light ) gameRenderWorld->FreeLightDef( handle );
			else gameRenderWorld->FreeEntityDef( handle );
		}
		if ( speaker ) speaker->Free( false );
	}
};

static idList<host_t *> hosts;
static idList<keyed_t *> actors;
static idList<sound_t> sounds;
static idList<ghost_t *> ghosts;
static idDict playerSent[MAX_CLIENTS];
static int nextId = 1;
static bool scanned = false;
static const soundShaderParms_t plainSound = {};
static void FlushGore();

bool Coop() { return gameLocal.isMultiplayer && gameLocal.gameType == GAME_COOP; }
bool Host() { return Coop() && gameLocal.isServer; }

static host_t *Find( const idEntity *e ) {
	for ( int i = 0; i < hosts.Num(); ++i ) if ( hosts[i]->ent.GetEntity() == e ) return hosts[i];
	return NULL;
}

static state_t Sample( idEntity &e ) {
	state_t s;
	const renderEntity_t &r = *e.GetRenderEntity();
	s.origin = e.GetPhysics()->GetOrigin();
	s.axis = e.GetPhysics()->GetAxis();
	s.hidden = e.IsHidden();
	s.alpha = r.shaderParms[SHADERPARM_ALPHA];
	if ( r.customSkin ) s.skin = r.customSkin->GetName();
	if ( e.IsType( idLight::Type ) ) {
		const renderLight_t &l = static_cast<idLight &>( e ).GetRenderLight();
		for ( int i = 0; i < 4; ++i ) s.color[i] = l.shaderParms[i];
		s.origin = l.origin;
	} else if ( r.hModel ) s.model = r.hModel->Name();
	return s;
}

static void Send( int client, idBitMsg &msg ) { networkSystem->ServerSendReliableMessage( client, msg ); }

struct Message : idBitMsg {
	byte data[MAX_GAME_MESSAGE_SIZE];
	explicit Message( int op ) {
		Init( data, sizeof( data ) );
		BeginWriting();
		WriteByte( GAME_RELIABLE_MESSAGE_COOP_SCENERY );
		WriteByte( op );
	}
};

static void WriteVec( idBitMsg &msg, const idVec3 &v ) { for ( int i = 0; i < 3; ++i ) msg.WriteFloat( v[i] ); }
static idVec3 ReadVec( const idBitMsg &msg ) { idVec3 v; for ( int i = 0; i < 3; ++i ) v[i] = msg.ReadFloat(); return v; }

static void WriteState( idBitMsg &msg, const state_t &s, int parts ) {
	msg.WriteByte( parts );
	if ( parts & CHANGED_POSE ) {
		const idCQuat q = s.axis.ToCQuat();
		WriteVec( msg, s.origin );
		msg.WriteFloat( q.x ); msg.WriteFloat( q.y ); msg.WriteFloat( q.z );
	}
	if ( parts & CHANGED_LOOK ) {
		msg.WriteBits( s.hidden, 1 );
		msg.WriteFloat( s.alpha );
		msg.WriteString( s.skin );
		msg.WriteString( s.model );
	}
	if ( parts & CHANGED_LIGHT ) for ( int i = 0; i < 4; ++i ) msg.WriteFloat( s.color[i] );
}

static int ReadState( const idBitMsg &msg, state_t &s ) {
	const int parts = msg.ReadByte();
	char text[MAX_STRING_CHARS];
	if ( parts & CHANGED_POSE ) {
		s.origin = ReadVec( msg );
		idCQuat q;
		q.x = msg.ReadFloat(); q.y = msg.ReadFloat(); q.z = msg.ReadFloat();
		s.axis = q.ToMat3();
	}
	if ( parts & CHANGED_LOOK ) {
		s.hidden = msg.ReadBits( 1 ) != 0;
		s.alpha = msg.ReadFloat();
		msg.ReadString( text, sizeof( text ) ); s.skin = text;
		msg.ReadString( text, sizeof( text ) ); s.model = text;
	}
	if ( parts & CHANGED_LIGHT ) for ( int i = 0; i < 4; ++i ) s.color[i] = msg.ReadFloat();
	return parts;
}

static int Difference( const state_t &a, const state_t &b ) {
	int parts = 0;
	if ( !a.origin.Compare( b.origin, 0.01f ) || !a.axis.Compare( b.axis, 0.0005f ) ) parts |= CHANGED_POSE;
	if ( a.hidden != b.hidden || idMath::Fabs( a.alpha - b.alpha ) > 0.001f || a.skin != b.skin || a.model != b.model ) parts |= CHANGED_LOOK;
	if ( !a.color.Compare( b.color, 0.001f ) ) parts |= CHANGED_LIGHT;
	return parts;
}

static void SendSpawn( int client, host_t &h, idEntity &e ) {
	Message msg( SPAWN );
	const bool light = e.IsType( idLight::Type );
	msg.WriteInt( h.id );
	msg.WriteBits( light, 1 );
	idDict look;
	for ( int i = 0; i < e.spawnArgs.GetNumKeyVals(); ++i ) {
		const idKeyValue *kv = e.spawnArgs.GetKeyVal( i );
		if ( idStr::Icmpn( kv->GetKey(), "rp_", 3 ) && idStr::Icmpn( kv->GetKey(), "coop_", 5 ) && kv->GetKey().Icmp( "name" ) )
			look.Set( kv->GetKey(), kv->GetValue() );
	}
	msg.WriteDeltaDict( look, NULL );
	msg.WriteFloat( e.GetRenderEntity()->shaderParms[SHADERPARM_TIMEOFFSET] );
	WriteState( msg, h.last, CHANGED_POSE | CHANGED_LOOK | ( light ? CHANGED_LIGHT : 0 ) );
	Send( client, msg );
}

static void SendMap( int client, host_t &h, int parts ) {
	Message msg( MAPSTATE );
	msg.WriteShort( h.number );
	if ( h.number < 0 ) msg.WriteString( h.name );
	WriteState( msg, h.last, parts & ( CHANGED_POSE | CHANGED_LOOK ) );
	Send( client, msg );
}

static host_t *Add( idEntity *e, bool map ) {
	host_t *h = Find( e );
	if ( h ) return h;
	h = new host_t;
	h->id = nextId++;
	h->map = map;
	h->ent = e;
	h->name = e->GetName();
	h->loose = e->IsType( idMoveable::Type );
	if ( e->entityCoopNumber >= 0 && e->entityCoopNumber < MAX_GENTITIES && gameLocal.coopentities[e->entityCoopNumber] == e ) h->number = e->entityCoopNumber;
	h->last = Sample( *e );
	hosts.Append( h );
	return h;
}

void Track( idEntity *prop ) {
	if ( !prop || !Host() ) return;
	prop->spawnArgs.SetBool( trackKey, true );
	Add( prop, false );
}

void Watch( idEntity *prop ) {
	// Actors and lights already replicate themselves.
	if ( !prop || !Host() || prop == gameLocal.world || prop->IsType( idActor::Type ) ||
	     prop->IsType( idLight::Type ) || Find( prop ) ) return;
	prop->spawnArgs.SetBool( watchKey, true );
	Add( prop, true );
}

void Pose( idEntity *actor ) {
	if ( !actor || !Host() ) return;
	for ( int i = 0; i < actors.Num(); ++i ) if ( actors[i]->ent.GetEntity() == actor ) return;
	keyed_t *k = new keyed_t;
	k->ent = actor;
	actors.Append( k );
}

bool Sound( idEntity &source, const idSoundShader *shader, int channel, int *length ) {
	if ( !shader ) return false;
	if ( !Host() ) return source.StartSoundShader( shader, channel, 0, false, length );
	const host_t *h = Find( &source );
	if ( h && !h->map ) {
		sound_t s;
		s.ent = &source;
		s.shader = shader->GetName();
		s.channel = channel;
		sounds.Append( s );
		return source.StartSoundShader( shader, channel, 0, false, length );
	}
	return source.StartSoundShader( shader, channel, 0, true, length );
}

void Decal( const idVec3 &at, const idVec3 &dir, float depth, float size, const char *material, float angle ) {
	if ( !Host() ) {
		gameLocal.ProjectDecal( at, dir, depth, true, size, material, angle );
		return;
	}
	Message msg( DECAL );
	WriteVec( msg, at );
	WriteVec( msg, dir );
	msg.WriteFloat( depth );
	msg.WriteFloat( size );
	msg.WriteFloat( angle );
	msg.WriteString( material );
	Send( -1, msg );
}

// Reference an entity which is part of the coop snapshot numbering.
static const char *woundKeys[] = { "reprisal_chest_", "reprisal_belly_", "reprisal_skull", "reprisal_burn_", "reprisal_sealed_stumps", "reprisal_axe_plane" };

static void CollectWounds( const idDict &from, const char *tag, idDict &out ) {
	for ( const char *prefix : woundKeys ) {
		const idKeyValue *kv = NULL;
		while ( ( kv = from.MatchPrefix( prefix, kv ) ) != NULL ) {
			if ( kv->GetKey().Icmp( "reprisal_chest_pool_done" ) ) out.Set( va( "%s%s", tag, kv->GetKey().c_str() ), kv->GetValue() );
		}
	}
}

static void SendKeys( int client, idEntity &e, const idDict &now, const idDict &before ) {
	idList<const char *> names;
	for ( int i = 0; i < now.GetNumKeyVals(); ++i ) {
		const idKeyValue *kv = now.GetKeyVal( i ), *old = before.FindKey( kv->GetKey() );
		if ( !old || old->GetValue() != kv->GetValue() ) names.Append( kv->GetKey() );
	}
	for ( int i = 0; i < before.GetNumKeyVals(); ++i )
		if ( !now.FindKey( before.GetKeyVal( i )->GetKey() ) ) names.Append( before.GetKeyVal( i )->GetKey() );
	if ( !names.Num() ) return;
	if ( names.Num() > 255 ) names.SetNum( 255 );
	Message msg( KEYS );
	msg.WriteShort( e.entityCoopNumber );
	msg.WriteBits( e.IsType( idPlayer::Type ), 1 );
	msg.WriteByte( names.Num() );
	for ( int i = 0; i < names.Num(); ++i ) {
		const idKeyValue *kv = now.FindKey( names[i] );
		msg.WriteString( names[i] );
		msg.WriteBits( kv != NULL, 1 );
		if ( kv ) msg.WriteString( kv->GetValue() );
	}
	Send( client, msg );
}

static idDict Collect( idEntity &e ) {
	idDict out;
	const bool player = e.IsType( idPlayer::Type );
	const char **keys = player ? playerKeys : actorKeys;
	const int count = player ? sizeof( playerKeys ) / sizeof( *playerKeys ) : sizeof( actorKeys ) / sizeof( *actorKeys );
	for ( int i = 0; i < count; ++i ) {
		const idKeyValue *kv = e.spawnArgs.FindKey( keys[i] );
		if ( kv ) out.Set( keys[i], kv->GetValue() );
	}
	if ( player ) static_cast<idPlayer &>( e ).PackFixture( out );
	else if ( e.IsType( idAI::Type ) ) {
		CollectWounds( e.spawnArgs, "", out );
		if ( idEntity *head = static_cast<idAI &>( e ).CorpseHead() ) CollectWounds( head->spawnArgs, "head:", out );
	}
	return out;
}

static void Scan() {
	scanned = true;
	for ( idEntity *e = gameLocal.spawnedEntities.Next(); e; e = e->spawnNode.Next() ) {
		if ( e->IsType( idAI::Type ) ) for ( const char *prefix : woundKeys ) if ( e->spawnArgs.MatchPrefix( prefix ) ) { Wounds( e ); break; }
		if ( e->spawnArgs.GetBool( trackKey ) ) Add( e, false );
		else if ( e->spawnArgs.GetBool( watchKey ) ) {
			host_t &h = *Add( e, true );
			SendMap( -1, h, h.loose ? CHANGED_LOOK : CHANGED_POSE | CHANGED_LOOK );
		}
	}
}

void Frame() {
	if ( !Host() || !gameLocal.world ) return;
	if ( !scanned ) Scan();
	FlushGore();
	const bool sample = ( gameLocal.framenum & 1 ) == 0;
	for ( int i = 0; i < hosts.Num(); ++i ) {
		host_t &h = *hosts[i];
		idEntity *e = h.ent.GetEntity();
		if ( !e ) {
			if ( h.map && !h.last.hidden ) {
				h.last.hidden = true;
				SendMap( -1, h, CHANGED_LOOK );
			}
			if ( !h.map && h.sent ) {
				Message msg( REMOVE );
				msg.WriteInt( h.id );
				Send( -1, msg );
			}
			delete hosts[i];
			hosts.RemoveIndex( i-- );
			continue;
		}
		if ( h.map || h.sent ) {
			if ( !sample ) continue;
			const state_t now = Sample( *e );
			const int parts = Difference( now, h.last ) & ( h.loose ? ~CHANGED_POSE : ~0 );
			if ( !parts ) continue;
			h.last = now;
			if ( h.map ) { SendMap( -1, h, parts ); continue; }
			Message msg( STATE );
			msg.WriteInt( h.id );
			WriteState( msg, h.last, parts );
			Send( -1, msg );
		} else {
			h.last = Sample( *e );
			SendSpawn( -1, h, *e );
			h.sent = true;
		}
	}
	for ( int i = 0; i < sounds.Num(); ++i ) {
		const host_t *h = Find( sounds[i].ent.GetEntity() );
		if ( !h || !sounds[i].ent.GetEntity() ) continue;
		Message msg( SOUND );
		msg.WriteInt( h->id );
		msg.WriteByte( sounds[i].channel );
		msg.WriteString( sounds[i].shader );
		Send( -1, msg );
	}
	sounds.Clear();
	for ( int i = 0; i < MAX_CLIENTS; ++i ) {
		idEntity *p = gameLocal.entities[i];
		if ( !p || !p->IsType( idPlayer::Type ) ) { playerSent[i].Clear(); continue; }
		const idDict now = Collect( *p );
		SendKeys( -1, *p, now, playerSent[i] );
		playerSent[i] = now;
	}
	for ( int i = 0; i < actors.Num(); ++i ) {
		idEntity *e = actors[i]->ent.GetEntity();
		if ( !e || ( e->health <= 0 && !actors[i]->wounded ) ) {
			delete actors[i];
			actors.RemoveIndex( i-- );
			continue;
		}
		const idDict now = Collect( *e );
		SendKeys( -1, *e, now, actors[i]->last );
		actors[i]->last = now;
	}
}

void Welcome( int client ) {
	if ( !Host() ) return;
	if ( !scanned ) Scan();
	for ( int i = 0; i < hosts.Num(); ++i ) {
		host_t &h = *hosts[i];
		idEntity *e = h.ent.GetEntity();
		if ( !e ) continue;
		if ( h.map ) SendMap( client, h, h.loose ? CHANGED_LOOK : CHANGED_POSE | CHANGED_LOOK );
		else if ( h.sent ) SendSpawn( client, h, *e );
	}
	const idDict none;
	for ( int i = 0; i < MAX_CLIENTS; ++i )
		if ( i != client && gameLocal.entities[i] && playerSent[i].GetNumKeyVals() ) SendKeys( client, *gameLocal.entities[i], playerSent[i], none );
	playerSent[client].Clear();
	for ( int i = 0; i < actors.Num(); ++i )
		if ( actors[i]->ent.GetEntity() ) SendKeys( client, *actors[i]->ent.GetEntity(), actors[i]->last, none );
}

static ghost_t *Ghost( int id ) {
	for ( int i = 0; i < ghosts.Num(); ++i ) if ( ghosts[i]->id == id ) return ghosts[i];
	return NULL;
}

static void Submit( ghost_t &g ) {
	if ( g.speaker ) g.speaker->UpdateEmitter( g.light ? g.lamp.origin : g.model.origin, 0, &plainSound );
	if ( g.hidden ) {
		if ( g.handle >= 0 ) {
			if ( g.light ) gameRenderWorld->FreeLightDef( g.handle );
			else gameRenderWorld->FreeEntityDef( g.handle );
			g.handle = -1;
		}
	} else if ( g.light ) {
		if ( g.handle < 0 ) g.handle = gameRenderWorld->AddLightDef( &g.lamp );
		else gameRenderWorld->UpdateLightDef( g.handle, &g.lamp );
	} else if ( g.model.hModel ) {
		if ( g.handle < 0 ) g.handle = gameRenderWorld->AddEntityDef( &g.model );
		else gameRenderWorld->UpdateEntityDef( g.handle, &g.model );
	}
}

static void Apply( ghost_t &g, const state_t &s, int parts, bool snap ) {
	if ( parts & CHANGED_POSE ) {
		if ( snap ) {
			g.from = g.to = s.origin;
			g.turn = g.goal = s.axis.ToQuat();
			if ( g.light ) { g.lamp.origin = s.origin; g.lamp.axis = s.axis; }
			else { g.model.origin = s.origin; g.model.axis = s.axis; }
		} else {
			g.from = g.light ? g.lamp.origin : g.model.origin;
			g.turn = ( g.light ? g.lamp.axis : g.model.axis ).ToQuat();
			g.to = s.origin;
			g.goal = s.axis.ToQuat();
			g.start = Sys_Milliseconds();
			g.moving = true;
		}
	}
	if ( parts & CHANGED_LOOK ) {
		g.hidden = s.hidden;
		if ( !g.light ) {
			g.model.customSkin = s.skin.Length() ? declManager->FindSkin( s.skin, false ) : NULL;
			g.model.shaderParms[SHADERPARM_ALPHA] = s.alpha;
			if ( s.model.Length() ) g.model.hModel = renderModelManager->FindModel( s.model );
			if ( g.model.hModel ) g.model.bounds = g.model.hModel->Bounds( &g.model );
		}
	}
	if ( ( parts & CHANGED_LIGHT ) && g.light ) for ( int i = 0; i < 4; ++i ) g.lamp.shaderParms[i] = s.color[i];
	Submit( g );
}

// A frame of heavy fire may ask for more blood than anybody can see. Cap the traffic.
static const int goreFrameBytes = 1400;
static byte goreData[goreFrameBytes + 512];
static idBitMsg gore;
static bool goreOpen = false;

static bool Open( int kind ) {
	if ( !goreOpen ) {
		gore.Init( goreData, sizeof( goreData ) );
		gore.BeginWriting();
		gore.WriteByte( GAME_RELIABLE_MESSAGE_COOP_SCENERY );
		gore.WriteByte( GORE );
		goreOpen = true;
	}
	if ( gore.GetSize() >= goreFrameBytes ) return false;
	gore.WriteByte( kind );
	return true;
}

static void FlushGore() {
	if ( !goreOpen ) return;
	goreOpen = false;
	Send( -1, gore );
}

bool Gore() { return !gameLocal.isMultiplayer || Coop(); }
bool GoreRules() { return !gameLocal.isMultiplayer || Host(); }
bool GorePaint() { return !gameLocal.isMultiplayer || ( Coop() && gameLocal.isClient ); }

bool LocalEvent( const idClass &object, const char *name ) {
	static const char *names[] = { "<reprisalSmolder>", "<reprisalCharredPool>", "<reprisalPhaseSmoke>", "<reprisalStumpJets>", "<reprisalPiecePool>", "<reprisalChestPool>", "<remakeSeverSpray>" };
	if ( !Coop() ) return false;
	// Loose flesh lives entirely on the client.
	if ( object.IsType( idEntity::Type ) ) {
		const idDict &args = static_cast<const idEntity &>( object ).spawnArgs;
		if ( args.GetBool( "clientside" ) && ( args.GetBool( "reprisal_flesh_fragment" ) || args.GetBool( "coop_live_piece" ) ) ) return true;
	}
	for ( const char *n : names ) if ( !idStr::Cmp( n, name ) ) return true;
	return false;
}

void Wounds( idEntity *actor ) {
	if ( !actor || !Host() || !actor->IsType( idAI::Type ) ) return;
	Pose( actor );
	for ( int i = 0; i < actors.Num(); ++i ) if ( actors[i]->ent.GetEntity() == actor ) actors[i]->wounded = true;
}

bool Drops( const char *particle, const idVec3 &point, const idVec3 &out, int seed ) {
	if ( !Host() ) return false;
	if ( Open( DROPS ) ) { gore.WriteString( particle ); WriteVec( gore, point ); WriteVec( gore, out ); gore.WriteInt( seed ); }
	return true;
}
bool Cue( const idVec3 &where, int kind ) {
	if ( !Host() ) return false;
	if ( Open( CUE ) ) { WriteVec( gore, where ); gore.WriteByte( kind ); }
	return true;
}
bool Spray( idEntity *source, const idVec3 &origin, const idVec3 &direction, int kind ) {
	if ( !Host() ) return false;
	if ( source && source->IsType( idAFAttachment::Type ) && static_cast<idAFAttachment *>( source )->GetBody() ) source = static_cast<idAFAttachment *>( source )->GetBody();
	if ( source && Open( SPRAY ) ) { gore.WriteShort( source->entityCoopNumber ); WriteVec( gore, origin ); WriteVec( gore, direction ); gore.WriteByte( kind ); }
	return true;
}
bool Burst( idEntity &source, const idVec3 &center, const char *damageName ) {
	if ( !Host() ) return false;
	if ( Open( BURST ) ) { gore.WriteShort( source.entityCoopNumber ); WriteVec( gore, center ); gore.WriteString( damageName ? damageName : "" ); }
	return true;
}
bool Pool( const idVec3 &center, const idVec3 &gravity, float radius, int seed, float fall, bool charred ) {
	if ( !Host() ) return false;
	if ( Open( POOL ) ) { WriteVec( gore, center ); WriteVec( gore, gravity ); gore.WriteFloat( radius ); gore.WriteInt( seed ); gore.WriteFloat( fall ); gore.WriteBits( charred, 1 ); }
	return true;
}
bool Drop( const idVec3 &origin, const idVec3 &velocity, const idVec3 &gravity, int seed ) {
	if ( !Host() ) return false;
	if ( Open( DROP ) ) { WriteVec( gore, origin ); WriteVec( gore, velocity ); WriteVec( gore, gravity ); gore.WriteInt( seed ); }
	return true;
}
bool Mist( const idVec3 &at, const idVec3 &dir, int energy ) {
	if ( !Host() ) return false;
	if ( Open( MIST ) ) { WriteVec( gore, at ); WriteVec( gore, dir ); gore.WriteInt( energy ); }
	return true;
}
bool Fragments( const idVec3 &point, const idVec3 &dir, const idVec3 &inherited, float volume, int limit, int region,
                bool crumbs, int seed, int heat, bool transient, const char *rig, int missing, bool mandible, bool organs ) {
	if ( !Host() ) return false;
	if ( Open( FRAGMENTS ) ) {
		WriteVec( gore, point ); WriteVec( gore, dir ); WriteVec( gore, inherited );
		gore.WriteFloat( volume );
		gore.WriteByte( limit ); gore.WriteByte( region ); gore.WriteByte( heat );
		gore.WriteBits( crumbs, 1 ); gore.WriteBits( transient, 1 ); gore.WriteBits( mandible, 1 ); gore.WriteBits( organs, 1 );
		gore.WriteInt( seed ); gore.WriteInt( missing );
		gore.WriteString( rig ? rig : "" );
	}
	return true;
}

bool Crawl( const idVec3 &from, const idVec3 &gravity, const idVec3 &travel, bool palm, bool right ) {
	if ( !Host() ) return false;
	if ( Open( CRAWL ) ) { WriteVec( gore, from ); WriteVec( gore, gravity ); WriteVec( gore, travel ); gore.WriteBits( palm, 1 ); gore.WriteBits( right, 1 ); }
	return true;
}
bool Remains( const idEntity &source, bool torso ) {
	if ( !Host() ) return false;
	if ( source.entityCoopNumber >= 0 && source.entityCoopNumber < MAX_GENTITIES && gameLocal.coopentities[source.entityCoopNumber] == &source && Open( REMAINS ) ) {
		gore.WriteShort( source.entityCoopNumber );
		gore.WriteBits( torso, 1 );
	}
	return true;
}
// The mark travels in the space of the struck joint, so it lands on the pose the client shows.
void Scorch( const idEntity &skin, const idVec3 &point, const idVec3 &normal, const idVec3 &dir, int type, float size, int joint, bool stamp, bool heat ) {
	if ( !Host() ) return;
	const idEntity *body = &skin;
	const bool head = skin.IsType( idAFAttachment::Type );
	if ( head ) body = static_cast<const idAFAttachment &>( skin ).GetBody();
	if ( !body || body->entityCoopNumber < 0 || body->entityCoopNumber >= MAX_GENTITIES || gameLocal.coopentities[body->entityCoopNumber] != body ) return;
	idVec3 origin = skin.GetPhysics()->GetOrigin();
	idMat3 axis = skin.GetPhysics()->GetAxis();
	if ( joint >= 0 && skin.IsType( idAnimatedEntity::Type ) &&
	     !const_cast<idAnimatedEntity &>( static_cast<const idAnimatedEntity &>( skin ) ).GetJointWorldTransform( static_cast<jointHandle_t>( joint ), gameLocal.time, origin, axis ) ) joint = -1;
	const idMat3 inverse = axis.Transpose();
	if ( !Open( SCORCH ) ) return;
	gore.WriteShort( body->entityCoopNumber );
	gore.WriteBits( head, 1 );
	gore.WriteShort( joint );
	WriteVec( gore, ( point - origin ) * inverse );
	WriteVec( gore, normal * inverse );
	WriteVec( gore, dir * inverse );
	gore.WriteByte( type );
	gore.WriteFloat( size );
	gore.WriteBits( stamp, 1 );
	gore.WriteBits( heat, 1 );
}

static bool ReadGore( const idBitMsg &msg ) {
	char text[MAX_STRING_CHARS];
	idWorldspawn *world = gameLocal.world;
	idEntity *source = NULL;
	const int kind = msg.ReadByte();
	if ( kind == SPRAY || kind == BURST || kind == REMAINS || kind == SCORCH ) {
		const int number = msg.ReadShort();
		source = number >= 0 && number < MAX_GENTITIES ? gameLocal.coopentities[number] : NULL;
	}
	switch ( kind ) {
		case DROPS: {
			msg.ReadString( text, sizeof( text ) );
			const idVec3 point = ReadVec( msg ), out = ReadVec( msg );
			corpseGore::EmitDrops( text, point, out, msg.ReadInt() );
			return true;
		}
		case CUE: {
			const idVec3 where = ReadVec( msg );
			const int cue = msg.ReadByte();
			if ( world ) world->QueueGoreCue( where, static_cast<idWorldspawn::goreCue_t>( cue ) );
			return true;
		}
		case SPRAY: {
			const idVec3 origin = ReadVec( msg ), dir = ReadVec( msg );
			const int spray = msg.ReadByte();
			if ( world && source ) world->SprayBlood( source, origin, dir, static_cast<idWorldspawn::bloodSpray_t>( spray ) );
			return true;
		}
		case BURST: {
			const idVec3 center = ReadVec( msg );
			msg.ReadString( text, sizeof( text ) );
			if ( !world || !source ) return true;
			if ( *text ) world->BlastBlood( *source, center, text );
			else world->BurstWallBlood( *source, center );
			return true;
		}
		case POOL: {
			const idVec3 center = ReadVec( msg ), gravity = ReadVec( msg );
			const float radius = msg.ReadFloat();
			const int seed = msg.ReadInt();
			const float fall = msg.ReadFloat();
			const bool charred = msg.ReadBits( 1 ) != 0;
			if ( world ) world->PoolBlood( center, gravity, radius, seed, fall, charred );
			return true;
		}
		case DROP: {
			const idVec3 origin = ReadVec( msg ), velocity = ReadVec( msg ), gravity = ReadVec( msg );
			const int seed = msg.ReadInt();
			if ( world ) world->DropBlood( origin, velocity, gravity, seed );
			return true;
		}
		case MIST: {
			const idVec3 at = ReadVec( msg ), dir = ReadVec( msg );
			const int energy = msg.ReadInt();
			if ( world ) world->Mist( at, dir, energy );
			return true;
		}
		case CRAWL: {
			const idVec3 from = ReadVec( msg ), gravity = ReadVec( msg ), travel = ReadVec( msg );
			const bool palm = msg.ReadBits( 1 ) != 0, right = msg.ReadBits( 1 ) != 0;
			if ( world ) world->CrawlMark( from, gravity, travel, palm, right );
			return true;
		}
		case REMAINS: {
			const bool torso = msg.ReadBits( 1 ) != 0;
			if ( world && source ) world->StartCharredRemains( *source, torso );
			return true;
		}
		case SCORCH: {
			const bool head = msg.ReadBits( 1 ) != 0;
			int joint = msg.ReadShort();
			const idVec3 point = ReadVec( msg ), normal = ReadVec( msg ), dir = ReadVec( msg );
			const int type = msg.ReadByte();
			const float size = msg.ReadFloat();
			const bool stamp = msg.ReadBits( 1 ) != 0, heat = msg.ReadBits( 1 ) != 0;
			if ( head ) source = source && source->IsType( idAFEntity_Base::Type ) ? static_cast<idAFEntity_Base *>( source )->CorpseHead() : NULL;
			if ( !source || source->IsHidden() || source->GetModelDefHandle() < 0 || type >= WOUND_TYPE_COUNT ) return true;
			idVec3 origin = source->GetPhysics()->GetOrigin();
			idMat3 axis = source->GetPhysics()->GetAxis();
			if ( joint >= 0 ) {
				idAnimator *rig = source->GetAnimator();
				if ( !source->IsType( idAnimatedEntity::Type ) || !rig || joint >= rig->NumJoints() ||
				     !static_cast<idAnimatedEntity *>( source )->GetJointWorldTransform( static_cast<jointHandle_t>( joint ), gameLocal.time, origin, axis ) ) return true;
			}
			corpseGore::ReplayScorch( *source, origin + point * axis, normal * axis, dir * axis, type, size, joint, stamp, heat );
			return true;
		}
		case FRAGMENTS: {
			const idVec3 point = ReadVec( msg ), dir = ReadVec( msg ), inherited = ReadVec( msg );
			const float volume = msg.ReadFloat();
			const int limit = msg.ReadByte(), region = msg.ReadByte(), heat = msg.ReadByte();
			const bool crumbs = msg.ReadBits( 1 ) != 0, transient = msg.ReadBits( 1 ) != 0, mandible = msg.ReadBits( 1 ) != 0, organs = msg.ReadBits( 1 ) != 0;
			const int seed = msg.ReadInt(), missing = msg.ReadInt();
			msg.ReadString( text, sizeof( text ) );
			corpseGore::ReplayFragments( point, dir, inherited, volume, limit, region, crumbs, seed, heat, transient, *text ? text : NULL, missing, mandible, organs );
			return true;
		}
	}
	return false;
}

void Read( const idBitMsg &msg ) {
	char text[MAX_STRING_CHARS];
	switch ( msg.ReadByte() ) {
		case SPAWN: {
			const int id = msg.ReadInt();
			const bool light = msg.ReadBits( 1 ) != 0;
			idDict look;
			msg.ReadDeltaDict( look, NULL );
			const float offset = msg.ReadFloat();
			state_t s;
			const int parts = ReadState( msg, s );
			if ( Ghost( id ) ) return;
			ghost_t *g = new ghost_t;
			g->id = id;
			g->light = light;
			memset( &g->model, 0, sizeof( g->model ) );
			memset( &g->lamp, 0, sizeof( g->lamp ) );
			if ( light ) gameEdit->ParseSpawnArgsToRenderLight( &look, &g->lamp );
			else {
				gameEdit->ParseSpawnArgsToRenderEntity( &look, &g->model );
				g->model.shaderParms[SHADERPARM_TIMEOFFSET] = offset;
			}
			ghosts.Append( g );
			Apply( *g, s, parts, true );
			break;
		}
		case STATE: {
			ghost_t *g = Ghost( msg.ReadInt() );
			state_t s;
			const int parts = ReadState( msg, s );
			if ( g ) Apply( *g, s, parts, false );
			break;
		}
		case REMOVE: {
			const int id = msg.ReadInt();
			for ( int i = 0; i < ghosts.Num(); ++i ) {
				if ( ghosts[i]->id != id ) continue;
				delete ghosts[i];
				ghosts.RemoveIndex( i );
				break;
			}
			break;
		}
		case MAPSTATE: {
			const int number = msg.ReadShort();
			if ( number < 0 ) msg.ReadString( text, sizeof( text ) );
			idEntity *e = number < 0 ? gameLocal.FindEntity( text ) : number < MAX_GENTITIES ? gameLocal.coopentities[number] : NULL;
			state_t s;
			const int parts = ReadState( msg, s );
			if ( !e ) break;
			if ( parts & CHANGED_POSE ) { e->SetOrigin( s.origin ); e->SetAxis( s.axis ); }
			if ( parts & CHANGED_LOOK ) {
				if ( s.hidden != e->IsHidden() ) { if ( s.hidden ) e->Hide(); else e->Show(); }
				e->SetSkin( s.skin.Length() ? declManager->FindSkin( s.skin, false ) : NULL );
			}
			e->UpdateVisuals();
			e->Present();
			break;
		}
		case SOUND: {
			ghost_t *g = Ghost( msg.ReadInt() );
			const int channel = msg.ReadByte();
			msg.ReadString( text, sizeof( text ) );
			const idSoundShader *shader = declManager->FindSound( text, false );
			if ( !g || !shader || !gameSoundWorld ) break;
			if ( !g->speaker ) g->speaker = gameSoundWorld->AllocSoundEmitter();
			g->speaker->UpdateEmitter( g->light ? g->lamp.origin : g->model.origin, 0, &plainSound );
			g->speaker->StartSound( shader, channel, gameLocal.random.RandomFloat() );
			break;
		}
		case DECAL: {
			const idVec3 at = ReadVec( msg ), dir = ReadVec( msg );
			const float depth = msg.ReadFloat(), size = msg.ReadFloat(), angle = msg.ReadFloat();
			msg.ReadString( text, sizeof( text ) );
			gameLocal.ProjectDecal( at, dir, depth, true, size, text, angle );
			break;
		}
		case KEYS: {
			const int number = msg.ReadShort();
			const bool player = msg.ReadBits( 1 ) != 0;
			const int count = msg.ReadByte();
			bool wounds = false;
			idEntity *e = number >= 0 && number < MAX_GENTITIES ? ( player ? gameLocal.entities[number] : gameLocal.coopentities[number] ) : NULL;
			if ( e && player != e->IsType( idPlayer::Type ) ) e = NULL;
			for ( int i = 0; i < count; ++i ) {
				msg.ReadString( text, sizeof( text ) );
				const idStr key = text;
				const bool present = msg.ReadBits( 1 ) != 0;
				if ( present ) msg.ReadString( text, sizeof( text ) );
				if ( !e ) continue;
				idDict *args = &e->spawnArgs;
				idStr name = key;
				if ( !key.Icmpn( "head:", 5 ) ) {
					idEntity *head = e->IsType( idAI::Type ) ? static_cast<idAI *>( e )->CorpseHead() : NULL;
					if ( !head ) continue;
					args = &head->spawnArgs;
					name = key.Mid( 5, key.Length() - 5 );
				}
				if ( present ) args->Set( name, text );
				else args->Delete( name );
				if ( !name.Icmpn( "reprisal_", 9 ) ) wounds = true;
			}
			if ( e && player ) static_cast<idPlayer *>( e )->UnpackFixture();
			else if ( e && wounds && e->IsType( idAI::Type ) ) corpseGore::ShowWounds( *static_cast<idAI *>( e ) );
			break;
		}
		case GORE: {
			while ( msg.GetRemaingData() > 0 ) if ( !ReadGore( msg ) ) break;
		}
	}
}

// Server samples arrive every other tick. Glide between them at the display rate.
void Draw() {
	const int now = Sys_Milliseconds();
	for ( int i = 0; i < ghosts.Num(); ++i ) {
		ghost_t &g = *ghosts[i];
		if ( !g.moving ) continue;
		const float t = idMath::ClampFloat( 0.0f, 1.0f, ( now - g.start ) / 40.0f );
		idVec3 origin;
		idQuat turn;
		origin.Lerp( g.from, g.to, t );
		turn.Slerp( g.turn, g.goal, t );
		if ( g.light ) { g.lamp.origin = origin; g.lamp.axis = turn.ToMat3(); }
		else { g.model.origin = origin; g.model.axis = turn.ToMat3(); }
		g.moving = t < 1.0f;
		Submit( g );
	}
}

void Clear() {
	hosts.DeleteContents( true );
	actors.DeleteContents( true );
	ghosts.DeleteContents( true );
	sounds.Clear();
	goreOpen = false;
	for ( int i = 0; i < MAX_CLIENTS; ++i ) playerSent[i].Clear();
	scanned = false;
}

}
