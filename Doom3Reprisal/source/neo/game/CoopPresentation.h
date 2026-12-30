#ifndef __GAME_COOP_PRESENTATION_H__
#define __GAME_COOP_PRESENTATION_H__

struct renderView_s;
class idEntity;
class idJointMat;
class idVec3;
class idMat3;

// One display clock for everything a coop client draws between simulation ticks:
// cinematic cameras, actors with their heads and attachments, movers, ships and lights.
namespace CoopPresentation {
	void Snapshot( int serverTime );
	void Record();
	void Draw();
	bool Camera( renderView_s &view );
	// The pose of an entity as it is on the screen, not as of the last tick.
	const idJointMat *Shown( idEntity &ent, idVec3 &origin, idMat3 &axis );
	void Clear();
}

#endif
