#ifndef GAME_SPENT_CASINGS_H
#define GAME_SPENT_CASINGS_H

class idDebris;
class idDict;
class idEntity;
class idRenderModel;
class idSaveGame;
class idRestoreGame;
class idVec3;

namespace SpentCasings {
	// The debris keeps its ordinary bounce until it lands. The settled model
	// then belongs to the level and the physics entity can be released.
	enum fleshModel_t {
		HEAD_CHIP, ARM_CHIP, SMALL_CHIP, LEG_CHIP, FLESH_SHRED, FLESH_LOBE,
		FLESH_WEDGE, FLESH_CHIP, FLESH_SLIVER, FLESH_FIBER, FLESH_KNOT, FLESH_FLAKE, FLESH_SPLIT,
		FLESH_BICEP_BUNDLE, FLESH_WRIST_CUFF, FLESH_ULNA_SPLINT, FLESH_FOREARM_TENDON,
		FLESH_CALF_BELLY, FLESH_PATELLA, FLESH_TIBIA_SPIKE, FLESH_HAMSTRING_STRIP,
		FLESH_SKULL_PLATE, FLESH_CHEEK_PAD, FLESH_JAW_ARC, FLESH_TEMPLE_SHARD,
		FLESH_CARTILAGE_NUB, FLESH_FASCIA_RIBBON,
		FLESH_ELBOW_HOOK, FLESH_PALM_FAN, FLESH_RADIUS_FLAKE, FLESH_TRICEPS_TAIL,
		FLESH_HEEL_BLOCK, FLESH_FEMUR_HEAD, FLESH_FIBULA_NEEDLE, FLESH_QUAD_LEAF,
		// Append only: settled debris indices are stored in old saves.
		REM_IMP_RIDGE, REM_IMP_CLUTCHES, REM_IMP_BROW,
		REM_SECURITY_PAULDRONS, REM_SECURITY_BRACE, REM_SECURITY_WEBBING,
		REM_COMMANDO_LASH, REM_COMMANDO_SPURS, REM_COMMANDO_BAND,
		REM_WORK_CUFF, REM_WORK_BADGE, REM_WORK_SEAM,
		REM_LAB_CUFF, REM_LAB_BADGE, REM_LAB_SEAM,
		REM_CHEST_ARC, REM_TORN_LOOP, REM_MUSCLE_ROSETTE,
		REM_CIVIL_COLLAR, REM_JUMPSUIT_POCKET, REM_HEAVY_FOLD,
		FLESH_MODEL_COUNT
	};
	extern const char *const charredMaterial;
	const char *FleshModel( fleshModel_t kind );
	void PrecacheFlesh();
	float FleshVolume( fleshModel_t kind );
	int AvailableFleshSlots();
	void SetFleshFlightArgs( idDict &args );
	void TrackFleshFlight( idDebris &fragment );
	void ForgetFleshFlight( idDebris &fragment );
	bool HasFleshFragments();
	void IgniteFleshFragments( const idVec3 &eye, const idVec3 &forward, float range, float slope );
	idDebris *TraceFleshFragment( const idVec3 &start, const idVec3 &end, idVec3 &hitPoint, idVec3 &hitNormal, int pelletVolley );
	bool KickFleshFragments( const idVec3 &toe, const idVec3 &forward, const idVec3 &up, float reach, float strength, const idEntity *player );
	void WakeFleshFragments( const idVec3 &origin, float radius );
	idRenderModel *CreateScaledModel( const idRenderModel &source, float scale );
	bool FinishFlight( idDebris &debris );
	bool CanEjectCase();
	void TrackCase( idDebris &debris );
	void ForgetCase( idDebris &debris );
	int CaseCount();
	void Present();
	void Clear();
	void Save( idSaveGame *file );
	void Restore( idRestoreGame *file );
}

#endif
