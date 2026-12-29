/*
===========================================================================

Doom 3 GPL Source Code
Copyright (C) 1999-2011 id Software LLC, a ZeniMax Media company.

This file is part of the Doom 3 GPL Source Code ("Doom 3 Source Code").

Doom 3 Source Code is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Doom 3 Source Code is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Doom 3 Source Code.  If not, see <http://www.gnu.org/licenses/>.

In addition, the Doom 3 Source Code is also subject to certain additional terms. You should have received a copy of these additional terms immediately following the terms and conditions of the GNU General Public License which accompanied the Doom 3 Source Code.  If not, please request a copy in writing from id Software at the address below.

If you have questions concerning this license or the applicable additional terms, you may contact in writing id Software LLC, c/o ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.

===========================================================================
*/

#ifndef __GAME_WORLDSPAWN_H__
#define __GAME_WORLDSPAWN_H__

#include "Entity.h"

class idAI;
extern idCVar g_goreExtras;

/*
===============================================================================

  World entity.

===============================================================================
*/

extern idCVar g_corpseLimit;
extern idCVar g_goreQuality;
extern idCVar g_goreBudget;
extern idCVar g_chunkLimit;
extern idCVar g_bloodMarkLimit;
extern idCVar g_gloryCamera;
extern idCVar g_corpseSleep;
extern idCVar g_performanceMode;
void RecordGoreFrame( double ms );
int GorePressure();
bool FullBallistics();

class idWorldspawn : public idEntity {
public:
	CLASS_PROTOTYPE( idWorldspawn );

					~idWorldspawn();

	void			Spawn( void );

	void			Save( idSaveGame *savefile ) const;
	void			Restore( idRestoreGame *savefile );
	enum bloodSpray_t { BULLET_SPRAY, HEAVY_SPRAY, SEVER_SPRAY, CHEST_SPRAY };
	void			SprayBlood( idEntity *source, const idVec3 &origin, const idVec3 &direction, bloodSpray_t kind );
	void			BurstWallBlood( idEntity &source, const idVec3 &center );
	void			BlastBlood( idEntity &source, const idVec3 &center, const char *damageName );
	bool			StainPieceImpact( const contactInfo_t &hit, const idVec3 &velocity, const idVec3 &gravity, int seed );
	void            CrawlMark( const idVec3 &from, const idVec3 &gravity, const idVec3 &travel, bool palm, bool right );
	void            WallImpact( const idVec3 &center, const idVec3 &normal, const idVec3 &down, int seed, idAI *actor, const idVec3 *velocity = NULL );
	void            SlideMark( const idVec3 &p, const idVec3 &out, int surface, int index, float drift=0.f );
	bool            LeaveWallPalm( const idVec3 &palm, const idVec3 &outward, const idVec3 &up, const idVec3 &motion, bool right, int seed );
	bool            PlaceMachineOil( const idVec3 &from, const idVec3 &gravity, const idVec3 &travel, bool skid );
	void			StainTriteDeath( const idEntity &source, const idVec3 &shot );
	void			PoolBlood( const idVec3 &center, const idVec3 &gravity, float radius, int seed, float fall = 0.0f, bool charred = false );
	enum { CHEST_POOL_PART = -2 }; // Positive part IDs identify severed limbs; -1 is the general scorched body.
	bool			PoolBelowWound( idEntity &source, const idVec3 &outlet, int part, float radius, bool charred = false, bool *hasFloor = NULL );
	void			StartCharredRemains( idEntity &source, bool torso );
	void			TransferCharredRemains( idEntity &source, idEntity &anchor, bool floor );
	void            DropBlood( const idVec3 &origin, const idVec3 &velocity, const idVec3 &gravity, int seed );
	bool			AddBulletHole( const contactInfo_t &hit, float size, const char *material );
	bool            HitMirror( const contactInfo_t &hit, bool melee );
	void            HitUtility( const contactInfo_t &hit );
	enum { ROUND_BULLET=1, ROUND_HOSTILE=2, ROUND_TRAIL=4, ROUND_HEAVY=8, ROUND_PASSED=16 };
	int BeginRound( const char *def, idEntity *shooter, bool restoring=false );
	void RoundSegment( int &flags, const idVec3 &from, const idVec3 &to, bool direct=false );
	void RoundImpact( int flags, const contactInfo_t &hit, const idVec3 &dir, bool glass=false );
	void BlastShock( const idVec3 &origin );
	bool RifleFlash( const idVec3 &muzzle, const char *def );
	void BarrelHeat( idEntity &gun, const idVec3 &at, const idVec3 &dir );
	void PulseFuel( const idVec3 &at, const idVec3 &dir );
	void DisplaceProps( idEntity &source, const idVec3 &at, const idVec3 &dir, float radius, bool charge );
	void Mist( const idVec3 &at, const idVec3 &dir, int energy );
	void PanelSplinters( idEntity &panel, const idVec3 &dir );
private:
	struct ShortVisual { int def=-1, end=0; };
	ShortVisual streaks[12], glints[2];
	struct MuzzlePulse { int def=-1, end=0; bool faded=false; renderLight_t light={}; };
	MuzzlePulse pulses[2];
	struct BlastSite { idVec3 at; int end=0, energy=0; };
	BlastSite chips[6];
	struct SkipSpark { idVec3 at,reflected; int due=0; };
	SkipSpark sparks[4];
	int nextBarrel=0, nextEmber=0, nextMist=0, nextDust=0, nextChipStorm=0, nextLeak=0;
	struct Outlet { idEntityPtr<idEntity> body; idVec3 point, normal; int end=0, next=0; };
	Outlet foam[3];
	struct Nudge { idEntityPtr<idEntity> body; idVec3 point, dir; int type=0; };
	Nudge nudges[6];
	struct Cluster { idVec3 point; int end=0, surface=0; };
	Cluster strikes[8];
	int nextBudget=0, roundSprayLeft=0, impactsLeft=0, nextFlash=0, nextWhizz=0, nextDucking=0;
	int nextThump=0, salvoEnd=0, salvoCount=0, nextBounce=0, nextGrate=0, nextNudge=0;
	bool fxPending=false;
	void TickBallistics( bool purge );
	void RoundBudget();
	void Spray( const char *name, const idVec3 &at, const idVec3 &normal );
	void Glow( const idVec3 &at, bool hot );
	void Streak( const idVec3 &a, const idVec3 &b, float width, int length );
	void ImpactProp( idEntity &prop, const contactInfo_t &hit, const idVec3 &dir );
	void CoverFire( const idVec3 &at, const idVec3 &eye );
public:
	bool            GlassPrint( const idVec3 &eye, const idVec3 &forward, idEntity &pane );
	void            WipeDoor( idAI &actor, idEntity &door, const idVec3 &center, int axis );
	void			AddPhaseScorch( const contactInfo_t &hit );
	void			IgniteRemains( idEntity &part, int startTime = -1 );
	void			RememberRemains( idEntity &body, bool piece = false );
	void			TrimCorpses();
	int *GoreParticleBudget();
	void CountCosmeticBurst();
	int burstWindow=0, burstRequests=0, fxPressure=0, fxUntil=0;
	int TakeFragmentSlots( int wanted );
	void			RefreshSurfaceMarks( bool reproject = false );
	void			SurfaceRemoved( int entityNum ) {
		if ( markedSurfaces[entityNum] ) {
			markedSurfaces[entityNum] = false;
			marksNeedCleanup = true;
		}
	}
	int				GetWorldBloodCount() const { return bloodMarks.Num() - bootPrintCount; }
	bool			CanTrackBoots( bool carryingBlood ) const { return bootPrintCount < MAX_BOOT_PRINTS && ( carryingBlood || lastWetUntil > gameLocal.time ); }
	int				WetBootSteps( const idVec3 &sole, const idVec3 &up, idEntity *ground ) const;
	bool			LeaveBootPrint( const idVec3 &sole, const idVec3 &up, idVec3 forward, bool right, int fade, bool claw = false );
static void CacheAftermath();
	void FollowBody( idAI &actor, bool fresh, idEntity *killer );
	void ImpactCue( const idVec3 &where, int kind, float speed );
	enum { SOFT_CONTACT, BONE_CONTACT, ARMOR_CONTACT, DROP_CONTACT };
	enum goreCue_t { GORE_CHEST, GORE_SEVER, GORE_SHATTER, GORE_CRUSH, GORE_BURST, GORE_DECAP, GORE_CUE_COUNT };
	void QueueGoreCue( const idVec3 &where, goreCue_t kind );
	void BloodChains(idAI &upper,idEntity &lower,jointHandle_t spine,const idVec3 &seam,bool vertical);
	void StainGuard( idPlayer &player );


private:
	// Disposable indices. Entity spawn arguments already persist the death
	// time, so neither the save layout nor the user's preference is serialized.
	struct Remnant {
		idEntityPtr<idEntity> subject;
		int since;
	};
	idList<Remnant> remains[2];
	int corpseSetting = -1;
	int nextCorpseTrim = 0;
	// These limits are transient and never become part of a player's save.
	int nextCircuit = 0, nextVent = 0;
	struct Leak { idVec3 point; int until = 0; };
	Leak leaks[4];
	int burstEnd = 0, dropsLeft = 0, chipsLeft = 0, sprayLeft = 0, burstTier = -1;
	struct SurfaceMark {
		idEntityPtr<idEntity> surface;
		idVec3 point;
		idVec3 normal;
		float size;
		float angle;
		int sprite;
	};
	enum WetFace { WET_DEFAULT, WET_GLASS, WET_GRATE, WET_CONCRETE };
	struct BloodMark : SurfaceMark {
		int wetUntil;
		// Resolved on the original trace only. Settled decals use the existing save layout.
		WetFace face=WET_DEFAULT;
		bool paintable=true;
	};
	// Scorches share the saved impact list, but may use only part of its budget.
	enum { MAX_BULLET_HOLES = 8192, MAX_PHASE_SCORCHES = 1536 };
	int				phaseScorches = 0;
	int				nextPhaseScorch = 0;
	int				nextPhaseSpark = 0;
	int				nextPhaseSmoke = 0;
	int				flameWindow = 0;
	int				flameCount = 0;
	int				blastWindow = 0;
	int				blastCount = 0;
	void            Event_Vent( idVec3 &outlet, idVec3 &normal, int remaining );
	void			Event_PhaseSmoke( idEntity *surface, idVec3 &local, int puffs );
	void			Event_BurnRemains( idEntity *part );
	bool			StoreImpactMark( const contactInfo_t &hit, float size, int sprite );
	idList<SurfaceMark> bulletHoles;
	idHashIndex bulletCells;
	enum { MAX_BLOOD_MARKS = 6144, MAX_BOOT_PRINTS = 4096, FIRST_BOOT = 3, BOOT_FADES = 6, WET_TIME = 60000 };
	// Saved footprint IDs occupy [3, 15). Append new decals after that range.
	// Sprite numbers are stored in saves. Append new variants after the crawler marks.
	enum { BLOOD_FAN = FIRST_BOOT + 2 * BOOT_FADES, BLOOD_SKID, BLOOD_POOL, BLOOD_TRITE, OIL_DROP, OIL_SKID, CHARRED_POOL,
	       CRAWL_DRAG, CRAWL_LEFT_PALM, CRAWL_RIGHT_PALM, WALL_LEFT_PALM, WALL_RIGHT_PALM, WALL_LEFT_DRAG, WALL_RIGHT_DRAG,
	       FIRST_CLAW, NUM_BLOOD_SPRITES = FIRST_CLAW + 2 * BOOT_FADES };
	static bool IsBootPrint( int sprite ) { return (sprite >= FIRST_BOOT && sprite < BLOOD_FAN) || (sprite >= FIRST_CLAW && sprite < NUM_BLOOD_SPRITES); }
	// A footprint is a regular saved decal. Active droplets and movement
	// samples are disposable and must never carry an entity across a load.
	struct Drip {
		idVec3 origin, axis;
		int next, handle, count, finish, start;
		float distance;
		WetFace face=WET_DEFAULT;
		idEntityPtr<idEntity> pane;
		idVec3 local, run, paneNormal;
		int line=-1;
	};
	enum { MAX_ACTIVE_DRIPS=6 };
	void ReactWetFace( const BloodMark &mark );
	bool SlideGlass( Drip &d, int now );
	int nextWetFace=0, nextConcrete=0;
	struct Trail {
		idEntityPtr<idEntity> subject;
		idVec3 last;
		int end, next, remaining, twitch, limb, pulses;
		bool touching, hand, left;
	};
	struct SplitLink {
		idEntityPtr<idEntity> a,b;
		int began, strands, handle[6];
		jointHandle_t base;
		idVec3 from,to,acrossA,acrossB;
	};
	idList<SplitLink> tissueLinks;
	int nextChainTick=0;
	void UpdateChains(int now,bool purge);
	idList<Drip> drips;
	idList<Trail> trails;
	int nextDrip=0, nextDripTick=0, nextTrailTick=0, nextCue[4]={}, cueWindow=0, cueCount=0;
	// Disposable state for the current tick, never serialized or tied to a corpse's lifetime.
	goreCue_t pendingGore = GORE_CUE_COUNT;
	idVec3 goreOrigin;
	float goreScore = 0;
	int nextGore = 0, lastSample[GORE_CUE_COUNT] = {};
	void PlayGoreCue();
	bool CeilingBlood( idEntity &actor, const idVec3 &center );
	void UpdateAftermath();
	void ClearAftermath();
	void UpdateDrips( int now );
	bool SampleTrail( Trail &trail, int now, int &rays );

	// Transient decoration. Only the original blood marks belong in saves.
	struct BloodPiece {
		idRenderModel *model;
		idVec3 point, travel;
		idMat3 axis;
		int start, duration, handle, last;
	};
	idList<BloodPiece> stuck;
	int nextChipUpdate=0;
	void AddBloodPieces( const BloodMark &mark, int count );
	void UpdateBloodPieces( bool clear );
	idList<BloodMark> bloodMarks;
	idHashIndex bloodMarkCells;
	idHashIndex bloodWorldCells;
	bool			markedSurfaces[MAX_GENTITIES] = {};
	bool			marksNeedCleanup = false;
	int				bootPrintCount;
	int				lastWetUntil;
	void			IndexBlood( int index );
	bool			WetCellsNear( const idVec3 &p, idEntity *localSurface ) const;
	int				NearbyBlood( const BloodMark &mark ) const;
	bool			TraceBloodSurface( const idVec3 &from, const idVec3 &to, BloodMark &mark, bool *blocked = NULL, bool splash = false ) const;
	bool			TraceBlood( const idVec3 &origin, idVec3 direction, float reach, float size, int sprite, idRandom &random, bool fragments=false );
	void			SprayImpactSurface( const idVec3 &origin, idVec3 direction, float reach, bool heavy, int satelliteCount, idRandom &random, bool fragments );
	bool			StoreBlood( BloodMark &mark, idVec3 travel, idRandom &random );
	bool			FindPoolFloor( const idVec3 &from, const idVec3 &gravity, float distance, BloodMark &mark ) const;
	void			StorePool( BloodMark &mark, float radius, int seed, bool charred = false, float maxSize = 78.0f );
	void			Event_Smolder( idEntity *anchor, idVec3 &local, int until, int floor );
	void			Event_CharredPool( idEntity *source, int until );
	void			ProjectBlood( const BloodMark &mark );
	void			ProjectMark( const SurfaceMark &mark, const char *shader, float halfWidth, float halfHeight, float depth, int startTime = idRenderWorld::PERMANENT_DECAL, bool mirror = false ) const;
	static void		WriteMark( idSaveGame *file, const SurfaceMark &mark );
	static void		ReadMark( idRestoreGame *file, SurfaceMark &mark );
	void			Event_Remove( void );
};

#endif /* !__GAME_WORLDSPAWN_H__ */
