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

#ifndef __GAME_WEAPON_H__
#define __GAME_WEAPON_H__

#include "script/Script_Thread.h"
#include "Entity.h"
#include "Light.h"
#include "Actor.h"

/*
===============================================================================

	Player Weapon

===============================================================================
*/

typedef enum {
	WP_READY,
	WP_OUTOFAMMO,
	WP_RELOAD,
	WP_HOLSTERED,
	WP_RISING,
	WP_LOWERING
} weaponStatus_t;

typedef int ammo_t;
static const int AMMO_NUMTYPES = 16;

class idPlayer;

static const int LIGHTID_WORLD_MUZZLE_FLASH = 1;
static const int LIGHTID_VIEW_MUZZLE_FLASH = 100;

class idMoveableItem;

class idWeapon : public idAnimatedEntity {
public:
	CLASS_PROTOTYPE( idWeapon );

							idWeapon();
	virtual					~idWeapon();

	// Init
	void					Spawn( void );
	bool                    ShieldPistolAnchor( jointHandle_t joint, idVec3 &contact );
	void                    GuardedShotgunPose( const idDeclModelDef &rig, idJointMat *pose, int now, const idAnimBlend *clip ) const;
	idMat3                  WorldGripRotation( const idVec3 &wrist ) const;
	void                    ShieldShotgunWorldPose( idVec3 &wrist, idAngles &tilt, idVec3 &slide );
	void                    AlignLeftWorldModel( const idVec3 &rightWrist, const idMat3 &leftPalm );
	bool                    IsLeftGun() const { return spawnArgs.GetBool( "reprisal_dual_left" ); }
	void					SetOwner( idPlayer *owner );
	idPlayer*				GetOwner( void );
	virtual bool			ShouldConstructScriptObjectAtSpawn( void ) const;

	static void				CacheWeapon( const char *weaponName );

	// save games
	void					Save( idSaveGame *savefile ) const;					// archives object for save game file
	void					Restore( idRestoreGame *savefile );					// unarchives object from save game file

	// Weapon definition management
	void					Clear( void );
	void					GetWeaponDef( const char *objectname, int ammoinclip );
	bool					IsLinked( void );
	bool					IsWorldModelReady( void );

	// GUIs
	const char *			Icon( void ) const;
	void					UpdateGUI( void );

	virtual void			SetModel( const char *modelname );
	bool					GetGlobalJointTransform( bool viewModel, const jointHandle_t jointHandle, idVec3 &offset, idMat3 &axis, bool visualPose = true );
	void					SetPushVelocity( const idVec3 &pushVelocity );
	bool					UpdateSkin( void );

	// State control/player interface
	void					Think( void );
	void					Raise( void );
	void					PutAway( void );
	void					Reload( void );
	void					LowerWeapon( void );
	void					RaiseWeapon( void );
	void					HideWeapon( void );
	void					ShowWeapon( void );
	void					HideWorldModel( void );
	void					ShowWorldModel( void );
	void					OwnerDied( void );
	void					BeginAttack( void );
	void					DryFire( void );
	void                    QueueGaussFire();
	void                    RequestSpinMotor();
	bool					IsInspecting( void ) const;
	void					CancelInspection( void );
	bool					ClipTooLowToFire() const;
	bool					NeedsAutoReload() const;
	bool					StartPistolQuickDraw();
	void					EndAttack( void );
	bool					IsReady( void ) const;
	bool                    PlasmaCooling() const;
	bool					AxeSwingActive() const;
	bool					AxePowerInput( bool held, bool pressed, bool enabled, float available, float capacity, float &spent );
	void					CancelAxePower();
	bool					IsReloading( void ) const;
	bool                    MagazineReload() const;
	void                    TrackMagazineSwitch();
	void                    LastRoundCue();
	void                    BreechSmoke();
	bool					ReloadUsesOffhand() const;
	bool					ShotgunNeedsChamber() const;
	bool					NeedsSupportHand() const;
	bool					CanReloadBehindShield() const;
	bool					IsCyclingShotgun() const;
	bool					HasPreparedProjectile() const { return projectileEnt != NULL; }
	weaponStatus_t GetStatus() const { return status; }
	bool					IsHolstered( void ) const;
	bool					ShowCrosshair( void ) const;
	idEntity *				DropItem( const idVec3 &velocity, int activateDelay, int removeDelay, bool died );
	bool					CanDrop( void ) const;
	void					WeaponStolen( void );

	// Script state management
	virtual idThread *		ConstructScriptObject( void );
	virtual void			DeconstructScriptObject( void );
	void					SetState( const char *statename, int blendFrames );
	void					UpdateScript( void );
	const char				*SoulCubeChamberKey() const;
	bool					UpdateSoulCubeChamber();
	void					EnterCinematic( void );
	void					ExitCinematic( void );
	void					NetCatchup( void );

	// Visual presentation
	void					PresentWeapon( bool showViewModel );
	bool                    QueueSuctionThrow();
	bool                    LaunchRifleGrenade( int ammoIndex );
	void                    ShotgunAlternate();
	void                    PlaySlugSwitch();
	bool                    FirePhaseBeam( bool pressed );
	const idVec3 *          PhaseBeamContact() const;
	bool                    BeamActive() const { return phaseFrame >= 0; }
	void                    FinishPhaseFrame();
	void                    UpdateDoomstickHook( bool available );
	void                    PresentWeaponAttachment( const renderView_t &view );
	bool InterpolateCoopViewModel( renderEntity_t &pose, const renderView_t &view, float fraction, int poseTime );
	idVec3					DualDrawOffset( float blend ) const;
	idMat3					DualDrawTilt( float blend ) const;
	void					ApplyWeaponModuleModel();
	void                    ToggleTacticalLamp();
	bool                    LampCastsLight() const { return tacticalLight>=0; }
	void					RefreshMagazineCapacity();
	void					AlertMonsters( const renderLight_t& beam );
	int						GetZoomFov( void );
	void					GetWeaponAngleOffsets( int *average, float *scale, float *max );
	void					GetWeaponTimeOffsets( float *time, float *scale );
	bool					BloodSplat( float size );

	// Ammo
	static ammo_t			GetAmmoNumForName( const char *ammoname );
	static const char		*GetAmmoNameForNum( ammo_t ammonum );
	static const char		*GetAmmoPickupNameForNum( ammo_t ammonum );
	ammo_t					GetAmmoType( void ) const;
	int						AmmoAvailable( void ) const;
	int						AmmoInClip( void ) const;
	bool					IsBeltFed() const;
	int						RoundsReady() const;
	static void				SetAmmoCounter( idUserInterface *screen, int rounds, int low, bool show );
	bool                    PinShotReady() const;
	bool                    FirePinShot();
	int						FedRockets() const;
	bool					RocketFeedTrigger( bool held, bool wasHeld );
	void					CancelRocketFeed();
	void					ResetAmmoClip( void );
	int						ClipSize( void ) const;
	static bool				CanKeepRound( const char *type );
	int						MaxLoadedRounds() const;
	int						ReloadLimit() const;
	int						LowAmmo( void ) const;
	int						AmmoRequired( void ) const;

	virtual void			WriteToSnapshot( idBitMsgDelta &msg ) const;
	virtual void			ReadFromSnapshot( const idBitMsgDelta &msg );

	enum {
		EVENT_RELOAD = idEntity::EVENT_MAXEVENTS,
		EVENT_ENDRELOAD,
		EVENT_CHANGESKIN,
		EVENT_MAXEVENTS
	};
	virtual bool			ClientReceiveEvent( int event, int time, const idBitMsg &msg );

	virtual void			ClientPredictionThink( void );

private:
	idVec3                  dualViewOffset;
	void                    HotBarrel( bool visible );
	void                    ShotAcoustics();
	void					LoadMuzzleKick();
	const idDict *          InstalledTacticalLamp() const;
	void                    ClearWeaponAttachment();
	// Each attachment has a view and world representation. The last two pairs are the claw and cable.
	int                     attachmentModels[10] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
	int                     clusterBoreModel = -1;
	void                    DrawDoomstickHook( const renderEntity_t &dock, int index, const idDict &mount );
	void                    ClearHookView( int index );
	bool                    SlugSelected() const;
	bool                    HasSlugConverter() const;
	void                    ClearRocketQueue();
	void                    PoseRocketFeed();
	void                    ClearRocketPose();
	bool                    rocketFeedPosed = false;
	int                     guidanceModels[2] = { -1, -1 };
	void                    ClearGuidanceLaser();
	void                    DrawGuidanceLaser( const idDict &mount );
	// Render handles live in the current world only. The remaining cell time
	// lives on the owner so weapon changes and old save layouts are safe.
	int                     phaseFrame = -1;
	float                   phaseHatchBlend = 0.0f;
	void                    PosePhaseHatches( float blend );
	int                     phaseModels[4] = { -1, -1, -1, -1 };
	int                     phaseLights[2] = { -1, -1 };
	idVec3                  phaseEnd;
	void                    DrawPhaseBeam( const renderView_t &camera );
	// A partner's beam arrives in the snapshot of the weapon.
	bool                    coopBeam = false;
	void                    PresentPartnerBeam();
	void                    PresentDischarge( int mount );
	void                    BeginPlasmaVent();
	void                    PosePlasmaVent();
	void                    PresentPlasmaVent( bool visible );
	int                     plasmaSteam = -1;
	int                     dischargeArcs[4] = { -1, -1, -1, -1 };
	void                    StopPhaseBeam();
	bool                    PresentMount( const renderView_t &camera, const idDict *mount, bool lamp, int *handles );
	int                     tacticalLight = -1;
	bool					HasInstalledModule() const;
	void					OffsetModuleMuzzle( bool view, idVec3 &point );
	void					ClusterMuzzle( bool view, bool right, bool visual, idVec3 &point );
	// script control
	idScriptBool			WEAPON_ATTACK;
	idScriptBool			WEAPON_RELOAD;
	idScriptBool			WEAPON_NETRELOAD;
	idScriptBool			WEAPON_NETENDRELOAD;
	idScriptBool			WEAPON_NETFIRING;
	idScriptBool			WEAPON_RAISEWEAPON;
	idScriptBool			WEAPON_LOWERWEAPON;
	weaponStatus_t			status;
	enum quickDraw_t { QD_NONE, QD_ARMED, QD_LOWERING, QD_PISTOL_RAISE };
	quickDraw_t				quickDraw;
	idThread *				thread;
	idStr					state;
	idStr					idealState;
	int                     spinMotorRequestTime = -1;
	bool                    UpdateSpinMotor();
	int						animBlendFrames;
	int						animDoneTime;
	bool					isLinked;

	// precreated projectile
	idEntity				*projectileEnt;

	idPlayer *				owner;
	idEntityPtr<idAnimatedEntity>	worldModel;

	// hiding (for GUIs and NPCs)
	int						hideTime;
	float					hideDistance;
	int						hideStartTime;
	float					hideStart;
	float					hideEnd;
	float					hideOffset;
	bool					hide;
	bool					disabled;

	// berserk
	int						berserk;

	// these are the player render view parms, which include bobbing
	idVec3					playerViewOrigin;
	idMat3					playerViewAxis;

	// the view weapon render entity parms
	struct viewModelSample_t {
		int tick = -1;
		int time = 0;
		const idRenderModel *model = NULL;
		idVec3 origin = vec3_zero;
		idQuat rotation = idQuat( 0, 0, 0, 1 );
	} previousViewModel, currentViewModel;
	idJointMat *presentationJoints = NULL;
	int presentationJointCount = 0;
	int coopClipPredictionTime = -1;
	idVec3					viewWeaponOrigin;
	idMat3					viewWeaponAxis;

	// the muzzle bone's position, used for launching projectiles and trailing smoke
	idVec3					muzzleOrigin;
	idMat3					muzzleAxis;

	idVec3					pushVelocity;

	// weapon definition
	// we maintain local copies of the projectile and brass dictionaries so they
	// do not have to be copied across the DLL boundary when entities are spawned
	const idDeclEntityDef *	weaponDef;
	const idDeclEntityDef *	meleeDef;
	idDict					projectileDict;
	float					meleeDistance;
	idStr					meleeDefName;
	idDict					brassDict;
	int						brassDelay;
	idStr					icon;

	// view weapon gui light
	renderLight_t			guiLight;
	int						guiLightHandle;

	// muzzle flash
	renderLight_t			muzzleFlash;		// positioned on view weapon bone
	int						muzzleFlashHandle;

	renderLight_t			worldMuzzleFlash;	// positioned on world weapon bone
	int						worldMuzzleFlashHandle;

	idVec3					flashColor;
	int						muzzleFlashEnd;
	int						flashTime;
	bool					lightOn;
	bool					silent_fire;
	bool					allowDrop;

	// effects
	bool					hasBloodSplat;
	int                     traceLayers = 0, handLayers = 0, wearLayers = 0;
	int                     borePuff = -1;

	// weapon kick
	int						kick_endtime;
	int						muzzle_kick_time;
	int						muzzle_kick_maxtime;
	idAngles				muzzle_kick_angles;
	idVec3					muzzle_kick_offset;

	// ammo management
	ammo_t					ammoType;
	int						ammoRequired;		// amount of ammo to use each shot.  0 means weapon doesn't need ammo.
	int						clipSize;			// 0 means no reload
	int						ammoClip;
	int						lowAmmo;			// if ammo in clip hits this threshold, snd_
	bool					powerAmmo;			// true if the clip reduction is a factor of the power setting when
												// a projectile is launched
	// mp client
	bool					isFiring;

	// zoom
	int						zoomFov;			// variable zoom fov per weapon

	// joints from models
	void					ResolveViewJoints();
	void					PoseSupportArm( float withdrawal );
	jointHandle_t			supportArmJoint = INVALID_JOINT;
	float					lastArmWithdrawal = -1.0f;
	jointHandle_t			barrelJointView;
	jointHandle_t			flashJointView;
	jointHandle_t			ejectJointView;
	// Derived from the current view rig. Never serialized.
	const idDeclModelDef *shieldRestRig = NULL;
	idVec3 shieldRestPoint;
	jointHandle_t			guiLightJointView;
	jointHandle_t			ventLightJointView;

	jointHandle_t			flashJointWorld;
	jointHandle_t			barrelJointWorld;
	jointHandle_t			ejectJointWorld;

	// sound
	const idSoundShader *	sndHum;

	// new style muzzle smokes
	const idDeclParticle *	weaponSmoke;			// null if it doesn't smoke
	int						weaponSmokeStartTime;	// set to gameLocal.time every weapon fire
	bool					continuousSmoke;		// if smoke is continuous ( chainsaw )
	const idDeclParticle *  strikeSmoke;			// striking something in melee
	int						strikeSmokeStartTime;	// timing
	idVec3					strikePos;				// position of last melee strike
	idMat3					strikeAxis;				// axis of last melee strike
	int						nextStrikeFx;			// used for sound and decal ( may use for strike smoke too )

	// nozzle effects
	bool					nozzleFx;			// does this use nozzle effects ( parm5 at rest, parm6 firing )
										// this also assumes a nozzle light atm
	int						nozzleFxFade;		// time it takes to fade between the effects
	int						lastAttack;			// last time an attack occured
	renderLight_t			nozzleGlow;			// nozzle light
	int						nozzleGlowHandle;	// handle for nozzle light

	idVec3					nozzleGlowColor;	// color of the nozzle glow
	const idMaterial *		nozzleGlowShader;	// shader for glow light
	float					nozzleGlowRadius;	// radius of glow light

	// weighting for viewmodel angles
	int						weaponAngleOffsetAverages;
	float					weaponAngleOffsetScale;
	float					weaponAngleOffsetMax;
	float					weaponOffsetTime;
	float					weaponOffsetScale;

	// flashlight

	// Visual presentation
	void					InitWorldModel( const idDeclEntityDef *def );
	void					MuzzleFlashLight( void );
	void					MuzzleRise( idVec3 &origin, idMat3 &axis );
	void					UpdateNozzleFx( void );
	void					UpdateFlashPosition( void );

	//coop
	void					ClientsideFireProjectile(  int num_projectiles, float spread, float fuseOffset, float launchPower, float dmgPower, const idDict &projectileDef);

	// script events
	void					Event_Clear( void );
	void					Event_GetOwner( void );
	void					Event_WeaponState( const char *statename, int blendFrames );
	void					Event_SetWeaponStatus( float newStatus );
	void					Event_WeaponReady( void );
	void					Event_WeaponOutOfAmmo( void );
	void					Event_WeaponReloading( void );
	void					Event_WeaponHolstered( void );
	void					Event_WeaponRising( void );
	void					Event_WeaponLowering( void );
	void					Event_UseAmmo( int amount );
	void					Event_AddToClip( int amount );
	void					Event_AmmoInClip( void );
	void					Event_AmmoAvailable( void );
	void					Event_TotalAmmoCount( void );
	void					Event_ClipSize( void );
	void					Event_PlayAnim( int channel, const char *animname );
	void                    PlayWeaponAnim( int channel, const char *animname );
	void					Event_PlayCycle( int channel, const char *animname );
	void					Event_AnimDone( int channel, int blendFrames );
	void					Event_WeaponAnimFrame( int channel );
	void					Event_SetBlendFrames( int channel, int blendFrames );
	void					Event_GetBlendFrames( int channel );
	void					Event_Next( void );
	void					Event_SetSkin( const char *skinname );
	void					Event_Flashlight( int enable );
	void					Event_GetLightParm( int parmnum );
	void					Event_SetLightParm( int parmnum, float value );
	void					Event_SetLightParms( float parm0, float parm1, float parm2, float parm3 );
	void					Event_LaunchProjectiles( int num_projectiles, float spread, float fuseOffset, float launchPower, float dmgPower );
	void					Event_CreateProjectile( void );
	void					Event_EjectBrass( void );
	void					Event_Melee( void );
	bool					CleaveAxe( const idVec3 &start, float reach, int edge, float scale, const idEntity *primary, int from, int to );
	void					AdvanceAxe();
	void					LandPowerAxe();
	bool                    CutSawTarget( idEntity *target, const idDict *twin, const trace_t &contact );
	void					Event_GetWorldModel( void );
	void					Event_AllowDrop( int allow );
	void					Event_AutoReload( void );
	void					Event_NetReload( void );
	void					Event_IsInvisible( void );
	void					Event_NetEndReload( void );
};

ID_INLINE bool idWeapon::IsLinked( void ) {
	return isLinked;
}

ID_INLINE bool idWeapon::IsWorldModelReady( void ) {
	return ( worldModel.GetEntity() != NULL );
}

ID_INLINE idPlayer* idWeapon::GetOwner( void ) {
	return owner;
}

#endif /* !__GAME_WEAPON_H__ */
