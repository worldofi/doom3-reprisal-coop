#ifndef GAME_AI_VAGARY_H
#define GAME_AI_VAGARY_H

#include "ai/AI.h"
#include "Projectile.h"

class idAI_Vagary : public idAI {
public:
	CLASS_PROTOTYPE( idAI_Vagary );
	void Spawn();
	static void PlaceArenaDebris();
	static bool PlaceDebris( idDict &args, const idTraceModel &shape, const idVec3 &start, const idVec3 &end, float yaw, idEntity *piece = NULL );
	~idAI_Vagary() override;
	void Hide() override;
	void DormantBegin() override;
	void Killed( idEntity *inflictor, idEntity *attacker, int damage, const idVec3 &dir, int location ) override;

private:
	int nextSiteCheck = 0;
	bool StartDebrisRing( const idPlayer &player );
	bool StartGravityWell( idPlayer &player );
	bool UpdateGravityWell( idPlayer &player );
	bool UpdateDebrisRing();
	void EndDebrisRing( bool release );
	void UpdateAIScript() override;
	void Event_ChooseObjectToThrow( const idVec3 &mins, const idVec3 &maxs, float speed, float minDist, float offset );
	void Event_ThrowObjectAtEnemy( idEntity *ent, float speed );
};

class idVagaryShard : public idProjectile {
public:
	CLASS_PROTOTYPE( idVagaryShard );
	void Think() override;
	bool Collide( const trace_t &collision, const idVec3 &velocity ) override;
	void Save( idSaveGame *save ) const;
	void Restore( idRestoreGame *save );

private:
	bool CanBeParried() const override { return false; }
	idEntityPtr<idAI_Vagary> caster;
	idVec3 restPoint, hoverPoint, aimPoint;
	int castTime = 0;
	int slot = 0;
	bool aimed = false;
	bool dropped = false;
};

#endif
