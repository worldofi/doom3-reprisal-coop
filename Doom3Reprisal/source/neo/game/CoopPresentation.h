#ifndef __GAME_COOP_PRESENTATION_H__
#define __GAME_COOP_PRESENTATION_H__

struct renderView_s;

// One display clock for everything a coop client draws between simulation ticks:
// cinematic cameras, actors with their heads and attachments, movers, ships and lights.
namespace CoopPresentation {
	void Snapshot( int serverTime );
	void Record();
	void Draw();
	bool Camera( renderView_s &view );
	void Clear();
}

#endif
