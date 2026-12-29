#ifndef __GAME_MOVER_PRESENTATION_H__
#define __GAME_MOVER_PRESENTATION_H__

class idEntity;

namespace MoverPresentation {
	bool IsMover( const idEntity *entity );
	void Remember( idEntity &part, const idVec3 &oldOrigin, const idMat3 &oldAxis );
	void Draw( float fraction );
	void BeginTick();
	void Clear();
}

#endif
