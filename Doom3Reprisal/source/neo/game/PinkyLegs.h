// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#ifndef GAME_PINKYLEGS_H
#define GAME_PINKYLEGS_H

class idEntity;
class idMaterial;
class idAFEntity_Base;

namespace pinkyLegs {
	bool IsMetal( const idMaterial *surface );
	bool IsLeg( idAFEntity_Base &body, int part );
	void Precache( idAFEntity_Base &body );
	bool Impact( idEntity &target, const trace_t &hit, const idVec3 &direction, const char *damageName, float scale );
	void DamageLeg( idAFEntity_Base &body, int bit, float damage, bool sever, const idVec3 &direction );
	void Footstep( idEntity &actor );
	void Land( idAFEntity_Base &body, const contactInfo_t &contact, const idVec3 &velocity );
	bool IsLooseLeg( const renderEntity_t &pose );
	void BreakLoose( idEntity &piece, const idVec3 &point, const idVec3 &direction );
}

#endif
