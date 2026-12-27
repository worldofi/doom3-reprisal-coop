// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#ifndef __CYBER_STOMP_POSE_H__
#define __CYBER_STOMP_POSE_H__

class idAI;

namespace CyberStompPose {
	bool Supports( idAI &boss );
	void Apply( idAI &boss, int elapsedMS );
	void Draw( float fraction );
	void Clear( idAI &boss, bool easeOut = true );
}

#endif
