// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#ifndef REPRISAL_CYBER_STOMP_FX_H
#define REPRISAL_CYBER_STOMP_FX_H

class idAI;
class idVec3;

namespace CyberStompFx {
	void Windup( idAI &boss, const idVec3 &ground, bool second );
	void Impact( idAI &boss, const idVec3 &ground );
	enum RingStyle { CYBER_FIRE, KNIGHT_PLASMA, GRAVITY_WELL };
	const float knightRange = 256.f;
	const float trapRadius = 108.f;
	void Wave( idAI &boss, const idVec3 &ground, float radius, RingStyle style = CYBER_FIRE );
	void Clear( idAI &boss );
	void Present( float fraction );
}

#endif
