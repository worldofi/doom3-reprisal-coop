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

/*
===========================================================================
Doom 3 BFG Edition GPL Source Code
Copyright (C) 1993-2012 id Software LLC, a ZeniMax Media company.
This file is part of the Doom 3 BFG Edition GPL Source Code ("Doom 3 BFG Edition Source Code").
Doom 3 BFG Edition Source Code is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.
Doom 3 BFG Edition Source Code is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.
You should have received a copy of the GNU General Public License
along with Doom 3 BFG Edition Source Code.  If not, see <http://www.gnu.org/licenses/>.
In addition, the Doom 3 BFG Edition Source Code is also subject to certain additional terms. You should have received a copy of these additional terms immediately following the terms and conditions of the GNU General Public License which accompanied the Doom 3 BFG Edition Source Code.  If not, please request a copy in writing from id Software at the address below.
If you have questions concerning this license or the applicable additional terms, you may contact in writing id Software LLC, c/o ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.
===========================================================================
*/

#ifndef __GAME_PLAYER_H__
#define __GAME_PLAYER_H__

float RemakeRenderFraction();

#include "../idlib/math/Quat.h"

#include "idlib/math/Interpolate.h"

#include "physics/Physics_Player.h"
#include "Item.h"
#include "Actor.h"
#include "Weapon.h"
#include "Projectile.h"
#include "PlayerIcon.h"
#include "GameEdit.h"

class idAI;

/*
===============================================================================

	Player entity.

===============================================================================
*/

extern const idEventDef EV_Player_GetButtons;
extern const idEventDef EV_Player_GetMove;
extern const idEventDef EV_Player_GetViewAngles;
extern const idEventDef EV_Player_EnableWeapon;
extern const idEventDef EV_Player_DisableWeapon;
extern const idEventDef EV_Player_ExitTeleporter;
extern const idEventDef EV_Player_SelectWeapon;
extern const idEventDef EV_SpectatorTouch;
extern const idEventDef EV_Player_EnableFallDamage;			//Added for coop
extern const idEventDef EV_Player_EnableReadClientPhysics;	//Added for coop

const float THIRD_PERSON_FOCUS_DISTANCE	= 512.0f;
const int	LAND_DEFLECT_TIME = 150;
const int	LAND_RETURN_TIME = 300;
const int	FOCUS_TIME = 300;
const int	FOCUS_GUI_TIME = 500;

const int MAX_WEAPONS = 16;

const int DEAD_HEARTRATE = 0;			// fall to as you die
const int LOWHEALTH_HEARTRATE_ADJ = 20; //
const int DYING_HEARTRATE = 30;			// used for volumen calc when dying/dead
const int BASE_HEARTRATE = 70;			// default
const int ZEROSTAMINA_HEARTRATE = 115;  // no stamina
const int MAX_HEARTRATE = 130;			// maximum
const int ZERO_VOLUME = -40;			// volume at zero
static const int FIRE_AXE_SLOT = 14; // Shared by campaign inventory and rescue racks.
static const int REAPER_SLOT = 15; // Last single-player weapon slot.

const int DMG_VOLUME = 5;				// volume when taking damage
const int DEATH_VOLUME = 15;			// volume at death

const int SAVING_THROW_TIME = 5000;		// maximum one "saving throw" every five seconds

extern const int ASYNC_PLAYER_INV_AMMO_BITS;
extern const int ASYNC_PLAYER_INV_CLIP_BITS;

struct idItemInfo {
	idStr name;
	idStr icon;
};

struct idObjectiveInfo {
	idStr title;
	idStr text;
	idStr screenshot;
};

struct idLevelTriggerInfo {
	idStr levelName;
	idStr triggerName;
};

// powerups - the "type" in item .def must match
enum {
	BERSERK = 0,
	INVISIBILITY,
	MEGAHEALTH,
	ADRENALINE,
	MAX_POWERUPS
};

// powerup modifiers
enum {
	SPEED = 0,
	PROJECTILE_DAMAGE,
	MELEE_DAMAGE,
	MELEE_DISTANCE
};

// influence levels
enum {
	INFLUENCE_NONE = 0,			// none
	INFLUENCE_LEVEL1,			// no gun or hud
	INFLUENCE_LEVEL2,			// no gun, hud, movement
	INFLUENCE_LEVEL3,			// slow player movement
};

class idInventory {
public:
	int						maxHealth;
	int						weapons;
	int						powerups;
	int						armor;
	int						maxarmor;
	int						ammo[ AMMO_NUMTYPES ];
	int						clip[ MAX_WEAPONS ];
	int						powerupEndTime[ MAX_POWERUPS ];

	// mp
	int						ammoPredictTime;

	int						deplete_armor;
	float					deplete_rate;
	int						deplete_ammount;
	int						nextArmorDepleteTime;

	int						pdasViewed[4]; // 128 bit flags for indicating if a pda has been viewed

	int						selPDA;
	int						selEMail;
	int						selVideo;
	int						selAudio;
	bool					pdaOpened;
	bool					turkeyScore;
	idList<idDict *>		items;
	idStrList				pdas;
	idStrList				pdaSecurity;
	idStrList				videos;
	idStrList				emails;

	bool					ammoPulse;
	bool					weaponPulse;
	bool					armorPulse;
	int						lastGiveTime;

	idList<idLevelTriggerInfo> levelTriggers;

							idInventory() { Clear(); }
							~idInventory() { Clear(); }

	// save games
	void					Save( idSaveGame *savefile ) const;					// archives object for save game file
	void					Restore( idRestoreGame *savefile );					// unarchives object from save game file

	void					Clear( void );
	void					CoopClear( void ); //To keep pda security, keys, etc... (and all related to inv_carry)
	void					GivePowerUp( idPlayer *player, int powerup, int msec );
	void					ClearPowerUps( void );
	void					GetPersistantData( idDict &dict );
	void					RestoreInventory( idPlayer *owner, const idDict &dict );
	bool					Give( idPlayer *owner, const idDict &spawnArgs, const char *statname, const char *value, int *idealWeapon, bool updateHud, bool startingEquipment = false );
	void					Drop( const idDict &spawnArgs, const char *weapon_classname, int weapon_index );
	ammo_t					AmmoIndexForAmmoClass( const char *ammo_classname ) const;
	int						MaxAmmoForAmmoClass( idPlayer *owner, const char *ammo_classname ) const;
	int						WeaponIndexForAmmoClass( const idDict & spawnArgs, const char *ammo_classname ) const;
	ammo_t					AmmoIndexForWeaponClass( const char *weapon_classname, int *ammoRequired );
	const char *			AmmoPickupNameForIndex( ammo_t ammonum ) const;
	void					AddPickupName( const char *name, const char *icon );

	int						HasAmmo( ammo_t type, int amount );
	bool					UseAmmo( ammo_t type, int amount );
	int						HasAmmo( const char *weapon_classname );			// looks up the ammo information for the weapon class first

	void					UpdateArmor( void );

	//COOP specific functions
	bool					CS_Give( idPlayer *owner, const idDict &spawnArgs, const char *statname, const char *value, int *idealWeapon, bool updateHud );
	void					CS_GetPersistantData( idDict &dict );
	void					CS_RestoreInventory( idPlayer *owner, const idDict &dict );
	void					CS_CoopClear( void ); //To keep pda security, keys, etc... (and all related to inv_carry)
	void					GiveSpawnItemsToPlayer( idPlayer *owner, const idDict &dict); //coop specific

	int						nextItemPickup;
	int						nextItemNum;
	int						onePickupTime;
	idList<idItemInfo>		pickupItemNames;
	idList<idObjectiveInfo>	objectiveNames;
};

typedef struct {
	int		time;
	idVec3	dir;		// scaled larger for running
} loggedAccel_t;

typedef struct {
	int		areaNum;
	idVec3	pos;
} aasLocation_t;

class idPlayer : public idActor {
public:
	enum {
		EVENT_IMPULSE = idEntity::EVENT_MAXEVENTS,
		EVENT_EXIT_TELEPORTER,
		EVENT_ABORT_TELEPORTER,
		EVENT_POWERUP,
		EVENT_SPECTATE,
		EVENT_PLAYERPHYSICS, //addded by stradex
		EVENT_PLAYERSPAWN, //addded by stradex
		EVENT_PLAYERTELEPORT,  //addded by stradex
		EVENT_SENDDAMAGE, //addded by stradex
		EVENT_GUI_CLICK, //addded by stradex (only click now: Ideally click and move)
		EVENT_COOP_PDA_STATE,
		EVENT_COOP_FINISHER_KEY,
		EVENT_COOP_KICK,
		EVENT_COOP_SHIELD,
		EVENT_MAXEVENTS
	};

	usercmd_t				usercmd;

	class idPlayerView		playerView;			// handles damage kicks and effects

	bool					noclip;
	bool					godmode;

	bool					spawnAnglesSet;		// on first usercmd, we must set deltaAngles
	idAngles				spawnAngles;
	idAngles				viewAngles;			// player view angles
	idAngles				cmdAngles;			// player cmd angles

	int						buttonMask;
	int						oldButtons;
	int						oldFlags;

	int						lastHitTime;			// last time projectile fired by player hit target
	int						lastSndHitTime;			// MP hit sound - != lastHitTime because we throttle
	float					HealthForFeedback() const;
	int						lastSavingThrowTime;	// for the "free miss" effect

	idScriptBool			AI_FORWARD;
	idScriptBool			AI_BACKWARD;
	idScriptBool			AI_STRAFE_LEFT;
	idScriptBool			AI_STRAFE_RIGHT;
	idScriptBool			AI_ATTACK_HELD;
	idScriptBool			AI_WEAPON_FIRED;
	idScriptBool			AI_JUMP;
	idScriptBool			AI_CROUCH;
	idScriptBool			AI_ONGROUND;
	idScriptBool			AI_ONLADDER;
	idScriptBool			AI_DEAD;
	idScriptBool			AI_RUN;
	idScriptBool			AI_PAIN;
	idScriptBool			AI_HARDLANDING;
	idScriptBool			AI_SOFTLANDING;
	idScriptBool			AI_RELOAD;
	idScriptBool			AI_TELEPORT;
	idScriptBool			AI_TURN_LEFT;
	idScriptBool			AI_TURN_RIGHT;

	// inventory
	idInventory				inventory;
	int panelCheckTime=0, panelChecksum=0, appliedPanelRevision=-1;
	bool panelSent=false;

	idEntityPtr<idWeapon>	weapon;
	idEntityPtr<idWeapon>   dualWeapon;
	int                     dualOwned = 0;
	int                     dualSlot = -1;
	int                     pendingDualSlot = -1;
	bool                    dualStowing = false;
	bool                    dualShieldTrack = false;
	int                     dualDrawStart = -1;
	float                   dualDrawFrom = 0.0f;
	float                   dualDrawTangent = 0.0f;
	bool                    DualWielding() const { return dualSlot >= 0 && !dualStowing; }
	float                   DualDrawFraction( float time, float *tangent = NULL ) const;
	void                    RestoreDualDraw();
	void                    BeginDualDraw( bool stow );
	void                    HolsterDualWeapon( bool forShield = false );
	void                    ClearDualReload();
	bool                    DualReloadHand( bool left ) const;
	int                     OtherHandRounds( const idWeapon *hand, const char *type ) const;
	void                    StopDualWield();
	void                    ToggleDualWield();
	void                    TryDrawDualWeapon();
	void                    SyncDualWeapon();
	void                    StartDualReload( bool automatic = false );
	void                    DualCombat();
	void                    MapDualTriggers();
	idUserInterface *		hud;				// MP: is NULL if not local player
	idUserInterface *		objectiveSystem;
	bool					objectiveSystemOpen;

	int						weapon_soulcube;
	int						weapon_pda;
	int						weapon_fists;

	int						heartRate;
	idInterpolate<float>	heartInfo;
	int						lastHeartAdjust;
	int						lastHeartBeat;
	int						lastDmgTime;
	int						deathClearContentsTime;
	bool					doingDeathSkin;
	int						lastArmorPulse;		// lastDmgTime if we had armor at time of hit
	float					stamina;
	float					healthPool;			// amount of health to give over time
	int						nextHealthPulse;
	bool					healthPulse;

	bool					hiddenWeapon;		// if the weapon is hidden ( in noWeapons maps )
	idEntityPtr<idProjectile> soulCubeProjectile;

	// mp stuff
	static idVec3			colorBarTable[ 5 ];
	int						spectator;
	idVec3					colorBar;			// used for scoreboard and hud display
	int						colorBarIndex;
	bool					scoreBoardOpen;
	bool					forceScoreBoard;
	bool					forceRespawn;
	bool					spectating;
	int						lastSpectateTeleport;
	bool					lastHitToggle;
	bool					forcedReady;
	bool					wantSpectate;		// from userInfo
	bool					weaponGone;			// force stop firing
	bool					useInitialSpawns;	// toggled by a map restart to be active for the first game spawn
	int						latchedTeam;		// need to track when team gets changed
	int						tourneyRank;		// for tourney cycling - the higher, the more likely to play next - server
	int						tourneyLine;		// client side - our spot in the wait line. 0 means no info.
	int						spawnedTime;		// when client first enters the game

	idEntityPtr<idEntity>	teleportEntity;		// while being teleported, this is set to the entity we'll use for exit
	int						teleportKiller;		// entity number of an entity killing us at teleporter exit
	bool					lastManOver;		// can't respawn in last man anymore (srv only)
	bool					lastManPlayAgain;	// play again when end game delay is cancelled out before expiring (srv only)
	bool					lastManPresent;		// true when player was in when game started (spectators can't join a running LMS)
	bool					isLagged;			// replicated from server, true if packets haven't been received from client.
	bool					isChatting;			// replicated from server, true if the player is chatting.

	// timers
	int						minRespawnTime;		// can respawn when time > this, force after g_forcerespawn
	int						maxRespawnTime;		// force respawn after this time

	// the first person view values are always calculated, even
	// if a third person view is used
	idVec3					firstPersonViewOrigin;
	idMat3					firstPersonViewAxis;

	idDragEntity			dragEntity;
	bool					spawnPhaseWalk;

public:
	CLASS_PROTOTYPE( idPlayer );

							idPlayer();
	virtual					~idPlayer();

	void					Spawn( void );
	void					Think( void );

	// save games
	void					Save( idSaveGame *savefile ) const;					// archives object for save game file
	void					Restore( idRestoreGame *savefile );					// unarchives object from save game file
	void					ReplaceMissingDoomstick();
	int						ReaperSwitchPose( const idAnimBlend &clip, int now, float &pitch ) const;

	virtual void			Hide( void );
	virtual void			Show( void );

	void					Init( void );
	void					PrepareForRestart( void );
	virtual void			Restart( void );
	void					LinkScriptVariables( void );
	void					SetupWeaponEntity( void );
	void					SelectInitialSpawnPoint( idVec3 &origin, idAngles &angles );
	void					SpawnFromSpawnSpot( void );
	bool FindCoopSpawn(idVec3 &origin);
	bool FindCoopDeathSpawn( idVec3 &origin, idAngles &angles );
	bool coopDeathSpawnPending = false;
	idVec3 coopDeathOrigin;
	float coopDeathYaw = 0.0f;
#ifdef COOP_TEST
 void ProbeGear(int t);
#endif
	void					SpawnToPoint( const idVec3	&spawn_origin, const idAngles &spawn_angles );
	void					SetClipModel( void );	// spectator mode uses a different bbox size

	void					SavePersistantInfo( void );
	void					RestorePersistantInfo( void );
	void					SetLevelTrigger( const char *levelName, const char *triggerName );

	bool					UserInfoChanged( bool canModify );
	idDict *				GetUserInfo( void );
	idStr CoopProfileKey();
	void PackFixture( idDict &out ) const;
	void UnpackFixture();
	void UnpackModules();
	void PresentPartnerCan();
	void PresentPartnerShield();
	bool TakeCoopWorldSpot( idVec3 &origin, idAngles &angles );
	bool coopProfileChecked = false;
	bool					BalanceTDM( void );

	void					CacheWeapons( void );

	void					EnterCinematic( void );
	void					ExitCinematic( void );
	bool					HandleESC( void );
	bool					SkipCinematic( void );

	void					UpdateConditions( void );
	void					SetViewAngles( const idAngles &angles );

							// delta view angles to allow movers to rotate the view of the player
	void					UpdateDeltaViewAngles( const idAngles &angles );

	virtual bool			Collide( const trace_t &collision, const idVec3 &velocity );

	virtual void			GetAASLocation( idAAS *aas, idVec3 &pos, int &areaNum ) const;
	virtual void			GetAIAimTargets( const idVec3 &lastSightPos, idVec3 &headPos, idVec3 &chestPos );
	virtual void			DamageFeedback( idEntity *victim, idEntity *inflictor, int &damage );
	void					CalcDamagePoints(  idEntity *inflictor, idEntity *attacker, const idDict *damageDef,
							   const float damageScale, const int location, int *health, int *armor );
	virtual	void			Damage( idEntity *inflictor, idEntity *attacker, const idVec3 &dir, const char *damageDefName, const float damageScale, const int location, const bool canBeClientDamage = false );
	enum shieldHit_t { SHIELD_MISS, SHIELD_PARTIAL, SHIELD_ABSORB, SHIELD_REFLECT };
	shieldHit_t				DamageWithOrigin( idEntity *inflictor, idEntity *attacker, const idVec3 &dir, const char *damageDefName, float damageScale, int location, const idVec3 *blastOrigin, const idVec3 *contact = NULL, bool reflectableProjectile = false );

							// use exitEntityNum to specify a teleport with private camera view and delayed exit
	virtual void			Teleport( const idVec3 &origin, const idAngles &angles, idEntity *destination );
	virtual void			Teleport( const idVec3 &origin, const idAngles &angles ); //For coop only

	void					Kill( bool delayRespawn, bool nodamage );
	virtual void			Killed( idEntity *inflictor, idEntity *attacker, int damage, const idVec3 &dir, int location );
	void					StartFxOnBone(const char *fx, const char *bone);

	renderView_t *			GetRenderView( void );
	void					CalculateRenderView( void );
	void InterpolateRenderView( renderView_t& view ) const;
	void QueueCoopPickupSound( int index ) { pendingCoopPickupSounds.Append( index ); }
	void ApplyKickCamera( renderView_t& view ) const;
	void PresentMelee( const renderView_t& view );
    void RestWorldHands(idJointMat *joints,const int *parents,int now);
    bool StowWorldWeaponForHands() const;
	void PresentSecurityShield( const renderView_t& view );
	void PresentArmorFlashlight( const renderView_t& view );
	void GiveArmorFlashlight();
	void InterruptArmorFlashlight();
    bool ThreateningWeapon() const {
        return weaponEnabled && !hiddenWeapon && currentWeapon>0 && currentWeapon!=weapon_fists && !fixtureKind;
    }
	const char *EquippedGunName() const {
		return currentWeapon >= 0 ? spawnArgs.GetString(va("def_weapon%d",currentWeapon)) : "";
	}
	bool WeaponLightPowered() const { return gameLocal.time >= armorLampEmpUntil; }
	void PresentQuickGrenade( const renderView_t &view );
	void PresentSoulCubeOffhand( const renderView_t &view );
	idVec3 SoulCubeLaunchOrigin() const;
	float SoulCubeHandOccupancy( int now ) const;
	idVec3 RightHandViewOffset( int now, float &yaw ) const;
	bool SoulCubeHandClearForShotgun() const;
	float StaminaCapacity() const;
	float MeleeAttackRate() const;
	bool GloryKillsUnlocked() const;
	const char *SprintFootstepSound() const;
	bool GuardingWithShield() const { return shieldGuard; }
	// The marine's own shadow would fall in shards across the plate held before the eyes.
	bool ShieldInView() const { return shieldViewHandle >= 0; }
	bool ExposedReload() const;
	void					CalculateFirstPersonView( void );

	idUserInterface *		DrawHUD( idUserInterface *hud, const renderView_t &view );

	void					WeaponFireFeedback( const idDict *weaponDef );

	float					DefaultFov( void ) const;
	float					CalcFov( bool honorZoom );
	void                    ApplyHandling( idVec3 &position, idMat3 &orientation, bool left );
	void					CalculateViewWeaponPos( idVec3 &origin, idMat3 &axis, bool shieldReference = false );
	idVec3					GetEyePosition( void ) const;
	void					GetViewPos( idVec3 &origin, idMat3 &axis ) const;
	void					OffsetThirdPersonView( float angle, float range, float height, bool clip );

	bool					Give( const char *statname, const char *value );
	bool					GiveItem( idItem *item );
	idActor *               RocketLockTarget() const;
	bool                    CanUseRocketLock() const;
	void                    ToggleRocketLock();
	bool                    CanUseGauss() const;
	int                     GaussShots() const;
	void                    RecordPlasmaBolts( int count );
	bool                    SpendGaussShot();
	bool                    HasAmmoForSelection( const char *weaponName );
	void                    DrawRocketLockMarker( const renderView_t &view );
	void                    RedrawModuleWeapon( int slot );
	bool					HasWeaponModule( const char *ownershipKey ) const;
	const idDeclSkin *      ArmourGloves() const;
	int						WeaponClipCapacity( const idDict &definition ) const;
	bool                    HasSecurityShieldEquipped() const;
	float					WeaponHandWithdrawal() const;
	bool					PrepareShieldReload();
	void					GiveItem( const char *name );
	void					GiveHealthPool( float amt );

	bool					GiveInventoryItem( idDict *item );
	void					RemoveInventoryItem( idDict *item );
	bool					GiveInventoryItem( const char *name );
	void					RemoveInventoryItem( const char *name );
	idDict *				FindInventoryItem( const char *name );

	void					GivePDA( const char *pdaName, idDict *item);
	void					GiveVideo( const char *videoName, idDict *item );
	void					GiveEmail( const char *emailName );
	void					GiveSecurity( const char *security );
	void					GiveObjective( const char *title, const char *text, const char *screenshot );
	void					CompleteObjective( const char *title );
	void					ReceiveCoopRecords( const idDict &records );
	void					ReplayCoopPanels( const idDict &records );
	void					ShowCoopPickup( int newWeapons, bool health, bool armor, bool ammo, bool weapon );
#ifdef COOP_TEST
	void					CoopTestPose( int slot, bool lamp ) { godmode = true; idealWeapon = slot; ownsArmorFlashlight = true; SetArmorFlashlight( lamp ); }
#endif

	bool					GivePowerUp( int powerup, int time );
	void					ClearPowerUps( void );
	bool					PowerUpActive( int powerup ) const;
	float					PowerUpModifier( int type );

	int						SlotForWeapon( const char *weaponName ) const;
	void					Reload( void );
	void					NextWeapon( void );
	void					NextBestWeapon( void );
	void					PrevWeapon( void );
	void					SelectWeapon( int num, bool force );
	void					DropWeapon( bool died ) ;
	void					StealWeapon( idPlayer *player );
	void					AddProjectilesFired( int count );
	void					AddProjectileHits( int count );
	void					SetLastHitTime( int time );
	void					LowerWeapon( void );
	void					RaiseWeapon( void );
	void					WeaponLoweringCallback( void );
	void					WeaponRisingCallback( void );
	void					RemoveWeapon( const char *weap );
	bool					CanShowWeaponViewmodel( void ) const;

	void					AddAIKill( void );
	void                    PlaySoulCubeReady( bool phaseHint = false );
	void					CreditMedStationKill( void );
	bool					HandleUpgradeCheat( const idCmdArgs &args );
	void					RewardMeleeKill( const char *damageName );
	void					SetSoulCubeProjectile( idProjectile *projectile );
	bool					SoulCubeOffhandSelected() const;
	bool					SoulCubeOffhandPresented() const;

	void					AdjustHeartRate( int target, float timeInSecs, float delay, bool force );
	void					SetCurrentHeartRate( void );
	int						GetBaseHeartRate( void );
	void					UpdateAir( void );
	void					TouchRecyclingGas();

	static void             InstallModuleConsole();
	static bool             DrawBenchmark(idPlayer &p);
	static bool             EndBenchmark(bool clear);
	static void             InstallRevenantRange( const char *saveName );
	static void             SetRangeStatus( idEntity *desk, const char *text );
	virtual bool			HandleSingleGuiCommand( idEntity *entityGui, idLexer *src );
	bool					GuiActive( void ) { return focusGUIent != NULL; }

	void					PerformImpulse( int impulse );
	void					Spectate( bool spectate );
	void					TogglePDA( void );
	void					ToggleScoreboard( void );
	void					RouteGuiMouse( idUserInterface *gui );
	void					UpdateHud( void );
	const idDeclPDA *		GetPDA( void ) const;
	const idDeclVideo *		GetVideo( int index );
	void					SetInfluenceFov( float fov );
	void					SetInfluenceView( const char *mtr, const char *skinname, float radius, idEntity *ent );
	void					SetInfluenceLevel( int level );
	int						GetInfluenceLevel( void ) { return influenceActive; };
	void					SetPrivateCameraView( idCamera *camView );
	idCamera *				GetPrivateCameraView( void ) const { return privateCameraView; }
	void					StartFxFov( float duration  );
	void					UpdateHudWeapon( bool flashWeapon = true );
	void					UpdateHudStats( idUserInterface *hud );
	void					UpdateHudAmmo( idUserInterface *hud );
	void					Event_StopAudioLog( void );
	void					StartAudioLog( void );
	void					StopAudioLog( void );
	void					ShowTip( const char *title, const char *tip, bool autoHide );
	void					HideTip( void );
	bool					IsTipVisible( void ) { return tipUp; };
	void					ShowObjective( const char *obj );
	void					HideObjective( void );

	virtual void			ClientPredictionThink( void );
	virtual void			WriteToSnapshot( idBitMsgDelta &msg ) const;
	virtual void			ReadFromSnapshot( const idBitMsgDelta &msg );
	void					WritePlayerStateToSnapshot( idBitMsgDelta &msg ) const;
	void					ReadPlayerStateFromSnapshot( const idBitMsgDelta &msg );

	virtual bool			ServerReceiveEvent( int event, int time, const idBitMsg &msg );

	virtual bool			GetPhysicsToVisualTransform( idVec3 &origin, idMat3 &axis );
	virtual bool			GetPhysicsToSoundTransform( idVec3 &origin, idMat3 &axis );

	virtual bool			ClientReceiveEvent( int event, int time, const idBitMsg &msg );
	bool					IsReady( void );
	bool					IsRespawning( void );
	bool					IsInTeleport( void );

	idEntity				*GetInfluenceEntity( void ) { return influenceEntity; };
	const idMaterial		*GetInfluenceMaterial( void ) { return influenceMaterial; };
	float					GetInfluenceRadius( void ) { return influenceRadius; };

	// server side work for in/out of spectate. takes care of spawning it into the world as well
	void					ServerSpectate( bool spectate );
	// for very specific usage. != GetPhysics()
	idPhysics				*GetPlayerPhysics( void );
	void					TeleportDeath( int killer );
	void					SetLeader( bool lead );
	bool					IsLeader( void );

	void					UpdateSkinSetup( bool restart );

	bool					OnLadder( void ) const;

	virtual	void			UpdatePlayerIcons( void );
	virtual	void			DrawPlayerIcons( void );
	virtual	void			HidePlayerIcons( void );
	bool					NeedsIcon( void );

	bool					SelfSmooth( void );
	void					SetSelfSmooth( bool b );

	//COOP SPECIFIC
	idDict					originalSpawnArgs;	//used for coop inventory
	bool					allowClientsideMovement; //used to let the server send info for some seconds after spawning, to avoid spawn in void
	int						nextSendPhysicsInfoTime; // COOP: added for clientside movement code 
	int						nextTimeCoopTeleported; //Hack for opencoop maps
	int						nextTimeReadHealth; //for g_clientsideDamage 1
	int						nextTimeSendDamage; //for g_clientsideDamage 1
	bool					noFallDamage;		//ductape fix for coop while using teleport with net_clientsideMovement 1
	bool					clientTeleported;	//for net_clientsideMovement 1
	bool					clientSpawnedByServer;	//Used with allowClientsideMovement to determine if an entity can have clientside Movement or not
	bool					serverReadPlayerPhysics; //Used with allowClientsideMovement to determine if an entity can have clientside Movement or not
	bool					firstTimeSpawnedInMap; //Used first time spawned in map

	idAngles				GetViewAngles(void); //added for coop checkpoint teleport
	bool					IsCollidingWithPlayer();
	idAI*					GetFocusCharacter(void);

	//Client-side stuff for coop
	bool					CS_Give( const char *statname, const char *value );
	bool					CS_GiveItem( idItem *item );
	void					CS_GivePDA( const char *pdaName, idDict *item );
	void					CS_GiveVideo( const char *videoName, idDict *item );
	void					CS_GiveEmail( const char *emailName );
	void					CS_GiveSecurity( const char *security );
	void					CS_GiveObjective( const char *title, const char *text, const char *screenshot );
	void					CS_CompleteObjective( const char *title );
	void					CS_SavePersistantInfo( void );
	void					CS_RestorePersistantInfo( void );
	bool					CanHaveClientsideMovement(void);

	//END COOP SPECIFIC

private:
	jointHandle_t			hipJoint;
	jointHandle_t			chestJoint;
	jointHandle_t			headJoint;

	idPhysics_Player		physicsObj;			// player physics

	idList<aasLocation_t>	aasLocation;		// for AI tracking the player

	int						bobFoot;
	float					bobFrac;
	float					bobfracsin;
	int						bobCycle;
	float					sprintStepTravel = 0.0f;	// distance since the last audible running step
	float					xyspeed;
	int						stepUpTime;
	float					stepUpDelta;
	float					idealLegsYaw;
	float					legsYaw;
	bool					legsForward;
	float					oldViewYaw;
	idAngles				viewBobAngles;
	idVec3					viewBob;
	int						landChange;
	int						landTime;

	int						currentWeapon;
	int						idealWeapon;
	int						previousWeapon;
	int						weaponSwitchTime;
	// View-only state. Recreate it after loading rather than changing the save format.
	struct handling_t {
		int look = -1, leave = -1, slot = -1, fired = -3000;
		int drawn = -3000, finish = -3000, broken = -3000;
		int tick = -1, side = 1, sequence = 0, finishSide = 1;
		float run = 0, velocity = 0, breakSide = 0;
		float obstruction=0, desired=0;
		int nextTrace=0, carrySlot=-1;
		idVec3 lastAim=vec3_origin;
	} handling;
	bool					weaponEnabled;
	bool					showWeaponViewModel;

	bool					forceSPSpawnPoint;  // COOP

	const idDeclSkin *		skin;
	const idDeclSkin *		powerUpSkin;
	idStr					baseSkinName;

	int						numProjectilesFired;	// number of projectiles fired
	int						numProjectileHits;		// number of hits on mobs

	bool					airless;
	int						airTics;				// set to pm_airTics at start, drops in vacuum
	int						lastAirDamage;
	int						recyclingGasContact = -1;
	int playerDamageReceived = 0;

	bool					gibDeath;
	bool					gibsLaunched;
	idVec3					gibsDir;

	idInterpolate<float>	zoomFov;
	idInterpolate<float>	centerView;
	bool					fxFov;

	float					influenceFov;
	int						influenceActive;		// level of influence.. 1 == no gun or hud .. 2 == 1 + no movement
	idEntity *				influenceEntity;
	const idMaterial *		influenceMaterial;
	float					influenceRadius;
	const idDeclSkin *		influenceSkin;

	idCamera *				privateCameraView;

	static const int		NUM_LOGGED_VIEW_ANGLES = 64;		// for weapon turning angle offsets
	idAngles				loggedViewAngles[NUM_LOGGED_VIEW_ANGLES];	// [gameLocal.framenum&(LOGGED_VIEW_ANGLES-1)]
	static const int		NUM_LOGGED_ACCELS = 16;			// for weapon turning angle offsets
	loggedAccel_t			loggedAccel[NUM_LOGGED_ACCELS];	// [currentLoggedAccel & (NUM_LOGGED_ACCELS-1)]
	int						currentLoggedAccel;

	// if there is a focusGUIent, the attack button will be changed into mouse clicks
	idEntity *				focusGUIent;
	idUserInterface *		focusUI;				// focusGUIent->renderEntity.gui, gui2, or gui3
	idAI *					focusCharacter;
	int						talkCursor;				// show the state of the focusCharacter (0 == can't talk/dead, 1 == ready to talk, 2 == busy talking)
	int						focusTime;
	idAFEntity_Vehicle *	focusVehicle;
	idUserInterface *		cursor;

	// full screen guis track mouse movements directly
	int						oldMouseX;
	int						oldMouseY;

	idStr					pdaAudio;
	idStr					pdaVideo;
	idStr					pdaVideoWave;

	bool					tipUp;
	bool					objectiveUp;

	int						lastDamageDef;
	idVec3					lastDamageDir;
	int						lastDamageLocation;
	int						smoothedFrame;
	bool					smoothedOriginUpdated;
	idVec3					smoothedOrigin;
	idAngles				smoothedAngles;

	// mp
	bool					ready;					// from userInfo
	bool					respawning;				// set to true while in SpawnToPoint for telefrag checks
	bool					leader;					// for sudden death situations
	int						lastSpectateChange;
	int						lastTeleFX;
	unsigned int			lastSnapshotSequence;	// track state hitches on clients
	bool					weaponCatchup;			// raise up the weapon silently ( state catchups )
	int						MPAim;					// player num in aim

	guiPoint_t	  sync_guip;
	int						lastMPAim;
	int						lastMPAimTime;			// last time the aim changed
	int						MPAimFadeTime;			// for GUI fade
	bool					MPAimHighlight;
	bool					isTelefragged;			// proper obituaries
	int						serverOverridePositionTime; //added for Doom 3 BFG Edition clientside movement

	idPlayerIcon			playerIcon;

	bool					selfSmooth;

	void					LookAtKiller( idEntity *inflictor, idEntity *attacker );

	void					StopFiring( void );
	void					FireWeapon( void );
	void					DismissWeaponHudMessages();
	void					MaskDualTriggers();
	int						MagazineRounds( int slot, bool leftHand ) const;
	void					Weapon_Combat( void );
	void					Weapon_NPC( void );
	void					Weapon_GUI( void );
	void CoopGuiInput();
	int coopGuiTraceTime = -1;
	idEntityPtr<idEntity> coopPressedPanel;
	int coopPressedSlot = 0;
	bool coopRemotePda = false;
	bool coopPanelsReplayed = false;	// client: panels used before joining were repeated
	bool coopHurtPda = false;		// close the PDA in the next new frame
	void					UpdateWeapon( void );
	void					UpdateSpectating( void );
	void					SpectateFreeFly( bool force );	// ignore the timeout to force when followed spec is no longer valid
	void					SpectateCycle( void );
	idAngles				GunTurningOffset( void );
	idVec3					GunAcceleratingOffset( void );

	void					UseObjects( void );
	void					CrashLand( const idVec3 &oldOrigin, const idVec3 &oldVelocity );
	void					BobCycle( const idVec3 &pushVelocity );
	void					UpdateViewAngles( void );
	void					EvaluateControls( void );
	void					AdjustSpeed( void );
	void					AdjustBodyAngles( void );
	virtual bool			UpdateAnimationControllers() override;
	void					InitAASLocation( void );
	void					SetAASLocation( void );
	void					Move( void );
	void					UpdatePowerUps( void );
	void					UpdateArmourGloves( void );
	void					UpdateDeathSkin( bool state_hitch );
	void					ClearPowerup( int i );
	void					SetSpectateOrigin( void );

	void					ClearFocus( void );
	int						shieldPistolSlot = -1;
	bool					ownsSecurityShield = false;
	bool					shieldStowed = false;
	void					ToggleSecurityShield();
	void					SetSoulCubeOffhand( bool selected );
	void					LaunchSoulCubeOffhand();
	void					UpdateSoulCubeReloadState();
	bool					shieldGuard = false;
	int						parryUntil = 0;
	int						shieldFireFlashUntil = 0;
	bool					shieldNeedsRelease = false;
	float					shieldRaise = 0.0f;
	float					shieldTravelSpeed = 0.0f;
	int						shieldReloadSlot = -1;
	float					shieldHolster = 1.0f;
	int						shieldPoseFrame = -1;
	int						shieldLastShot = -2000;
	idVec3					shieldOrigin = vec3_origin;
	idVec3					previousShieldOrigin = vec3_origin;
	idQuat					shieldOrientation = idQuat( 0, 0, 0, 1 );
	idQuat					previousShieldOrientation = idQuat( 0, 0, 0, 1 );
	int						shieldLastImpact = -2000;
	int						shieldViewHandle = -1;
	int						shieldBloodHandle = -1;
	int						shieldArmHandle = -1;
	int						shieldWorldHandle = -1;
	int                     shieldCoilViewHandle = -1;
	int                     shieldCoilWorldHandle = -1;
	int                     shieldCoilFlashUntil = 0;
	int                     shieldCoilLightHandle = -1;
	int                     shieldCoilNextLightUpdate = 0;
	void                    PresentShieldCoilLight( const renderEntity_t *shield );
	void                    PresentShieldCoil( const renderEntity_t &shield, int &handle );
	bool                    SupportsOffhandItem( int slot ) const;
	bool                    ShieldShotgun( int slot ) const;
	bool                    SupportsShield( int slot ) const;
	bool                    CanPairSoulCube() const;
	bool					CanPoseShield() const;
	bool					CanDisplayShield() const;
	bool					ShieldBashActive() const;
	idProjectile *          GrenadeAtBoot() const;
	void                    UpdateShieldCharge();
	bool					CheckShieldStamina();
	void					UpdateShieldGuard();
	void					AdvanceShieldHandoff();
	void					UpdateShieldPose();
	// At most one full stamina bar of overlapping bursts, including shotgun pellets.
	struct shieldImpact_t {
		int time = -1000;
		float force = 0.0f;
		float diversity = 0.0f;
		idVec3 contact, spray, color;
		bool ballistic = false;
		int worldHandle = -1, viewHandle = -1;
	};
	static const int MAX_SHIELD_IMPACTS = 8;
	shieldImpact_t			shieldImpacts[MAX_SHIELD_IMPACTS];
	int						nextShieldImpact = 0;
	int						IncomingDamagePoints( idEntity *inflictor, idEntity *attacker, const idDict *damageDef, float damageScale, int location, bool applyHit, int *guardPoints = NULL );
	void					SplitArmorDamage( idEntity *attacker, const idDict *damageDef, int &damage, int &armorSave );
	shieldHit_t				AbsorbShieldHit( const idVec3 &towardSource, int &damage, float force, const idDict *projectile, const idVec3 *contact, bool perfect, bool ballistic, bool melee, bool cyber, bool debris );
	void					AddShieldImpact( const idVec3 &ray, float force, const idVec3 &color, const idVec3 *contact, bool ballistic );
	void					SendCoopShield( const shieldImpact_t *impact );
	void					ApplyShieldVibration( float fraction, idVec3 &localOrigin, idMat3 &localAxis ) const;
	void					ClearShieldImpacts();
	void					PresentShieldImpacts( const idVec3 &worldOrigin, const idMat3 &worldAxis, const renderEntity_t *viewShield );
	idAnimator				quickAnimator;
	int						soulCubeWorldHandle = -1;
	bool					worldOffhandPosed = true;
	bool                    worldWeaponGripped = true;
	bool                    worldShieldGripped = true;
	bool					PoseWorldOffhand();
	void					PresentWorldSoulCube( int sample, int now, float stow );
	mutable idAnimator		soulCubeViewAnimator;
	mutable int				soulCubeViewAnim = 0;
	mutable ammo_t			soulCubeViewAmmo = 0;
	mutable int				soulCubeViewCost = 0;
	int						soulCubeViewHandle = -1;
	float					SoulCubeStowFraction( int now ) const;
	int						SampleSoulCubeView( int now, bool casting ) const;

	const idDict *			quickProjectileDef = NULL;
	const idSoundShader *	quickPrimeSound = NULL;
	ammo_t					quickAmmo = 0;
	int						quickGrenadeSlot = -1;
	int						quickStart = -1;
	bool					quickThrown = false;
	int						quickHandHandle = -1;
	idRenderModel *			quickGunModel = NULL;
	idList<int>				quickSupportJoints;
	idJointMat *			quickGunJoints = NULL;
	int						quickGunCapacity = 0;
	void					StartQuickGrenade();
	bool					QuickGrenadeBlocked() const;
	void					UpdateQuickGrenade();
	void					LaunchQuickGrenade( bool drop );
	void					ClearQuickGrenade();
	void					PoseWeaponSupportHand( renderEntity_t &gun, const renderView_t &view, float leaveGrip );
	void					PoseQuickThrowWeapon( renderEntity_t &gun, const renderView_t &view, int poseTime );
	idAnimator				meleeAnimator;
	jointHandle_t			gripJoint = INVALID_JOINT;
	int						meleeStartTime = -1000;
	int						meleeEndTime = -1000;
	// Cosmetic reach is transient. Running dispensers save as timed emitters.
	int                     fixtureStart = -1500;
	int                     fixtureKind = 0;
	idVec3                  fixturePoint = vec3_origin;
	void                    TryFixture();
	void                    FollowFixture();
	int                     coopUseTime = -1000;
	int                     coopLampTime = -1000;
	void                    UpdateFixture();
	float                   FixtureDip(int now) const;
	int						kickModelHandle = -1;
	int						coopFinisherUntil = 0;	// transient, never saved
    int                     drinkModelHandle=-1,drinkTabHandle=-1;
    void                    FreeDrinkModels();
	bool					meleeGunPosed = false;
	bool					CanMelee() const;
	bool					HasMeleeControl() const;
	bool                    HasFixtureControl() const;
	bool					FacingPeacefulMirror() const;
	bool					TraceKickProp( trace_t &hit, const idVec3 &viewOrigin, const idMat3 &viewAxis, float reach ) const;
	float					BaseStaminaCapacity() const;
	void					SetMovementCvars();
	int						lastExertionTime = -1000;
	void					ApplyCampaignVitals( bool restoreSavedStamina = false );
	void					InstallMedUpgrade( int page, int row );
	void					InitMeleeMedia();
	void					PlayMeleeAnimation();
	void                    StartGloryStomp();
	int                     finishOrb = -1, finishLight = -1;
	idJointMat *            finishHands = NULL;
	int                     finishHandCount = 0;
	void                    FreeFinishEffects();
	void                    PresentFinishEffects( float age );
	bool                    PresentFinishHands( const renderView_t &view, float age, bool press = false );
	void                    PresentFinishKnee( float age );
	void                    ClearReelRequest();
	void                    UpdateGloryStomp();
	void                    ConfirmKickContact();
	void                    SendCoopKick();
	int						kickHoldStart = -1;
	void					UpdateKickInput( bool pressed );
	void					StartKick( bool power, bool bash = false );
public:
	void					CoopFinisherKey( const char *key, const char *value );
private:
	void					Event_MeleeImpact();
	void					Event_ShieldBashImpact();
	void					Event_ImpKickCheck();
	void					ApplyKickHit( const trace_t &hit, const idMat3 &axis, const idVec3 &up, const idDict &damageDef );
	void					FreeKickModel();
	struct coopViewSample_t {
		int frame = -1, viewID = 0;
		idVec3 origin = vec3_zero;
		idQuat orientation = idQuat( 0, 0, 0, 1 );
	} coopViewPrevious, coopViewCurrent;
	int lastViewTick = -1;
	idList<int> pendingCoopPickupSounds;
	int previousViewID = 0;
	idVec3 previousViewOrigin;
	idQuat previousViewOrientation;
	void					UpdateFocus( void );
	void					UpdateLocation( void );
	idUserInterface *		ActiveGui( void );
	void					UpdatePDAInfo( bool updatePDASel );
	void                    GrantAllModules();
	void                    UpdatePDAModules( bool useListSelection = false );
	int						AddGuiPDAData( const declType_t dataType, const char *listName, const idDeclPDA *src, idUserInterface *gui );
	void					ExtractEmailInfo( const idStr &email, const char *scan, idStr &out );
	void					UpdateObjectiveInfo( void );

	void					UseVehicle( void );

	void					Event_GetButtons( void );
	void					Event_GetMove( void );
	void					Event_GetViewAngles( void );
	void					Event_StopFxFov( void );
	void					Event_EnableWeapon( void );
	void					Event_DisableWeapon( void );
	void					Event_GetCurrentWeapon( void );
	void					Event_GetPreviousWeapon( void );
	void					Event_SelectWeapon( const char *weaponName );
	void					Event_GetWeaponEntity( void );
	void					Event_OpenPDA( void );
	void					Event_PDAAvailable( void );
	void					Event_InPDA( void );
	void					Event_ExitTeleporter( void );
	void					Event_HideTip( void );
	void					Event_LevelTrigger( void );
	void					Event_Gibbed( void );
	void					Event_GetIdealWeapon( void );
	int						flashlightSlot = -1;
	void Event_EnableFallDamage(void);
	void Event_EnableReadClientPhysics(void);
	void Event_GetLinearVelocity(void);
	bool IsPhysicsFrameClientside(void);
	void DisableClientsideMovement(int timeMsec);
	void ClientsideMovementThink(void);
	bool                    mountedFlashlight = true;
	bool                    ownsArmorFlashlight = false;
	bool                    armorLightOn = false;
	int                     armorLampEmpUntil = 0;
	const idDict*           armorLampDef = NULL;
	idAnimator              armorLamp;
	int                     lampModelHandle = -1;
	int                     lampViewBeamHandle = -1;
	int                     lampLightHandle = -1;
	jointHandle_t           armorMountJoint = INVALID_JOINT;
	renderLight_t           armorBeam = {};
	const idDeclSkin*       gloveViewSkin = NULL;
	const idDeclSkin*       gloveBodySkin = NULL;
	const idDeclSkin*       armorSkinOn = NULL;
	const idDeclSkin*       armorSkinOff = NULL;
	idVec3                  armorBulb = vec3_origin;
	const idDeclSkin*       armorSkinViewBeam = NULL;
	void                    SetArmorFlashlight( bool enabled, bool audible = true );
	void                    RestoreArmorFlashlight( bool olderSave = false );
	void                    ApplyFlashlightMode( bool lit );
	int                     FlashlightReturnWeapon() const;
	void                    ClearArmorFlashlight();
	void                    UpdateArmorFlashlight();
	int                     lastHudStatsFrame = -1;
	idUserInterface *       lastStatsHud = NULL;
	idUserInterface *       bossHud = NULL;
	idUserInterface *       dualHud = NULL;
	idUserInterface *       combatHud = NULL;
	idUserInterface *       rocketLockHud = NULL;
	bool                    showBossHud = false;
};

ID_INLINE bool idPlayer::IsReady( void ) {
	return ready || forcedReady;
}

ID_INLINE bool idPlayer::IsRespawning( void ) {
	return respawning;
}

ID_INLINE idPhysics* idPlayer::GetPlayerPhysics( void ) {
	return &physicsObj;
}

ID_INLINE bool idPlayer::IsInTeleport( void ) {
	return ( teleportEntity.GetEntity() != NULL );
}

ID_INLINE void idPlayer::SetLeader( bool lead ) {
	leader = lead;
}

ID_INLINE bool idPlayer::IsLeader( void ) {
	return leader;
}

ID_INLINE bool idPlayer::SelfSmooth( void ) {
	return selfSmooth;
}

ID_INLINE void idPlayer::SetSelfSmooth( bool b ) {
	selfSmooth = b;
}

#endif /* !__GAME_PLAYER_H__ */
