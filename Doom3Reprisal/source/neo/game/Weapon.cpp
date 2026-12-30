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

#include "sys/platform.h"
#include "idlib/geometry/JointTransform.h"
#include "idlib/hashing/CRC32.h"
#include "framework/DeclEntityDef.h"
#include "framework/DeclSkin.h"
#include "framework/Session.h"
#include "renderer/ModelManager.h"

#include "gamesys/SysCvar.h"
#include "ai/AI.h"
#include "Player.h"
#include "Trigger.h"
#include "SmokeParticles.h"
#include "WorldSpawn.h"
#include "SpentCasings.h"

#include "Weapon.h"

extern bool IsDoom3DemoVersion(); // DG: hack to support the Demo version of Doom3

#include "CorpseGore.h"
#include "CoopScenery.h"

/***********************************************************************

  idWeapon

***********************************************************************/

//
// event defs
//
const idEventDef EV_Weapon_Clear( "<clear>" );
const idEventDef EV_Weapon_GetOwner( "getOwner", NULL, 'e' );
const idEventDef EV_Weapon_Next( "nextWeapon" );
const idEventDef EV_Weapon_State( "weaponState", "sd" );
const idEventDef EV_Weapon_UseAmmo( "useAmmo", "d" );
const idEventDef EV_Weapon_AddToClip( "addToClip", "d" );
const idEventDef EV_Weapon_AnimFrame( "weaponAnimFrame", "d", 'f' );
const idEventDef EV_Weapon_AmmoInClip( "ammoInClip", NULL, 'f' );
const idEventDef EV_Weapon_AmmoAvailable( "ammoAvailable", NULL, 'f' );
const idEventDef EV_Weapon_TotalAmmoCount( "totalAmmoCount", NULL, 'f' );
const idEventDef EV_Weapon_ClipSize( "clipSize", NULL, 'f' );
const idEventDef EV_Weapon_WeaponOutOfAmmo( "weaponOutOfAmmo" );
const idEventDef EV_Weapon_WeaponReady( "weaponReady" );
const idEventDef EV_Weapon_WeaponReloading( "weaponReloading" );
const idEventDef EV_Weapon_WeaponHolstered( "weaponHolstered" );
const idEventDef EV_Weapon_WeaponRising( "weaponRising" );
const idEventDef EV_Weapon_WeaponLowering( "weaponLowering" );
const idEventDef EV_Weapon_Flashlight( "flashlight", "d" );
const idEventDef EV_Weapon_LaunchProjectiles( "launchProjectiles", "dffff" );
const idEventDef EV_Weapon_CreateProjectile( "createProjectile", NULL, 'e' );
const idEventDef EV_Weapon_EjectBrass( "ejectBrass" );
const idEventDef EV_Weapon_Melee( "melee", NULL, 'd' );
const idEventDef EV_Weapon_GetWorldModel( "getWorldModel", NULL, 'e' );
const idEventDef EV_Weapon_AllowDrop( "allowDrop", "d" );
const idEventDef EV_Weapon_AutoReload( "autoReload", NULL, 'f' );
const idEventDef EV_Weapon_NetReload( "netReload" );
const idEventDef EV_Weapon_IsInvisible( "isInvisible", NULL, 'f' );
const idEventDef EV_Weapon_NetEndReload( "netEndReload" );

//
// class def
//
CLASS_DECLARATION( idAnimatedEntity, idWeapon )
	EVENT( EV_Weapon_Clear,						idWeapon::Event_Clear )
	EVENT( EV_Weapon_GetOwner,					idWeapon::Event_GetOwner )
	EVENT( EV_Weapon_State,						idWeapon::Event_WeaponState )
	EVENT( EV_Weapon_WeaponReady,				idWeapon::Event_WeaponReady )
	EVENT( EV_Weapon_WeaponOutOfAmmo,			idWeapon::Event_WeaponOutOfAmmo )
	EVENT( EV_Weapon_WeaponReloading,			idWeapon::Event_WeaponReloading )
	EVENT( EV_Weapon_WeaponHolstered,			idWeapon::Event_WeaponHolstered )
	EVENT( EV_Weapon_WeaponRising,				idWeapon::Event_WeaponRising )
	EVENT( EV_Weapon_WeaponLowering,			idWeapon::Event_WeaponLowering )
	EVENT( EV_Weapon_UseAmmo,					idWeapon::Event_UseAmmo )
	EVENT( EV_Weapon_AddToClip,					idWeapon::Event_AddToClip )
	EVENT( EV_Weapon_AnimFrame,               idWeapon::Event_WeaponAnimFrame )
	EVENT( EV_Weapon_AmmoInClip,				idWeapon::Event_AmmoInClip )
	EVENT( EV_Weapon_AmmoAvailable,				idWeapon::Event_AmmoAvailable )
	EVENT( EV_Weapon_TotalAmmoCount,			idWeapon::Event_TotalAmmoCount )
	EVENT( EV_Weapon_ClipSize,					idWeapon::Event_ClipSize )
	EVENT( AI_PlayAnim,							idWeapon::Event_PlayAnim )
	EVENT( AI_PlayCycle,						idWeapon::Event_PlayCycle )
	EVENT( AI_SetBlendFrames,					idWeapon::Event_SetBlendFrames )
	EVENT( AI_GetBlendFrames,					idWeapon::Event_GetBlendFrames )
	EVENT( AI_AnimDone,							idWeapon::Event_AnimDone )
	EVENT( EV_Weapon_Next,						idWeapon::Event_Next )
	EVENT( EV_SetSkin,							idWeapon::Event_SetSkin )
	EVENT( EV_Weapon_Flashlight,				idWeapon::Event_Flashlight )
	EVENT( EV_Light_GetLightParm,				idWeapon::Event_GetLightParm )
	EVENT( EV_Light_SetLightParm,				idWeapon::Event_SetLightParm )
	EVENT( EV_Light_SetLightParms,				idWeapon::Event_SetLightParms )
	EVENT( EV_Weapon_LaunchProjectiles,			idWeapon::Event_LaunchProjectiles )
	EVENT( EV_Weapon_CreateProjectile,			idWeapon::Event_CreateProjectile )
	EVENT( EV_Weapon_EjectBrass,				idWeapon::Event_EjectBrass )
	EVENT( EV_Weapon_Melee,						idWeapon::Event_Melee )
	EVENT( EV_Weapon_GetWorldModel,				idWeapon::Event_GetWorldModel )
	EVENT( EV_Weapon_AllowDrop,					idWeapon::Event_AllowDrop )
	EVENT( EV_Weapon_AutoReload,				idWeapon::Event_AutoReload )
	EVENT( EV_Weapon_NetReload,					idWeapon::Event_NetReload )
	EVENT( EV_Weapon_IsInvisible,				idWeapon::Event_IsInvisible )
	EVENT( EV_Weapon_NetEndReload,				idWeapon::Event_NetEndReload )
END_CLASS

/***********************************************************************

	init

***********************************************************************/

/*
================
idWeapon::idWeapon()
================
*/
idWeapon::idWeapon() {
	owner					= NULL;
	worldModel				= NULL;
	weaponDef				= NULL;
	thread					= NULL;

	memset( &guiLight, 0, sizeof( guiLight ) );
	memset( &muzzleFlash, 0, sizeof( muzzleFlash ) );
	memset( &worldMuzzleFlash, 0, sizeof( worldMuzzleFlash ) );
	memset( &nozzleGlow, 0, sizeof( nozzleGlow ) );

	muzzleFlashEnd			= 0;
	flashColor				= vec3_origin;
	muzzleFlashHandle		= -1;
	worldMuzzleFlashHandle	= -1;
	guiLightHandle			= -1;
	nozzleGlowHandle		= -1;
	modelDefHandle			= -1;

	berserk					= 2;
	brassDelay				= 0;

	allowDrop				= true;

	Clear();

	fl.networkSync = true;
	fl.coopNetworkSync = true;
}

/*
================
idWeapon::~idWeapon()
================
*/
idWeapon::~idWeapon() {
	Clear();
	delete worldModel.GetEntity();
}


/*
================
idWeapon::Spawn
================
*/
void idWeapon::Spawn( void ) {
	if ( !gameLocal.isClient ) {
		// setup the world model
		worldModel = static_cast< idAnimatedEntity * >( gameLocal.SpawnEntityType( idAnimatedEntity::Type, NULL ) );
		worldModel.GetEntity()->fl.networkSync = true;
		worldModel.GetEntity()->fl.coopNetworkSync = true;
		gameLocal.RegisterCoopEntity(worldModel.GetEntity()); //just lol
		worldModel.SetCoopId(gameLocal.GetCoopId(worldModel.GetEntity())); //Dirty dirty hack
	}

	if (gameLocal.mpGame.IsGametypeCoopBased())	{
		worldModel.forceCoopEntity = true; //evil stuff here
	}

	thread = new idThread();
	thread->ManualDelete();
	thread->ManualControl();
}

/*
================
idWeapon::SetOwner

Only called at player spawn time, not each weapon switch
================
*/
void idWeapon::SetOwner( idPlayer *_owner ) {

	assert( !owner );
	owner = _owner;
	SetName( va( IsLeftGun() ? "%s_leftweapon" : "%s_weapon", owner->name.c_str() ) );

	if ( worldModel.GetEntity() ) {
		worldModel.GetEntity()->SetName( va( IsLeftGun() ? "%s_leftweapon_worldmodel" : "%s_weapon_worldmodel", owner->name.c_str() ) );
	}
}

/*
================
idWeapon::ShouldConstructScriptObjectAtSpawn

Called during idEntity::Spawn to see if it should construct the script object or not.
Overridden by subclasses that need to spawn the script object themselves.
================
*/
bool idWeapon::ShouldConstructScriptObjectAtSpawn( void ) const {
	return false;
}

/*
================
idWeapon::CacheWeapon
================
*/
// Indexed by rounds left after a real shot. Each tail is a separate layer
// so optional weapon sounds and reload animations keep their own channels.
static const char *const machinegunTails[] = {
	"reprisal_machinegun_tail_last", "reprisal_machinegun_tail_two", "reprisal_machinegun_tail_three"
};

static const char *WeaponGuiName( const idDeclEntityDef *def ) {
	const char *gui = def->dict.GetString( "gui" );
	if ( !gameLocal.isMultiplayer && !idStr::Icmp( def->GetName(), "weapon_chaingun" ) &&
	     ( !idStr::Icmp( gui, "guis/weapons/remake_chaingun.gui" ) || !idStr::Icmp( gui, "guis/weapons/chaingun.gui" ) ) )
		return "guis/weapons/reprisal_chaingun_belt.gui";
	if ( CoopScenery::Gore() && !idStr::Icmp( def->GetName(), "weapon_plasmagun" ) && !idStr::Icmp( gui, "guis/weapons/plasmagun.gui" ) )
		return "guis/weapons/reprisal_plasmagun_charge.gui";
	return gui;
}

void idWeapon::CacheWeapon( const char *weaponName ) {
	const idDeclEntityDef *weaponDef;
	const char *brassDefName;
	const char *clipModelName;
	idTraceModel trm;
	const char *guiName;

	weaponDef = gameLocal.FindEntityDef( weaponName, false );
	if ( !weaponDef ) {
		return;
	}

	if ( !gameLocal.isMultiplayer && !idStr::Icmp( weaponName, "weapon_machinegun" ) ) {
		for ( const char *tail : machinegunTails ) declManager->FindSound( tail );
	}
	if ( !gameLocal.isMultiplayer && (!idStr::Icmp(weaponName,"weapon_pistol") || !idStr::Icmp(weaponName,"weapon_chaingun")) ) {
		static const char *const ambience[]={"reprisal_hard","reprisal_metal","reprisal_dull","reprisal_room","reprisal_hall","reprisal_outdoor"};
		for ( const char *sound : ambience )
			declManager->FindSound(sound);
		declManager->FindSkin("skins/reprisal/rotor");
		declManager->FindType(DECL_PARTICLE,"reprisal_barrel_ripple");
		declManager->FindType(DECL_PARTICLE,"reprisal_barrel_vapour");
	}
	if ( CoopScenery::Gore() && !idStr::Icmp(weaponName,"weapon_rocketlauncher") ) {
		declManager->FindSound( "reprisal_feeder_cycle" );
		declManager->FindSound( "reprisal_feeder_indicator" );
	}
	if ( CoopScenery::Gore() && !idStr::Icmp(weaponName,"weapon_shotgun") ) {
		gameLocal.FindEntityDefDict( "damage_reprisal_slug", false );
		declManager->FindSound( "reprisal_slug_select" );
		declManager->FindSound( "reprisal_buckshot_select" );
		renderModelManager->CheckModel( "models/reprisal/modules/shotgun_dragon_fitted.ase" );
	}
	if ( CoopScenery::Gore() && !idStr::Icmp(weaponName,"weapon_shotgun_double") ) {
		renderModelManager->CheckModel( "models/reprisal/modules/doomstick_winch.ase" );
		renderModelManager->CheckModel( "models/reprisal/modules/doomstick_claw.ase" );
		declManager->FindMaterial( "models/reprisal/modules/hook_wire" );
		declManager->FindType( DECL_PARTICLE, "reprisal_pinky_metal_hit", false );
		declManager->FindSound( "reprisal_hook_launch" );
		declManager->FindSound( "reprisal_hook_surface" );
		declManager->FindSound( "reprisal_hook_winch" );
		declManager->FindSound( "reprisal_hook_dock" );
	}

	// precache the brass collision model
	brassDefName = weaponDef->dict.GetString( "def_ejectBrass" );
	if ( brassDefName[0] ) {
		const idDeclEntityDef *brassDef = gameLocal.FindEntityDef( brassDefName, false );
		if ( brassDef ) {
			brassDef->dict.GetString( "clipmodel", "", &clipModelName );
			if ( !clipModelName[0] ) {
				clipModelName = brassDef->dict.GetString( "model" );		// use the visual model
			}
			// load the trace model
			collisionModelManager->TrmFromModel( clipModelName, trm );
		}
	}

	guiName = WeaponGuiName( weaponDef );
	if ( guiName[0] ) {
		uiManager->FindGui( guiName, true, false, true );
	}
}

/*
================
idWeapon::Save
================
*/
void idWeapon::Save( idSaveGame *savefile ) const {

	savefile->WriteInt( status );
	savefile->WriteObject( thread );
	savefile->WriteString( state );
	savefile->WriteString( idealState );
	savefile->WriteInt( animBlendFrames );
	savefile->WriteInt( animDoneTime );
	savefile->WriteInt( quickDraw );
	savefile->WriteBool( isLinked );

	savefile->WriteObject( owner );
	worldModel.Save( savefile );

	savefile->WriteInt( hideTime );
	savefile->WriteFloat( hideDistance );
	savefile->WriteInt( hideStartTime );
	savefile->WriteFloat( hideStart );
	savefile->WriteFloat( hideEnd );
	savefile->WriteFloat( hideOffset );
	savefile->WriteBool( hide );
	savefile->WriteBool( disabled );

	savefile->WriteInt( berserk );

	savefile->WriteVec3( playerViewOrigin );
	savefile->WriteMat3( playerViewAxis );

	savefile->WriteVec3( viewWeaponOrigin );
	savefile->WriteMat3( viewWeaponAxis );

	savefile->WriteVec3( muzzleOrigin );
	savefile->WriteMat3( muzzleAxis );

	savefile->WriteVec3( pushVelocity );

	savefile->WriteString( weaponDef->GetName() );
	savefile->WriteFloat( meleeDistance );
	savefile->WriteString( meleeDefName );
	savefile->WriteInt( brassDelay );
	savefile->WriteString( icon );

	savefile->WriteInt( guiLightHandle );
	savefile->WriteRenderLight( guiLight );

	savefile->WriteInt( muzzleFlashHandle );
	savefile->WriteRenderLight( muzzleFlash );

	savefile->WriteInt( worldMuzzleFlashHandle );
	savefile->WriteRenderLight( worldMuzzleFlash );

	savefile->WriteVec3( flashColor );
	savefile->WriteInt( muzzleFlashEnd );
	savefile->WriteInt( flashTime );

	savefile->WriteBool( lightOn );
	savefile->WriteBool( silent_fire );

	savefile->WriteInt( kick_endtime );
	savefile->WriteInt( muzzle_kick_time );
	savefile->WriteInt( muzzle_kick_maxtime );
	savefile->WriteAngles( muzzle_kick_angles );
	savefile->WriteVec3( muzzle_kick_offset );

	savefile->WriteInt( ammoType );
	savefile->WriteInt( ammoRequired );
	savefile->WriteInt( clipSize );
	savefile->WriteInt( ammoClip );
	savefile->WriteInt( lowAmmo );
	savefile->WriteBool( powerAmmo );

	// savegames <= 17
	savefile->WriteInt( 0 );

	savefile->WriteInt( zoomFov );

	savefile->WriteJoint( barrelJointView );
	savefile->WriteJoint( flashJointView );
	savefile->WriteJoint( ejectJointView );
	savefile->WriteJoint( guiLightJointView );
	savefile->WriteJoint( ventLightJointView );

	savefile->WriteJoint( flashJointWorld );
	savefile->WriteJoint( barrelJointWorld );
	savefile->WriteJoint( ejectJointWorld );

	savefile->WriteBool( hasBloodSplat );

	savefile->WriteSoundShader( sndHum );

	savefile->WriteParticle( weaponSmoke );
	savefile->WriteInt( weaponSmokeStartTime );
	savefile->WriteBool( continuousSmoke );
	savefile->WriteParticle( strikeSmoke );
	savefile->WriteInt( strikeSmokeStartTime );
	savefile->WriteVec3( strikePos );
	savefile->WriteMat3( strikeAxis );
	savefile->WriteInt( nextStrikeFx );

	savefile->WriteBool( nozzleFx );
	savefile->WriteInt( nozzleFxFade );

	savefile->WriteInt( lastAttack );

	savefile->WriteInt( nozzleGlowHandle );
	savefile->WriteRenderLight( nozzleGlow );

	savefile->WriteVec3( nozzleGlowColor );
	savefile->WriteMaterial( nozzleGlowShader );
	savefile->WriteFloat( nozzleGlowRadius );

	savefile->WriteInt( weaponAngleOffsetAverages );
	savefile->WriteFloat( weaponAngleOffsetScale );
	savefile->WriteFloat( weaponAngleOffsetMax );
	savefile->WriteFloat( weaponOffsetTime );
	savefile->WriteFloat( weaponOffsetScale );

	savefile->WriteBool( allowDrop );
	savefile->WriteObject( projectileEnt );

}

/*
================
idWeapon::Restore
================
*/
void idWeapon::Restore( idRestoreGame *savefile ) {

	savefile->ReadInt( (int &)status );
	savefile->ReadObject( reinterpret_cast<idClass *&>( thread ) );
	savefile->ReadString( state );
	savefile->ReadString( idealState );
	savefile->ReadInt( animBlendFrames );
	savefile->ReadInt( animDoneTime );
	int savedDraw = QD_NONE;
	if ( savefile->GetInternalSavegameVersion() >= 8 ) savefile->ReadInt( savedDraw );
	quickDraw = static_cast<quickDraw_t>( idMath::ClampInt( QD_NONE, QD_PISTOL_RAISE, savedDraw ) );
	savefile->ReadBool( isLinked );

	// Re-link script fields
	WEAPON_ATTACK.LinkTo(		scriptObject, "WEAPON_ATTACK" );
	WEAPON_RELOAD.LinkTo(		scriptObject, "WEAPON_RELOAD" );
	WEAPON_NETRELOAD.LinkTo(	scriptObject, "WEAPON_NETRELOAD" );
	WEAPON_NETENDRELOAD.LinkTo(	scriptObject, "WEAPON_NETENDRELOAD" );
	if (!IsDoom3DemoVersion()) // the demo assets don't support WEAPON_NETFIRING
		WEAPON_NETFIRING.LinkTo(	scriptObject, "WEAPON_NETFIRING" );
	WEAPON_RAISEWEAPON.LinkTo(	scriptObject, "WEAPON_RAISEWEAPON" );
	WEAPON_LOWERWEAPON.LinkTo(	scriptObject, "WEAPON_LOWERWEAPON" );

	savefile->ReadObject( reinterpret_cast<idClass *&>( owner ) );
	worldModel.Restore( savefile );

	savefile->ReadInt( hideTime );
	savefile->ReadFloat( hideDistance );
	savefile->ReadInt( hideStartTime );
	savefile->ReadFloat( hideStart );
	savefile->ReadFloat( hideEnd );
	savefile->ReadFloat( hideOffset );
	savefile->ReadBool( hide );
	savefile->ReadBool( disabled );

	savefile->ReadInt( berserk );

	savefile->ReadVec3( playerViewOrigin );
	savefile->ReadMat3( playerViewAxis );

	savefile->ReadVec3( viewWeaponOrigin );
	savefile->ReadMat3( viewWeaponAxis );

	savefile->ReadVec3( muzzleOrigin );
	savefile->ReadMat3( muzzleAxis );

	savefile->ReadVec3( pushVelocity );

	idStr objectname;
	savefile->ReadString( objectname );
	const bool missingDoomstick = savefile->omittedDoomstick.Active() && !objectname.Icmp( "weapon_shotgun_double" );
	// The player replaces the held weapon after all entities and its thread have been restored.
	weaponDef = gameLocal.FindEntityDef( missingDoomstick ? "weapon_fists" : objectname.c_str() );
	weaponDef->dict.GetVector( "dualViewOffset", "0 3.5 0", dualViewOffset );
	// Equipped weapons serialize their own copy of the definition for script queries.
	if ( !gameLocal.isMultiplayer && !objectname.Icmp( "weapon_chaingun" ) ) {
		spawnArgs.SetFloat( "roundsPerSecond", weaponDef->dict.GetFloat( "roundsPerSecond" ) );
		spawnArgs.SetFloat( "extraSpinUpSeconds", weaponDef->dict.GetFloat( "extraSpinUpSeconds" ) );
	}
	const bool pumpShotgun = !objectname.Icmp( "weapon_shotgun" );
	if ( pumpShotgun && spawnArgs.FindKey( "moduleOwnerKey" ) ) {
		static const char *const retiredKeys[] = { "moduleOwnerKey", "moduleViewModel", "moduleWorldModel",
			"moduleClipSize", "moduleReloadFunction", "moduleReloadScript" };
		for ( const char *key : retiredKeys ) spawnArgs.Delete( key );
	}
	const bool updateHandling = !gameLocal.isMultiplayer && weaponDef->dict.GetBool( "remakeWeaponTuning" );
	// A saved handling animation stores its playback rate independently of
	// inventory. Keep its current frame when retiring the old speed bonus.
	if ( !gameLocal.isMultiplayer && savefile->GetInternalSavegameVersion() < 8 &&
		 ( state == "Lower" || state == "Raise" || state == "Reload" ) ) {
		idAnimBlend *playing = animator.CurrentAnim( ANIMCHANNEL_ALL );
		if ( idMath::Fabs( playing->GetPlaybackRate() - 1.3f ) < 0.001f ) {
			playing->SetPlaybackRate( gameLocal.time, 1.0f );
			animDoneTime = playing->GetEndTime();
		}
	}
	if ( weaponDef->dict.FindKey( "roundsPerSecond" ) ) {
		const float rate = weaponDef->dict.GetFloat( "roundsPerSecond" );
		const bool changed = rate != spawnArgs.GetFloat( "roundsPerSecond" );
		spawnArgs.SetFloat( "roundsPerSecond", rate );
		// A saved firing loop holds the old rate in a script local until the next trigger pull.
		if ( (changed || savefile->GetInternalSavegameVersion() < 8) && state == "Fire" && idealState.IsEmpty() ) idealState = "Idle";
	}
	if ( !gameLocal.isMultiplayer && ( updateHandling || pumpShotgun || objectname.Icmp( "weapon_shotgun_double" ) == 0 ) ) {
		const float spread = !objectname.Icmp( "weapon_shotgun_double" ) ? 10.0f : weaponDef->dict.GetFloat( "spread" );
		spawnArgs.SetFloat( "spread", spread );
		// The original weapon scripts cache spread when equipped.
		float *cached = reinterpret_cast<float *>( scriptObject.GetVariable( "spread", ev_float ) );
		if ( cached ) *cached = spread;
	}
	if ( ( updateHandling || IsLeftGun() || objectname.Icmp( "weapon_plasmagun" ) == 0 ) && renderEntity.gui[0] ) {
		const char *guiName = WeaponGuiName( weaponDef );
		// Legacy saves can also restore the old shared GUI through another entity.
		if ( *guiName && ( idStr::Icmp( renderEntity.gui[0]->Name(), guiName ) || ( ( IsLeftGun() || gameLocal.gameType == GAME_COOP ) && !renderEntity.gui[0]->IsUniqued() ) ) ) {
			renderEntity.gui[0] = uiManager->FindGui( guiName, true, IsLeftGun() || gameLocal.gameType == GAME_COOP, !IsLeftGun() && gameLocal.gameType != GAME_COOP );
		}
	}
	meleeDef = gameLocal.FindEntityDef( weaponDef->dict.GetString( "def_melee" ), false );

	const idDeclEntityDef *projectileDef = gameLocal.FindEntityDef( weaponDef->dict.GetString( "def_projectile" ), false );
	if ( projectileDef ) {
		projectileDict = projectileDef->dict;
	} else {
		projectileDict.Clear();
	}

	const idDeclEntityDef *brassDef = gameLocal.FindEntityDef( weaponDef->dict.GetString( "def_ejectBrass" ), false );
	if ( brassDef ) {
		brassDict = brassDef->dict;
	} else {
		brassDict.Clear();
	}

	savefile->ReadFloat( meleeDistance );
	savefile->ReadString( meleeDefName );
	savefile->ReadInt( brassDelay );
	savefile->ReadString( icon );

	savefile->ReadInt( guiLightHandle );
	savefile->ReadRenderLight( guiLight );
	// DG: we need to get a fresh handle, otherwise this will be tied to a completely unrelated light!
	if ( guiLightHandle != -1 ) {
		guiLightHandle = gameRenderWorld->AddLightDef( &guiLight );
	}
	savefile->ReadInt( muzzleFlashHandle );
	savefile->ReadRenderLight( muzzleFlash );
	if ( muzzleFlashHandle != -1 ) { // DG: enforce getting fresh handle
		muzzleFlashHandle = gameRenderWorld->AddLightDef( &muzzleFlash );
	}

	savefile->ReadInt( worldMuzzleFlashHandle );
	savefile->ReadRenderLight( worldMuzzleFlash );
	if ( worldMuzzleFlashHandle != -1 ) { // DG: enforce getting fresh handle
		worldMuzzleFlashHandle = gameRenderWorld->AddLightDef( &worldMuzzleFlash );
	}

	savefile->ReadVec3( flashColor );
	savefile->ReadInt( muzzleFlashEnd );
	savefile->ReadInt( flashTime );
	if ( !gameLocal.isMultiplayer && weaponDef->dict.FindKey( "reprisal_muzzleSkin" ) ) {
		// An already-equipped chaingun in an older save still has its 250 ms light.
		const int shotTime = muzzleFlashEnd - flashTime;
		flashTime = SEC2MS( weaponDef->dict.GetFloat( "flashTime" ) );
		muzzleFlashEnd = shotTime + flashTime;
		flashColor = weaponDef->dict.GetVector( "flashColor" );
		const float radius = weaponDef->dict.GetFloat( "flashRadius" );
		muzzleFlash.lightRadius.Set( radius, radius, radius );
		worldMuzzleFlash.lightRadius = muzzleFlash.lightRadius;
		muzzleFlash.shader = declManager->FindMaterial( weaponDef->dict.GetString("mtr_flashShader") );
		worldMuzzleFlash.shader = muzzleFlash.shader;
		for ( int i = 0; i < 3; ++i ) muzzleFlash.shaderParms[i] = worldMuzzleFlash.shaderParms[i] = flashColor[i];
		if ( !renderEntity.customSkin ) PostEventMS( &EV_SetSkin, 0, "" );
	}

	savefile->ReadBool( lightOn );
	savefile->ReadBool( silent_fire );

	savefile->ReadInt( kick_endtime );
	savefile->ReadInt( muzzle_kick_time );
	savefile->ReadInt( muzzle_kick_maxtime );
	savefile->ReadAngles( muzzle_kick_angles );
	savefile->ReadVec3( muzzle_kick_offset );
	if ( updateHandling ) LoadMuzzleKick();

	savefile->ReadInt( (int &)ammoType );
	savefile->ReadInt( ammoRequired );
	savefile->ReadInt( clipSize );
	savefile->ReadInt( ammoClip );
	if ( !gameLocal.isMultiplayer && !objectname.Icmp( "weapon_chaingun" ) ) {
		// The inventory total already includes every round in a legacy drum.
		// Do not refund it or let a suspended reload add a second copy.
		const bool hadDrum = clipSize > 0;
		clipSize = ammoClip = 0;
		if ( isLinked ) {
			WEAPON_RELOAD = false;
			WEAPON_NETRELOAD = false;
			if ( state == "Reload" || idealState == "Reload" ) {
				idealState = "Idle";
				animBlendFrames = 0;
				const int idle = animator.GetAnim( "idle" );
				if ( idle ) animator.CycleAnim( ANIMCHANNEL_ALL, idle, gameLocal.time, 0 );
				animDoneTime = 0;
			} else if ( hadDrum && state == "Idle" && idealState.IsEmpty() ) {
				idealState = "Idle";
			}
		}
	} else if ( weaponDef->dict.FindKey( "fireFunction" ) && !weaponDef->dict.FindKey( "moduleClipSize" ) ) {
		// The Idle script caches the previous magazine size on its stack.
		const int capacity = gameLocal.isMultiplayer && weaponDef->dict.FindKey( "clipSizeMP" ) ?
			weaponDef->dict.GetInt( "clipSizeMP" ) : weaponDef->dict.GetInt( "clipSize" );
		if ( capacity != clipSize ) {
			clipSize = capacity;
			ammoClip = Min( ammoClip, clipSize );
			if ( idealState.IsEmpty() && ( state == "Idle" || state == "Fire" ) ) {
				idealState = "Idle";
			}
		}
	}
	// An older save made with a full magazine can have the old limit on
	// the idle script stack. Refresh it without interrupting an active reload.
	if ( isLinked && state == "Idle" && idealState.IsEmpty() && ammoClip == clipSize && MaxLoadedRounds() > clipSize ) {
		idealState = "Idle";
	}
	savefile->ReadInt( lowAmmo );
	savefile->ReadBool( powerAmmo );

	// savegame versions <= 17
	int foo;
	savefile->ReadInt( foo );

	savefile->ReadInt( zoomFov );

	savefile->ReadJoint( barrelJointView );
	savefile->ReadJoint( flashJointView );
	savefile->ReadJoint( ejectJointView );
	savefile->ReadJoint( guiLightJointView );
	savefile->ReadJoint( ventLightJointView );
	ResolveViewJoints();
	const char *oldShieldMesh = weaponDef->dict.GetString( "shieldViewModel" );
	if ( *oldShieldMesh && renderEntity.hModel && !idStr::Icmp( renderEntity.hModel->Name(), oldShieldMesh ) ) {
		renderEntity.hModel = animator.ModelHandle();
		UpdateVisuals();
	}
	const bool animatedView = animator.UsesReanimatedView();
	if ( animatedView != spawnArgs.GetBool( "remakeAnimatedView" ) ) {
		if ( animatedView ) spawnArgs.SetBool( "remakeAnimatedView", true );
		else spawnArgs.Delete( "remakeAnimatedView" );
		const idAnimBlend *playing = animator.CurrentAnim( ANIMCHANNEL_ALL );
		if ( playing->GetEndTime() > 0 ) animDoneTime = playing->GetEndTime();
	}

	if ( !animatedView ) CancelInspection();

	savefile->ReadJoint( flashJointWorld );
	savefile->ReadJoint( barrelJointWorld );
	savefile->ReadJoint( ejectJointWorld );

	savefile->ReadBool( hasBloodSplat );

	savefile->ReadSoundShader( sndHum );

	savefile->ReadParticle( weaponSmoke );
	savefile->ReadInt( weaponSmokeStartTime );
	savefile->ReadBool( continuousSmoke );
	savefile->ReadParticle( strikeSmoke );
	savefile->ReadInt( strikeSmokeStartTime );
	savefile->ReadVec3( strikePos );
	savefile->ReadMat3( strikeAxis );
	savefile->ReadInt( nextStrikeFx );

	savefile->ReadBool( nozzleFx );
	savefile->ReadInt( nozzleFxFade );

	savefile->ReadInt( lastAttack );

	savefile->ReadInt( nozzleGlowHandle );
	savefile->ReadRenderLight( nozzleGlow );
	if ( nozzleGlowHandle != -1 ) { // DG: enforce getting fresh handle
		nozzleGlowHandle = gameRenderWorld->AddLightDef( &nozzleGlow );
	}

	savefile->ReadVec3( nozzleGlowColor );
	savefile->ReadMaterial( nozzleGlowShader );
	savefile->ReadFloat( nozzleGlowRadius );

	savefile->ReadInt( weaponAngleOffsetAverages );
	savefile->ReadFloat( weaponAngleOffsetScale );
	savefile->ReadFloat( weaponAngleOffsetMax );
	savefile->ReadFloat( weaponOffsetTime );
	savefile->ReadFloat( weaponOffsetScale );

	savefile->ReadBool( allowDrop );
	savefile->ReadObject( reinterpret_cast<idClass *&>( projectileEnt ) );
	// A stored button state is not a new release. Returning the reservation
	// on load avoids an unintended volley before the player regains control.
	if ( weaponDef && !idStr::Icmp(weaponDef->GetName(),"weapon_rocketlauncher") ) {
		// Animator joint overrides are archived even though an interrupted feed is canceled.
		ClearRocketPose();
	}
	if ( spawnArgs.FindKey("reprisal_feed_start") ) {
		ClearRocketQueue();
		if ( WEAPON_ATTACK.IsLinked() ) WEAPON_ATTACK = false;
		if ( !idStr::Icmp(weaponDef->GetName(),"weapon_rocketlauncher") ) {
			PostEventMS( &EV_SetSkin, 0, va("skins/models/weapons/%drox.skin", idMath::ClampInt(0,clipSize,ammoClip)) );
		}
	}
}

/***********************************************************************

	Weapon definition management

***********************************************************************/

void idWeapon::ResolveViewJoints() {
	// The animator serializes joint overrides, but beam input is live. A save
	// taken during a burst must not leave the covers locked open on restore.
	if ( weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_bfg" ) ) PosePhaseHatches( 0.0f );
	barrelJointView = animator.GetJointHandle( "barrel" );
	flashJointView = animator.GetJointHandle( "flash" );
	ejectJointView = animator.GetJointHandle( "eject" );
	guiLightJointView = animator.GetJointHandle( "guiLight" );
	ventLightJointView = animator.GetJointHandle( "ventLight" );
	supportArmJoint = INVALID_JOINT;
	lastArmWithdrawal = -1.0f;
	if ( weaponDef && (weaponDef->dict.FindKey( "shieldSpread" ) || weaponDef->dict.FindKey("axeShieldReach") || SoulCubeChamberKey()) ) {
		supportArmJoint = animator.GetJointHandle( "Luparm" );
		if ( supportArmJoint == INVALID_JOINT ) supportArmJoint = animator.GetJointHandle( "Luparm1" );
		if ( supportArmJoint == INVALID_JOINT ) supportArmJoint = animator.GetJointHandle( "new_Luparm" );
	}
}

/*
================
idWeapon::Clear
================
*/
void idWeapon::Clear( void ) {
	Mem_Free16( presentationJoints );
	presentationJoints = NULL;
	presentationJointCount = 0;
	coopClipPredictionTime = -1;
	previousViewModel.tick = currentViewModel.tick = -1;
	borePuff=-1;
	traceLayers=handLayers=wearLayers=0;
	spawnArgs.Delete("reprisal_pin_cycle");
	shieldRestRig = NULL;
	ClearRocketQueue();
	spawnArgs.Delete( "reprisal_feed_hold_pose" );
	if ( rocketFeedPosed ) ClearRocketPose();
	spawnArgs.Delete( "reprisal_dragon_intent" );
	spawnArgs.Delete( "reprisal_flame_start" );
	spawnArgs.Delete( "reprisal_hook_start" );
	spawnArgs.Delete( "reprisal_hook_target" );
	spawnArgs.Delete( "reprisal_suction_intent" );
	spinMotorRequestTime = -1;
	spawnArgs.Delete( "reprisal_motor_phase" );
	spawnArgs.Delete( "reprisal_motor_next_shot" );
	spawnArgs.Delete("rp_cluster_right");
	spawnArgs.Delete("rp_cluster_flash");
	spawnArgs.Delete( "reprisal_gauss_queued" );
	spawnArgs.Delete( "reprisal_cannon_recoil" );
	spawnArgs.Delete("rp_plasma_burst");
	spawnArgs.Delete("rp_vent_until");
	spawnArgs.Delete("rp_vent_cue");
	spawnArgs.Delete( "reprisal_gauss_mute_plasma" );
	if ( worldModel.GetEntity() ) worldModel.GetEntity()->spawnArgs.Delete( "reprisal_gauss_mute_plasma" );
	ClearWeaponAttachment();
	idUserInterface *leftDisplay = IsLeftGun() ? renderEntity.gui[0] : NULL;
	spawnArgs.Delete( "reprisal_cube_recoil_end" );
	spawnArgs.Delete( "reprisal_cube_brass_due" );
	spawnArgs.Delete( "reprisal_cube_chamber_active" );
	spawnArgs.Delete( "reprisal_cube_chamber_requested" );
	spawnArgs.Delete( "reprisal_cube_reload_requested" );
	spawnArgs.Delete( "reprisal_cube_reloaded_shells" );
	supportArmJoint = INVALID_JOINT;
	lastArmWithdrawal = -1.0f;
	CancelInspection();
	CancelEvents( &EV_Weapon_Clear );

	DeconstructScriptObject();
	scriptObject.Free();

	WEAPON_ATTACK.Unlink();
	WEAPON_RELOAD.Unlink();
	WEAPON_NETRELOAD.Unlink();
	WEAPON_NETENDRELOAD.Unlink();
	if (WEAPON_NETFIRING.IsLinked())
		WEAPON_NETFIRING.Unlink();
	WEAPON_RAISEWEAPON.Unlink();
	WEAPON_LOWERWEAPON.Unlink();

	if ( muzzleFlashHandle != -1 ) {
		gameRenderWorld->FreeLightDef( muzzleFlashHandle );
		muzzleFlashHandle = -1;
	}
	if ( muzzleFlashHandle != -1 ) {
		gameRenderWorld->FreeLightDef( muzzleFlashHandle );
		muzzleFlashHandle = -1;
	}
	if ( worldMuzzleFlashHandle != -1 ) {
		gameRenderWorld->FreeLightDef( worldMuzzleFlashHandle );
		worldMuzzleFlashHandle = -1;
	}
	if ( guiLightHandle != -1 ) {
		gameRenderWorld->FreeLightDef( guiLightHandle );
		guiLightHandle = -1;
	}
	if ( nozzleGlowHandle != -1 ) {
		gameRenderWorld->FreeLightDef( nozzleGlowHandle );
		nozzleGlowHandle = -1;
	}

	memset( &renderEntity, 0, sizeof( renderEntity ) );
	renderEntity.entityNum	= entityNumber;

	renderEntity.noShadow		= true;
	renderEntity.noSelfShadow	= true;
	renderEntity.customSkin		= NULL;

	// set default shader parms
	renderEntity.shaderParms[ SHADERPARM_RED ]	= 1.0f;
	renderEntity.shaderParms[ SHADERPARM_GREEN ]= 1.0f;
	renderEntity.shaderParms[ SHADERPARM_BLUE ]	= 1.0f;
	renderEntity.shaderParms[3] = 1.0f;
	renderEntity.shaderParms[ SHADERPARM_TIMEOFFSET ] = 0.0f;
	renderEntity.shaderParms[5] = 0.0f;
	renderEntity.shaderParms[6] = 0.0f;
	renderEntity.shaderParms[7] = 0.0f;

	if ( refSound.referenceSound ) {
		refSound.referenceSound->Free( true );
	}
	memset( &refSound, 0, sizeof( refSound_t ) );

	// setting diversity to 0 results in no random sound.  -1 indicates random.
	refSound.diversity = -1.0f;

	if ( owner ) {
		// don't spatialize the weapon sounds
		refSound.listenerId = owner->GetListenerId();
	}

	// clear out the sounds from our spawnargs since we'll copy them from the weapon def
	const idKeyValue *kv = spawnArgs.MatchPrefix( "snd_" );
	while( kv ) {
		spawnArgs.Delete( kv->GetKey() );
		kv = spawnArgs.MatchPrefix( "snd_" );
	}

	hideTime		= 300;
	hideDistance	= -15.0f;
	hideStartTime	= gameLocal.time - hideTime;
	hideStart		= 0.0f;
	hideEnd			= 0.0f;
	hideOffset		= 0.0f;
	hide			= false;
	disabled		= false;

	weaponSmoke		= NULL;
	weaponSmokeStartTime = 0;
	continuousSmoke = false;
	strikeSmoke		= NULL;
	strikeSmokeStartTime = 0;
	strikePos.Zero();
	strikeAxis = mat3_identity;
	nextStrikeFx = 0;

	icon			= "";

	playerViewAxis.Identity();
	playerViewOrigin.Zero();
	viewWeaponAxis.Identity();
	viewWeaponOrigin.Zero();
	muzzleAxis.Identity();
	muzzleOrigin.Zero();
	pushVelocity.Zero();

	status			= WP_HOLSTERED;
	quickDraw		= QD_NONE;
	state			= "";
	idealState		= "";
	animBlendFrames	= 0;
	animDoneTime	= 0;

	projectileDict.Clear();
	meleeDef		= NULL;
	meleeDefName	= "";
	meleeDistance	= 0.0f;
	brassDict.Clear();

	flashTime		= 250;
	lightOn			= false;
	silent_fire		= false;

	ammoType		= 0;
	ammoRequired	= 0;
	ammoClip		= 0;
	clipSize		= 0;
	lowAmmo			= 0;
	powerAmmo		= false;

	kick_endtime		= 0;
	muzzle_kick_time	= 0;
	muzzle_kick_maxtime	= 0;
	muzzle_kick_angles.Zero();
	muzzle_kick_offset.Zero();

	zoomFov = 90;

	barrelJointView		= INVALID_JOINT;
	flashJointView		= INVALID_JOINT;
	ejectJointView		= INVALID_JOINT;
	guiLightJointView	= INVALID_JOINT;
	ventLightJointView	= INVALID_JOINT;

	barrelJointWorld	= INVALID_JOINT;
	flashJointWorld		= INVALID_JOINT;
	ejectJointWorld		= INVALID_JOINT;

	hasBloodSplat		= false;
	nozzleFx			= false;
	nozzleFxFade		= 1500;
	lastAttack			= 0;
	nozzleGlowHandle	= -1;
	nozzleGlowShader	= NULL;
	nozzleGlowRadius	= 10;
	nozzleGlowColor.Zero();

	weaponAngleOffsetAverages	= 0;
	weaponAngleOffsetScale		= 0.0f;
	weaponAngleOffsetMax		= 0.0f;
	weaponOffsetTime			= 0.0f;
	weaponOffsetScale			= 0.0f;

	allowDrop			= true;

	animator.ClearAllAnims( gameLocal.time, 0 );
	FreeModelDef();
	if ( leftDisplay && leftDisplay->IsUniqued() ) uiManager->DeAlloc( leftDisplay );

	sndHum				= NULL;

	isLinked			= false;
	projectileEnt		= NULL;

	isFiring			= false;
}

static void MirrorWeaponTransform( idVec3 &origin, idMat3 &axis ) {
	origin.y = -origin.y;
	for ( int i = 0; i < 3; ++i ) axis[i].y = -axis[i].y;
	axis[1] = -axis[1];
}

idMat3 idWeapon::WorldGripRotation( const idVec3 &wrist ) const {
	idAnimatedEntity *model = worldModel.GetEntity();
	if ( !model || !owner || !weaponDef ) return mat3_identity;
	idVec3 flash, socket, eject;
	idMat3 jointAxis, socketAxis;
	idAnimator *body = owner->GetAnimator(), *gun = model->GetAnimator();
	if ( !gun->GetJointTransform( flashJointWorld, gameLocal.time, flash, jointAxis ) ||
	     !body->GetJointTransform( body->GetJointHandle( weaponDef->dict.GetString( "joint_attach" ) ), gameLocal.time, socket, socketAxis ) ) return mat3_identity;
	const idVec3 toBarrel = socket + flash * socketAxis - wrist;
	if ( toBarrel.x <= 0.01f ) return mat3_identity;
	// Stock two-handed poses angle the gun across the chest. Keep both barrels clear and follow the player's aim.
	const float yaw = idMath::ClampFloat( -45.0f, 45.0f, -RAD2DEG( idMath::ATan( toBarrel.y, toBarrel.x ) ) );
	const idMat3 outward = idAngles( 0, yaw, 0 ).ToMat3();
	if ( !gun->GetJointTransform( ejectJointWorld, gameLocal.time, eject, jointAxis ) ) return outward;
	const idVec3 bore = (flash - eject) * socketAxis * outward;
	if ( bore.x <= 0.01f ) return outward;
	const float elevation = RAD2DEG( idMath::ATan( bore.z, bore.x ) );
	const float pitch = idMath::ClampFloat( -35.0f, 35.0f, elevation + owner->viewAngles.pitch + 5.0f );
	return outward * idAngles( pitch, 0, 0 ).ToMat3();
}

void idWeapon::AlignLeftWorldModel( const idVec3 &rightWrist, const idMat3 &leftPalm ) {
	idAnimatedEntity *model = worldModel.GetEntity();
	if ( !model || !weaponDef || !owner ) return;
	idAnimator *body = owner->GetAnimator();
	const jointHandle_t rightSocket = body->GetJointHandle( weaponDef->dict.GetString( "joint_attach" ) );
	idVec3 offset;
	idMat3 axis;
	if ( !body->GetJointTransform( rightSocket, gameLocal.time, offset, axis ) ) return;
	// Each stock gun (and any replacement) defines its own socket relative to the right grip.
	// Keep the left world model bound to its wrist, including when restoring an older save.
	offset -= rightWrist;
	MirrorWeaponTransform( offset, axis );
	const idMat3 toPalm = leftPalm.Transpose();
	model->GetPhysics()->SetOrigin( offset * toPalm );
	model->GetPhysics()->SetAxis( axis * toPalm );
	model->GetRenderEntity()->mirroredWeapon = true;
	model->UpdateVisuals();
}

/*
================
idWeapon::InitWorldModel
================
*/
void idWeapon::InitWorldModel( const idDeclEntityDef *def ) {
	idEntity *ent;

	ent = worldModel.GetEntity();

	assert( ent );
	assert( def );

	const char *model = def->dict.GetString( "model_world" );
	const char *attach = IsLeftGun() ? "Lhand" : def->dict.GetString( "joint_attach" );

	ent->SetSkin( NULL );
	if ( model[0] && attach[0] ) {
		ent->Show();
		ent->SetModel( model );
		if ( ent->GetAnimator()->ModelDef() ) {
			ent->SetSkin( ent->GetAnimator()->ModelDef()->GetDefaultSkin() );
		}
		ent->GetPhysics()->SetContents( 0 );
		ent->GetPhysics()->SetClipModel( NULL, 1.0f );
		ent->BindToJoint( owner, attach, true );
		ent->GetPhysics()->SetOrigin( vec3_origin );
		ent->GetPhysics()->SetAxis( mat3_identity );

		// supress model in player views, but allow it in mirrors and remote views
		renderEntity_t *worldModelRenderEntity = ent->GetRenderEntity();
		if ( worldModelRenderEntity ) {
			worldModelRenderEntity->suppressSurfaceInViewID = owner->entityNumber+1;
			worldModelRenderEntity->suppressShadowInViewID = owner->entityNumber+1;
			worldModelRenderEntity->suppressShadowInLightID = LIGHTID_VIEW_MUZZLE_FLASH + owner->entityNumber;
		}
	} else {
		ent->SetModel( "" );
		ent->Hide();
	}

	flashJointWorld = ent->GetAnimator()->GetJointHandle( "flash" );
	barrelJointWorld = ent->GetAnimator()->GetJointHandle( "muzzle" );
	ejectJointWorld = ent->GetAnimator()->GetJointHandle( "eject" );
}

void idWeapon::LoadMuzzleKick() {
	muzzle_kick_time = SEC2MS( weaponDef->dict.GetFloat( "muzzle_kick_time" ) );
	muzzle_kick_maxtime = SEC2MS( weaponDef->dict.GetFloat( "muzzle_kick_maxtime" ) );
	muzzle_kick_angles = weaponDef->dict.GetAngles( "muzzle_kick_angles" );
	muzzle_kick_offset = weaponDef->dict.GetVector( "muzzle_kick_offset" );
}

const idDict *idWeapon::InstalledTacticalLamp() const {
	if ( !weaponDef || !owner || ( gameLocal.isMultiplayer && gameLocal.gameType != GAME_COOP ) ) return NULL;
	const char *name = weaponDef->GetName();
	if ( !IsLeftGun() && !idStr::Icmp(name, "weapon_pistol") && owner->HasWeaponModule("reprisal_pistol_lamp_owned") )
		return gameLocal.FindEntityDefDict( "item_reprisal_pistol_lamp", false );
	if ( !idStr::Icmp(name, "weapon_reaper") )
		return gameLocal.FindEntityDefDict( "reprisal_reaper_lamp", false );
	if ( !idStr::Icmp(name, "weapon_machinegun") && owner->HasWeaponModule("reprisal_smg_lamp_owned") )
		return gameLocal.FindEntityDefDict( "item_reprisal_smg_lamp", false );
	return NULL;
}

bool idWeapon::QueueSuctionThrow() {
	if ( !CoopScenery::Gore() || !weaponDef || idStr::Icmp( weaponDef->GetName(), "weapon_handgrenade" ) ||
	     !owner->HasWeaponModule( "reprisal_grenade_suction_owned" ) || !IsReady() || state != "Idle" ||
	     !AmmoAvailable() || WEAPON_ATTACK || projectileEnt ) return false;
	spawnArgs.SetBool( "reprisal_suction_intent", true );
	return true;
}

void idWeapon::ToggleTacticalLamp() {
	const idDict *lamp = InstalledTacticalLamp();
	if ( !lamp || disabled || IsHidden() || IsHolstered() ) return;
	const char *key = lamp->GetString( "lamp_switch" );
	const bool on = !owner->spawnArgs.GetBool(key);
	owner->spawnArgs.SetBool( key, on );
	owner->StartSoundShader( declManager->FindSound(on ? "remake_lamp_on" : "remake_lamp_off"), SND_CHANNEL_ITEM, 0, gameLocal.isServer, NULL );
	owner->playerView.InvalidateTemporalHistory();
}

// The muzzle flash uses parm7 on the gun. Its independently powered lamp uses parm9.
static const int SMG_LAMP_SWITCH_PARM = 9;

// Paid time is the inventory. No second ammo pool and no script changes to
// weapon_bfg, so old saves keep their original charge and overcharge states.
static const int PHASE_CELL_MS = 3000;
static const int PHASE_TICK_MS = 100;

bool idWeapon::FirePhaseBeam( bool pressed ) {
	// Once per tick on a client. Repeated prediction must not burn the cell again.
	if ( gameLocal.isClient && !gameLocal.isNewFrame ) return phaseFrame >= 0;
	if ( !weaponDef || idStr::Icmp(weaponDef->GetName(),"weapon_bfg") || !owner ||
	     !owner->HasWeaponModule("reprisal_bfg_epd_owned") || !isLinked || !IsReady() ||
	     IsInspecting() || IsReloading() || WEAPON_LOWERWEAPON || WEAPON_ATTACK || WEAPON_RELOAD ||
	     state != "Idle" || !idealState.IsEmpty() || gameLocal.msec <= 0 ) return false;
	if ( phaseFrame == gameLocal.time ) return true;
	const idDict *module = gameLocal.FindEntityDefDict("item_reprisal_bfg_epd",false);
	if ( !module ) return false;
	int left = idMath::ClampInt(0,PHASE_CELL_MS,owner->spawnArgs.GetInt("reprisal_epd_ms"));
	const bool fresh = !left;
	if ( fresh ) {
		if ( ammoClip < 1 || !AmmoAvailable() ) {
			if ( AmmoAvailable() && ui_autoReload.GetBool() ) Reload();
			else if ( pressed ) DryFire();
			return false;
		}
		Event_UseAmmo(1);
		left = PHASE_CELL_MS;
		if ( CoopScenery::Host() ) owner->spawnArgs.SetInt("coop_epd_ms",left);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("EPD cell t=%d clip=%d total=%d\n",gameLocal.time,ammoClip,AmmoAvailable());
	}
	if ( phaseFrame < 0 || fresh ) {
		StartSoundShader(declManager->FindSound(module->GetString("snd_phase")),SND_CHANNEL_BODY3,0,false,NULL);
		gameLocal.AlertAI(owner);
	}
	if ( phaseFrame < 0 ) {
		spawnArgs.SetInt("reprisal_epd_start",gameLocal.time);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("EPD start t=%d left=%d\n",gameLocal.time,left);
	}
	phaseFrame = gameLocal.time;
	idVec3 eye;
	idMat3 axis;
	owner->GetViewPos(eye,axis);
	trace_t hit;
	gameLocal.clip.TracePoint(hit,eye,eye+axis[0]*module->GetFloat("beam_range","4096"),MASK_SHOT_RENDERMODEL,owner);
	phaseEnd = hit.endpos;
	if ( hit.fraction < 1.0f && gameLocal.world ) gameLocal.world->AddPhaseScorch( hit.c );

	// Use cell time for the damage clock as well. Rapid tapping cannot grant
	// extra ticks and the final sliver never spends another cell in advance.
	const int remaining = Max(0,left-gameLocal.msec);
	owner->spawnArgs.SetInt("reprisal_epd_ms",remaining);
	const int pulses = (left+PHASE_TICK_MS-1)/PHASE_TICK_MS - (remaining+PHASE_TICK_MS-1)/PHASE_TICK_MS;
	if ( !gameLocal.isClient && pulses > 0 && hit.fraction < 1.0f && hit.c.entityNum != ENTITYNUM_WORLD ) {
		idEntity *target = gameLocal.entities[hit.c.entityNum];
		corpseGore::HeatPhaseRemains(target);
		if ( target && target != owner && target->fl.takedamage ) {
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("EPD contact %s left=%d\n",target->GetName(),remaining);
			corpseGore::AreaImpact(target,eye,phaseEnd,corpseGore::BFG_BEAM_HIT,entityNumber,12.0f);
			// The player still earns the kill. The inflictor identifies the direct
			// beam separately from the tracking rays of a primary BFG orb.
			target->Damage(this,owner,axis[0],"damage_bfgFreq",module->GetFloat("beam_damage_scale","2.4")*pulses,CLIPMODEL_ID_TO_JOINT_HANDLE(hit.c.id));
		}
	}
	return true;
}

const idVec3 *idWeapon::PhaseBeamContact() const {
	return phaseFrame == gameLocal.time ? &phaseEnd : NULL;
}

void idWeapon::PosePhaseHatches( float blend ) {
	// Match the steady 45-degree pose of fire_begin on both Body children.
	// Move only the covers so idle sway, the display and primary fire stay independent.
	phaseHatchBlend = blend;
	const float roll = 45.0f * blend * blend * ( 3.0f - 2.0f * blend );
	for ( int i = 0; i < 2; ++i ) {
		const jointHandle_t joint = animator.GetJointHandle( i ? "RightHatch" : "LeftHatch" );
		if ( joint == INVALID_JOINT ) continue;
		if ( blend == 0.0f ) animator.ClearJoint( joint );
		else animator.SetJointAxis( joint, JOINTMOD_LOCAL, idAngles( 0, 0, i ? roll : -roll ).ToMat3() );
	}
}

void idWeapon::FinishPhaseFrame() {
	// This also catches PDA, weapon swaps, interrupted frames and saved audio
	// restored before the owner can issue its first input command.
	if ( gameLocal.isClient && ( !gameLocal.isNewFrame || !owner || owner->entityNumber != gameLocal.localClientNum ) ) return;
	if ( phaseFrame != gameLocal.time && (phaseFrame >= 0 || spawnArgs.FindKey("reprisal_epd_start")) ) StopPhaseBeam();
}

void idWeapon::StopPhaseBeam() {
	if ( phaseFrame < 0 && !spawnArgs.FindKey("reprisal_epd_start") ) return;
	StopSound(SND_CHANNEL_BODY3,false);
	for ( int &handle : phaseModels ) {
		if ( handle >= 0 ) gameRenderWorld->FreeEntityDef(handle);
		handle = -1;
	}
	for ( int &handle : phaseLights ) {
		if ( handle >= 0 ) gameRenderWorld->FreeLightDef(handle);
		handle = -1;
	}
	phaseFrame = -1;
	if ( owner && CoopScenery::Host() ) owner->spawnArgs.SetInt("coop_epd_ms",owner->spawnArgs.GetInt("reprisal_epd_ms"));
	spawnArgs.Delete("reprisal_epd_start");
	if ( g_debugDamage.GetBool() && owner ) gameLocal.Printf("EPD stop t=%d left=%d\n",gameLocal.time,owner->spawnArgs.GetInt("reprisal_epd_ms"));
}

void idWeapon::DrawPhaseBeam( const renderView_t &camera ) {
	// Alpha Labs 1 uses func_beam_1, ep_emitter1, ep_endEmitter and tbbeam.
	// Keep the room's authored material, tint and particle systems. Scale their
	// near-camera footprints down and reuse a fixed set of render handles.
	idVec3 muzzle;
	idMat3 barrel;
	if ( !GetGlobalJointTransform(true,barrelJointView,muzzle,barrel) )
		muzzle = camera.vieworg + camera.viewaxis[0]*28.0f - camera.viewaxis[2]*6.0f;
	const bool partner = gameLocal.isClient && owner->entityNumber != gameLocal.localClientNum;
	if ( partner && !GetGlobalJointTransform(false,barrelJointWorld,muzzle,barrel) ) muzzle = camera.vieworg + camera.viewaxis[0]*28.0f - camera.viewaxis[2]*14.0f;
	muzzle += camera.viewaxis[0]*(owner->HasWeaponModule("reprisal_bfg_dispersal_owned") ? 5.6f : 1.7f);
	const idVec3 dir = camera.viewaxis[0];
	const float distance = (phaseEnd-camera.vieworg)*dir;
	if ( distance < 35.0f ) muzzle = camera.vieworg + dir*Max(1.0f,distance*.50f) - camera.viewaxis[2]*1.8f;
	const idVec3 stop = phaseEnd - dir*1.25f;
	const float birth = -MS2SEC(spawnArgs.GetInt("reprisal_epd_start"));
	const char *const models[] = { "_beam", "swirlyball.prt", "swirlyballbig.prt", "swirlyball2.prt" };
	const float endScale = idMath::ClampFloat(.08f,.75f,distance/360.0f);
	for ( int i=0; i<4; ++i ) {
		renderEntity_t fx = {};
		fx.hModel = renderModelManager->FindModel(models[i]);
		fx.origin = i < 2 ? muzzle : stop;
		fx.axis = mat3_identity;
		fx.noShadow = true;
		fx.shaderParms[0] = .102f;
		fx.shaderParms[1] = 1.0f;
		fx.shaderParms[2] = .9843f;
		fx.shaderParms[3] = 1.0f;
		fx.shaderParms[SHADERPARM_TIMEOFFSET] = birth;
		if ( i == 0 ) {
			fx.customShader = declManager->FindMaterial("textures/particles/duffybolt_white");
			fx.shaderParms[SHADERPARM_BEAM_END_X] = stop.x;
			fx.shaderParms[SHADERPARM_BEAM_END_Y] = stop.y;
			fx.shaderParms[SHADERPARM_BEAM_END_Z] = stop.z;
			fx.shaderParms[SHADERPARM_BEAM_WIDTH] = 6.4f;
			fx.bounds.Zero();
			fx.bounds.AddPoint(stop-muzzle);
			fx.bounds.ExpandSelf(5.0f);
		} else {
			const float scale = i == 1 ? .16f : endScale;
			// Alpha Labs rotates each emitter's local Z onto the beam.
			fx.axis = idMat3(camera.viewaxis[1],camera.viewaxis[2],dir) * scale;
			fx.bounds = fx.hModel->Bounds(&fx);
		}
		if ( phaseModels[i] < 0 ) phaseModels[i] = gameRenderWorld->AddEntityDef(&fx);
		else gameRenderWorld->UpdateEntityDef(phaseModels[i],&fx);
	}
	for ( int i=0; i<2; ++i ) {
		if ( !g_muzzleFlash.GetBool() || (i && distance > 1500.0f) ) {
			if ( phaseLights[i] >= 0 ) gameRenderWorld->FreeLightDef(phaseLights[i]);
			phaseLights[i] = -1;
			continue;
		}
		renderLight_t light = {};
		light.pointLight = true;
		light.noShadows = true;
		light.axis = mat3_identity;
		light.origin = i ? stop-dir*2.0f : muzzle;
		light.lightRadius = idVec3(80,64,80)*(i ? 1.0f : .52f);
		light.shader = declManager->FindMaterial("lights/twopass");
		const float power = (i ? .68f : .38f) + .05f*idMath::Sin(gameLocal.time*.037f);
		light.shaderParms[0] = .1f*power;
		light.shaderParms[1] = power;
		light.shaderParms[2] = .98f*power;
		light.shaderParms[3] = 1;
		if ( phaseLights[i] < 0 ) phaseLights[i] = gameRenderWorld->AddLightDef(&light);
		else gameRenderWorld->UpdateLightDef(phaseLights[i],&light);
	}
}

void idWeapon::PresentPartnerBeam() {
	if ( !coopBeam || !weaponDef || idStr::Icmp(weaponDef->GetName(),"weapon_bfg") || owner->health <= 0 ) {
		coopBeam = false;
		StopPhaseBeam();
		return;
	}
	if ( phaseFrame < 0 ) {
		const idDict *module = gameLocal.FindEntityDefDict("item_reprisal_bfg_epd",false);
		spawnArgs.SetInt("reprisal_epd_start",gameLocal.time);
		if ( module ) StartSoundShader(declManager->FindSound(module->GetString("snd_phase")),SND_CHANNEL_BODY3,0,false,NULL);
	}
	phaseFrame = gameLocal.time;
	renderView_t from = {};
	from.vieworg = owner->GetEyePosition();
	idVec3 dir = phaseEnd - from.vieworg;
	if ( dir.Normalize() < 1.0f ) return;
	from.viewaxis = dir.ToMat3();
	DrawPhaseBeam(from);
	trace_t hit;
	gameLocal.clip.TracePoint(hit,phaseEnd-dir*12.0f,phaseEnd+dir*6.0f,MASK_SHOT_RENDERMODEL,owner);
	if ( hit.fraction < 1.0f && gameLocal.world ) gameLocal.world->AddPhaseScorch(hit.c);
}

void idWeapon::ClearGuidanceLaser() {
	for ( int &handle : guidanceModels ) {
		if ( handle >= 0 ) { gameRenderWorld->FreeEntityDef(handle); handle = -1; }
	}
}

void idWeapon::DrawGuidanceLaser( const idDict &mount ) {
	// One fixed, purely cosmetic beam per model. Never converge on an aim point.
	const idVec3 lens = mount.GetVector( "laser_socket" );
	const float length = mount.GetFloat( "laser_length", "256" );
	for ( int i = 0; i < 2; ++i ) {
		int &handle = guidanceModels[i];
		const renderEntity_t *housing = attachmentModels[i] >= 0 ?
			gameRenderWorld->GetRenderEntity( attachmentModels[i] ) : NULL;
		if ( !housing ) {
			if ( handle >= 0 ) gameRenderWorld->FreeEntityDef( handle );
			handle = -1;
			continue;
		}
		renderEntity_t fx = {};
		fx.axis.Identity();
		fx.noShadow = fx.noSelfShadow = true;
		fx.origin = housing->origin + lens * housing->axis;
		const idVec3 end = fx.origin + housing->axis[0] * length;
		fx.hModel = renderModelManager->FindModel( "_beam" );
		fx.customShader = declManager->FindMaterial( "fx/reprisal_guidance_laser" );
		fx.allowSurfaceInViewID = housing->allowSurfaceInViewID;
		fx.suppressSurfaceInViewID = housing->suppressSurfaceInViewID;
		fx.shaderParms[0] = fx.shaderParms[3] = 1.0f;
		fx.shaderParms[1] = 0.02f;
		fx.shaderParms[2] = 0.012f;
		fx.shaderParms[SHADERPARM_BEAM_END_X] = end.x;
		fx.shaderParms[SHADERPARM_BEAM_END_Y] = end.y;
		fx.shaderParms[SHADERPARM_BEAM_END_Z] = end.z;
		fx.shaderParms[SHADERPARM_BEAM_WIDTH] = 0.155f;
		fx.bounds.Zero();
		fx.bounds.AddPoint( end - fx.origin );
		fx.bounds.ExpandSelf( 0.5f );
		if ( handle < 0 ) handle = gameRenderWorld->AddEntityDef( &fx );
		else gameRenderWorld->UpdateEntityDef( handle, &fx );
	}
}

// The first-person spinner is open at its muzzle. Only its external
// instance needs the recessed end face. Read the same evaluated joint
// that drives the rotating tubes, including during a weapon inspection.
static void PresentClusterBores( const idDict *mount, int rotorHandle, int &handle ) {
	const renderEntity_t *rotor = mount && rotorHandle >= 0 ? gameRenderWorld->GetRenderEntity( rotorHandle ) : NULL;
	const jointHandle_t axle = rotor && rotor->hModel ? rotor->hModel->GetJointHandle( "spinner" ) : INVALID_JOINT;
	const char *name = mount ? mount->GetString( "model_world_bores" ) : "";
	if ( !rotor || axle == INVALID_JOINT || !rotor->joints || axle >= rotor->numJoints || !*name ) {
		if ( handle >= 0 ) { gameRenderWorld->FreeEntityDef( handle ); handle = -1; }
		return;
	}
	const idJointMat &bone = rotor->joints[axle];
	renderEntity_t face = {};
	face.origin = rotor->origin + bone.ToVec3() * rotor->axis;
	face.axis = bone.ToMat3() * rotor->axis;
	face.suppressSurfaceInViewID = rotor->suppressSurfaceInViewID;
	face.allowSurfaceInViewID = rotor->allowSurfaceInViewID;
	face.noShadow = true;
	face.hModel = renderModelManager->FindModel( name );
	face.bounds = face.hModel->Bounds();
	face.shaderParms[0] = face.shaderParms[1] = face.shaderParms[2] = face.shaderParms[3] = 1.0f;
	const renderEntity_t *prev = handle >= 0 ? gameRenderWorld->GetRenderEntity( handle ) : NULL;
	if ( !prev ) handle = gameRenderWorld->AddEntityDef( &face );
	else if ( prev->origin != face.origin || prev->axis != face.axis || prev->hModel != face.hModel ||
	          prev->suppressSurfaceInViewID != face.suppressSurfaceInViewID || prev->allowSurfaceInViewID != face.allowSurfaceInViewID )
		gameRenderWorld->UpdateEntityDef( handle, &face );
}

#include "PlasmaVent.inl"

void idWeapon::ClearWeaponAttachment() {
	if ( plasmaSteam >= 0 ) PresentPlasmaVent(false);
	if ( clusterBoreModel >= 0 ) { gameRenderWorld->FreeEntityDef( clusterBoreModel ); clusterBoreModel = -1; }
	ClearGuidanceLaser();
	StopPhaseBeam();
	if ( phaseHatchBlend > 0.0f ) PosePhaseHatches( 0.0f );
	PresentDischarge(-1);
	for ( int &handle : attachmentModels ) {
		if ( handle >= 0 ) { gameRenderWorld->FreeEntityDef(handle); handle = -1; }
	}
	if ( tacticalLight >= 0 ) { gameRenderWorld->FreeLightDef(tacticalLight); tacticalLight = -1; }
}

void idWeapon::PresentDischarge( int mount ) {
	const int start=spawnArgs.GetInt("reprisal_cannon_recoil","-1");
	const int age=start<0 ? 320 : gameLocal.time-start;
	const renderEntity_t *fit=mount>=0 && age>=0 && age<312 && !g_skipFX.GetBool() ?
		gameRenderWorld->GetRenderEntity(mount) : NULL;
	// Each spark connects the top contact on the extension to its own rail.
	// The mount already includes recoil, view bob and the current arm rig.
	const int count=fit ? (GorePressure()>=2 || age>225 ? 2 : 4) : 0;
	for (int i=0;i<4;i++) {
		int &h=dischargeArcs[i];
		if (i>=count) {
			if (h>=0) { gameRenderWorld->FreeEntityDef(h); h=-1; }
			continue;
		}
		const float wave=idMath::Sin(float(age/26)*4.37f+(i/2)*1.83f);
		const idVec3 contact=i<2 ? idVec3(2.56f,.91f,5.20f) : idVec3(.45f,-.87f,5.25f);
		const idVec3 rail=i<2 ? idVec3(-5.4f,1.73f,4.27f) : idVec3(-4.3f,-1.23f,4.32f);
		const idVec3 crest=(contact+rail)*.5f+idVec3(wave*.65f,i<2?1.15f+.56f*wave:-.48f,1.83f+.72f*wave);
		const idVec3 a=i&1 ? crest : contact;
		const idVec3 b=i&1 ? rail : crest;
		renderEntity_t fx={};
		fx.hModel=renderModelManager->FindModel("_beam");
		fx.customShader=declManager->FindMaterial("textures/particles/duffybolt_white");
		fx.allowSurfaceInViewID=owner->entityNumber+1;
		fx.weaponDepthHack=true; fx.noShadow=true;
		fx.origin=fit->origin+a*fit->axis;
		fx.axis=mat3_identity;
		const idVec3 end=fit->origin+b*fit->axis;
		const float glow=(1.f-Square(age/312.f))*(.86f+.14f*wave);
		fx.shaderParms[0]=.40f*glow; fx.shaderParms[1]=.82f*glow;
		fx.shaderParms[2]=glow; fx.shaderParms[3]=1;
		fx.shaderParms[SHADERPARM_TIMEOFFSET]=-MS2SEC(start)+i*.23f;
		fx.shaderParms[SHADERPARM_BEAM_END_X]=end.x;
		fx.shaderParms[SHADERPARM_BEAM_END_Y]=end.y;
		fx.shaderParms[SHADERPARM_BEAM_END_Z]=end.z;
		fx.shaderParms[SHADERPARM_BEAM_WIDTH]=.54f+1.18f*glow;
		fx.bounds.Zero(); fx.bounds.AddPoint(end-fx.origin); fx.bounds.ExpandSelf(1);
		if (h<0) h=gameRenderWorld->AddEntityDef(&fx); else gameRenderWorld->UpdateEntityDef(h,&fx);
	}
}

void idWeapon::PresentWeaponAttachment( const renderView_t &camera ) {
	const idDict *lamp = InstalledTacticalLamp();
	const idDict *mount = lamp;
	if ( !mount && weaponDef && owner && CoopScenery::Gore() ) {
		const char *name = weaponDef->GetName();
		const char *item = NULL;
		if ( !idStr::Icmp( name, "weapon_plasmagun" ) && owner->HasWeaponModule( "reprisal_plasma_ricochet_owned" ) ) item = "item_reprisal_plasma_ricochet";
		else if ( !idStr::Icmp( name, "weapon_shotgun" ) && owner->HasWeaponModule( "reprisal_shotgun_piercing_owned" ) ) item = "item_reprisal_shotgun_piercing";
		else if ( !idStr::Icmp( name, "weapon_rocketlauncher" ) && owner->HasWeaponModule( "reprisal_rocket_guidance_owned" ) ) item = "item_reprisal_rocket_guidance";
		else if ( !idStr::Icmp( name, "weapon_shotgun_double" ) && owner->HasWeaponModule( "reprisal_doomstick_brake_owned" ) ) item = "item_reprisal_doomstick_brake";
		else if ( !idStr::Icmp( name, "weapon_chaingun" ) && owner->HasWeaponModule( "reprisal_spin_motor_owned" ) ) item = "item_reprisal_spin_motor";
		else if ( !idStr::Icmp( name, "weapon_bfg" ) && owner->HasWeaponModule( "reprisal_bfg_dispersal_owned" ) ) item = "item_reprisal_bfg_dispersal";
		else if ( !idStr::Icmp( name, "weapon_chainsaw" ) && owner->HasWeaponModule( "reprisal_twin_chain_owned" ) ) item = "item_reprisal_twin_chain";
		if ( item ) mount = gameLocal.FindEntityDefDict( item, false );
	}
	if ( !owner || IsHidden() || disabled || owner->health <= 0 || owner->IsHidden() ||
	     IsHolstered() || gameLocal.inCinematic || owner->GetPrivateCameraView() ) {
		ClearWeaponAttachment();
		return;
	}
	if ( plasmaSteam >= 0 || spawnArgs.FindKey("rp_vent_until") ) PresentPlasmaVent(PlasmaCooling());
	const idDict *secondary = NULL;
	if ( CoopScenery::Gore() && weaponDef && !idStr::Icmp(weaponDef->GetName(),"weapon_bfg") &&
	     owner->HasWeaponModule("reprisal_bfg_epd_owned") ) {
		secondary = gameLocal.FindEntityDefDict( "item_reprisal_bfg_epd", false );
		if ( phaseFrame >= 0 ) DrawPhaseBeam( camera );
	}
	if ( CoopScenery::Gore() && weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_plasmagun" ) &&
	     owner->HasWeaponModule( "reprisal_plasma_gauss_owned" ) )
		secondary = gameLocal.FindEntityDefDict( "item_reprisal_plasma_gauss", false );
	else if ( CoopScenery::Gore() && weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" ) &&
	          owner->HasWeaponModule( "reprisal_shotgun_optic_owned" ) )
		secondary = gameLocal.FindEntityDefDict( "item_reprisal_shotgun_optic", false );
	else if ( CoopScenery::Gore() && weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_rocketlauncher" ) &&
	          owner->HasWeaponModule( "reprisal_rocket_feeder_owned" ) )
		secondary = gameLocal.FindEntityDefDict( "item_reprisal_rocket_feeder", false );
	const bool cluster = weaponDef && !idStr::Icmp(weaponDef->GetName(),"weapon_chaingun") && owner->HasWeaponModule("reprisal_cluster_owned");
	if ( cluster ) secondary=gameLocal.FindEntityDefDict("item_reprisal_barrel_cluster",false);
	const bool beamPlaced = PresentMount( camera, mount, lamp != NULL, attachmentModels );
	if ( mount && mount->FindKey("laser_socket") && IsReady() && !ReloadUsesOffhand() && !IsInspecting() &&
	     isLinked && !WEAPON_LOWERWEAPON ) DrawGuidanceLaser( *mount );
	else if ( guidanceModels[0] >= 0 || guidanceModels[1] >= 0 ) ClearGuidanceLaser();
	PresentMount( camera, secondary, false, attachmentModels + 2 );
	if (dischargeArcs[0]>=0 || spawnArgs.FindKey("reprisal_cannon_recoil"))
		PresentDischarge(secondary && !idStr::Icmp(weaponDef->GetName(),"weapon_plasmagun") ? attachmentModels[2] : -1);
	if ( cluster || clusterBoreModel >= 0 ) PresentClusterBores( cluster ? secondary : NULL, attachmentModels[3], clusterBoreModel );
	const idDict *extra = NULL;
	if ( CoopScenery::Gore() && weaponDef ) {
		if ( !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun_double" ) && owner->HasWeaponModule("reprisal_doomstick_hook_owned") )
			extra = gameLocal.FindEntityDefDict( "item_reprisal_doomstick_hook", false );
		else if ( !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" ) && owner->HasWeaponModule("reprisal_shotgun_dragon_owned") )
			extra = gameLocal.FindEntityDefDict( "item_reprisal_shotgun_dragon", false );
	}
	if ( cluster ) extra=gameLocal.FindEntityDefDict("reprisal_cluster_cradle",false);
	PresentMount( camera, extra, false, attachmentModels + 4 );
	for ( int i = 0; i < 2; ++i ) {
		if ( !extra || !extra->FindKey("model_claw") || attachmentModels[4+i] < 0 ) ClearHookView( i );
	}
	if ( !beamPlaced && tacticalLight >= 0 ) { gameRenderWorld->FreeLightDef(tacticalLight); tacticalLight = -1; }
}

bool idWeapon::PresentMount( const renderView_t &camera, const idDict *mount, bool lamp, int *handles ) {
	if ( !mount ) {
		for ( int i = 0; i < 2; ++i ) {
			if ( handles[i] >= 0 ) { gameRenderWorld->FreeEntityDef( handles[i] ); handles[i] = -1; }
		}
		return false;
	}
	const bool powered = lamp && owner->spawnArgs.GetBool( mount->GetString("lamp_switch") ) && owner->WeaponLightPowered();
	// Both SMG switches follow the same circuit. Hand the projector to the left gun while the right is stowed for its reload.
	const bool projectLight = powered && ( IsLeftGun() == owner->DualReloadHand( true ) );
	const bool useWorld = camera.viewID != owner->entityNumber + 1 || pm_thirdPerson.GetBool();
	bool beamPlaced = false;
	for ( int i = 0; i < 2; ++i ) {
		const bool view = i == 0;
		idAnimatedEntity *gun = view ? this : worldModel.GetEntity();
		const renderEntity_t *pose = gun && !gun->IsHidden() && gun->GetModelDefHandle() >= 0 ?
			gameRenderWorld->GetRenderEntity( gun->GetModelDefHandle() ) : NULL;
		const jointHandle_t joint = pose && pose->hModel ? pose->hModel->GetJointHandle(
			mount->GetString( lamp ? ( view ? "lamp_view_joint" : "lamp_world_joint" ) : ( view ? "mount_view_joint" : "mount_world_joint" ) ) ) : INVALID_JOINT;
		if ( !pose || !pose->joints || joint == INVALID_JOINT || joint >= pose->numJoints ) {
			if ( handles[i] >= 0 ) { gameRenderWorld->FreeEntityDef(handles[i]); handles[i] = -1; }
			continue;
		}
		const char *combined = lamp ? mount->GetString( view ? "lamp_view_model" : "lamp_world_model" ) : "";
		// Both Reaper variants contain the lamp. An embedded-only lamp has
		// no separate housing model and only needs the projection transform.
		const bool integrated = lamp && ((*combined && !idStr::Icmp(pose->hModel->Name(),combined)) ||
			!mount->GetString("model")[0]);
		if ( integrated ) {
			if ( handles[i] >= 0 ) { gameRenderWorld->FreeEntityDef( handles[i] ); handles[i] = -1; }
			if ( gun->GetRenderEntity()->shaderParms[SMG_LAMP_SWITCH_PARM] != float( powered ) )
				gun->SetShaderParm( SMG_LAMP_SWITCH_PARM, float( powered ) );
			if ( !projectLight || view == useWorld ) continue;
		}
		// The renderer draws this pose after camera interpolation, dual draw, throw and kick offsets.
		// Finish any deferred skeletal evaluation before reading its actual joint palette.
		gun->GetAnimator()->CreateFrame( gameLocal.time, false );
		const idJointMat &bone = pose->joints[joint];
		const idMat3 boneAxis = bone.ToMat3();
		renderEntity_t housing = {};
		// View and world add-ons can override their own mount independently.
		const idDict *fit = mount;
		const char *profile = mount->GetString( view ? "mount_view_profile" : "mount_world_profile" );
		if ( *profile ) {
		    const idDict *overrideFit = gameLocal.FindEntityDefDict( profile, false );
		    if ( overrideFit ) fit = overrideFit;
		}
		const idMat3 orientation = lamp ?
			fit->GetMatrix( view ? "lamp_view_axis" : "lamp_world_axis", "1 0 0 0 0 -1 0 1 0" ) :
			fit->GetMatrix( view ? "mount_view_axis" : "mount_world_axis" );
		const char *offset = lamp ? ( view ? "lamp_view_offset" : "lamp_world_offset" ) :
		                            ( view ? "mount_view_offset" : "mount_world_offset" );
		idMat3 localAxis = orientation * boneAxis;
		const bool rotor=mount->GetBool("cluster_rotor");
		idVec3 localOrigin = bone.ToVec3() + fit->GetVector( offset ) * boneAxis;
		// Keep the module on the fixed receiver when the optional arm rig has a different sweep.
		const char *variant = view ? mount->GetString("mount_view_variant_joint") : "";
		if ( *variant && pose->hModel->GetJointHandle(variant) != INVALID_JOINT )
			localOrigin += mount->GetVector("mount_view_variant_shift") * localAxis;
		// MD5 reflects the left gun's vertices in model space after skinning.
		if ( pose->mirroredWeapon ) MirrorWeaponTransform( localOrigin, localAxis );
		housing.axis = localAxis * pose->axis;
		housing.origin = pose->origin + localOrigin * pose->axis;
		if ( !integrated ) {
			if ( rotor ) {
				// Instance only the active MD5's spinner and flash surfaces. Both
				// bearings share one animated palette, including custom reload poses.
				// The world gun combines receiver and drum in one material, so
				// attach the same isolated rotor to its receiver in world space.
				idRenderModel *source=renderEntity.hModel;
				const jointHandle_t axle=source ? source->GetJointHandle("spinner") : INVALID_JOINT;
				const jointHandle_t support=source ? source->GetJointHandle(fit->GetString("mount_view_joint")) : INVALID_JOINT;
				if ( renderEntity.joints && axle>=0 && axle<renderEntity.numJoints &&
				     support>=0 && support<renderEntity.numJoints && source->NumJoints()==renderEntity.numJoints ) {
					const idMat3 local=fit->GetMatrix("mount_view_axis") * renderEntity.joints[support].ToMat3();
					housing.axis=local.Transpose()*housing.axis;
					housing.origin-=renderEntity.joints[axle].ToVec3()*housing.axis;
					housing.hModel=source;
					housing.joints=renderEntity.joints;
					housing.numJoints=renderEntity.numJoints;
					housing.customSkin=declManager->FindSkin(mount->GetString("rotor_skin"),false);
					if ( !housing.customSkin ) housing.hModel=NULL;
					if ( !view ) housing.shaderParms[SHADERPARM_MD5_SKINSCALE]=mount->GetFloat("world_rotor_scale","0.85");
				}
			} else {
				const char *model = mount->GetString( lamp ? "model" : "model_fitted" );
				if ( !view && !lamp ) model = mount->GetString( "model_fitted_world", model );
				housing.hModel = *model ? renderModelManager->FindModel( model ) : NULL;
			}
			if ( !housing.hModel ) {
				if ( handles[i]>=0 ) { gameRenderWorld->FreeEntityDef(handles[i]); handles[i]=-1; }
				continue;
			}
			if ( mount->GetBool("follow_weapon_skin") ) housing.customSkin = pose->customSkin;
			housing.bounds = rotor ? renderEntity.bounds : housing.hModel->Bounds();
			housing.shaderParms[0] = housing.shaderParms[1] = housing.shaderParms[2] = housing.shaderParms[3] = 1.0f;
			housing.shaderParms[SHADERPARM_MODE] = (powered || (mount->GetBool("motor_indicator") &&
				spawnArgs.GetInt("reprisal_motor_phase") == 2)) ? 1.0f : 0.0f;
			if ( mount->GetBool( "feeder_indicator" ) ) housing.shaderParms[SHADERPARM_MODE] = float( FedRockets() );
			if ( mount->GetBool( "slug_indicator" ) ) housing.shaderParms[SHADERPARM_MODE] = SlugSelected() ? 1.0f : 0.0f;
			housing.shaderParms[SMG_LAMP_SWITCH_PARM] = float( powered );
			if ( rotor ) {
				const int stamp=spawnArgs.GetInt("rp_cluster_flash");
				housing.shaderParms[SHADERPARM_MODE]=g_muzzleFlash.GetBool() && stamp>0 ? 1.f : 0.f;
				housing.shaderParms[SHADERPARM_TIMEOFFSET]=-MS2SEC(stamp);
				housing.shaderParms[SHADERPARM_DIVERSITY]=float(stamp&255)/256.f;
				housing.shaderParms[6]=renderEntity.shaderParms[6];
				// Invalidate an otherwise stationary instance when only the axle turns.
				const float *angle=isLinked ? reinterpret_cast<const float *>(scriptObject.GetVariable("barrel_angle",ev_float)) : NULL;
				housing.shaderParms[SMG_LAMP_SWITCH_PARM]=angle ? *angle : 0.f;
			}
			housing.noShadow = true;
			housing.weaponDepthHack = pose->weaponDepthHack;
			housing.allowSurfaceInViewID = pose->allowSurfaceInViewID;
			housing.suppressSurfaceInViewID = pose->suppressSurfaceInViewID;
			const renderEntity_t *oldHousing = handles[i] < 0 ? NULL : gameRenderWorld->GetRenderEntity(handles[i]);
			if ( !oldHousing ) handles[i] = gameRenderWorld->AddEntityDef(&housing);
			else if ( oldHousing->origin != housing.origin || oldHousing->axis != housing.axis || oldHousing->hModel != housing.hModel || oldHousing->customSkin != housing.customSkin ||
			          oldHousing->allowSurfaceInViewID != housing.allowSurfaceInViewID || oldHousing->suppressSurfaceInViewID != housing.suppressSurfaceInViewID ||
			          oldHousing->joints != housing.joints ||
			          oldHousing->shaderParms[SMG_LAMP_SWITCH_PARM] != housing.shaderParms[SMG_LAMP_SWITCH_PARM] ||
			          oldHousing->shaderParms[6] != housing.shaderParms[6] ||
			          oldHousing->shaderParms[SHADERPARM_TIMEOFFSET] != housing.shaderParms[SHADERPARM_TIMEOFFSET] ||
			          oldHousing->weaponDepthHack != housing.weaponDepthHack || oldHousing->shaderParms[SHADERPARM_MODE] != housing.shaderParms[SHADERPARM_MODE] )
				gameRenderWorld->UpdateEntityDef(handles[i], &housing);
			if ( mount->FindKey("model_claw") ) DrawDoomstickHook( housing, i, *mount );
		}
		if ( !projectLight || view == useWorld ) continue;
		renderLight_t beam = {};
		// idVec3 has an empty default constructor. An indeterminate near
		// plane clips the projected light when changing rooms or weapons.
		beam.start.Zero();
		beam.lightCenter.Zero();
		const idVec3 lens = housing.origin + housing.axis[0] * mount->GetFloat("lamp_lens");
		trace_t clip;
		// Do not aim the pistol projector down the rotating slide bone.
		// Its lens can be in a wall or behind the raised shield. Keep the
		// visible housing on the hand but anchor the cone to the sight line.
		if ( mount->GetBool("lamp_sightline") ) {
			const idVec3 eye=view?camera.vieworg:owner->GetEyePosition();
			const idMat3 axes=view?camera.viewaxis:owner->viewAngles.ToMat3();
			const idVec3 offset=axes[0]*3.f+axes[1]*(IsLeftGun()?2.f:-2.f)-axes[2]*2.f;
			gameLocal.clip.TracePoint(clip,eye,eye+offset,MASK_OPAQUE,owner);
			beam.origin=clip.fraction<1.f ? eye : clip.endpos;
			beam.axis=idMat3(axes[1],axes[2],axes[0]);
			beam.noShadows=mount->GetBool("lamp_no_shadows");
			if ( g_debugWeapon.GetBool() && !(gameLocal.framenum&31) )
				gameLocal.Printf("Pistol lamp offset %.1f aim %.3f lens %.3f\n",(beam.origin-eye).Length(),beam.axis[2]*axes[0],housing.axis[0]*axes[0]);
		} else {
			gameLocal.clip.TracePoint( clip, view ? camera.vieworg : owner->GetEyePosition(), lens, MASK_OPAQUE, owner );
			beam.origin = clip.endpos + (clip.fraction < 1.0f ? clip.c.normal : vec3_origin);
			beam.axis = idMat3(housing.axis[1], housing.axis[2], housing.axis[0]);
		}
		beam.target = beam.end = idVec3( 0, 0, mount->GetFloat( "lamp_range", "1440" ) );
		const float halfWidth = mount->GetFloat( "lamp_beam_halfwidth", "490" );
		beam.right.Set( -halfWidth, 0, 0 );
		beam.up.Set( 0, halfWidth, 0 );
		beam.lightRadius.Set(480,480,480);
		beam.lightId = LIGHTID_VIEW_MUZZLE_FLASH + owner->entityNumber;
		beam.shader = declManager->FindMaterial( mount->GetString( "lamp_projection", "lights/flashlight5" ) );
		const idVec3 color = mount->GetVector( "lamp_color", "0.84 0.90 0.96" );
		for ( int j = 0; j < 3; ++j ) beam.shaderParms[j] = color[j];
		beam.shaderParms[3] = 1.0f;
		const renderLight_t *old = tacticalLight < 0 ? NULL : gameRenderWorld->GetRenderLight(tacticalLight);
		if ( !old ) tacticalLight = gameRenderWorld->AddLightDef(&beam);
		else if ( old->origin != beam.origin || old->axis != beam.axis || old->right != beam.right || old->noShadows != beam.noShadows || old->shaderParms[0]!=beam.shaderParms[0] || old->shaderParms[1]!=beam.shaderParms[1] || old->shaderParms[2]!=beam.shaderParms[2] || old->shader != beam.shader || old->target != beam.target ) gameRenderWorld->UpdateLightDef(tacticalLight, &beam);
		beamPlaced = true;
	}
	return beamPlaced;
}

bool idWeapon::HasInstalledModule() const {
	return owner && weaponDef && owner->HasWeaponModule( weaponDef->dict.GetString( "moduleOwnerKey" ) );
}

// The inventory includes every loaded round, in both hands. The chamber
// only raises the limit on how many of those rounds this gun may reserve.
// ClipSize stays nominal for pickups and HUD reserve calculations.
bool idWeapon::CanKeepRound( const char *type ) {
	return !gameLocal.isMultiplayer && type &&
	       (!idStr::Icmp(type,"weapon_pistol") || !idStr::Icmp(type,"weapon_machinegun") ||
	        !idStr::Icmp(type,"weapon_reaper") || !idStr::Icmp(type,"weapon_shotgun"));
}

// The retail Idle scripts cache their reload threshold on entry. Always
// leave room for one top-off even when the magazine is already full.
// The Reload state separately latches whether a round was actually present.
int idWeapon::MaxLoadedRounds() const {
	return clipSize + int( clipSize > 0 && weaponDef && CanKeepRound( weaponDef->GetName() ) );
}

int idWeapon::ReloadLimit() const {
	return clipSize + (state=="Reload" && spawnArgs.GetBool("rp_round_retained") ? 1 : 0);
}

void idWeapon::RefreshMagazineCapacity() {
	if ( !owner || !weaponDef || !weaponDef->dict.FindKey( "moduleClipSize" ) ) return;
	// Invoked after the player's inventory and equipped weapon have both been
	// restored. Older previews saved the Reaper with the SMG ammo type.
	if ( !gameLocal.isMultiplayer && !idStr::Icmp( weaponDef->GetName(), "weapon_reaper" ) ) {
		ammoType = GetAmmoNumForName( weaponDef->dict.GetString( "ammoType" ) );
		// An older save can have two larger magazines. Count the spare
		// rounds as reserve before subtracting the other hand's clip.
		if ( !IsLeftGun() && (owner->dualOwned & (1<<REAPER_SLOT)) ) {
			const int cap = owner->WeaponClipCapacity( weaponDef->dict ) + 1;
			if ( owner->spawnArgs.GetInt("reprisal_left_clip_15", "-1") > cap )
				owner->spawnArgs.SetInt("reprisal_left_clip_15", cap);
		}
		const int available = AmmoAvailable();
		if ( available >= 0 ) ammoClip = Min( ammoClip, available );
	}
	const int capacity = owner->WeaponClipCapacity( weaponDef->dict );
	if ( clipSize == capacity ) return;
	clipSize = capacity;
	ammoClip = Min( ammoClip, MaxLoadedRounds() );
	// The idle script caches its reload threshold when it enters the state.
	if ( isLinked && state == "Idle" && idealState.IsEmpty() ) idealState = "Idle";
}

void idWeapon::ApplyWeaponModuleModel() {
	if ( !weaponDef ) return;
	const idDict &def = weaponDef->dict;
	// A restored weapon can still have its retired attachment on either drawn model.
	const bool shotgun = !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" );
	const bool smg = !idStr::Icmp( weaponDef->GetName(), "weapon_machinegun" );
	if ( !smg && !shotgun && !def.FindKey( "moduleViewModel" ) && !def.FindKey( "moduleWorldModel" ) && idStr::Icmp( weaponDef->GetName(), "weapon_plasmagun" ) ) return;
	const idDict *lamp = smg ? InstalledTacticalLamp() : NULL;
	const bool installed = smg ? lamp != NULL : HasInstalledModule();
	if ( shotgun ) {
		const int capacity = def.GetInt( "clipSize" );
		const bool wasMagazineReload = state == "Reload" && ( renderEntity.hModel != animator.ModelHandle() ||
			!idStr::Icmp( animator.CurrentAnim( ANIMCHANNEL_ALL )->AnimFullName(), "reload_magazine" ) );
		if ( isLinked && ( idealState.IsEmpty() || idealState == "Reload" ) &&
			 ( wasMagazineReload || ( clipSize != capacity && state == "Idle" ) ) ) {
			// Only shells already credited before saving remain in the tube.
			WEAPON_RELOAD = false;
			idealState = "Idle";
			animBlendFrames = 0;
		}
		clipSize = capacity;
		ammoClip = Min( ammoClip, MaxLoadedRounds() );
	}

	// The variants are built on the exact stock skeleton and bind pose.
	// Replace only the drawn geometry: reloading, firing and shield poses
	// keep their current joints, frame commands, clip and animation clocks.
	idAnimatedEntity *parts[] = { this, worldModel.GetEntity() };
	const idDict &models = lamp ? *lamp : def;
	const char *keys[] = { lamp ? "lamp_view_model" : "moduleViewModel", lamp ? "lamp_world_model" : "moduleWorldModel" };
	for ( int i = 0; i < 2; ++i ) {
		if ( !parts[i] ) continue;
		renderEntity_t *render = parts[i]->GetRenderEntity();
		idRenderModel *original = parts[i]->GetAnimator()->ModelHandle();
		idRenderModel *model = installed ? renderModelManager->CheckModel( models.GetString( keys[i] ) ) : original;
		// An older add-on can provide a different skeleton. Preserve that gun and use its joint mount.
		if ( smg && ( !model || model->NumJoints() != render->numJoints ) ) model = original;
		if ( model == render->hModel ) continue;
		if ( !model || !render->joints || model->NumJoints() != render->numJoints ) continue;
		render->hModel = model;
		parts[i]->UpdateVisuals();
	}
}

// Both the simulation and flash use the same bearing center as the mesh.
// Keep a usable lateral offset on third-party rigs without the receiver joint.
void idWeapon::ClusterMuzzle( bool view, bool right, bool visual, idVec3 &point ) {
	const idDict *fit=gameLocal.FindEntityDefDict("item_reprisal_barrel_cluster",false);
	idAnimatedEntity *part=view ? this : worldModel.GetEntity();
	if ( !fit || !part ) return;
	const jointHandle_t body=part->GetAnimator()->GetJointHandle(fit->GetString(view?"mount_view_joint":"mount_world_joint"));
	idVec3 origin;
	idMat3 axis;
	idVec3 offset=fit->GetVector(view?"mount_view_offset":"mount_world_offset");
	const int lateral=view ? 2 : 0;
	if ( body!=INVALID_JOINT && GetGlobalJointTransform(view,body,origin,axis,visual) ) {
		if ( !right ) offset[lateral]=0;
		point=origin+offset*axis;
	} else if ( right ) point-=playerViewAxis[1]*idMath::Fabs(offset[lateral]);
}

void idWeapon::OffsetModuleMuzzle( bool view, idVec3 &point ) {
	if ( weaponDef && !idStr::Icmp(weaponDef->GetName(),"weapon_chaingun") && owner->HasWeaponModule("reprisal_cluster_owned") ) {
		ClusterMuzzle(view,spawnArgs.GetBool("rp_cluster_right"),true,point);
		return;
	}
	const char *jointName;
	if ( !weaponDef || !weaponDef->dict.GetString( view ? "moduleViewMuzzleJoint" : "moduleWorldMuzzleJoint", "", &jointName ) || !HasInstalledModule() ) return;
	idAnimatedEntity *part = view ? this : worldModel.GetEntity();
	if ( !part ) return;
	idVec3 jointOrigin;
	idMat3 bodyAxis;
	const jointHandle_t body = part->GetAnimator()->GetJointHandle( jointName );
	if ( GetGlobalJointTransform( view, body, jointOrigin, bodyAxis ) ) {
		point += weaponDef->dict.GetVector( view ? "moduleViewMuzzleOffset" : "moduleWorldMuzzleOffset" ) * bodyAxis;
	}
}

/*
================
idWeapon::GetWeaponDef
================
*/
void idWeapon::GetWeaponDef( const char *objectname, int ammoinclip ) {
	const char *shader;
	const char *objectType;
	const char *vmodel;
	const char *guiName;
	const char *projectileName;
	const char *brassDefName;
	const char *smokeName;
	int			ammoAvail;

	const bool drawPistol = quickDraw == QD_LOWERING && objectname && !idStr::Icmp( objectname, "weapon_pistol" );
	Clear();
	if ( drawPistol ) quickDraw = QD_PISTOL_RAISE;

	if ( !objectname || !objectname[ 0 ] ) {
		return;
	}

	assert( owner );

	weaponDef			= gameLocal.FindEntityDef( objectname );
	weaponDef->dict.GetVector( "dualViewOffset", "0 3.5 0", dualViewOffset );
	if ( weaponDef->dict.FindKey( "roundsPerSecond" ) ) spawnArgs.SetFloat( "roundsPerSecond", weaponDef->dict.GetFloat( "roundsPerSecond" ) );

	ammoType			= GetAmmoNumForName( weaponDef->dict.GetString( "ammoType" ) );
	ammoRequired		= weaponDef->dict.GetInt( "ammoRequired" );
	clipSize			= owner->WeaponClipCapacity( weaponDef->dict );
	lowAmmo				= weaponDef->dict.GetInt( "lowAmmo" );

	icon				= weaponDef->dict.GetString( "icon" );
	silent_fire			= weaponDef->dict.GetBool( "silent_fire" );
	powerAmmo			= weaponDef->dict.GetBool( "powerAmmo" );

	LoadMuzzleKick();

	hideTime			= SEC2MS( weaponDef->dict.GetFloat( "hide_time", "0.3" ) );
	hideDistance		= weaponDef->dict.GetFloat( "hide_distance", "-15" );

	// muzzle smoke
	smokeName = weaponDef->dict.GetString( "smoke_muzzle" );
	if ( *smokeName != '\0' ) {
		weaponSmoke = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, smokeName ) );
	} else {
		weaponSmoke = NULL;
	}
	continuousSmoke = weaponDef->dict.GetBool( "continuousSmoke" );
	weaponSmokeStartTime = ( continuousSmoke ) ? gameLocal.time : 0;

	smokeName = weaponDef->dict.GetString( "smoke_strike" );
	if ( *smokeName != '\0' ) {
		strikeSmoke = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, smokeName ) );
	} else {
		strikeSmoke = NULL;
	}
	strikeSmokeStartTime = 0;
	strikePos.Zero();
	strikeAxis = mat3_identity;
	nextStrikeFx = 0;

	// setup gui light
	memset( &guiLight, 0, sizeof( guiLight ) );
	const char *guiLightShader = weaponDef->dict.GetString( "mtr_guiLightShader" );
	if ( *guiLightShader != '\0' ) {
		guiLight.shader = declManager->FindMaterial( guiLightShader, false );
		guiLight.lightRadius[0] = guiLight.lightRadius[1] = guiLight.lightRadius[2] = 3;
		guiLight.pointLight = true;
	}

	// setup the view model
	vmodel = weaponDef->dict.GetString( "model_view" );
	SetModel( vmodel );

	// setup the world model
	InitWorldModel( weaponDef );
	ApplyWeaponModuleModel();

	// copy the sounds from the weapon view model def into out spawnargs
	const idKeyValue *kv = weaponDef->dict.MatchPrefix( "snd_" );
	while( kv ) {
		spawnArgs.Set( kv->GetKey(), kv->GetValue() );
		kv = weaponDef->dict.MatchPrefix( "snd_", kv );
	}

	// find some joints in the model for locating effects
	ResolveViewJoints();

	// get the projectile
	projectileDict.Clear();

	projectileName = weaponDef->dict.GetString( "def_projectile" );
	if ( projectileName[0] != '\0' ) {
		const idDeclEntityDef *projectileDef = gameLocal.FindEntityDef( projectileName, false );
		if ( !projectileDef ) {
			gameLocal.Warning( "Unknown projectile '%s' in weapon '%s'", projectileName, objectname );
		} else {
			const char *spawnclass = projectileDef->dict.GetString( "spawnclass" );
			idTypeInfo *cls = idClass::GetClass( spawnclass );
			if ( !cls || !cls->IsType( idProjectile::Type ) ) {
				gameLocal.Warning( "Invalid spawnclass '%s' on projectile '%s' (used by weapon '%s')", spawnclass, projectileName, objectname );
			} else {
				projectileDict = projectileDef->dict;
			}
		}
	}

	// set up muzzleflash render light
	const idMaterial*flashShader;
	idVec3			flashTarget;
	idVec3			flashUp;
	idVec3			flashRight;
	float			flashRadius;
	bool			flashPointLight;

	weaponDef->dict.GetString( "mtr_flashShader", "", &shader );
	flashShader = declManager->FindMaterial( shader, false );
	flashPointLight = weaponDef->dict.GetBool( "flashPointLight", "1" );
	weaponDef->dict.GetVector( "flashColor", "0 0 0", flashColor );
	flashRadius		= (float)weaponDef->dict.GetInt( "flashRadius" );	// if 0, no light will spawn
	flashTime		= SEC2MS( weaponDef->dict.GetFloat( "flashTime", "0.25" ) );
	flashTarget		= weaponDef->dict.GetVector( "flashTarget" );
	flashUp			= weaponDef->dict.GetVector( "flashUp" );
	flashRight		= weaponDef->dict.GetVector( "flashRight" );

	memset( &muzzleFlash, 0, sizeof( muzzleFlash ) );
	muzzleFlash.lightId = LIGHTID_VIEW_MUZZLE_FLASH + owner->entityNumber;
	muzzleFlash.allowLightInViewID = owner->entityNumber+1;

	// the weapon lights will only be in first person
	guiLight.allowLightInViewID = owner->entityNumber+1;
	nozzleGlow.allowLightInViewID = owner->entityNumber+1;

	muzzleFlash.pointLight								= flashPointLight;
	muzzleFlash.shader									= flashShader;
	muzzleFlash.shaderParms[ SHADERPARM_RED ]			= flashColor[0];
	muzzleFlash.shaderParms[ SHADERPARM_GREEN ]			= flashColor[1];
	muzzleFlash.shaderParms[ SHADERPARM_BLUE ]			= flashColor[2];
	muzzleFlash.shaderParms[ SHADERPARM_TIMESCALE ]		= 1.0f;

	muzzleFlash.lightRadius[0]							= flashRadius;
	muzzleFlash.lightRadius[1]							= flashRadius;
	muzzleFlash.lightRadius[2]							= flashRadius;

	if ( !flashPointLight ) {
		muzzleFlash.target								= flashTarget;
		muzzleFlash.up									= flashUp;
		muzzleFlash.right								= flashRight;
		muzzleFlash.end									= flashTarget;
	}

	// the world muzzle flash is the same, just positioned differently
	worldMuzzleFlash = muzzleFlash;
	worldMuzzleFlash.suppressLightInViewID = owner->entityNumber+1;
	worldMuzzleFlash.allowLightInViewID = 0;
	worldMuzzleFlash.lightId = LIGHTID_WORLD_MUZZLE_FLASH + owner->entityNumber;

	//-----------------------------------

	nozzleFx			= weaponDef->dict.GetBool("nozzleFx");
	nozzleFxFade		= weaponDef->dict.GetInt("nozzleFxFade", "1500");
	nozzleGlowColor		= weaponDef->dict.GetVector("nozzleGlowColor", "1 1 1");
	nozzleGlowRadius	= weaponDef->dict.GetFloat("nozzleGlowRadius", "10");
	weaponDef->dict.GetString( "mtr_nozzleGlowShader", "", &shader );
	nozzleGlowShader = declManager->FindMaterial( shader, false );

	// get the melee damage def
	meleeDistance = weaponDef->dict.GetFloat( "melee_distance" );
	meleeDefName = weaponDef->dict.GetString( "def_melee" );
	if ( meleeDefName.Length() ) {
		meleeDef = gameLocal.FindEntityDef( meleeDefName, false );
		if ( !meleeDef ) {
			gameLocal.Error( "Unknown melee '%s'", meleeDefName.c_str() );
		}
	}

	// get the brass def
	brassDict.Clear();
	brassDelay = weaponDef->dict.GetInt( "ejectBrassDelay", "0" );
	brassDefName = weaponDef->dict.GetString( "def_ejectBrass" );

	if ( brassDefName[0] ) {
		const idDeclEntityDef *brassDef = gameLocal.FindEntityDef( brassDefName, false );
		if ( !brassDef ) {
			gameLocal.Warning( "Unknown brass '%s'", brassDefName );
		} else {
			brassDict = brassDef->dict;
		}
	}

	if ( ( ammoType < 0 ) || ( ammoType >= AMMO_NUMTYPES ) ) {
		gameLocal.Warning( "Unknown ammotype in object '%s'", objectname );
	}

	// Both rifles and the chaingun draw from the same belt. If the chaingun
	// has eaten into the saved clips, keep the right magazine first.
	if ( !gameLocal.isMultiplayer && !IsLeftGun() && !idStr::Icmp( objectname, "weapon_reaper" ) &&
	     (owner->dualOwned & (1<<REAPER_SLOT)) ) {
		const int belt = owner->inventory.HasAmmo( ammoType, ammoRequired );
		const int right = (ammoinclip < 0 || ammoinclip > clipSize+1) ? clipSize : ammoinclip;
		const int left = owner->spawnArgs.GetInt( "reprisal_left_clip_15", "-1" );
		const int limit = belt >= 0 ? Min(clipSize+1, Max(0, belt-right)) : clipSize+1;
		if ( left > limit ) owner->spawnArgs.SetInt( "reprisal_left_clip_15", limit );
	}
	ammoClip = IsBeltFed() ? 0 : ammoinclip;
	if ( ( ammoClip < 0 ) || ( ammoClip > clipSize + int(CanKeepRound(objectname)) ) ) {
		// first time using this weapon so have it fully loaded to start
		ammoAvail = AmmoAvailable();
		ammoClip = Min( clipSize, ammoAvail );
	} else if ( ( !gameLocal.isMultiplayer && !idStr::Icmp( objectname, "weapon_reaper" ) ) ||
	            ( owner->dualOwned && owner->OtherHandRounds( this, objectname ) > 0 ) ) {
		// The belt is a total including the current magazine. The other gun
		// may have spent some of these rounds since we holstered this one.
		ammoAvail = AmmoAvailable();
		if ( ammoAvail >= 0 ) ammoClip = Min( ammoClip, ammoAvail );
	}

	renderEntity.gui[ 0 ] = NULL;
	guiName = WeaponGuiName( weaponDef );
	if ( guiName[0] ) {
		renderEntity.gui[ 0 ] = uiManager->FindGui( guiName, true, IsLeftGun() || gameLocal.gameType == GAME_COOP, !IsLeftGun() && gameLocal.gameType != GAME_COOP );
	}

	zoomFov = weaponDef->dict.GetInt( "zoomFov", "70" );
	berserk = weaponDef->dict.GetInt( "berserk", "2" );

	weaponAngleOffsetAverages = weaponDef->dict.GetInt( "weaponAngleOffsetAverages", "10" );
	weaponAngleOffsetScale = weaponDef->dict.GetFloat( "weaponAngleOffsetScale", "0.25" );
	weaponAngleOffsetMax = weaponDef->dict.GetFloat( "weaponAngleOffsetMax", "10" );

	weaponOffsetTime = weaponDef->dict.GetFloat( "weaponOffsetTime", "400" );
	weaponOffsetScale = weaponDef->dict.GetFloat( "weaponOffsetScale", "0.005" );

	if ( !weaponDef->dict.GetString( "weapon_scriptobject", NULL, &objectType ) ) {
		gameLocal.Error( "No 'weapon_scriptobject' set on '%s'.", objectname );
	}

	// setup script object
	const char *scriptFile = weaponDef->dict.GetString( "weapon_scriptfile" );
	if ( *scriptFile && !gameLocal.program.FindType( objectType ) ) {
		// Map-local bytecode is recorded in the save. Older saves keep their VM layout.
		gameLocal.program.CompileFile( scriptFile );
	}
	if ( !scriptObject.SetType( objectType ) ) {
		gameLocal.Error( "Script object '%s' not found on weapon '%s'.", objectType, objectname );
	}

	WEAPON_ATTACK.LinkTo(		scriptObject, "WEAPON_ATTACK" );
	WEAPON_RELOAD.LinkTo(		scriptObject, "WEAPON_RELOAD" );
	WEAPON_NETRELOAD.LinkTo(	scriptObject, "WEAPON_NETRELOAD" );
	WEAPON_NETENDRELOAD.LinkTo(	scriptObject, "WEAPON_NETENDRELOAD" );
	if (!IsDoom3DemoVersion()) // the demo assets don't support WEAPON_NETFIRING
		WEAPON_NETFIRING.LinkTo(	scriptObject, "WEAPON_NETFIRING" );
	WEAPON_RAISEWEAPON.LinkTo(	scriptObject, "WEAPON_RAISEWEAPON" );
	WEAPON_LOWERWEAPON.LinkTo(	scriptObject, "WEAPON_LOWERWEAPON" );

	const bool leftGun = IsLeftGun();
	spawnArgs = weaponDef->dict;
	// Older local Doomstick imports still contain the original 11 degree value.
	if ( CoopScenery::Gore() && !idStr::Icmp(weaponDef->GetName(), "weapon_shotgun_double") ) spawnArgs.SetFloat( "spread", 10.0f );
	if ( leftGun ) spawnArgs.SetBool( "reprisal_dual_left", true );
	if ( animator.UsesReanimatedView() ) spawnArgs.SetBool( "remakeAnimatedView", true );

	shader = spawnArgs.GetString( "snd_hum" );
	if ( shader && *shader ) {
		sndHum = declManager->FindSound( shader );
		StartSoundShader( sndHum, SND_CHANNEL_BODY, 0, false, NULL );
	}

	isLinked = true;

	// call script object's constructor
	ConstructScriptObject();

	// make sure we have the correct skin
	UpdateSkin();
}

/***********************************************************************

	GUIs

***********************************************************************/

/*
================
idWeapon::Icon
================
*/
const char *idWeapon::Icon( void ) const {
	return icon;
}

// One live count, with no secondary reserve. Also clear the composite field
// used by alternate HUDs so they don't retain the previous weapon's counts.
void idWeapon::SetAmmoCounter( idUserInterface *screen, int rounds, int low, bool show ) {
	const char *count = show ? ( rounds < 0 ? "--" : va( "%d", rounds ) ) : "";
	screen->SetStateString( "player_ammo", count );
	screen->SetStateString( "player_allammo", count );
	screen->SetStateString( "player_totalammo", "" );
	screen->SetStateString( "player_clips", "" );
	screen->SetStateBool( "player_clip_low", rounds > 0 && rounds <= low );
	screen->SetStateBool( "player_clip_empty", rounds == 0 );
	screen->SetStateBool( "player_ammo_empty", rounds == 0 );
}

/*
================
idWeapon::UpdateGUI
================
*/
void idWeapon::UpdateGUI( void ) {
	if ( !renderEntity.gui[ 0 ] ) {
		return;
	}

	if ( status == WP_HOLSTERED ) {
		return;
	}

	if ( owner->weaponGone ) {
		// dropping weapons was implemented wierd, so we have to not update the gui when it happens or we'll get a negative ammo count
		return;
	}

	if ( gameLocal.localClientNum != owner->entityNumber ) {
		// if updating the hud for a followed client
		if ( gameLocal.localClientNum >= 0 && gameLocal.entities[ gameLocal.localClientNum ] && gameLocal.entities[ gameLocal.localClientNum ]->IsType( idPlayer::Type ) ) {
			idPlayer *p = static_cast< idPlayer * >( gameLocal.entities[ gameLocal.localClientNum ] );
			if ( !p->spectating || p->spectator != owner->entityNumber ) {
				return;
			}
		} else {
			return;
		}
	}

	int inclip = AmmoInClip();
	int ammoamount = AmmoAvailable();
	if ( IsBeltFed() ) {
		idUserInterface *screen = renderEntity.gui[0];
		const int capacity = Max( 1, owner->inventory.MaxAmmoForAmmoClass( owner, "ammo_belt" ) );
		const int rounds = ammoamount < 0 ? capacity : ammoamount;
		SetAmmoCounter( screen, ammoamount, lowAmmo, true );
		screen->SetStateFloat( "belt_fill", idMath::ClampFloat( 0.0f, 1.0f, float(rounds) / capacity ) );
		return;
	}
	const int fed = FedRockets();
	inclip -= fed;
	if ( ammoamount >= 0 ) ammoamount -= fed;
	if ( weaponDef && !idStr::Icmp(weaponDef->GetName(),"weapon_bfg") && owner->HasWeaponModule("reprisal_bfg_epd_owned") &&
	     state == "Idle" && !WEAPON_ATTACK && idealState.IsEmpty() ) {
		// The original display animates powerlevel from 0 to 1 for the orb.
		// Between primary shots show the paid, unspent portion of the cell.
		renderEntity.gui[0]->SetStateFloat( "powerlevel", float(owner->spawnArgs.GetInt("reprisal_epd_ms")) / PHASE_CELL_MS );
	}
	if ( weaponDef && CoopScenery::Gore() && !idStr::Icmp( weaponDef->GetName(), "weapon_plasmagun" ) ) {
		renderEntity.gui[0]->SetStateBool( "gauss_installed", owner->HasWeaponModule( "reprisal_plasma_gauss_owned" ) );
		renderEntity.gui[0]->SetStateInt( "gauss_shots", owner->GaussShots() );
	}

	if ( ammoamount < 0 ) {
		// show infinite ammo
		renderEntity.gui[ 0 ]->SetStateString( "player_ammo", "" );
	} else {
		// show remaining ammo
		renderEntity.gui[ 0 ]->SetStateString( "player_totalammo", va( "%i", ammoamount - inclip) );
		renderEntity.gui[ 0 ]->SetStateString( "player_ammo", ClipSize() ? va( "%i", inclip ) : "--" );
		renderEntity.gui[ 0 ]->SetStateString( "player_clips", ClipSize() ? va("%i", ammoamount / ClipSize()) : "--" );
		renderEntity.gui[ 0 ]->SetStateString( "player_allammo", va( "%i/%i", inclip, ammoamount - inclip ) );
	}
	renderEntity.gui[ 0 ]->SetStateBool( "player_ammo_empty", ( ammoamount == 0 ) );
	renderEntity.gui[ 0 ]->SetStateBool( "player_clip_empty", (fed && !inclip) || (ClipSize() ? ClipTooLowToFire() : inclip == 0) );
	renderEntity.gui[ 0 ]->SetStateBool( "player_clip_low", ( inclip <= lowAmmo ) );
}

/***********************************************************************

	Model and muzzleflash

***********************************************************************/

/*
================
idWeapon::UpdateFlashPosition
================
*/
void idWeapon::UpdateFlashPosition( void ) {
	// the flash has an explicit joint for locating it
	GetGlobalJointTransform( true, flashJointView, muzzleFlash.origin, muzzleFlash.axis );
	OffsetModuleMuzzle( true, muzzleFlash.origin );
	GetGlobalJointTransform( false, flashJointWorld, worldMuzzleFlash.origin, worldMuzzleFlash.axis );
	OffsetModuleMuzzle( false, worldMuzzleFlash.origin );

	// if the desired point is inside or very close to a wall, back it up until it is clear
	idVec3	start = muzzleFlash.origin - playerViewAxis[0] * 16;
	idVec3	end = muzzleFlash.origin + playerViewAxis[0] * 8;
	trace_t	tr;
	gameLocal.clip.TracePoint( tr, start, end, MASK_SHOT_RENDERMODEL, owner );
	// be at least 8 units away from a solid
	muzzleFlash.origin = tr.endpos - playerViewAxis[0] * 8;
}

/*
================
idWeapon::MuzzleFlashLight
================
*/
void idWeapon::MuzzleFlashLight( void ) {

	if ( !lightOn && ( !g_muzzleFlash.GetBool() || !muzzleFlash.lightRadius[0] ) ) {
		return;
	}

	if ( flashJointView == INVALID_JOINT ) {
		return;
	}

	UpdateFlashPosition();

	// these will be different each fire
	muzzleFlash.shaderParms[ SHADERPARM_TIMEOFFSET ]	= -MS2SEC( gameLocal.time );
	muzzleFlash.shaderParms[ SHADERPARM_DIVERSITY ]		= renderEntity.shaderParms[ SHADERPARM_DIVERSITY ];

	worldMuzzleFlash.shaderParms[ SHADERPARM_TIMEOFFSET ]	= -MS2SEC( gameLocal.time );
	worldMuzzleFlash.shaderParms[ SHADERPARM_DIVERSITY ]	= renderEntity.shaderParms[ SHADERPARM_DIVERSITY ];

	// the light will be removed at this time
	muzzleFlashEnd = gameLocal.time + flashTime;

	if ( muzzleFlashHandle != -1 ) {
		gameRenderWorld->UpdateLightDef( muzzleFlashHandle, &muzzleFlash );
		gameRenderWorld->UpdateLightDef( worldMuzzleFlashHandle, &worldMuzzleFlash );
	} else {
		muzzleFlashHandle = gameRenderWorld->AddLightDef( &muzzleFlash );
		worldMuzzleFlashHandle = gameRenderWorld->AddLightDef( &worldMuzzleFlash );
	}
}

/*
================
idWeapon::UpdateSkin
================
*/
bool idWeapon::UpdateSkin( void ) {
	const function_t *func;

	if ( !isLinked ) {
		return false;
	}

	func = scriptObject.GetFunction( "UpdateSkin" );
	if ( !func ) {
		common->Warning( "Can't find function 'UpdateSkin' in object '%s'", scriptObject.GetTypeName() );
		return false;
	}

	// use the frameCommandThread since it's safe to use outside of framecommands
	gameLocal.frameCommandThread->CallFunction( this, func, true );
	gameLocal.frameCommandThread->Execute();

	return true;
}

/*
================
idWeapon::SetModel
================
*/
void idWeapon::SetModel( const char *modelname ) {
	traceLayers=handLayers=wearLayers=0;
	assert( modelname );

	if ( modelDefHandle >= 0 ) {
		gameRenderWorld->RemoveDecals( modelDefHandle );
	}

	renderEntity.hModel = animator.SetModel( modelname );
	if ( renderEntity.hModel ) {
		renderEntity.customSkin = animator.ModelDef()->GetDefaultSkin();
		animator.GetJoints( &renderEntity.numJoints, &renderEntity.joints );
	} else {
		renderEntity.customSkin = NULL;
		renderEntity.callback = NULL;
		renderEntity.numJoints = 0;
		renderEntity.joints = NULL;
	}

	// hide the model until an animation is played
	Hide();
}

// Use the slide only to measure the resting alignment. Locking the animated
// eject joint to the rail on every frame cancelled the slide's rearward travel.
bool idWeapon::ShieldPistolAnchor( jointHandle_t joint, idVec3 &contact ) {
	const idDeclModelDef *rig=animator.ModelDef();
	if ( !rig || joint==INVALID_JOINT || renderEntity.numJoints!=animator.NumJoints() ) return false;
	if ( shieldRestRig!=rig ) {
		const int idle=animator.GetAnim("idle");
		idMat3 axis;
		if ( !idle || !GetJointTransformForAnim(joint,idle,0,shieldRestPoint,axis) ) return false;
		shieldRestRig=rig;
	}
	contact=shieldRestPoint;
	return true;
}

/*
================
idWeapon::GetGlobalJointTransform

This returns the offset and axis of a weapon bone in world space, suitable for attaching models or lights
================
*/
bool idWeapon::GetGlobalJointTransform( bool viewModel, const jointHandle_t jointHandle, idVec3 &offset, idMat3 &axis, bool visualPose ) {
	idVec3 origin = viewWeaponOrigin;
	idMat3 gunAxis = viewWeaponAxis;
	if ( viewModel && visualPose && owner && !IsLeftGun() ) {
		float guardYaw;
		origin += owner->RightHandViewOffset( gameLocal.time, guardYaw ) * playerViewAxis;
		if ( guardYaw != 0.0f ) gunAxis *= playerViewAxis.Transpose() * idAngles( 0, guardYaw, 0 ).ToMat3() * playerViewAxis;
	}
	if ( viewModel ) {
		// view model
		if ( animator.GetJointTransform( jointHandle, gameLocal.time, offset, axis ) ) {
			if ( IsLeftGun() ) {
				MirrorWeaponTransform( offset, axis );
			}
			offset = offset * gunAxis + origin;
			axis = axis * gunAxis;
			return true;
		}
	} else {
		// world model
		if ( worldModel.GetEntity() && worldModel.GetEntity()->GetAnimator()->GetJointTransform( jointHandle, gameLocal.time, offset, axis ) ) {
			if ( IsLeftGun() ) MirrorWeaponTransform( offset, axis );
			offset = worldModel.GetEntity()->GetPhysics()->GetOrigin() + offset * worldModel.GetEntity()->GetPhysics()->GetAxis();
			axis = axis * worldModel.GetEntity()->GetPhysics()->GetAxis();
			return true;
		}
	}
	offset = origin;
	axis = gunAxis;
	return false;
}

/*
================
idWeapon::SetPushVelocity
================
*/
void idWeapon::SetPushVelocity( const idVec3 &pushVelocity ) {
	this->pushVelocity = pushVelocity;
}


/***********************************************************************

	State control/player interface

***********************************************************************/

/*
================
idWeapon::Think
================
*/
void idWeapon::Think( void ) {
	// do nothing because the present is called from the player through PresentWeapon
}

/*
================
idWeapon::Raise
================
*/
void idWeapon::Raise( void ) {
	if ( quickDraw == QD_LOWERING ) quickDraw = QD_NONE;
	if ( isLinked ) {
		if ( !gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP ) ApplyWeaponModuleModel();
		WEAPON_RAISEWEAPON = true;
	}
}

/*
================
idWeapon::PutAway
================
*/
#include "Magazine.inl"

void idWeapon::PutAway( void ) {
	CancelRocketFeed();
	if ( quickDraw == QD_ARMED ) quickDraw = QD_NONE;
	hasBloodSplat = false;
	if ( isLinked ) {
		WEAPON_LOWERWEAPON = true;
		if ( !gameLocal.isMultiplayer ) WEAPON_RELOAD = false;
	}
}

/*
================
idWeapon::Reload
Campaign auto reload uses the same handoff as a manual reload.
================
*/
bool idWeapon::IsInspecting( void ) const {
	return spawnArgs.FindKey( "remakeInspectReturn" ) != NULL;
}

void idWeapon::CancelInspection( void ) {
	if ( !IsInspecting() ) return;
	const int idle = animator.GetAnim( spawnArgs.GetString( "remakeInspectReturn" ) );
	spawnArgs.Delete( "remakeInspectReturn" );
	StopSound( SND_CHANNEL_BODY2, false );
	if ( idle ) animator.CycleAnim( ANIMCHANNEL_ALL, idle, gameLocal.time, FRAME2MS( 2 ) );
	animDoneTime = 0;
}

// The ammo transaction occurs at release. The visible replacement comes
// from the remaining reserve. No second ammo counter is saved or refunded.
bool idWeapon::LaunchRifleGrenade( int ammoIndex ) {
	if ( !CoopScenery::Gore() || !owner || !weaponDef || idStr::Icmp(weaponDef->GetName(),"weapon_reaper") ||
	     !HasInstalledModule() || !isLinked || !IsReady() || ReloadUsesOffhand() || WEAPON_LOWERWEAPON ||
	     !idealState.IsEmpty() || (state!="Idle" && state!="OutOfAmmo") || WEAPON_ATTACK ||
	     owner->health<=0 || gameLocal.inCinematic || gameLocal.world->spawnArgs.GetBool("no_Weapons") ) return false;
	if ( !owner->inventory.HasAmmo(ammoIndex,1) ) {
		StartSoundShader(declManager->FindSound("player_machinegun_empty"), SND_CHANNEL_ITEM,0,false,NULL);
		return false;
	}
	const idDict *round=gameLocal.FindEntityDefDict(weaponDef->dict.GetString("def_rifleGrenade"),false);
	if ( !round || !animator.GetAnim("launch") || !animator.GetAnim("launch_empty") ) return false;
	idVec3 eye;
	idMat3 axis;
	owner->GetViewPos(eye,axis);
	if ( gameLocal.isClient ) {
		// The shell arrives from the server. Predict only the tube cycle.
		CancelInspection();
		animBlendFrames=0;
		PlayWeaponAnim(ANIMCHANNEL_ALL,owner->inventory.HasAmmo(ammoIndex,2)?"launch":"launch_empty");
		spawnArgs.SetBool("rp_tube_cycle",true);
		owner->WeaponFireFeedback(&weaponDef->dict);
		return true;
	}
	idEntity *e=NULL;
	if ( !gameLocal.SpawnEntityDef(*round,&e) || !e || !e->IsType(idProjectile::Type) ) {
		if ( e ) e->PostEventMS(&EV_Remove,0);
		return false;
	}
	idProjectile *shell=static_cast<idProjectile *>(e);
	const idVec3 src=eye+axis[0]*22.0f-axis[1]*3.5f-axis[2]*6.0f;
	idVec3 dir=eye+axis[0]*1038.f-src;
	dir.Normalize();
	shell->Create(owner,eye,dir);
	trace_t tr;
	gameLocal.clip.Translation(tr,owner->GetPhysics()->GetAbsBounds().GetCenter(),src,
		shell->GetPhysics()->GetClipModel(),shell->GetPhysics()->GetAxis(),MASK_SHOT_RENDERMODEL,owner);
	shell->spawnArgs.SetVector("rp_breech",eye);
	owner->inventory.UseAmmo(ammoIndex,1);
	shell->Launch(tr.endpos,dir,owner->GetPhysics()->GetPushedLinearVelocity(),0.0f,1.0f,1.0f);
	owner->AddProjectilesFired(1);
	gameLocal.AlertAI(owner);
	CancelInspection();
	const bool another=owner->inventory.HasAmmo(ammoIndex,1)!=0;
	animBlendFrames=0;
	PlayWeaponAnim(ANIMCHANNEL_ALL,another?"launch":"launch_empty");
	spawnArgs.SetBool("rp_tube_cycle",true);
	owner->WeaponFireFeedback(&weaponDef->dict);
	if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Rifle grenade: stock %d clip %d cycle %d\n",
		owner->inventory.HasAmmo(ammoIndex,1),ammoClip,animDoneTime-gameLocal.time);
	return true;
}

void idWeapon::Reload( void ) {
	if ( IsBeltFed() ) return;
	if (spawnArgs.GetBool("rp_tube_cycle")) return;
	if ( !isLinked ) return;
	CancelRocketFeed();
	if ( ShotgunNeedsChamber() ) {
		if ( !IsReady() || WEAPON_LOWERWEAPON ) return;
		if ( spawnArgs.GetBool( "reprisal_cube_chamber_active" ) ) {
			// A reload pressed during the pump should reach Idle as soon as the pump finishes.
			if ( ammoClip < clipSize && AmmoAvailable() > ammoClip ) WEAPON_RELOAD = true;
			return;
		}
		if ( ReloadUsesOffhand() ) return;
		if ( ammoClip < clipSize && AmmoAvailable() > ammoClip ) {
			spawnArgs.SetBool( "reprisal_cube_reload_requested", true );
		} else if ( ammoClip && !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" ) ) {
			spawnArgs.SetBool( "reprisal_cube_chamber_requested", true );
		}
		return;
	}
	const bool canLoad = clipSize > 0 && ammoClip < MaxLoadedRounds() && AmmoAvailable() > ammoClip;
	if ( !canLoad && !gameLocal.isMultiplayer && spawnArgs.GetBool( "remakeAnimatedView" ) &&
			( clipSize == 0 || ammoClip >= clipSize ) ) {
		const int inspect = animator.GetAnim( "inspect" );
		if ( inspect ) {
			if ( !IsInspecting() && IsReady() && !IsReloading() && state == "Idle" &&
					idealState.IsEmpty() && !WEAPON_ATTACK && !WEAPON_LOWERWEAPON && !owner->PrepareShieldReload() ) {
				const idAnimBlend *playing = animator.CurrentAnim( ANIMCHANNEL_ALL );
				const char *idle = playing->GetCycleCount() < 0 ? playing->AnimFullName() : "idle";
				spawnArgs.Set( "remakeInspectReturn", idle );
				animator.PlayAnim( ANIMCHANNEL_ALL, inspect, gameLocal.time, FRAME2MS( 2 ) );
				animDoneTime = animator.CurrentAnim( ANIMCHANNEL_ALL )->GetEndTime();
			}
			return;
		}
	}
	if ( !gameLocal.isMultiplayer && clipSize > 0 &&
			( !IsReady() || IsReloading() || WEAPON_LOWERWEAPON || !canLoad ) ) {
		return;
	}
	if ( !gameLocal.isMultiplayer && owner->PrepareShieldReload() ) return;
	if ( quickDraw == QD_ARMED ) quickDraw = QD_NONE;
	WEAPON_RELOAD = true;
}

/*
================
idWeapon::LowerWeapon
================
*/
void idWeapon::LowerWeapon( void ) {
	if ( !hide ) {
		hideStart	= 0.0f;
		hideEnd		= hideDistance;
		if ( gameLocal.time - hideStartTime < hideTime ) {
			hideStartTime = gameLocal.time - ( hideTime - ( gameLocal.time - hideStartTime ) );
		} else {
			hideStartTime = gameLocal.time;
		}
		hide = true;
	}
}

/*
================
idWeapon::RaiseWeapon
================
*/
void idWeapon::RaiseWeapon( void ) {
	Show();

	if ( hide ) {
		hideStart	= hideDistance;
		hideEnd		= 0.0f;
		if ( gameLocal.time - hideStartTime < hideTime ) {
			hideStartTime = gameLocal.time - ( hideTime - ( gameLocal.time - hideStartTime ) );
		} else {
			hideStartTime = gameLocal.time;
		}
		hide = false;
	}
}

/*
================
idWeapon::HideWeapon
================
*/
void idWeapon::HideWeapon( void ) {
	ClearWeaponAttachment();
	Hide();
	if ( worldModel.GetEntity() ) {
		worldModel.GetEntity()->Hide();
	}
	muzzleFlashEnd = 0;
}

/*
================
idWeapon::ShowWeapon
================
*/
void idWeapon::ShowWeapon( void ) {
	Show();
	if ( worldModel.GetEntity() ) {
		worldModel.GetEntity()->Show();
	}
	if ( lightOn ) {
		MuzzleFlashLight();
	}
}

/*
================
idWeapon::HideWorldModel
================
*/
void idWeapon::HideWorldModel( void ) {
	if ( worldModel.GetEntity() ) {
		worldModel.GetEntity()->Hide();
	}
}

/*
================
idWeapon::ShowWorldModel
================
*/
void idWeapon::ShowWorldModel( void ) {
	if ( worldModel.GetEntity() ) {
		worldModel.GetEntity()->Show();
	}
}

/*
================
idWeapon::OwnerDied
================
*/
void idWeapon::OwnerDied( void ) {
	quickDraw = QD_NONE;
	if ( isLinked ) {
		SetState( "OwnerDied", 0 );
		thread->Execute();
	}

	Hide();
	if ( worldModel.GetEntity() ) {
		worldModel.GetEntity()->Hide();
	}

	// don't clear the weapon immediately since the owner might have killed himself by firing the weapon
	// within the current stack frame
	PostEventMS( &EV_Weapon_Clear, 0 );
}

/*
================
idWeapon::BeginAttack
================
*/
void idWeapon::BeginAttack( void ) {
	if ( quickDraw == QD_ARMED && !ClipTooLowToFire() ) quickDraw = QD_NONE;
	if ( status != WP_OUTOFAMMO ) {
		lastAttack = gameLocal.time;
	}

	if ( !isLinked ) {
		return;
	}

	if ( !WEAPON_ATTACK ) {
		if ( sndHum ) {
			StopSound( SND_CHANNEL_BODY, false );
		}
	}
	WEAPON_ATTACK = true;
}

/*
================
idWeapon::DryFire
================
*/
bool idWeapon::ClipTooLowToFire() const {
	if ( IsBeltFed() ) return AmmoAvailable() == 0;
	if ( clipSize <= 0 || ammoClip < 0 ) return false;
	// RoE's double shotgun consumes one shell in script and one at launch.
	return ammoClip == 0 || ( ammoClip == 1 && weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun_double" ) );
}

bool idWeapon::NeedsAutoReload() const {
	// Wait for the last shot, including its pump or spin-down, to finish.
	// AmmoAvailable includes this magazine but excludes the opposite hand.
	if ( !isLinked || !clipSize || !ClipTooLowToFire() || disabled || WEAPON_LOWERWEAPON ||
	     state != "Idle" || !idealState.IsEmpty() || !IsReady() || ReloadUsesOffhand() ||
	     IsInspecting() || phaseFrame >= 0 || spawnArgs.GetBool("reprisal_pin_cycle") ) return false;
	const int required = weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun_double" ) ? 2 : 1;
	return AmmoAvailable() >= required;
}

// Called from the campaign combat input path, using the player's offhand binding.
void idWeapon::RequestSpinMotor() {
	if ( weaponDef && !idStr::Icmp(weaponDef->GetName(), "weapon_chaingun") &&
	     owner->HasWeaponModule("reprisal_spin_motor_owned") ) spinMotorRequestTime = gameLocal.time;
}

bool idWeapon::UpdateSpinMotor() {
	const bool requested = spinMotorRequestTime == gameLocal.time;
	int phase = spawnArgs.GetInt( "reprisal_motor_phase" ); // 1 accelerating, 2 at firing speed
	// Use the same rotor and clock for a cold trigger pull and offhand pre-spin.
	if ( !requested && !phase && !( WEAPON_ATTACK && CoopScenery::Gore() && weaponDef &&
	     !idStr::Icmp( weaponDef->GetName(), "weapon_chaingun" ) && owner ) ) return false;
	const bool motorOwned=owner->HasWeaponModule("reprisal_spin_motor_owned");
	const bool cluster=owner->HasWeaponModule("reprisal_cluster_owned");
	if ( !motorOwned && !cluster ) return false;
	const bool handoff = requested && state == "Fire" && !WEAPON_ATTACK;
	const bool interrupt = disabled || !IsReady() || IsInspecting() || IsReloading() || WEAPON_LOWERWEAPON ||
		WEAPON_RELOAD || !idealState.IsEmpty() || (state != "Idle" && !handoff) || (WEAPON_ATTACK && RoundsReady() <= 0);
	if ( interrupt || (!requested && !WEAPON_ATTACK) ) {
		if ( phase ) {
			gameLocal.CallObjectFrameCommand( this, "SpinDown" );
			spawnArgs.Delete( "reprisal_motor_phase" );
		}
		return false;
	}

	// Idle and Fire share the stock weapon's rotor. Taking over a released burst
	// keeps its current angle, speed and looping motor sound in both views.
	if ( handoff ) SetState( "Idle", 0 );
	const float *target = reinterpret_cast<const float *>( scriptObject.GetVariable("end_rate", ev_float) );
	const float *speed = reinterpret_cast<const float *>( scriptObject.GetVariable("current_rate", ev_float) );
	if ( !target || !speed ) return false;
	if ( !phase ) {
		if ( !handoff || *target <= 0.0f ) {
			gameLocal.CallObjectFrameCommand( this, "SpinUp" );
			const float *start = reinterpret_cast<const float *>( scriptObject.GetVariable( "spin_start", ev_float ) );
			float *end = reinterpret_cast<float *>( scriptObject.GetVariable( "spin_end", ev_float ) );
			const idDict *motor = gameLocal.FindEntityDefDict( "item_reprisal_spin_motor", false );
			if ( start && end && *target > 0.0f ) {
				const float remaining = idMath::ClampFloat( 0.0f, 1.0f, 1.0f - *speed / *target );
				if ( motorOwned ) *end = *start + remaining * ( motor ? Max( 0.0f, motor->GetFloat( "spin_up_seconds", "2" ) ) : 2.0f );
				else *end += remaining * weaponDef->dict.GetFloat("extraSpinUpSeconds","2.0");
			}
		}
		// If firing stopped on the last wind-up tick, the stock loop has not started yet.
		const bool fired = gameLocal.time - spawnArgs.GetInt("reprisal_motor_next_shot") < gameLocal.msec;
		phase = handoff && fired && *target > 0.0f && *speed >= *target ? 2 : 1;
		spawnArgs.SetInt( "reprisal_motor_phase", phase );
	}
	gameLocal.CallObjectFrameCommand( this, "UpdateBarrel" );
	if ( phase == 1 && *speed >= *target ) {
		StartSound( "snd_spin", SND_CHANNEL_BODY3, 0, false, NULL );
		spawnArgs.SetInt( "reprisal_motor_phase", 2 );
		phase = 2;
	}
	const int next = spawnArgs.GetInt( "reprisal_motor_next_shot" );
	if ( phase == 2 && WEAPON_ATTACK && gameLocal.time >= next ) {
		Event_LaunchProjectiles( 1, weaponDef->dict.GetFloat("spread"), 0.0f, 1.0f, 1.0f );
		// Independent voices let one report continue while the other bank fires.
		// The mixer rejects simultaneous requests for the same shader, even
		// on different channels. Use a second definition of the local samples
		// if this is the stock voice. Preserve explicit add-on replacements.
		if ( cluster && spawnArgs.GetBool("rp_cluster_right") ) {
			const char *voice=spawnArgs.GetString("snd_fire");
			if ( !idStr::Icmp(voice,"player_chaingun_fire") )
				StartSoundShader(declManager->FindSound("reprisal_cluster_right"),SND_CHANNEL_BODY2,0,false,NULL);
			else StartSound("snd_fire",SND_CHANNEL_BODY2,0,false,NULL);
		} else StartSound("snd_fire",SND_CHANNEL_WEAPON,0,false,NULL);
		if ( RoundsReady() == lowAmmo ) StartSound( "snd_lowammo", SND_CHANNEL_ITEM, 0, false, NULL );
	}
	return true;
}

void idWeapon::QueueGaussFire() {
	if ( PlasmaCooling() ) return;
	if ( !isLinked || !IsReady() || IsInspecting() || IsReloading() || WEAPON_LOWERWEAPON ||
	     WEAPON_RELOAD || state != "Idle" || !idealState.IsEmpty() ) return;
	const idDict *shot = gameLocal.FindEntityDefDict( "projectile_reprisal_gauss", false );
	if ( !shot ) return;
	if ( owner->GaussShots() <= 0 ) {
		DryFire();
		return;
	}
	spawnArgs.SetBool( "reprisal_gauss_queued", true );
	idealState = "Fire";
	animBlendFrames = 0;
}

void idWeapon::DryFire() {
	if ( !isLinked || WEAPON_LOWERWEAPON || WEAPON_RELOAD ) return;
	if ( weaponDef && !gameLocal.isMultiplayer && ClipTooLowToFire() ) {
		const char *source = weaponDef->GetName();
		if ( !idStr::Icmp( source, "weapon_shotgun" ) || !idStr::Icmp( source, "weapon_shotgun_double" ) ||
				!idStr::Icmp( source, "weapon_machinegun" ) ) quickDraw = QD_ARMED;
	}
	const int number = animator.GetAnim( "noammo" );
	const idAnim *empty = number ? animator.GetAnim( number ) : NULL;
	const frameCommand_t *sound = NULL;
	if ( empty ) {
		for ( int type = FC_SOUND; type <= FC_SOUND_ITEM; ++type ) {
			if ( empty->FindFrameForFrameCommand( static_cast<frameCommandType_t>( type ), &sound ) == 0 ) break;
			sound = NULL;
		}
	}
	// An idle gun can play its stock empty pose and its first-frame sound together.
	// A tap during shot recovery still has an audible edge without restarting that shot.
	if ( state == "Idle" && empty && !spawnArgs.GetBool( "remakeAnimatedView" ) ) {
		animator.PlayAnim( ANIMCHANNEL_ALL, number, gameLocal.time, 0 );
		animDoneTime = animator.CurrentAnim( ANIMCHANNEL_ALL )->GetEndTime();
		if ( sound ) return;
	}
	const idSoundShader *click = sound ? sound->soundShader : NULL;
	if ( sound && sound->string ) click = declManager->FindSound( spawnArgs.GetString( sound->string->c_str() ) );
	if ( !click ) click = declManager->FindSound( "player_machinegun_empty" );
	StartSoundShader( click, SND_CHANNEL_WEAPON, 0, false, NULL );
}

bool idWeapon::StartPistolQuickDraw() {
	if ( quickDraw != QD_ARMED || !isLinked || !ClipTooLowToFire() || !IsReady() ||
			IsReloading() || WEAPON_LOWERWEAPON || WEAPON_RELOAD ) return false;
	quickDraw = QD_LOWERING;
	PutAway();
	idealState = "Lower";
	animBlendFrames = 1;
	return true;
}

void idWeapon::EndAttack( void ) {
	if ( !WEAPON_ATTACK.IsLinked() ) {
		return;
	}
	if ( WEAPON_ATTACK ) {
		WEAPON_ATTACK = false;
		if ( sndHum ) {
			StartSoundShader( sndHum, SND_CHANNEL_BODY, 0, false, NULL );
		}
	}
	if ( spawnArgs.FindKey("rp_plasma_burst") ) BeginPlasmaVent();
}

/*
================
idWeapon::isReady
================
*/
bool idWeapon::IsReady( void ) const {
	return !hide && !IsHidden() && !spawnArgs.GetBool("rp_tube_cycle") && ( ( status == WP_RELOAD ) || ( status == WP_READY ) || ( status == WP_OUTOFAMMO ) );
}

const char *idWeapon::SoulCubeChamberKey() const {
	if ( gameLocal.isMultiplayer || !weaponDef || !owner ) return NULL;
	if ( !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" ) ) return "reprisal_cube_pump_pending";
	if ( !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun_double" ) ) return "reprisal_cube_double_spent";
	return NULL;
}

bool idWeapon::ShotgunNeedsChamber() const {
	const char *key = SoulCubeChamberKey();
	return key && owner->spawnArgs.GetBool( key );
}

bool idWeapon::ReloadUsesOffhand() const {
	// The tube shotgun briefly reports ready between individual shells.
	return isLinked && ( spawnArgs.GetBool("rp_tube_cycle") || WEAPON_RELOAD || IsReloading() || state == "Reload" || spawnArgs.GetBool( "reprisal_cube_chamber_active" ) ||
	       spawnArgs.GetBool( "reprisal_cube_chamber_requested" ) || spawnArgs.GetBool( "reprisal_cube_reload_requested" ) );
}

bool idWeapon::CanReloadBehindShield() const {
	return weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun_double" );
}

bool idWeapon::IsCyclingShotgun() const {
	return weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" ) &&
	       (state == "Fire" || spawnArgs.GetBool("reprisal_pin_cycle"));
}

bool idWeapon::NeedsSupportHand() const {
	if ( SoulCubeChamberKey() && owner->HasSecurityShieldEquipped() ) {
		if ( IsInspecting() || status == WP_RISING || status == WP_LOWERING ) return true;
		// The tube reload reports WP_READY between inserts and during reload_end.
		// Keep the left hand on the same job for the entire script state.
		return !CanReloadBehindShield() && !IsCyclingShotgun() && ReloadUsesOffhand();
	}
	return IsReloading() || IsInspecting() || ( isLinked && WEAPON_RELOAD ) ||
	       status == WP_RISING || status == WP_LOWERING;
}

/*
================
idWeapon::IsReloading
================
*/
bool idWeapon::IsReloading( void ) const {
	return ( status == WP_RELOAD );
}

/*
================
idWeapon::IsHolstered
================
*/
bool idWeapon::IsHolstered( void ) const {
	return ( status == WP_HOLSTERED );
}

/*
================
idWeapon::ShowCrosshair
================
*/
bool idWeapon::ShowCrosshair( void ) const {
	return !( state == idStr( WP_RISING ) || state == idStr( WP_LOWERING ) || state == idStr( WP_HOLSTERED ) );
}

/*
=====================
idWeapon::CanDrop
=====================
*/
bool idWeapon::CanDrop( void ) const {
	if ( !weaponDef || !worldModel.GetEntity() ) {
		return false;
	}
	const char *classname = weaponDef->dict.GetString( "def_dropItem" );
	if ( !classname[ 0 ] ) {
		return false;
	}
	return true;
}

/*
================
idWeapon::WeaponStolen
================
*/
void idWeapon::WeaponStolen( void ) {
	assert( !gameLocal.isClient );
	if ( projectileEnt ) {
		if ( isLinked ) {
			SetState( "WeaponStolen", 0 );
			thread->Execute();
		}
		projectileEnt = NULL;
	}

	// set to holstered so we can switch weapons right away
	status = WP_HOLSTERED;

	HideWeapon();
}

/*
=====================
idWeapon::DropItem
=====================
*/
idEntity * idWeapon::DropItem( const idVec3 &velocity, int activateDelay, int removeDelay, bool died ) {
	if ( !weaponDef || !worldModel.GetEntity() ) {
		return NULL;
	}
	if ( !allowDrop ) {
		return NULL;
	}
	const char *classname = weaponDef->dict.GetString( "def_dropItem" );
	if ( !classname[0] ) {
		return NULL;
	}
	StopSound( SND_CHANNEL_BODY, true );
	StopSound( SND_CHANNEL_BODY3, true );

	return idMoveableItem::DropItem( classname, worldModel.GetEntity()->GetPhysics()->GetOrigin(), worldModel.GetEntity()->GetPhysics()->GetAxis(), velocity, activateDelay, removeDelay );
}

/***********************************************************************

	Script state management

***********************************************************************/

/*
=====================
idWeapon::SetState
=====================
*/
void idWeapon::SetState( const char *statename, int blendFrames ) {
	const function_t *func;

	if ( !isLinked ) {
		return;
	}

	const idDict *def = weaponDef ? &weaponDef->dict : NULL;
	const bool firing = def && !idStr::Icmp( statename, "Fire" );
	const bool reflexPunch = firing && !def->FindKey("fireFunction") && owner && !idStr::Icmp( scriptObject.GetTypeName(), "weapon_fists" ) && owner->MeleeAttackRate() > 1.0f;
	if ( firing && (reflexPunch || def->FindKey( "fireFunction" )) ) {
		const char *name = reflexPunch ? "reprisalReflexPunch" : def->GetString( "fireFunction" );
		func = gameLocal.program.FindFunction( name );
		if ( !func ) {
			// Late compilation preserves the bytecode offsets of older campaign saves.
			gameLocal.program.CompileFile( reflexPunch ? "script/reprisal_fist_reflex.script" : def->GetString( "fireScript" ) );
			func = gameLocal.program.FindFunction( name );
		}
		if ( !func || func->type->ReturnType()->Type() != ev_void || func->type->NumParameters() != 1 ||
			 !scriptObject.GetTypeDef()->Inherits( func->type->GetParmType( 0 ) ) ) {
			gameLocal.Error( "Invalid %s function '%s' for weapon '%s'", statename, name, weaponDef->GetName() );
		}
	} else {
		func = scriptObject.GetFunction( statename );
	}
	if ( !func ) {
		assert( 0 );
		gameLocal.Error( "Can't find function '%s' in object '%s'", statename, scriptObject.GetTypeName() );
	}

	if ( state == "Reload" && spawnArgs.GetBool( "reprisal_cube_reloaded_shells" ) ) {
		const char *key = SoulCubeChamberKey();
		if ( key && ( !idStr::Icmp( statename, "Idle" ) || !idStr::Icmp( statename, "Fire" ) ) ) {
			owner->spawnArgs.Delete( key );
		}
		spawnArgs.Delete( "reprisal_cube_reloaded_shells" );
	}
	// Latch once for the whole reload, before the script asks for clipSize.
	// An empty shotgun must not gain a chamber after the first pair of shells.
	if ( !idStr::Icmp(statename,"Reload") ) {
		if ( state!="Reload" ) {
			const bool retained=weaponDef && clipSize>0 && ammoClip>0 && !ShotgunNeedsChamber() && CanKeepRound(weaponDef->GetName());
			spawnArgs.SetBool("rp_round_retained",retained);
		}
	} else if ( state=="Reload" ) spawnArgs.Delete("rp_round_retained");
	thread->CallFunction( this, func, true );
	state = statename;

	animBlendFrames = blendFrames;
	if ( g_debugWeapon.GetBool() ) {
		gameLocal.Printf( "%d: weapon state : %s\n", gameLocal.time, statename );
	}

	idealState = "";
}


/***********************************************************************

	Particles/Effects

***********************************************************************/

/*
================
idWeapon::UpdateNozzelFx
================
*/
void idWeapon::UpdateNozzleFx( void ) {
	if ( !nozzleFx ) {
		return;
	}

	//
	// shader parms
	//
	int la = gameLocal.time - lastAttack + 1;
	float s = 1.0f;
	float l = 0.0f;
	if ( la < nozzleFxFade ) {
		s = ((float)la / nozzleFxFade);
		l = 1.0f - s;
	}
	renderEntity.shaderParms[5] = s;
	renderEntity.shaderParms[6] = l;

	if ( ventLightJointView == INVALID_JOINT ) {
		return;
	}

	//
	// vent light
	//
	if ( nozzleGlowHandle == -1 ) {
		memset(&nozzleGlow, 0, sizeof(nozzleGlow));
		if ( owner ) {
			nozzleGlow.allowLightInViewID = owner->entityNumber+1;
		}
		nozzleGlow.pointLight = true;
		nozzleGlow.noShadows = true;
		nozzleGlow.lightRadius.x = nozzleGlowRadius;
		nozzleGlow.lightRadius.y = nozzleGlowRadius;
		nozzleGlow.lightRadius.z = nozzleGlowRadius;
		nozzleGlow.shader = nozzleGlowShader;
		nozzleGlow.shaderParms[ SHADERPARM_TIMESCALE ]	= 1.0f;
		nozzleGlow.shaderParms[ SHADERPARM_TIMEOFFSET ]	= -MS2SEC( gameLocal.time );
		GetGlobalJointTransform( true, ventLightJointView, nozzleGlow.origin, nozzleGlow.axis );
		nozzleGlowHandle = gameRenderWorld->AddLightDef(&nozzleGlow);
	}

	GetGlobalJointTransform( true, ventLightJointView, nozzleGlow.origin, nozzleGlow.axis );

	nozzleGlow.shaderParms[ SHADERPARM_RED ] = nozzleGlowColor.x * s;
	nozzleGlow.shaderParms[ SHADERPARM_GREEN ] = nozzleGlowColor.y * s;
	nozzleGlow.shaderParms[ SHADERPARM_BLUE ] = nozzleGlowColor.z * s;
	gameRenderWorld->UpdateLightDef(nozzleGlowHandle, &nozzleGlow);
}


/*
================
idWeapon::BloodSplat
================
*/
bool idWeapon::BloodSplat( float size ) {
	float s, c;
	idMat3 localAxis, axistemp;
	idVec3 localOrigin, normal;

	if ( hasBloodSplat ) {
		return true;
	}

	hasBloodSplat = true;

	if ( modelDefHandle < 0 ) {
		return false;
	}

	if ( !GetGlobalJointTransform( true, ejectJointView, localOrigin, localAxis ) ) {
		return false;
	}

	localOrigin[0] += gameLocal.random.RandomFloat() * -10.0f;
	localOrigin[1] += gameLocal.random.RandomFloat() * 1.0f;
	localOrigin[2] += gameLocal.random.RandomFloat() * -2.0f;

	normal = idVec3( gameLocal.random.CRandomFloat(), -gameLocal.random.RandomFloat(), -1 );
	normal.Normalize();

	idMath::SinCos16( gameLocal.random.RandomFloat() * idMath::TWO_PI, s, c );

	localAxis[2] = -normal;
	localAxis[2].NormalVectors( axistemp[0], axistemp[1] );
	localAxis[0] = axistemp[ 0 ] * c + axistemp[ 1 ] * -s;
	localAxis[1] = axistemp[ 0 ] * -s + axistemp[ 1 ] * -c;

	localAxis[0] *= 1.0f / size;
	localAxis[1] *= 1.0f / size;

	idPlane		localPlane[2];

	localPlane[0] = localAxis[0];
	localPlane[0][3] = -(localOrigin * localAxis[0]) + 0.5f;

	localPlane[1] = localAxis[1];
	localPlane[1][3] = -(localOrigin * localAxis[1]) + 0.5f;

	const idMaterial *mtr = declManager->FindMaterial( "textures/decals/duffysplatgun" );

	gameRenderWorld->ProjectOverlay( modelDefHandle, localPlane, mtr );

	return true;
}


/***********************************************************************

	Visual presentation

***********************************************************************/

/*
================
idWeapon::MuzzleRise

The machinegun and chaingun will incrementally back up as they are being fired
================
*/
void idWeapon::MuzzleRise( idVec3 &origin, idMat3 &axis ) {
	int			time;
	float		amount;
	idAngles	ang;
	idVec3		offset;

	// The cannon drives the viewmodel back and up, then it settles into
	// the ordinary plasma firing pose. It starts only after a charged orb launches.
	int fired;
	if ( spawnArgs.GetInt("reprisal_cannon_recoil", "-1", fired) ) {
		const int age = gameLocal.time - fired;
		if ( age >= 0 && age < 320 ) {
			const float t = age < 32 ? age / 32.0f : (320 - age) / 288.0f;
			const float amount = t * t * (3.0f - 2.0f * t);
			origin -= axis[0] * (7.5f * amount);
			axis = idAngles(-19.0f * amount, 0, 2.4f * amount).ToMat3() * axis;
		} else {
			spawnArgs.Delete("reprisal_cannon_recoil");
		}
	}
	time = kick_endtime - gameLocal.time;
	if ( time <= 0 ) {
		return;
	}

	if ( muzzle_kick_maxtime <= 0 ) {
		return;
	}

	if ( time > muzzle_kick_maxtime ) {
		time = muzzle_kick_maxtime;
	}

	amount = ( float )time / ( float )muzzle_kick_maxtime;
	ang		= muzzle_kick_angles * amount;
	offset	= muzzle_kick_offset * amount;

	origin = origin - axis * offset;
	axis = ang.ToMat3() * axis;
}

/*
================
idWeapon::ConstructScriptObject

Called during idEntity::Spawn.  Calls the constructor on the script object.
Can be overridden by subclasses when a thread doesn't need to be allocated.
================
*/
idThread *idWeapon::ConstructScriptObject( void ) {
	const function_t *constructor;

	thread->EndThread();

	// call script object's constructor
	constructor = scriptObject.GetConstructor();
	if ( !constructor ) {
		gameLocal.Error( "Missing constructor on '%s' for weapon", scriptObject.GetTypeName() );
	}

	// init the script object's data
	scriptObject.ClearObject();
	thread->CallFunction( this, constructor, true );
	thread->Execute();

	return thread;
}

/*
================
idWeapon::DeconstructScriptObject

Called during idEntity::~idEntity.  Calls the destructor on the script object.
Can be overridden by subclasses when a thread doesn't need to be allocated.
Not called during idGameLocal::MapShutdown.
================
*/
void idWeapon::DeconstructScriptObject( void ) {
	const function_t *destructor;

	if ( !thread ) {
		return;
	}

	// don't bother calling the script object's destructor on map shutdown
	if ( gameLocal.GameState() == GAMESTATE_SHUTDOWN ) {
		return;
	}

	thread->EndThread();

	// call script object's destructor
	destructor = scriptObject.GetDestructor();
	if ( destructor ) {
		// start a thread that will run immediately and end
		thread->CallFunction( this, destructor, true );
		thread->Execute();
		thread->EndThread();
	}

	// clear out the object's memory
	scriptObject.ClearObject();
}

/*
================
idWeapon::UpdateScript
================
*/
bool idWeapon::UpdateSoulCubeChamber() {
	if ( !SoulCubeChamberKey() ) return false;
	const int brassTime = spawnArgs.GetInt( "reprisal_cube_brass_due", "-1" );
	if ( brassTime >= 0 ) {
		if ( WEAPON_LOWERWEAPON || !ReloadUsesOffhand() ) {
			spawnArgs.Delete( "reprisal_cube_brass_due" );
		} else if ( gameLocal.time >= brassTime ) {
			Event_EjectBrass();
			spawnArgs.Delete( "reprisal_cube_brass_due" );
			owner->spawnArgs.Delete( "reprisal_cube_spent_shell" );
		}
	}
	const int recoilEnd = spawnArgs.GetInt( "reprisal_cube_recoil_end", "-1" );
	if ( recoilEnd >= 0 && gameLocal.time >= recoilEnd ) {
		spawnArgs.Delete( "reprisal_cube_recoil_end" );
		if ( state == "Fire" ) {
			// Leave the fore-end movement, shell ejection and sound for the eventual pump.
			idAnimBlend *recoil = animator.CurrentAnim( ANIMCHANNEL_ALL );
			recoil->AllowFrameCommands( false );
			recoil->SetPlaybackRate( gameLocal.time, 0.0f );
			if ( worldModel.GetEntity() ) {
				idAnimBlend *worldRecoil = worldModel.GetEntity()->GetAnimator()->CurrentAnim( ANIMCHANNEL_ALL );
				worldRecoil->AllowFrameCommands( false );
				worldRecoil->SetPlaybackRate( gameLocal.time, 0.0f );
			}
			animDoneTime = gameLocal.time;
		}
	}
	if ( spawnArgs.GetBool( "reprisal_cube_chamber_active" ) ) {
		if ( !WEAPON_LOWERWEAPON && gameLocal.time < animDoneTime ) return true;
		spawnArgs.Delete( "reprisal_cube_chamber_active" );
		if ( !WEAPON_LOWERWEAPON ) {
			owner->spawnArgs.Delete( "reprisal_cube_pump_pending" );
			SetState( "Idle", 2 );
		}
		return false;
	}
	if ( WEAPON_LOWERWEAPON ) {
		spawnArgs.Delete( "reprisal_cube_chamber_requested" );
		spawnArgs.Delete( "reprisal_cube_reload_requested" );
		return false;
	}
	if ( !ShotgunNeedsChamber() || state != "Idle" || !idealState.IsEmpty() || WEAPON_RELOAD || !IsReady() ) return false;
	// Give the cube hand time to clear the fore-end before the weapon retakes it.
	if ( !owner->SoulCubeHandClearForShotgun() ) return false;
	if ( spawnArgs.GetBool( "reprisal_cube_reload_requested" ) ) {
		spawnArgs.Delete( "reprisal_cube_reload_requested" );
		WEAPON_RELOAD = true;
		return false;
	}
	if ( !ammoClip || idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" ) ) return false;
	if ( owner->SoulCubeOffhandSelected() && !owner->soulCubeProjectile.GetEntity() &&
	     !spawnArgs.GetBool( "reprisal_cube_chamber_requested" ) ) return false;

	const char *variant = owner->spawnArgs.GetString( "reprisal_cube_pump_anim", "fire1" );
	int anim = animator.GetAnim( variant );
	if ( !anim ) anim = animator.GetAnim( "fire" );
	if ( !anim ) return false;
	const int offset = idMath::ClampInt( 1, Max( 1, animator.AnimLength( anim ) - 1 ),
		owner->spawnArgs.GetInt( "reprisal_cube_pump_offset", "160" ) );
	const float rate = Max( 0.1f, weaponDef->dict.GetFloat( "fireAnimRate", "1" ) );
	const int elapsed = idMath::Ftoi( offset / rate + 0.5f );
	animator.PlayAnim( ANIMCHANNEL_ALL, anim, gameLocal.time, FRAME2MS( 3 ) );
	idAnimBlend *pump = animator.CurrentAnim( ANIMCHANNEL_ALL );
	pump->SetPlaybackRate( gameLocal.time, rate );
	pump->SetStartTime( gameLocal.time - elapsed );
	animDoneTime = pump->GetEndTime();
	if ( worldModel.GetEntity() ) {
		idAnimator *world = worldModel.GetEntity()->GetAnimator();
		const int worldAnim = world->GetAnim( variant );
		if ( worldAnim ) {
			world->PlayAnim( ANIMCHANNEL_ALL, worldAnim, gameLocal.time, FRAME2MS( 3 ) );
			world->CurrentAnim( ANIMCHANNEL_ALL )->SetPlaybackRate( gameLocal.time, rate );
			world->CurrentAnim( ANIMCHANNEL_ALL )->SetStartTime( gameLocal.time - elapsed );
		}
	}
	spawnArgs.Delete( "reprisal_cube_chamber_requested" );
	spawnArgs.SetBool( "reprisal_cube_chamber_active", true );
	if ( owner->spawnArgs.GetBool( "reprisal_cube_spent_shell" ) ) {
		const int remaining = Max( 0, Min( animDoneTime - gameLocal.time, brassDelay - elapsed ) );
		spawnArgs.SetInt( "reprisal_cube_brass_due", gameLocal.time + remaining );
	}
	return true;
}

void idWeapon::UpdateScript( void ) {
	int	count;

	if ( !isLinked ) {
		return;
	}

	// only update the script on new frames
	if ( !gameLocal.isNewFrame ) {
		return;
	}


	if ( spawnArgs.GetBool("rp_tube_cycle") ) {
		const bool active=owner && owner->health>0 && !WEAPON_LOWERWEAPON && idealState.IsEmpty();
		if ( active && gameLocal.time<animDoneTime ) return;
		spawnArgs.Delete("rp_tube_cycle");
		if ( active ) SetState("Idle",2);
	}
	// The pin owns exactly one fire clip. Let the regular animation events
	// run (including the guarded pump), but never enter script Fire again.
	if ( spawnArgs.GetBool("reprisal_pin_cycle") ) {
		const bool active=owner && owner->health>0 && !WEAPON_LOWERWEAPON && idealState.IsEmpty();
		if ( active && gameLocal.time<animDoneTime ) return;
		spawnArgs.Delete("reprisal_pin_cycle");
		if ( active ) SetState("Idle",2);
	}

	// The first round goes through the stock Fire state. Drive the rest here
	// at the game tick rate, from the current view, without re-entering Idle.
	const int feedDue = spawnArgs.GetInt( "reprisal_feed_next" );
	if ( feedDue > 0 && gameLocal.time >= feedDue ) {
		if ( weaponDef && !idStr::Icmp(weaponDef->GetName(),"weapon_rocketlauncher") &&
		     IsReady() && !WEAPON_LOWERWEAPON && owner && owner->health > 0 && FedRockets() && AmmoAvailable() &&
		     owner->HasWeaponModule("reprisal_rocket_feeder_owned") ) {
			Event_LaunchProjectiles( 1, weaponDef->dict.GetFloat("spread"), 0.0f, 1.0f, 1.0f );
			PlayWeaponAnim( ANIMCHANNEL_ALL, "fire" );
		} else {
			CancelRocketFeed();
		}
	}
	if(!gameLocal.isMultiplayer && (WEAPON_LOWERWEAPON || (state=="Idle" && owner && weaponDef && owner->spawnArgs.FindKey(va("rp_resume_%s",weaponDef->GetName()))))) TrackMagazineSwitch();
	if ( UpdateSoulCubeChamber() || UpdateSpinMotor() ) return;
	if ( IsInspecting() ) {
		// Keep the idle script from cycling over the cosmetic clip. Gameplay input wins immediately.
		if ( idealState.IsEmpty() && state == "Idle" && IsReady() && !WEAPON_LOWERWEAPON &&
				!WEAPON_ATTACK && !WEAPON_RELOAD && gameLocal.time < animDoneTime ) return;
		CancelInspection();
	}

	if ( idealState.Length() ) {
		SetState( idealState, animBlendFrames );
	} else if ( animDoneTime > 0 && gameLocal.time >= animDoneTime && state == "Idle" && weaponDef ) {
		// An interruptible one-shot can finish while the weapon script is still in its idle loop.
		const char *oneShot = weaponDef->dict.GetString( "anim_returnToIdle" );
		const char *playing = animator.CurrentAnim( ANIMCHANNEL_ALL )->AnimFullName();
		if ( ( *oneShot && !idStr::Icmp( playing, oneShot ) ) || !idStr::Icmp( playing, "noammo" ) ) {
			SetState( "Idle", 0 );
		}
	}

	// A requested reload takes priority over a held trigger. Retail shotguns
	// otherwise enter NoAmmo from Idle before their reload check can run.
	if ( !gameLocal.isMultiplayer && clipSize > 0 && WEAPON_RELOAD ) {
		WEAPON_ATTACK = false;
	}

	// update script state, which may call Event_LaunchProjectiles, among other things
	count = 10;
	while( ( thread->Execute() || idealState.Length() ) && count-- ) {
		// happens for weapons with no clip (like grenades)
		if ( idealState.Length() ) {
			SetState( idealState, animBlendFrames );
		}
	}

	// Keep the button press through the current firing or dry-fire animation.
	// The weapon consumes it on entering Reload, or Idle declines it.
	if ( gameLocal.isMultiplayer || clipSize <= 0 || state == "Idle" ) {
		WEAPON_RELOAD = false;
	}
}

/*
================
idWeapon::AlertMonsters
================
*/
void idWeapon::AlertMonsters( const renderLight_t& beam ) {
	trace_t	tr;
	idEntity *ent;
	idVec3 end = beam.origin + beam.axis * beam.target;

	gameLocal.clip.TracePoint( tr, beam.origin, end, CONTENTS_OPAQUE | MASK_SHOT_RENDERMODEL | CONTENTS_FLASHLIGHT_TRIGGER, owner );
	if ( g_debugWeapon.GetBool() ) {
		gameRenderWorld->DebugLine( colorYellow, beam.origin, end, 0 );
		gameRenderWorld->DebugArrow( colorGreen, beam.origin, tr.endpos, 2, 0 );
	}

	if ( tr.fraction < 1.0f ) {
		ent = gameLocal.GetTraceEntity( tr );
		if ( ent->IsType( idAI::Type ) ) {
			static_cast<idAI *>( ent )->TouchedByFlashlight( owner );
		} else if ( ent->IsType( idTrigger::Type ) ) {
			ent->Signal( SIG_TOUCH );
			ent->ProcessEvent( &EV_Touch, owner, &tr );
		}
	}

	// jitter the trace to try to catch cases where a trace down the center doesn't hit the monster
	end += beam.axis * beam.right * idMath::Sin16( MS2SEC( gameLocal.time ) * 31.34f );
	end += beam.axis * beam.up * idMath::Sin16( MS2SEC( gameLocal.time ) * 12.17f );
	gameLocal.clip.TracePoint( tr, beam.origin, end, CONTENTS_OPAQUE | MASK_SHOT_RENDERMODEL | CONTENTS_FLASHLIGHT_TRIGGER, owner );
	if ( g_debugWeapon.GetBool() ) {
		gameRenderWorld->DebugLine( colorYellow, beam.origin, end, 0 );
		gameRenderWorld->DebugArrow( colorGreen, beam.origin, tr.endpos, 2, 0 );
	}

	if ( tr.fraction < 1.0f ) {
		ent = gameLocal.GetTraceEntity( tr );
		if ( ent->IsType( idAI::Type ) ) {
			static_cast<idAI *>( ent )->TouchedByFlashlight( owner );
		} else if ( ent->IsType( idTrigger::Type ) ) {
			ent->Signal( SIG_TOUCH );
			ent->ProcessEvent( &EV_Touch, owner, &tr );
		}
	}
}

// Move the authored left-arm branch as a unit. The magazine or cell,
// receiver, firing hand and muzzle are separate branches.
#include "GuardedShotgun.inl"

void idWeapon::PoseSupportArm( float withdrawal ) {
	if ( supportArmJoint == INVALID_JOINT || withdrawal == lastArmWithdrawal ) return;
	lastArmWithdrawal = withdrawal;
	// The tube weapon parents its visible shell to the support glove.
	// Retain the evaluated shell transform when withdrawing that glove.
	if ( SoulCubeChamberKey() ) {
		animator.ForceUpdate();
		return;
	}
	if ( withdrawal <= 0.0f ) {
		animator.ClearJoint( supportArmJoint );
		return;
	}
	const float reach = 4.0f * withdrawal * ( 1.0f - withdrawal );
	const float below = idMath::ClampFloat( 0.0f, 1.0f, ( withdrawal - 0.62f ) / 0.38f );
	const float parked = below * below * ( 3.0f - 2.0f * below );
	const idVec3 offset( -4.6f * withdrawal - 80.0f * parked, 5.8f * withdrawal + 1.6f * reach, -16.0f * withdrawal );
	const idAngles swing( 19.0f * withdrawal, 8.0f * withdrawal, -5.0f * reach );
	animator.SetJointAxis( supportArmJoint, JOINTMOD_WORLD, swing.ToMat3() );
	animator.SetJointPos( supportArmJoint, JOINTMOD_WORLD, offset );
}

// The ordinary holster dives clear early to make room for a two-handed grip.
// For the shield, roll the wrist first, then tuck the gun below the frame.
static float ShieldWristDrop( float down ) {
	const float fourth = Square( Square( down ) );
	return 0.16f * down + 0.84f * Square( fourth );
}

idVec3 idWeapon::DualDrawOffset( float blend ) const {
	if ( !IsLeftGun() ) {
		// Make room on the right while the support hand reaches for the second gun.
		const float shift = blend * (2.0f - blend);
		return idVec3( dualViewOffset.x, -dualViewOffset.y, dualViewOffset.z ) * shift;
	}
	const float down = 1.0f - blend;
	if ( owner->dualShieldTrack ) {
		const float drop = ShieldWristDrop( down );
		return dualViewOffset + idVec3( -1.6f * down - 2.4f * drop, 2.1f * down + 2.4f * drop, -26.0f * drop );
	}
	// The left wrist rises from its own hip, passing outside the final grip.
	return dualViewOffset + idVec3( -4.0f * down, (4.5f + 4.0f * blend) * down, -26.0f * down );
}

idMat3 idWeapon::DualDrawTilt( float blend ) const {
	const float down = 1.0f - blend;
	if ( owner->dualShieldTrack ) {
		const float drop = ShieldWristDrop( down );
		const float sweep = 4.0f * down * blend;
		return idAngles( 14.0f * drop, 2.0f * down - 3.0f * sweep, -9.0f * down - 8.0f * sweep ).ToMat3();
	}
	return idAngles( 14.0f * down, 2.0f * down, -9.0f * down ).ToMat3();
}

/*
================
idWeapon::PresentWeapon
================
*/
// Heat is an integral of rounds actually launched. Analytical cooling means
// holstering the weapon, pausing and restoring a save require no background job.
static float BarrelTemperature(const idDict &args,bool rotary,int now) {
	const int last=args.GetInt(rotary?"reprisal_rotor_last":"reprisal_smg_last","-8000");
	const float heat=args.GetFloat(rotary?"reprisal_rotor_heat":"reprisal_smg_heat");
	return idMath::ClampFloat(0,1,heat-Max(now-last,0)/(rotary?5200.f:2900.f));
}

void idWeapon::ShotAcoustics() {
	if ( gameLocal.isMultiplayer || !owner || !weaponDef || gameLocal.inCinematic || owner->health<=0 ) return;
	const char *name=weaponDef->GetName();
	const bool rotary=!idStr::Icmp(name,"weapon_chaingun"), automatic=!idStr::Icmp(name,"weapon_machinegun") || !idStr::Icmp(name,"weapon_reaper");
	const int now=gameLocal.time;
	idDict &p=owner->spawnArgs;
	const bool pump=!idStr::Icmp(name,"weapon_shotgun"), pair=!idStr::Icmp(name,"weapon_shotgun_double");
	if ( pump || pair ) borePuff=now+67;
	if ( (pair || !idStr::Icmp(name,"weapon_rocketlauncher")) && !g_skipFX.GetBool() &&
	     cvarSystem->GetCVarInteger("g_ballisticFX")>0 && now-p.GetInt("rp_report_impulse","-500")>=255 ) {
		p.SetInt("rp_report_impulse",now);
		if ( !g_performanceMode.GetBool() && gameLocal.world && GorePressure()<2 )
			gameLocal.world->DisplaceProps(*owner,owner->GetEyePosition(),owner->viewAngles.ToForward(),105.f,true);
	}
	if ( g_decals.GetBool() && (pump || pair || rotary || automatic || !idStr::Icmp(name,"weapon_pistol") ||
	     !idStr::Icmp(name,"weapon_rocketlauncher") || !idStr::Icmp(name,"weapon_plasmagun") || !idStr::Icmp(name,"weapon_bfg")) ) {
		const idStr key=va("rp_wear_%s",name);
		const int wear=p.GetInt(key.c_str());
		if ( wear<360 ) p.SetInt(key.c_str(),Min(360,wear+(rotary || automatic || !idStr::Icmp(name,"weapon_plasmagun")?1:6)));
	}
	if ( rotary || automatic ) {
		idDict &heat=rotary?p:spawnArgs;
		const float before=BarrelTemperature(heat,rotary,now);
		// Both assemblies share the cooling curve, with the input split across two banks.
		const float level=Min(1.f,before+(rotary?(owner->HasWeaponModule("reprisal_cluster_owned")?.017f:.034f):.051f));
		heat.SetFloat(rotary?"reprisal_rotor_heat":"reprisal_smg_heat",level);
		heat.SetInt(rotary?"reprisal_rotor_last":"reprisal_smg_last",now);
		if ( before<.52f && level>=.52f ) p.SetBool(va("rp_soot_%s",name),true);
		if ( g_debugDamage.GetBool() && int(before*3.99f)!=int(level*3.99f) )
			gameLocal.Printf("Barrel energy %s %.2f\n",name,level);
	}
	if ( now<p.GetInt("reprisal_report_next") || cvarSystem->GetCVarBool("s_noSound") || (!automatic && !rotary && idStr::Icmp(name,"weapon_pistol") &&
	     idStr::Icmp(name,"weapon_shotgun") && idStr::Icmp(name,"weapon_shotgun_double") &&
	     idStr::Icmp(name,"weapon_rocketlauncher") && idStr::Icmp(name,"weapon_plasmagun") && idStr::Icmp(name,"weapon_bfg")) ) return;
	// Shared between hands. Five rays at most once per second while stationary.
	const idVec3 eye=owner->GetEyePosition();
	const int area=gameRenderWorld->PointInArea(eye);
	if ( area!=p.GetInt("rp_report_area","-2") || now>=p.GetInt("reprisal_room_next") || (eye-p.GetVector("reprisal_room_sample")).LengthSqr()>Square(135.f) ) {
		static const idVec3 directions[]={idVec3(1,0,0),idVec3(-1,0,0),idVec3(0,1,0),idVec3(0,-1,0),idVec3(0,0,1)};
		float span[5];
		for ( int i=0;i<5;++i ) {
			trace_t t;
			gameLocal.clip.TracePoint(t,eye,eye+directions[i]*960.f,MASK_SOLID,owner);
			span[i]=(t.fraction>=1.f || (t.c.material && (t.c.material->GetSurfaceFlags()&SURF_NOIMPACT)))?960.f:t.fraction*960.f;
		}
		const float width=span[0]+span[1], length=span[2]+span[3];
		// A high shaft is still indoors. The same sealed-area graph as the
		// oxygen system distinguishes an EVA from a tall room on Mars.
		const bool airless=area>=0 && gameLocal.vacuumAreaNum>=0 &&
			gameRenderWorld->AreasAreConnected(gameLocal.vacuumAreaNum,area,PS_BLOCK_AIR);
		const bool open=airless || (span[4]>=959.f && Max(width,length)>1030.f && Min(width,length)>610.f);
		float narrow=Min(width,length);
		// Resolve diagonal corridors only when the cardinal axes suggest a
		// hall. Cache this per room, never per pellet or per barrel.
		if ( !open && narrow>328.f && !g_performanceMode.GetBool() ) {
			for ( int i=0;i<2;++i ) {
				const idVec3 d(452.55f,i?452.55f:-452.55f,0);
				trace_t a,b;
				gameLocal.clip.TracePoint(a,eye,eye+d,MASK_SOLID,owner);
				gameLocal.clip.TracePoint(b,eye,eye-d,MASK_SOLID,owner);
				narrow=Min(narrow,640.f*(a.fraction+b.fraction));
			}
		}
		const int space=open?2:(narrow>350.f || (narrow>256.f && span[4]>188.f && width+length>840.f))?1:0;
		p.SetInt("rp_report_area",area);
		p.SetVector("reprisal_room_sample",eye);
		p.SetInt("reprisal_room_next",now+1000);
		p.SetInt("reprisal_room_size",space);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Early reflections %d %.0f %.0f %.0f\n",space,width,length,span[4]);
	}
	const int space=p.GetInt("reprisal_room_size");
	p.SetInt("reprisal_report_next",now+(space==1?230:152));
	StartSoundShader(declManager->FindSound(space==1?"reprisal_hall":space==2?"reprisal_outdoor":"reprisal_room"),SND_CHANNEL_ANY,0,false,NULL);
}

void idWeapon::HotBarrel(bool visible) {
	if ( !owner || gameLocal.isMultiplayer || !weaponDef ) return;
	const bool rotary=!idStr::Icmp(weaponDef->GetName(),"weapon_chaingun");
	if ( borePuff>=0 && gameLocal.isNewFrame && gameLocal.time>=borePuff ) {
		const int age=gameLocal.time-borePuff;
		borePuff=-1;
		if ( visible && age<146 && !g_skipFX.GetBool() && GorePressure()<3 &&
		     !cvarSystem->GetCVarBool("r_skipParticles") && gameLocal.smokeParticles ) {
			idVec3 tip; idMat3 axis;
			if ( GetGlobalJointTransform(true,barrelJointView,tip,axis) || GetGlobalJointTransform(true,flashJointView,tip,axis) ) {
				OffsetModuleMuzzle(true,tip);
				trace_t clear;
				gameLocal.clip.TracePoint(clear,playerViewOrigin,tip,MASK_SOLID,owner);
				const auto *part=static_cast<const idDeclParticle*>(declManager->FindType(DECL_PARTICLE,"reprisal_barrel_vapour",false));
				if ( clear.fraction>=1.f && part && (tip-playerViewOrigin)*playerViewAxis[0]>5.f ) {
					const bool both=!idStr::Icmp(weaponDef->GetName(),"weapon_shotgun_double") && GorePressure()<2;
					const float seed=(gameLocal.time%509)/509.f;
					for ( int i=0;i<(both?2:1);++i ) {
						const idVec3 vent=tip+playerViewAxis[1]*(both?(i?.87f:-.87f):0.f);
						gameLocal.smokeParticles->EmitSmoke(part,gameLocal.time,i?1.f-seed:seed,vent,playerViewAxis);
					}
				}
			}
		}
	}
	if ( !rotary && idStr::Icmp(weaponDef->GetName(),"weapon_machinegun") && idStr::Icmp(weaponDef->GetName(),"weapon_reaper") ) return;
	idDict &record=rotary?owner->spawnArgs:spawnArgs;
	const int now=gameLocal.time;
	const float level=BarrelTemperature(record,rotary,now);
	if ( rotary && !nozzleFx ) {
		const bool ours=renderEntity.customSkin && !idStr::Icmp(renderEntity.customSkin->GetName(),"skins/reprisal/rotor");
		const bool flash=renderEntity.customSkin && !idStr::Icmp(renderEntity.customSkin->GetName(),"skins/reprisal/chaingun_flash");
		if ( !renderEntity.customSkin || ours || flash ) {
			const float temp=idMath::ClampFloat(0,1,(level-.285f)/.715f);
			const float hot=temp*temp*(3.f-2.f*temp);
			if ( hot>0 && !ours ) {
				renderEntity.customSkin=declManager->FindSkin("skins/reprisal/rotor");
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Barrel skin active\n");
			}
			else if ( hot<=0 && ours ) {
				const char *base=weaponDef->dict.GetString("reprisal_muzzleSkin");
				renderEntity.customSkin=*base?declManager->FindSkin(base):NULL;
			}
			renderEntity.shaderParms[6]=hot;
		}
	}
	if ( !visible || level<.26f || !gameLocal.isNewFrame || g_skipFX.GetBool() || GorePressure()>=3 || now<spawnArgs.GetInt("reprisal_barrel_next") ||
	     cvarSystem->GetCVarBool("r_skipParticles") || !gameLocal.smokeParticles ) return;
	const int elapsed=now-record.GetInt(rotary?"reprisal_rotor_last":"reprisal_smg_last","-8000");
	const bool sustained=level>.59f && elapsed>=0 && elapsed<85 && GorePressure()==0;
	const bool smoke=sustained || (elapsed>=85 && elapsed<1470 && level>.28f);
	const bool shimmer=rotary && GorePressure()<1 && level>.62f && g_goreQuality.GetInteger()>=2 && !cvarSystem->GetCVarBool("r_skipPostProcess");
	if ( !shimmer && !smoke ) return;
	spawnArgs.SetInt("reprisal_barrel_next",now+(sustained?203:shimmer?90:elapsed>690?212:128));
	idVec3 tip; idMat3 axis;
	if ( !GetGlobalJointTransform(true,barrelJointView,tip,axis) && !GetGlobalJointTransform(true,flashJointView,tip,axis) ) return;
	OffsetModuleMuzzle(true,tip);
	if ( (tip-playerViewOrigin)*playerViewAxis[0]<6.f ) return;
	const idVec3 up=-owner->GetPhysics()->GetGravityNormal();
	auto puff=[&](const char *name,const idVec3 &p) {
		const idDeclParticle *part=static_cast<const idDeclParticle*>(declManager->FindType(DECL_PARTICLE,name,false));
		if ( part ) gameLocal.smokeParticles->EmitSmoke(part,now,(now%331)/331.f,p,playerViewAxis);
	};
	if ( shimmer ) puff("reprisal_barrel_ripple",tip+up*2.35f-playerViewAxis[0]*2.1f);
	if ( smoke ) {
		trace_t clear;
		gameLocal.clip.TracePoint(clear,playerViewOrigin,tip,MASK_SOLID,owner);
		if ( clear.fraction>=1.f ) puff("reprisal_barrel_vapour",tip+up*.8f);
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Barrel effects %d %d at %s\n",int(smoke),int(shimmer),tip.ToString(1));
}

bool idWeapon::InterpolateCoopViewModel( renderEntity_t &pose, const renderView_t &view, float fraction, int poseTime ) {
	if ( gameLocal.gameType != GAME_COOP || currentViewModel.tick < 0 || currentViewModel.model != pose.hModel ) {
		return false;
	}
	idVec3 relative = currentViewModel.origin;
	idQuat rotation = currentViewModel.rotation;
	poseTime = currentViewModel.time;
	if ( previousViewModel.model == pose.hModel && previousViewModel.tick == currentViewModel.tick - 1 ) {
		relative.Lerp( previousViewModel.origin, currentViewModel.origin, fraction );
		rotation.Slerp( previousViewModel.rotation, currentViewModel.rotation, fraction );
		poseTime = previousViewModel.time + int( fraction * ( currentViewModel.time - previousViewModel.time ) );
	}
	pose.origin = view.vieworg + relative * view.viewaxis;
	pose.axis = rotation.ToMat3() * view.viewaxis;
	if ( pose.numJoints > 0 ) {
		if ( presentationJointCount != pose.numJoints ) {
			Mem_Free16( presentationJoints );
			presentationJoints = static_cast<idJointMat *>( Mem_Alloc16( pose.numJoints * sizeof( idJointMat ) ) );
			presentationJointCount = pose.numJoints;
		}
		if ( animator.SamplePresentationJoints( poseTime, presentationJoints ) ) {
			pose.joints = presentationJoints;
			static const bool measure = getenv( "COOP_VM_STATS" ) != NULL;
			if ( measure && !IsLeftGun() ) {
				static double start = Sys_MillisecondsPrecise();
				static unsigned int lastPose = 0;
				static int samples = 0, distinct = 0;
				const double now = Sys_MillisecondsPrecise();
				const unsigned int hash = CRC32_BlockChecksum( presentationJoints, pose.numJoints * sizeof( idJointMat ) );
				++samples;
				if ( hash != lastPose ) ++distinct;
				lastPose = hash;
				if ( now - start >= 1000.0 ) {
					gameLocal.Printf( "VIEWMODEL samples %.1f/s changed %.1f/s guiUnique=%d\n", samples * 1000.0 / ( now - start ), distinct * 1000.0 / ( now - start ), pose.gui[0] && pose.gui[0]->IsUniqued() );
					start = now;
					samples = distinct = 0;
				}
			}
		}
	}
	return true;
}

void idWeapon::PresentWeapon( bool showViewModel ) {
	if ( gameLocal.gameType == GAME_COOP && gameLocal.isClient && weaponDef && owner ) {
		idEntity *model = worldModel.GetEntity();
		if ( model && !model->GetBindMaster() && *weaponDef->dict.GetString( "model_world" ) &&
			( IsLeftGun() || *weaponDef->dict.GetString( "joint_attach" ) ) ) {
			InitWorldModel( weaponDef );
			if ( owner->weaponGone || IsHidden() ) model->Hide();
		}
	}
	playerViewOrigin = owner->firstPersonViewOrigin;
	playerViewAxis = owner->firstPersonViewAxis;

	// calculate weapon position based on player movement bobbing
	owner->CalculateViewWeaponPos( viewWeaponOrigin, viewWeaponAxis );
	const float dualBlend = owner->DualDrawFraction( gameLocal.time );
	if ( owner->dualSlot >= 0 ) {
		viewWeaponOrigin += DualDrawOffset( dualBlend ) * playerViewAxis;
		if ( IsLeftGun() && dualBlend < 1.0f ) viewWeaponAxis = DualDrawTilt( dualBlend ) * viewWeaponAxis;
	}

	// hide offset is for dropping the gun when approaching a GUI or NPC
	// This is simpler to manage than doing the weapon put-away animation
	if ( gameLocal.time - hideStartTime < hideTime ) {
		float frac = ( float )( gameLocal.time - hideStartTime ) / ( float )hideTime;
		if ( hideStart < hideEnd ) {
			frac = 1.0f - frac;
			frac = 1.0f - frac * frac;
		} else {
			frac = frac * frac;
		}
		hideOffset = hideStart + ( hideEnd - hideStart ) * frac;
	} else {
		hideOffset = hideEnd;
		if ( hide && disabled ) {
			Hide();
		}
	}
	viewWeaponOrigin += hideOffset * viewWeaponAxis[ 2 ];

	if ( !gameLocal.isMultiplayer ) owner->ApplyHandling( viewWeaponOrigin, viewWeaponAxis, IsLeftGun() );

	// kick up based on repeat firing
	MuzzleRise( viewWeaponOrigin, viewWeaponAxis );
	if ( spawnArgs.FindKey("rp_vent_until") ) PosePlasmaVent();

	// set the physics position and orientation
	GetPhysics()->SetOrigin( viewWeaponOrigin );
	GetPhysics()->SetAxis( viewWeaponAxis );
	UpdateVisuals();

	// update the weapon script
	const int clipBeforeScript = ammoClip;
	UpdateScript();
	if ( gameLocal.isClient && gameLocal.gameType == GAME_COOP && gameLocal.isNewFrame &&
		 owner->entityNumber == gameLocal.localClientNum && ammoClip != clipBeforeScript ) {
		coopClipPredictionTime = gameLocal.time;
	}
	// Empty clips, alternate shots and reloads can end a burst without
	// an input edge. Only a projectile which actually launched arms it.
	if ( spawnArgs.FindKey("rp_plasma_burst") && (!WEAPON_ATTACK || ammoClip == 0) ) BeginPlasmaVent();
	if ( owner && AxeSwingActive() && CoopScenery::GoreRules() ) AdvanceAxe();

	if ( gameLocal.gameType != GAME_COOP || !gameLocal.isClient || gameLocal.isNewFrame ) UpdateGUI();

	// update animation
	if ( CoopScenery::Gore() ) {
		// Two synchronised tracks share the same timings and frame commands.
		// Follow the actual mesh, including on the first frame of an older save.
		if ( weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_reaper" ) ) {
			idAnimBlend *pose = animator.CurrentAnim( ANIMCHANNEL_ALL );
			if ( pose->NumSyncedAnims() == 2 ) {
				const bool tube = renderEntity.hModel && renderEntity.hModel != animator.ModelHandle() &&
					!idStr::IcmpPath( renderEntity.hModel->Name(), weaponDef->dict.GetString( "moduleViewModel" ) );
				pose->SetSyncedAnimWeight( 0, tube ? 0.f : 1.f );
				pose->SetSyncedAnimWeight( 1, tube ? 1.f : 0.f );
			}
		}
		if ( weaponDef && !idStr::Icmp(weaponDef->GetName(), "weapon_rocketlauncher") ) PoseRocketFeed();
		const bool beaming = phaseFrame >= 0 && phaseFrame == gameLocal.time;
		if ( gameLocal.isClient && !gameLocal.isNewFrame ) {
			// Keep the covers still while old ticks are predicted again.
		} else if ( beaming || phaseHatchBlend > 0.0f ) {
			// Hand both joints back immediately to a primary shot, reload or weapon switch.
			float blend = 0.0f;
			if ( state == "Idle" && idealState.IsEmpty() && !IsInspecting() ) {
				const float step = beaming ? gameLocal.msec / 128.0f : -gameLocal.msec / 176.0f;
				blend = idMath::ClampFloat( 0.0f, 1.0f, phaseHatchBlend + step );
			}
			if ( blend != phaseHatchBlend ) PosePhaseHatches( blend );
		}
		float withdrawal = owner->WeaponHandWithdrawal();
		if ( IsLeftGun() ) withdrawal = owner->DualReloadHand( true ) ? 0.0f : 1.0f;
		else if ( owner->dualSlot >= 0 && !ReloadUsesOffhand() ) withdrawal = Max( withdrawal, dualBlend * (2.0f - dualBlend) );
		PoseSupportArm( withdrawal );
	}
	UpdateAnimation();
	if ( gameLocal.isClient && gameLocal.isNewFrame && CoopScenery::Coop() && owner->entityNumber != gameLocal.localClientNum &&
	     !IsLeftGun() && ( coopBeam || phaseFrame >= 0 ) ) PresentPartnerBeam();

	if ( gameLocal.gameType == GAME_COOP && owner->entityNumber == gameLocal.localClientNum && showViewModel && gameLocal.isNewFrame ) {
		if ( currentViewModel.tick != gameLocal.framenum ) {
			previousViewModel = currentViewModel;
		}
		const idMat3 localAxis = owner->firstPersonViewAxis.Transpose();
		currentViewModel.tick = gameLocal.framenum;
		currentViewModel.time = gameLocal.time;
		currentViewModel.model = renderEntity.hModel;
		currentViewModel.origin = ( renderEntity.origin - owner->firstPersonViewOrigin ) * localAxis;
		currentViewModel.rotation = ( renderEntity.axis * localAxis ).ToQuat();
	}

	// only show the surface in player view
	if ( weaponDef && !idStr::Icmp(weaponDef->GetName(),"weapon_reaper") ) {
		// Three independently lit panels. No GUI texture or dynamic light.
		renderEntity.shaderParms[7]=clipSize>0 ? idMath::ClampFloat(0.0f,1.0f,float(ammoClip)/clipSize) : 0.0f;
	}
	renderEntity.mirroredWeapon = IsLeftGun();
	renderEntity.allowSurfaceInViewID = owner->entityNumber+1;

	// crunch the depth range so it never pokes into walls this breaks the machine gun gui
	renderEntity.weaponDepthHack = true;
	renderEntity.handSkin = owner->ArmourGloves();

	HotBarrel(showViewModel && !disabled && !IsHidden());
	// present the model
	if ( showViewModel ) {
		if ( modelDefHandle<0 ) traceLayers=handLayers=wearLayers=0;
		const bool marks=weaponDef && !gameLocal.isMultiplayer && g_bloodEffects.GetBool() &&
			g_decals.GetBool() && g_goreExtras.GetBool();
		const char *type=weaponDef?weaponDef->GetName():"";
		const bool saw=!idStr::Icmp(type,"weapon_chainsaw"), fists=!idStr::Icmp(type,"weapon_fists");
		const char *key=saw?"reprisal_saw_stains":fists?"reprisal_hand_stains":va("reprisal_spray_%s",type);
		const int level=marks ? Min(4,owner->spawnArgs.GetInt(key)) : 0;
		// The right glove keeps the last transferred stains across weapon swaps.
		// Share a moisture clock but project marks once on the current joints.
		const int gloves=marks && !fists ? Min(2,owner->spawnArgs.GetInt("reprisal_hand_stains")) : 0;
		if(modelDefHandle>=0 && (level<traceLayers || gloves<handLayers)) {
			// Partial wash, on a layer transition only. Rebuild the remaining marks once.
			gameRenderWorld->RemoveDecals(modelDefHandle);
			traceLayers=handLayers=wearLayers=0;
			renderEntity.shaderParms[9]=-1.f;
		}
		if ( level || traceLayers || gloves || handLayers ) {
			float wet=level ? corpseGore::GearMoisture(*owner,key) : -1.f;
			if ( gloves ) wet=Max(wet,corpseGore::GearMoisture(*owner,"reprisal_hand_stains"));
			renderEntity.shaderParms[9]=wet;
		}
		Present();
		while ( modelDefHandle>=0 && handLayers<gloves ) {
			const int layer=handLayers++;
			const bool left=layer && !owner->HasSecurityShieldEquipped() && !IsLeftGun();
			const char *hands[]={left?"Lhand":"Rhand",left?"Lhand1":"Rhand1",left?"new_Lhand":"new_Rhand","Rhand"};
			jointHandle_t id=INVALID_JOINT;
			for ( const char *j:hands ) { id=animator.GetJointHandle(j); if ( id>=0 ) break; }
			idVec3 pos; idMat3 wrist;
			if ( id<0 || !GetGlobalJointTransform(true,id,pos,wrist) ) continue;
			idVec3 flow=playerViewAxis[0]-.34f*playerViewAxis[2];
			flow.Normalize();
			idVec3 stain=pos+flow*1.12f;
			const bool pump=!idStr::Icmp(type,"weapon_shotgun");
			if ( pump ) {
				// Along the retail pump's cropped sleeve a projected mark can
				// cover the full arm. Project across the glove instead.
				flow=playerViewAxis[0]*.15f+playerViewAxis[1]*(left?.35f:-.35f)-playerViewAxis[2];
				flow.Normalize();
				stain=pos+playerViewAxis[0]*1.8f;
			}
			const float lateral=owner->spawnArgs.GetFloat(layer?"reprisal_hand_stains_bearing_1":"reprisal_hand_stains_bearing_0");
			ProjectOverlayRotated(stain+playerViewAxis[1]*(.78f*lateral),flow,pump?4.7f:layer?5.4f:6.25f,
			                      "models/reprisal/trace/drying",2.01f+layer*2.7f+.46f*lateral);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Hand transfer %s %d\n",type,layer+1);
		}
		// Finish wear is cosmetic, independent of blood and retained when a
		// model is holstered. Re-project only on a fresh handle or a new tier.
		if ( modelDefHandle>=0 && weaponDef && !gameLocal.isMultiplayer && !fists && wearLayers<7 &&
		     g_decals.GetBool() && !g_performanceMode.GetBool() && GorePressure()<2 ) {
			const int use=owner->spawnArgs.GetInt(va("rp_wear_%s",type));
			const int scratches=(use>=48)+(use>=156)+(use>=360);
			// Low two bits are wear. The third marks a single smoke stain on this mesh.
			if ( !(wearLayers&4) && use>=10 && owner->spawnArgs.GetBool(va("rp_soot_%s",type)) ) {
				const jointHandle_t muzzle=flashJointView!=INVALID_JOINT?flashJointView:barrelJointView;
				idVec3 at; idMat3 ax;
				if ( muzzle!=INVALID_JOINT && GetGlobalJointTransform(true,muzzle,at,ax) ) {
					idVec3 into=-.61f*playerViewAxis[1]-.79f*playerViewAxis[2];
					ProjectOverlayRotated(at-playerViewAxis[0]*2.65f,into,6.2f,"models/reprisal/trace/muzzle_dust",.26f);
					wearLayers|=4;
					if(g_debugDamage.GetBool()) gameLocal.Printf("Muzzle stain %s\n",type);
				}
			}
			while ( (wearLayers&3)<scratches ) {
				const int layer=(wearLayers++)&3;
				const bool axe=!idStr::Icmp(type,"weapon_fireaxe");
				const jointHandle_t id=axe?animator.GetJointHandle("axe"):saw?animator.GetJointHandle("chainsaw"):
					barrelJointView!=INVALID_JOINT?barrelJointView:flashJointView;
				idVec3 pos,dir; idMat3 basis;
				if ( id==INVALID_JOINT || !GetGlobalJointTransform(true,id,pos,basis) ) continue;
				if ( axe ) {
					pos+=idVec3(3.4f-.39f*layer,0,10.7f+1.05f*layer)*basis;
					dir=basis[1];
				} else if ( saw ) {
					pos+=idVec3(1.54f,-.41f,16.f+6.f*layer)*basis;
					dir=basis[0];
				} else {
					pos-=playerViewAxis[0]*(3.25f+2.55f*layer);
					dir=playerViewAxis[1]*-.65f-playerViewAxis[2]*.76f;
					dir.Normalize();
				}
				ProjectOverlayRotated(pos,dir,axe?3.5f:4.7f,"models/reprisal/trace/wear",.41f+1.83f*layer);
			}
		}
		// At most four projections per model handle. Decals follow the animated
		// knuckles, receiver or saw teeth across reloads. Avoid glass and GUIs.
		while ( modelDefHandle>=0 && traceLayers<level ) {
			const int layer=traceLayers++;
			idVec3 origin,normal; idMat3 axis;
			const float shear=owner->spawnArgs.GetFloat(va("%s_bearing_%d",key,layer));
			if ( !idStr::Icmp(type,"weapon_fireaxe") ) {
				const jointHandle_t id=animator.GetJointHandle("axe");
				if ( id==INVALID_JOINT || !GetGlobalJointTransform(true,id,origin,axis) ) continue;
				// Bind the stain to the blade cheek, not the muzzle or hand.
				// Tangent T follows the shaft towards the beard in the carry pose.
				const float offset[]={.78f,-.5f,-1.34f,.09f};
				origin+=axis[0]*(3.64f+.6f*shear)+axis[2]*(11.6f+offset[layer]);
				normal=axis[1];
				idVec3 u,v;
				(-normal).NormalVectors(u,v);
				const float angle=idMath::ATan(axis[2]*u,axis[2]*v)+idMath::TWO_PI+shear*.29f;
				ProjectOverlayRotated(origin,normal,5.75f,"models/reprisal/trace/edge",angle,.89f);
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Edge stain %d\n",layer+1);
				continue;
			}
			if ( saw || fists ) {
				const jointHandle_t id=animator.GetJointHandle(saw?"chainsaw":(layer&1)?"Lhand":"Rhand");
				if ( id==INVALID_JOINT || !GetGlobalJointTransform(true,id,origin,axis) ) continue;
				if ( saw ) {
					const float reach[]={18.0f,28.0f,12.0f,35.0f};
					origin+=idVec3(1.82f,-.49f,reach[layer])*axis;
					normal=axis[0];
				} else {
					normal=playerViewAxis[0];
					origin+=normal*1.35f;
				}
			} else {
				jointHandle_t id=INVALID_JOINT;
				if ( layer&1 ) {
					const char *hands[]={"Rhand","Rhand1","new_Rhand","Lhand","Lhand1","new_Lhand"};
					for ( const char *joint:hands ) {
						id=animator.GetJointHandle(joint);
						if ( id!=INVALID_JOINT ) break;
					}
				}
				const bool hand=id!=INVALID_JOINT;
				if ( !hand ) id=barrelJointView!=INVALID_JOINT ? barrelJointView : flashJointView;
				if ( id==INVALID_JOINT || !GetGlobalJointTransform(true,id,origin,axis) ) continue;
				normal=playerViewAxis[0]*.78f-playerViewAxis[2]*.62f; normal.Normalize();
				if ( !hand ) {
					origin-=playerViewAxis[0]*(layer==0?5.0f:10.0f);
					origin+=playerViewAxis[1]*((layer==0?.58f:-.66f)+.67f*shear);
				}
				else origin+=playerViewAxis[0]*1.6f;
			}
			// Orient positive T down the receiver. Keep a slight variation
			// across the four projections without reversing the flow.
			const float angle=idMath::TWO_PI+shear*.56f+((saw||fists) ? .42f+layer*1.78f : idMath::PI+(layer-1.5f)*.16f);
			ProjectOverlayRotated(origin,normal,saw?15.f:fists?7.5f:(layer&1)?6.6f:9.5f,"models/reprisal/trace/drying",angle);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Gear stain %s %d\n",type,layer+1);
		}
	} else {
		traceLayers=handLayers=wearLayers=0;
		FreeModelDef();
	}

	if ( worldModel.GetEntity() && worldModel.GetEntity()->GetRenderEntity() ) {
		// In mirrors the hand reaches the holster before the gun appears in it.
		if ( IsLeftGun() && dualBlend < 1.0f && showViewModel && !disabled && !owner->IsHidden() &&
		     !owner->spawnArgs.GetInt( "reprisal_dual_reload" ) ) {
			const bool holstered = dualBlend < 0.25f;
			if ( holstered && !worldModel.GetEntity()->IsHidden() ) HideWorldModel();
			if ( !holstered && worldModel.GetEntity()->IsHidden() ) ShowWorldModel();
		}
        // Hide only the world prop while both hands are free. The weapon
        // script remains in control of holstering, reloads and switching.
        if(owner->StowWorldWeaponForHands()){
            if(!worldModel.GetEntity()->IsHidden()){
                HideWorldModel();
                spawnArgs.SetBool("rp_hand_stow",true);
            }
        } else if(spawnArgs.FindKey("rp_hand_stow")) {
            spawnArgs.Delete("rp_hand_stow");
            if(showViewModel && !disabled && !owner->IsHidden() && !IsHolstered() && !IsHidden() &&
                (!IsLeftGun() || dualBlend>=.25f))ShowWorldModel();
        }
		// deal with the third-person visible world model
		// don't show shadows of the world model in first person
		if ( ( gameLocal.isMultiplayer && !owner->ShieldInView() ) || g_showPlayerShadow.GetBool() || pm_thirdPerson.GetBool() ) {
			worldModel.GetEntity()->GetRenderEntity()->suppressShadowInViewID	= 0;
		} else {
			worldModel.GetEntity()->GetRenderEntity()->suppressShadowInViewID	= owner->entityNumber+1;
			worldModel.GetEntity()->GetRenderEntity()->suppressShadowInLightID = LIGHTID_VIEW_MUZZLE_FLASH + owner->entityNumber;
		}
	}

	if ( nozzleFx ) {
		UpdateNozzleFx();
	}

	// muzzle smoke
	if ( showViewModel && !disabled && weaponSmoke && ( weaponSmokeStartTime != 0 ) ) {
		// use the barrel joint if available
		if ( barrelJointView ) {
			GetGlobalJointTransform( true, barrelJointView, muzzleOrigin, muzzleAxis );
			OffsetModuleMuzzle( true, muzzleOrigin );
		} else {
			// default to going straight out the view
			muzzleOrigin = playerViewOrigin;
			muzzleAxis = playerViewAxis;
		}
		// spit out a particle
		if ( !gameLocal.smokeParticles->EmitSmoke( weaponSmoke, weaponSmokeStartTime, gameLocal.random.RandomFloat(), muzzleOrigin, muzzleAxis ) ) {
			weaponSmokeStartTime = ( continuousSmoke ) ? gameLocal.time : 0;
		}
	}

	if ( showViewModel && strikeSmoke && strikeSmokeStartTime != 0 ) {
		// spit out a particle
		if ( !gameLocal.smokeParticles->EmitSmoke( strikeSmoke, strikeSmokeStartTime, gameLocal.random.RandomFloat(), strikePos, strikeAxis ) ) {
			strikeSmokeStartTime = 0;
		}
	}

	// Keep the handheld switch state while an EMP temporarily cuts power to its projector.
	const bool handheldLight = lightOn && !gameLocal.isMultiplayer && weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_flashlight" );
	if ( ( !lightOn && gameLocal.time >= muzzleFlashEnd ) || IsHidden() || ( handheldLight && !owner->WeaponLightPowered() ) ) {
		if ( muzzleFlashHandle != -1 ) {
			gameRenderWorld->FreeLightDef( muzzleFlashHandle );
			muzzleFlashHandle = -1;
		}
		if ( worldMuzzleFlashHandle != -1 ) {
			gameRenderWorld->FreeLightDef( worldMuzzleFlashHandle );
			worldMuzzleFlashHandle = -1;
		}
	} else if ( handheldLight && muzzleFlashHandle == -1 ) {
		MuzzleFlashLight();
	}

	// update the muzzle flash light, so it moves with the gun
	if ( muzzleFlashHandle != -1 ) {
		UpdateFlashPosition();
		gameRenderWorld->UpdateLightDef( muzzleFlashHandle, &muzzleFlash );
		gameRenderWorld->UpdateLightDef( worldMuzzleFlashHandle, &worldMuzzleFlash );

		// wake up monsters with the flashlight
		if ( !gameLocal.isMultiplayer && lightOn && !owner->fl.notarget ) {
			AlertMonsters( muzzleFlash );
		}
	}

	// update the gui light
	if ( guiLight.lightRadius[0] && guiLightJointView != INVALID_JOINT ) {
		GetGlobalJointTransform( true, guiLightJointView, guiLight.origin, guiLight.axis );

		if ( ( guiLightHandle != -1 ) ) {
			gameRenderWorld->UpdateLightDef( guiLightHandle, &guiLight );
		} else {
			guiLightHandle = gameRenderWorld->AddLightDef( &guiLight );
		}
	}

	if ( status != WP_READY && sndHum ) {
		StopSound( SND_CHANNEL_BODY, false );
	}

	UpdateSound();
}

/*
================
idWeapon::EnterCinematic
================
*/
void idWeapon::EnterCinematic( void ) {
	StopPhaseBeam();
	CancelInspection();
	quickDraw = QD_NONE;
	StopSound( SND_CHANNEL_ANY, false );

	if ( isLinked ) {
		SetState( "EnterCinematic", 0 );
		thread->Execute();

		WEAPON_ATTACK		= false;
		WEAPON_RELOAD		= false;
		WEAPON_NETRELOAD	= false;
		WEAPON_NETENDRELOAD	= false;
		if(WEAPON_NETFIRING.IsLinked())
			WEAPON_NETFIRING	= false;
		WEAPON_RAISEWEAPON	= false;
		WEAPON_LOWERWEAPON	= false;
	}

	disabled = true;

	LowerWeapon();
}

/*
================
idWeapon::ExitCinematic
================
*/
void idWeapon::ExitCinematic( void ) {
	disabled = false;

	if ( isLinked ) {
		SetState( "ExitCinematic", 0 );
		thread->Execute();
	}

	RaiseWeapon();
}

/*
================
idWeapon::NetCatchup
================
*/
void idWeapon::NetCatchup( void ) {
	if ( isLinked ) {
		SetState( "NetCatchup", 0 );
		thread->Execute();
	}
}

/*
================
idWeapon::GetZoomFov
================
*/
int	idWeapon::GetZoomFov( void ) {
	return zoomFov;
}

/*
================
idWeapon::GetWeaponAngleOffsets
================
*/
void idWeapon::GetWeaponAngleOffsets( int *average, float *scale, float *max ) {
	*average = weaponAngleOffsetAverages;
	*scale = weaponAngleOffsetScale;
	*max = weaponAngleOffsetMax;
}

/*
================
idWeapon::GetWeaponTimeOffsets
================
*/
void idWeapon::GetWeaponTimeOffsets( float *time, float *scale ) {
	*time = weaponOffsetTime;
	*scale = weaponOffsetScale;
}


/***********************************************************************

	Ammo

***********************************************************************/

/*
================
idWeapon::GetAmmoNumForName
================
*/
ammo_t idWeapon::GetAmmoNumForName( const char *ammoname ) {
	int num;
	const idDict *ammoDict;

	assert( ammoname );

	ammoDict = gameLocal.FindEntityDefDict( "ammo_types", false );
	if ( !ammoDict ) {
		gameLocal.Error( "Could not find entity definition for 'ammo_types'\n" );
	}

	if ( !ammoname[ 0 ] ) {
		return 0;
	}

	if ( !ammoDict->GetInt( ammoname, "-1", num ) ) {
		gameLocal.Error( "Unknown ammo type '%s'", ammoname );
	}

	if ( ( num < 0 ) || ( num >= AMMO_NUMTYPES ) ) {
		gameLocal.Error( "Ammo type '%s' value out of range.  Maximum ammo types is %d.\n", ammoname, AMMO_NUMTYPES );
	}

	return ( ammo_t )num;
}

/*
================
idWeapon::GetAmmoNameForNum
================
*/
const char *idWeapon::GetAmmoNameForNum( ammo_t ammonum ) {
	int i;
	int num;
	const idDict *ammoDict;
	const idKeyValue *kv;
	char text[ 32 ];

	ammoDict = gameLocal.FindEntityDefDict( "ammo_types", false );
	if ( !ammoDict ) {
		gameLocal.Error( "Could not find entity definition for 'ammo_types'\n" );
	}

	sprintf( text, "%d", ammonum );

	num = ammoDict->GetNumKeyVals();
	for( i = 0; i < num; i++ ) {
		kv = ammoDict->GetKeyVal( i );
		if ( kv->GetValue() == text ) {
			return kv->GetKey();
		}
	}

	return NULL;
}

/*
================
idWeapon::GetAmmoPickupNameForNum
================
*/
const char *idWeapon::GetAmmoPickupNameForNum( ammo_t ammonum ) {
	int i;
	int num;
	const idDict *ammoDict;
	const idKeyValue *kv;

	ammoDict = gameLocal.FindEntityDefDict( "ammo_names", false );
	if ( !ammoDict ) {
		gameLocal.Error( "Could not find entity definition for 'ammo_names'\n" );
	}

	const char *name = GetAmmoNameForNum( ammonum );

	if ( name && *name ) {
		num = ammoDict->GetNumKeyVals();
		for( i = 0; i < num; i++ ) {
			kv = ammoDict->GetKeyVal( i );
			if ( idStr::Icmp( kv->GetKey(), name) == 0 ) {
				return kv->GetValue();
			}
		}
	}

	return "";
}

/*
================
idWeapon::AmmoAvailable
================
*/
int idWeapon::AmmoAvailable( void ) const {
	if ( !owner ) return 0;
	const int total = owner->inventory.HasAmmo( ammoType, ammoRequired );
	if ( total <= 0 || !weaponDef || !owner->dualOwned || IsBeltFed() ) return total;
	return Max( 0, total - owner->OtherHandRounds( this, weaponDef->GetName() ) );
}

// Keep the reservation in the weapon's saved dictionary. The script sees the
// physical clip until Fire commits it, so a full tube cannot trigger a reload.
int idWeapon::FedRockets() const {
	return idMath::ClampInt( 0, Min(5, Max(0, ammoClip)), spawnArgs.GetInt("reprisal_feed_count") );
}

void idWeapon::ClearRocketQueue() {
	spawnArgs.Delete( "reprisal_feed_start" );
	spawnArgs.Delete( "reprisal_feed_count" );
	spawnArgs.Delete( "reprisal_feed_release" );
	spawnArgs.Delete( "reprisal_feed_next" );
	spawnArgs.Delete( "reprisal_feed_volley" );
	spawnArgs.Delete( "reprisal_feed_target" );
}

void idWeapon::ClearRocketPose() {
	for ( int i = 1; i <= 4; ++i ) {
		const jointHandle_t joint = animator.GetJointHandle( va("RLROCKET%d",i) );
		if ( joint != INVALID_JOINT ) animator.ClearJoint( joint );
	}
	rocketFeedPosed = false;
}

static const int rocketFeedStepMs = 750;
static const int rocketIndexMs = 350;

void idWeapon::PoseRocketFeed() {
	// Only sample the four magazine joints. Recoil, sound frame commands,
	// arms and the launcher itself remain under the normal script's control.
	float fraction = -1.0f;
	if ( spawnArgs.GetBool("reprisal_feed_hold_pose") ) {
		if ( state == "Fire" ) fraction = 0.0f; // Already indexed at load time.
		else spawnArgs.Delete( "reprisal_feed_hold_pose" );
	}
	const int start = spawnArgs.GetInt( "reprisal_feed_start", "-1" );
	if ( start >= 0 && state == "Idle" && !spawnArgs.GetBool("reprisal_feed_release") &&
	     !WEAPON_LOWERWEAPON && !WEAPON_RELOAD && FedRockets() < Min(5,ammoClip) ) {
		const int remaining = start + (FedRockets()+1)*rocketFeedStepMs - gameLocal.time;
		if ( remaining <= rocketIndexMs ) fraction = idMath::ClampFloat( 0, 1, 1.f-float(remaining)/rocketIndexMs );
	}
	if ( fraction < 0.0f ) {
		if ( rocketFeedPosed ) ClearRocketPose();
		return;
	}
	const int fire = animator.GetAnim( "fire" );
	const idAnim *anim = fire ? animator.GetAnim( fire ) : NULL;
	const idMD5Anim *clip = anim ? anim->MD5Anim(0) : NULL;
	if ( !clip || clip->NumJoints() != animator.NumJoints() || clip->Length() <= 1 ) return;
	int joints[4], count = 0;
	for ( int i = 1; i <= 4; ++i ) {
		const jointHandle_t joint = animator.GetJointHandle( va("RLROCKET%d",i) );
		if ( joint != INVALID_JOINT ) joints[count++] = joint;
	}
	if ( !count ) return;
	idJointQuat *pose = (idJointQuat *)_alloca16( sizeof(idJointQuat)*clip->NumJoints() );
	frameBlend_t frame;
	clip->ConvertTimeToFrame( int((clip->Length()-1)*fraction), 1, frame );
	clip->GetInterpolatedFrame( frame, pose, joints, count );
	for ( int i = 0; i < count; ++i ) {
		const jointHandle_t joint = (jointHandle_t)joints[i];
		animator.SetJointPos( joint, JOINTMOD_LOCAL_OVERRIDE, pose[joint].t );
		animator.SetJointAxis( joint, JOINTMOD_LOCAL_OVERRIDE, pose[joint].q.ToMat3() );
	}
	rocketFeedPosed = true;
}

void idWeapon::CancelRocketFeed() {
	if ( !spawnArgs.FindKey( "reprisal_feed_start" ) ) return;
	if ( FedRockets() && weaponDef && !idStr::Icmp(weaponDef->GetName(), "weapon_rocketlauncher") )
		Event_SetSkin( va("skins/models/weapons/%drox.skin", ammoClip) );
	if ( spawnArgs.GetBool("reprisal_feed_release") ) EndAttack();
	ClearRocketQueue();
}

bool idWeapon::RocketFeedTrigger( bool held, bool wasHeld ) {
	if ( !isLinked || !weaponDef || !IsReady() || WEAPON_LOWERWEAPON || ReloadUsesOffhand() ||
	     IsInspecting() || idStr::Icmp(weaponDef->GetName(), "weapon_rocketlauncher") ) {
		CancelRocketFeed();
		return false;
	}
	if ( spawnArgs.GetInt("reprisal_feed_next") ) return false;
	if ( ammoClip <= 0 ) return held;
	// Deliver a single request to Idle, even if the click fell in the fire delay.
	if ( spawnArgs.GetBool("reprisal_feed_release") ) return true;
	int start = spawnArgs.GetInt( "reprisal_feed_start", "-1" );
	if ( start < 0 ) {
		if ( !held ) return false;
		start = gameLocal.time;
		spawnArgs.SetInt( "reprisal_feed_start", start );
	} else if ( !held && !wasHeld ) {
		CancelRocketFeed();
		return false;
	}
	// Include the release frame. Five steps load five, holding longer
	// keeps all five ready without firing or taking ammunition from reserve.
	const int count = idMath::ClampInt( 0, Min(5, ammoClip), (gameLocal.time - start) / rocketFeedStepMs );
	if ( count != FedRockets() ) {
		spawnArgs.SetInt( "reprisal_feed_count", count );
		Event_SetSkin( va("skins/models/weapons/%drox.skin", ammoClip - count) );
		StartSoundShader( declManager->FindSound("reprisal_feeder_cycle"), SND_CHANNEL_BODY2, 0, false, NULL );
		StartSoundShader( declManager->FindSound("reprisal_feeder_indicator"), SND_CHANNEL_BODY3, 0, false, NULL );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Feeder step %d at %d ms, clip %d\n",count,gameLocal.time-start,ammoClip-count);
	}
	if ( held ) return false;
	// Keep the lock acquired at release for all rounds, even if the player
	// looks away. A recycled entity slot must never receive the old lock.
	if ( idEntity *target = owner->RocketLockTarget() )
		spawnArgs.SetInt( "reprisal_feed_target", gameLocal.GetSpawnId(target) );
	spawnArgs.SetBool( "reprisal_feed_release", true );
	return true;
}

int idWeapon::AmmoInClip( void ) const {
	return ammoClip;
}

bool idWeapon::IsBeltFed() const {
	return !clipSize && !gameLocal.isMultiplayer && weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_chaingun" );
}

// Keep the physical clip at zero in inventory and saves. The stock Idle
// and Fire scripts use ammoInClip() to ask how many shots they can fire.
int idWeapon::RoundsReady() const {
	if ( !IsBeltFed() ) return ammoClip;
	const int available = AmmoAvailable();
	return available < 0 ? 1 : available;
}

/*
================
idWeapon::ResetAmmoClip
================
*/
void idWeapon::ResetAmmoClip( void ) {
	ammoClip = -1;
}

/*
================
idWeapon::GetAmmoType
================
*/
ammo_t idWeapon::GetAmmoType( void ) const {
	return ammoType;
}

/*
================
idWeapon::ClipSize
================
*/
int	idWeapon::ClipSize( void ) const {
	return clipSize;
}

/*
================
idWeapon::LowAmmo
================
*/
int	idWeapon::LowAmmo() const {
	return lowAmmo;
}

/*
================
idWeapon::AmmoRequired
================
*/
int	idWeapon::AmmoRequired( void ) const {
	return ammoRequired;
}

/*
================
idWeapon::WriteToSnapshot
================
*/
void idWeapon::WriteToSnapshot( idBitMsgDelta &msg ) const {
	msg.WriteBits( ammoClip, ASYNC_PLAYER_INV_CLIP_BITS );

	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		msg.WriteBits( worldModel.GetCoopId(), 32 );
	} else {
		msg.WriteBits( worldModel.GetSpawnId(), 32 );
	}
	msg.WriteBits( lightOn, 1 );
	msg.WriteBits( isFiring ? 1 : 0, 1 );
	if ( gameLocal.mpGame.IsGametypeCoopBased() ) {
		const bool beam = phaseFrame >= 0;
		msg.WriteBits( beam, 1 );
		if ( beam ) for ( int i = 0; i < 3; ++i ) msg.WriteFloat( phaseEnd[i] );
	}
}

/*
================
idWeapon::ReadFromSnapshot
================
*/
void idWeapon::ReadFromSnapshot( const idBitMsgDelta &msg ) {
	const int snapshotClip = msg.ReadBits( ASYNC_PLAYER_INV_CLIP_BITS );
	const bool predictedClip = gameLocal.gameType == GAME_COOP && owner && owner->entityNumber == gameLocal.localClientNum;
	if ( !predictedClip || gameLocal.time >= coopClipPredictionTime ) ammoClip = snapshotClip;
	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		worldModel.SetCoopId( msg.ReadBits( 32 ) );
	} else {
		worldModel.SetSpawnId( msg.ReadBits( 32 ) );
	}

	bool snapLight = msg.ReadBits( 1 ) != 0;
	
	const bool snapshotFiring = msg.ReadBits( 1 ) != 0;
	const bool localCoopWeapon = gameLocal.gameType == GAME_COOP && owner && owner->entityNumber == gameLocal.localClientNum;
	if ( !localCoopWeapon ) isFiring = snapshotFiring;
	if ( gameLocal.mpGame.IsGametypeCoopBased() ) {
		const bool beam = msg.ReadBits( 1 ) != 0;
		idVec3 end;
		if ( beam ) for ( int i = 0; i < 3; ++i ) end[i] = msg.ReadFloat();
		if ( !localCoopWeapon ) {
			coopBeam = beam;
			if ( beam ) phaseEnd = end;
		}
	}
#ifdef COOP_TEST
	if (isFiring && owner && getenv("COOP_TEST")) gameLocal.Printf("NET_FIRE p=%d\n",owner->entityNumber);
#endif

	// WEAPON_NETFIRING is only turned on for other clients we're predicting. not for local client
	if ( owner && gameLocal.localClientNum != owner->entityNumber && WEAPON_NETFIRING.IsLinked() ) {

		// immediately go to the firing state so we don't skip fire animations
		if ( !WEAPON_NETFIRING && isFiring ) {
			idealState = "Fire";
		}

		// immediately switch back to idle
		if ( WEAPON_NETFIRING && !isFiring ) {
			idealState = "Idle";
		}

		WEAPON_NETFIRING = isFiring;
	}

	if ( snapLight != lightOn ) {
		if ( gameLocal.gameType != GAME_COOP ) Reload();
		else if ( !localCoopWeapon ) Event_Flashlight( snapLight );
	}
}

/*
================
idWeapon::ClientReceiveEvent
================
*/
bool idWeapon::ClientReceiveEvent( int event, int time, const idBitMsg &msg ) {

	switch( event ) {
		case EVENT_RELOAD: {
			if ( gameLocal.time - time < 1000 ) {
				if ( WEAPON_NETRELOAD.IsLinked() ) {
					WEAPON_NETRELOAD = true;
					WEAPON_NETENDRELOAD = false;
				}
			}
			return true;
		}
		case EVENT_ENDRELOAD: {
			if ( WEAPON_NETENDRELOAD.IsLinked() ) {
				WEAPON_NETENDRELOAD = true;
			}
			return true;
		}
		case EVENT_CHANGESKIN: {
			int index = gameLocal.ClientRemapDecl( DECL_SKIN, msg.ReadInt() );
			//ugly to avoid crash in coop
			if (index != -1) {
				int declTypeCount = declManager->GetNumDecls(DECL_SKIN);
				if (index < 0 || index >= declTypeCount) {
					renderEntity.customSkin = NULL;
					common->Warning("[COOP] index declType out of range at idWeapon::ClientReceiveEvent\n");
				} else {
					renderEntity.customSkin = static_cast<const idDeclSkin *>( declManager->DeclByIndex( DECL_SKIN, index ) );
				}
			} else {
				renderEntity.customSkin = NULL;
			}
			//end ugly
			//renderEntity.customSkin = ( index != -1 ) ? static_cast<const idDeclSkin *>( declManager->DeclByIndex( DECL_SKIN, index ) ) : NULL;
			UpdateVisuals();
			if ( worldModel.GetEntity() ) {
				worldModel.GetEntity()->SetSkin( renderEntity.customSkin );
			}
			return true;
		}
		default:
			break;
	}

	return idEntity::ClientReceiveEvent( event, time, msg );
}

/***********************************************************************

	Script events

***********************************************************************/

/*
===============
idWeapon::Event_Clear
===============
*/
void idWeapon::Event_Clear( void ) {
	Clear();
}

/*
===============
idWeapon::Event_GetOwner
===============
*/
void idWeapon::Event_GetOwner( void ) {
	idThread::ReturnEntity( owner );
}

/*
===============
idWeapon::Event_WeaponState
===============
*/
void idWeapon::Event_WeaponState( const char *statename, int blendFrames ) {
	const function_t *func;

	func = scriptObject.GetFunction( statename );
	if ( !func ) {
		assert( 0 );
		gameLocal.Error( "Can't find function '%s' in object '%s'", statename, scriptObject.GetTypeName() );
	}

	idealState = statename;

	if ( !idealState.Icmp( "Fire" ) ) {
		isFiring = true;
	} else {
		isFiring = false;
	}

	animBlendFrames = blendFrames;
	thread->DoneProcessing();
}

/*
===============
idWeapon::Event_WeaponReady
===============
*/
void idWeapon::Event_WeaponReady( void ) {
	status = WP_READY;
	if ( isLinked ) {
		WEAPON_RAISEWEAPON = false;
	}
	if ( sndHum ) {
		StartSoundShader( sndHum, SND_CHANNEL_BODY, 0, false, NULL );
	}

}

/*
===============
idWeapon::Event_WeaponOutOfAmmo
===============
*/
void idWeapon::Event_WeaponOutOfAmmo( void ) {
	status = WP_OUTOFAMMO;
	if ( isLinked ) {
		WEAPON_RAISEWEAPON = false;
	}
}

/*
===============
idWeapon::Event_WeaponReloading
===============
*/
void idWeapon::Event_WeaponReloading( void ) {
	status = WP_RELOAD;
	if ( !gameLocal.isMultiplayer ) WEAPON_RELOAD = false;
}

/*
===============
idWeapon::Event_WeaponHolstered
===============
*/
void idWeapon::Event_WeaponHolstered( void ) {
	status = WP_HOLSTERED;
	if ( isLinked ) {
		WEAPON_LOWERWEAPON = false;
	}
}

/*
===============
idWeapon::Event_WeaponRising
===============
*/
void idWeapon::Event_WeaponRising( void ) {
	status = WP_RISING;
	if ( isLinked ) {
		WEAPON_LOWERWEAPON = false;
	}
	if ( !IsLeftGun() ) owner->WeaponRisingCallback();
}

/*
===============
idWeapon::Event_WeaponLowering
===============
*/
void idWeapon::Event_WeaponLowering( void ) {
	status = WP_LOWERING;
	if ( isLinked ) {
		WEAPON_RAISEWEAPON = false;
	}
	if ( !IsLeftGun() ) owner->WeaponLoweringCallback();
}

bool idWeapon::PinShotReady() const {
	if ( !owner || gameLocal.isMultiplayer || !isLinked || !weaponDef || IsLeftGun() ||
	     IsReloading() || ShotgunNeedsChamber() || IsCyclingShotgun() ) return false;
	const int count=CanReloadBehindShield() ? 2 : 1;
	const int available=AmmoAvailable();
	return RoundsReady()>=count && (available<0 || available>=count);
}

bool idWeapon::FirePinShot() {
	if ( !PinShotReady() ) return false;
	// GloryStomp already validated contact and owns damage and kill credit.
	// Use the gun's real frame sounds, shell ejection and flash, no projectile.
	Event_UseAmmo(CanReloadBehindShield() ? 2 : 1);
	if ( !idStr::Icmp(weaponDef->GetName(),"weapon_chaingun") ) {
		// The stock "fire" clip is commented out. Index one barrel exactly
		// once, using the same rotor as the motor and the animated add-on.
		if ( float *angle=reinterpret_cast<float*>(scriptObject.GetVariable("barrel_angle",ev_float)) ) {
			*angle+=60.f;
			gameLocal.CallObjectFrameCommand(this,"UpdateBarrel");
		}
		const int anim=spawnArgs.GetBool("remakeAnimatedView")?animator.GetAnim(va("fire%d",1+(RoundsReady()&3))):0;
		if ( anim ) animator.PlayAnim(ANIMCHANNEL_ALL,anim,gameLocal.time,0);
		StartSound("snd_fire",SND_CHANNEL_WEAPON,0,false,NULL);
		animDoneTime=gameLocal.time+158;
	} else PlayWeaponAnim(ANIMCHANNEL_ALL,"fire");
	spawnArgs.SetBool("reprisal_pin_cycle",true);
	if ( !silent_fire ) gameLocal.AlertAI(owner);
	if ( brassDelay>=0 && !SoulCubeChamberKey() ) PostEventMS(&EV_Weapon_EjectBrass,brassDelay);
	if ( !idStr::Icmp(weaponDef->GetName(),"weapon_plasmagun") ) owner->RecordPlasmaBolts(1);
	if ( !lightOn ) MuzzleFlashLight();
	weaponSmokeStartTime=gameLocal.realClientTime;
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Pin shot %s clip %d at %d\n",weaponDef->GetName(),ammoClip,gameLocal.time);
	return true;
}

/*
===============
idWeapon::Event_UseAmmo
===============
*/
void idWeapon::Event_UseAmmo( int amount ) {
	if ( gameLocal.isClient ) {
		return;
	}

	owner->inventory.UseAmmo( ammoType, ( powerAmmo ) ? amount : ( amount * ammoRequired ) );
	if ( clipSize && ammoRequired ) {
		ammoClip -= powerAmmo ? amount : ( amount * ammoRequired );
		if ( ammoClip < 0 ) {
			ammoClip = 0;
		}
	}
}

/*
===============
idWeapon::Event_AddToClip
===============
*/
void idWeapon::Event_AddToClip( int amount ) {
	int ammoAvail;

	if ( gameLocal.isClient ) {
		return;
	}

	const int oldClip = ammoClip;
	ammoClip += amount;
	ammoClip = Min(ammoClip, ReloadLimit());

	ammoAvail = AmmoAvailable();
	if ( ammoAvail >= 0 && ammoClip > ammoAvail ) {
		ammoClip = ammoAvail;
	}
	if ( g_debugWeapon.GetBool() && weaponDef && state=="Reload" )
		gameLocal.Printf("Magazine %s %d => %d (limit %d available %d)\n",weaponDef->GetName(),oldClip,ammoClip,ReloadLimit(),ammoAvail);
	if ( ammoClip > oldClip && state == "Reload" && ShotgunNeedsChamber() ) {
		spawnArgs.SetBool( "reprisal_cube_reloaded_shells", true );
	}
}

/*
===============
idWeapon::Event_AmmoInClip
===============
*/
void idWeapon::Event_AmmoInClip( void ) {
	idThread::ReturnFloat( RoundsReady() );
}

/*
===============
idWeapon::Event_AmmoAvailable
===============
*/
void idWeapon::Event_AmmoAvailable( void ) {
	int ammoAvail = AmmoAvailable();
	idThread::ReturnFloat( ammoAvail );
}

/*
===============
idWeapon::Event_TotalAmmoCount
===============
*/
void idWeapon::Event_TotalAmmoCount( void ) {
	int ammoAvail = owner->inventory.HasAmmo( ammoType, 1 );
	idThread::ReturnFloat( ammoAvail );
}

/*
===============
idWeapon::Event_ClipSize
===============
*/
void idWeapon::Event_ClipSize( void ) {
	idThread::ReturnFloat( state == "Idle" ? MaxLoadedRounds() : ReloadLimit() );
}

/*
===============
idWeapon::Event_AutoReload
===============
*/
void idWeapon::Event_AutoReload( void ) {
	assert( owner );
	if ( !gameLocal.isMultiplayer ) {
		// Dual weapons must use the sequential reload controlled by the player.
		idThread::ReturnFloat( ui_autoReload.GetBool() && !WEAPON_LOWERWEAPON && !owner->DualWielding() );
		return;
	}
	if ( gameLocal.isClient ) {
		idThread::ReturnFloat( 0.0f );
		return;
	}
	idThread::ReturnFloat( gameLocal.userInfo[ owner->entityNumber ].GetBool( "ui_autoReload" ) );
}

/*
===============
idWeapon::Event_NetReload
===============
*/
void idWeapon::Event_NetReload( void ) {
	assert( owner );
	if ( gameLocal.isServer ) {
		ServerSendEvent( EVENT_RELOAD, NULL, false, -1 );
	}
}

/*
===============
idWeapon::Event_NetEndReload
===============
*/
void idWeapon::Event_NetEndReload( void ) {
	assert( owner );
	if ( gameLocal.isServer ) {
		ServerSendEvent( EVENT_ENDRELOAD, NULL, false, -1 );
	}
}

// Some weapons jump directly from Reload to Fire before the script updates status.
static bool IsWeaponHandlingState( const idStr &state ) {
	return state == "Raise" || state == "Lower" || state == "Reload";
}

void idWeapon::Event_PlayAnim( int channel, const char *animname ) {
	PlayWeaponAnim( channel, animname );
	idThread::ReturnInt( 0 );
}

// Secondary input is exclusive with the shield. Use the existing weapon
// "Fire" coroutine for the strike, preserving single-hit stamps and saves.
void idWeapon::CancelAxePower() {
	if ( !spawnArgs.FindKey("reprisal_power_since") ) return;
	spawnArgs.Delete("reprisal_power_since");
	if ( state=="Idle" && idealState.IsEmpty() && !WEAPON_LOWERWEAPON ) {
		const int idle=animator.GetAnim("idle");
		if ( idle ) animator.CycleAnim(ANIMCHANNEL_ALL,idle,gameLocal.time,FRAME2MS(4));
	}
}

bool idWeapon::AxePowerInput( bool held, bool pressed, bool enabled, float available, float capacity, float &spent ) {
	spent=0;
	const int now=gameLocal.time;
	int start=spawnArgs.GetInt("reprisal_power_since","-1");
	if ( start<0 && !pressed ) return false;
	const float cost=capacity * idMath::ClampFloat(0,1,weaponDef ? weaponDef->dict.GetFloat("axePowerCost","0.30") : 0.f);
	if ( !enabled || !weaponDef || idStr::Icmp(weaponDef->GetName(),"weapon_fireaxe") ||
	     state!="Idle" || !idealState.IsEmpty() || !IsReady() || WEAPON_ATTACK || WEAPON_LOWERWEAPON ||
	     available<cost || owner->HasSecurityShieldEquipped() || owner->SoulCubeOffhandPresented() ) {
		CancelAxePower();
		return false;
	}
	const int duration=idMath::ClampInt(350,3000,weaponDef->dict.GetInt("axeChargeMS","750"));
	if ( start<0 ) {
		const int charge=animator.GetAnim("power_charge");
		if ( !charge ) return false;
		start=now;
		spawnArgs.SetInt("reprisal_power_since",start);
		animator.PlayAnim(ANIMCHANNEL_ALL,charge,now,FRAME2MS(2));
		animator.CurrentAnim(ANIMCHANNEL_ALL)->SetPlaybackRate(now,animator.AnimLength(charge)/float(duration));
		if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Fire axe charging %d ms, stamina %.1f\n",duration,available);
	}
	if ( !held ) {
		if ( now-start < duration ) { CancelAxePower(); return false; }
		spawnArgs.Delete("reprisal_power_since");
		spawnArgs.SetInt("reprisal_power_release",now);
		spent=cost;
		if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Fire axe power released %d ms, cost %.1f\n",now-start,cost);
	}
	return true;
}

bool idWeapon::AxeSwingActive() const {
	return state=="Fire" && weaponDef && !idStr::Icmp(weaponDef->GetName(),"weapon_fireaxe");
}

void idWeapon::PlayWeaponAnim( int channel, const char *animname ) {
	int anim = 0;
	idStr axeClip;
	if ( owner && AxeSwingActive() ) {
		const bool diag=!idStr::Icmp(animname,"diagonal");
		const bool low=!idStr::Icmp(animname,"backhand");
		const bool lead=diag || low || !idStr::Icmp(animname,"overhead");
		idDict &swing=owner->spawnArgs;
		if ( lead ) {
			const bool single=owner->HasSecurityShieldEquipped();
			const bool sprint=!single && owner->AI_RUN && owner->usercmd.forwardmove>35 &&
				owner->GetPhysics()->GetLinearVelocity()*playerViewAxis[0]>108.f;
			spawnArgs.SetBool("reprisal_axe_single",single);
			spawnArgs.SetInt("reprisal_arc_step",0);
			spawnArgs.SetInt("reprisal_arc_start",gameLocal.time);
			spawnArgs.SetInt("reprisal_arc_exit",0);
			// Positive rightmove sweeps toward the right. Resolve diagonals by
			// dominant intent, with forward/back winning ties. Lock it until recovery.
			const int x=owner->usercmd.rightmove, y=owner->usercmd.forwardmove;
			const int elapsed=gameLocal.time-spawnArgs.GetInt("reprisal_power_release","-1000");
			const bool power=!single && elapsed>=0 && elapsed<100;
			spawnArgs.Delete("reprisal_power_release");
			int direction=diag?0:low?1:2;
			if ( idMath::Abs(x)>20 && idMath::Abs(x)>idMath::Abs(y) ) direction=x>0?1:0;
			else if ( y>20 ) direction=sprint?3:2;
			else if ( y< -20 ) direction=4;
			swing.SetInt("reprisal_axe_dir",power?5:direction);
			swing.SetInt("reprisal_axe_swing",gameLocal.time);
		}
		if ( lead || idStr::FindText(animname,"_hit")>=0 || idStr::FindText(animname,"_miss")>=0 ) {
			const int edge=swing.GetInt("reprisal_axe_dir");
			axeClip=spawnArgs.GetBool("reprisal_axe_single") ? "short_" : "";
			axeClip+=edge==0?"diagonal":edge==1?"backhand":edge==3?"sprint":edge==4?"rising":edge==5?"power":"overhead";
			if ( !lead ) {
				const int exit=spawnArgs.GetInt("reprisal_arc_exit");
				axeClip+=exit==2?"_lodge":exit==1?"_bounce":idStr::FindText(animname,"_hit")>=0?"_hit":"_miss";
				spawnArgs.SetInt("reprisal_arc_out",gameLocal.time);
				if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Axe exit %s\n",axeClip.c_str());
			}
			animname=axeClip.c_str();
		}
	}
	if ( spawnArgs.GetBool( "remakeAnimatedView" ) ) {
		if ( !RoundsReady() && ( !idStr::Icmp( animname, "raise" ) || !idStr::Icmp( animname, "putaway" ) ||
				!idStr::Icmp( animname, "fire" ) || !idStr::Icmp( animname, "reload_start" ) ) ) {
			anim = animator.GetAnim( va( "%s_empty", animname ) );
		} else if ( ammoClip > 0 && !idStr::Icmp( animname, "reload" ) ) {
			anim = animator.GetAnim( "reload_partial" );
		} else if ( !idStr::Icmp( animname, "reload_loop" ) ) {
			const int reserve = AmmoAvailable();
			const int shells = (reserve<0 ? ReloadLimit() : Min( ReloadLimit(), reserve )) - ammoClip;
			// The singly loaded shell and two alternating double loads share the stock loop slots.
			anim = animator.GetAnim( shells < 2 ? "reload_loop1" : ( ( ammoClip / 2 ) & 1 ? "reload_loop2" : "reload_loop3" ) );
		}
	}
	if ( !anim ) anim = animator.GetAnim( animname );
	if ( !anim ) {
		gameLocal.Warning( "missing '%s' animation on '%s' (%s)", animname, name.c_str(), GetEntityDefName() );
		animator.Clear( channel, gameLocal.time, FRAME2MS( animBlendFrames ) );
		animDoneTime = 0;
	} else {
		if ( !( owner && owner->GetInfluenceLevel() ) ) {
			Show();
		}
		const bool guarded = !gameLocal.isMultiplayer && owner && owner->HasSecurityShieldEquipped();
		const bool vertical = guarded && weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" ) &&
		                      !idStr::Icmp( animname, "fire" );
		float rate = 1.0f;
		if ( owner && weaponDef && !idStr::Icmp( scriptObject.GetTypeName(), "weapon_fists" ) &&
		     (!idStr::Icmp(animname,"punch_left") || !idStr::Icmp(animname,"punch_right")) ) {
			rate = owner->MeleeAttackRate();
			spawnArgs.SetFloat( "reprisal_punch_rate", rate );
		} else if ( weaponDef && !idStr::Icmp( animname, "fire" ) ) {
			rate = weaponDef->dict.GetFloat( "fireAnimRate", "1" );
			// One timeline for pose, pump sound, and the script's animDone.
			if ( vertical ) rate *= .39f;
			if ( spawnArgs.GetInt("reprisal_feed_next") ) rate = 2.5f;
		} else if ( guarded && CanReloadBehindShield() && !idStr::Icmp( animname, "reload_start" ) ) {
			// This clip includes the complete cradle, both inserts, and the return.
			rate = .70f;
		} else if ( weaponDef && !idStr::Icmp( animname, "reload" ) ) {
			// Match belt-change timing across viewmodels, including their sound and frame commands.
			const int duration = weaponDef->dict.GetInt( "reloadDurationMS" );
			if ( duration > 0 ) rate = animator.AnimLength( anim ) / float( duration );
		}
		if ( quickDraw == QD_LOWERING && state == "Lower" && !idStr::Icmp( animname, "putaway" ) ) {
			rate *= 1.9f;
		} else if ( quickDraw == QD_PISTOL_RAISE && state == "Raise" && !idStr::Icmp( animname, "raise" ) ) {
			rate *= 2.4f;
			quickDraw = QD_NONE;
		}
		int resumeMs=0;
		if(channel==ANIMCHANNEL_ALL && state=="Reload" && !idStr::Icmp(animname,"reload") && MagazineReload()) {
			const char *type=weaponDef->GetName();
			const idStr key=va("rp_resume_%s",type);
			const int pct=owner->spawnArgs.GetInt(key);
			if(pct>0 && ammoClip==owner->spawnArgs.GetInt(va("rp_prior_%s",type))) {
				resumeMs=int(.01f*idMath::ClampInt(0,79,pct)*animator.AnimLength(anim)/Max(.01f,rate));
				animBlendFrames=4;
				if(g_debugWeapon.GetBool()) gameLocal.Printf("Magazine resumed %s %d pct clip=%d\n",type,pct,ammoClip);
			}
			owner->spawnArgs.Delete(key);
			owner->spawnArgs.Delete(va("rp_prior_%s",type));
		}
		animator.PlayAnim( channel, anim, gameLocal.time, FRAME2MS( animBlendFrames ) );
		animator.CurrentAnim( channel )->SetPlaybackRate( gameLocal.time, rate );
		animDoneTime = animator.CurrentAnim( channel )->GetEndTime();
		if(resumeMs) {
			animator.CurrentAnim(channel)->SetStartTime(gameLocal.time-resumeMs);
			animDoneTime=animator.CurrentAnim(channel)->GetEndTime();
		}
		if ( channel==ANIMCHANNEL_ALL && owner && weaponDef && !gameLocal.isMultiplayer && !owner->DualWielding() &&
		     !idStr::Icmp(animname,"reload") ) {
			const char *gun=weaponDef->GetName();
			const int reserve=AmmoAvailable()-ammoClip;
			const bool detachable=!idStr::Icmp(gun,"weapon_pistol") || !idStr::Icmp(gun,"weapon_machinegun") ||
				!idStr::Icmp(gun,"weapon_reaper") || !idStr::Icmp(gun,"weapon_plasmagun");
			const bool last=detachable && reserve>0 && reserve<=MaxLoadedRounds()-ammoClip;
			spawnArgs.SetInt("rp_last_end",last?animDoneTime:0);
			if ( last ) {
				spawnArgs.SetInt("rp_last_begin",gameLocal.time);
				if(g_debugDamage.GetBool()) gameLocal.Printf("Last magazine %s reserve=%d\n",gun,reserve);
			}
		}
		if ( vertical && channel == ANIMCHANNEL_ALL && brassDelay >= 0 && !ShotgunNeedsChamber() ) {
			// At the catch of the downstroke on the 32-frame master. Use the actual
			// duration so this event cannot drift when a different clip is selected.
			PostEventMS( &EV_Weapon_EjectBrass, ( animDoneTime - gameLocal.time ) * 17 / 31 );
		}
		if ( channel == ANIMCHANNEL_ALL && !idStr::Icmp( animname, "fire" ) && ShotgunNeedsChamber() &&
		     !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" ) ) {
			const int recoil = idMath::ClampInt( 55, 150, ( animDoneTime - gameLocal.time ) / 5 );
			owner->spawnArgs.Set( "reprisal_cube_pump_anim", animator.CurrentAnim( channel )->AnimFullName() );
			owner->spawnArgs.SetInt( "reprisal_cube_pump_offset", Max( 1, int( recoil * rate ) ) );
			spawnArgs.SetInt( "reprisal_cube_recoil_end", gameLocal.time + recoil );
		} else if ( !gameLocal.isMultiplayer && owner && state == "Reload" && !idStr::Icmp( animname, "reload_end" ) &&
		            weaponDef && !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" ) && owner->spawnArgs.GetBool( "reprisal_cube_spent_shell" ) ) {
			spawnArgs.SetInt( "reprisal_cube_brass_due", gameLocal.time + ( animDoneTime - gameLocal.time ) / 3 );
		}
		if ( worldModel.GetEntity() ) {
			anim = worldModel.GetEntity()->GetAnimator()->GetAnim( animname );
			if ( anim ) {
				worldModel.GetEntity()->GetAnimator()->PlayAnim( channel, anim, gameLocal.time, FRAME2MS( animBlendFrames ) );
				worldModel.GetEntity()->GetAnimator()->CurrentAnim( channel )->SetPlaybackRate( gameLocal.time, rate );
				if(resumeMs) worldModel.GetEntity()->GetAnimator()->CurrentAnim(channel)->SetStartTime(gameLocal.time-resumeMs);
			}
		}
	}
	animBlendFrames = 0;
}

/*
===============
idWeapon::Event_PlayCycle
===============
*/
void idWeapon::Event_PlayCycle( int channel, const char *animname ) {
	int anim = 0;
	if ( !RoundsReady() && spawnArgs.GetBool( "remakeAnimatedView" ) && !idStr::Icmp( animname, "idle" ) ) {
		anim = animator.GetAnim( "idle_empty" );
	}
	if ( !anim ) anim = animator.GetAnim( animname );
	if ( !anim ) {
		gameLocal.Warning( "missing '%s' animation on '%s' (%s)", animname, name.c_str(), GetEntityDefName() );
		animator.Clear( channel, gameLocal.time, FRAME2MS( animBlendFrames ) );
		animDoneTime = 0;
	} else {
		if ( !( owner && owner->GetInfluenceLevel() ) ) {
			Show();
		}
		animator.CycleAnim( channel, anim, gameLocal.time, FRAME2MS( animBlendFrames ) );
		animDoneTime = animator.CurrentAnim( channel )->GetEndTime();
		if ( worldModel.GetEntity() ) {
			anim = worldModel.GetEntity()->GetAnimator()->GetAnim( animname );
			worldModel.GetEntity()->GetAnimator()->CycleAnim( channel, anim, gameLocal.time, FRAME2MS( animBlendFrames ) );
		}
	}
	animBlendFrames = 0;
	idThread::ReturnInt( 0 );
}

void idWeapon::Event_WeaponAnimFrame( int channel ) {
	idThread::ReturnFloat( animator.CurrentAnim( channel )->GetFrameNumber( gameLocal.time ) );
}

/*
===============
idWeapon::Event_AnimDone
===============
*/
void idWeapon::Event_AnimDone( int channel, int blendFrames ) {
	float blendTime = FRAME2MS( blendFrames );
	if ( blendFrames > 0 && (IsWeaponHandlingState( state ) || (state == "Fire" && !idStr::Icmp(scriptObject.GetTypeName(),"weapon_fists"))) ) {
		const float rate = animator.CurrentAnim( channel )->GetPlaybackRate();
		if ( rate > 0.0f ) {
			blendTime /= rate;
		}
	}
	if ( animDoneTime - blendTime <= gameLocal.time ) {
		idThread::ReturnInt( true );
	} else {
		idThread::ReturnInt( false );
	}
}

/*
===============
idWeapon::Event_SetBlendFrames
===============
*/
void idWeapon::Event_SetBlendFrames( int channel, int blendFrames ) {
	animBlendFrames = blendFrames;
}

/*
===============
idWeapon::Event_GetBlendFrames
===============
*/
void idWeapon::Event_GetBlendFrames( int channel ) {
	idThread::ReturnInt( animBlendFrames );
}

/*
================
idWeapon::Event_Next
================
*/
void idWeapon::Event_Next( void ) {
	// change to another weapon if possible
	owner->NextBestWeapon();
}

/*
================
idWeapon::Event_SetSkin
================
*/
void idWeapon::Event_SetSkin( const char *skinname ) {
	const idDeclSkin *skinDecl;

	if ( (!skinname || !*skinname) && CoopScenery::Gore() && weaponDef ) {
		skinname = weaponDef->dict.GetString( "reprisal_muzzleSkin" );
	}
	if ( !skinname || !skinname[ 0 ] ) {
		skinDecl = NULL;
	} else {
		skinDecl = declManager->FindSkin( skinname );
	}

	renderEntity.customSkin = skinDecl;
	UpdateVisuals();

	if ( worldModel.GetEntity() ) {
		worldModel.GetEntity()->SetSkin( skinDecl );
	}

	if ( gameLocal.isServer ) {
		idBitMsg	msg;
		byte		msgBuf[MAX_EVENT_PARAM_SIZE];

		msg.Init( msgBuf, sizeof( msgBuf ) );
		msg.WriteInt( ( skinDecl != NULL ) ? gameLocal.ServerRemapDecl( -1, DECL_SKIN, skinDecl->Index() ) : -1 );
		ServerSendEvent( EVENT_CHANGESKIN, &msg, false, -1 );
	}
}

/*
================
idWeapon::Event_Flashlight
================
*/
void idWeapon::Event_Flashlight( int enable ) {
	if ( enable ) {
		lightOn = true;
		MuzzleFlashLight();
	} else {
		lightOn = false;
		muzzleFlashEnd = 0;
	}
}

/*
================
idWeapon::Event_GetLightParm
================
*/
void idWeapon::Event_GetLightParm( int parmnum ) {
	if ( ( parmnum < 0 ) || ( parmnum >= MAX_ENTITY_SHADER_PARMS ) ) {
		gameLocal.Error( "shader parm index (%d) out of range", parmnum );
	}

	idThread::ReturnFloat( muzzleFlash.shaderParms[ parmnum ] );
}

/*
================
idWeapon::Event_SetLightParm
================
*/
void idWeapon::Event_SetLightParm( int parmnum, float value ) {
	if ( ( parmnum < 0 ) || ( parmnum >= MAX_ENTITY_SHADER_PARMS ) ) {
		gameLocal.Error( "shader parm index (%d) out of range", parmnum );
	}

	muzzleFlash.shaderParms[ parmnum ]		= value;
	worldMuzzleFlash.shaderParms[ parmnum ]	= value;
	UpdateVisuals();
}

/*
================
idWeapon::Event_SetLightParms
================
*/
void idWeapon::Event_SetLightParms( float parm0, float parm1, float parm2, float parm3 ) {
	muzzleFlash.shaderParms[ SHADERPARM_RED ]			= parm0;
	muzzleFlash.shaderParms[ SHADERPARM_GREEN ]			= parm1;
	muzzleFlash.shaderParms[ SHADERPARM_BLUE ]			= parm2;
	muzzleFlash.shaderParms[ SHADERPARM_ALPHA ]			= parm3;

	worldMuzzleFlash.shaderParms[ SHADERPARM_RED ]		= parm0;
	worldMuzzleFlash.shaderParms[ SHADERPARM_GREEN ]	= parm1;
	worldMuzzleFlash.shaderParms[ SHADERPARM_BLUE ]		= parm2;
	worldMuzzleFlash.shaderParms[ SHADERPARM_ALPHA ]	= parm3;

	UpdateVisuals();
}

/*
================
idWeapon::Event_CreateProjectile
================
*/
void idWeapon::Event_CreateProjectile( void ) {
	if ( !gameLocal.isClient ) {
		projectileEnt = NULL;
		gameLocal.SpawnEntityDef( projectileDict, &projectileEnt, false );
		if ( spawnArgs.GetBool( "reprisal_suction_intent" ) ) {
			if ( projectileEnt ) projectileEnt->spawnArgs.SetBool( "reprisal_suction", true );
			spawnArgs.Delete( "reprisal_suction_intent" );
		}
		if ( projectileEnt ) {
			projectileEnt->SetOrigin( GetPhysics()->GetOrigin() );
			projectileEnt->Bind( owner, false );
			projectileEnt->Hide();
		}
		idThread::ReturnEntity( projectileEnt );
	} else {
		idThread::ReturnEntity( NULL );
	}
}

/*
================
idWeapon::Event_LaunchProjectiles
================
*/
static void RepelBFGEnemies( idPlayer *owner, const idVec3 &forward, const idDict &module ) {
	const float radius = module.GetFloat( "repel_radius", "160" );
	const float travel = module.GetFloat( "repel_distance", "96" );
	if ( radius <= 0.0f || travel <= 0.0f || gameLocal.inCinematic ) return;

	const idVec3 origin = owner->GetPhysics()->GetAbsBounds().GetCenter();
	idEntity *nearby[MAX_GENTITIES];
	const int count = gameLocal.clip.EntitiesTouchingBounds( idBounds( origin ).Expand( radius ), CONTENTS_BODY, nearby, MAX_GENTITIES );
	for ( int i = 0; i < count; ++i ) {
		idEntity *ent = nearby[i];
		if ( !ent->IsType( idAI::Type ) || ent->IsHidden() || !ent->fl.takedamage || ent->health <= 0 || ent->GetBindMaster() ) continue;
		idAI *actor = static_cast<idAI *>( ent );
		if ( actor->team == owner->team ) continue;

		const idBounds &bounds = actor->GetPhysics()->GetAbsBounds();
		idVec3 closest = origin;
		closest.Clamp( bounds[0], bounds[1] );
		const float distance = ( closest - origin ).Length();
		idVec3 contact;
		if ( distance >= radius || !actor->CanDamage( origin, contact ) ) continue;

		idVec3 away = bounds.GetCenter() - origin;
		if ( away.Normalize() < 0.001f ) away = forward;
		const float mass = Max( 1.0f, actor->GetPhysics()->GetMass() );
		const float weight = idMath::ClampFloat( 0.3f, 1.0f, 150.0f / mass );
		actor->RepelFromBFG( away, travel * weight * ( 1.0f - distance / radius ) );
	}
}

// One horizontal fan per successful release. Each front travels through the
// normal projectile collision path, including doors, and expires independently.
static void LaunchBFGDispersal( idPlayer *owner, const idVec3 &muzzle, const idMat3 &aim, const idVec3 &push, const idDict &module ) {
	const idDict *shard = gameLocal.FindEntityDefDict( module.GetString( "def_wave" ), false );
	if ( !shard ) return;
	const int count = idMath::ClampInt( 2, 21, module.GetInt( "wave_count", "11" ) );
	const float arc = DEG2RAD( module.GetFloat( "wave_degrees", "80" ) );
	for ( int i = 0; i < count; ++i ) {
		const float angle = arc * ( float(i) / (count - 1) - 0.5f );
		const idVec3 dir = aim[0] * idMath::Cos( angle ) + aim[1] * idMath::Sin( angle );
		idEntity *ent = NULL;
		if ( !gameLocal.SpawnEntityDef( *shard, &ent, false ) || !ent || !ent->IsType( idProjectile::Type ) ) continue;
		idProjectile *bolt = static_cast<idProjectile *>( ent );
		bolt->Create( owner, muzzle, dir );
		bolt->Launch( muzzle, dir, push );
	}
}

void idWeapon::Event_LaunchProjectiles( int num_projectiles, float spread, float fuseOffset, float launchPower, float dmgPower ) {
	idProjectile	*proj;
	idEntity		*ent;
	int				i;
	idVec3			dir;
	float			ang;
	float			spin;
	float			distance;
	trace_t			tr;
	idVec3			start;
	idVec3			muzzle_pos;
	idBounds		ownerBounds, projBounds;

	if ( PlasmaCooling() ) {
		spawnArgs.Delete("reprisal_gauss_queued");
		return;
	}
	const bool gauss = spawnArgs.GetBool( "reprisal_gauss_queued" );
	const idDict *alt = NULL;
	if ( gauss ) {
		spawnArgs.Delete( "reprisal_gauss_queued" );
		if ( !owner->CanUseGauss() ) return;
		alt = gameLocal.FindEntityDefDict( "projectile_reprisal_gauss", false );
		if ( !alt ) return;
		spread = 0.0f;
		num_projectiles = 1;
	}
	const idDict &shotDef = alt ? *alt : projectileDict;
	const idDict *dispersal = NULL;
	if ( CoopScenery::Gore() && !idStr::Icmp( weaponDef->GetName(), "weapon_bfg" ) && owner->HasWeaponModule( "reprisal_bfg_dispersal_owned" ) ) {
		dispersal = gameLocal.FindEntityDefDict( "item_reprisal_bfg_dispersal", false );
	}
	if ( IsHidden() ) {
		return;
	}

	if ( ShotgunNeedsChamber() ) return;
	if ( !shotDef.GetNumKeyVals() ) {
		const char *classname = weaponDef->dict.GetString( "classname" );
		gameLocal.Warning( "No projectile defined on '%s'", classname );
		return;
	}

	const bool cubeInHand = owner->SoulCubeOffhandPresented() && !owner->soulCubeProjectile.GetEntity();
	if ( (!gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP) && (owner->HasSecurityShieldEquipped() || cubeInHand || owner->DualWielding()) && weaponDef->dict.FindKey( "shieldSpread" ) ) {
		spread = weaponDef->dict.GetFloat( "shieldSpread" );
	}

	const bool pump = CoopScenery::Gore() && !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" );
	const bool slug = pump && SlugSelected();
	// Keep the original pickup and ownership ID so fitted chokes carry over from earlier saves.
	if ( slug ) {
		const idDict *pistol = gameLocal.FindEntityDefDict( "weapon_pistol", false );
		spread = pistol ? pistol->GetFloat( "spread" ) : 0.0f;
		num_projectiles = 1;
	} else if ( pump && owner->HasWeaponModule( "reprisal_shotgun_piercing_owned" ) )
		spread = weaponDef->dict.GetFloat( "chokeSpread", "4.5" );
	const bool penetratingPellets = CoopScenery::Gore() && !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun_double" ) &&
		owner->HasWeaponModule( "reprisal_doomstick_brake_owned" );
	const bool optic = pump && owner->HasWeaponModule( "reprisal_shotgun_optic_owned" );
	int feederVolley = 0, feederRemaining = 0, feederTarget = 0;
	bool feederShot = false;

	// avoid all ammo considerations on an MP client
	if ( !gameLocal.isClient ) {

		// check if we're out of ammo or the clip is empty
		int ammoAvail = AmmoAvailable();
		if ( gauss ? !owner->SpendGaussShot() : ( !ammoAvail || ( clipSize != 0 && ammoClip <= 0 ) ) ) {
			return;
		}
		if ( CoopScenery::Gore() && spawnArgs.GetBool("reprisal_feed_release") &&
		     !idStr::Icmp(weaponDef->GetName(), "weapon_rocketlauncher") && owner->HasWeaponModule("reprisal_rocket_feeder_owned") ) {
			feederShot = true;
			num_projectiles = 1;
			feederTarget = spawnArgs.GetInt("reprisal_feed_target");
			feederVolley = spawnArgs.GetInt("reprisal_feed_volley");
			feederRemaining = Max(0, Min(FedRockets(), ammoAvail < 0 ? ammoClip : ammoAvail) - 1);
			if ( FedRockets() ) spawnArgs.SetBool( "reprisal_feed_hold_pose", true );
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Feeder fire at %d ms, left %d, clip %d, total %d\n",
				gameLocal.time-spawnArgs.GetInt("reprisal_feed_start"),feederRemaining,ammoClip-1,ammoAvail-1);
			if ( feederRemaining ) {
				const int previous = spawnArgs.GetInt("reprisal_feed_next");
				spawnArgs.SetInt( "reprisal_feed_count", feederRemaining );
				spawnArgs.SetInt( "reprisal_feed_next", (previous ? previous : gameLocal.time) + 120 );
			} else {
				ClearRocketQueue();
			}
			WEAPON_ATTACK = false;
		}

		// if this is a power ammo weapon ( currently only the bfg ) then make sure
		// we only fire as much power as available in each clip
		if ( powerAmmo ) {
			// power comes in as a float from zero to max
			// if we use this on more than the bfg will need to define the max
			// in the .def as opposed to just in the script so proper calcs
			// can be done here.
			dmgPower = ( int )dmgPower + 1;
			if ( dmgPower > ammoClip ) {
				dmgPower = ammoClip;
			}
		}

		const char *chamber = SoulCubeChamberKey();
		if ( chamber && owner->SoulCubeOffhandPresented() && !owner->soulCubeProjectile.GetEntity() ) {
			owner->spawnArgs.SetBool( chamber, true );
		}
		if ( !gauss ) owner->inventory.UseAmmo( ammoType, powerAmmo ? dmgPower : ammoRequired );
		if ( !gauss && clipSize && ammoRequired ) {
			ammoClip -= powerAmmo ? dmgPower : 1;
			if ( !gameLocal.isMultiplayer && ammoClip >= 0 && ammoClip < 3 && !idStr::Icmp( weaponDef->GetName(), "weapon_machinegun" ) ) {
				StartSoundShader( declManager->FindSound( machinegunTails[ammoClip] ), SND_CHANNEL_ANY, 0, false, NULL );
			}
		}

	} else if ( CoopScenery::Coop() && spawnArgs.GetBool("reprisal_feed_release") &&
	            !idStr::Icmp(weaponDef->GetName(), "weapon_rocketlauncher") && owner->HasWeaponModule("reprisal_rocket_feeder_owned") ) {
		// The rocket itself comes from the server. Keep the same volley clock here.
		const int left = Max(0, FedRockets() - 1);
		if ( FedRockets() ) spawnArgs.SetBool( "reprisal_feed_hold_pose", true );
		if ( left ) {
			const int previous = spawnArgs.GetInt("reprisal_feed_next");
			spawnArgs.SetInt( "reprisal_feed_count", left );
			spawnArgs.SetInt( "reprisal_feed_next", (previous ? previous : gameLocal.time) + 120 );
		} else {
			ClearRocketQueue();
		}
		WEAPON_ATTACK = false;
	}

	// Remember successful rounds from either trigger path. Releasing primary and
	// adopting an already-spinning gun must respect the same shot interval.
	const bool twin=!idStr::Icmp(weaponDef->GetName(),"weapon_chaingun") && owner->HasWeaponModule("reprisal_cluster_owned");
	const bool rightBank=twin && !spawnArgs.GetBool("rp_cluster_right","1");
	if ( twin ) spawnArgs.SetBool("rp_cluster_right",rightBank);
	if ( twin || (!idStr::Icmp(weaponDef->GetName(), "weapon_chaingun") && owner->HasWeaponModule("reprisal_spin_motor_owned")) ) {
		const int next = spawnArgs.GetInt( "reprisal_motor_next_shot" );
		const bool onSchedule = spawnArgs.GetInt("reprisal_motor_phase") == 2 && next <= gameLocal.time && gameLocal.time - next <= gameLocal.msec;
		const float carry = onSchedule ? spawnArgs.GetFloat( "reprisal_motor_interval_fraction" ) : 0.0f;
		const float period = 1000.0f / Max( 1.0f, weaponDef->dict.GetFloat( "roundsPerSecond" ) * (twin ? 2.f : 1.f) ) + carry;
		const int interval = Max( 1, static_cast<int>( period ) );
		spawnArgs.SetFloat( "reprisal_motor_interval_fraction", period - interval );
		spawnArgs.SetInt( "reprisal_motor_next_shot", (onSchedule ? next : gameLocal.time) + interval );
	}

	// The campaign chaingun fires from a timed script loop that spins the barrel independently.
	if ( spawnArgs.GetBool( "remakeAnimatedView" ) && !idStr::Icmp( weaponDef->GetName(), "weapon_chaingun" ) ) {
		const int fire = animator.GetAnim( va( "fire%d", 1 + ( RoundsReady() & 3 ) ) );
		if ( fire ) animator.PlayAnim( ANIMCHANNEL_ALL, fire, gameLocal.time, 0 );
	}

	if ( !silent_fire ) {
		// wake up nearby monsters
		gameLocal.AlertAI( owner );
	}

	// set the shader parm to the time of last projectile firing,
	// which the gun material shaders can reference for single shot barrel glows, etc
	renderEntity.shaderParms[ SHADERPARM_DIVERSITY ]	= gameLocal.random.CRandomFloat();
	if ( rightBank ) spawnArgs.SetInt("rp_cluster_flash",gameLocal.realClientTime);
	else renderEntity.shaderParms[ SHADERPARM_TIMEOFFSET ] = -MS2SEC( gameLocal.realClientTime );

	if ( CoopScenery::Gore() && weaponDef->dict.FindKey( "reprisal_muzzleSkin" ) ) {
		const float showFlash = g_muzzleFlash.GetBool() ? 1.0f : 0.0f;
		renderEntity.shaderParms[ SHADERPARM_MODE ] = showFlash;
		if ( worldModel.GetEntity() ) worldModel.GetEntity()->SetShaderParm( SHADERPARM_MODE, showFlash );
	}
	if ( worldModel.GetEntity() ) {
		worldModel.GetEntity()->SetShaderParm( SHADERPARM_DIVERSITY, renderEntity.shaderParms[ SHADERPARM_DIVERSITY ] );
		worldModel.GetEntity()->SetShaderParm( SHADERPARM_TIMEOFFSET, renderEntity.shaderParms[ SHADERPARM_TIMEOFFSET ] );
	}

	// calculate the muzzle position
	if ( barrelJointView != INVALID_JOINT && ( twin || owner->DualWielding() || shotDef.GetBool( "launchFromBarrel" ) ) ) {
		// Use the simulation barrel for projectiles regardless of the offhand pose.
		GetGlobalJointTransform( true, barrelJointView, muzzleOrigin, muzzleAxis, false );
	} else {
		// go straight out of the view
		muzzleOrigin = playerViewOrigin;
		muzzleAxis = playerViewAxis;
	}

	idVec3 convergence=vec3_origin;
	if ( twin ) {
		ClusterMuzzle(true,rightBank,false,muzzleOrigin);
		// Converge at what the player is aiming at, without changing angular spread.
		trace_t focus;
		gameLocal.clip.TracePoint(focus,playerViewOrigin,playerViewOrigin+playerViewAxis[0]*4096.f,MASK_SHOT_RENDERMODEL,owner);
		idVec3 aim=focus.endpos-muzzleOrigin;
		if ( aim*playerViewAxis[0]>8.f ) {
			aim.Normalize();
			convergence=aim-playerViewAxis[0];
		}
	}

	// add some to the kick time, incrementally moving repeat firing weapons back
	if ( kick_endtime < gameLocal.realClientTime ) {
		kick_endtime = gameLocal.realClientTime;
	}
	kick_endtime += muzzle_kick_time;
	if ( kick_endtime > gameLocal.realClientTime + muzzle_kick_maxtime ) {
		kick_endtime = gameLocal.realClientTime + muzzle_kick_maxtime;
	}

	if ( gameLocal.isClient ) {

		// predict instant hit projectiles
		if ( shotDef.GetBool( "net_instanthit" ) ) {
			float spreadRad = DEG2RAD( spread );
			muzzle_pos = muzzleOrigin + playerViewAxis[ 0 ] * 2.0f;
			for( i = 0; i < num_projectiles; i++ ) {
				ang = idMath::Sin( spreadRad * gameLocal.random.RandomFloat() );
				spin = (float)DEG2RAD( 360.0f ) * gameLocal.random.RandomFloat();
				dir = playerViewAxis[ 0 ] + playerViewAxis[ 2 ] * ( ang * idMath::Sin( spin ) ) - playerViewAxis[ 1 ] * ( ang * idMath::Cos( spin ) );
				dir.Normalize();
				gameLocal.clip.Translation( tr, muzzle_pos, muzzle_pos + dir * 4096.0f, NULL, mat3_identity, MASK_SHOT_RENDERMODEL, owner );
				if ( tr.fraction < 1.0f ) {
					idProjectile::ClientPredictionCollide( this, projectileDict, tr, vec3_origin, true );
				}
			}
		}

	} else {

		ownerBounds = owner->GetPhysics()->GetAbsBounds();

		const idDict *launchDef = &shotDef;
		idEntityPtr<idEntity> releaseLock;
		if ( feederTarget && (!releaseLock.SetSpawnId(feederTarget) || !releaseLock.GetEntity() ||
		     releaseLock.GetEntity()->health <= 0 || releaseLock.GetEntity()->IsHidden()) ) feederTarget = 0;
		if ( !idStr::Icmp( weaponDef->GetName(), "weapon_rocketlauncher" ) &&
		     (feederShot ? feederTarget != 0 : owner->RocketLockTarget() != NULL) ) {
			const idDict *guided = gameLocal.FindEntityDefDict( "projectile_reprisal_guided_rocket", false );
			if ( guided ) {
				launchDef = guided;
				if ( projectileEnt ) {
					projectileEnt->PostEventMS( &EV_Remove, 0 );
					projectileEnt = NULL;
				}
			}
		}
		if ( pump && g_debugDamage.GetBool() ) gameLocal.Printf("Pump %s count=%d spread=%.2f clip=%d\n",
			slug ? "slug" : "pellets",num_projectiles,spread,ammoClip);
		owner->AddProjectilesFired( num_projectiles );
		if ( HasInstalledModule() ) {
			dmgPower *= weaponDef->dict.GetFloat( "moduleDamageScale", "1" );
		}

		if ( gauss ) {
			if ( projectileEnt ) { projectileEnt->PostEventMS( &EV_Remove, 0 ); projectileEnt = NULL; }
			spawnArgs.SetBool( "reprisal_gauss_mute_plasma", true );
			if ( worldModel.GetEntity() ) worldModel.GetEntity()->spawnArgs.SetBool( "reprisal_gauss_mute_plasma", true );
			StartSoundShader( declManager->FindSound( shotDef.GetString( "snd_discharge" ) ), SND_CHANNEL_BODY3, 0, false, NULL );
		} else if ( CoopScenery::Gore() && !idStr::Icmp( weaponDef->GetName(), "weapon_plasmagun" ) ) {
			// A lowered model can skip its fire frame. The next primary shot has its own report.
			spawnArgs.Delete( "reprisal_gauss_mute_plasma" );
			if ( worldModel.GetEntity() ) worldModel.GetEntity()->spawnArgs.Delete( "reprisal_gauss_mute_plasma" );
		}
		float spreadRad = DEG2RAD( spread );
		for( i = 0; i < num_projectiles; i++ ) {
			ang = idMath::Sin( spreadRad * gameLocal.random.RandomFloat() );
			spin = (float)DEG2RAD( 360.0f ) * gameLocal.random.RandomFloat();
			dir = playerViewAxis[ 0 ] + playerViewAxis[ 2 ] * ( ang * idMath::Sin( spin ) ) - playerViewAxis[ 1 ] * ( ang * idMath::Cos( spin ) );
			if ( twin ) dir+=convergence;
			dir.Normalize();

			if ( projectileEnt ) {
				ent = projectileEnt;
				ent->Show();
				ent->Unbind();
				projectileEnt = NULL;
			} else {
				gameLocal.SpawnEntityDef( *launchDef, &ent, false );
			}

			if ( !ent || !ent->IsType( idProjectile::Type ) ) {
				const char *projectileName = weaponDef->dict.GetString( "def_projectile" );
				gameLocal.Error( "'%s' is not an idProjectile", projectileName );
			}

			if ( shotDef.GetBool( "net_instanthit" ) ) {
				// don't synchronize this on top of the already predicted effect
				ent->fl.networkSync = false;
				ent->fl.coopNetworkSync = false;
			}

			proj = static_cast<idProjectile *>(ent);
			// Quick throws use the same projectile definition but bypass this weapon script.
			if ( CoopScenery::Gore() && launchPower > 0.0f && !proj->spawnArgs.GetBool( "reprisal_suction" ) && !idStr::Icmp( weaponDef->GetName(), "weapon_handgrenade" ) ) {
				proj->spawnArgs.SetBool( "reprisal_grenade_enemy_contact", true );
			}
			if ( penetratingPellets ) proj->spawnArgs.SetBool( "reprisal_pierces_actors", true );
			if ( optic ) proj->spawnArgs.SetBool( "reprisal_optic_pellet", true );
			if ( slug ) proj->spawnArgs.Set( "def_damage", "damage_reprisal_slug" );
			proj->Create( owner, muzzleOrigin, dir );
			if ( feederTarget ) proj->spawnArgs.SetInt( "reprisal_burst_target", feederTarget );
			if ( feederRemaining || feederVolley ) {
				if ( !feederVolley ) {
					feederVolley = gameLocal.GetSpawnId( proj );
					spawnArgs.SetInt( "reprisal_feed_volley", feederVolley );
				}
				proj->spawnArgs.SetInt( "reprisal_feeder_volley", feederVolley );
			}

			projBounds = proj->GetPhysics()->GetBounds().Rotate( proj->GetPhysics()->GetAxis() );

			// make sure the projectile starts inside the bounding box of the owner
			if ( i == 0 ) {
				muzzle_pos = muzzleOrigin + playerViewAxis[0] * ( dispersal ? dispersal->GetFloat( "tip_distance", "5.5" ) : 2.0f );
				// DG: sometimes the assertion in idBounds::operator-(const idBounds&) triggers
				//     (would get bounding box with negative volume)
				//     => check that before doing ownerBounds - projBounds (equivalent to the check in the assertion)
				idVec3 obDiff = ownerBounds[1] - ownerBounds[0];
				idVec3 pbDiff = projBounds[1] - projBounds[0];
				bool boundsSubLegal =  obDiff.x > pbDiff.x && obDiff.y > pbDiff.y && obDiff.z > pbDiff.z;
				if ( boundsSubLegal && ( ownerBounds - projBounds ).RayIntersection( muzzle_pos, playerViewAxis[0], distance ) ) {
					start = muzzle_pos + distance * playerViewAxis[0];
				} else {
					start = ownerBounds.GetCenter();
				}
				if ( twin ) start=playerViewOrigin; // clip the full path around corners
				gameLocal.clip.Translation( tr, start, muzzle_pos, proj->GetPhysics()->GetClipModel(), proj->GetPhysics()->GetClipModel()->GetAxis(), MASK_SHOT_RENDERMODEL, owner );
				muzzle_pos = tr.endpos;
			}

			if ( twin && g_debugDamage.GetBool() ) gameLocal.Printf("Cluster t=%d bank=%s clip=%d origin=%s\n",
				gameLocal.time,rightBank?"R":"L",RoundsReady(),muzzle_pos.ToString(2));
			if ( dispersal ) proj->spawnArgs.SetFloat( "reprisal_bfg_beam_scale", dispersal->GetFloat( "beam_damage_scale", "2" ) );
			proj->Launch( muzzle_pos, dir, pushVelocity, fuseOffset, launchPower, dmgPower );
			if ( gauss ) spawnArgs.SetInt( "reprisal_cannon_recoil", gameLocal.time );
			// The stock script handles an overload separately. A released orb
			// triggers the fan and the close-range push together exactly once.
			if ( dispersal && i == 0 ) {
				RepelBFGEnemies( owner, playerViewAxis[0], *dispersal );
				LaunchBFGDispersal( owner, muzzle_pos, playerViewAxis, pushVelocity, *dispersal );
			}
		}
		if ( gameLocal.world && (!idStr::Icmp(weaponDef->GetName(),"weapon_machinegun") ||
		     !idStr::Icmp(weaponDef->GetName(),"weapon_chaingun")) )
			gameLocal.world->BarrelHeat(*this,muzzleOrigin,muzzleAxis[0]);
		if ( CoopScenery::Gore() && !idStr::Icmp( weaponDef->GetName(), "weapon_plasmagun" ) ) {
			spawnArgs.SetBool("rp_plasma_burst",true);
			if ( !gauss ) owner->RecordPlasmaBolts( num_projectiles );
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Plasma shot %s t%d clip%d orb%d\n",IsLeftGun()?"left":"right",gameLocal.time,ammoClip,gauss);
		}

		ShotAcoustics();
		LastRoundCue();
		// toss the brass
		if ( brassDelay >= 0 ) {
			if ( ShotgunNeedsChamber() && !idStr::Icmp( weaponDef->GetName(), "weapon_shotgun" ) ) {
				owner->spawnArgs.SetBool( "reprisal_cube_spent_shell", true );
			} else if ( !pump || !owner->HasSecurityShieldEquipped() ) {
				// The guarded pump schedules its event in PlayWeaponAnim.
				PostEventMS( &EV_Weapon_EjectBrass, brassDelay );
			}
		}
	}

	// add the light for the muzzleflash
	if ( !lightOn ) {
		MuzzleFlashLight();
	}

	owner->WeaponFireFeedback( &weaponDef->dict );

	// reset muzzle smoke
	weaponSmokeStartTime = gameLocal.realClientTime;
}

/*
=====================
idWeapon::Event_Melee
=====================
*/
// Both side lanes start at the same eye position as the stock trace. Each one stops at its first obstruction.
static idEntity *TwinChainContacts( const idPlayer &owner, const idVec3 &start, const idMat3 &axis,
		float reach, float halfWidth, trace_t &primary, trace_t &secondary ) {
	idEntity *first = primary.fraction < 1.0f ? gameLocal.GetTraceEntity(primary) : NULL;
	for ( int side = -1; side <= 1; side += 2 ) {
		idVec3 direction = axis[0] * reach + axis[1] * ( side * halfWidth );
		direction.Normalize();
		trace_t lane;
		gameLocal.clip.TracePoint( lane, start, start + direction * reach, MASK_SHOT_RENDERMODEL, &owner );
		idEntity *actor = lane.fraction < 1.0f ? gameLocal.GetTraceEntity(lane) : NULL;
		if ( !actor || actor == first || !actor->IsType(idAI::Type) || actor->IsHidden() || !actor->fl.takedamage ||
		     actor->health <= 0 || static_cast<idAI *>(actor)->team == owner.team ) continue;
		if ( first && first != gameLocal.world ) {
			secondary = lane;
			return actor;
		}
		primary = lane;
		first = actor;
	}
	return NULL;
}

bool idWeapon::CutSawTarget( idEntity *target, const idDict *twin, const trace_t &contact ) {
	if ( !target || !target->IsType(idAI::Type) || target->health <= 0 || !target->fl.takedamage ||
	     !CoopScenery::GoreRules() || !g_bloodEffects.GetBool() ||
	     idStr::Icmp(weaponDef->GetName(), "weapon_chainsaw") ) return false;
	idAI &victim = *static_cast<idAI *>(target);
	if ( !victim.AllowsLimbWound() ) return false;
	if ( victim.team == owner->team || !corpseGore::HasSawSeam(victim) ) return false;
	const jointHandle_t joint = animator.GetJointHandle("chainsaw");
	idVec3 origin;
	idMat3 axis;
	if ( joint == INVALID_JOINT || !GetGlobalJointTransform(true, joint, origin, axis) ) return false;
	// Centerline of the stock chain in the animated saw joint, in model units.
	const float reach = meleeDistance * owner->PowerUpModifier(MELEE_DISTANCE);
	const idVec3 heel = origin + idVec3(1.82f,-0.49f,15.35f) * axis;
	const idVec3 tip = origin + idVec3(1.82f,-0.49f,40.0f) * axis;
	bool waist = corpseGore::SawBladeCut(victim, *owner, heel, tip, axis[0], reach, 0);
	if ( twin ) {
		const idVec3 base = origin + twin->GetVector("mount_view_offset") * axis;
		const idMat3 blade = twin->GetMatrix("mount_view_axis") * axis;
		if ( corpseGore::SawBladeCut(victim, *owner, base, base + blade[0]*24.9f, blade[1], reach, 1) ) waist = true;
	}
	// During the recoil frames the visible teeth can lift above the bite.
	// Honor the actual melee trace too, but only on the waist of this victim,
	// never on an intervening arm or the neighbouring Twin-Chain target.
	if ( !waist && contact.fraction < 1 && gameLocal.GetTraceEntity(contact) == &victim )
		waist = corpseGore::SawWaistHit( victim, CLIPMODEL_ID_TO_JOINT_HANDLE( contact.c.id ), contact.c.point );
	return waist;
}

// Only non-damageable support surfaces belong to the end of the downswing.
// Actors, breakables and walls still resolve on the original contact frame.
static bool AxeFloor( const trace_t &tr, const idEntity *target, const idVec3 &down ) {
	return tr.fraction < 1.f && tr.c.normal * down < -.65f && target && !target->fl.takedamage &&
		!target->IsType(idActor::Type) && !target->IsType(idAFAttachment::Type) &&
		!target->spawnArgs.GetBool("remakeCorpse") && !target->spawnArgs.GetBool("bleed") &&
		(!tr.c.material || !(tr.c.material->GetSurfaceFlags() & SURF_NOIMPACT));
}

void idWeapon::LandPowerAxe() {
	// The axe is a scaled first-person rig. Extend the ray through the
	// actual bevel, not the reticle, up to the normal melee reach. Recheck
	// the floor here so stepping off a ledge cannot leave an impact in air.
	const jointHandle_t joint=animator.GetJointHandle("axe");
	idVec3 grip;
	idMat3 axis;
	if ( joint==INVALID_JOINT || !GetGlobalJointTransform(true,joint,grip,axis) ) return;
	idVec3 ray=grip + axis[0]*6.56f + axis[2]*10.94f - playerViewOrigin;
	if ( ray.Normalize()<=0.f ) return;
	const float reach=meleeDistance*owner->PowerUpModifier(MELEE_DISTANCE);
	trace_t tr;
	gameLocal.clip.TracePoint(tr,playerViewOrigin,playerViewOrigin+ray*reach,MASK_SOLID,owner);
	const bool landed=tr.fraction<1.f && AxeFloor(tr,gameLocal.GetTraceEntity(tr),owner->GetPhysics()->GetGravityNormal());
	if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Axe ground age %d ray %s fraction %.3f landed %d at %s\n",
		gameLocal.time-spawnArgs.GetInt("reprisal_arc_start"),ray.ToString(3),tr.fraction,int(landed),tr.endpos.ToString(1));
	if ( !landed ) return;

	// This clip starts at the same pose as frame 7 of power_hit/power_miss.
	// Only the ground response runs here. Never apply melee damage twice.
	PlayWeaponAnim(ANIMCHANNEL_ALL,"power_land");
	owner->spawnArgs.SetInt("reprisal_axe_bite",gameLocal.time);
	int surface=tr.c.material ? tr.c.material->GetSurfaceType() : SURFTYPE_NONE;
	if ( surface==SURFTYPE_NONE ) surface=GetDefaultSurfaceType();
	const char *sound=meleeDef->dict.GetString(va("snd_%s",gameLocal.sufaceTypeNames[surface]));
	if ( !*sound ) sound=meleeDef->dict.GetString("snd_metal");
	if ( *sound ) StartSoundShader(declManager->FindSound(sound),SND_CHANNEL_BODY,0,CoopScenery::Host(),NULL);
	if ( CoopScenery::Host() ) {
		corpseGore::EmitDrops((surface==SURFTYPE_METAL || surface==SURFTYPE_RICOCHET) ? "rp_metal" :
			surface==SURFTYPE_WOOD ? "rp_wood" : "rp_chip",tr.c.point+tr.c.normal*.8f,tr.c.normal,gameLocal.time);
	} else if ( FullBallistics() && gameLocal.smokeParticles ) {
		const char *fx=(surface==SURFTYPE_METAL || surface==SURFTYPE_RICOCHET) ? "rp_metal" :
			surface==SURFTYPE_WOOD ? "rp_wood" : "rp_chip";
		const idDeclParticle *part=static_cast<const idDeclParticle *>(declManager->FindType(DECL_PARTICLE,fx,false));
		idMat3 fan;
		fan[2]=tr.c.normal;
		fan[2].NormalVectors(fan[0],fan[1]);
		if ( part ) gameLocal.smokeParticles->EmitSmoke(part,gameLocal.time,(gameLocal.time%331)/331.f,tr.c.point+fan[2]*.8f,fan);
	}
}

// The reticle trace gets first choice of joint, including headshots. Collect
// the rest once on the same contact tick, never once per render frame.
// Signed bearings of the blade centre sampled from the 60 Hz grip rig.
// The aimed ray owns the centre frame. Outgoing frames follow the actual
// hit-stop, not the clock that began the swing.
void idWeapon::AdvanceAxe() {
	const int start=spawnArgs.GetInt("reprisal_arc_start","-10000");
	const int age=gameLocal.time-start;
	if ( age<145 || age>660 || !meleeDef || owner->health<=0 || owner->spawnArgs.FindKey("reprisal_stomp_target") || gameLocal.inCinematic ||
	     gameLocal.world->spawnArgs.GetBool("no_Weapons") || spawnArgs.GetInt("reprisal_arc_exit") ) return;
	const int edge=owner->spawnArgs.GetInt("reprisal_axe_dir");
	// Frame 18 crosses the target. Frame 25 reaches the end of the cut.
	// Consume the step before the trace so a miss cannot retrigger it.
	if ( edge==5 ) {
		const int drop=owner->spawnArgs.GetInt("reprisal_axe_drop","-1");
		if ( drop>=start && spawnArgs.GetInt("reprisal_arc_step")==5 && gameLocal.time-drop>=116 ) {
			spawnArgs.SetInt("reprisal_arc_step",9);
			LandPowerAxe();
		}
		return;
	}
	const int step=spawnArgs.GetInt("reprisal_arc_step");
	if ( step>=9 ) return;
	static const int bearings[3][10]={
		{-101,-88,-66,-44,-12,10,36,61,87,100},
		{-101,-100,-82,-53,-15,11,38,61,88,100},
		{-101,-81,-47,-30,-8,8,29,55,81,100}
	};
	const int *arc=bearings[idMath::ClampInt(0,2,edge)];
	int next=step;
	if ( step<=4 ) {
		if ( age>=296 ) next=4;
		else if ( age>=(edge==1?182:150) ) next=idMath::ClampInt(1,4,1+(age-150)/34);
	} else {
		const int release=gameLocal.time-spawnArgs.GetInt("reprisal_arc_out")-
			(owner->spawnArgs.GetInt("reprisal_axe_bite","-1")>=start ? 50 : 0);
		if ( release>=30 ) next=idMath::ClampInt(6,9,5+release/30);
	}
	if ( next<=step ) return;
	spawnArgs.SetInt("reprisal_arc_step",next);
	const bool single=spawnArgs.GetBool("reprisal_axe_single");
	const float reach=(single ? weaponDef->dict.GetFloat("axeShieldReach","68") : meleeDistance)*owner->PowerUpModifier(MELEE_DISTANCE);
	const float scale=owner->PowerUpModifier(MELEE_DAMAGE)*(single?weaponDef->dict.GetFloat("axeShieldDamage","0.81818182"):
		edge==3?weaponDef->dict.GetFloat("axeSprintDamage","1.64"):1.f);
	if ( CleaveAxe(playerViewOrigin,reach,edge,scale,NULL,arc[step],arc[next]) ) {
		owner->spawnArgs.SetInt("reprisal_axe_bite",gameLocal.time);
		if ( g_bloodEffects.GetBool() && g_goreExtras.GetBool() && g_decals.GetBool() )
			corpseGore::StainGear(*owner,weaponDef->GetName(),spawnArgs.GetFloat("reprisal_axe_shear"));
		if ( gameLocal.time-spawnArgs.GetInt("reprisal_edge_sound","-500")>=95 ) {
			StartSoundShader(declManager->FindSound(meleeDef->dict.GetString("snd_hit")),SND_CHANNEL_BODY,0,CoopScenery::Host(),NULL);
			spawnArgs.SetInt("reprisal_edge_sound",gameLocal.time);
		}
	}
}

bool idWeapon::CleaveAxe( const idVec3 &start, float reach, int edge, float scale, const idEntity *primary, int from, int to ) {
	const float halfAngle = DEG2RAD(100.f);
	const float limit = idMath::Cos(halfAngle);
	const float blade = weaponDef->dict.GetFloat("axeSweep","6");
	const idVec3 left = playerViewAxis[1];
	idVec3 forward( left.y, -left.x, 0 );
	forward.Normalize();
	const float slope = playerViewAxis[0].z;
	const float run = playerViewAxis[0] * forward;
	// EntitiesTouchingBounds deduplicates all clip models owned by each actor.
	// Use spawn IDs because a kill can remove another monster or spawn gibs.
	idEntity *nearby[MAX_GENTITIES];
	const int count = gameLocal.clip.EntitiesTouchingBounds(idBounds(start).Expand(reach),CONTENTS_BODY,nearby,MAX_GENTITIES);
	idList<idEntityPtr<idAI> > targets;
	for ( int i=0; i<count; ++i ) {
		idEntity *actor = nearby[i];
		if ( !actor || actor==primary || !actor->IsType(idAI::Type) ) continue;
		idAI *ai=static_cast<idAI*>(actor);
		if ( ai->health<=0 || ai->team==owner->team || ai->IsHidden() || !ai->fl.takedamage ) continue;
		idEntityPtr<idAI> ref;
		ref=ai;
		targets.Append(ref);
	}
	bool hit=false;
	for ( int i=0; i<targets.Num(); ++i ) {
		idAI *ai=targets[i].GetEntity();
		if ( !ai || ai->health<=0 || ai->IsHidden() || !ai->fl.takedamage ) continue;
		const idBounds box=ai->GetPhysics()->GetAbsBounds();
		idVec3 radial=box.GetCenter()-start;
		radial.z=0;
		const float distance=radial.Normalize();
		if ( distance<.01f || radial*forward<limit || ai->GetModelDefHandle()<0 ) continue;
		const int stamp=owner->spawnArgs.GetInt("reprisal_axe_swing");
		const float angle=RAD2DEG(idMath::ATan(radial*left,radial*forward))*(edge==1?-1.f:1.f);
		if ( angle<=from || angle>to || ai->spawnArgs.GetInt("reprisal_edge_mark","-1")==stamp ) continue;
		const idVec3 localLeft(-radial.y,radial.x,0);
		const idVec3 aim=radial*run+idVec3(0,0,slope);
		idVec3 torso=box.GetCenter();
		torso.z+=(box[1].z-box[0].z)*.18f;
		idAnimator *rig=ai->GetAnimator();
		const bool heavy=rig->GetJointHandle("spine_1")!=INVALID_JOINT;
		const jointHandle_t ribs=rig->GetJointHandle(heavy?"spine_4":"Chest");
		idMat3 jointAxis;
		if ( ribs!=INVALID_JOINT ) ai->GetJointWorldTransform(ribs,gameLocal.time,torso,jointAxis);
		// Prefer a real torso contact when it lies near the plane of the cut.
		// Otherwise intersect at the aimed elevation, e.g. a crouching target.
		idVec3 toChest=torso-start;
		toChest.Normalize();
		const bool chest=toChest*aim>.88f && idMath::Fabs((torso-start)*(radial*slope-idVec3(0,0,run)))<=blade*3.f;
		modelTrace_t surface;
		bool found=false;
		for ( int ray=chest ? -1 : 0; ray<=2; ++ray ) {
			idVec3 dir=ray<0 ? toChest : aim;
			if ( ray>0 ) {
				dir+=localLeft*((ray==1 ? -blade : blade)/reach);
				dir.Normalize();
			}
			// Trace this mesh independently so another monster never absorbs
			// the rest of the swing. Solid architecture still clips each ray.
			if ( !gameRenderWorld->ModelTrace(surface,ai->GetModelDefHandle(),start,start+dir*reach,0.f) ) continue;
			trace_t cover;
			if ( gameLocal.clip.TracePoint(cover,start,surface.point,MASK_SOLID|MASK_OPAQUE,owner) &&
			     gameLocal.GetTraceEntity(cover)!=ai ) continue;
			found=true;
			break;
		}
		if ( !found ) continue;
		trace_t tr={};
		tr.fraction=surface.fraction;
		tr.endpos=tr.c.point=surface.point;
		tr.endAxis=mat3_identity;
		tr.c.normal=surface.normal;
		tr.c.dist=surface.normal*surface.point;
		tr.c.type=CONTACT_TRMVERTEX;
		tr.c.material=surface.material;
		tr.c.contents=surface.material ? surface.material->GetContentFlags() : 0;
		tr.c.id=JOINT_HANDLE_TO_CLIPMODEL_ID(surface.jointNumber);
		tr.c.entityNum=ai->entityNumber;
		const int cut=edge==0 ? corpseGore::AxeTorsoContact(*ai,tr,localLeft) : 0;
		const idVec3 push=-meleeDef->dict.GetFloat("push")*owner->PowerUpModifier(SPEED)*tr.c.normal;
		if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Axe cleave %s distance %.1f angle %.1f\n",ai->GetName(),
			(surface.point-start).Length(),RAD2DEG(idMath::ACos(radial*forward)));
		spawnArgs.SetFloat("reprisal_axe_shear",radial*left);
		ai->spawnArgs.SetInt("reprisal_edge_mark",stamp);
		if ( g_debugWeapon.GetBool() ) gameLocal.Printf("Axe contact %s %d ms %.1f deg %g scale\n",ai->GetName(),gameLocal.time-stamp,angle,scale);
		static_cast<idEntity*>(ai)->ApplyImpulse(this,tr.c.id,tr.c.point,push);
		ai->Damage(owner,owner,aim,meleeDefName,scale,surface.jointNumber);
		hit=true;
		if ( targets[i].GetEntity() ) corpseGore::AxeImpact(*ai,tr,aim,localLeft,cut);
		if ( targets[i].GetEntity() && weaponDef->dict.GetBool("impact_damage_effect") && ai->spawnArgs.GetBool("bleed") )
			ai->AddDamageEffect(tr,push,meleeDefName);
	}
	return hit;
}

#include "StationLife.h"
void idWeapon::Event_Melee( void ) {
	idEntity	*ent;
	trace_t		tr;

	if ( !meleeDef ) {
		gameLocal.Error( "No meleeDef on '%s'", weaponDef->dict.GetString( "classname" ) );
	}

	if ( !gameLocal.isClient ) {
		idVec3 start = playerViewOrigin;
		const bool axe=weaponDef && CoopScenery::Gore() && !idStr::Icmp(weaponDef->GetName(),"weapon_fireaxe");
		const bool single=axe && spawnArgs.GetBool("reprisal_axe_single");
		const float reach=single ? weaponDef->dict.GetFloat("axeShieldReach","68") : meleeDistance;
		idVec3 end = start + playerViewAxis[0] * ( reach * owner->PowerUpModifier( MELEE_DISTANCE ) );
		gameLocal.clip.TracePoint( tr, start, end, MASK_SHOT_RENDERMODEL, owner );
		const int edge=axe ? owner->spawnArgs.GetInt("reprisal_axe_dir") : -1;
		if ( axe && owner->spawnArgs.FindKey("reprisal_stomp_target") ) { idThread::ReturnInt(0); return; }
		const bool canChop=axe && !gameLocal.world->spawnArgs.GetBool("no_Weapons");
		if ( canChop && edge==5 && tr.fraction>=1.f ) {
			// Follow the centre-line down to the floor, including low crawlers.
			for ( int i=1;i<=5 && tr.fraction>=1.f;++i ) {
				idVec3 down=playerViewAxis[0]-playerViewAxis[2]*(.36f*i);
				down.Normalize();
				trace_t lower;
				gameLocal.clip.TracePoint(lower,start,start+down*(end-start).Length(),MASK_SHOT_RENDERMODEL,owner);
				if ( lower.fraction<1.f ) tr=lower;
			}
		}
		if ( canChop && tr.fraction>=1.f ) {
			// Resolve the aimed contact first. The wider arc skips its owner.
			const idVec3 sweep=(edge==0 ? (playerViewAxis[1]-playerViewAxis[2])*.70710678f :
			                   edge==1 ? -playerViewAxis[1] : -playerViewAxis[2])*weaponDef->dict.GetFloat("axeSweep","6");
			for ( int i=-1;i<=1;i+=2 ) {
				trace_t other;
				gameLocal.clip.TracePoint(other,start,end+sweep*float(i),MASK_SHOT_RENDERMODEL,owner);
				if ( other.fraction<tr.fraction ) tr=other;
			}
		}
		if ( canChop && edge==5 && tr.fraction<1.f &&
		     AxeFloor(tr,gameLocal.GetTraceEntity(tr),owner->GetPhysics()->GetGravityNormal()) ) {
			// A low probe can already see the floor when the axe is still at
			// chest height. Keep the downswing moving until the bevel arrives.
			tr.fraction=1.f;
		}
		if ( tr.fraction<1.f && gameLocal.world ) gameLocal.world->HitMirror(tr.c,true);
        if(!axe && tr.fraction<1.f && !gameLocal.isClient && tr.c.entityNum>=0 && tr.c.entityNum<ENTITYNUM_WORLD) {
            if(auto *screen=gameLocal.entities[tr.c.entityNum])Station::StrikeScreen(*screen,tr.c,*owner);
        }
		if ( axe && g_debugWeapon.GetBool() ) gameLocal.Printf("Fire axe stroke %d hand %d age %d contact %.3f\n",
		    edge,single?1:2,gameLocal.time-owner->spawnArgs.GetInt("reprisal_axe_swing"),tr.fraction);
		trace_t secondContact;
		idEntity *second = NULL;
		const idDict *twin = NULL;
		float damageScale = owner->PowerUpModifier( MELEE_DAMAGE );
		if ( single ) damageScale*=weaponDef->dict.GetFloat("axeShieldDamage","0.75");
		if ( edge==3 ) damageScale*=weaponDef->dict.GetFloat("axeSprintDamage","1.64");
		if ( edge==5 ) damageScale*=weaponDef->dict.GetFloat("axePowerDamage","3");
		if ( CoopScenery::Gore() && !idStr::Icmp(weaponDef->GetName(),"weapon_chainsaw") &&
		     owner->HasWeaponModule("reprisal_twin_chain_owned") && !gameLocal.world->spawnArgs.GetBool("no_Weapons") ) {
			twin = gameLocal.FindEntityDefDict("item_reprisal_twin_chain",false);
			if ( twin ) {
				damageScale *= twin->GetFloat( "melee_damage_scale", "2" );
				second = TwinChainContacts( *owner, start, playerViewAxis, (end-start).Length(), twin->GetFloat("sweep_half_width","26"), tr, secondContact );
			}
		}
		if ( tr.fraction < 1.0f ) {
			ent = gameLocal.GetTraceEntity( tr );
		} else {
			ent = NULL;
		}

		if ( g_debugWeapon.GetBool() ) {
			gameRenderWorld->DebugLine( colorYellow, start, end, 100 );
			if ( ent ) {
				gameRenderWorld->DebugBounds( colorRed, ent->GetPhysics()->GetBounds(), ent->GetPhysics()->GetOrigin(), 100 );
			}
		}

		if ( CoopScenery::Gore() && ent && ent->IsType(idAI::Type) )
			spawnArgs.SetFloat("reprisal_axe_shear",axe?(edge==1?-1.f:edge==0?.74f:.1f):tr.c.normal*playerViewAxis[1]);
		if ( canChop && ent && ent->IsType(idAI::Type) ) {
			const int stamp=owner->spawnArgs.GetInt("reprisal_axe_swing");
			if ( ent->spawnArgs.GetInt("reprisal_edge_mark","-1")==stamp ) ent=NULL;
			else ent->spawnArgs.SetInt("reprisal_edge_mark",stamp);
		}
		bool hit = false;
		const char *hitSound = meleeDef->dict.GetString( "snd_miss" );

		if ( ent ) {

			float push = meleeDef->dict.GetFloat( "push" );
			idVec3 impulse = -push * owner->PowerUpModifier( SPEED ) * tr.c.normal;

			if ( gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) && ( ent->IsType( idActor::Type ) || ent->IsType( idAFAttachment::Type) ) ) {
				idThread::ReturnInt( 0 );
				return;
			}

			ent->ApplyImpulse( this, tr.c.id, tr.c.point, impulse );

			// weapon stealing - do this before damaging so weapons are not dropped twice
			if ( gameLocal.isMultiplayer
				&& weaponDef && weaponDef->dict.GetBool( "stealing" )
				&& ent->IsType( idPlayer::Type )
				&& !owner->PowerUpActive( BERSERK )
				&& ( gameLocal.gameType != GAME_TDM || gameLocal.serverInfo.GetBool( "si_teamDamage" ) || ( owner->team != static_cast< idPlayer * >( ent )->team ) )
				) {
				owner->StealWeapon( static_cast< idPlayer * >( ent ) );
			}

			const idVec3 globalKickDir = muzzleAxis * meleeDef->dict.GetVector( "kickDir" );
			const bool fleshContact=ent->spawnArgs.GetBool("bleed") || ent->spawnArgs.GetBool("remakeCorpse") || ent->IsType(idAFAttachment::Type);
			const bool waistCut = CutSawTarget( ent, twin, tr );
			const bool axeActor=canChop && ent->health>0 && ent->IsType(idAI::Type);
			const int diagonal = axeActor && edge==0 ?
			    corpseGore::AxeTorsoContact(*static_cast<idAI*>(ent),tr,playerViewAxis[1]) : 0;
			if ( ent->fl.takedamage && !idStr::Icmp(meleeDefName,"damage_fists") )
				corpseGore::ToothImpact(ent,tr.c.point,playerViewAxis[0],false);
			const bool berserkFists = owner->PowerUpActive( BERSERK ) && !idStr::Icmp( meleeDefName, "damage_fists" ) &&
				!idStr::Icmp( weaponDef->dict.GetString( "weapon_scriptobject" ), "weapon_fists" );
			idAFEntity_Base *corpse=gameLocal.isServer && gameLocal.gameType==GAME_COOP && weaponDef &&
			     (!idStr::Icmp(weaponDef->GetName(),"weapon_fireaxe") || !idStr::Icmp(weaponDef->GetName(),"weapon_chainsaw"))
			     ? idAFEntity_Base::ImpactRagdoll(ent):NULL;
			if(corpse && corpse->IsType(idAI::Type)){
				corpse->PushRagdollAt(tr,playerViewAxis[0],72.f,140.f,playerViewAxis[0]*40.f);
				corpseGore::FatalContact(ent,tr.c.point,playerViewAxis[0],tr.c.id,0,true,true,meleeDefName);
				hit=true;
			} else if ( ( berserkFists && corpseGore::BerserkMelee( *owner, gameLocal.entities[tr.c.entityNum], tr, playerViewAxis[0], globalKickDir, damageScale, false ) ) ||
			     corpseGore::Hit( ent, tr.c.point, muzzleAxis[0], meleeDefName, damageScale, tr.c.id ) ) {
				hit = true;
			} else if ( ent->fl.takedamage ) {
				// Render traces encode joints as negative clip IDs. Damage and
				// pain animations on actors expect the original joint index.
				const int location = axe && ent->IsType(idAI::Type) ? (int)CLIPMODEL_ID_TO_JOINT_HANDLE(tr.c.id) : tr.c.id;
				const bool heavy=canChop && ent->IsType(idAI::Type) && ent->health>0 &&
					(ent->spawnArgs.GetInt("health")>=110 || ent->spawnArgs.GetBool("axeHeavy")) &&
					!ent->spawnArgs.GetBool("boss");
				ent->Damage( owner, owner, globalKickDir, meleeDefName, damageScale, location );
				if ( heavy && ent->health<=0 && edge!=5 ) {
					spawnArgs.SetInt("reprisal_arc_exit",2);
					owner->spawnArgs.SetInt("reprisal_axe_lodge",gameLocal.time);
				}
				if ( axeActor ) corpseGore::AxeImpact(*static_cast<idAI*>(ent),tr,playerViewAxis[0],playerViewAxis[1],edge==5?2:diagonal);
				if ( waistCut && ent->health <= 0 ) corpseGore::SplitSawWaist( *static_cast<idAI *>(ent), playerViewAxis[1] );
				hit = true;
			}

			if ( hit && fleshContact && g_bloodEffects.GetBool() && g_goreExtras.GetBool() && g_decals.GetBool() && !gameLocal.isMultiplayer ) {
				const bool saw=!idStr::Icmp(weaponDef->GetName(),"weapon_chainsaw");
				if ( axe || saw || !idStr::Icmp(weaponDef->GetName(),"weapon_fists") ) {
					corpseGore::StainGear(*owner,weaponDef->GetName(),spawnArgs.GetFloat("reprisal_axe_shear"));
				}
			}

			if ( weaponDef->dict.GetBool( "impact_damage_effect" ) ) {

				if ( ent->spawnArgs.GetBool( "bleed" ) ) {

					hitSound = meleeDef->dict.GetString( owner->PowerUpActive( BERSERK ) ? "snd_hit_berserk" : "snd_hit" );

					ent->AddDamageEffect( tr, impulse, meleeDef->dict.GetString( "classname" ) );

				} else {

					int type = tr.c.material ? tr.c.material->GetSurfaceType() : SURFTYPE_NONE;
					if ( type == SURFTYPE_NONE ) {
						type = GetDefaultSurfaceType();
					}

					const char *materialType = gameLocal.sufaceTypeNames[ type ];

					// start impact sound based on material type
					hitSound = meleeDef->dict.GetString( va( "snd_%s", materialType ) );
					if ( *hitSound == '\0' ) {
						hitSound = meleeDef->dict.GetString( "snd_metal" );
					}

					if ( gameLocal.time > nextStrikeFx ) {
						const char *decal;
						// project decal
						decal = weaponDef->dict.GetString( "mtr_strike" );
						if ( decal && *decal ) {
							gameLocal.ProjectDecal( tr.c.point, -tr.c.normal, 8.0f, true, 6.0, decal );
						}
						nextStrikeFx = gameLocal.time + 200;
					} else {
						hitSound = "";
					}

					strikeSmokeStartTime = gameLocal.time;
					strikePos = tr.c.point;
					strikeAxis = -tr.endAxis;
				}
			}
		}

		// Match the material fallback used by the stock melee impact sound.
		const int surface=tr.c.material?tr.c.material->GetSurfaceType():SURFTYPE_NONE;
		if ( canChop && ent && !ent->IsType(idActor::Type) && !ent->spawnArgs.GetBool("bleed") &&
		     (surface==SURFTYPE_METAL || surface==SURFTYPE_RICOCHET || (surface==SURFTYPE_NONE && GetDefaultSurfaceType()==SURFTYPE_METAL)) ) {
			spawnArgs.SetInt("reprisal_arc_exit",1);
			hitSound=meleeDef->dict.GetString("snd_metal");
			const idDeclParticle *part=static_cast<const idDeclParticle*>(declManager->FindType(DECL_PARTICLE,"remake_shield_impact",false));
			idMat3 fan;
			fan[2]=tr.c.normal;
			fan[2].NormalVectors(fan[0],fan[1]);
			if ( part ) gameLocal.smokeParticles->EmitSmoke(part,gameLocal.time,.65f,tr.c.point+fan[2]*2.f,fan);
		}
		if ( canChop ) {
			spawnArgs.SetInt("reprisal_arc_step",5);
			if ( edge==5 && (!ent || (ent->health<=0 && (ent->IsType(idActor::Type) || ent->spawnArgs.GetBool("bleed")))) )
				owner->spawnArgs.SetInt("reprisal_axe_drop",gameLocal.time);
			if ( g_debugWeapon.GetBool() && ent ) gameLocal.Printf("Axe centre %s health %d scale %.3f surface %d\n",ent->GetName(),ent->health,damageScale,surface);
		}
		if ( canChop && edge!=5 && CleaveAxe(start,(end-start).Length(),edge,damageScale,ent,edge==0?-12:edge==1?-15:-8,edge==0?10:edge==1?11:8) ) {
			if ( !hit && g_bloodEffects.GetBool() && g_goreExtras.GetBool() && g_decals.GetBool() )
				corpseGore::StainGear(*owner,weaponDef->GetName(),spawnArgs.GetFloat("reprisal_axe_shear"));
			hit=true;
			hitSound=meleeDef->dict.GetString(owner->PowerUpActive(BERSERK) ? "snd_hit_berserk" : "snd_hit");
		}
		if ( second && !second->IsHidden() && second->health > 0 && second->fl.takedamage ) {
			const idVec3 impulse = -meleeDef->dict.GetFloat("push") * owner->PowerUpModifier(SPEED) * secondContact.c.normal;
			const idVec3 kick = muzzleAxis * meleeDef->dict.GetVector("kickDir");
			second->ApplyImpulse( this, secondContact.c.id, secondContact.c.point, impulse );
			const bool waistCut = CutSawTarget( second, twin, secondContact );
			second->Damage( owner, owner, kick, meleeDefName, damageScale, secondContact.c.id );
			if ( waistCut && second->health <= 0 ) corpseGore::SplitSawWaist( *static_cast<idAI *>(second), playerViewAxis[1] );
			if ( weaponDef->dict.GetBool("impact_damage_effect") && second->spawnArgs.GetBool("bleed") ) {
				second->AddDamageEffect( secondContact, impulse, meleeDefName );
				hitSound = meleeDef->dict.GetString( owner->PowerUpActive(BERSERK) ? "snd_hit_berserk" : "snd_hit" );
			}
			hit = true;
		}
		if ( *hitSound != '\0' ) {
			const idSoundShader *snd = declManager->FindSound( hitSound );
			StartSoundShader( snd, SND_CHANNEL_BODY2, 0, true, NULL );
		}

		if ( canChop && (hit || tr.fraction<1.f || owner->spawnArgs.GetInt("reprisal_axe_bite","-1")>=owner->spawnArgs.GetInt("reprisal_axe_swing")) ) {
			owner->spawnArgs.SetInt("reprisal_axe_bite",gameLocal.time);
			hit=true;
		}
		idThread::ReturnInt( hit );
		owner->WeaponFireFeedback( &weaponDef->dict );
		return;
	}

	idThread::ReturnInt( 0 );
	owner->WeaponFireFeedback( &weaponDef->dict );
}

/*
=====================
idWeapon::Event_GetWorldModel
=====================
*/
void idWeapon::Event_GetWorldModel( void ) {
	idThread::ReturnEntity( worldModel.GetEntity() );
}

/*
=====================
idWeapon::Event_AllowDrop
=====================
*/
void idWeapon::Event_AllowDrop( int allow ) {
	if ( allow ) {
		allowDrop = true;
	} else {
		allowDrop = false;
	}
}

/*
================
idWeapon::Event_EjectBrass

Toss a shell model out from the breach if the bone is present
================
*/
void idWeapon::Event_EjectBrass( void ) {
	BreechSmoke();
	if ( !g_showBrass.GetBool() || !owner->CanShowWeaponViewmodel() || !SpentCasings::CanEjectCase() ) {
		return;
	}

	if ( ejectJointView == INVALID_JOINT || !brassDict.GetNumKeyVals() ) {
		return;
	}

	if ( gameLocal.isClient ) {
		return;
	}

	idMat3 axis;
	idVec3 origin, linear_velocity, angular_velocity;
	idEntity *ent;

	if ( !GetGlobalJointTransform( true, ejectJointView, origin, axis ) ) {
		return;
	}

	gameLocal.SpawnEntityDef( brassDict, &ent, false );
	if ( !ent || !ent->IsType( idDebris::Type ) ) {
		gameLocal.Error( "'%s' is not an idDebris", weaponDef ? weaponDef->dict.GetString( "def_ejectBrass" ) : "def_ejectBrass" );
	}
	idDebris *debris = static_cast<idDebris *>(ent);
	if ( !gameLocal.isMultiplayer ) {
		debris->spawnArgs.SetBool("reprisal_live_case",true);
		SpentCasings::TrackCase(*debris);
	}
	debris->Create( owner, origin, axis );
	debris->Launch();

	linear_velocity = 40 * ( playerViewAxis[0] + playerViewAxis[1] + playerViewAxis[2] );
	angular_velocity.Set( 10 * gameLocal.random.CRandomFloat(), 10 * gameLocal.random.CRandomFloat(), 10 * gameLocal.random.CRandomFloat() );

	idVec3 caseVelocity;
	if ( weaponDef && weaponDef->dict.GetVector( "caseVelocity", NULL, caseVelocity ) ) {
		// Use the moving port's local axes. Reuse the spin variation so the
		// burst does not consume any extra gameplay random numbers.
		if ( IsLeftGun() ) caseVelocity.y = -caseVelocity.y;
		caseVelocity += .45f * angular_velocity;
		linear_velocity = caseVelocity * axis;
		angular_velocity = ( angular_velocity + idVec3( 7.0f, -12.0f, 19.0f ) ) * axis;
	} else if ( IsCyclingShotgun() && owner->HasSecurityShieldEquipped() ) {
		// Readable tumble during the slower one-handed stroke, with a small
		// variation from the existing toss. No extra physics objects.
		linear_velocity = 38 * playerViewAxis[0] + 35 * playerViewAxis[1] + 46 * playerViewAxis[2];
		angular_velocity = 15 * playerViewAxis[0] + 4 * playerViewAxis[1] + .35f * angular_velocity;
	}

	debris->GetPhysics()->SetLinearVelocity( linear_velocity );
	debris->GetPhysics()->SetAngularVelocity( angular_velocity );
}

/*
===============
idWeapon::Event_IsInvisible
===============
*/
void idWeapon::Event_IsInvisible( void ) {
	if ( !owner ) {
		idThread::ReturnFloat( 0 );
		return;
	}
	idThread::ReturnFloat( owner->PowerUpActive( INVISIBILITY ) ? 1 : 0 );
}

/*
===============
idWeapon::ClientPredictionThink
===============
*/
void idWeapon::ClientPredictionThink( void ) {
	if ( gameLocal.gameType == GAME_COOP && owner && owner->entityNumber == gameLocal.localClientNum ) return;
	UpdateAnimation();
}

/*
===============
idWeapon::ClientsideFireProjectile
===============
*/

void idWeapon::ClientsideFireProjectile( int num_projectiles, float spread, float fuseOffset, float launchPower, float dmgPower, const idDict &projectileDef) {
	idProjectile	*proj;
	idEntity		*ent;
	idVec3			dir;
	float			ang;
	float			spin;
	trace_t			tr;
	idVec3			muzzle_pos;
	int i;
	idBounds		projBounds, ownerBounds;
	float			distance;
	idVec3			start;
	idDict			args;

	ownerBounds = owner->GetPhysics()->GetAbsBounds();

	args.Clear();
	args.Copy(projectileDef);
	args.Set("clientside", "1");

	float spreadRad = DEG2RAD( spread );
	for( i = 0; i < num_projectiles; i++ ) {
		ang = idMath::Sin( spreadRad * gameLocal.random.RandomFloat() );
		spin = (float)DEG2RAD( 360.0f ) * gameLocal.random.RandomFloat();
		dir = playerViewAxis[ 0 ] + playerViewAxis[ 2 ] * ( ang * idMath::Sin( spin ) ) - playerViewAxis[ 1 ] * ( ang * idMath::Cos( spin ) );
		dir.Normalize();

		if ( projectileEnt ) {
			ent = projectileEnt;
			ent->Show();
			ent->Unbind();
			projectileEnt = NULL;
		} else {
			gameLocal.SpawnEntityDef( args, &ent, false );
		}

		if ( !ent || !ent->IsType( idProjectile::Type ) ) {
			const char *projectileName = weaponDef->dict.GetString( "def_projectile" );
			gameLocal.Error( "'%s' is not an idProjectile", projectileName );
		}

		ent->fl.networkSync = false;

		proj = static_cast<idProjectile *>(ent);
		proj->Create( owner, muzzleOrigin, dir );

		projBounds = proj->GetPhysics()->GetBounds().Rotate( proj->GetPhysics()->GetAxis() );

		// make sure the projectile starts inside the bounding box of the owner
		if ( i == 0 ) {
			muzzle_pos = muzzleOrigin + playerViewAxis[ 0 ] * 2.0f;
			// DG: sometimes the assertion in idBounds::operator-(const idBounds&) triggers
			//     (would get bounding box with negative volume)
			//     => check that before doing ownerBounds - projBounds (equivalent to the check in the assertion)
			idVec3 obDiff = ownerBounds[1] - ownerBounds[0];
			idVec3 pbDiff = projBounds[1] - projBounds[0];
			bool boundsSubLegal =  obDiff.x > pbDiff.x && obDiff.y > pbDiff.y && obDiff.z > pbDiff.z;
			if ( boundsSubLegal && ( ownerBounds - projBounds ).RayIntersection( muzzle_pos, playerViewAxis[0], distance ) ) {
				start = muzzle_pos + distance * playerViewAxis[0];
			} else {
				start = ownerBounds.GetCenter();
			}
			gameLocal.clip.Translation( tr, start, muzzle_pos, proj->GetPhysics()->GetClipModel(), proj->GetPhysics()->GetClipModel()->GetAxis(), MASK_SHOT_RENDERMODEL, owner );
			muzzle_pos = tr.endpos;
		}

		proj->Launch( muzzle_pos, dir, pushVelocity, fuseOffset, launchPower, dmgPower );
	}

	return;
} 