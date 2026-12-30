#ifndef __GAME_COOP_SCENERY_H__
#define __GAME_COOP_SCENERY_H__

class idEntity;
class idBitMsg;
class idSoundShader;
class idClass;
class idVec3;

// The server owns the reactive scenery of a coop game. Its runtime props have no
// entity definition, so they cannot travel in snapshots. Mirror them, the changed
// map props and a few pose keys to every client, including those who join late.
namespace CoopScenery {
	bool Host();					// coop server, the only place where scenery may change
	bool Coop();
	void Track( idEntity *prop );	// runtime prop, light or emitter
	void Watch( idEntity *prop );	// map prop, call before changing it
	void Pose( idEntity *actor );	// share the ambient gestures of an actor
	bool Sound( idEntity &source, const idSoundShader *shader, int channel, int *length );
	void Decal( const idVec3 &at, const idVec3 &dir, float depth, float size, const char *material, float angle );
	void Frame();
	void Welcome( int client );
	void Read( const idBitMsg &msg );
	void Draw();
	void Clear();

	// Gore. The server decides which tissue is hit, the clients draw it.
	bool Gore();					// single player or coop
	bool GoreRules();				// may change the wounds of a body
	bool GorePaint();				// has a view to draw blood in
	bool LocalEvent( const idClass &object, const char *name );	// cosmetic event that a client runs itself
	void Wounds( idEntity *actor );	// share the open wounds of an actor
	// Each returns true when the call has been handed over to the clients.
	bool Drops( const char *particle, const idVec3 &point, const idVec3 &out, int seed );
	bool Cue( const idVec3 &where, int kind );
	bool Spray( idEntity *source, const idVec3 &origin, const idVec3 &direction, int kind );
	bool Burst( idEntity &source, const idVec3 &center, const char *damageName );	// no name: walls only
	bool Pool( const idVec3 &center, const idVec3 &gravity, float radius, int seed, float fall, bool charred );
	bool Drop( const idVec3 &origin, const idVec3 &velocity, const idVec3 &gravity, int seed );
	bool Mist( const idVec3 &at, const idVec3 &dir, int energy );
	bool Crawl( const idVec3 &from, const idVec3 &gravity, const idVec3 &travel, bool palm, bool right );
	bool Remains( const idEntity &source, bool torso );
	void Scorch( const idEntity &skin, const idVec3 &point, const idVec3 &normal, const idVec3 &dir, int type, float size, int joint, bool stamp, bool heat );
	bool Fragments( const idVec3 &point, const idVec3 &dir, const idVec3 &inherited, float volume, int limit, int region,
	                bool crumbs, int seed, int heat, bool transient, const char *rig, int missing, bool mandible, bool organs );
}

#endif
