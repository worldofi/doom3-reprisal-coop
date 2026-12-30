/*
===========================================================================

Doom 3 GPL Source Code
Copyright (C) 1999-2011 id Software LLC, a ZeniMax Media company.MPAim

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

#include <chrono>
#include <algorithm>
#include "sys/platform.h"
#ifdef _WIN32
#include <psapi.h>
#endif

static const int READHEALTH_DELAY_AFTERDAMAGE = 400;
static const int SENDDAMAGE_DELAY_MS = 125;
#include "framework/CampaignSkill.h"
#include "framework/FileSystem.h"
#include "CoopPresentation.h"
#include "MarineHelmet.h"
#include "CoopScenery.h"
#include "../renderer/ModelManager.h"
#include "idlib/LangDict.h"
#include "idlib/geometry/JointTransform.h"
#include "framework/async/NetworkSystem.h"
#include "framework/DeclEntityDef.h"
#include "renderer/RenderSystem.h"

#include "gamesys/SysCvar.h"
#include "script/Script_Thread.h"
#include "ai/AI.h"
#include "ai/Vagary.h"
#include "WorldSpawn.h"
#include "Mover.h"
#include "Player.h"
#include "MedStation.h"
#include "Camera.h"
#include "Fx.h"
#include "Misc.h"
#include "Moveable.h"
#include "Light.h"
#include "StationLife.h"
#include "framework/DeclSkin.h"
#include "BrittleFracture.h"

const int ASYNC_PLAYER_INV_AMMO_BITS = idMath::BitsForInteger( 999 );	// 9 bits to cover the range [0, 999]
const int ASYNC_PLAYER_INV_CLIP_BITS = -9;								// empty-slot sentinel (-1) through 200 rounds

#include "CampaignBosses.h"
#include "CampaignHordes.h"
#include "CorpseGore.h"
#include "SpentCasings.h"

/*
===============================================================================

	Player control of the Doom Marine.
	This object handles all player movement and world interaction.

===============================================================================
*/

// MSEC per sending movement info the server (every 500ms)
const int PLAYER_CLIENT_SEND_MOVEMENT = 1*500;

// distance between ladder rungs (actually is half that distance, but this sounds better)
const int LADDER_RUNG_DISTANCE = 32;

// amount of health per dose from the health station
const int HEALTH_PER_DOSE = 10;

// time before a weapon dropped to the floor disappears
const int WEAPON_DROP_TIME = 20 * 1000;

// time before a next or prev weapon switch happens
const int WEAPON_SWITCH_DELAY = 150;

static idCVar g_mountedFlashlight( "g_mountedFlashlight", "1", CVAR_GAME | CVAR_ARCHIVE | CVAR_BOOL | CVAR_NOCHEAT,
	"use the suit flashlight in single player (0 = classic handheld, 1 = mounted)" );

// how many units to raise spectator above default view height so it's in the head of someone
const int SPECTATE_RAISE = 25;

const int HEALTHPULSE_TIME = 333;

// minimum speed to bob and play run/walk animations at
const float MIN_BOB_SPEED = 5.0f;
const float SPRINT_STEP_DISTANCE = 88.0f;

float RemakeRenderFraction() {
	static idCommon::FunctionPointer getFraction = NULL;
	static const bool available = common->GetAdditionalFunction( idCommon::FT_RenderFraction, &getFraction, NULL );
	return available ? reinterpret_cast<float (*)()>( getFraction )() : 1.0f;
}
static const char *const ZSEC_SHIELD_MODEL = "models/action/zsec_shield/assembly.ase";
static const char *const SHIELD_COIL_OWNER = "reprisal_shield_coil_owned";
static const char *const SHIELD_COIL_MODEL = "models/reprisal/modules/shield_electrodes.ase";
static const int SHIELD_COIL_FLASH_MS = 185;
static const idVec3 SHIELD_GRIP( -0.75f, 3.8f, 21.2f );
// Contact coordinates use the design mesh. The shell and electrodes are baked around this grip.
static idVec3 ShieldShellPoint( const idVec3 &point ) {
	return SHIELD_GRIP + ( point - SHIELD_GRIP ) * 1.20f;
}
// Midpoint of the glass on the centerline of the unscaled shell.
static const idVec3 SHIELD_VIEWPORT = ShieldShellPoint( idVec3( 0.0f, -0.63f, 31.565f ) );
static const idVec3 SHIELD_RIGHT_RAIL = ShieldShellPoint( idVec3( -9.95f, 2.38f, 28.12f ) );
static const char *const UAC_SHIELD_NAME = "UAC Shield";
static const int DOUBLE_SHOTGUN_SLOT = 13;
static const char *const WEAPON_HUD = "guis/reprisal_campaign_hud.gui";
static const char *const REAPER_HUD = "guis/reprisal_reaper_hud.gui";
static const char *CampaignHud() { return gameLocal.IsReaper() ? REAPER_HUD : WEAPON_HUD; }
static const char *const ULTRA_WEAPON_HUD = "guis/remake_compact_ultra_hud.gui";
static const char *const OTHER_CAMPAIGN_HUDS = "guis/reprisal_save_huds/";

static void ConfigureCampaignWeaponSlots( idDict &args ) {
	const char *rifle=args.GetString("def_weapon15");
	if ( CoopScenery::Gore() && (!*rifle || !idStr::Icmp(rifle,"weapon_reaper")) &&
	     gameLocal.FindEntityDef("weapon_reaper",false) ) {
		args.Set("def_weapon15","weapon_reaper");
		args.SetBool("weapon15_cycle",true);
		args.SetBool("weapon15_allowempty",false);
		args.SetBool("weapon15_best",false);
	}
	// Keep the save bitset, custom add-on slots, and multiplayer unchanged.
	const char *slot = args.GetString("def_weapon14");
	if ( CoopScenery::Gore() && (!*slot || !idStr::Icmp(slot,"weapon_fireaxe")) &&
	     gameLocal.FindEntityDef("weapon_fireaxe",false) ) {
		args.Set("def_weapon14","weapon_fireaxe");
		args.SetBool("weapon14_cycle",true);
		args.SetBool("weapon14_allowempty",true);
		args.SetBool("weapon14_best",false);
	}
	if ( CoopScenery::Gore() && gameLocal.FindEntityDef( "weapon_shotgun_double", false ) ) {
		args.Set( "def_weapon13", "weapon_shotgun_double" );
		args.SetBool( "weapon13_cycle", true );
	} else if ( CoopScenery::Gore() && !idStr::Icmp( args.GetString( "def_weapon13" ), "weapon_shotgun_double" ) ) {
		args.Set( "def_weapon13", "" );
		args.SetBool( "weapon13_cycle", false );
	}
}

// ConfigureCampaignWeaponSlots resolves the optional weapon again on load.
// Use that live definition, never a remembered inventory bit alone.
static void SyncDoomstickCard( idUserInterface *pda, const idDict &args, int weapons ) {
	if ( !pda || gameLocal.isMultiplayer ) return;
	const char *name = args.GetString( "def_weapon13" );
	const idDict *weapon = !idStr::Icmp( name, "weapon_shotgun_double" )
	                     ? gameLocal.FindEntityDefDict( name, false ) : NULL;
	idUserInterface::SetPdaDoomstick( pda, weapon ? weapon->GetString( "icon" ) : NULL,
	                                 ( weapons & ( 1 << DOUBLE_SHOTGUN_SLOT ) ) != 0 );
}

static bool ShouldUpgradeWeaponHud( const char *path ) {
	return !gameLocal.isMultiplayer && idStr::Icmp( path, CampaignHud() ) &&
	       ( !idStr::Icmp( path, WEAPON_HUD ) || !idStr::Icmp( path, REAPER_HUD ) ||
	         !idStr::Icmp( path, "guis/hud.gui" ) || !idStr::Icmp( path, "guis/remake_roe_hud.gui" ) ||
	         !idStr::Icmp( path, "guis/remake_weapon_hud.gui" ) || !idStr::Icmp( path, "guis/remake_module_hud.gui" ) ||
	         !idStr::Icmp( path, "guis/remake_ultra_hud.gui" ) || !idStr::Icmp( path, "guis/remake_compact_hud.gui" ) ||
	         !idStr::Icmp( path, ULTRA_WEAPON_HUD ) || !idStr::Icmp( path, "guis/reprisal_bfg_hud.gui" ) ||
	         !idStr::Icmp( path, "guis/reprisal_offhand_hud.gui" ) ||
	         !idStr::Icmpn( path, OTHER_CAMPAIGN_HUDS, idStr::Length( OTHER_CAMPAIGN_HUDS ) ) ) && uiManager->CheckGui( CampaignHud() );
}

static const char *RestoredPickupLabel( const char *label ) {
	if ( !idStr::Icmp( label, "Z-Sec Shield" ) ) return UAC_SHIELD_NAME;
	if ( idItem::IsLegacyArmorLabel(label) ) return common->GetLanguageDict()->GetString("#str_02919");
	static const struct { const char *oldName; const char *entityDef; } renamed[] = {
		{ "Double Barrel Shotgun", "weapon_shotgun_double" },
		{ "Plasma Gauss Module", "item_reprisal_plasma_gauss" }
	};
	for ( const auto &pickup : renamed ) {
		if ( !idStr::Icmp( label, pickup.oldName ) ) {
			const idDict *def = gameLocal.FindEntityDefDict( pickup.entityDef, false );
			if ( def ) return common->GetLanguageDict()->GetString( def->GetString( "inv_name", label ) );
		}
	}
	return label;
}

static void UpgradeWeaponHud( idUserInterface *&hud ) {
	idUserInterface *updated = uiManager->FindGui( CampaignHud(), true, false, true );
	if ( !updated ) {
		return;
	}
	const idDict &state = hud->State();
	for ( int i = 0; i < state.GetNumKeyVals(); ++i ) {
		const idKeyValue *value = state.GetKeyVal( i );
		updated->SetStateString( value->GetKey(), value->GetValue() );
	}
	updated->Activate( true, gameLocal.time );
	updated->StateChanged( gameLocal.time );
	hud = updated;
}
static const char *const KICK_VIEW_MODEL = "action_melee_view";
static const char *const SPRINT_KICK_VIEW_MODEL = "action_sprint_kick_view";
static const int KICK_RECOVERY_MS = 650;
static const int STOMP_IMPACT = 432, STOMP_END = 992;
static const char *const gloryStyle = "reprisal_glory_style";
static const char *const gloryShield = "reprisal_glory_shield";
// Locked at commitment, even if the victim turns mid-animation. Missing in older saves.
static const char *const gloryApproach = "reprisal_glory_approach";
static const char *const gloryBackdrop = "reprisal_glory_backdrop";
// Set only on newly committed scenery kicks. An older save in the middle of
// an arm strike must finish that strike with its original timing.
static const char *const bootHit = "reprisal_boot_hit";
static const int BOOT_RECOVERY = 555;
// A separate flag keeps the lead-in (including the palm shove) intact.
// Stored with the action so reloading a mid-swing save keeps both beats.
// Zero is the original move, including every save predating these variants.
static const char *const gloryMove = "reprisal_glory_move";
enum { FINISH_BASIC, FINISH_STOCK, FINISH_SHOVE, FINISH_LOW_GUN, FINISH_LOW_STOCK, FINISH_PIN, FINISH_DUAL, FINISH_LOW_FIST };
static bool DualStrike( const idDict &args ) { return args.GetInt(gloryMove)==FINISH_DUAL; }
// One clock for both wrist paths, camera, contact and the victim's brace.
static const int DUAL_IMPACT = 458;
static const int SHOVE_LEAD = 354, LOW_LEAD = 410, SHOVE_AT = 248, LOW_AT = 264, SHOVE_SWITCH = 468;
static const int LOW_HAND_SWITCH = 492;
static bool LowFist( const idDict &args ) { return args.GetInt(gloryMove)==FINISH_LOW_FIST; }
static bool LowStrike( const idDict &args ) {
	const int move = args.GetInt(gloryMove);
	return move==FINISH_LOW_GUN || move==FINISH_LOW_STOCK || move==FINISH_LOW_FIST;
}
static bool StockStrike( const idDict &args ) {
	const int move = args.GetInt(gloryMove);
	return move==FINISH_STOCK || move==FINISH_LOW_STOCK;
}
static int BootBeat( const idDict &args ) { return args.GetInt(bootHit); }
enum { GLORY_FRONT=0, GLORY_LEFT=1, GLORY_RIGHT=-1, GLORY_REAR=2 };
enum { CLOSE_NONE, CLOSE_SHIELD, CLOSE_AXE, CLOSE_TURN, CLOSE_RIFLE, CLOSE_DROP, CLOSE_HOOK, CLOSE_BACK, CLOSE_PLUG, CLOSE_TAP, CLOSE_JAW };
enum { END_STANDARD, END_EXECUTIONER, END_POINT_BLANK, END_OVERLOAD, END_LAST_RESORT };
static bool Grapple( int kind ) {
	return kind>=idAI::GLORY_RIP && kind<=idAI::GLORY_NECK;
}
static int FinishLength( int kind ) {
	if ( kind==idAI::GLORY_SNAP ) return 1300;
	if ( kind==idAI::GLORY_RIP ) return 1230;
	return Grapple(kind) ? 1140 : STOMP_END;
}
static bool PairHands( int kind ) {
	if ( Grapple(kind) ) return true;
	return kind==idAI::GLORY_MAGGOT || kind==idAI::GLORY_BACKFIRE ||
	       kind==idAI::GLORY_EYE || kind==idAI::GLORY_REVENANT || kind==idAI::GLORY_PINKY || kind==idAI::GLORY_KNEE;
}
static float FreeHandBlend( const idDict &args, float age ) {
	if ( const int hit=BootBeat(args) ) {
		const float t=idMath::ClampFloat(0,1,age/(args.GetInt(gloryMove)==FINISH_SHOVE ? 122.f : 226.f));
		const float r=idMath::ClampFloat(0,1,(hit+BOOT_RECOVERY-age)/291.f);
		return t*t*(3-2*t)*r*r*(3-2*r);
	}
	if ( !PairHands(args.GetInt(gloryStyle)) ) return 0.f;
	const float a=idMath::ClampFloat(0,1,age/160.f);
	const float b=idMath::ClampFloat(0,1,(FinishLength(args.GetInt(gloryStyle))-age)/174.f);
	return (a*a*(3.f-2.f*a)) * (b*b*(3.f-2.f*b));
}
static int GloryImpact( int kind, bool guard, int pull=idAI::PULL_COMMON ) {
	if ( kind==idAI::GLORY_EYE ) return 672; // knuckles planted from 352 through 672
	if ( kind==idAI::GLORY_RIP ) return 787;
	if ( kind==idAI::GLORY_CLASH ) return 675;
	if ( kind==idAI::GLORY_GUT ) return 692;
	if ( kind==idAI::GLORY_NECK ) return 612;
	if ( kind==idAI::GLORY_SNAP ) return 815;
	if ( kind==idAI::GLORY_KNEE ) return 560;
	if ( kind==idAI::GLORY_REVENANT ) return 576;
	if ( kind==idAI::GLORY_PINKY ) return 608;
	if ( kind==idAI::GLORY_CHAIN ) return 624;
	if ( kind==idAI::GLORY_BACKFIRE ) return 535;
	if ( kind==idAI::GLORY_MAGGOT ) return 562;
	if ( kind==idAI::GLORY_IMPALER ) {
		if ( pull==idAI::PULL_IMP ) return 436;
		if ( pull==idAI::PULL_GUARD ) return 374;
		if ( pull==idAI::PULL_TWINS ) return 347;
		return 323;
	}
	if ( kind==idAI::GLORY_SEATED ) return guard ? 506 : 434;
	const int beat = kind == idAI::GLORY_IMP ? 344 : kind == idAI::GLORY_ZSEC ? 406 : 376;
	return beat + (guard ? 76 : 0);
}
static const int POWER_KICK_HOLD_MS = 350;
static const char *const KICK_DAMAGE = "damage_player_kick";
static const float KICK_STAMINA_COST = 16.0f;
static const float SPRINT_KICK_STAMINA_COST = 24.0f;
// Both heavy strikes plant on the same beat. Only contact earns the long hold.
static const int POWER_IMPACT = 180, POWER_RELEASE = 335, POWER_HOLD = 215;
static float KickRate( const idDict &args );
static float KickCameraPulse( float time, float start, float peak, float end );
static const float SPRINT_KICK_STRENGTH = 1.5f;
static const char* const ZSEC_SHIELD_ARM = "models/action/zsec_shield/support_hand.ase";
static const char *const SHIELD_SPARK_MODEL = "remake_shield_impact.prt";
static const char *const SHIELD_ROUND_MODEL = "reprisal_guard_round.prt";
static const int SHIELD_SPARK_LIFE_MS = 260;
static const idVec3 SHIELD_SPARK_METAL( 1.0f, 0.73f, 0.34f );
static const int STAMINA_RECHARGE_DELAY_MS = 750;
static const int RECYCLING_GAS_AIR_MS = 45000;
static const char *const recyclingAirUntil = "reprisal_purge_air_until";
static const float SPRINT_DRAIN_PER_SECOND = 18.7f;
static const int SHIELD_PARRY_MS = 180;
static const float SHIELD_MIN_GUARD_FRACTION = 0.10f;
static const int SHIELD_FIRE_FLASH_MS = 160;
// Below this point on the holster path the plate and its gripping hand travel
// together. The weapon hand finishes the movement on the other side of the hip.
static const float SHIELD_HAND_CHANGE = 0.58f;

static const int QUICK_RAISE_MS = 160; // elapsed time in legacy wind-up saves
static const int QUICK_LAUNCH_MS = 285;
static const int QUICK_POSE_END_MS = 615;
static const int QUICK_END_MS = 850;
static const char *const QUICK_READY_TIME = "quick_throw_ready_time";

// Slow the return on the existing pose timeline. The speed at release stays continuous.
static int QuickThrowPoseTime( int elapsed ) {
	if ( elapsed <= QUICK_LAUNCH_MS ) return elapsed;
	if ( elapsed >= QUICK_END_MS ) return QUICK_POSE_END_MS;
	const float recovery = ( elapsed - QUICK_LAUNCH_MS ) / float( QUICK_END_MS - QUICK_LAUNCH_MS );
	return elapsed - idMath::Ftoi( ( QUICK_END_MS - QUICK_POSE_END_MS ) * recovery * recovery + 0.5f );
}

static float PoseEase( float phase ) {
	const float t = idMath::ClampFloat( 0.0f, 1.0f, phase );
	return t * t * (3.0f - 2.0f * t);
}

// Retiming the original hand skeleton keeps the fingers and grenade together.
// Tangents are in source frames per millisecond and match on both sides of a key.
static int QuickThrowSample( int elapsed ) {
	struct Key { int time; float frame, slope; };
	static const Key keys[] = {
		{ 0, 0, 0.030f }, { 136, 6, 0.042f }, { 206, 8.7f, 0.031f },
		{ QUICK_LAUNCH_MS, 13, 0.076f }, { 360, 17, 0.042f }, { 497, 23, 0.041f }, { QUICK_POSE_END_MS, 27, 0 }
	};
	for ( int i = 1; i < int(sizeof(keys) / sizeof(keys[0])); ++i ) {
		const Key &a = keys[i-1], &b = keys[i];
		if ( elapsed > b.time ) continue;
		const float span = b.time - a.time;
		const float t = Max( 0, elapsed - a.time ) / span;
		const float s = 1.0f - t;
		const float frame = a.frame + (b.frame - a.frame) * t*t*(3.0f - 2.0f*t)
			+ span * t*s * (s * a.slope - t * b.slope);
		return idMath::Ftoi( frame * (1000.0f / 24.0f) + 0.5f );
	}
	return 1125; // frame 27 at 24 Hz
}

static void QuickThrowPose( int elapsed, idVec3 &origin, idMat3 &axis ) {
	const float lift = PoseEase( elapsed / 145.0f );
	const float windup = PoseEase( (elapsed - 68) / 122.0f ) * (1.0f - PoseEase( (elapsed - 198) / 92.0f ));
	const float extend = PoseEase( (elapsed - 189) / 126.0f ) * (1.0f - PoseEase( (elapsed - 346) / 194.0f ));
	const float lower = PoseEase( (elapsed - 387) / float(QUICK_POSE_END_MS - 387) );
	origin = idVec3( 9.4f, 3.8f, -1.5f ) + (1.0f - lift) * idVec3( -3.0f, 4.0f, -16.0f )
		+ windup * idVec3( -2.55f, 2.9f, 2.1f ) + extend * idVec3( 3.1f, -1.6f, 0.3f )
		+ lower * idVec3( -4.1f, 3.6f, -11.0f );
	axis = idAngles( -4.0f * windup + 3.0f * extend, 4.0f * windup - 2.2f * extend,
		8.0f * (1.0f - lift) + 12.0f * windup - 7.0f * extend + 5.0f * lower ).ToMat3();
}

static void FreeHeldModelHandle( int& handle )
{
	if( handle != -1 )
	{
		gameRenderWorld->FreeEntityDef( handle );
		handle = -1;
	}
}

void idPlayer::InitMeleeMedia()
{
	if( !gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP )
	{
		// Load first-person foley during map or save loading, before the first contact.
		static const char *const sounds[] = {
			"remake_sprint_metal", "remake_sprint_concrete", "remake_shield_thud", "remake_shield_melee", "remake_shield_counter", "reprisal_counter_ready", "reprisal_bash_enemy", "reprisal_shield_coil_contact",
			"remake_shield_round", "remake_shield_energy", "remake_shield_fireball_parry"
		};
		for ( const char *sound : sounds ) declManager->FindSound( sound );
		shieldPistolSlot = SlotForWeapon( "weapon_pistol" );
		flashlightSlot = SlotForWeapon( "weapon_flashlight" );
		quickGrenadeSlot = SlotForWeapon( "weapon_handgrenade" );
		const idDict *grenade = gameLocal.FindEntityDefDict( "weapon_handgrenade", false );
		if ( grenade ) {
			quickAmmo = inventory.AmmoIndexForAmmoClass( grenade->GetString( "ammoType" ) );
			quickProjectileDef = gameLocal.FindEntityDefDict( grenade->GetString( "def_projectile" ), false );
			if ( quickProjectileDef ) {
				quickPrimeSound = declManager->FindSound( quickProjectileDef->GetString( "snd_throw" ) );
			}
			if ( quickAnimator.SetModel( "remake_grenade_left" ) ) {
				quickAnimator.PlayAnim( ANIMCHANNEL_ALL, quickAnimator.GetAnim( "toss" ), 0, 0 );
			}
		}
		// Spawn and Restore both run during level loading. Resolve the layered
		// glove materials here so compositing and uploads finish before play.
		// Only D3HDP splits the reflected arms into a World_Arms surface.
		const bool hdArms = declManager->FindMaterial( "World_Arms", false ) != NULL;
		gloveViewSkin = declManager->FindSkin( "skins/reprisal/armour_gloves", false );
		gloveBodySkin = declManager->FindSkin( hdArms ? "skins/reprisal/body_gloves_hd" : "skins/reprisal/body_gloves", false );

		armorLampDef = gameLocal.FindEntityDefDict( "remake_armor_flashlight", false );
		if ( armorLampDef ) {
			armorSkinOn = declManager->FindSkin( armorLampDef->GetString( "skin_on" ) );
			armorSkinOff = declManager->FindSkin( armorLampDef->GetString( "skin_off" ) );
			const char* viewBeamSkin = armorLampDef->GetString( "skin_view_beam" );
			if ( *viewBeamSkin ) armorSkinViewBeam = declManager->FindSkin( viewBeamSkin );
			if ( armorLamp.SetModel( armorLampDef->GetString( "model" ) ) ) {
				// BFG's idle has no moving channels. Pose the lamp once and move it with the chest.
				const int idle = armorLamp.GetAnim( "idle" );
				if ( idle ) armorLamp.SetFrame( ANIMCHANNEL_ALL, idle, 1, gameLocal.time, 0 );
				armorLamp.CreateFrame( gameLocal.time, true );
				const jointHandle_t bulb = armorLamp.GetJointHandle( "flash" );
				idMat3 bulbAxis;
				if ( bulb != INVALID_JOINT ) armorLamp.GetJointTransform( bulb, gameLocal.time, armorBulb, bulbAxis );
			}
			armorBeam.lightId = LIGHTID_VIEW_MUZZLE_FLASH + entityNumber;
			armorBeam.start.Zero();
			armorBeam.lightCenter.Zero();
			armorBeam.shader = declManager->FindMaterial( armorLampDef->GetString( "mtr_flashShader" ) );
			armorBeam.target = armorBeam.end = armorLampDef->GetVector( "flashTarget" );
			armorBeam.right = armorLampDef->GetVector( "flashRight" );
			armorBeam.up = armorLampDef->GetVector( "flashUp" );
			const float radius = armorLampDef->GetFloat( "flashRadius" );
			armorBeam.lightRadius.Set( radius, radius, radius );
			const idVec3 color = armorLampDef->GetVector( "flashColor" );
			for ( int i = 0; i < 3; ++i ) armorBeam.shaderParms[i] = color[i];
			armorBeam.shaderParms[SHADERPARM_ALPHA] = 1.0f;
		}
		renderModelManager->FindModel( ZSEC_SHIELD_MODEL );
		renderModelManager->FindModel( SHIELD_COIL_MODEL );
		renderModelManager->FindModel( ZSEC_SHIELD_ARM );
		renderModelManager->FindModel( SHIELD_SPARK_MODEL );
		renderModelManager->FindModel( SHIELD_ROUND_MODEL );
		declManager->FindSound( "bullet_impact_metal" );
		declManager->FindType( DECL_MODELDEF, SPRINT_KICK_VIEW_MODEL, false );
		meleeAnimator.SetModel( KICK_VIEW_MODEL );
		gripJoint = meleeAnimator.GetJointHandle( "grip" );
		declManager->FindSound( "fist_whoosh" );
		declManager->FindSound( "fist_impact" );
	}
}

static const idEventDef EV_Player_MeleeImpact( "<remakeMeleeImpact>" );
static const idEventDef EV_Player_ShieldBashImpact( "<reprisalShieldBashImpact>" );
static const idEventDef EV_Player_ImpKickCheck( "<reprisalImpKickCheck>" );
const idEventDef EV_Player_GetButtons( "getButtons", NULL, 'd' );
const idEventDef EV_Player_GetMove( "getMove", NULL, 'v' );
const idEventDef EV_Player_GetViewAngles( "getViewAngles", NULL, 'v' );
const idEventDef EV_Player_StopFxFov( "stopFxFov" );
const idEventDef EV_Player_EnableWeapon( "enableWeapon" );
const idEventDef EV_Player_DisableWeapon( "disableWeapon" );
const idEventDef EV_Player_GetCurrentWeapon( "getCurrentWeapon", NULL, 's' );
const idEventDef EV_Player_GetPreviousWeapon( "getPreviousWeapon", NULL, 's' );
const idEventDef EV_Player_SelectWeapon( "selectWeapon", "s" );
const idEventDef EV_Player_GetWeaponEntity( "getWeaponEntity", NULL, 'e' );
const idEventDef EV_Player_OpenPDA( "openPDA" );
const idEventDef EV_Player_InPDA( "inPDA", NULL, 'd' );
const idEventDef EV_Player_ExitTeleporter( "exitTeleporter" );
const idEventDef EV_Player_StopAudioLog( "stopAudioLog" );
const idEventDef EV_Player_HideTip( "hideTip" );
const idEventDef EV_Player_LevelTrigger( "levelTrigger" );
const idEventDef EV_SpectatorTouch( "spectatorTouch", "et" );
const idEventDef EV_Player_GetIdealWeapon( "getIdealWeapon", NULL, 's' );
const idEventDef EV_Player_EnableFallDamage( "<enablefalldamage>", NULL); //Added for coop
const idEventDef EV_Player_EnableReadClientPhysics("<enablereadclientphysics>", NULL); //Added for coop

CLASS_DECLARATION( idActor, idPlayer )
	EVENT( EV_Player_MeleeImpact, idPlayer::Event_MeleeImpact )
	EVENT( EV_Player_ShieldBashImpact, idPlayer::Event_ShieldBashImpact )
	EVENT( EV_Player_ImpKickCheck, idPlayer::Event_ImpKickCheck )
	EVENT( EV_Player_GetButtons,			idPlayer::Event_GetButtons )
	EVENT( EV_Player_GetMove,					idPlayer::Event_GetMove )
	EVENT( EV_Player_GetViewAngles,				idPlayer::Event_GetViewAngles )
	EVENT( EV_Player_StopFxFov,					idPlayer::Event_StopFxFov )
	EVENT( EV_Player_EnableWeapon,				idPlayer::Event_EnableWeapon )
	EVENT( EV_Player_DisableWeapon,				idPlayer::Event_DisableWeapon )
	EVENT( EV_Player_GetCurrentWeapon,			idPlayer::Event_GetCurrentWeapon )
	EVENT( EV_Player_GetPreviousWeapon,			idPlayer::Event_GetPreviousWeapon )
	EVENT( EV_Player_SelectWeapon,				idPlayer::Event_SelectWeapon )
	EVENT( EV_Player_GetWeaponEntity,			idPlayer::Event_GetWeaponEntity )
	EVENT( EV_Player_OpenPDA,					idPlayer::Event_OpenPDA )
	EVENT( EV_Player_InPDA,						idPlayer::Event_InPDA )
	EVENT( EV_Player_ExitTeleporter,			idPlayer::Event_ExitTeleporter )
	EVENT( EV_Player_StopAudioLog,				idPlayer::Event_StopAudioLog )
	EVENT( EV_Player_HideTip,					idPlayer::Event_HideTip )
	EVENT( EV_Player_LevelTrigger,				idPlayer::Event_LevelTrigger )
	EVENT( EV_Gibbed,							idPlayer::Event_Gibbed )
	EVENT( EV_Player_GetIdealWeapon,			idPlayer::Event_GetIdealWeapon )
	EVENT( EV_Player_EnableFallDamage,			idPlayer::Event_EnableFallDamage)
	EVENT(EV_Player_EnableReadClientPhysics,	idPlayer::Event_EnableReadClientPhysics)
END_CLASS

const int MAX_RESPAWN_TIME = 10000;
const int RAGDOLL_DEATH_TIME = 3000;
const int MAX_PDAS = 64;
const int MAX_PDA_ITEMS = 128;
const int STEPUP_TIME = 200;
const int MAX_INVENTORY_ITEMS = 20;

idVec3 idPlayer::colorBarTable[ 5 ] = {
	idVec3( 0.25f, 0.25f, 0.25f ),
	idVec3( 1.00f, 0.00f, 0.00f ),
	idVec3( 0.00f, 0.80f, 0.10f ),
	idVec3( 0.20f, 0.50f, 0.80f ),
	idVec3( 1.00f, 0.80f, 0.10f )
};

/*
==============
idInventory::Clear
==============
*/
void idInventory::Clear( void ) {
	maxHealth		= 0;
	weapons			= 0;
	powerups		= 0;
	armor			= 0;
	maxarmor		= 0;
	deplete_armor	= 0;
	deplete_rate	= 0.0f;
	deplete_ammount	= 0;
	nextArmorDepleteTime = 0;

	memset( ammo, 0, sizeof( ammo ) );

	ClearPowerUps();

	// set to -1 so that the gun knows to have a full clip the first time we get it and at the start of the level
	memset( clip, -1, sizeof( clip ) );

	items.DeleteContents( true );
	memset(pdasViewed, 0, 4 * sizeof( pdasViewed[0] ) );
	pdas.Clear();
	videos.Clear();
	emails.Clear();
	selVideo = 0;
	selEMail = 0;
	selPDA = 0;
	selAudio = 0;
	pdaOpened = false;
	turkeyScore = false;

	levelTriggers.Clear();

	nextItemPickup = 0;
	nextItemNum = 1;
	onePickupTime = 0;
	pickupItemNames.Clear();
	objectiveNames.Clear();

	ammoPredictTime = 0;

	lastGiveTime = 0;

	ammoPulse	= false;
	weaponPulse	= false;
	armorPulse	= false;
}

/*
==============
idInventory::CoopClear
==============
*/
void idInventory::CoopClear( void ) {
	maxHealth		= 0;
	weapons			= 0;
	powerups		= 0;
	armor			= 0;
	maxarmor		= 0;
	deplete_armor	= 0;
	deplete_rate	= 0.0f;
	deplete_ammount	= 0;
	nextArmorDepleteTime = 0;

	memset( ammo, 0, sizeof( ammo ) );

	ClearPowerUps();

	// set to -1 so that the gun knows to have a full clip the first time we get it and at the start of the level
	memset( clip, -1, sizeof( clip ) );

	selVideo = 0;
	selEMail = 0;
	selPDA = 0;
	selAudio = 0;
	pdaOpened = false;
	turkeyScore = false;

	nextItemPickup = 0;
	nextItemNum = 1;
	onePickupTime = 0;
	pickupItemNames.Clear();
	objectiveNames.Clear();

	ammoPredictTime = 0;

	lastGiveTime = 0;

	ammoPulse	= false;
	weaponPulse	= false;
	armorPulse	= false;
}

/*
==============
idInventory::GivePowerUp
==============
*/
void idInventory::GivePowerUp( idPlayer *player, int powerup, int msec ) {
	if ( !msec ) {
		// get the duration from the .def files
		const idDeclEntityDef *def = NULL;
		switch ( powerup ) {
			case BERSERK:
				def = gameLocal.FindEntityDef( "powerup_berserk", false );
				break;
			case INVISIBILITY:
				def = gameLocal.FindEntityDef( "powerup_invisibility", false );
				break;
			case MEGAHEALTH:
				def = gameLocal.FindEntityDef( "powerup_megahealth", false );
				break;
			case ADRENALINE:
				def = gameLocal.FindEntityDef( "powerup_adrenaline", false );
				break;
		}
		if (gameLocal.mpGame.IsGametypeCoopBased() && !def) {
			common->DWarning("[COOP] Trying to give unkwown powerup!\n");
			return;
		} else {
			assert( def ); 
		}
		msec = def->dict.GetInt( "time" ) * 1000;
	}
	powerups |= 1 << powerup;
	powerupEndTime[ powerup ] = gameLocal.time + msec;
}

/*
==============
idInventory::ClearPowerUps
==============
*/
void idInventory::ClearPowerUps( void ) {
	int i;
	for ( i = 0; i < MAX_POWERUPS; i++ ) {
		powerupEndTime[ i ] = 0;
	}
	powerups = 0;
}

/*
==============
idInventory::GetPersistantData
==============
*/
void idInventory::GetPersistantData( idDict &dict ) {
	int		i;
	int		num;
	idDict	*item;
	idStr	key;
	const idKeyValue *kv;
	const char *name;

	// armor
	dict.SetInt( "armor", armor );

	// don't bother with powerups, maxhealth, maxarmor, or the clip

	// ammo
	for( i = 0; i < AMMO_NUMTYPES; i++ ) {
		name = idWeapon::GetAmmoNameForNum( ( ammo_t )i );
		if ( name ) {
			dict.SetInt( name, ammo[ i ] );
		}
	}

	// items
	num = 0;
	for( i = 0; i < items.Num(); i++ ) {
		item = items[ i ];

		// copy all keys with "inv_"
		kv = item->MatchPrefix( "inv_" );
		if ( kv ) {
			while( kv ) {
				sprintf( key, "item_%i %s", num, kv->GetKey().c_str() );
				dict.Set( key, kv->GetValue() );
				kv = item->MatchPrefix( "inv_", kv );
			}
			num++;
		}
	}
	dict.SetInt( "items", num );

	// pdas viewed
	for ( i = 0; i < 4; i++ ) {
		dict.SetInt( va("pdasViewed_%i", i), pdasViewed[i] );
	}

	dict.SetInt( "selPDA", selPDA );
	dict.SetInt( "selVideo", selVideo );
	dict.SetInt( "selEmail", selEMail );
	dict.SetInt( "selAudio", selAudio );
	dict.SetInt( "pdaOpened", pdaOpened );
	dict.SetInt( "turkeyScore", turkeyScore );

	// pdas
	for ( i = 0; i < pdas.Num(); i++ ) {
		sprintf( key, "pda_%i", i );
		dict.Set( key, pdas[ i ] );
	}
	dict.SetInt( "pdas", pdas.Num() );

	// video cds
	for ( i = 0; i < videos.Num(); i++ ) {
		sprintf( key, "video_%i", i );
		dict.Set( key, videos[ i ].c_str() );
	}
	dict.SetInt( "videos", videos.Num() );

	// emails
	for ( i = 0; i < emails.Num(); i++ ) {
		sprintf( key, "email_%i", i );
		dict.Set( key, emails[ i ].c_str() );
	}

	dict.SetInt( "emails", emails.Num() );

	// weapons
	dict.SetInt( "weapon_bits", weapons );

	dict.SetInt( "levelTriggers", levelTriggers.Num() );
	for ( i = 0; i < levelTriggers.Num(); i++ ) {
		sprintf( key, "levelTrigger_Level_%i", i );
		dict.Set( key, levelTriggers[i].levelName );
		sprintf( key, "levelTrigger_Trigger_%i", i );
		dict.Set( key, levelTriggers[i].triggerName );
	}
}

/*
==============
idInventory::RestoreInventory
==============
*/
void idInventory::RestoreInventory( idPlayer *owner, const idDict &dict ) {
	int			i;
	int			num;
	idDict		*item;
	idStr		key;
	idStr		itemname;
	const idKeyValue *kv;
	const char	*name;

	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		CoopClear();
	} else {
		Clear();
	}

	// health/armor
	maxHealth		= dict.GetInt( "maxhealth", "100" );
	armor			= dict.GetInt( "armor", "50" );
	maxarmor		= dict.GetInt( "maxarmor", "100" );
	deplete_armor	= dict.GetInt( "deplete_armor", "0" );
	deplete_rate	= dict.GetFloat( "deplete_rate", "2.0" );
	deplete_ammount	= dict.GetInt( "deplete_ammount", "1" );

	// the clip and powerups aren't restored

	// ammo
	for( i = 0; i < AMMO_NUMTYPES; i++ ) {
		name = idWeapon::GetAmmoNameForNum( ( ammo_t )i );
		if ( name ) {
			ammo[ i ] = dict.GetInt( name );
		}
	}

	if (!gameLocal.mpGame.IsGametypeCoopBased()) {
		// items
		num = dict.GetInt( "items" );
		items.SetNum( num );
		for( i = 0; i < num; i++ ) {
			item = new idDict();
			items[ i ] = item;
			sprintf( itemname, "item_%i ", i );
			kv = dict.MatchPrefix( itemname );
			while( kv ) {
				key = kv->GetKey();
				key.Strip( itemname );
				item->Set( key, kv->GetValue() );
				kv = dict.MatchPrefix( itemname, kv );
			}
		}

		// pdas viewed
		for ( i = 0; i < 4; i++ ) {
			pdasViewed[i] = dict.GetInt(va("pdasViewed_%i", i));
		}
	}

	selPDA = dict.GetInt( "selPDA" );
	selEMail = dict.GetInt( "selEmail" );
	selVideo = dict.GetInt( "selVideo" );
	selAudio = dict.GetInt( "selAudio" );
	pdaOpened = dict.GetBool( "pdaOpened" );
	turkeyScore = dict.GetBool( "turkeyScore" );

	if (!gameLocal.mpGame.IsGametypeCoopBased() || ( gameLocal.isServer && gameLocal.gameType == GAME_COOP )) {
		// pdas
		num = dict.GetInt( "pdas" );
		pdas.SetNum( num );
		for ( i = 0; i < num; i++ ) {
			sprintf( itemname, "pda_%i", i );
			pdas[i] = dict.GetString( itemname, "default" );
		}

		// videos
		num = dict.GetInt( "videos" );
		videos.SetNum( num );
		for ( i = 0; i < num; i++ ) {
			sprintf( itemname, "video_%i", i );
			videos[i] = dict.GetString( itemname, "default" );
		}

		// emails
		num = dict.GetInt( "emails" );
		emails.SetNum( num );
		for ( i = 0; i < num; i++ ) {
			sprintf( itemname, "email_%i", i );
			emails[i] = dict.GetString( itemname, "default" );
		}

	}
	// weapons are stored as a number for persistant data, but as strings in the entityDef
	weapons	= dict.GetInt( "weapon_bits", "0" );

	Give( owner, dict, "weapon", dict.GetString( "weapon" ), NULL, false, true );

	if (gameLocal.mpGame.IsGametypeCoopBased() && !dict.GetBool( "coop_world_loadout" )) {
		GiveSpawnItemsToPlayer(owner, dict);
	}
	if (!gameLocal.mpGame.IsGametypeCoopBased()) {

		num = dict.GetInt( "levelTriggers" );
		for ( i = 0; i < num; i++ ) {
			sprintf( itemname, "levelTrigger_Level_%i", i );
			idLevelTriggerInfo lti;
			lti.levelName = dict.GetString( itemname );
			sprintf( itemname, "levelTrigger_Trigger_%i", i );
			lti.triggerName = dict.GetString( itemname );
			levelTriggers.Append( lti );
		}

	}

}

/*
==============
idInventory::Save
==============
*/
void idInventory::Save( idSaveGame *savefile ) const {
	int i;

	savefile->WriteInt( maxHealth );
	savefile->WriteInt( weapons );
	savefile->WriteInt( powerups );
	savefile->WriteInt( armor );
	savefile->WriteInt( maxarmor );
	savefile->WriteInt( ammoPredictTime );
	savefile->WriteInt( deplete_armor );
	savefile->WriteFloat( deplete_rate );
	savefile->WriteInt( deplete_ammount );
	savefile->WriteInt( nextArmorDepleteTime );

	for( i = 0; i < AMMO_NUMTYPES; i++ ) {
		savefile->WriteInt( ammo[ i ] );
	}
	for( i = 0; i < MAX_WEAPONS; i++ ) {
		savefile->WriteInt( clip[ i ] );
	}
	for( i = 0; i < MAX_POWERUPS; i++ ) {
		savefile->WriteInt( powerupEndTime[ i ] );
	}

	savefile->WriteInt( items.Num() );
	for( i = 0; i < items.Num(); i++ ) {
		savefile->WriteDict( items[ i ] );
	}

	savefile->WriteInt( pdasViewed[0] );
	savefile->WriteInt( pdasViewed[1] );
	savefile->WriteInt( pdasViewed[2] );
	savefile->WriteInt( pdasViewed[3] );

	savefile->WriteInt( selPDA );
	savefile->WriteInt( selVideo );
	savefile->WriteInt( selEMail );
	savefile->WriteInt( selAudio );
	savefile->WriteBool( pdaOpened );
	savefile->WriteBool( turkeyScore );

	savefile->WriteInt( pdas.Num() );
	for( i = 0; i < pdas.Num(); i++ ) {
		savefile->WriteString( pdas[ i ] );
	}

	savefile->WriteInt( pdaSecurity.Num() );
	for( i=0; i < pdaSecurity.Num(); i++ ) {
		savefile->WriteString( pdaSecurity[ i ] );
	}

	savefile->WriteInt( videos.Num() );
	for( i = 0; i < videos.Num(); i++ ) {
		savefile->WriteString( videos[ i ] );
	}

	savefile->WriteInt( emails.Num() );
	for ( i = 0; i < emails.Num(); i++ ) {
		savefile->WriteString( emails[ i ] );
	}

	savefile->WriteInt( nextItemPickup );
	savefile->WriteInt( nextItemNum );
	savefile->WriteInt( onePickupTime );

	savefile->WriteInt( pickupItemNames.Num() );
	for( i = 0; i < pickupItemNames.Num(); i++ ) {
		savefile->WriteString( pickupItemNames[i].icon );
		savefile->WriteString( pickupItemNames[i].name );
	}

	savefile->WriteInt( objectiveNames.Num() );
	for( i = 0; i < objectiveNames.Num(); i++ ) {
		savefile->WriteString( objectiveNames[i].screenshot );
		savefile->WriteString( objectiveNames[i].text );
		savefile->WriteString( objectiveNames[i].title );
	}

	savefile->WriteInt( levelTriggers.Num() );
	for ( i = 0; i < levelTriggers.Num(); i++ ) {
		savefile->WriteString( levelTriggers[i].levelName );
		savefile->WriteString( levelTriggers[i].triggerName );
	}

	savefile->WriteBool( ammoPulse );
	savefile->WriteBool( weaponPulse );
	savefile->WriteBool( armorPulse );

	savefile->WriteInt( lastGiveTime );
}

/*
==============
idInventory::Restore
==============
*/
void idInventory::Restore( idRestoreGame *savefile ) {
	int i, num;

	savefile->ReadInt( maxHealth );
	savefile->ReadInt( weapons );
	savefile->ReadInt( powerups );
	savefile->ReadInt( armor );
	savefile->ReadInt( maxarmor );
	savefile->ReadInt( ammoPredictTime );
	savefile->ReadInt( deplete_armor );
	savefile->ReadFloat( deplete_rate );
	savefile->ReadInt( deplete_ammount );
	savefile->ReadInt( nextArmorDepleteTime );

	for( i = 0; i < AMMO_NUMTYPES; i++ ) {
		savefile->ReadInt( ammo[ i ] );
	}
	for( i = 0; i < MAX_WEAPONS; i++ ) {
		savefile->ReadInt( clip[ i ] );
	}
	for( i = 0; i < MAX_POWERUPS; i++ ) {
		savefile->ReadInt( powerupEndTime[ i ] );
	}

	savefile->ReadInt( num );
	for( i = 0; i < num; i++ ) {
		idDict *itemdict = new idDict;

		savefile->ReadDict( itemdict );
		items.Append( itemdict );
	}

	// pdas
	savefile->ReadInt( pdasViewed[0] );
	savefile->ReadInt( pdasViewed[1] );
	savefile->ReadInt( pdasViewed[2] );
	savefile->ReadInt( pdasViewed[3] );

	savefile->ReadInt( selPDA );
	savefile->ReadInt( selVideo );
	savefile->ReadInt( selEMail );
	savefile->ReadInt( selAudio );
	savefile->ReadBool( pdaOpened );
	savefile->ReadBool( turkeyScore );

	savefile->ReadInt( num );
	for( i = 0; i < num; i++ ) {
		idStr strPda;
		savefile->ReadString( strPda );
		pdas.Append( strPda );
	}

	// pda security clearances
	savefile->ReadInt( num );
	for ( i = 0; i < num; i++ ) {
		idStr invName;
		savefile->ReadString( invName );
		pdaSecurity.Append( invName );
	}

	// videos
	savefile->ReadInt( num );
	for( i = 0; i < num; i++ ) {
		idStr strVideo;
		savefile->ReadString( strVideo );
		videos.Append( strVideo );
	}

	// email
	savefile->ReadInt( num );
	for( i = 0; i < num; i++ ) {
		idStr strEmail;
		savefile->ReadString( strEmail );
		emails.Append( strEmail );
	}

	savefile->ReadInt( nextItemPickup );
	savefile->ReadInt( nextItemNum );
	savefile->ReadInt( onePickupTime );
	savefile->ReadInt( num );
	for( i = 0; i < num; i++ ) {
		idItemInfo info;

		savefile->ReadString( info.icon );
		savefile->ReadString( info.name );
		if ( !info.icon.Icmp( "guis/assets/remake_hd/shotgun_magazine" ) ) continue;
		if ( !info.icon.Icmp( "guis/assets/remake_hd/impact_module" ) ) info.icon = "guis/assets/hud/icons/pistolw";
		info.name = RestoredPickupLabel( info.name );

		pickupItemNames.Append( info );
	}

	savefile->ReadInt( num );
	for( i = 0; i < num; i++ ) {
		idObjectiveInfo obj;

		savefile->ReadString( obj.screenshot );
		savefile->ReadString( obj.text );
		savefile->ReadString( obj.title );

		objectiveNames.Append( obj );
	}

	savefile->ReadInt( num );
	for ( i = 0; i < num; i++ ) {
		idLevelTriggerInfo lti;
		savefile->ReadString( lti.levelName );
		savefile->ReadString( lti.triggerName );
		levelTriggers.Append( lti );
	}

	savefile->ReadBool( ammoPulse );
	savefile->ReadBool( weaponPulse );
	savefile->ReadBool( armorPulse );

	savefile->ReadInt( lastGiveTime );
}

/*
==============
idInventory::AmmoIndexForAmmoClass
==============
*/
ammo_t idInventory::AmmoIndexForAmmoClass( const char *ammo_classname ) const {
	return idWeapon::GetAmmoNumForName( ammo_classname );
}

/*
==============
idInventory::AmmoIndexForAmmoClass
==============
*/
int idInventory::MaxAmmoForAmmoClass( idPlayer *owner, const char *ammo_classname ) const {
	return owner->spawnArgs.GetInt( va( "max_%s", ammo_classname ), "0" );
}

/*
==============
idInventory::AmmoPickupNameForIndex
==============
*/
const char *idInventory::AmmoPickupNameForIndex( ammo_t ammonum ) const {
	return idWeapon::GetAmmoPickupNameForNum( ammonum );
}

/*
==============
idInventory::WeaponIndexForAmmoClass
mapping could be prepared in the constructor
==============
*/
int idInventory::WeaponIndexForAmmoClass( const idDict & spawnArgs, const char *ammo_classname ) const {
	int i;
	const char *weapon_classname;
	for( i = 0; i < MAX_WEAPONS; i++ ) {
		weapon_classname = spawnArgs.GetString( va( "def_weapon%d", i ) );
		if ( !weapon_classname ) {
			continue;
		}
		const idDeclEntityDef *decl = gameLocal.FindEntityDef( weapon_classname, false );
		if ( !decl ) {
			continue;
		}
		if ( !idStr::Icmp( ammo_classname, decl->dict.GetString( "ammoType" ) ) ) {
			return i;
		}
	}
	return -1;
}

/*
==============
idInventory::AmmoIndexForWeaponClass
==============
*/
ammo_t idInventory::AmmoIndexForWeaponClass( const char *weapon_classname, int *ammoRequired ) {
	const idDeclEntityDef *decl = gameLocal.FindEntityDef( weapon_classname, false );
	if ( !decl ) {
		gameLocal.Error( "Unknown weapon in decl '%s'", weapon_classname );
	}
	if ( ammoRequired ) {
		*ammoRequired = decl->dict.GetInt( "ammoRequired" );
	}
	ammo_t ammo_i = AmmoIndexForAmmoClass( decl->dict.GetString( "ammoType" ) );
	return ammo_i;
}

/*
==============
idInventory::AddPickupName
==============
*/
void idInventory::AddPickupName( const char *name, const char *icon ) {
	int num;

	if (!name && gameLocal.mpGame.IsGametypeCoopBased()) {
		return; //avoid possible crash in coop (rbdoom3bfg librecoop)
	}


	num = pickupItemNames.Num();
	if ( ( num == 0 ) || ( pickupItemNames[ num - 1 ].name.Icmp( name ) != 0 ) ) {
		idItemInfo &info = pickupItemNames.Alloc();

		if ( idStr::Cmpn( name, STRTABLE_ID, STRTABLE_ID_LENGTH ) == 0 ) {
			info.name = common->GetLanguageDict()->GetString( name );
		} else {
			info.name = name;
		}
		info.icon = icon;
	}
}

/*
==============
idInventory::Give
==============
*/
bool idInventory::Give( idPlayer *owner, const idDict &spawnArgs, const char *statname, const char *value, int *idealWeapon, bool updateHud, bool startingEquipment ) {
	int						i;
	const char				*pos;
	const char				*end;
	int						len;
	idStr					weaponString;
	int						max;
	const idDeclEntityDef	*weaponDecl, *ammoDecl;
	bool					tookWeapon;
	int						amount;
	idItemInfo				info;
	const char				*name;
	const idKeyValue		*arg;

	if ( !idStr::Icmpn( statname, "ammo_", 5 ) ) {
		i = AmmoIndexForAmmoClass( statname );
		max = MaxAmmoForAmmoClass( owner, statname );
		if ( ammo[ i ] >= max ) {
			return false;
		}
		amount = atoi( value );
		if ( amount ) {
			const long long total = static_cast<long long>( ammo[i] ) + amount;
			ammo[i] = static_cast<int>( ( max > 0 && total > max ) ? max : total );
			ammoPulse = true;

			name = spawnArgs.GetBool( "reprisal_ammo_label" ) ? spawnArgs.GetString( "inv_name" ) : AmmoPickupNameForIndex( i );
			if ( idStr::Length( name ) ) {
				AddPickupName( name, "" );
			}
		}
	} else if ( !idStr::Icmp( statname, "armor" ) ) {
		if ( armor >= maxarmor ) {
			return false;	// can't hold any more, so leave the item
		}
		amount = atoi( value );
		if ( amount ) {
			armor += amount;
			if ( owner && amount>0 && !gameLocal.isMultiplayer ) owner->spawnArgs.SetBool("reprisal_armour_gloves",true);
			if ( armor > maxarmor ) {
				armor = maxarmor;
			}
			nextArmorDepleteTime = 0;
			armorPulse = true;
		}
	} else if ( idStr::FindText( statname, "inclip_" ) == 0 ) {
		i = WeaponIndexForAmmoClass( spawnArgs, statname + 7 );
		if ( i != -1 ) {
			// set, don't add. not going over the clip size limit.
			clip[ i ] = atoi( value );
		}
	} else if ( !idStr::Icmp( statname, "berserk" ) ) {
		GivePowerUp( owner, BERSERK, SEC2MS( atof( value ) ) );
	} else if ( !idStr::Icmp( statname, "mega" ) ) {
		GivePowerUp( owner, MEGAHEALTH, SEC2MS( atof( value ) ) );
	} else if ( !idStr::Icmp( statname, "weapon" ) ) {
		tookWeapon = false;
		for( pos = value; pos != NULL; pos = end ) {
			end = strchr( pos, ',' );
			if ( end ) {
				len = end - pos;
				end++;
			} else {
				len = strlen( pos );
			}

			idStr weaponName( pos, 0, len );
			// Both flashlight modes share the campaign equipment pickup.
			if ( ( !gameLocal.isMultiplayer || ( gameLocal.gameType == GAME_COOP && gameLocal.isServer ) ) && weaponName == "weapon_flashlight" ) {
				if ( !startingEquipment ) owner->GiveArmorFlashlight();
				tookWeapon = true;
				continue;
			}

			// find the number of the matching weapon name
			for( i = 0; i < MAX_WEAPONS; i++ ) {
				if ( weaponName == spawnArgs.GetString( va( "def_weapon%d", i ) ) ) {
					break;
				}
			}

			if ( i >= MAX_WEAPONS ) {
				gameLocal.Error( "Unknown weapon '%s'", weaponName.c_str() );
			}

			// cache the media for this weapon
			weaponDecl = gameLocal.FindEntityDef( weaponName, false );

			// don't pickup "no ammo" weapon types twice
			// not for D3 SP .. there is only one case in the game where you can get a no ammo
			// weapon when you might already have it, in that case it is more conistent to pick it up
			if ( gameLocal.isMultiplayer && weaponDecl && ( weapons & ( 1 << i ) ) && !weaponDecl->dict.GetInt( "ammoRequired" ) ) {
				continue;
			}

			if ( !gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) || ( weaponName == "weapon_fists" ) || ( weaponName == "weapon_soulcube" ) ) {
				if ( ( weapons & ( 1 << i ) ) == 0 || gameLocal.isMultiplayer ) {
					if ( ( gameLocal.gameType != GAME_COOP || ( weapons & ( 1 << i ) ) == 0 ) &&
						 ( gameLocal.gameType == GAME_COOP || owner->GetUserInfo()->GetBool( "ui_autoSwitch" ) ) && idealWeapon &&
						 ( gameLocal.isMultiplayer || weaponName != "weapon_soulcube" ) ) {
						assert( !gameLocal.isClient );
						*idealWeapon = i;
					}
					if ( owner->hud && updateHud && lastGiveTime + 1000 < gameLocal.time ) {
						owner->hud->SetStateInt( "newWeapon", i );
						owner->hud->HandleNamedEvent( "newWeapon" );
						// New slots have no Large window in the retail HUD. Reuse its
						// centered schematic overlay without changing the saved GUI tree.
						const char *pickup = weaponDecl ? weaponDecl->dict.GetString( "hud_weapon_icon" ) : "";
						if ( *pickup && !gameLocal.isMultiplayer ) {
							const char *name = weaponDecl->dict.GetString( "display_name", weaponName.c_str() );
							owner->hud->SetStateString( "module_icon", pickup );
							owner->hud->SetStateString( "module_name", common->GetLanguageDict()->GetString( name ) );
							owner->hud->StateChanged( gameLocal.time );
							owner->hud->HandleNamedEvent( "newWeaponModule" );
						}
						lastGiveTime = gameLocal.time;
					}
					weaponPulse = true;
					weapons |= ( 1 << i );
					tookWeapon = true;
				}
			}
		}
		return tookWeapon;
	} else if ( !idStr::Icmp( statname, "ammospawn" ) ) { //added for coop
		for( pos = value; pos != NULL; pos = end ) {
			end = strchr( pos, ',' );
			if ( end ) {
				len = end - pos;
				end++;
			} else {
				len = strlen( pos );
			}

			idStr ammoName( pos, 0, len );

			ammoDecl = gameLocal.FindEntityDef( ammoName, false ); 

			if (!ammoDecl) {
				gameLocal.Warning("ammospawn: %s item does not exists\n", ammoName.c_str());
				continue;
			}
			for( int j = 0; j < ammoDecl->dict.GetNumKeyVals(); j++ ) {
				arg = ammoDecl->dict.GetKeyVal( j );
				if ( arg->GetKey().Left( 4 ) == "inv_" ) {
					Give( owner, owner->spawnArgs, arg->GetKey().Right( arg->GetKey().Length() - 4 ), arg->GetValue(), NULL,  true );
				}
			}
			//owner->GiveItem(ammoName);
		}
		return true;
	} else if ( !idStr::Icmp( statname, "item" ) || !idStr::Icmp( statname, "icon" ) || !idStr::Icmp( statname, "name" ) ) {
		// ignore these as they're handled elsewhere
		return false;
	} else {
		// unknown item
		gameLocal.Warning( "Unknown stat '%s' added to player's inventory", statname );
		return false;
	}

	return true;
}

/*
===============
idInventoy::Drop
===============
*/
void idInventory::Drop( const idDict &spawnArgs, const char *weapon_classname, int weapon_index ) {
	// remove the weapon bit
	// also remove the ammo associated with the weapon as we pushed it in the item
	assert( weapon_index != -1 || weapon_classname );
	if ( weapon_index == -1 ) {
		for( weapon_index = 0; weapon_index < MAX_WEAPONS; weapon_index++ ) {
			if ( !idStr::Icmp( weapon_classname, spawnArgs.GetString( va( "def_weapon%d", weapon_index ) ) ) ) {
				break;
			}
		}
		if ( weapon_index >= MAX_WEAPONS ) {
			gameLocal.Error( "Unknown weapon '%s'", weapon_classname );
		}
	} else if ( !weapon_classname ) {
		weapon_classname = spawnArgs.GetString( va( "def_weapon%d", weapon_index ) );
	}
	weapons &= ( 0xffffffff ^ ( 1 << weapon_index ) );
	ammo_t ammo_i = AmmoIndexForWeaponClass( weapon_classname, NULL );
	if ( ammo_i ) {
		clip[ weapon_index ] = -1;
		ammo[ ammo_i ] = 0;
	}
}

/*
===============
idInventory::HasAmmo
===============
*/
int idInventory::HasAmmo( ammo_t type, int amount ) {
	if ( ( type == 0 ) || !amount ) {
		// always allow weapons that don't use ammo to fire
		return -1;
	}

	// check if we have infinite ammo
	if ( ammo[ type ] < 0 ) {
		return -1;
	}

	// return how many shots we can fire
	return ammo[ type ] / amount;
}

/*
===============
idInventory::HasAmmo
===============
*/
int idInventory::HasAmmo( const char *weapon_classname ) {
	int ammoRequired;
	ammo_t ammo_i = AmmoIndexForWeaponClass( weapon_classname, &ammoRequired );
	return HasAmmo( ammo_i, ammoRequired );
}

/*
===============
idInventory::UseAmmo
===============
*/
bool idInventory::UseAmmo( ammo_t type, int amount ) {
	if ( !HasAmmo( type, amount ) ) {
		return false;
	}

	// take an ammo away if not infinite
	if ( ammo[ type ] >= 0 ) {
		ammo[ type ] -= amount;
		ammoPredictTime = gameLocal.time; // mp client: we predict this. mark time so we're not confused by snapshots
	}

	return true;
}

/*
===============
idInventory::UpdateArmor
===============
*/
void idInventory::UpdateArmor( void ) {
	if ( deplete_armor != 0.0f && deplete_armor < armor ) {
		if ( !nextArmorDepleteTime ) {
			nextArmorDepleteTime = gameLocal.time + deplete_rate * 1000;
		} else if ( gameLocal.time > nextArmorDepleteTime ) {
			armor -= deplete_ammount;
			if ( armor < deplete_armor ) {
				armor = deplete_armor;
			}
			nextArmorDepleteTime = gameLocal.time + deplete_rate * 1000;
		}
	}
}


/*
==============
idInventory::CS_CoopClear
==============
*/
void idInventory::CS_CoopClear( void ) {
	memset(pdasViewed, 0, 4 * sizeof( pdasViewed[0] ) );
	pdas.Clear();
	videos.Clear();
	emails.Clear();
}


/*
==============
idInventory::CS_GetPersistantData
==============
*/
void idInventory::CS_GetPersistantData( idDict &dict ) {
	int		i;
	int		num;
	idDict	*item;
	idStr	key;
	const idKeyValue *kv;
	const char *name;


	// pdas viewed
	for ( i = 0; i < 4; i++ ) {
		dict.SetInt( va("pdasViewed_%i", i), pdasViewed[i] );
	}

	// pdas
	for ( i = 0; i < pdas.Num(); i++ ) {
		sprintf( key, "pda_%i", i );
		dict.Set( key, pdas[ i ] );
	}
	dict.SetInt( "pdas", pdas.Num() );

	// video cds
	for ( i = 0; i < videos.Num(); i++ ) {
		sprintf( key, "video_%i", i );
		dict.Set( key, videos[ i ].c_str() );
	}
	dict.SetInt( "videos", videos.Num() );

	// emails
	for ( i = 0; i < emails.Num(); i++ ) {
		sprintf( key, "email_%i", i );
		dict.Set( key, emails[ i ].c_str() );
	}
	dict.SetInt( "emails", emails.Num() );
}

/*
==============
idInventory::CS_RestoreInventory
==============
*/
void idInventory::CS_RestoreInventory( idPlayer *owner, const idDict &dict ) {
	int			i;
	int			num;
	idDict		*item;
	idStr		key;
	idStr		itemname;
	const idKeyValue *kv;
	const char	*name;

	CS_CoopClear();

	// pdas viewed
	for ( i = 0; i < 4; i++ ) {
		pdasViewed[i] = dict.GetInt(va("pdasViewed_%i", i));
	}

	// pdas
	num = dict.GetInt( "pdas" );
	pdas.SetNum( num );
	for ( i = 0; i < num; i++ ) {
		sprintf( itemname, "pda_%i", i );
		pdas[i] = dict.GetString( itemname, "default" );
	}

	// videos
	num = dict.GetInt( "videos" );
	videos.SetNum( num );
	for ( i = 0; i < num; i++ ) {
		sprintf( itemname, "video_%i", i );
		videos[i] = dict.GetString( itemname, "default" );
	}

	// emails
	num = dict.GetInt( "emails" );
	emails.SetNum( num );
	for ( i = 0; i < num; i++ ) {
		sprintf( itemname, "email_%i", i );
		emails[i] = dict.GetString( itemname, "default" );
	}
}

/*
===============
idInventory::GiveSpawnItemsToPlayer

Give items defined at "spawn_items" to the current player
===============
*/
void idInventory::GiveSpawnItemsToPlayer( idPlayer *owner, const idDict &dict ) {
	idStr map = gameLocal.serverInfo.GetString( "si_map" );

	map.StripFileExtension();

	int num = declManager->GetNumDecls( DECL_MAPDEF );
	int i, j;

	for ( i = 0; i < num; i++ ) {
		const idDeclEntityDef *mapDef = static_cast<const idDeclEntityDef *>( declManager->DeclByIndex( DECL_MAPDEF, i ) );

		if ( mapDef && idStr::Icmp( mapDef->GetName(), map.c_str() ) == 0 ) {
			if ( mapDef->dict.GetString("spawn_weapons" )) {
				gameLocal.DebugPrintf("Giving weapons to player %d\n", owner->entityNumber);
				Give( owner, dict, "weapon", mapDef->dict.GetString( "spawn_weapons" ), NULL, false );
			}
			if ( mapDef->dict.GetString("spawn_ammo" )) {
				gameLocal.DebugPrintf("Giving ammo to player %d\n", owner->entityNumber);
				Give( owner, dict, "ammospawn", mapDef->dict.GetString( "spawn_ammo" ), NULL, false );
			}
			return;
		}
	}
}

/*
==============
idPlayer::idPlayer
==============
*/
idPlayer::idPlayer() {
	memset( &usercmd, 0, sizeof( usercmd ) );

	noclip					= false;
	godmode					= false;

	spawnAnglesSet			= false;
	spawnAngles				= ang_zero;
	viewAngles				= ang_zero;
	cmdAngles				= ang_zero;

	oldButtons				= 0;
	buttonMask				= 0;
	oldFlags				= 0;

	lastHitTime				= 0;
	lastSndHitTime			= 0;
	lastSavingThrowTime		= 0;

	weapon					= NULL;

	hud						= NULL;
	objectiveSystem			= NULL;
	objectiveSystemOpen		= false;

	heartRate				= BASE_HEARTRATE;
	heartInfo.Init( 0, 0, 0, 0 );
	lastHeartAdjust			= 0;
	lastHeartBeat			= 0;
	lastDmgTime				= 0;
	deathClearContentsTime	= 0;
	lastArmorPulse			= -10000;
	stamina					= 0.0f;
	healthPool				= 0.0f;
	nextHealthPulse			= 0;
	healthPulse				= false;

	scoreBoardOpen			= false;
	forceScoreBoard			= false;
	forceRespawn			= false;
	spectating				= false;
	spectator				= 0;
	colorBar				= vec3_zero;
	colorBarIndex			= 0;
	forcedReady				= false;
	wantSpectate			= false;

	lastHitToggle			= false;

	minRespawnTime			= 0;
	maxRespawnTime			= 0;

	firstPersonViewOrigin	= vec3_zero;
	firstPersonViewAxis		= mat3_identity;

	hipJoint				= INVALID_JOINT;
	chestJoint				= INVALID_JOINT;
	headJoint				= INVALID_JOINT;

	bobFoot					= 0;
	bobFrac					= 0.0f;
	bobfracsin				= 0.0f;
	bobCycle				= 0;
	xyspeed					= 0.0f;
	stepUpTime				= 0;
	stepUpDelta				= 0.0f;
	idealLegsYaw			= 0.0f;
	legsYaw					= 0.0f;
	legsForward				= true;
	oldViewYaw				= 0.0f;
	viewBobAngles			= ang_zero;
	viewBob					= vec3_zero;
	landChange				= 0;
	landTime				= 0;

	currentWeapon			= -1;
	idealWeapon				= -1;
	previousWeapon			= -1;
	weaponSwitchTime		=  0;
	weaponEnabled			= true;
	weapon_soulcube			= -1;
	weapon_pda				= -1;
	weapon_fists			= -1;
	showWeaponViewModel		= true;

	skin					= NULL;
	powerUpSkin				= NULL;
	baseSkinName			= "";

	numProjectilesFired		= 0;
	numProjectileHits		= 0;

	airless					= false;
	airTics					= 0;
	lastAirDamage			= 0;

	gibDeath				= false;
	gibsLaunched			= false;
	gibsDir					= vec3_zero;

	zoomFov.Init( 0, 0, 0, 0 );
	centerView.Init( 0, 0, 0, 0 );
	fxFov					= false;

	influenceFov			= 0;
	influenceActive			= 0;
	influenceRadius			= 0.0f;
	influenceEntity			= NULL;
	influenceMaterial		= NULL;
	influenceSkin			= NULL;

	privateCameraView		= NULL;

	memset( loggedViewAngles, 0, sizeof( loggedViewAngles ) );
	memset( loggedAccel, 0, sizeof( loggedAccel ) );
	currentLoggedAccel	= 0;

	focusTime				= 0;
	focusGUIent				= NULL;
	focusUI					= NULL;
	coopRemotePda = false;
	coopPressedPanel = NULL;
	focusCharacter			= NULL;
	talkCursor				= 0;
	focusVehicle			= NULL;
	cursor					= NULL;

	oldMouseX				= 0;
	oldMouseY				= 0;

	pdaAudio				= "";
	pdaVideo				= "";
	pdaVideoWave			= "";

	lastDamageDef			= 0;
	lastDamageDir			= vec3_zero;
	lastDamageLocation		= 0;
	smoothedFrame			= 0;
	smoothedOriginUpdated	= false;
	smoothedOrigin			= vec3_zero;
	smoothedAngles			= ang_zero;

	fl.networkSync			= true;

	latchedTeam				= -1;
	doingDeathSkin			= false;
	weaponGone				= false;
	useInitialSpawns		= false;
	tourneyRank				= 0;
	lastSpectateTeleport	= 0;
	tourneyLine				= 0;
	hiddenWeapon			= false;
	tipUp					= false;
	objectiveUp				= false;
	teleportEntity			= NULL;
	teleportKiller			= -1;
	respawning				= false;
	ready					= false;
	leader					= false;
	lastSpectateChange		= 0;
	lastTeleFX				= -9999;
	weaponCatchup			= false;
	lastSnapshotSequence	= 0;

	MPAim					= -1;
	lastMPAim				= -1;
	lastMPAimTime			= 0;
	MPAimFadeTime			= 0;
	MPAimHighlight			= false;

	spawnedTime				= 0;
	lastManOver				= false;
	lastManPlayAgain		= false;
	lastManPresent			= false;

	isTelefragged			= false;

	isLagged				= false;
	isChatting				= false;

	selfSmooth				= false;

	//adde for COOP by stradex
  sync_guip.x = 0.0;
  sync_guip.y = 0.0;
  sync_guip.guiId = 0;
	fl.coopNetworkSync = true;
	forceNetworkSync = true;
	forceSPSpawnPoint = false;
	snapshotPriority		= 1;
	nextSendPhysicsInfoTime = 0;
	serverOverridePositionTime = 0;		//added from Doom 3 BFG Edition for clientside movement
	nextTimeCoopTeleported = 0;
	playerDamageReceived	= 0;		//added g_clientsideDamage 1
	nextTimeReadHealth		= 0; 		//added g_clientsideDamage 1
	nextTimeSendDamage = 0;
	noFallDamage			= false;	//added to fix bug related with fall damage and teleport with net_clientsideMovement 1
	clientTeleported		= false;	//added to fix bug related with fall damage and teleport with net_clientsideMovement 1
	clientSpawnedByServer	= false;	//added to fix bug related with fall damage and teleport with net_clientsideMovement 1
	firstTimeSpawnedInMap	= true;
}

/*
==============
idPlayer::LinkScriptVariables

set up conditions for animation
==============
*/
void idPlayer::LinkScriptVariables( void ) {
	AI_FORWARD.LinkTo(			scriptObject, "AI_FORWARD" );
	AI_BACKWARD.LinkTo(			scriptObject, "AI_BACKWARD" );
	AI_STRAFE_LEFT.LinkTo(		scriptObject, "AI_STRAFE_LEFT" );
	AI_STRAFE_RIGHT.LinkTo(		scriptObject, "AI_STRAFE_RIGHT" );
	AI_ATTACK_HELD.LinkTo(		scriptObject, "AI_ATTACK_HELD" );
	AI_WEAPON_FIRED.LinkTo(		scriptObject, "AI_WEAPON_FIRED" );
	AI_JUMP.LinkTo(				scriptObject, "AI_JUMP" );
	AI_DEAD.LinkTo(				scriptObject, "AI_DEAD" );
	AI_CROUCH.LinkTo(			scriptObject, "AI_CROUCH" );
	AI_ONGROUND.LinkTo(			scriptObject, "AI_ONGROUND" );
	AI_ONLADDER.LinkTo(			scriptObject, "AI_ONLADDER" );
	AI_HARDLANDING.LinkTo(		scriptObject, "AI_HARDLANDING" );
	AI_SOFTLANDING.LinkTo(		scriptObject, "AI_SOFTLANDING" );
	AI_RUN.LinkTo(				scriptObject, "AI_RUN" );
	AI_PAIN.LinkTo(				scriptObject, "AI_PAIN" );
	AI_RELOAD.LinkTo(			scriptObject, "AI_RELOAD" );
	AI_TELEPORT.LinkTo(			scriptObject, "AI_TELEPORT" );
	AI_TURN_LEFT.LinkTo(		scriptObject, "AI_TURN_LEFT" );
	AI_TURN_RIGHT.LinkTo(		scriptObject, "AI_TURN_RIGHT" );
}

/*
==============
idPlayer::SetupWeaponEntity
==============
*/
void idPlayer::SetupWeaponEntity( void ) {
	int w;
	const char *weap;

		if ( weapon.GetEntity() ) {
			// get rid of old weapon
			weapon.GetEntity()->Clear();
			currentWeapon = -1;
		} else if ( !gameLocal.isClient ) {
			weapon = static_cast<idWeapon *>( gameLocal.SpawnEntityType( idWeapon::Type, NULL ) );
			weapon.GetEntity()->SetOwner( this );
			currentWeapon = -1;
		}


	for( w = 0; w < MAX_WEAPONS; w++ ) {
		weap = spawnArgs.GetString( va( "def_weapon%d", w ) );
		if ( weap && *weap ) {
			idWeapon::CacheWeapon( weap );
		}
	}
}

/*
==============
idPlayer::Init
==============
*/
static const char *ModuleOwnerKey( const idDict &item );
static void CacheOwnedMounts( const idPlayer &player ) {
	if ( gameLocal.isMultiplayer ) return;
	const idDict *items=gameLocal.FindEntityDefDict("reprisal_pda_modules",false);
	if ( !items ) return;
	// Follow the same ownership and dependency rules as the PDA. Do not
	// preload optional Doomstick assets without a local weapon definition.
	for ( const idKeyValue *entry=items->MatchPrefix("entry_");entry;entry=items->MatchPrefix("entry_",entry) ) {
		const idDict *part=gameLocal.FindEntityDefDict(entry->GetValue(),false);
		if ( !part || !player.HasWeaponModule(ModuleOwnerKey(*part)) || idItem::MissingModuleWeapon(*part) ) continue;
		const char *const paths[]={"model_fitted","model_fitted_world","model_claw"};
		for ( const char *key : paths ) {
			const char *model=part->GetString(key);
			if ( *model ) renderModelManager->CheckModel(model);
		}
		if ( part->FindKey("reprisal_lamp_owner") && *part->GetString("model") )
			renderModelManager->CheckModel(part->GetString("model"));
		if ( !idStr::Icmp(entry->GetValue(),"item_reprisal_bfg_epd") ) {
			const char *const beam[]={"swirlyball.prt","swirlyballbig.prt","swirlyball2.prt"};
			for ( const char *name : beam ) renderModelManager->CheckModel(name);
		}
	}
}

void idPlayer::Init( void ) {
	handling = handling_t();
	kickHoldStart = -1;
	lastHudStatsFrame = -1;
	lastStatsHud = NULL;
	bossHud = gameLocal.isMultiplayer ? NULL : uiManager->FindGui( "guis/reprisal_boss_health.gui", true, false, true );
	showBossHud = false;
	ConfigureCampaignWeaponSlots( spawnArgs );
	parryUntil = 0;
	ClearQuickGrenade();
	spawnArgs.Delete( QUICK_READY_TIME );
	ClearShieldImpacts();
	lastViewTick = -1;
	previousViewID = 0;
	const char			*value;

	noclip					= false;
	godmode					= false;

	oldButtons				= 0;
	oldFlags				= 0;

	currentWeapon			= -1;
	idealWeapon				= -1;
	previousWeapon			= -1;
	weaponSwitchTime		= 0;
	weaponEnabled			= true;
	weapon_soulcube			= SlotForWeapon( "weapon_soulcube" );
	weapon_pda				= SlotForWeapon( "weapon_pda" );
	weapon_fists			= SlotForWeapon( "weapon_fists" );
	showWeaponViewModel		= GetUserInfo()->GetBool( "ui_showGun", "1" );


	lastDmgTime				= 0;
	lastArmorPulse			= -10000;
	lastHeartAdjust			= 0;
	lastHeartBeat			= 0;
	heartInfo.Init( 0, 0, 0, 0 );

	bobCycle				= 0;
	bobFrac					= 0.0f;
	landChange				= 0;
	landTime				= 0;
	zoomFov.Init( 0, 0, 0, 0 );
	centerView.Init( 0, 0, 0, 0 );
	fxFov					= false;

	influenceFov			= 0;
	influenceActive			= 0;
	influenceRadius			= 0.0f;
	influenceEntity			= NULL;
	influenceMaterial		= NULL;
	influenceSkin			= NULL;

	currentLoggedAccel		= 0;

	focusTime				= 0;
	focusGUIent				= NULL;
	focusUI					= NULL;
	focusCharacter			= NULL;
	talkCursor				= 0;
	focusVehicle			= NULL;

	// remove any damage effects
	playerView.ClearEffects();

	// damage values
	fl.takedamage			= true;
	ClearPain();

	// restore persistent data
	RestorePersistantInfo();
	CacheOwnedMounts(*this);

	bobCycle		= 0;
	sprintStepTravel = 0.0f;
	stamina			= 0.0f;
	healthPool		= 0.0f;
	nextHealthPulse = 0;
	healthPulse		= false;

	SetupWeaponEntity();
	currentWeapon = -1;
	previousWeapon = -1;

	heartRate = BASE_HEARTRATE;
	AdjustHeartRate( BASE_HEARTRATE, 0.0f, 0.0f, true );

	idealLegsYaw = 0.0f;
	legsYaw = 0.0f;
	legsForward	= true;
	oldViewYaw = 0.0f;

	// set the pm_ cvars
	if ( !gameLocal.isMultiplayer || gameLocal.isServer ) {
		SetMovementCvars();
	}

	if ( gameLocal.isMultiplayer && gameLocal.world && gameLocal.world->spawnArgs.GetBool( "no_stamina" ) ) {
		pm_stamina.SetFloat( 0.0f );
	}

	// stamina always initialized to maximum
	stamina = StaminaCapacity();
	lastExertionTime = gameLocal.time - STAMINA_RECHARGE_DELAY_MS;

	// air always initialized to maximum too
	airTics = pm_airTics.GetFloat();
	airless = false;
	recyclingGasContact = -1;
	spawnArgs.Delete( recyclingAirUntil );

	gibDeath = false;
	gibsLaunched = false;
	gibsDir.Zero();

	// set the gravity
	physicsObj.SetGravity( gameLocal.GetGravity() );

	// start out standing
	SetEyeHeight( pm_normalviewheight.GetFloat() );

	stepUpTime = 0;
	stepUpDelta = 0.0f;
	viewBobAngles.Zero();
	viewBob.Zero();

	value = spawnArgs.GetString( "model" );
	if ( value && ( *value != 0 ) ) {
		SetModel( value );
	}

	if ( cursor ) {
		cursor->SetStateInt( "talkcursor", 0 );
		cursor->SetStateString( "combatcursor", "1" );
		cursor->SetStateString( "itemcursor", "0" );
		cursor->SetStateString( "guicursor", "0" );
	}

	if ( ( gameLocal.isMultiplayer || g_testDeath.GetBool() ) && skin ) {
		SetSkin( skin );
		renderEntity.shaderParms[6] = 0.0f;
	} else if ( spawnArgs.GetString( "spawn_skin", NULL, &value ) ) {
		skin = declManager->FindSkin( value );
		SetSkin( skin );
		renderEntity.shaderParms[6] = 0.0f;
	}

	value = spawnArgs.GetString( "bone_hips", "" );
	hipJoint = animator.GetJointHandle( value );
	if ( hipJoint == INVALID_JOINT ) {
		gameLocal.Error( "Joint '%s' not found for 'bone_hips' on '%s'", value, name.c_str() );
	}

	value = spawnArgs.GetString( "bone_chest", "" );
	chestJoint = animator.GetJointHandle( value );
	armorMountJoint = animator.GetJointHandle( "Chest" );
	if ( chestJoint == INVALID_JOINT ) {
		gameLocal.Error( "Joint '%s' not found for 'bone_chest' on '%s'", value, name.c_str() );
	}

	value = spawnArgs.GetString( "bone_head", "" );
	headJoint = animator.GetJointHandle( value );
	if ( headJoint == INVALID_JOINT ) {
		gameLocal.Error( "Joint '%s' not found for 'bone_head' on '%s'", value, name.c_str() );
	}

	// initialize the script variables
	AI_FORWARD		= false;
	AI_BACKWARD		= false;
	AI_STRAFE_LEFT	= false;
	AI_STRAFE_RIGHT	= false;
	AI_ATTACK_HELD	= false;
	AI_WEAPON_FIRED	= false;
	AI_JUMP			= false;
	AI_DEAD			= false;
	AI_CROUCH		= false;
	AI_ONGROUND		= true;
	AI_ONLADDER		= false;
	AI_HARDLANDING	= false;
	AI_SOFTLANDING	= false;
	AI_RUN			= false;
	AI_PAIN			= false;
	AI_RELOAD		= false;
	AI_TELEPORT		= false;
	AI_TURN_LEFT	= false;
	AI_TURN_RIGHT	= false;

	// reset the script object
	ConstructScriptObject();

	// execute the script so the script object's constructor takes effect immediately
	scriptThread->Execute();

	forceScoreBoard		= false;
	forcedReady			= false;

	privateCameraView	= NULL;

	lastSpectateChange	= 0;
	lastTeleFX			= -9999;

	hiddenWeapon		= false;
	tipUp				= false;
	objectiveUp			= false;
	teleportEntity		= NULL;
	teleportKiller		= -1;
	leader				= false;

	SetPrivateCameraView( NULL );

	lastSnapshotSequence	= 0;

	MPAim				= -1;
	lastMPAim			= -1;
	lastMPAimTime		= 0;
	MPAimFadeTime		= 0;
	MPAimHighlight		= false;

	//coop start
	DisableClientsideMovement(PLAYER_CLIENT_SEND_MOVEMENT * 2);
	nextTimeReadHealth = 0; //added for g_clientsideDamage 1
	nextTimeSendDamage = 0;
	clientSpawnedByServer = false;
	serverReadPlayerPhysics = false;
	//coop ends

	if ( hud ) {
		hud->HandleNamedEvent( "aim_clear" );
	}

	cvarSystem->SetCVarBool( "ui_chat", false );
}

/*
==============
idPlayer::Spawn

Prepare any resources used by the player.
==============
*/
void idPlayer::Spawn( void ) {
	InitMeleeMedia();
	idStr		temp;
	idBounds	bounds;

	if ( entityNumber >= MAX_CLIENTS ) {
		gameLocal.Error( "entityNum > MAX_CLIENTS for player.  Player may only be spawned with a client." );
	}

	// allow thinking during cinematics
	cinematic = true;

	if (gameLocal.isServer && gameLocal.mpGame.IsGametypeCoopBased()) {
		originalSpawnArgs.Copy(spawnArgs); //I think there's no need for this
	}

	if ( gameLocal.isMultiplayer ) {
		// always start in spectating state waiting to be spawned in
		// do this before SetClipModel to get the right bounding box
		spectating = true;
		DisableClientsideMovement(PLAYER_CLIENT_SEND_MOVEMENT * 5);
	}

	// set our collision model
	physicsObj.SetSelf( this );
	SetClipModel();
	physicsObj.SetMass( spawnArgs.GetFloat( "mass", "100" ) );
	physicsObj.SetContents( CONTENTS_BODY );
	physicsObj.SetClipMask( MASK_PLAYERSOLID );
	SetPhysics( &physicsObj );
	InitAASLocation();

	skin = renderEntity.customSkin;

	// only the local player needs guis
	if ( !gameLocal.isMultiplayer || entityNumber == gameLocal.localClientNum ) {

		// load HUD
		if ( gameLocal.isMultiplayer && gameLocal.mpGame.IsGametypeCoopBased() ) {
			if (spawnArgs.GetString("coophud", "", temp) || spawnArgs.GetString("hud", "", temp)) {
				hud = uiManager->FindGui(temp, true, false, true);
			} else {
				hud = uiManager->FindGui("guis/mphud.gui", true, false, true);
			}
		} else if (gameLocal.isMultiplayer) {
			hud = uiManager->FindGui( "guis/mphud.gui", true, false, true );
		} else if ( spawnArgs.GetString( "hud", "", temp ) ) {
			const bool upgrade = ShouldUpgradeWeaponHud( temp );
			hud = uiManager->FindGui( upgrade ? CampaignHud() : temp.c_str(), true, false, true );
			if ( !hud && upgrade ) {
				hud = uiManager->FindGui( temp, true, false, true );
			}
		}
		if ( hud ) {
			hud->Activate( true, gameLocal.time );
		}

		// load cursor
		if ( spawnArgs.GetString( "cursor", "", temp ) ) {
			cursor = uiManager->FindGui( temp, true, gameLocal.isMultiplayer, gameLocal.isMultiplayer );
		}
		if ( cursor ) {
			// DG: make it scale to 4:3 so crosshair looks properly round
			//     yes, like so many scaling-related things this is a bit hacky
			//     and note that this is special cased in StateChanged and you
			//     can *not* generally set windowDef properties like this.
			cursor->SetStateBool("scaleto43", true);
			cursor->StateChanged(gameLocal.time); // DG end

			cursor->Activate( true, gameLocal.time );
		}

		objectiveSystem = uiManager->FindGui( "guis/pda.gui", true, false, true );
		objectiveSystemOpen = false;
	}

	SetLastHitTime( 0 );

	// load the armor sound feedback
	declManager->FindSound( "player_sounds_hitArmor" );

	// set up conditions for animation
	LinkScriptVariables();

	animator.RemoveOriginOffset( true );

	// initialize user info related settings
	// on server, we wait for the userinfo broadcast, as this controls when the player is initially spawned in game
	if ( gameLocal.isClient || entityNumber == gameLocal.localClientNum ) {
		UserInfoChanged( false );
	}

	// create combat collision hull for exact collision detection
	SetCombatModel();

	// init the damage effects
	playerView.SetPlayerEntity( this );

	// supress model in non-player views, but allow it in mirrors and remote views
	renderEntity.suppressSurfaceInViewID = entityNumber+1;

	// don't project shadow on self or weapon
	renderEntity.noSelfShadow = true;

	idAFAttachment *headEnt = head.GetEntity();
	if ( headEnt ) {
		headEnt->GetRenderEntity()->suppressSurfaceInViewID = entityNumber+1;
		headEnt->GetRenderEntity()->noSelfShadow = true;
	}

	if ( gameLocal.isMultiplayer ) {
		Init();
		Hide();	// properly hidden if starting as a spectator

		if (gameLocal.mpGame.IsGametypeCoopBased()){
			weapon.forceCoopEntity = true; //evil stuff
		}

		if ( !gameLocal.isClient ) {
			// set yourself ready to spawn. idMultiplayerGame will decide when/if appropriate and call SpawnFromSpawnSpot
			SetupWeaponEntity();
			if (!gameLocal.firstClientToSpawn && !spectating) {
				forceSPSpawnPoint = true;
				gameLocal.firstClientToSpawn = true;
			}
			SpawnFromSpawnSpot();
			forceRespawn = true;
			assert( spectating );
		}
	} else {
		SetupWeaponEntity();
		SpawnFromSpawnSpot();
	}

	// trigger playtesting item gives, if we didn't get here from a previous level
	// the devmap key will be set on the first devmap, but cleared on any level
	// transitions
	if ((!gameLocal.isMultiplayer && gameLocal.serverInfo.FindKey( "devmap" )) || (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isServer)) { //FIXME: Would be cool to have this working in coop
		
		// fire a trigger with the name "devmap"
		idEntity *ent = gameLocal.FindEntity( "devmap" );
		if ( ent ) {
			ent->ActivateTargets( this );
		}
	}
	if ( hud ) {
		// We can spawn with a full soul cube, so we need to make sure the hud knows this
		if ( weapon_soulcube > 0 && ( inventory.weapons & ( 1 << weapon_soulcube ) ) ) {
			int max_souls = inventory.MaxAmmoForAmmoClass( this, "ammo_souls" );
			if ( inventory.ammo[ idWeapon::GetAmmoNumForName( "ammo_souls" ) ] >= max_souls ) {
				hud->HandleNamedEvent( "soulCubeReady" );
			}
		}
		hud->HandleNamedEvent( "itemPickup" );
	}

	if ( GetPDA() ) {
		// Add any emails from the inventory
		for ( int i = 0; i < inventory.emails.Num(); i++ ) {
			GetPDA()->AddEmail( inventory.emails[i] );
		}
		GetPDA()->SetSecurity( common->GetLanguageDict()->GetString( "#str_00066" ) );
	}

	if ( gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) {
		hiddenWeapon = true;
		if ( weapon.GetEntity() ) {
			weapon.GetEntity()->LowerWeapon();
		}
		idealWeapon = 0;
	} else {
		hiddenWeapon = false;
	}

	if ( hud ) {
		UpdateHudWeapon();
		hud->StateChanged( gameLocal.time );
	}

	tipUp = false;
	objectiveUp = false;

	if ( inventory.levelTriggers.Num() ) {
		PostEventMS( &EV_Player_LevelTrigger, 0 );
	}

	inventory.pdaOpened = false;
	inventory.selPDA = 0;

	if ( !gameLocal.isMultiplayer && g_skill.GetInteger() < 2 && health < 25 ) {
		health = 25;
	}
}

/*
==============
idPlayer::~idPlayer()

Release any resources used by the player.
==============
*/
idPlayer::~idPlayer() {
	FreeHeldModelHandle( soulCubeWorldHandle );
	FreeHeldModelHandle( soulCubeViewHandle );
	FreeHeldModelHandle( quickHandHandle );
	if ( quickGunJoints ) Mem_Free16( quickGunJoints );
	FreeFinishEffects();
	if ( finishHands ) Mem_Free16( finishHands );
	ClearShieldImpacts();
	ClearArmorFlashlight();
	PresentShieldCoilLight( NULL );
	FreeHeldModelHandle( shieldCoilWorldHandle );
	FreeHeldModelHandle( shieldCoilViewHandle );
	FreeHeldModelHandle( shieldWorldHandle );
	FreeHeldModelHandle( shieldArmHandle );
	FreeHeldModelHandle( shieldViewHandle );
	FreeHeldModelHandle( shieldBloodHandle );
	FreeKickModel();
	delete dualWeapon.GetEntity();
	dualWeapon = NULL;
	delete weapon.GetEntity();
	weapon = NULL;
}

/*
===========
idPlayer::Save
===========
*/
void idPlayer::Save( idSaveGame *savefile ) const {
	int i;

	savefile->WriteUsercmd( usercmd );
	playerView.Save( savefile );

	savefile->WriteBool( noclip );
	savefile->WriteBool( godmode );

	// don't save spawnAnglesSet, since we'll have to reset them after loading the savegame
	savefile->WriteAngles( spawnAngles );
	savefile->WriteAngles( viewAngles );
	savefile->WriteAngles( cmdAngles );

	savefile->WriteInt( buttonMask );
	savefile->WriteInt( oldButtons );
	savefile->WriteInt( oldFlags );

	savefile->WriteInt( lastHitTime );
	savefile->WriteInt( lastSndHitTime );
	savefile->WriteInt( lastSavingThrowTime );

	// idBoolFields don't need to be saved, just re-linked in Restore

	inventory.Save( savefile );
	weapon.Save( savefile );

	savefile->WriteUserInterface( hud, false );
	savefile->WriteUserInterface( objectiveSystem, false );
	savefile->WriteBool( objectiveSystemOpen );

	savefile->WriteInt( weapon_soulcube );
	savefile->WriteInt( weapon_pda );
	savefile->WriteInt( weapon_fists );

	savefile->WriteInt( heartRate );

	savefile->WriteFloat( heartInfo.GetStartTime() );
	savefile->WriteFloat( heartInfo.GetDuration() );
	savefile->WriteFloat( heartInfo.GetStartValue() );
	savefile->WriteFloat( heartInfo.GetEndValue() );

	savefile->WriteInt( lastHeartAdjust );
	savefile->WriteInt( lastHeartBeat );
	savefile->WriteInt( lastDmgTime );
	savefile->WriteInt( deathClearContentsTime );
	savefile->WriteBool( doingDeathSkin );
	savefile->WriteInt( lastArmorPulse );
	savefile->WriteFloat( stamina );
	savefile->WriteFloat( healthPool );
	savefile->WriteInt( nextHealthPulse );
	savefile->WriteBool( healthPulse );
	// Older saves have a drain timer and HUD pulse at this position.
	savefile->WriteInt( 0 );
	savefile->WriteBool( false );

	savefile->WriteBool( hiddenWeapon );
	soulCubeProjectile.Save( savefile );

	savefile->WriteInt( spectator );
	savefile->WriteVec3( colorBar );
	savefile->WriteInt( colorBarIndex );
	savefile->WriteBool( scoreBoardOpen );
	savefile->WriteBool( forceScoreBoard );
	savefile->WriteBool( forceRespawn );
	savefile->WriteBool( spectating );
	savefile->WriteInt( lastSpectateTeleport );
	savefile->WriteBool( lastHitToggle );
	savefile->WriteBool( forcedReady );
	savefile->WriteBool( wantSpectate );
	savefile->WriteBool( weaponGone );
	savefile->WriteBool( useInitialSpawns );
	savefile->WriteInt( latchedTeam );
	savefile->WriteInt( tourneyRank );
	savefile->WriteInt( tourneyLine );

	teleportEntity.Save( savefile );
	savefile->WriteInt( teleportKiller );

	savefile->WriteInt( minRespawnTime );
	savefile->WriteInt( maxRespawnTime );

	savefile->WriteVec3( firstPersonViewOrigin );
	savefile->WriteMat3( firstPersonViewAxis );

	// don't bother saving dragEntity since it's a dev tool

	savefile->WriteJoint( hipJoint );
	savefile->WriteJoint( chestJoint );
	savefile->WriteJoint( headJoint );

	savefile->WriteStaticObject( physicsObj );

	savefile->WriteInt( aasLocation.Num() );
	for( i = 0; i < aasLocation.Num(); i++ ) {
		savefile->WriteInt( aasLocation[ i ].areaNum );
		savefile->WriteVec3( aasLocation[ i ].pos );
	}

	savefile->WriteInt( bobFoot );
	savefile->WriteFloat( bobFrac );
	savefile->WriteFloat( bobfracsin );
	savefile->WriteInt( bobCycle );
	savefile->WriteFloat( xyspeed );
	savefile->WriteInt( stepUpTime );
	savefile->WriteFloat( stepUpDelta );
	savefile->WriteFloat( idealLegsYaw );
	savefile->WriteFloat( legsYaw );
	savefile->WriteBool( legsForward );
	savefile->WriteFloat( oldViewYaw );
	savefile->WriteAngles( viewBobAngles );
	savefile->WriteVec3( viewBob );
	savefile->WriteInt( landChange );
	savefile->WriteInt( landTime );

	savefile->WriteInt( currentWeapon );
	savefile->WriteInt( idealWeapon );
	savefile->WriteInt( previousWeapon );
	savefile->WriteInt( weaponSwitchTime );
	savefile->WriteBool( weaponEnabled );
	savefile->WriteBool( CanShowWeaponViewmodel() );

	savefile->WriteSkin( skin );
	savefile->WriteSkin( powerUpSkin );
	savefile->WriteString( baseSkinName );

	savefile->WriteInt( numProjectilesFired );
	savefile->WriteInt( numProjectileHits );

	savefile->WriteBool( airless );
	savefile->WriteInt( airTics );
	savefile->WriteInt( lastAirDamage );

	savefile->WriteBool( gibDeath );
	savefile->WriteBool( gibsLaunched );
	savefile->WriteVec3( gibsDir );

	savefile->WriteFloat( zoomFov.GetStartTime() );
	savefile->WriteFloat( zoomFov.GetDuration() );
	savefile->WriteFloat( zoomFov.GetStartValue() );
	savefile->WriteFloat( zoomFov.GetEndValue() );

	savefile->WriteFloat( centerView.GetStartTime() );
	savefile->WriteFloat( centerView.GetDuration() );
	savefile->WriteFloat( centerView.GetStartValue() );
	savefile->WriteFloat( centerView.GetEndValue() );

	savefile->WriteBool( fxFov );

	savefile->WriteFloat( influenceFov );
	savefile->WriteInt( influenceActive );
	savefile->WriteFloat( influenceRadius );
	savefile->WriteObject( influenceEntity );
	savefile->WriteMaterial( influenceMaterial );
	savefile->WriteSkin( influenceSkin );

	savefile->WriteObject( privateCameraView );

	for( i = 0; i < NUM_LOGGED_VIEW_ANGLES; i++ ) {
		savefile->WriteAngles( loggedViewAngles[ i ] );
	}
	for( i = 0; i < NUM_LOGGED_ACCELS; i++ ) {
		savefile->WriteInt( loggedAccel[ i ].time );
		savefile->WriteVec3( loggedAccel[ i ].dir );
	}
	savefile->WriteInt( currentLoggedAccel );

	savefile->WriteObject( focusGUIent );
	// can't save focusUI
	savefile->WriteObject( focusCharacter );
	savefile->WriteInt( talkCursor );
	savefile->WriteInt( focusTime );
	savefile->WriteObject( focusVehicle );
	savefile->WriteUserInterface( cursor, false );

	savefile->WriteInt( oldMouseX );
	savefile->WriteInt( oldMouseY );

	savefile->WriteString( pdaAudio );
	savefile->WriteString( pdaVideo );
	savefile->WriteString( pdaVideoWave );

	savefile->WriteBool( tipUp );
	savefile->WriteBool( objectiveUp );

	savefile->WriteInt( lastDamageDef );
	savefile->WriteVec3( lastDamageDir );
	savefile->WriteInt( lastDamageLocation );
	savefile->WriteInt( smoothedFrame );
	savefile->WriteBool( smoothedOriginUpdated );
	savefile->WriteVec3( smoothedOrigin );
	savefile->WriteAngles( smoothedAngles );

	savefile->WriteBool( ready );
	savefile->WriteBool( respawning );
	savefile->WriteBool( leader );
	savefile->WriteInt( lastSpectateChange );
	savefile->WriteInt( lastTeleFX );

	savefile->WriteFloat( pm_stamina.GetFloat() );
	savefile->WriteInt( parryUntil );
	// Keep the three retired counter fields in their original save slots.
	savefile->WriteInt( 0 );
	savefile->WriteInt( 0 );
	savefile->WriteInt( 0 );
	savefile->WriteInt( lastExertionTime );
	savefile->WriteFloat( shieldHolster );
	savefile->WriteFloat( shieldTravelSpeed );
	savefile->WriteFloat( shieldRaise );
	savefile->WriteInt( shieldReloadSlot );

	if ( hud ) {
		hud->SetStateString( "message", common->GetLanguageDict()->GetString( "#str_02916" ) );
		hud->HandleNamedEvent( "Message" );
	}
}

static int GaussCapacity( const idDict *module ) {
	return module ? Max( 0, module->GetInt( "max_charges", "1" ) ) : 1;
}

static void MigrateWeaponModules( idDict &args ) {
	args.Delete( "remake_shotgun_magazine_owned" );
	args.Delete( "remake_shotgun_choke_owned" );
	args.Delete( "remake_plasma_cooler_owned" );
	const int stored = args.GetInt( "reprisal_gauss_shots" );
	if ( stored > 0 ) {
		const int capacity = GaussCapacity( gameLocal.FindEntityDefDict( "item_reprisal_plasma_gauss", false ) );
		if ( stored >= capacity ) {
			// A full capacitor in an older save could also have progress toward its next shot.
			args.SetInt( "reprisal_gauss_shots", capacity );
			args.SetInt( "reprisal_gauss_progress", 0 );
		}
	}
}

/*
===========
idPlayer::Restore
===========
*/
void idPlayer::Restore( idRestoreGame *savefile ) {
	fixtureKind=0;
	dualWeapon = NULL;
	dualOwned = spawnArgs.GetInt( "reprisal_dual_owned" );
	dualSlot = spawnArgs.GetInt( "reprisal_dual_slot", "-1" );
	RestoreDualDraw();
	kickHoldStart = -1;
	lastHudStatsFrame = -1;
	lastStatsHud = NULL;
	bossHud = gameLocal.isMultiplayer ? NULL : uiManager->FindGui( "guis/reprisal_boss_health.gui", true, false, true );
	showBossHud = false;
	MigrateWeaponModules( spawnArgs );
	const bool savedWithDoomstick = !idStr::Icmp( spawnArgs.GetString( "def_weapon13" ), "weapon_shotgun_double" );
	ConfigureCampaignWeaponSlots( spawnArgs );
	const bool hasDoomstick = !idStr::Icmp( spawnArgs.GetString( "def_weapon13" ), "weapon_shotgun_double" );
	InitMeleeMedia();
	quickStart = spawnArgs.GetInt( "quick_throw_start", "-1" );
	const int oldStart = spawnArgs.GetInt( "quick_grenade_start", "-1" );
	if ( oldStart >= 0 ) {
		// A save made during the former hold resumes at the swing. An existing projectile stays in flight.
		const int oldRelease = spawnArgs.GetInt( "quick_grenade_release", "-1" );
		quickStart = Max( oldStart, ( oldRelease >= 0 ? oldRelease : gameLocal.time ) - QUICK_RAISE_MS );
		spawnArgs.SetInt( "quick_throw_start", quickStart );
		spawnArgs.Delete( "quick_grenade_start" );
		spawnArgs.Delete( "quick_grenade_release" );
	}
	quickThrown = spawnArgs.GetBool( "quick_grenade_thrown" );
	ownsSecurityShield = spawnArgs.GetBool( "has_zsec_shield" );
	shieldStowed = spawnArgs.GetBool( "shield_stowed" );
	shieldLastImpact = spawnArgs.GetInt( "shield_last_impact", "-2000" );
	meleeStartTime = spawnArgs.GetInt( "melee_start_time", "-1000" );
	if ( spawnArgs.GetInt( "melee_weapon_slot", "-1" ) >= 0 ) {
		// A pending hit from a retired weapon swing must not become a boot hit.
		CancelEvents( &EV_Player_MeleeImpact );
		CancelEvents( &EV_Player_ImpKickCheck );
		meleeStartTime = meleeEndTime = -1000;
		spawnArgs.Delete( "melee_start_time" );
	}
	spawnArgs.Delete( "melee_weapon_slot" );
	spawnArgs.Delete( "reprisal_shield_counter_start" );
	shieldNeedsRelease = spawnArgs.GetBool( "shield_depleted" );
	if ( meleeStartTime >= 0 ) {
		// Older sprint clips ended sooner. A completed kick must stay finished on load.
		const char *legacyLength = spawnArgs.GetBool( "reprisal_sprint_kick" ) ?
				( spawnArgs.GetBool( "remake_kick_contact" ) ? "960" : "780" ) : "0";
		spawnArgs.Delete("reprisal_grip_print"); // Rebuild the transient hand overlay after restore.
		const int savedLength = spawnArgs.GetInt( "melee_anim_length", legacyLength );
		if ( savedLength > 0 && gameLocal.time - meleeStartTime >= savedLength ) {
			meleeStartTime = meleeEndTime = -1000;
			spawnArgs.Delete( "melee_start_time" );
			spawnArgs.Delete( "melee_anim_length" );
		} else {
			PlayMeleeAnimation();
		}
	}
	lastViewTick = -1;
	previousViewID = 0;
	int	  i;
	int	  num;
	float set;

	savefile->ReadUsercmd( usercmd );
	playerView.Restore( savefile );

	savefile->ReadBool( noclip );
	savefile->ReadBool( godmode );

	savefile->ReadAngles( spawnAngles );
	savefile->ReadAngles( viewAngles );
	savefile->ReadAngles( cmdAngles );

	memset( usercmd.angles, 0, sizeof( usercmd.angles ) );
	SetViewAngles( viewAngles );
	spawnAnglesSet = true;

	savefile->ReadInt( buttonMask );
	savefile->ReadInt( oldButtons );
	savefile->ReadInt( oldFlags );

	usercmd.flags = 0;
	oldFlags = 0;

	savefile->ReadInt( lastHitTime );
	savefile->ReadInt( lastSndHitTime );
	savefile->ReadInt( lastSavingThrowTime );

	// Re-link idBoolFields to the scriptObject, values will be restored in scriptObject's restore
	LinkScriptVariables();

	inventory.Restore( savefile );
	CacheOwnedMounts(*this);
	UpdateArmourGloves();
	if ( !gameLocal.isMultiplayer ) {
		const idDict *current = gameLocal.FindEntityDefDict( GetEntityDefName(), false );
		// Older campaign saves keep the original 600-round caps in the player spawn args.
		const char *const ammoCaps[] = { "max_ammo_belt", "max_ammo_clip" };
		for ( const char *cap : ammoCaps ) {
			if ( current && spawnArgs.GetInt( cap ) == 600 && current->FindKey( cap ) ) {
				spawnArgs.SetInt( cap, current->GetInt( cap ) );
			}
		}
	}
	weapon.Restore( savefile );

	for ( i = 0; i < inventory.emails.Num(); i++ ) {
		GetPDA()->AddEmail( inventory.emails[i] );
	}

	savefile->ReadUserInterface( hud, !gameLocal.isMultiplayer && savedWithDoomstick != hasDoomstick ? OTHER_CAMPAIGN_HUDS : NULL );
	if ( hud && !idStr::Icmp( hud->GetStateString( "module_icon" ), "gui/hud/remake_shotgun_magazine" ) ) {
		hud->SetStateString( "module_icon", "" );
		hud->SetStateString( "module_name", "" );
		hud->HandleNamedEvent( "newWeaponModule" );
	}
	savefile->ReadUserInterface( objectiveSystem );
	savefile->ReadBool( objectiveSystemOpen );
	SyncDoomstickCard( objectiveSystem, spawnArgs, inventory.weapons );
	if ( objectiveSystemOpen ) {
		if ( !objectiveSystem->State().FindKey( "pda_module_open" ) )
			objectiveSystem->SetStateBool( "pda_module_open", false );
		UpdatePDAModules();
	}

	savefile->ReadInt( weapon_soulcube );
	savefile->ReadInt( weapon_pda );
	savefile->ReadInt( weapon_fists );

	savefile->ReadInt( heartRate );

	savefile->ReadFloat( set );
	heartInfo.SetStartTime( set );
	savefile->ReadFloat( set );
	heartInfo.SetDuration( set );
	savefile->ReadFloat( set );
	heartInfo.SetStartValue( set );
	savefile->ReadFloat( set );
	heartInfo.SetEndValue( set );

	savefile->ReadInt( lastHeartAdjust );
	savefile->ReadInt( lastHeartBeat );
	savefile->ReadInt( lastDmgTime );
	savefile->ReadInt( deathClearContentsTime );
	savefile->ReadBool( doingDeathSkin );
	savefile->ReadInt( lastArmorPulse );
	savefile->ReadFloat( stamina );
	ApplyCampaignVitals( true );
	if ( spawnArgs.FindKey( "reprisal_shield_bash_start" ) ) {
		CancelEvents( &EV_Player_ShieldBashImpact );
		// The old bash spent 36 points up front and struck 190 ms later.
		const int age = gameLocal.time - spawnArgs.GetInt( "reprisal_shield_bash_start" );
		if ( age >= 0 && age < 190 && !spawnArgs.GetBool( "reprisal_shield_bash_hit" ) ) {
			stamina = Min( StaminaCapacity(), stamina + 36.0f );
		}
	}
	spawnArgs.Delete( "reprisal_shield_bash_start" );
	spawnArgs.Delete( "reprisal_shield_bash_ready" );
	spawnArgs.Delete( "reprisal_shield_bash_slot" );
	spawnArgs.Delete( "reprisal_shield_bash_hit" );
	savefile->ReadFloat( healthPool );
	savefile->ReadInt( nextHealthPulse );
	savefile->ReadBool( healthPulse );
	int oldDrainTime;
	bool oldDrainPulse;
	savefile->ReadInt( oldDrainTime );
	savefile->ReadBool( oldDrainPulse );

	savefile->ReadBool( hiddenWeapon );
	soulCubeProjectile.Restore( savefile );

	savefile->ReadInt( spectator );
	savefile->ReadVec3( colorBar );
	savefile->ReadInt( colorBarIndex );
	savefile->ReadBool( scoreBoardOpen );
	savefile->ReadBool( forceScoreBoard );
	savefile->ReadBool( forceRespawn );
	savefile->ReadBool( spectating );
	savefile->ReadInt( lastSpectateTeleport );
	savefile->ReadBool( lastHitToggle );
	savefile->ReadBool( forcedReady );
	savefile->ReadBool( wantSpectate );
	savefile->ReadBool( weaponGone );
	savefile->ReadBool( useInitialSpawns );
	savefile->ReadInt( latchedTeam );
	savefile->ReadInt( tourneyRank );
	savefile->ReadInt( tourneyLine );

	teleportEntity.Restore( savefile );
	savefile->ReadInt( teleportKiller );

	savefile->ReadInt( minRespawnTime );
	savefile->ReadInt( maxRespawnTime );

	savefile->ReadVec3( firstPersonViewOrigin );
	savefile->ReadMat3( firstPersonViewAxis );

	// don't bother saving dragEntity since it's a dev tool
	dragEntity.Clear();

	savefile->ReadJoint( hipJoint );
	savefile->ReadJoint( chestJoint );
	armorMountJoint = animator.GetJointHandle( "Chest" );
	savefile->ReadJoint( headJoint );

	savefile->ReadStaticObject( physicsObj );
	RestorePhysics( &physicsObj );

	savefile->ReadInt( num );
	aasLocation.SetGranularity( 1 );
	aasLocation.SetNum( num );
	for( i = 0; i < num; i++ ) {
		savefile->ReadInt( aasLocation[ i ].areaNum );
		savefile->ReadVec3( aasLocation[ i ].pos );
	}

	savefile->ReadInt( bobFoot );
	savefile->ReadFloat( bobFrac );
	savefile->ReadFloat( bobfracsin );
	savefile->ReadInt( bobCycle );
	sprintStepTravel = 0.0f;
	savefile->ReadFloat( xyspeed );
	savefile->ReadInt( stepUpTime );
	savefile->ReadFloat( stepUpDelta );
	savefile->ReadFloat( idealLegsYaw );
	savefile->ReadFloat( legsYaw );
	savefile->ReadBool( legsForward );
	savefile->ReadFloat( oldViewYaw );
	savefile->ReadAngles( viewBobAngles );
	savefile->ReadVec3( viewBob );
	savefile->ReadInt( landChange );
	savefile->ReadInt( landTime );

	savefile->ReadInt( currentWeapon );
	savefile->ReadInt( idealWeapon );
	savefile->ReadInt( previousWeapon );
	if ( !gameLocal.isMultiplayer && !*spawnArgs.GetString( "def_weapon13" ) ) {
		if ( previousWeapon == DOUBLE_SHOTGUN_SLOT ) previousWeapon = -1;
		if ( idealWeapon == DOUBLE_SHOTGUN_SLOT ) {
			const int pump = SlotForWeapon( "weapon_shotgun" );
			if ( pump >= 0 && ( inventory.weapons & ( 1 << pump ) ) ) idealWeapon = pump;
			else if ( previousWeapon >= 0 && ( inventory.weapons & ( 1 << previousWeapon ) ) ) idealWeapon = previousWeapon;
			else idealWeapon = weapon_fists;
		}
	}
	RestoreArmorFlashlight( savefile->GetInternalSavegameVersion() < 8 );
	savefile->ReadInt( weaponSwitchTime );
	savefile->ReadBool( weaponEnabled );
	savefile->ReadBool( showWeaponViewModel );
	if ( !gameLocal.isMultiplayer ) showWeaponViewModel = ui_showGun.GetBool();

	savefile->ReadSkin( skin );
	savefile->ReadSkin( powerUpSkin );
	savefile->ReadString( baseSkinName );

	savefile->ReadInt( numProjectilesFired );
	savefile->ReadInt( numProjectileHits );

	savefile->ReadBool( airless );
	savefile->ReadInt( airTics );
	savefile->ReadInt( lastAirDamage );

	savefile->ReadBool( gibDeath );
	savefile->ReadBool( gibsLaunched );
	savefile->ReadVec3( gibsDir );

	savefile->ReadFloat( set );
	zoomFov.SetStartTime( set );
	savefile->ReadFloat( set );
	zoomFov.SetDuration( set );
	savefile->ReadFloat( set );
	zoomFov.SetStartValue( set );
	savefile->ReadFloat( set );
	zoomFov.SetEndValue( set );

	savefile->ReadFloat( set );
	centerView.SetStartTime( set );
	savefile->ReadFloat( set );
	centerView.SetDuration( set );
	savefile->ReadFloat( set );
	centerView.SetStartValue( set );
	savefile->ReadFloat( set );
	centerView.SetEndValue( set );

	savefile->ReadBool( fxFov );

	savefile->ReadFloat( influenceFov );
	savefile->ReadInt( influenceActive );
	savefile->ReadFloat( influenceRadius );
	savefile->ReadObject( reinterpret_cast<idClass *&>( influenceEntity ) );
	savefile->ReadMaterial( influenceMaterial );
	savefile->ReadSkin( influenceSkin );

	savefile->ReadObject( reinterpret_cast<idClass *&>( privateCameraView ) );

	for( i = 0; i < NUM_LOGGED_VIEW_ANGLES; i++ ) {
		savefile->ReadAngles( loggedViewAngles[ i ] );
	}
	for( i = 0; i < NUM_LOGGED_ACCELS; i++ ) {
		savefile->ReadInt( loggedAccel[ i ].time );
		savefile->ReadVec3( loggedAccel[ i ].dir );
	}
	savefile->ReadInt( currentLoggedAccel );

	savefile->ReadObject( reinterpret_cast<idClass *&>( focusGUIent ) );
	// can't save focusUI
	focusUI = NULL;
	savefile->ReadObject( reinterpret_cast<idClass *&>( focusCharacter ) );
	savefile->ReadInt( talkCursor );
	savefile->ReadInt( focusTime );
	savefile->ReadObject( reinterpret_cast<idClass *&>( focusVehicle ) );
	savefile->ReadUserInterface( cursor );

	// DG: make it scale to 4:3 so crosshair looks properly round
	//     yes, like so many scaling-related things this is a bit hacky
	//     and note that this is special cased in StateChanged and you
	//     can *not* generally set windowDef properties like this.
	if ( cursor ) {
		cursor->SetStateBool( "scaleto43", true );
		cursor->StateChanged( gameLocal.time );
	}

	savefile->ReadInt( oldMouseX );
	savefile->ReadInt( oldMouseY );

	savefile->ReadString( pdaAudio );
	savefile->ReadString( pdaVideo );
	savefile->ReadString( pdaVideoWave );

	savefile->ReadBool( tipUp );
	savefile->ReadBool( objectiveUp );

	savefile->ReadInt( lastDamageDef );
	savefile->ReadVec3( lastDamageDir );
	savefile->ReadInt( lastDamageLocation );
	savefile->ReadInt( smoothedFrame );
	savefile->ReadBool( smoothedOriginUpdated );
	savefile->ReadVec3( smoothedOrigin );
	savefile->ReadAngles( smoothedAngles );

	savefile->ReadBool( ready );
	savefile->ReadBool( respawning );
	savefile->ReadBool( leader );
	savefile->ReadInt( lastSpectateChange );
	savefile->ReadInt( lastTeleFX );

	savefile->ReadFloat( set );
	// Legacy Hell saves stored zero for sprint, even when the shield still
	// held a reserve sized from the original player definition.
	float oldBase = set;
	if ( oldBase <= 0.0f && ownsSecurityShield ) {
		oldBase = spawnArgs.GetFloat( "pm_stamina", "24" );
		if ( oldBase <= 0.0f ) oldBase = 24.0f;
	}
	SetMovementCvars();
	if ( gameLocal.isMultiplayer ) {
		pm_stamina.SetFloat( set );
	} else if ( savefile->GetInternalSavegameVersion() < 6 ) {
		const float capacity = StaminaCapacity();
		stamina = oldBase > 0.0f ? idMath::ClampFloat( 0.0f, capacity, stamina * BaseStaminaCapacity() / oldBase ) : capacity;
	}
	if ( savefile->GetInternalSavegameVersion() >= 3 ) {
		savefile->ReadInt( parryUntil );
		int discarded;
		savefile->ReadInt( discarded ); // counter window and two saved entity IDs
		savefile->ReadInt( discarded );
		savefile->ReadInt( discarded );
	}
	if ( savefile->GetInternalSavegameVersion() >= 6 ) {
		savefile->ReadInt( lastExertionTime );
	} else {
		lastExertionTime = gameLocal.time - STAMINA_RECHARGE_DELAY_MS;
	}
	if ( savefile->GetInternalSavegameVersion() >= 11 ) {
		savefile->ReadFloat( shieldHolster );
		savefile->ReadFloat( shieldTravelSpeed );
		savefile->ReadFloat( shieldRaise );
		savefile->ReadInt( shieldReloadSlot );
	} else if ( savefile->GetInternalSavegameVersion() >= 8 ) {
		float reloadTuck;
		savefile->ReadFloat( shieldHolster );
		savefile->ReadFloat( reloadTuck );
		savefile->ReadFloat( shieldRaise );
		shieldHolster = Max( shieldHolster, reloadTuck );
	} else if ( HasSecurityShieldEquipped() ) {
		shieldHolster = 0.0f;
	}

	// create combat collision hull for exact collision detection
	SetCombatModel();

	// The save stream contains the old GUI's window tree. Replace it only after reading it.
	if ( hud && ShouldUpgradeWeaponHud( hud->Name() ) ) {
		UpgradeWeaponHud( hud );
		UpdateHudWeapon();
	}

	// DG: workaround for lingering messages that are shown forever after loading a savegame
	//     (one way to get them is saving again, while the message from first save is still
	//      shown, and then load)
	if ( hud ) {
		hud->SetStateString( "message", "" );
		if ( !idStr::Icmp( hud->GetStateString( "module_icon" ), "gui/hud/reprisal_plasma_gauss" ) ) {
			const char *saved = hud->GetStateString( "module_name" );
			const char *label = RestoredPickupLabel( saved );
			if ( idStr::Cmp( saved, label ) ) hud->SetStateString( "module_name", label );
		}
		for ( int i = 1; i <= 5; ++i ) {
			const char *key = va( "itemtext%i", i );
			const char *saved = hud->GetStateString( key );
			const char *label = RestoredPickupLabel( saved );
			if ( idStr::Cmp( saved, label ) ) hud->SetStateString( key, label );
		}
	}
}

// Wait for the saved weapon, world model, and VM thread to exist before switching.
// Complete the switch during load so even an immediate quicksave records the replacement.
void idPlayer::ReplaceMissingDoomstick() {
	idWeapon *held = weapon.GetEntity();
	if ( currentWeapon != DOUBLE_SHOTGUN_SLOT || *spawnArgs.GetString( "def_weapon13" ) || !held ) return;
	inventory.clip[DOUBLE_SHOTGUN_SLOT] = held->AmmoInClip();
	currentWeapon = idealWeapon >= 0 ? idealWeapon : weapon_fists;
	idealWeapon = currentWeapon;
	animPrefix = spawnArgs.GetString( va( "def_weapon%d", currentWeapon ) );
	held->GetWeaponDef( animPrefix, inventory.clip[currentWeapon] );
	animPrefix.Strip( "weapon_" );
	if ( !animPrefix.Icmp("reaper") ) animPrefix = "machinegun";
	held->Raise();
	UpdateHudWeapon( false );
}

/*
===============
idPlayer::PrepareForRestart
================
*/
void idPlayer::PrepareForRestart( void ) {
	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		if (gameLocal.isServer) {
			serverReadPlayerPhysics = false;
		} else {
			clientSpawnedByServer = false;
			DisableClientsideMovement(4000);
		}
	}
	ClearPowerUps();
	Spectate( true );
	forceRespawn = true;

	// we will be restarting program, clear the client entities from program-related things first
	ShutdownThreads();

	// the sound world is going to be cleared, don't keep references to emitters
	FreeSoundEmitter( false );
}

/*
===============
idPlayer::Restart
================
*/
void idPlayer::Restart( void ) {
	idActor::Restart();

	// client needs to setup the animation script object again
	if ( gameLocal.isClient ) {
		Init();
	} else {
		// choose a random spot and prepare the point of view in case player is left spectating
		assert( spectating );
		SpawnFromSpawnSpot();
	}

	useInitialSpawns = true;
	UpdateSkinSetup( true );
}

/*
===============
idPlayer::ServerSpectate
================
*/
void idPlayer::ServerSpectate( bool spectate ) {
	assert( !gameLocal.isClient );

	if ( spectating != spectate ) {
		Spectate( spectate );
		if ( spectate ) {
			SetSpectateOrigin();
		} else {
			if ( gameLocal.gameType == GAME_DM ) {
				// make sure the scores are reset so you can't exploit by spectating and entering the game back
				// other game types don't matter, as you either can't join back, or it's team scores
				gameLocal.mpGame.ClearFrags( entityNumber );
			}
		}
	}
	if ( !spectate ) {
		if (!gameLocal.firstClientToSpawn && !spectating) {
			forceSPSpawnPoint = true;
			gameLocal.firstClientToSpawn = true;
		}
		SpawnFromSpawnSpot();
	}
}

/*
===============
idPlayer::IsCollidingWithPlayer
================
*/

bool idPlayer::IsCollidingWithPlayer(void) {
	idPhysics* phys = GetPhysics();
	if (!phys->GetNumClipModels()) {
		return false;
	}

	idClipModel* clipModels[MAX_GENTITIES];
	int num = gameLocal.clip.ClipModelsTouchingBounds(phys->GetAbsBounds(), phys->GetClipMask(), clipModels, MAX_GENTITIES);

	idClipModel* cm;
	idEntity* hit;
	for (int i = 0; i < num; i++) {
		cm = clipModels[i];

		// don't check render entities
		if (cm->IsRenderModel()) {
			continue;
		}

		hit = cm->GetEntity();
		if (hit == this) {
			continue;
		}

		if (!phys->ClipContents(cm)) {
			continue;
		}

		if (hit->IsType(idPlayer::Type)) {
			return true;
		}
	}
	return false;
}

/*
===========
idPlayer::SelectInitialSpawnPoint

Try to find a spawn point marked 'initial', otherwise
use normal spawn selection.
============
*/
void idPlayer::SelectInitialSpawnPoint( idVec3 &origin, idAngles &angles ) {
	idEntity *spot;
	idEntity *infoPlayerStartSpot;
	idStr skin;

	if ( gameLocal.isServer && gameLocal.gameType == GAME_COOP && firstTimeSpawnedInMap && !spectating &&
		gameLocal.world->spawnArgs.GetBool( "coop_security_committed" ) &&
		gameLocal.world->spawnArgs.GetVector( "coop_security_rally", "0 0 0", origin ) ) {
		angles.Zero();
		return;
	}

	infoPlayerStartSpot = gameLocal.FindEntityUsingDef( NULL, "info_player_start" );

	if (forceSPSpawnPoint && !spectating) { //added to ensure that info_player_start it is used atleast once
		spot = infoPlayerStartSpot;
		if ( !spot ) {
			gameLocal.Error( "No info_player_start on map.\n" );
		}

		// activate the spawn locations targets
		spot->PostEventMS( &EV_ActivateTargets, 0, this );

		forceSPSpawnPoint = false;

		gameLocal.DebugPrintf("[COOP DEBUG] Forcing info_player_start...\n");
	} else {
		spot = gameLocal.SelectInitialSpawnPoint( this );

		if (infoPlayerStartSpot != spot ) {
			spot->PostEventMS( &EV_ActivateTargets, 0, this ); //do not activate this again is this is a info_player_start spawn and it was activated already.
		}
	}

	// set the player skin from the spawn location
	if ( spot->spawnArgs.GetString( "skin", NULL, skin ) ) {
		spawnArgs.Set( "spawn_skin", skin );
	}

	//Use g_spawnInCheckpoints only when you are playing maps that are not prepared for coop and you want to 
	if (g_spawnInCheckpoints.GetBool() && gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.mpGame.playerUseCheckpoints[this->entityNumber] && gameLocal.isServer) {
		origin = gameLocal.mpGame.playerCheckpoints[this->entityNumber];
		origin[2] += 4.0f + CM_BOX_EPSILON;
		angles = spot->GetPhysics()->GetAxis().ToAngles();
		return;
	}
	
	

	origin = spot->GetPhysics()->GetOrigin();
	origin[2] += 4.0f + CM_BOX_EPSILON;		// move up to make sure the player is at least an epsilon above the floor
	angles = spot->GetPhysics()->GetAxis().ToAngles();
}

/*
===========
idPlayer::SpawnFromSpawnSpot

Chooses a spawn location and spawns the player
============
*/
bool idPlayer::FindCoopSpawn(idVec3 &spawn_origin) {
	// Shared single-player starts and global checkpoints may already be occupied.
	if (gameLocal.isServer && !spectating && gameLocal.mpGame.IsGametypeCoopBased()) {
		const float half = pm_bboxwidth.GetFloat() * 0.5f;
		const idBounds box(idVec3(-half,-half,0), idVec3(half,half,pm_normalheight.GetFloat()));
		const int offsets[][2] = {{0,0},{1,0},{-1,0},{0,1},{0,-1},{1,1},{-1,1},{1,-1},{-1,-1}};
		for (int k=0; k<9; ++k) {
			idVec3 candidate = spawn_origin + idVec3(offsets[k][0], offsets[k][1],0)*(2*half+12);
			bool occupied=false;
			for (int j=0;j<gameLocal.numClients;++j) {
				idPlayer *other=gameLocal.GetClientByNum(j);
				if (other && other!=this && !other->spectating && other->health>0 &&
					other->GetPhysics()->GetAbsBounds().IntersectsBounds(box.Translate(candidate))) occupied=true;
			}
			if (occupied) continue;
			trace_t tr;
			if (k && gameLocal.clip.TraceBounds(tr,spawn_origin,candidate,box,MASK_PLAYERSOLID & ~CONTENTS_BODY,this)) continue;
			if (gameLocal.clip.TraceBounds(tr,candidate,candidate,box,MASK_PLAYERSOLID,this)) continue;
			if (k && (!gameLocal.clip.TraceBounds(tr,candidate,candidate-idVec3(0,0,24),box,MASK_PLAYERSOLID,this) || tr.c.normal.z<0.7f)) continue;
			spawn_origin=candidate;
			return true;
		}
	}
	return false;
}

bool idPlayer::FindCoopDeathSpawn( idVec3 &origin, idAngles &angles ) {
	if ( !coopDeathSpawnPending || !gameLocal.isServer || gameLocal.gameType != GAME_COOP || spectating ) {
		return false;
	}
	coopDeathSpawnPending = false;

	const float half = pm_bboxwidth.GetFloat() * 0.5f;
	const idBounds box( idVec3( -half, -half, 0 ), idVec3( half, half, pm_normalheight.GetFloat() ) );
	const idVec3 start = coopDeathOrigin + idVec3( 0, 0, 24 );
	for ( int ring = 0; ring < 4; ++ring ) {
		for ( int direction = 0; direction < ( ring ? 8 : 1 ); ++direction ) {
			const idVec3 offset = idAngles( 0, direction * 45.0f, 0 ).ToForward() * ( ring * ( 2 * half + 12 ) );
			const idVec3 candidate = start + offset;
			trace_t trace;
			if ( ring && gameLocal.clip.TraceBounds( trace, start, candidate, box, MASK_PLAYERSOLID & ~CONTENTS_BODY, this ) ) {
				continue;
			}
			if ( !gameLocal.clip.TraceBounds( trace, candidate, candidate - idVec3( 0, 0, 80 ), box, MASK_PLAYERSOLID, this )
				|| trace.c.normal.z < 0.7f || ( trace.c.entityNum != ENTITYNUM_WORLD && trace.c.entityNum < MAX_CLIENTS ) ) {
				continue;
			}
			const idVec3 landed = trace.endpos + idVec3( 0, 0, CM_CLIP_EPSILON );
			if ( gameLocal.clip.TraceBounds( trace, landed, landed, box, MASK_PLAYERSOLID, this ) ) {
				continue;
			}
			idEntity *touching[MAX_GENTITIES];
			const int count = gameLocal.clip.EntitiesTouchingBounds( box.Translate( landed ), CONTENTS_TRIGGER, touching, MAX_GENTITIES );
			bool hazard = false;
			for ( int i = 0; i < count; ++i ) {
				if ( !idStr::Icmpn( touching[i]->GetEntityDefName(), "trigger_hurt", 12 ) ) {
					hazard = true;
					break;
				}
			}
			if ( !hazard ) {
				origin = landed;
				angles.Set( 0, coopDeathYaw, 0 );
				return true;
			}
		}
	}
	return false;
}

// One-use position from a restored world. It never applies on another map.
bool idPlayer::TakeCoopWorldSpot( idVec3 &origin, idAngles &angles ) {
	if ( !gameLocal.isServer || gameLocal.gameType != GAME_COOP || spectating ) return false;
	idDict &info = gameLocal.persistentPlayerInfo[entityNumber];
	if ( !info.FindKey( "coop_world_origin" ) ) return false;
	const bool here = !idStr::IcmpPath( info.GetString( "coop_world_map" ), gameLocal.GetMapName() );
	info.GetVector( "coop_world_origin", "0 0 0", origin );
	info.GetAngles( "coop_world_angles", "0 0 0", angles );
	angles.roll = 0.0f;
	const char *const keys[] = { "coop_world_map", "coop_world_origin", "coop_world_angles" };
	const idStr identity = CoopProfileKey();
	for ( const char *key : keys ) {
		info.Delete( key );
		for ( int i = 0; i < gameLocal.coopProfiles.Num(); ++i ) {
			if ( !idStr::Cmp( gameLocal.coopProfiles[i].GetString( "_coop_profile" ), identity ) ) gameLocal.coopProfiles[i].Delete( key );
		}
	}
	if ( here ) gameLocal.Printf( "COOP world spot p=%d (%s) health=%d\n", entityNumber, origin.ToString( 1 ), info.GetInt( "health" ) );
	return here;
}

void idPlayer::SpawnFromSpawnSpot( void ) {
	idVec3		spawn_origin;
	idAngles	spawn_angles;

	if ( gameLocal.isServer && gameLocal.gameType == GAME_COOP && firstTimeSpawnedInMap && !spectating ) {
		coopProfileChecked = gameLocal.RestoreCoopProfile( this );
	}
	const bool resumed = TakeCoopWorldSpot( spawn_origin, spawn_angles );
	if ( resumed ) {
		// Move only when somebody else stands there now, or when a door has closed on the saved spot.
		idBounds box( idVec3( -pm_bboxwidth.GetFloat() * 0.5f, -pm_bboxwidth.GetFloat() * 0.5f, 1.0f ),
			idVec3( pm_bboxwidth.GetFloat() * 0.5f, pm_bboxwidth.GetFloat() * 0.5f, pm_crouchheight.GetFloat() ) );
		trace_t blocked;
		bool moved = gameLocal.clip.TraceBounds( blocked, spawn_origin, spawn_origin, box, MASK_SOLID, this );
		if ( moved ) FindCoopSpawn( spawn_origin );
		for ( int i = 0; !moved && i < gameLocal.numClients; ++i ) {
			idPlayer *other = gameLocal.entities[i] ? gameLocal.GetClientByNum( i ) : NULL;
			if ( other && other != this && !other->spectating && other->health > 0 &&
				( other->GetPhysics()->GetOrigin() - spawn_origin ).LengthFast() < pm_bboxwidth.GetFloat() * 1.5f ) {
				FindCoopSpawn( spawn_origin );
				break;
			}
		}
		// The restored inventory is complete, so the map's spawn loadout must not be added again.
		gameLocal.persistentPlayerInfo[entityNumber].SetBool( "coop_world_loadout", true );
	} else if ( !FindCoopDeathSpawn( spawn_origin, spawn_angles ) ) {
		SelectInitialSpawnPoint( spawn_origin, spawn_angles );
		FindCoopSpawn( spawn_origin );
	}
	SpawnToPoint( spawn_origin, spawn_angles );
	if ( resumed ) {
		gameLocal.persistentPlayerInfo[entityNumber].Delete( "coop_world_loadout" );
		spawnArgs.Delete( "coop_world_loadout" );
	}

	if (gameLocal.isServer && gameLocal.mpGame.IsGametypeCoopBased() && firstTimeSpawnedInMap && !spectating && entityNumber != gameLocal.localClientNum) { //Give all pdas, keys and security stuff that the server already stores
		gameLocal.LoadGlobalInventory(entityNumber);
		firstTimeSpawnedInMap = false;
	}
}

/*
===========
idPlayer::SpawnToPoint

Called every time a client is placed fresh in the world:
after the first ClientBegin, and after each respawn
Initializes all non-persistant parts of playerState

when called here with spectating set to true, just place yourself and init
============
*/
static idCVar coopMinHealth("si_coopRespawnHealth","100",CVAR_GAME|CVAR_SERVERINFO|CVAR_INTEGER,"Minimum HP on cooperative respawn",1,200);
static idCVar coopFriendlyFire("si_coopFriendlyFire","0",CVAR_GAME|CVAR_SERVERINFO|CVAR_BOOL,"Allow cooperative teammate damage");

void idPlayer::SpawnToPoint( const idVec3 &spawn_origin, const idAngles &spawn_angles ) {
	idVec3 spec_origin;

	assert( !gameLocal.isClient );

	const bool deadCoop = gameLocal.isServer && gameLocal.gameType == GAME_COOP && !spectating && health <= 0;
	respawning = true;

	Init();
	if (deadCoop && health < coopMinHealth.GetInteger()) health = coopMinHealth.GetInteger();

	fl.noknockback = false;

	// stop any ragdolls being used
	StopRagdoll();

	// set back the player physics
	SetPhysics( &physicsObj );

	physicsObj.SetClipModelAxis();
	physicsObj.EnableClip();

	if ( !spectating ) {
		SetCombatContents( true );
	}

	physicsObj.SetLinearVelocity( vec3_origin );

	// setup our initial view
	if ( !spectating ) {
		SetOrigin( spawn_origin );
	} else {
		spec_origin = spawn_origin;
		spec_origin[ 2 ] += pm_normalheight.GetFloat();
		spec_origin[ 2 ] += SPECTATE_RAISE;
		SetOrigin( spec_origin );
	}

	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		if (gameLocal.isClient) {
			clientTeleported = true;
		}
		CancelEvents(&EV_Player_EnableReadClientPhysics);
		PostEventSec(&EV_Player_EnableReadClientPhysics, 5.0f);
		serverReadPlayerPhysics = false;
		ServerSendEvent( EVENT_PLAYERSPAWN, NULL, false, -1);
	}

	// if this is the first spawn of the map, we don't have a usercmd yet,
	// so the delta angles won't be correct.  This will be fixed on the first think.
	viewAngles = ang_zero;
	SetDeltaViewAngles( ang_zero );
	SetViewAngles( spawn_angles );
	spawnAngles = spawn_angles;
	spawnAnglesSet = false;

	legsForward = true;
	legsYaw = 0.0f;
	idealLegsYaw = 0.0f;
	oldViewYaw = viewAngles.yaw;

	if ( spectating ) {
		Hide();
	} else {
		Show();
	}

	if ( gameLocal.isMultiplayer ) {
		if ( !spectating ) {
			// we may be called twice in a row in some situations. avoid a double fx and 'fly to the roof'
			if ( lastTeleFX < gameLocal.time - 1000 ) {
				idEntityFx::StartFx( spawnArgs.GetString( "fx_spawn" ), &spawn_origin, NULL, this, true );
				lastTeleFX = gameLocal.time;
			}
		}
		AI_TELEPORT = true;
	} else {
		AI_TELEPORT = false;
	}

	// kill anything at the new position
	if ( !spectating ) {
		physicsObj.SetClipMask( MASK_PLAYERSOLID ); // the clip mask is usually maintained in Move(), but KillBox requires it
		gameLocal.KillBox( this );
		spawnPhaseWalk = (gameLocal.mpGame.IsGametypeCoopBased() && IsCollidingWithPlayer());
	}

	// don't allow full run speed for a bit
	physicsObj.SetKnockBack( 100 );

	// set our respawn time and buttons so that if we're killed we don't respawn immediately
	minRespawnTime = gameLocal.time;
	maxRespawnTime = gameLocal.time;
	if ( !spectating ) {
		forceRespawn = false;
	}

	privateCameraView = NULL;

	BecomeActive( TH_THINK );

	serverOverridePositionTime = gameLocal.msec; //added for Doom 3 BFG Edition clientside movement

	// run a client frame to drop exactly to the floor,
	// initialize animations and other things
	Think();

	respawning			= false;
	lastManOver			= false;
	lastManPlayAgain	= false;
	isTelefragged		= false;
}

static const int MED_LEVELS = 4;
static const int MED_HEALTH_STEP = 25;
// Saves from the first release contain only the level and the lifetime kill count.
static const int medLegacySpent[ MED_LEVELS + 1 ] = { 0, 10, 30, 60, 100 };
static const char *const MED_KILLS = "medstation_kills";
static const char *const MED_ALLOWANCE = "medstation_campaign_allowance";
// Keep console grants separate from earned kills and per-map funding thresholds.
static const char *const MED_BONUS = "medstation_bonus_credits";
static const char *const MED_LEVEL = "medstation_level";
static const char *const MED_SPENT = "medstation_spent";

static int MedLevel( const idPlayer &player ) {
	return idMath::ClampInt( 0, MED_LEVELS, player.spawnArgs.GetInt( MED_LEVEL ) );
}

static int MedSpent( const idPlayer &player, int level ) {
	int spent;
	if ( player.spawnArgs.GetInt( MED_SPENT, "0", spent ) ) {
		return spent;
	}
	return medLegacySpent[ level ];
}

enum medPage_t { MED_SERUM, MED_STEROIDS, MED_SUIT, MED_COMBAT };
enum medSteroid_t { MED_STRENGTH, MED_ENDURANCE, MED_RECOVERY, MED_REFLEX, MED_FINISHER, MED_HEAVY_GRIP, MED_SURGE, MED_COUNTERSTRIKE, MED_STEROID_COUNT };
static const char *const MED_STEROID_FLAGS = "medstation_steroids";
static const char *const MED_SUIT_LEVEL = "medstation_suit";
static const char *const MED_SUIT_VERSION = "medstation_suit_version";
static const int MED_SUIT_LEVELS = 4;
static const float MED_KICK_IMPULSE_FACTOR = 1.5f;
static const float MED_ENDURANCE_FACTOR = 2.0f;
static const float MED_RECOVERY_FACTOR = 1.5f;

struct medSteroidDef_t {
	int ownershipBit;
	const char *name, *detail, *priceKey;
};

// Bits 1 and 2 belonged to the old combined Endurance and retired Handling upgrades.
static const medSteroidDef_t medSteroids[MED_STEROID_COUNT] = {
	{ 1 << 0, "#str_91029", "#str_91030", "strength_cost" },
	{ 1 << 3, "UAC Endurance Enhancer Mk.3", "+100% maximum stamina", "endurance_cost" },
	{ 1 << 4, "UAC Recovery Injector Mk.1", "+50% stamina regeneration", "recovery_cost" },
	{ 1 << 5, "#str_91015", "#str_91016", "reflex_cost" },
	{ 1 << 6, "#str_91200", "#str_91201", "finisher_cost" },
	{ 1 << 7, "#str_91202", "#str_91203", "heavy_grip_cost" },
	{ 1 << 8, "#str_91220", "#str_91221", "surge_cost" },
	{ 1 << 9, "#str_91222", "#str_91223", "counterstrike_cost" }
};

static int SuitLevel( const idPlayer &player ) {
	return idMath::ClampInt( 0, MED_SUIT_LEVELS, player.spawnArgs.GetInt( MED_SUIT_LEVEL ) );
}

static int SuitArmorLimit( int level ) {
	return 100 + 25 * level;
}

static bool HasSteroid( const idPlayer &player, medSteroid_t steroid ) {
	return (!gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP) && ( player.spawnArgs.GetInt( MED_STEROID_FLAGS ) & medSteroids[steroid].ownershipBit ) != 0;
}

// The standalone training map can demonstrate every move. Do not write
// ownership bits or award credits for practice.
static bool CombatSteroid( const idPlayer &player, medSteroid_t item ) {
	if ( gameLocal.isMultiplayer ) return gameLocal.gameType==GAME_COOP && HasSteroid(player,item);
	if ( HasSteroid(player,item) ) return true;
	const char *map=gameLocal.GetMapName();
	return !idStr::IcmpPath(map,"maps/game/reprisal_module_range.map") ||
	       !idStr::IcmpPath(map,"maps/game/reprisal_module_range");
}

// Per-map timestamps stay with the entity in saves. Only ownership travels between levels.
static const char *const SURGE_READY = "reprisal_surge_ready";
static const char *const COUNTER_UNTIL = "reprisal_counter_until";
static const char *const COUNTER_KICK = "reprisal_counter_kick";
static const int SURGE_COOLDOWN_MS = 3000;
static const int SURGE_FLASH_MS = 520;
static const int COUNTER_WINDOW_MS = 2000;

void idPlayer::RewardMeleeKill( const char *damageName ) {
	if ( health <= 0 || !CombatSteroid( *this, MED_SURGE ) || gameLocal.time < spawnArgs.GetInt( SURGE_READY ) ) return;
	const float capacity = StaminaCapacity();
	if ( capacity <= 0.0f || stamina >= capacity ) return;

	// All glory kills share stomp damage. Shield bashes share kick damage.
	static const char *const attacks[] = {
		"damage_fists", "damage_chainsaw", "damage_player_kick", "damage_reprisal_stomp",
		"damage_reprisal_berserk_fists", "damage_reprisal_berserk_kick"
	};
	for ( const char *name : attacks ) {
		if ( !idStr::Icmp( damageName, name ) ) {
			stamina = Min( capacity, stamina + 0.25f * capacity );
			spawnArgs.SetInt( SURGE_READY, gameLocal.time + SURGE_COOLDOWN_MS );
			return;
		}
	}
}

bool idPlayer::GloryKillsUnlocked() const {
	return (cvarSystem->GetCVarBool("g_allowFinishers") && cvarSystem->GetCVarInteger("g_campaignStyle")!=2) && CombatSteroid(*this, MED_FINISHER);
}

float idPlayer::MeleeAttackRate() const {
	return HasSteroid( *this, MED_REFLEX ) ? 1.5f : 1.0f;
}

static void FundRemainingMedUpgrades( idPlayer &player );

void idPlayer::ApplyCampaignVitals( bool restoreSavedStamina ) {
	if ( !gameLocal.isMultiplayer || (gameLocal.gameType==GAME_COOP && gameLocal.isServer) ) {
		bool fundRemaining = false;
		// Funding is a lifetime entitlement. Reloads and return visits cannot pay it twice.
		const idDict *rules = gameLocal.FindEntityDefDict( "healthstation_upgrades", false );
		if ( rules ) {
			idStr map = gameLocal.GetMapName();
			map.BackSlashesToSlashes();
			map.StripFileExtension();
			fundRemaining = rules->GetBool( va( "fund_remaining_%s", map.c_str() ) );
			const int allowance = rules->GetInt( va( "allowance_%s", map.c_str() ) );
			if ( allowance > spawnArgs.GetInt( MED_ALLOWANCE ) ) spawnArgs.SetInt( MED_ALLOWANCE, allowance );
		}
		const int originalFlags = spawnArgs.GetInt( MED_STEROID_FLAGS );
		const int combinedEnduranceBit = 1 << 1, retiredHandlingBit = 1 << 2;
		int flags = originalFlags;
		if ( flags & combinedEnduranceBit ) {
			flags = ( flags & ~combinedEnduranceBit ) | medSteroids[MED_ENDURANCE].ownershipBit | medSteroids[MED_RECOVERY].ownershipBit;
			if ( restoreSavedStamina ) {
				// Preserve the filled fraction of the former 150-point reserve.
				stamina *= MED_ENDURANCE_FACTOR / 1.5f;
			}
		}
		if ( flags & retiredHandlingBit ) {
			spawnArgs.SetInt( MED_SPENT, Max( 0, MedSpent( *this, MedLevel( *this ) ) - 90 ) );
			flags &= ~retiredHandlingBit;
		}
		if ( flags != originalFlags ) {
			spawnArgs.SetInt( MED_STEROID_FLAGS, flags );
		}
		// In older ironman saves 1 HP was a full health bar. Convert that
		// capped character once, preserving deaths and previously earned upgrades.
		if ( gameLocal.IsUltraNightmare() && inventory.maxHealth == 1 ) {
			const idDict *basePlayer = gameLocal.FindEntityDefDict( spawnArgs.GetString( "classname" ), false );
			inventory.maxHealth = ( basePlayer ? basePlayer->GetInt( "maxhealth", "100" ) : 100 ) + MedLevel( *this ) * MED_HEALTH_STEP;
			spawnArgs.SetInt( "maxhealth", inventory.maxHealth );
			if ( health > 0 ) health = inventory.maxHealth;
		}
		if ( spawnArgs.GetInt( MED_SUIT_VERSION ) < 1 ) {
			// The previous three purchases unlocked 150, 175 and 200 AP.
			const int previous = idMath::ClampInt( 0, 3, spawnArgs.GetInt( MED_SUIT_LEVEL ) );
			if ( previous > 0 ) spawnArgs.SetInt( MED_SUIT_LEVEL, previous + 1 );
			spawnArgs.SetInt( MED_SUIT_VERSION, 1 );
		}
		inventory.maxarmor = SuitArmorLimit( SuitLevel( *this ) );
		inventory.armor = Min( inventory.armor, inventory.maxarmor );
		spawnArgs.SetInt( "maxarmor", inventory.maxarmor );
		if ( gameLocal.IsReaper() ) {
			// Suppress the effects, not ownership of a previous run's upgrades.
			inventory.maxHealth = 1;
			health = Min( health, 1 );
			inventory.maxarmor = inventory.armor = 0;
			healthPool = 0;
			spawnArgs.SetInt( "maxhealth", 1 );
			spawnArgs.SetInt( "maxarmor", 0 );
		}
		if ( fundRemaining ) FundRemainingMedUpgrades( *this );
	}
}

// Reorganize the store without changing any saved steroid ownership bits.
static const medSteroid_t medPhysical[] = { MED_STRENGTH, MED_ENDURANCE, MED_RECOVERY, MED_REFLEX };
static const medSteroid_t medCombat[] = { MED_FINISHER, MED_HEAVY_GRIP, MED_SURGE, MED_COUNTERSTRIKE };
struct medPageDef_t {
	const char *command, *pickup;
	int rows;
	const medSteroid_t *steroids;
};
static const medPageDef_t medPages[] = {
	{ "medPageSerum",    "item_medkit",         MED_LEVELS,      NULL },
	{ "medPageSteroids", "item_medkit_small",   int( sizeof( medPhysical ) / sizeof( medPhysical[0] ) ), medPhysical },
	{ "medPageSuit",     "item_armor_security", MED_SUIT_LEVELS, NULL },
	{ "medPageCombat",   "item_medkit_small",   int( sizeof( medCombat ) / sizeof( medCombat[0] ) ), medCombat }
};
static const int MED_PAGE_COUNT = sizeof( medPages ) / sizeof( medPages[0] );
static_assert( MED_PAGE_COUNT == MED_COMBAT + 1, "Each medical tab needs a definition" );
static_assert( sizeof( medPhysical ) + sizeof( medCombat ) == sizeof( medSteroid_t ) * MED_STEROID_COUNT,
               "All steroid upgrades need a tab" );
static_assert( sizeof( medPhysical ) <= MED_LEVELS * sizeof( medSteroid_t ) &&
               sizeof( medCombat ) <= MED_LEVELS * sizeof( medSteroid_t ) && MED_SUIT_LEVELS <= MED_LEVELS,
               "Medical upgrade tabs have four rows" );

static medPage_t MedPage( const idUserInterface &gui ) {
	if ( gameLocal.IsReaper() ) return gui.State().GetInt( "med_page" ) == MED_COMBAT ? MED_COMBAT : MED_STEROIDS;
	return static_cast<medPage_t>( idMath::ClampInt( MED_SERUM, MED_PAGE_COUNT - 1, gui.State().GetInt( "med_page" ) ) );
}

struct medUpgrade_t {
	idStr name, detail;
	int price;
	bool installed, next;

	bool CanBuy( int credits ) const {
		return !installed && next && price > 0 && credits >= price;
	}
};

struct medStationOffer_t {
	const idPlayer &player;
	const idDict *rules;
	int spent, credits;

	explicit medStationOffer_t( const idPlayer &owner ) : player( owner ) {
		spent = MedSpent( player, MedLevel( player ) );
		const int allowance = player.spawnArgs.GetInt( MED_ALLOWANCE );
		const long long earned = (long long)player.spawnArgs.GetInt( MED_KILLS ) + allowance + player.spawnArgs.GetInt( MED_BONUS );
		credits = int( Min( earned, (long long)INT_MAX ) ) - spent;
		rules = gameLocal.FindEntityDefDict( "healthstation_upgrades", false );
	}

	medUpgrade_t Row( medPage_t page, int row ) const {
		medUpgrade_t item = {};
		if ( gameLocal.IsReaper() && !medPages[page].steroids ) {
			item.installed = true;
			return item;
		}
		if ( row < 0 || row >= medPages[page].rows ) {
			return item;
		}
		const char *priceKey;
		if ( medPages[page].steroids ) {
			const medSteroid_t upgrade = medPages[page].steroids[row];
			const medSteroidDef_t &steroid = medSteroids[upgrade];
			item.name = common->GetLanguageDict()->GetGuiString( steroid.name );
			item.detail = common->GetLanguageDict()->GetGuiString( steroid.detail );
			item.installed = HasSteroid( player, upgrade );
			item.next = true;
			priceKey = steroid.priceKey;
		} else {
			const bool serum = page == MED_SERUM;
			const int level = serum ? MedLevel( player ) : SuitLevel( player );
			item.name = va( common->GetLanguageDict()->GetString( serum ? "#str_92900" : "#str_92901" ), row + 1 );
			if ( serum ) {
				item.detail = va( common->GetLanguageDict()->GetString( "#str_92902" ), player.inventory.maxHealth + ( row + 1 - level ) * MED_HEALTH_STEP );
			} else {
				item.detail = va( common->GetLanguageDict()->GetString( "#str_92903" ), SuitArmorLimit( row + 1 ) );
			}
			item.installed = row < level;
			item.next = row == level;
			priceKey = va( serum ? "cost_%d" : "suit_cost_%d", row + 1 );
		}
		item.price = rules ? rules->GetInt( priceKey ) : 0;
		return item;
	}
};

// Count all remaining tiers at their current prices, including those with prerequisites.
static long long RemainingMedCost( const medStationOffer_t &offer ) {
	long long needed = 0;
	for ( int tab = 0; tab < MED_PAGE_COUNT; ++tab ) {
		for ( int row = 0; row < medPages[tab].rows; ++row ) {
			const medUpgrade_t item = offer.Row( static_cast<medPage_t>( tab ), row );
			if ( !item.installed && item.price > 0 ) needed += item.price;
		}
	}
	return needed;
}

// Subtract the current balance, so reloading or buying in a different order never pays twice.
static void FundRemainingMedUpgrades( idPlayer &player ) {
	const medStationOffer_t offer( player );
	const long long needed = RemainingMedCost( offer );
	if ( needed > offer.credits ) {
		const long long allowance = player.spawnArgs.GetInt( MED_ALLOWANCE ) + needed - offer.credits;
		player.spawnArgs.SetInt( MED_ALLOWANCE, int( Min( allowance, (long long)INT_MAX ) ) );
	}
}

static void UpdateMedPanel( const idPlayer &player, idUserInterface *gui ) {
	if ( !gui || !IsMedUpgradeGui( gui->Name() ) ) {
		return;
	}
	const medStationOffer_t offer( player );
	const medPage_t page = MedPage( *gui );
	gui->SetStateInt( "med_rows", medPages[page].rows );
	gui->SetStateInt( "med_page", page );
	const idLangDict *lang = common->GetLanguageDict();
	gui->SetStateString( "med_wallet", va( lang->GetString( "#str_92904" ), offer.credits ) );
	gui->SetStateString( "med_caps", va( lang->GetString( "#str_92905" ), player.inventory.maxHealth, player.inventory.maxarmor ) );
	for ( int i = 0; i < MED_LEVELS; ++i ) {
		if ( i >= medPages[page].rows ) {
			gui->SetStateInt( va( "med_buy%d", i ), 0 );
			continue;
		}
		const medUpgrade_t item = offer.Row( page, i );
		idStr status;
		if ( item.installed ) {
			status = lang->GetGuiString( "INSTALLED" );
		} else if ( !item.next ) {
			status = va( lang->GetString( "#str_92906" ), i );
		} else if ( item.CanBuy( offer.credits ) ) {
			status = lang->GetGuiString( "BUY" );
		} else {
			status = item.price > 0 ? va( lang->GetString( "#str_92907" ), item.price - offer.credits ) : lang->GetGuiString( "UNAVAILABLE" );
		}
		gui->SetStateString( va( "med_name%d", i ), item.name );
		gui->SetStateString( va( "med_detail%d", i ), item.detail );
		gui->SetStateString( va( "med_price%d", i ), va( lang->GetString( "#str_92908" ), item.price ) );
		gui->SetStateString( va( "med_status%d", i ), status );
		gui->SetStateInt( va( "med_buy%d", i ), item.CanBuy( offer.credits ) );
	}
	gui->StateChanged( gameLocal.time );
}

// Both normal purchases and console unlocks use the same effects. The caller
// handles payment and feedback so a bulk unlock never queues 16 pickup sounds.
void idPlayer::InstallMedUpgrade( int page, int row ) {
	if ( gameLocal.IsReaper() && page != MED_COMBAT && page != MED_STEROIDS ) return;
	switch ( page ) {
		case MED_SERUM:
			spawnArgs.SetInt( MED_LEVEL, row + 1 );
			inventory.maxHealth += MED_HEALTH_STEP;
			spawnArgs.SetInt( "maxhealth", inventory.maxHealth );
			break;
		case MED_STEROIDS:
		case MED_COMBAT: {
			const medSteroid_t upgrade = medPages[page].steroids[row];
			spawnArgs.SetInt( MED_STEROID_FLAGS, spawnArgs.GetInt( MED_STEROID_FLAGS ) | medSteroids[upgrade].ownershipBit );
			// A previously unsupported shotgun may already be selected with
			// the shield drawn. Refresh its off-hand icon at purchase time.
			if ( upgrade == MED_HEAVY_GRIP ) UpdateHudWeapon( false );
			if ( upgrade == MED_ENDURANCE ) {
				stamina = Min( StaminaCapacity(), stamina * MED_ENDURANCE_FACTOR );
			}
			break;
		}
		case MED_SUIT:
			spawnArgs.SetInt( MED_SUIT_LEVEL, row + 1 );
			ApplyCampaignVitals();
			break;
	}
}

static bool ParseMedCreditAmount( const char *value, int &amount ) {
	amount = 0;
	for ( const char *p = value; *p; ++p ) {
		if ( *p < '0' || *p > '9' ) return false;
		const int digit = *p - '0';
		if ( amount > ( INT_MAX - digit ) / 10 ) return false;
		amount = amount * 10 + digit;
	}
	return amount > 0;
}

bool idPlayer::HandleUpgradeCheat( const idCmdArgs &args ) {
	const char *name = args.Argv( 1 );
	if ( !gameLocal.isMultiplayer && !idStr::Icmp(name,"fireaxe") ) {
		if ( health > 0 && !spectating && !idStr::Icmp(spawnArgs.GetString("def_weapon14"),"weapon_fireaxe") ) {
			if ( !(inventory.weapons & (1<<FIRE_AXE_SLOT)) ) Give("weapon","weapon_fireaxe");
			if ( inventory.weapons & (1<<FIRE_AXE_SLOT) ) SelectWeapon(FIRE_AXE_SLOT,false);
		}
		return true;
	}
	const bool credits = !idStr::Icmp( name, "credits" );
	const bool topUp = !idStr::Icmp( name, "maxcredits" );
	const bool unlock = !idStr::Icmp( name, "allupgrades" );
	const bool modules = !idStr::Icmp( name, "allmodules" );
	if ( !credits && !topUp && !unlock && !modules ) return false;
	if ( gameLocal.isMultiplayer || health <= 0 || spectating ) {
		gameLocal.Printf( "Upgrade commands require a living single-player character.\n" );
		return true;
	}
	if ( modules ) {
		if ( args.Argc() == 2 ) GrantAllModules();
		else gameLocal.Printf( "Use give allmodules\n" );
		return true;
	}
	int amount = 0;
	if ( args.Argc() != 2 && !( credits && args.Argc() == 3 && ParseMedCreditAmount( args.Argv( 2 ), amount ) ) ) {
		gameLocal.Printf( "Use give credits [positive whole number], give maxcredits or give allupgrades.\n" );
		return true;
	}
	const medStationOffer_t before( *this );
	if ( !before.rules ) {
		gameLocal.Printf( "Health Station upgrade definitions are missing.\n" );
		return true;
	}
	if ( unlock ) {
		int installed = 0;
		for ( int tab = 0; tab < MED_PAGE_COUNT; ++tab ) {
			for ( int row = 0; row < medPages[tab].rows; ++row ) {
				const medUpgrade_t item = before.Row( static_cast<medPage_t>( tab ), row );
				if ( item.installed ) continue;
				// Old saves infer spending from the serum level until the first purchase.
				if ( !installed ) spawnArgs.SetInt( MED_SPENT, before.spent );
				InstallMedUpgrade( tab, row );
				++installed;
			}
		}
		gameLocal.Printf( "Health Station upgrades unlocked: %d. Max health %d, max armor %d.\n",
			installed, inventory.maxHealth, inventory.maxarmor );
	} else {
		long long add = amount;
		if ( topUp ) add = Max( 0LL, RemainingMedCost( before ) - before.credits );
		if ( add > (long long)INT_MAX - before.spent - before.credits ) {
			gameLocal.Printf( "Credit amount exceeds the limit. Balance unchanged.\n" );
			return true;
		}
		if ( add > 0 ) {
			spawnArgs.SetInt( MED_BONUS, spawnArgs.GetInt( MED_BONUS ) + int( add ) );
			gameLocal.Printf( "Added %d credits.\n", int( add ) );
		}
	}
	UpdateMedPanel( *this, focusUI );
	const medStationOffer_t after( *this );
	gameLocal.Printf( "Health Station balance: %d CR. Remaining upgrade cost: %lld CR.\n",
		after.credits, RemainingMedCost( after ) );
	return true;
}

void idPlayer::CreditMedStationKill( void ) {
	const int kills = spawnArgs.GetInt( MED_KILLS );
	if ( kills < INT_MAX ) {
		spawnArgs.SetInt( MED_KILLS, kills + 1 );
	}
	UpdateMedPanel( *this, focusUI );
}

/*
===============
idPlayer::SavePersistantInfo

Saves any inventory and player stats when changing levels.
===============
*/
static const char *const PISTOL_MODULE_OWNED = "remake_pistol_impact_owned";
static const char *const SMG_MAGAZINE_OWNED = "reprisal_smg_magazine_owned";

// Stable bit order within this protocol. Never accept arbitrary dictionary keys.
static const char *const coopModules[] = {
	SHIELD_COIL_OWNER,
	PISTOL_MODULE_OWNED,
	SMG_MAGAZINE_OWNED,
	"reprisal_shotgun_piercing_owned",
	"reprisal_shotgun_optic_owned",
	"reprisal_grenade_suction_owned",
	"reprisal_spin_motor_owned",
	"reprisal_twin_chain_owned",
	"reprisal_doomstick_brake_owned",
	"reprisal_doomstick_hook_owned",
	"reprisal_shotgun_dragon_owned",
	"reprisal_bfg_dispersal_owned",
	"reprisal_bfg_epd_owned",
	"reprisal_plasma_gauss_owned",
	"reprisal_plasma_ricochet_owned",
	"reprisal_rocket_guidance_owned",
	"reprisal_rocket_feeder_owned",
	"reprisal_reaper_launcher_owned",
	"reprisal_cluster_owned",
	"reprisal_pistol_lamp_owned","reprisal_smg_lamp_owned",
	// The switches travel with the modules.
	"reprisal_pistol_lamp_on","reprisal_smg_lamp_on","reprisal_reaper_lamp_on"
};
static_assert(sizeof(coopModules)/sizeof(*coopModules)<=32,"module mask capacity");
static unsigned CoopModuleMask(const idDict &args) {
	unsigned mask=0;
	for(unsigned i=0;i<sizeof(coopModules)/sizeof(*coopModules);++i)
		if(args.GetBool(coopModules[i])) mask|=1u<<i;
	return mask;
}
void idPlayer::SavePersistantInfo( void ) {
	idDict &playerInfo = gameLocal.persistentPlayerInfo[entityNumber];
	playerInfo.Clear();
	inventory.GetPersistantData( playerInfo );
	if (gameLocal.isServer && gameLocal.gameType==GAME_COOP) {
		for (const char *key:coopModules) playerInfo.SetBool(key,spawnArgs.GetBool(key));
		playerInfo.SetBool("has_zsec_shield",ownsSecurityShield);
		playerInfo.SetBool( "remake_armor_flashlight_owned", ownsArmorFlashlight );
		playerInfo.SetBool( "remake_armor_light", armorLightOn );
		playerInfo.SetBool("shield_stowed",shieldStowed);
		for ( int slot = 0; slot < MAX_WEAPONS; ++slot ) {
			const int loaded = slot == currentWeapon && weapon.GetEntity() ? weapon.GetEntity()->AmmoInClip() : inventory.clip[slot];
			playerInfo.SetInt( va( "coop_clip_%d", slot ), loaded );
		}
		playerInfo.SetInt("reprisal_dual_owned",dualOwned);
		if ( DualWielding() ) playerInfo.SetInt( "reprisal_dual_slot", dualSlot );
		for ( int slot = 0; slot < MAX_WEAPONS; ++slot ) {
			const int rounds = ( dualOwned & inventory.weapons & ( 1 << slot ) ) ? MagazineRounds( slot, true ) : -1;
			if ( rounds >= 0 ) playerInfo.SetInt( va( "reprisal_left_clip_%d", slot ), rounds );
		}
		playerInfo.SetInt( "reprisal_epd_ms", spawnArgs.GetInt( "reprisal_epd_ms" ) );
		playerInfo.SetInt( "reprisal_gauss_shots", GaussShots() );
		playerInfo.SetInt( "reprisal_gauss_progress", spawnArgs.GetInt( "reprisal_gauss_progress" ) );
		const char *const coopLamps[] = { "reprisal_pistol_lamp_on", "reprisal_smg_lamp_on", "reprisal_reaper_lamp_on" };
		for ( const char *key : coopLamps ) playerInfo.SetBool( key, spawnArgs.GetBool( key ) );
		playerInfo.SetInt(MED_LEVEL,MedLevel(*this));
		playerInfo.SetInt(MED_STEROID_FLAGS,spawnArgs.GetInt(MED_STEROID_FLAGS));
		playerInfo.SetInt(MED_KILLS,spawnArgs.GetInt(MED_KILLS));
		playerInfo.SetInt(MED_SPENT,MedSpent(*this,MedLevel(*this)));
		playerInfo.SetInt(MED_ALLOWANCE,spawnArgs.GetInt(MED_ALLOWANCE));
		playerInfo.SetInt(MED_SUIT_LEVEL,SuitLevel(*this));
		playerInfo.SetInt(MED_SUIT_VERSION,1);
		playerInfo.SetInt("maxhealth",inventory.maxHealth);
		playerInfo.SetInt("maxarmor",inventory.maxarmor);
	}
	if ( !gameLocal.isMultiplayer ) {
		playerInfo.SetBool( "rp_ng_plus", spawnArgs.GetBool( "rp_ng_plus" ) );
		playerInfo.SetBool( "remake_campaign_complete", gameLocal.world && gameLocal.world->spawnArgs.GetBool( "remake_campaign_complete" ) );
		playerInfo.SetInt( MED_KILLS, spawnArgs.GetInt( MED_KILLS ) );
		playerInfo.SetInt( MED_ALLOWANCE, spawnArgs.GetInt( MED_ALLOWANCE ) );
		if ( spawnArgs.GetInt( MED_BONUS ) > 0 ) playerInfo.SetInt( MED_BONUS, spawnArgs.GetInt( MED_BONUS ) );
		MarineHelmet::Store( *this, playerInfo );
		idAI::StoreEscorts( *this, playerInfo );
		if(spawnArgs.GetInt("rp_kit"))playerInfo.SetInt("rp_kit",spawnArgs.GetInt("rp_kit"));
		playerInfo.SetBool("reprisal_armour_gloves",inventory.armor>0 || spawnArgs.GetBool("reprisal_armour_gloves"));
		playerInfo.SetBool( "has_zsec_shield", ownsSecurityShield );
		playerInfo.SetBool( SHIELD_COIL_OWNER, HasWeaponModule( SHIELD_COIL_OWNER ) );
		playerInfo.SetBool( PISTOL_MODULE_OWNED, HasWeaponModule( PISTOL_MODULE_OWNED ) );
		playerInfo.SetBool( SMG_MAGAZINE_OWNED, HasWeaponModule( SMG_MAGAZINE_OWNED ) );
		playerInfo.SetBool( "reprisal_shotgun_piercing_owned", HasWeaponModule( "reprisal_shotgun_piercing_owned" ) );
		playerInfo.SetBool( "reprisal_shotgun_optic_owned", HasWeaponModule( "reprisal_shotgun_optic_owned" ) );
		playerInfo.SetBool( "reprisal_grenade_suction_owned", HasWeaponModule( "reprisal_grenade_suction_owned" ) );
		playerInfo.SetBool( "reprisal_spin_motor_owned", HasWeaponModule("reprisal_spin_motor_owned") );
		playerInfo.SetBool( "reprisal_twin_chain_owned", HasWeaponModule( "reprisal_twin_chain_owned" ) );
		playerInfo.SetBool( "reprisal_doomstick_brake_owned", HasWeaponModule( "reprisal_doomstick_brake_owned" ) );
		playerInfo.SetBool( "reprisal_doomstick_hook_owned", HasWeaponModule( "reprisal_doomstick_hook_owned" ) );
		playerInfo.SetBool( "reprisal_shotgun_dragon_owned", HasWeaponModule( "reprisal_shotgun_dragon_owned" ) );
		playerInfo.SetBool( "reprisal_bfg_dispersal_owned", HasWeaponModule( "reprisal_bfg_dispersal_owned" ) );
		playerInfo.SetBool( "reprisal_bfg_epd_owned", HasWeaponModule( "reprisal_bfg_epd_owned" ) );
		playerInfo.SetInt( "reprisal_epd_ms", spawnArgs.GetInt("reprisal_epd_ms") );
		playerInfo.SetBool( "reprisal_plasma_gauss_owned", HasWeaponModule( "reprisal_plasma_gauss_owned" ) );
		playerInfo.SetInt( "reprisal_gauss_shots", GaussShots() );
		playerInfo.SetInt( "reprisal_gauss_progress", spawnArgs.GetInt( "reprisal_gauss_progress" ) );
		playerInfo.SetBool( "reprisal_plasma_ricochet_owned", HasWeaponModule( "reprisal_plasma_ricochet_owned" ) );
		playerInfo.SetBool( "reprisal_rocket_guidance_owned", HasWeaponModule( "reprisal_rocket_guidance_owned" ) );
		playerInfo.SetBool( "reprisal_rocket_feeder_owned", HasWeaponModule( "reprisal_rocket_feeder_owned" ) );
		playerInfo.SetBool("reprisal_reaper_launcher_owned",HasWeaponModule("reprisal_reaper_launcher_owned"));
		playerInfo.SetBool("reprisal_cluster_owned",HasWeaponModule("reprisal_cluster_owned"));
		const char *const lamps[] = { "reprisal_pistol_lamp_owned", "reprisal_smg_lamp_owned",
		                              "reprisal_pistol_lamp_on", "reprisal_smg_lamp_on", "reprisal_reaper_lamp_on" };
		for ( const char *key : lamps ) playerInfo.SetBool( key, spawnArgs.GetBool(key) );
		playerInfo.SetBool( "shield_stowed", shieldStowed );
		playerInfo.SetBool( "reprisal_soulcube_offhand", SoulCubeOffhandSelected() );
		playerInfo.SetInt( "reprisal_dual_owned", dualOwned & inventory.weapons );
		if ( DualWielding() ) playerInfo.SetInt( "reprisal_dual_slot", dualSlot );
		for ( int slot = 0; slot < MAX_WEAPONS; ++slot ) {
			if ( !(dualOwned & inventory.weapons & (1 << slot)) ) continue;
			idStr key = va( "reprisal_left_clip_%d", slot );
			const int rounds = MagazineRounds( slot, true );
			if ( rounds >= 0 ) playerInfo.SetInt( key, rounds );
		}
		// A level transition carries the magazine as well as the reserve. The
		// equipped weapon may have fired since the inventory's last update.
		for ( int i = 0; i < MAX_WEAPONS; ++i ) {
			const char *type = spawnArgs.GetString( va( "def_weapon%d", i ) );
			if ( !( inventory.weapons & ( 1 << i ) ) || !*type ) continue;
			const int rounds = MagazineRounds( i, false );
			if ( rounds >= 0 ) playerInfo.SetInt( va( "reprisal_clip_%s", type ), rounds );
		}
		if ( spawnArgs.GetBool( "reprisal_cube_pump_pending" ) ) {
			playerInfo.SetBool( "reprisal_cube_pump_pending", true );
			playerInfo.SetBool( "reprisal_cube_spent_shell", spawnArgs.GetBool( "reprisal_cube_spent_shell" ) );
			playerInfo.Set( "reprisal_cube_pump_anim", spawnArgs.GetString( "reprisal_cube_pump_anim", "fire1" ) );
			playerInfo.SetInt( "reprisal_cube_pump_offset", spawnArgs.GetInt( "reprisal_cube_pump_offset", "160" ) );
		}
		playerInfo.SetBool( "reprisal_cube_double_spent", spawnArgs.GetBool( "reprisal_cube_double_spent" ) );
		playerInfo.SetBool( "remake_armor_flashlight_owned", ownsArmorFlashlight );
		playerInfo.SetBool( "remake_armor_light", armorLightOn );
		if ( flashlightSlot >= 0 && ( currentWeapon == flashlightSlot || idealWeapon == flashlightSlot ) ) {
			playerInfo.SetInt( "reprisal_flashlight_return", FlashlightReturnWeapon() );
		}
		playerInfo.SetInt( MED_LEVEL, MedLevel( *this ) );
		playerInfo.SetInt( MED_SUIT_LEVEL, SuitLevel( *this ) );
		playerInfo.SetInt( MED_SUIT_VERSION, spawnArgs.GetInt( MED_SUIT_VERSION ) );
		playerInfo.SetInt( MED_STEROID_FLAGS, spawnArgs.GetInt( MED_STEROID_FLAGS ) );
		playerInfo.SetInt( MED_SPENT, MedSpent( *this, MedLevel( *this ) ) );
		if ( MedLevel( *this ) > 0 ) {
			playerInfo.SetInt( "maxhealth", inventory.maxHealth );
		}
	}
	// Never carry a corpse into the next cooperative map.
	playerInfo.SetInt( "health", gameLocal.isServer && gameLocal.gameType == GAME_COOP && health <= 0 ? 100 : health );
	playerInfo.SetInt( "current_weapon", currentWeapon );
}

/*
===============
idPlayer::RestorePersistantInfo

Restores any inventory and player stats when changing levels.
===============
*/
void idPlayer::RestorePersistantInfo( void ) {
	if ( gameLocal.isMultiplayer && (!gameLocal.mpGame.IsGametypeCoopBased() || gameLocal.isClient) ) { //if crash then should be server-side only
		gameLocal.persistentPlayerInfo[entityNumber].Clear();
	}

	spawnArgs.Copy( gameLocal.persistentPlayerInfo[entityNumber] );
	if ( !gameLocal.isMultiplayer && spawnArgs.GetBool( "rp_ng_start" ) ) {
		const int initialHP = spawnArgs.GetInt( "maxhealth", "100" ) + MedLevel( *this ) * MED_HEALTH_STEP;
		spawnArgs.SetInt( "health", initialHP );
		spawnArgs.SetInt( "maxhealth", initialHP );
		spawnArgs.Delete( "rp_ng_start" );
	}
	dualOwned = spawnArgs.GetInt( "reprisal_dual_owned" );
	dualSlot = spawnArgs.GetInt( "reprisal_dual_slot", "-1" );
	RestoreDualDraw();
	MigrateWeaponModules( spawnArgs );
	ownsSecurityShield = spawnArgs.GetBool( "has_zsec_shield" );
	shieldStowed = spawnArgs.GetBool( "shield_stowed" );

	inventory.RestoreInventory( this, spawnArgs );
	if(gameLocal.gameType==GAME_COOP && gameLocal.isServer){
		for ( int slot = 0; slot < MAX_WEAPONS; ++slot ) {
			inventory.clip[slot] = spawnArgs.GetInt( va( "coop_clip_%d", slot ), "-1" );
		}
		for ( const idKeyValue *entry = spawnArgs.MatchPrefix( "coop_security_" ); entry; entry = spawnArgs.MatchPrefix( "coop_security_", entry ) ) {
			inventory.pdaSecurity.AddUnique( entry->GetValue() );
		}
		idStr map=gameLocal.GetMapName();map.StripPath();map.StripFileExtension();
		if(!map.Icmp("mars_city1") || (!map.Icmp("mc_underground") && !gameLocal.world->spawnArgs.GetBool("coop_pistol_issued"))){
			const int pistol=SlotForWeapon("weapon_pistol");
			if(pistol>=0 && pistol<MAX_WEAPONS){
				inventory.weapons&=~(1<<pistol);
				inventory.clip[pistol]=-1;
				dualOwned&=~(1<<pistol);
				if(dualSlot==pistol)dualSlot=-1;
			}
			spawnArgs.SetInt("current_weapon",0);
			const char *ammo[]={"ammo_bullets","ammo_shells","ammo_grenades"};
			for(int j=0;j<3;j++)inventory.ammo[inventory.AmmoIndexForAmmoClass(ammo[j])]=0;
		}
	}
	if ( !gameLocal.isMultiplayer ) {
		for ( int i = 0; i < MAX_WEAPONS; ++i ) {
			const char *type = spawnArgs.GetString( va( "def_weapon%d", i ) );
			if ( !( inventory.weapons & ( 1 << i ) ) || !*type ) continue;
			// Old campaign transitions and never-equipped guns keep the first-draw default.
			const int rounds = spawnArgs.GetInt( va( "reprisal_clip_%s", type ), "-1" );
			if ( rounds < 0 ) continue;
			const idDict *def = gameLocal.FindEntityDefDict( type, false );
			if ( !def ) continue;
			const int capacity = WeaponClipCapacity( *def ) + int(idWeapon::CanKeepRound(type));
			const int available = inventory.HasAmmo( inventory.AmmoIndexForAmmoClass( def->GetString( "ammoType" ) ), def->GetInt( "ammoRequired" ) );
			// A second weapon may have consumed the same ammo since this gun was holstered.
			inventory.clip[i] = Min( rounds, available < 0 ? capacity : Min( capacity, available ) );
		}
	}
	health = spawnArgs.GetInt( "health", "100" );
	ApplyCampaignVitals();
	if ( !gameLocal.isClient ) {
		idealWeapon = spawnArgs.GetInt( "current_weapon", "1" );
	}
	RestoreArmorFlashlight();
	MarineHelmet::InitPlayer( *this );
}

/*
================
idPlayer::GetUserInfo
================
*/
idDict *idPlayer::GetUserInfo( void ) {
	return &gameLocal.userInfo[ entityNumber ];
}

/*
==============
idPlayer::UpdateSkinSetup
==============
*/
void idPlayer::UpdateSkinSetup( bool restart ) {
	if ( restart ) {
		team = ( idStr::Icmp( GetUserInfo()->GetString( "ui_team" ), "Blue" ) == 0 );
	}
	if ( gameLocal.gameType == GAME_TDM ) {
		if ( team ) {
			baseSkinName = "skins/characters/player/marine_mp_blue";
		} else {
			baseSkinName = "skins/characters/player/marine_mp_red";
		}
		if ( !gameLocal.isClient && team != latchedTeam ) {
			gameLocal.mpGame.SwitchToTeam( entityNumber, latchedTeam, team );
		}
		latchedTeam = team;
	} else {
		baseSkinName = GetUserInfo()->GetString( "ui_skin" );
	}
	if ( !baseSkinName.Length() ) {
		baseSkinName = "skins/characters/player/marine_mp";
	}
	skin = declManager->FindSkin( baseSkinName, false );
	assert( skin );
	// match the skin to a color band for scoreboard
	if ( baseSkinName.Find( "red" ) != -1 ) {
		colorBarIndex = 1;
	} else if ( baseSkinName.Find( "green" ) != -1 ) {
		colorBarIndex = 2;
	} else if ( baseSkinName.Find( "blue" ) != -1 ) {
		colorBarIndex = 3;
	} else if ( baseSkinName.Find( "yellow" ) != -1 ) {
		colorBarIndex = 4;
	} else {
		colorBarIndex = 0;
	}
	colorBar = colorBarTable[ colorBarIndex ];
	if ( PowerUpActive( BERSERK ) ) {
		powerUpSkin = declManager->FindSkin( baseSkinName + "_berserk" );
	}
}

/*
==============
idPlayer::BalanceTDM
==============
*/
bool idPlayer::BalanceTDM( void ) {
	int			i, balanceTeam, teamCount[2];
	idEntity	*ent;

	teamCount[ 0 ] = teamCount[ 1 ] = 0;
	for( i = 0; i < gameLocal.numClients; i++ ) {
		ent = gameLocal.entities[ i ];
		if ( ent && ent->IsType( idPlayer::Type ) ) {
			teamCount[ static_cast< idPlayer * >( ent )->team ]++;
		}
	}
	balanceTeam = -1;
	if ( teamCount[ 0 ] < teamCount[ 1 ] ) {
		balanceTeam = 0;
	} else if ( teamCount[ 0 ] > teamCount[ 1 ] ) {
		balanceTeam = 1;
	}
	if ( balanceTeam != -1 && team != balanceTeam ) {
		common->DPrintf( "team balance: forcing player %d to %s team\n", entityNumber, balanceTeam ? "blue" : "red" );
		team = balanceTeam;
		GetUserInfo()->Set( "ui_team", team ? "Blue" : "Red" );
		return true;
	}
	return false;
}

/*
==============
idPlayer::UserInfoChanged
==============
*/
bool idPlayer::UserInfoChanged( bool canModify ) {
	idDict	*userInfo;
	bool	modifiedInfo;
	bool	spec;
	bool	newready;

	userInfo = GetUserInfo();
	showWeaponViewModel = userInfo->GetBool( "ui_showGun", "1" );

	if ( !gameLocal.isMultiplayer ) {
		return false;
	}

	modifiedInfo = false;

	spec = ( idStr::Icmp( userInfo->GetString( "ui_spectate" ), "Spectate" ) == 0 );
	if ( gameLocal.serverInfo.GetBool( "si_spectators" ) ) {
		// never let spectators go back to game while sudden death is on
		if ( canModify && gameLocal.mpGame.GetGameState() == idMultiplayerGame::SUDDENDEATH && !spec && wantSpectate == true ) {
			userInfo->Set( "ui_spectate", "Spectate" );
			modifiedInfo |= true;
		} else {
			if ( spec != wantSpectate && !spec ) {
				// returning from spectate, set forceRespawn so we don't get stuck in spectate forever
				forceRespawn = true;
			}
			wantSpectate = spec;
		}
	} else {
		if ( canModify && spec ) {
			userInfo->Set( "ui_spectate", "Play" );
			modifiedInfo |= true;
		} else if ( spectating ) {
			// allow player to leaving spectator mode if they were in it when si_spectators got turned off
			forceRespawn = true;
		}
		wantSpectate = false;
	}

	newready = ( idStr::Icmp( userInfo->GetString( "ui_ready" ), "Ready" ) == 0 );
	if ( ready != newready && gameLocal.mpGame.GetGameState() == idMultiplayerGame::WARMUP && !wantSpectate ) {
		gameLocal.mpGame.AddChatLine( common->GetLanguageDict()->GetString( "#str_07180" ), userInfo->GetString( "ui_name" ), newready ? common->GetLanguageDict()->GetString( "#str_04300" ) : common->GetLanguageDict()->GetString( "#str_04301" ) );
	}
	ready = newready;
	team = ( idStr::Icmp( userInfo->GetString( "ui_team" ), "Blue" ) == 0 );
	// server maintains TDM balance
	if ( canModify && gameLocal.gameType == GAME_TDM && !gameLocal.mpGame.IsInGame( entityNumber ) && g_balanceTDM.GetBool() ) {
		modifiedInfo |= BalanceTDM( );
	}
	UpdateSkinSetup( false );

	isChatting = userInfo->GetBool( "ui_chat", "0" );
	if ( canModify && isChatting && AI_DEAD ) {
		// if dead, always force chat icon off.
		isChatting = false;
		userInfo->SetBool( "ui_chat", false );
		modifiedInfo |= true;
	}

	return modifiedInfo;
}

/*
===============
idPlayer::UpdateHudAmmo
===============
*/
void idPlayer::UpdateHudAmmo( idUserInterface *_hud ) {
	int inclip;
	int ammoamount;

	assert( weapon.GetEntity() );


	assert( _hud );

	// The underbarrel tube consumes one hand grenade at launch. Show the
	// live stock through both the reload and the last empty breech cycle.
	if ( currentWeapon == REAPER_SLOT && CoopScenery::Gore() && quickProjectileDef &&
	     weapon.GetEntity()->spawnArgs.GetBool("rp_tube_cycle") ) {
		const int grenades = Max( 0, inventory.ammo[quickAmmo] );
		idWeapon::SetAmmoCounter( _hud, grenades, 0, true );
		_hud->HandleNamedEvent( "updateAmmo" );
		return;
	}

	inclip		= weapon.GetEntity()->AmmoInClip();
	ammoamount	= weapon.GetEntity()->AmmoAvailable();
	if ( weapon.GetEntity()->IsBeltFed() ) {
		idWeapon::SetAmmoCounter( _hud, ammoamount, weapon.GetEntity()->LowAmmo(), weapon.GetEntity()->IsReady() );
		_hud->HandleNamedEvent( "updateAmmo" );
		return;
	}
	// Loaded rockets are in the feeder, not in the reserve or the visible clip.
	const int fed = weapon.GetEntity()->FedRockets();
	inclip -= fed;
	if ( ammoamount >= 0 ) ammoamount -= fed;
	if ( ammoamount < 0 || (!DualWielding() && !weapon.GetEntity()->IsReady()) ) {
		// show infinite ammo
		_hud->SetStateString( "player_ammo", "" );
		_hud->SetStateString( "player_totalammo", "" );
	} else {
		// show remaining ammo
		_hud->SetStateString( "player_totalammo", va( "%i", ammoamount - inclip ) );
		_hud->SetStateString( "player_ammo", weapon.GetEntity()->ClipSize() ? va( "%i", inclip ) : "--" );		// how much in the current clip
		_hud->SetStateString( "player_clips", weapon.GetEntity()->ClipSize() ? va( "%i", ammoamount / weapon.GetEntity()->ClipSize() ) : "--" );
		_hud->SetStateString( "player_allammo", va( "%i/%i", inclip, ammoamount - inclip ) );
	}

	_hud->SetStateBool( "player_ammo_empty", ( ammoamount == 0 ) );
	_hud->SetStateBool( "player_clip_empty", ( fed && !inclip ) || weapon.GetEntity()->ClipTooLowToFire() );
	_hud->SetStateBool( "player_clip_low", ( weapon.GetEntity()->ClipSize() ? inclip <= weapon.GetEntity()->LowAmmo() : false ) );

	_hud->HandleNamedEvent( "updateAmmo" );
}

/*
===============
idPlayer::UpdateHudStats
===============
*/
void idPlayer::UpdateHudStats( idUserInterface *_hud ) {
	assert( _hud );

	const float capacity = StaminaCapacity();
	const bool unlimitedSprint = !capacity || CampaignBosses::HasUnlimitedSprint( *this );
	const int staminapercentage = unlimitedSprint ? 100 : idMath::FtoiFast( 100.0f * stamina / capacity );

	_hud->SetStateInt( "player_health", health );
	_hud->SetStateInt( "player_stamina", staminapercentage );
	_hud->SetStateInt( "player_armor", inventory.armor );
	_hud->SetStateInt( "player_hr", heartRate );
	_hud->SetStateBool( "player_nostamina", unlimitedSprint );

	_hud->HandleNamedEvent( "updateArmorHealthAir" );

	if ( healthPulse ) {
		_hud->HandleNamedEvent( "healthPulse" );
		StartSound( "snd_healthpulse", SND_CHANNEL_ITEM, 0, false, NULL );
		healthPulse = false;
	}

	if ( inventory.ammoPulse ) {
		_hud->HandleNamedEvent( "ammoPulse" );
		inventory.ammoPulse = false;
	}
	if ( inventory.weaponPulse ) {
		// We need to update the weapon hud manually, but not
		// the armor/ammo/health because they are updated every
		// frame no matter what
		UpdateHudWeapon();
		_hud->HandleNamedEvent( "weaponPulse" );
		inventory.weaponPulse = false;
	}
	if ( inventory.armorPulse ) {
		_hud->HandleNamedEvent( "armorPulse" );
		inventory.armorPulse = false;
	}

	UpdateHudAmmo( _hud );
}

/*
===============
idPlayer::UpdateHudWeapon
===============
*/
void idPlayer::UpdateHudWeapon( bool flashWeapon ) {
	idUserInterface *hud = idPlayer::hud;

	// if updating the hud of a followed client
	if ( gameLocal.localClientNum >= 0 && gameLocal.entities[ gameLocal.localClientNum ] && gameLocal.entities[ gameLocal.localClientNum ]->IsType( idPlayer::Type ) ) {
		idPlayer *p = static_cast< idPlayer * >( gameLocal.entities[ gameLocal.localClientNum ] );
		if ( p->spectating && p->spectator == entityNumber ) {
			assert( p->hud );
			hud = p->hud;
		}
	}

	if ( !hud ) {
		return;
	}

	for ( int i = 0; i < MAX_WEAPONS; i++ ) {
		const char *weapnum = va( "def_weapon%d", i );
		const char *hudWeap = va( "weapon%d", i );
		int weapstate = 0;
		if ( inventory.weapons & ( 1 << i ) ) {
			const char *weap = spawnArgs.GetString( weapnum );
			if ( weap && *weap ) {
				weapstate++;
			}
			if ( idealWeapon == i || ( i == weapon_soulcube && SoulCubeOffhandSelected() ) ) {
				weapstate++;
			}
		}
		hud->SetStateInt( hudWeap, weapstate );
	}
	if ( !gameLocal.isMultiplayer ) {
		const bool axe = idealWeapon==FIRE_AXE_SLOT && !idStr::Icmp(spawnArgs.GetString("def_weapon14"),"weapon_fireaxe");
		if ( axe ) hud->SetStateInt("weapon0",2);
		// Share the SMG selection light so the number of serialized GUI windows stays fixed.
		const bool reaper=idealWeapon==REAPER_SLOT && !idStr::Icmp(spawnArgs.GetString("def_weapon15"),"weapon_reaper");
		hud->SetStateInt("reprisal_clip_panel",int(reaper));
		if ( reaper ) hud->SetStateInt("weapon3",2);
		else if ( (inventory.weapons & (1<<REAPER_SLOT)) && !(inventory.weapons & (1<<3)) &&
		             !idStr::Icmp(spawnArgs.GetString("def_weapon15"),"weapon_reaper") ) hud->SetStateInt("weapon3",1);
		hud->SetStateString("reprisal_rifle_icon",reaper ? "guis/assets/reprisal/reaper" : "guis/assets/hud/icons/machinegunw");
		hud->SetStateString( "reprisal_rifle_name", common->GetLanguageDict()->GetString( reaper ? "#str_92912" : "#str_00244" ) );
		hud->SetStateString("reprisal_melee_icon",axe ? "guis/assets/reprisal/fireaxe" : "guis/assets/hud/icons/fistw");
		const idDict *tool = axe ? gameLocal.FindEntityDefDict( "weapon_fireaxe", false ) : NULL;
		const char *label = tool ? tool->GetString( "display_name", "Fireaxe" ) : "#str_02021";
		hud->SetStateString( "reprisal_melee_name", common->GetLanguageDict()->GetString( label ) );
		const char *doubleClass = spawnArgs.GetString( "def_weapon13" );
		if ( *doubleClass ) {
			const idDict *definition = gameLocal.FindEntityDefDict( doubleClass, false );
			if ( definition ) hud->SetStateString( "reprisal_double_shotgun_name", common->GetLanguageDict()->GetString( definition->GetString( "display_name" ) ) );
		}
		const bool shieldEquipped = !shieldStowed && dualSlot < 0 && SupportsShield( idealWeapon ) && ( inventory.weapons & (1 << idealWeapon) );
		hud->SetStateInt( "uac_shield", ownsSecurityShield ? ( shieldEquipped ? 2 : 1 ) : 0 );
		const bool cubeEquipped = SoulCubeOffhandSelected() && SupportsOffhandItem( idealWeapon );
		const int leftItem = cubeEquipped ? 2 : (ownsSecurityShield && shieldEquipped ? 1 : 0);
		if ( hud->GetStateInt( "reprisal_left_item" ) != leftItem ) {
			hud->SetStateInt( "reprisal_left_item", leftItem );
			flashWeapon = true;
		}

		// Older/custom HUDs have one shared shotgun indicator.
		if ( idStr::Icmp( hud->Name(), CampaignHud() ) && ( inventory.weapons & ( 1 << DOUBLE_SHOTGUN_SLOT ) ) ) {
			hud->SetStateInt( "weapon2", ( idealWeapon == 2 || idealWeapon == DOUBLE_SHOTGUN_SLOT ) ? 2 : 1 );
		}
	}
	if ( flashWeapon ) {
		hud->HandleNamedEvent( "weaponChange" );
	}
}

/*
===============
idPlayer::DrawHUD
===============
*/
static bool PreHelmetHudWindow( const char *name ) {
	return !idStr::Icmpn( name, "NPCName", 7 ) ||
	       !idStr::Icmp( name, "ObjPopBox" ) || !idStr::Icmp( name, "ObjPopBoxC" );
}

#include "ai/SquadNoise.h"
#include "SquadOrders.inl"
idUserInterface *idPlayer::DrawHUD( idUserInterface *_hud, const renderView_t &view ) {
	if ( influenceActive != INFLUENCE_NONE || privateCameraView || gameLocal.GetCamera() || !_hud || !g_showHud.GetBool() ) return NULL;
	if ( !MarineHelmet::HudReady( *this ) ) {
		if ( !objectiveSystemOpen && !gameLocal.inCinematic && !MarineHelmet::Busy( *this ) ) {
			_hud->RedrawChildren( gameLocal.realClientTime, PreHelmetHudWindow );
			if ( gameLocal.isMultiplayer && health > 0 && !spectating ) SquadUI::Draw( *this );
		}
		return NULL;
	}
	if ( !weapon.GetEntity() ) return NULL;

	// Uncapped rendering can draw several views of the same simulation tick.
	// Run the HUD events once, including their health pulses and pickup sounds.
	const bool hudChanged = _hud != lastStatsHud;
	const bool updateStats = gameLocal.isMultiplayer || hudChanged || gameLocal.framenum != lastHudStatsFrame;
	if ( updateStats ) {
		lastStatsHud = _hud;
		lastHudStatsFrame = gameLocal.framenum;
		UpdateHudStats( _hud );
		showBossHud = bossHud && health > 0 && !objectiveSystemOpen && !gameLocal.inCinematic && !spectating &&
		              CampaignBosses::UpdateHud( *this, *bossHud );
		_hud->SetStateString( "weapicon", weapon.GetEntity()->Icon() );
		_hud->SetStateInt( "s_debug", cvarSystem->GetCVarInteger( "s_showLevelMeter" ) );
		weapon.GetEntity()->UpdateGUI();
	}

	const bool showPair = (!gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP) && DualWielding() && currentWeapon == dualSlot && dualWeapon.GetEntity() &&
	                      health > 0 && !objectiveSystemOpen && !gameLocal.inCinematic && !spectating;
	const bool pairedRifles = showPair && currentWeapon == REAPER_SLOT && !idStr::Icmp( spawnArgs.GetString("def_weapon15"), "weapon_reaper" );
	const bool showDual = showPair && ( currentWeapon == shieldPistolSlot || pairedRifles );
	const int iconSlot = showPair ? currentWeapon : -1;
	if ( (!gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP) && ( hudChanged || _hud->GetStateInt( "reprisal_dual_icon_slot", "-2" ) != iconSlot ) ) {
		// The rifle uses the pistol's counter, but each outline occupies a 64-wide SMG slot.
		const float iconSpacing = pairedRifles ? 64.0f : ( showDual ? 36.0f : 60.0f );
		idUserInterface::SetWindowDrawCopy( _hud, showPair ? va( "WeapIcon%d", pairedRifles ? 3 : currentWeapon ) : NULL, -iconSpacing );
		_hud->SetStateInt( "reprisal_dual_icon_slot", iconSlot );
	}
	if ( (!gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP) && ( hudChanged || _hud->GetStateInt( "reprisal_dual_layout", "-1" ) != int( showDual ) ) ) {
		idUserInterface::SetWindowRect( _hud, "CubePulse", showDual ? "389 437 32 32" : "470 437 32 32" );
		idUserInterface::SetWindowRect( _hud, "CubePulseParent", showDual ? "372 365 64 64" : "453 365 64 64" );
		_hud->SetStateInt( "reprisal_dual_layout", showDual );
	}
	_hud->Redraw( gameLocal.realClientTime );
	if ( (!gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP) && health > 0 && !objectiveSystemOpen && !gameLocal.inCinematic && !spectating ) {
		SquadUI::Draw(*this);
		// A single short interference burst at the instrument edges. No
		// overlay on the crosshair, no change to the actual readings.
		const int noise=spawnArgs.GetInt("rp_surge_hud_end")-gameLocal.time;
		if ( noise>0 && noise<=295 && !focusUI && !g_skipFX.GetBool() ) {
			const float fade=Min(1.f,(295-noise)/44.f)*Min(1.f,noise/168.f);
			const idMaterial *bar=declManager->FindMaterial("_white");
			idRandom grain(1+noise/32);
			for ( int i=0; i<10; ++i ) {
				const float length=9.f+grain.RandomFloat()*73.f;
				const float x=(i&1)?633.f-length-grain.RandomFloat()*33.f:7.f+grain.RandomFloat()*33.f;
				const float y=407.f+grain.RandomFloat()*63.f;
				renderSystem->SetColor(idVec4(.47f,.84f,.94f,fade*(.085f+.23f*grain.RandomFloat())));
				renderSystem->DrawStretchPic(x,y,length,(i%3)?1.f:2.f,0,0,1,1,bar);
			}
			renderSystem->SetColor(colorWhite);
		}
		// The range grants practice abilities without changing the saved purchases.
		// Keep the badges in station order even when the player buys them out of order.
		const int owned = spawnArgs.GetInt( MED_STEROID_FLAGS );
		int perks = 0;
		for ( int i = 0; i < medPages[MED_COMBAT].rows; ++i ) {
			if ( owned & medSteroids[medCombat[i]].ownershipBit ) perks |= 1 << i;
		}
		const int surge = spawnArgs.GetInt( SURGE_READY ) - gameLocal.time - ( SURGE_COOLDOWN_MS - SURGE_FLASH_MS );
		const int counter = spawnArgs.GetInt( COUNTER_UNTIL ) - gameLocal.time;
		if ( perks || surge > 0 || counter > 0 ) {
			if ( !combatHud ) combatHud = uiManager->FindGui( "guis/reprisal_combat_feedback.gui", true, false, true );
			if ( combatHud && updateStats ) {
				const bool compact = gameLocal.IsReaper() && MarineHelmet::HudReady(*this);
				const int layout = perks | (compact ? 16 : 0);
				const bool reflow = combatHud->GetStateInt( "perk_layout", "-1" ) != layout;
				if ( reflow ) {
					// On the 640-wide HUD the HP/AP frame is centered at 77.5.
					// The clipped border in a 35-wide badge is centered at 18.25.
					const float pitch = 34.0f;
					int ownedCount = 0;
					for ( int i = 0; i < medPages[MED_COMBAT].rows; ++i ) {
						if ( perks & ( 1 << i ) ) ++ownedCount;
					}
					float x = 77.5f - 18.25f - (ownedCount - 1) * pitch * 0.5f;
					for ( int i = 0; i < medPages[MED_COMBAT].rows; ++i ) {
						const bool show = ( perks & ( 1 << i ) ) != 0;
						combatHud->SetStateFloat( va( "perk_x%d", i ), show ? x : 0.0f );
						if ( show ) x += pitch;
					}
					combatHud->SetStateFloat("perk_y",compact ? 440.f : 407.f);
					combatHud->SetStateInt( "perk_layout", layout );
				}
				const bool pulse = surge > 0 || counter > 0;
				// Reset the two temporary highlights once after they expire. In steady
				// state no GUI variables are written, even on uncapped render frames.
				if ( pulse || combatHud->GetStateBool( "perk_pulse" ) ) {
					const float flash = idMath::ClampFloat( 0.0f, 1.0f, float( surge ) / SURGE_FLASH_MS );
					const bool hell = _hud->GetStateInt( "player_nostamina" ) != 0;
					const bool shield = !showPair && _hud->GetStateInt( "reprisal_left_item" ) == 1;
					const float glow = idMath::ClampFloat( 0.0f, 1.0f, float( counter ) / COUNTER_WINDOW_MS );
					combatHud->SetStateFloat( "surge_opacity", hell ? 0.0f : flash );
					combatHud->SetStateFloat( "hell_opacity", hell ? flash : 0.0f );
					combatHud->SetStateInt( "surge_fill", _hud->GetStateInt( "player_stamina" ) );
					combatHud->SetStateFloat( "counter_opacity", shield ? glow * ( 0.55f + 0.45f * idMath::ClampFloat( 0.0f, 1.0f, (glow - 0.85f) / 0.15f ) ) : 0.0f );
					combatHud->SetStateFloat( "surge_flash", flash );
					combatHud->SetStateFloat( "counter_ready", Min( 1.0f, glow * 5.0f ) );
					combatHud->SetStateBool( "perk_pulse", pulse );
					combatHud->StateChanged( gameLocal.time );
				} else if ( reflow ) {
					combatHud->StateChanged( gameLocal.time );
				}
			}
			if ( combatHud ) combatHud->Redraw( gameLocal.realClientTime );
		}
	}
	if ( showDual ) {
		if ( !dualHud ) dualHud = uiManager->FindGui( "guis/reprisal_dual_ammo.gui", true, false, true );
		if ( dualHud && updateStats ) {
			idWeapon *left = dualWeapon.GetEntity();
			dualHud->SetStateInt( "left_rounds", left->AmmoInClip() );
			dualHud->SetStateInt( "left_state", left->ClipTooLowToFire() ? 2 : int( left->AmmoInClip() <= left->LowAmmo() ) );
			dualHud->StateChanged( gameLocal.time );
		}
		if ( dualHud ) dualHud->Redraw( gameLocal.realClientTime );
	}

	// weapon targeting crosshair
	if ( !GuiActive() ) {
		if ( cursor && weapon.GetEntity()->ShowCrosshair() ) {
			cursor->Redraw( gameLocal.realClientTime );
			if ( cursor->GetStateInt( "combatcursor" ) && !focusCharacter ) DrawRocketLockMarker( view );
		}
	}
	// The view composites this readout after its full-screen distortion pass.
	return showBossHud ? bossHud : NULL;
}

/*
===============
idPlayer::EnterCinematic
===============
*/
void idPlayer::EnterCinematic( void ) {
    // Each camera in a chain can call EnterCinematic. Only the original
    // active pair owns the resume request. Normal stowing saves the left
    // magazine, while the existing right weapon retains its own ammo.
    if(!gameLocal.isMultiplayer && DualWielding() && dualSlot==currentWeapon && idealWeapon==currentWeapon)
        spawnArgs.SetInt("rp_cutscene_dual",dualSlot);
	spawnArgs.Delete( "reprisal_rocket_target" );
	StopDualWield();
	Hide();
	StopAudioLog();
	StopSound( SND_CHANNEL_PDA, false );
	if ( hud ) {
		hud->HandleNamedEvent( "radioChatterDown" );
	}

	physicsObj.SetLinearVelocity( vec3_origin );

	SetState( "EnterCinematic" );
	UpdateScript();

	if ( weaponEnabled && weapon.GetEntity() ) {
		weapon.GetEntity()->EnterCinematic();
	}

	AI_FORWARD		= false;
	AI_BACKWARD		= false;
	AI_STRAFE_LEFT	= false;
	AI_STRAFE_RIGHT	= false;
	AI_RUN			= false;
	AI_ATTACK_HELD	= false;
	AI_WEAPON_FIRED	= false;
	AI_JUMP			= false;
	AI_CROUCH		= false;
	AI_ONGROUND		= true;
	AI_ONLADDER		= false;
	AI_DEAD			= ( health <= 0 );
	AI_RUN			= false;
	AI_PAIN			= false;
	AI_HARDLANDING	= false;
	AI_SOFTLANDING	= false;
	AI_RELOAD		= false;
	AI_TELEPORT		= false;
	AI_TURN_LEFT	= false;
	AI_TURN_RIGHT	= false;
}

/*
===============
idPlayer::ExitCinematic
===============
*/
void idPlayer::ExitCinematic( void ) {
	if (!gameLocal.mpGame.IsGametypeCoopBased() || !spectating) {
		Show();
	}

	if ( weaponEnabled && weapon.GetEntity() ) {
		weapon.GetEntity()->ExitCinematic();
	}

	SetState( "ExitCinematic" );
	UpdateScript();
}

/*
=====================
idPlayer::UpdateConditions
=====================
*/
void idPlayer::UpdateConditions( void ) {
	idVec3	velocity;
	float	forwardspeed;
	float	sidespeed;

	// minus the push velocity to avoid playing the walking animation and sounds when riding a mover
	velocity = physicsObj.GetLinearVelocity() - physicsObj.GetPushedLinearVelocity();

	if ( influenceActive ) {
		AI_FORWARD		= false;
		AI_BACKWARD		= false;
		AI_STRAFE_LEFT	= false;
		AI_STRAFE_RIGHT	= false;
	} else if ( gameLocal.time - lastDmgTime < 500 ) {
		forwardspeed = velocity * viewAxis[ 0 ];
		sidespeed = velocity * viewAxis[ 1 ];
		AI_FORWARD		= AI_ONGROUND && ( forwardspeed > 20.01f );
		AI_BACKWARD		= AI_ONGROUND && ( forwardspeed < -20.01f );
		AI_STRAFE_LEFT	= AI_ONGROUND && ( sidespeed > 20.01f );
		AI_STRAFE_RIGHT	= AI_ONGROUND && ( sidespeed < -20.01f );
	} else if ( xyspeed > MIN_BOB_SPEED ) {
		AI_FORWARD		= AI_ONGROUND && ( usercmd.forwardmove > 0 );
		AI_BACKWARD		= AI_ONGROUND && ( usercmd.forwardmove < 0 );
		AI_STRAFE_LEFT	= AI_ONGROUND && ( usercmd.rightmove < 0 );
		AI_STRAFE_RIGHT	= AI_ONGROUND && ( usercmd.rightmove > 0 );
	} else {
		AI_FORWARD		= false;
		AI_BACKWARD		= false;
		AI_STRAFE_LEFT	= false;
		AI_STRAFE_RIGHT	= false;
	}

	AI_RUN			= ( usercmd.buttons & BUTTON_RUN ) && ( !pm_stamina.GetFloat() ||
					  stamina > pm_staminathreshold.GetFloat() || CampaignBosses::HasUnlimitedSprint( *this ) );
	AI_DEAD			= ( health <= 0 );
}

/*
==================
WeaponFireFeedback

Called when a weapon fires, generates head twitches, etc
==================
*/
void idPlayer::WeaponFireFeedback( const idDict *weaponDef ) {
	// force a blink
	blink_time = 0;

	// play the fire animation
	AI_WEAPON_FIRED = true;
	handling.fired = gameLocal.time;

	// update view feedback
	if ( HasSecurityShieldEquipped() ) { shieldLastShot = gameLocal.time; }
	playerView.WeaponFireFeedback( weaponDef );
}

/*
===============
idPlayer::StopFiring
===============
*/
void idPlayer::StopFiring( void ) {
	if ( dualWeapon.GetEntity() ) dualWeapon.GetEntity()->EndAttack();
	AI_ATTACK_HELD	= false;
	AI_WEAPON_FIRED = false;
	AI_RELOAD		= false;
	if ( weapon.GetEntity() ) {
		weapon.GetEntity()->CancelRocketFeed();
		if ( currentWeapon==FIRE_AXE_SLOT ) weapon.GetEntity()->CancelAxePower();
		weapon.GetEntity()->EndAttack();
	}
}

/*
===============
idPlayer::FireWeapon
===============
*/
void idPlayer::FireWeapon( void ) {
	if ( quickStart >= 0 || weapon.GetEntity()->PlasmaCooling() ) { return; }
	idMat3 axis;
	idVec3 muzzle;

	if ( privateCameraView ) {
		return;
	}

	if ( g_editEntityMode.GetInteger() ) {
		GetViewPos( muzzle, axis );
		if ( gameLocal.editEntities->SelectEntity( muzzle, axis[0], this ) ) {
			return;
		}
	}

	if ( !hiddenWeapon && weapon.GetEntity()->IsReady() ) {
		if ( !gameLocal.isMultiplayer && weapon.GetEntity()->ClipTooLowToFire() ) {
			weapon.GetEntity()->EndAttack();
			if ( !( oldButtons & BUTTON_ATTACK ) && !weapon.GetEntity()->IsReloading() ) weapon.GetEntity()->DryFire();
		} else if ( weapon.GetEntity()->AmmoInClip() || weapon.GetEntity()->AmmoAvailable() ) {
			AI_ATTACK_HELD = true;
			weapon.GetEntity()->BeginAttack();
			if ( ( weapon_soulcube >= 0 ) && ( currentWeapon == weapon_soulcube ) ) {
				if ( hud ) {
					hud->HandleNamedEvent( "soulCubeNotReady" );
				}
				SelectWeapon( previousWeapon, false );
			}
		} else {
			NextBestWeapon();
		}
	}

	DismissWeaponHudMessages();
}

void idPlayer::DismissWeaponHudMessages() {
	if ( !hud ) return;
	if ( tipUp ) HideTip();
	if ( objectiveUp ) HideObjective();
}

/*
===============
idPlayer::CacheWeapons
===============
*/
void idPlayer::CacheWeapons( void ) {
	// "give weapons" sets every bit before filtering its equipment list.
	if ( !gameLocal.isMultiplayer && flashlightSlot >= 0 && ( inventory.weapons & ( 1 << flashlightSlot ) ) ) {
		GiveArmorFlashlight();
	}
	idStr	weap;
	int		w;

	// check if we have any weapons
	if ( !inventory.weapons ) {
		return;
	}

	for( w = 0; w < MAX_WEAPONS; w++ ) {
		if ( inventory.weapons & ( 1 << w ) ) {
			weap = spawnArgs.GetString( va( "def_weapon%d", w ) );
			if ( weap != "" ) {
				idWeapon::CacheWeapon( weap );
			} else {
				inventory.weapons &= ~( 1 << w );
			}
		}
	}
}

/*
===============
idPlayer::Give
===============
*/
static int RecyclingAirDeadline( int air, int capacity ) {
	return gameLocal.time + int( static_cast<int64_t>( air ) * RECYCLING_GAS_AIR_MS / Max( 1, capacity ) );
}

bool idPlayer::Give( const char *statname, const char *value ) {
	int amount;

	if ( AI_DEAD ) {
		return false;
	}

	if ( !idStr::Icmp( statname, "health" ) ) {
		if ( health >= inventory.maxHealth ) {
			return false;
		}
		amount = atoi( value );
		if ( amount ) {
			health += amount;
			if ( health > inventory.maxHealth ) {
				health = inventory.maxHealth;
			}
			if ( hud ) {
				hud->HandleNamedEvent( "healthPulse" );
			}
		}

	} else if ( !idStr::Icmp( statname, "stamina" ) ) {
		const float limit = gameLocal.isMultiplayer ? 100.0f : StaminaCapacity();
		if ( stamina >= limit ) {
			return false;
		}
		stamina = Min( limit, stamina + static_cast<float>( atof( value ) ) );

	} else if ( !idStr::Icmp( statname, "heartRate" ) ) {
		heartRate += atoi( value );
		if ( heartRate > MAX_HEARTRATE ) {
			heartRate = MAX_HEARTRATE;
		}

	} else if ( !idStr::Icmp( statname, "air" ) ) {
		if ( airTics >= pm_airTics.GetInteger() ) {
			return false;
		}
		airTics += atoi( value ) / 100.0 * pm_airTics.GetInteger();
		if ( airTics > pm_airTics.GetInteger() ) {
			airTics = pm_airTics.GetInteger();
		}
		if ( spawnArgs.FindKey( recyclingAirUntil ) ) {
			spawnArgs.SetInt( recyclingAirUntil, RecyclingAirDeadline( airTics, pm_airTics.GetInteger() ) );
		}
	} else {
		return inventory.Give( this, spawnArgs, statname, value, &idealWeapon, true );
	}
	return true;
}


/*
===============
idPlayer::GiveHealthPool

adds health to the player health pool
===============
*/
void idPlayer::GiveHealthPool( float amt ) {
	if ( gameLocal.IsReaper() ) return;

	if ( AI_DEAD ) {
		return;
	}

	if ( health > 0 ) {
		healthPool += amt;
		if ( healthPool > inventory.maxHealth - health ) {
			healthPool = inventory.maxHealth - health;
		}
		nextHealthPulse = gameLocal.time;
	}
}

int idPlayer::WeaponClipCapacity( const idDict &definition ) const {
	const int standard = definition.GetInt( "clipSize" );
	// Previously generated local packs still specify a 300-round drum.
	if ( !idStr::Icmp( definition.GetString( "classname" ), "weapon_chaingun" ) ) {
		if ( !gameLocal.isMultiplayer ) return 0;
		if ( definition.FindKey( "clipSizeMP" ) ) return definition.GetInt( "clipSizeMP" );
	}
	if ( definition.FindKey( "moduleClipSize" ) && HasWeaponModule( definition.GetString( "moduleOwnerKey" ) ) ) {
		return definition.GetInt( "moduleClipSize" );
	}
	return standard;
}

const idDeclSkin *idPlayer::ArmourGloves() const {
	return gloveViewSkin && spawnArgs.GetBool( "reprisal_armour_gloves" ) ? gloveViewSkin : NULL;
}

void idPlayer::UpdateArmourGloves( void ) {
	if ( gameLocal.isMultiplayer ) return;

	// Old saves and level grants can arrive with armour but no pickup event.
	bool wear = spawnArgs.GetBool( "reprisal_armour_gloves" );
	if ( inventory.armor > 0 && !wear ) {
		wear = true;
		spawnArgs.SetBool( "reprisal_armour_gloves", true );
	}

	// Leave the player's normal and power-up skins alone.
	const idDeclSkin *desired = wear ? gloveBodySkin : NULL;
	if ( renderEntity.handSkin == desired ) return;
	renderEntity.handSkin = desired;
	BecomeActive( TH_UPDATEVISUALS );
}

bool idPlayer::HasWeaponModule( const char *ownershipKey ) const {
	return (!gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP) && *ownershipKey && spawnArgs.GetBool( ownershipKey );
}

/*
===============
idPlayer::GiveItem

Returns false if the item shouldn't be picked up
===============
*/
idStr idPlayer::CoopProfileKey() {
	const idDict *info = GetUserInfo();
	const char *token = info->GetString( "ui_coopProfile" );
	bool valid = strlen( token ) == 32;
	for ( const char *c = token; valid && *c; ++c ) {
		valid = ( *c >= '0' && *c <= '9' ) || ( *c >= 'a' && *c <= 'f' );
	}
	return valid ? idStr( token ) : idStr( va( "name:%s", info->GetString( "ui_name", "Player" ) ) );
}

bool idPlayer::GiveItem( idItem *item ) {
	const bool barrel = item->spawnArgs.GetBool( "remake_pistol_impact" );
	const bool magazine = item->spawnArgs.GetBool( "reprisal_smg_magazine" );
	const char *lamp = item->spawnArgs.GetString( "reprisal_lamp_owner" );
	const char *owned = item->spawnArgs.GetString( "module_owner", lamp );
	if ( barrel || magazine || *owned ) {
		if ( !*owned ) owned = barrel ? PISTOL_MODULE_OWNED : SMG_MAGAZINE_OWNED;
		if ( (gameLocal.isMultiplayer && (gameLocal.gameType!=GAME_COOP || !gameLocal.isServer)) || health <= 0 || HasWeaponModule( owned ) ) return false;
		spawnArgs.SetBool( owned, true );
		if ( objectiveSystemOpen ) UpdatePDAModules();
		if ( magazine && weapon.GetEntity() ) weapon.GetEntity()->RefreshMagazineCapacity();
		if ( magazine && dualWeapon.GetEntity() ) dualWeapon.GetEntity()->RefreshMagazineCapacity();
		const char *target = item->spawnArgs.GetString( "module_weapon", "weapon_pistol" );
		const int slot = !idStr::Icmp( owned, SHIELD_COIL_OWNER ) ? ( HasSecurityShieldEquipped() ? currentWeapon : -1 ) : SlotForWeapon( target );
		if ( slot >= 0 && ( inventory.weapons & ( 1 << slot ) ) && weaponEnabled &&
		     !gameLocal.inCinematic && !gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) {
			if ( currentWeapon == slot && idealWeapon == slot ) {
				spawnArgs.SetInt( "reprisal_module_redraw", slot );
			} else {
				idealWeapon = slot;
				UpdateHudWeapon();
			}
		}
		inventory.weaponPulse = true;
		inventory.AddPickupName( item->spawnArgs.GetString( "inv_name" ), item->spawnArgs.GetString( "inv_icon" ) );
		return true;
	}
	if ( (!gameLocal.isMultiplayer || (gameLocal.isServer && gameLocal.gameType==GAME_COOP)) && !idStr::Icmp( item->GetEntityDefName(), "moveable_item_shield" ) ) {
		if ( ownsSecurityShield || health <= 0 ) { return false; }
		ownsSecurityShield = true;
		spawnArgs.SetBool( "has_zsec_shield", true );
		inventory.weaponPulse = true;
		inventory.AddPickupName( UAC_SHIELD_NAME, item->spawnArgs.GetString( "inv_icon" ) );
		return true;
	}
	int					i;
	const idKeyValue	*arg;
	idDict				attr;
	bool				gave;
	int					numPickup;

	if ( gameLocal.isMultiplayer && spectating ) {
		return false;
	}

	item->GetAttributes( attr );
	const char *givenWeapon = item->spawnArgs.GetString( "inv_weapon" );
	const int slot = *givenWeapon ? SlotForWeapon( givenWeapon ) : -1;
	const bool firstWeapon = slot >= 0 && !( inventory.weapons & (1 << slot) );
	const bool duplicateCoopWeapon = gameLocal.gameType == GAME_COOP && slot >= 0 && !firstWeapon;
	const bool scaleAmmo = !gameLocal.isMultiplayer && CampaignHordes::IsCampaignMap();
	gave = false;
	numPickup = inventory.pickupItemNames.Num();
	for( i = 0; i < attr.GetNumKeyVals(); i++ ) {
		arg = attr.GetKeyVal( i );
		if ( duplicateCoopWeapon && arg->GetKey().IcmpPrefix( "ammo_" ) ) {
			continue;
		}
		const char *value = arg->GetValue();
		if ( scaleAmmo && !arg->GetKey().IcmpPrefix( "ammo_" ) && arg->GetKey().Icmp( "ammo_souls" ) ) {
			const int rate=cvarSystem->GetCVarInteger("g_campaignStyle")==1 && !CampaignSkill::OneLife(g_skill.GetInteger())?
				cvarSystem->GetCVarInteger("g_campaignAmmo"):0;
			const int raw=atoi(value);
			value = va("%d",rate && raw>0 ? int(idMath::ClampFloat(1,1000000000.f,float((static_cast<long long>(raw)*rate+50)/100))) : CampaignSkill::PickupAmount(g_skill.GetInteger(),raw));
		}
		// Give custom pickups their own label without renaming the shared ammo pool.
		const bool labelledAmmo = !arg->GetKey().IcmpPrefix( "ammo_" ) && item->spawnArgs.GetBool( "reprisal_ammo_label" );
		if ( labelledAmmo ? ( !AI_DEAD && inventory.Give( this, item->spawnArgs, arg->GetKey(), value, &idealWeapon, true ) ) :
		                   Give( arg->GetKey(), value ) ) {
			gave = true;
		}
	}

	if ( duplicateCoopWeapon && !attr.MatchPrefix( "ammo_" ) && health > 0 &&
		!gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) {
		const idDict *definition = gameLocal.FindEntityDefDict( givenWeapon, false );
		if ( definition && definition->GetInt( "clipSize" ) > 0 ) {
			const char *ammo = definition->GetString( "ammoType" );
			if ( *ammo ) {
				gave |= Give( ammo, definition->GetString( "clipSize" ) );
			}
		}
	}

	const bool coopFirstPair = gameLocal.isServer && gameLocal.gameType == GAME_COOP && firstWeapon && gave;
	// A weapon from the starting loadout becomes a pair with the next pickup, as in the campaign.
	const bool coopNextPair = gameLocal.isServer && duplicateCoopWeapon;
	if ( ( ( !gameLocal.isMultiplayer && !firstWeapon ) || coopFirstPair || coopNextPair ) && health > 0 && SupportsOffhandItem( slot ) &&
	     (inventory.weapons & (1 << slot)) && !(dualOwned & (1 << slot)) &&
	     !gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) {
		dualOwned |= 1 << slot;
		spawnArgs.SetInt( "reprisal_dual_owned", dualOwned );
		if ( !coopFirstPair ) {
			const idLangDict *lang = common->GetLanguageDict();
			inventory.AddPickupName( va( lang->GetString( "#str_92909" ), lang->GetGuiString( item->spawnArgs.GetString( "inv_name", givenWeapon ) ) ), item->spawnArgs.GetString( "inv_icon" ) );
		}
		gave = true;
	}
	arg = item->spawnArgs.MatchPrefix( "inv_weapon", NULL );
	if ( arg && hud ) {
		// We need to update the weapon hud manually, but not
		// the armor/ammo/health because they are updated every
		// frame no matter what
		UpdateHudWeapon( false );
		hud->HandleNamedEvent( "weaponPulse" );
	}

	// display the pickup feedback on the hud
	if ( gave && ( numPickup == inventory.pickupItemNames.Num() ) ) {
		inventory.AddPickupName( item->spawnArgs.GetString( "inv_name" ), item->spawnArgs.GetString( "inv_icon" ) );
	}

	return gave;
}

/*
===============
idPlayer::PowerUpModifier
===============
*/
float idPlayer::PowerUpModifier( int type ) {
	float mod = 1.0f;

	if ( PowerUpActive( BERSERK ) ) {
		switch( type ) {
			case SPEED: {
				mod *= 1.7f;
				break;
			}
			case PROJECTILE_DAMAGE: {
				mod *= 2.0f;
				break;
			}
			case MELEE_DAMAGE: {
				mod *= 30.0f;
				break;
			}
			case MELEE_DISTANCE: {
				mod *= 2.0f;
				break;
			}
		}
	}

	if ( gameLocal.isMultiplayer && !gameLocal.isClient ) {
		if ( PowerUpActive( MEGAHEALTH ) ) {
			if ( healthPool <= 0 ) {
				GiveHealthPool( 100 );
			}
		} else if (!gameLocal.mpGame.IsGametypeCoopBased()) {
			healthPool = 0;
		}
	}

	return mod;
}

/*
===============
idPlayer::PowerUpActive
===============
*/
bool idPlayer::PowerUpActive( int powerup ) const {
	return ( inventory.powerups & ( 1 << powerup ) ) != 0;
}

/*
===============
idPlayer::GivePowerUp
===============
*/
bool idPlayer::GivePowerUp( int powerup, int time ) {
	const char *sound;
	const char *skin;

	if ( powerup >= 0 && powerup < MAX_POWERUPS ) {

		if ( gameLocal.isServer ) {
			idBitMsg	msg;
			byte		msgBuf[MAX_EVENT_PARAM_SIZE];

			msg.Init( msgBuf, sizeof( msgBuf ) );
			msg.WriteShort( powerup );
			msg.WriteBits( 1, 1 );
			ServerSendEvent( EVENT_POWERUP, &msg, false, -1 );
		}

		if ( powerup != MEGAHEALTH ) {
			inventory.GivePowerUp( this, powerup, time );
		}

		const idDeclEntityDef *def = NULL;

		switch( powerup ) {
			case BERSERK: {
				if ( spawnArgs.GetString( "snd_berserk_third", "", &sound ) ) {
					StartSoundShader( declManager->FindSound( sound ), SND_CHANNEL_DEMONIC, 0, false, NULL );
				}
				if ( baseSkinName.Length() ) {
					powerUpSkin = declManager->FindSkin( baseSkinName + "_berserk" );
				}
				if ( !gameLocal.isClient ) {
					idealWeapon = 0;
				}
				break;
			}
			case INVISIBILITY: {
				spawnArgs.GetString( "skin_invisibility", "", &skin );
				powerUpSkin = declManager->FindSkin( skin );
				// remove any decals from the model
				if ( modelDefHandle != -1 ) {
					gameRenderWorld->RemoveDecals( modelDefHandle );
				}
				if ( weapon.GetEntity() ) {
					weapon.GetEntity()->UpdateSkin();
				}
				if ( spawnArgs.GetString( "snd_invisibility", "", &sound ) ) {
					StartSoundShader( declManager->FindSound( sound ), SND_CHANNEL_ANY, 0, false, NULL );
				}
				break;
			}
			case ADRENALINE: {
				stamina = gameLocal.isMultiplayer ? 100.0f : StaminaCapacity();
				break;
			 }
			case MEGAHEALTH: {
				if ( spawnArgs.GetString( "snd_megahealth", "", &sound ) ) {
					StartSoundShader( declManager->FindSound( sound ), SND_CHANNEL_ANY, 0, false, NULL );
				}
				def = gameLocal.FindEntityDef( "powerup_megahealth", false );
				if ( def ) {
					if ( !gameLocal.IsReaper() ) health = def->dict.GetInt( "inv_health" );
				}
				break;
			 }
		}

		if ( hud ) {
			hud->HandleNamedEvent( "itemPickup" );
		}

		return true;
	} else {
		gameLocal.Warning( "Player given power up %i\n which is out of range", powerup );
	}
	return false;
}

/*
==============
idPlayer::ClearPowerup
==============
*/
void idPlayer::ClearPowerup( int i ) {

	if ( gameLocal.isServer ) {
		idBitMsg	msg;
		byte		msgBuf[MAX_EVENT_PARAM_SIZE];

		msg.Init( msgBuf, sizeof( msgBuf ) );
		msg.WriteShort( i );
		msg.WriteBits( 0, 1 );
		ServerSendEvent( EVENT_POWERUP, &msg, false, -1 );
	}

	powerUpSkin = NULL;
	inventory.powerups &= ~( 1 << i );
	inventory.powerupEndTime[ i ] = 0;
	switch( i ) {
		case BERSERK: {
			StopSound( SND_CHANNEL_DEMONIC, false );
			break;
		}
		case INVISIBILITY: {
			if ( weapon.GetEntity() ) {
				weapon.GetEntity()->UpdateSkin();
			}
			break;
		}
	}
}

/*
==============
idPlayer::UpdatePowerUps
==============
*/
void idPlayer::UpdatePowerUps( void ) {
	int i;

	if ( !gameLocal.isClient ) {
		for ( i = 0; i < MAX_POWERUPS; i++ ) {
			if ( PowerUpActive( i ) && inventory.powerupEndTime[i] <= gameLocal.time ) {
				ClearPowerup( i );
			}
		}
	}

	if ( health > 0 ) {
		if ( powerUpSkin ) {
			renderEntity.customSkin = powerUpSkin;
		} else {
			renderEntity.customSkin = skin;
		}
		MarineHelmet::Dress( *this );
	}

	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isClient) return;  //clients should never reach this point

	if ( healthPool && gameLocal.time > nextHealthPulse && !AI_DEAD && health > 0 ) {
		assert( !gameLocal.isClient );	// healthPool never be set on client
		int amt = ( healthPool > 5 ) ? 5 : healthPool;
		health += amt;
		if ( health > inventory.maxHealth ) {
			health = inventory.maxHealth;
			healthPool = 0;
		} else {
			healthPool -= amt;
		}
		nextHealthPulse = gameLocal.time + HEALTHPULSE_TIME;
		healthPulse = true;
	}
}

/*
===============
idPlayer::ClearPowerUps
===============
*/
void idPlayer::ClearPowerUps( void ) {
	int i;
	for ( i = 0; i < MAX_POWERUPS; i++ ) {
		if ( PowerUpActive( i ) ) {
			ClearPowerup( i );
		}
	}
	inventory.ClearPowerUps();
}

/*
===============
idPlayer::GiveInventoryItem
===============
*/
bool idPlayer::GiveInventoryItem( idDict *item ) {
	if ( gameLocal.isMultiplayer && spectating ) {
		return false;
	}
	if ( gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isClient) {
		return true;
	}
	inventory.items.Append( new idDict( *item ) );
	idItemInfo info;
	const char* itemName = item->GetString( "inv_name" );
	if ( idStr::Cmpn( itemName, STRTABLE_ID, STRTABLE_ID_LENGTH ) == 0 ) {
		info.name = common->GetLanguageDict()->GetString( itemName );
	} else {
		info.name = itemName;
	}
	info.icon = item->GetString( "inv_icon" );
	inventory.pickupItemNames.Append( info );
	if ( hud ) {
		hud->SetStateString( "itemicon", info.icon );
		hud->HandleNamedEvent( "invPickup" );
	}

	return true;
}

/*
==============
idPlayer::UpdateObjectiveInfo
==============
 */
void idPlayer::UpdateObjectiveInfo( void ) {
	if ( objectiveSystem == NULL ) {
		return;
	}
	objectiveSystem->SetStateString( "objective1", "" );
	objectiveSystem->SetStateString( "objective2", "" );
	objectiveSystem->SetStateString( "objective3", "" );
	for ( int i = 0; i < inventory.objectiveNames.Num(); i++ ) {
		objectiveSystem->SetStateString( va( "objective%i", i+1 ), "1" );
		objectiveSystem->SetStateString( va( "objectivetitle%i", i+1 ), inventory.objectiveNames[i].title.c_str() );
		objectiveSystem->SetStateString( va( "objectivetext%i", i+1 ), inventory.objectiveNames[i].text.c_str() );
		objectiveSystem->SetStateString( va( "objectiveshot%i", i+1 ), inventory.objectiveNames[i].screenshot.c_str() );
	}
	objectiveSystem->StateChanged( gameLocal.time );
}

/*
===============
idPlayer::GiveObjective
===============
*/
void idPlayer::GiveObjective( const char *title, const char *text, const char *screenshot ) {
	idObjectiveInfo info;
	info.title = title;
	info.text = text;
	info.screenshot = screenshot;
	bool known = false;
	for ( int i = 0; gameLocal.gameType == GAME_COOP && i < inventory.objectiveNames.Num(); i++ ) {
		known |= idStr::Icmp( inventory.objectiveNames[i].title, title ) == 0;
	}
	if ( !known ) inventory.objectiveNames.Append( info );
	if ( gameLocal.gameType == GAME_COOP && objectiveSystemOpen ) UpdateObjectiveInfo();
	ShowObjective( "newObjective" );
	
}

/*
===============
idPlayer::CompleteObjective
===============
*/
void idPlayer::CompleteObjective( const char *title ) {
	int c = inventory.objectiveNames.Num();
	for ( int i = 0;  i < c; i++ ) {
		if ( idStr::Icmp(inventory.objectiveNames[i].title, title) == 0 ) {
			inventory.objectiveNames.RemoveIndex( i );
			break;
		}
	}
	if ( gameLocal.gameType == GAME_COOP && objectiveSystemOpen ) UpdateObjectiveInfo();
	ShowObjective( "newObjectiveComplete" );

	
}

/*
===============
idPlayer::ReplayCoopPanels

Repeat earlier clicks on this map's panels, so that a new client sees them as the others do.
===============
*/
void idPlayer::ReplayCoopPanels( const idDict &records ) {
	if ( coopPanelsReplayed ) return;
	coopPanelsReplayed = true;
	for ( const idKeyValue *kv = records.MatchPrefix( "gui:" ); kv; kv = records.MatchPrefix( "gui:", kv ) ) {
		int index = -1, slot = 0;
		if ( sscanf( kv->GetKey(), "gui:%d:%d", &index, &slot ) != 2 || index < 0 || index >= MAX_GENTITIES || slot < 1 || slot > 3 ) continue;
		idEntity *ent = gameLocal.entities[index];
		renderEntity_t *model = ent && ent->isMapEntity ? ent->GetRenderEntity() : NULL;
		idUserInterface *gui = model ? model->gui[slot - 1] : NULL;
		if ( !gui || !gui->IsInteractive() ) continue;
		int x, y, used;
		for ( const char *at = kv->GetValue(); sscanf( at, "%d,%d %n", &x, &y, &used ) == 2; at += used ) {
			gui->SetCursor( x, y );
			sysEvent_t ev = sys->GenerateMouseMoveEvent( 0, 0 );
			gui->HandleEvent( &ev, gameLocal.time );
			ev = sys->GenerateMouseButtonEvent( 1, true );
			gui->HandleEvent( &ev, gameLocal.time );
			ev = sys->GenerateMouseButtonEvent( 1, false );
			gui->HandleEvent( &ev, gameLocal.time );
		}
		ent->UpdateVisuals();
		if ( getenv( "COOP_CHECK" ) ) gameLocal.Printf( "COOP GUI replay %s %s\n", ent->GetName(), kv->GetValue().c_str() );
	}
}

/*
===============
idPlayer::ShowCoopPickup

Items are given on the server, which has no HUD. Repeat their HUD feedback for the local player.
===============
*/
void idPlayer::ShowCoopPickup( int newWeapons, bool healthUp, bool armor, bool ammo, bool weaponItem ) {
	healthPulse |= healthUp;
	inventory.armorPulse |= armor;
	inventory.ammoPulse |= ammo;
	inventory.weaponPulse |= weaponItem;
	for ( int i = 0; hud && i < MAX_WEAPONS; ++i ) {
		if ( !( newWeapons & ( 1 << i ) ) ) continue;
		hud->SetStateInt( "newWeapon", i );
		hud->HandleNamedEvent( "newWeapon" );
		break;
	}
}

/*
===============
idPlayer::ReceiveCoopRecords

The server repeats the shared PDA contents to everyone, including late joiners and restored games.
===============
*/
void idPlayer::ReceiveCoopRecords( const idDict &records ) {
	for ( int i = 0; i < records.GetNumKeyVals(); ++i ) {
		const idKeyValue *kv = records.GetKeyVal( i );
		const char *entry = kv->GetKey();
		if ( !idStr::Icmpn( entry, "pda:", 4 ) ) {
			// Records arrive sorted. The first one must still be the player's own.
			if ( !inventory.pdas.Num() ) inventory.pdas.Append( "personal" );
			inventory.pdas.AddUnique( entry + 4 );
		} else if ( !idStr::Icmpn( entry, "video:", 6 ) ) {
			inventory.videos.AddUnique( entry + 6 );
		} else if ( !idStr::Icmpn( entry, "objective:", 10 ) ) {
			const idEntity *ent = gameLocal.FindEntity( entry + 10 );
			if ( !ent ) continue;
			const char *title = ent->spawnArgs.GetString( "objectivetitle" );
			bool known = false;
			for ( int j = 0; j < inventory.objectiveNames.Num(); ++j ) known |= idStr::Icmp( inventory.objectiveNames[j].title, title ) == 0;
			if ( known ) continue;
			idObjectiveInfo info;
			info.title = title;
			info.text = ent->spawnArgs.GetString( "objectivetext" );
			info.screenshot = gameLocal.GetMapName();
			info.screenshot.StripFileExtension();
			info.screenshot += "/";
			info.screenshot += ent->spawnArgs.GetString( "screenshot" );
			info.screenshot.SetFileExtension( ".tga" );
			inventory.objectiveNames.Append( info );
			for ( int j = 0; j < gameLocal.num_entities; ++j ) {
				idEntity *done = gameLocal.entities[j];
				if ( done && done->IsType( idObjectiveComplete::Type ) && !idStr::Icmp( title, done->spawnArgs.GetString( "objectivetitle" ) ) ) {
					done->spawnArgs.SetBool( "objEnabled", true );
				}
			}
		} else if ( !idStr::Icmp( entry, "primary" ) && objectiveSystem ) {
			objectiveSystem->SetStateString( "missionobjective", kv->GetValue() );
		}
	}
	// Messages belong to the first record, which has to exist by now.
	for ( int i = 0; i < records.GetNumKeyVals(); ++i ) {
		const char *entry = records.GetKeyVal( i )->GetKey();
		if ( idStr::Icmpn( entry, "email:", 6 ) || inventory.emails.FindIndex( entry + 6 ) >= 0 ) continue;
		inventory.emails.Append( entry + 6 );
		if ( GetPDA() ) GetPDA()->AddEmail( entry + 6 );
	}
	if ( objectiveSystemOpen ) UpdateObjectiveInfo();
}

/*
===============
idPlayer::GiveVideo
===============
*/
void idPlayer::GiveVideo( const char *videoName, idDict *item ) {
	if ( videoName == NULL || *videoName == 0 ) {
		return;
	}


	inventory.videos.AddUnique( videoName );

	if ( item ) {
		idItemInfo info;
		info.name = item->GetString( "inv_name" );
		info.icon = item->GetString( "inv_icon" );
		inventory.pickupItemNames.Append( info );
	}
	if ( hud ) {
		hud->HandleNamedEvent( "videoPickup" );
	}

	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isClient) {
		gameLocal.CS_SavePersistentPlayerInfo(); //maybe save data every random betwen 5 and 10 frames instead per every single frame.
	}
}

/*
===============
idPlayer::GiveSecurity
===============
*/
void idPlayer::GiveSecurity( const char *security ) {

	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isClient) {
		return CS_GiveSecurity(security);
	}

	GetPDA()->SetSecurity( security );
	if ( hud ) {
		hud->SetStateString( "pda_security", "1" );
		hud->HandleNamedEvent( "securityPickup" );
	}
}

/*
===============
idPlayer::GiveEmail
===============
*/
void idPlayer::GiveEmail( const char *emailName ) {

	if ( emailName == NULL || *emailName == 0 ) {
		return;
	}

	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isClient) {
		return CS_GiveEmail(emailName);
	}

	inventory.emails.AddUnique( emailName );

	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		return; //disable this in  coop
	}

	GetPDA()->AddEmail( emailName );

	if ( hud ) {
		hud->HandleNamedEvent( "emailPickup" );
	}
}

/*
===============
idPlayer::GivePDA
===============
*/
void idPlayer::GivePDA( const char *pdaName, idDict *item)
{
	if ( gameLocal.isMultiplayer && (spectating || gameLocal.isClient) ) {
		if (gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased()) {
			return CS_GivePDA(pdaName, item);
		}
		return;
	}

	if ( item ) {
		inventory.pdaSecurity.AddUnique( item->GetString( "inv_name" ) );
		if (gameLocal.mpGame.IsGametypeCoopBased()) {
			idPlayer* p;
			cmdSystem->BufferCommandText( CMD_EXEC_NOW, va( "say '%s^0' picked up PDA: %s!\n", gameLocal.userInfo[ this->entityNumber ].GetString( "ui_name" ), item->GetString( "inv_name" ) ) );
			gameLocal.SaveGlobalInventory(item);
			for (int j=0; j < gameLocal.numClients; j++) {
				if (!gameLocal.entities[j]) {
					continue;
				}

				p = static_cast<idPlayer*>(gameLocal.entities[j]);

				if (!p || p->spectating || (p->entityNumber == this->entityNumber)) {
					continue;
				}
				
				p->inventory.pdaSecurity.AddUnique( item->GetString( "inv_name" ) );
			}
		}
	}

	//if (gameLocal.mpGame.IsGametypeCoopBased()) {
	//	return; //No PDAs in Coop yet
	//}

	if ( pdaName == NULL || *pdaName == 0 ) {
		pdaName = "personal";
	}

	const idDeclPDA *pda = static_cast< const idDeclPDA* >( declManager->FindType( DECL_PDA, pdaName ) );

	// The first record is always the player's own. A game started on a later map skips that pickup.
	if ( gameLocal.gameType == GAME_COOP && !inventory.pdas.Num() ) inventory.pdas.Append( "personal" );
	inventory.pdas.AddUnique( pdaName );

	// Copy any videos over
	for ( int i = 0; i < pda->GetNumVideos(); i++ ) {
		const idDeclVideo *video = pda->GetVideoByIndex( i );
		if ( video ) {
			inventory.videos.AddUnique( video->GetName() );
		}
	}

	// This is kind of a hack, but it works nicely
	// We don't want to display the 'you got a new pda' message during a map load
	if ( gameLocal.GetFrameNum() > 10 ) {
		if ( pda && hud ) {
			idStr pdaName = pda->GetPdaName();
			pdaName.RemoveColors();
			hud->SetStateString( "pda", "1" );
			hud->SetStateString( "pda_text", pdaName );
			const char *sec = pda->GetSecurity();
			hud->SetStateString( "pda_security", ( sec && *sec ) ? "1" : "0" );
			hud->HandleNamedEvent( "pdaPickup" );
		}

		if ( inventory.pdas.Num() == 1 && gameLocal.localClientNum == entityNumber) {
			GetPDA()->RemoveAddedEmailsAndVideos();
			if ( !objectiveSystemOpen ) {
				TogglePDA();
			}
			if (objectiveSystem) { //fix bug in coop
				objectiveSystem->HandleNamedEvent( "showPDATip" );
			}
			//ShowTip( spawnArgs.GetString( "text_infoTitle" ), spawnArgs.GetString( "text_firstPDA" ), true );
		}

		if ( inventory.pdas.Num() > 1 && pda->GetNumVideos() > 0 && hud ) {
			hud->HandleNamedEvent( "videoPickup" );
		}
	}
}

/*
===============
idPlayer::FindInventoryItem
===============
*/
idDict *idPlayer::FindInventoryItem( const char *name ) {
	for ( int i = 0; i < inventory.items.Num(); i++ ) {
		const char *iname = inventory.items[i]->GetString( "inv_name" );
		if ( iname && *iname ) {
			if ( idStr::Icmp( name, iname ) == 0 ) {
				return inventory.items[i];
			}
		}
	}
	return NULL;
}

/*
===============
idPlayer::RemoveInventoryItem
===============
*/
void idPlayer::RemoveInventoryItem( const char *name ) {
	idDict *item = FindInventoryItem(name);
	if ( item ) {
		RemoveInventoryItem( item );
	}
}

/*
===============
idPlayer::RemoveInventoryItem
===============
*/
void idPlayer::RemoveInventoryItem( idDict *item ) {
	inventory.items.Remove( item );
	delete item;
}

/*
===============
idPlayer::GiveItem
===============
*/
void idPlayer::GiveItem( const char *itemname ) {
	idDict args;

	args.Set( "classname", itemname );
	args.Set( "owner", name.c_str() );
	gameLocal.SpawnEntityDef( args );
	if ( hud ) {
		hud->HandleNamedEvent( "itemPickup" );
	}
}

/*
==================
idPlayer::SlotForWeapon
==================
*/
int idPlayer::SlotForWeapon( const char *weaponName ) const {
	int i;

	for( i = 0; i < MAX_WEAPONS; i++ ) {
		const char *weap = spawnArgs.GetString( va( "def_weapon%d", i ) );
		if ( !idStr::Cmp( weap, weaponName ) ) {
			return i;
		}
	}

	// not found
	return -1;
}

/*
===============
idPlayer::Reload
===============
*/
void idPlayer::Reload( void ) {
	if ( quickStart >= 0 ) { return; }
	if ( gameLocal.isClient ) {
		return;
	}

	if ( spectating || gameLocal.inCinematic || influenceActive ) {
		return;
	}

	if ( weapon.GetEntity() && weapon.GetEntity()->IsLinked() ) {
		if ( DualWielding() ) StartDualReload();
		else weapon.GetEntity()->Reload();
	}
}

/*
===============
idPlayer::NextBestWeapon
===============
*/
void idPlayer::NextBestWeapon( void ) {
	const char *weap;
	int w = MAX_WEAPONS;

	if ( gameLocal.isClient || !weaponEnabled ) {
		return;
	}

	while ( w > 0 ) {
		w--;
		if ( !gameLocal.isMultiplayer && w == weapon_soulcube ) continue;
		weap = spawnArgs.GetString( va( "def_weapon%d", w ) );
		if ( !weap[ 0 ] || ( ( inventory.weapons & ( 1 << w ) ) == 0 ) || !HasAmmoForSelection( weap ) ) {
			continue;
		}
		if ( !spawnArgs.GetBool( va( "weapon%d_best", w ) ) ) {
			continue;
		}
		break;
	}
	idealWeapon = w;
	weaponSwitchTime = gameLocal.time + WEAPON_SWITCH_DELAY;
	UpdateHudWeapon();
}

/*
===============
idPlayer::NextWeapon
===============
*/
void idPlayer::NextWeapon( void ) {
	const char *weap;
	int w;

	if ( !weaponEnabled || spectating || hiddenWeapon || gameLocal.inCinematic || gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) || health < 0 ) {
		return;
	}

	if ( gameLocal.isClient ) {
		return;
	}

	// check if we have any weapons
	if ( !inventory.weapons ) {
		return;
	}

	w = idealWeapon;
	for ( int attempts = 0; attempts < MAX_WEAPONS; ++attempts ) {
		w++;
		if ( w >= MAX_WEAPONS ) {
			w = 0;
		}
		weap = spawnArgs.GetString( va( "def_weapon%d", w ) );
		if ( ( !gameLocal.isMultiplayer && w == weapon_soulcube ) || !spawnArgs.GetBool( va( "weapon%d_cycle", w ) ) ) {
			continue;
		}
		if ( !weap[ 0 ] ) {
			continue;
		}
		if ( ( inventory.weapons & ( 1 << w ) ) == 0 ) {
			continue;
		}
		if ( !HasAmmoForSelection( weap ) ) continue;
		if ( w != currentWeapon && w != idealWeapon ) {
			idealWeapon = w;
			weaponSwitchTime = gameLocal.time + WEAPON_SWITCH_DELAY;
			UpdateHudWeapon();
		}
		return;
	}
}

/*
===============
idPlayer::PrevWeapon
===============
*/
void idPlayer::PrevWeapon( void ) {
	const char *weap;
	int w;

	if ( !weaponEnabled || spectating || hiddenWeapon || gameLocal.inCinematic || gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) || health < 0 ) {
		return;
	}

	if ( gameLocal.isClient ) {
		return;
	}

	// check if we have any weapons
	if ( !inventory.weapons ) {
		return;
	}

	w = idealWeapon;
	for ( int attempts = 0; attempts < MAX_WEAPONS; ++attempts ) {
		w--;
		if ( w < 0 ) {
			w = MAX_WEAPONS - 1;
		}
		weap = spawnArgs.GetString( va( "def_weapon%d", w ) );
		if ( ( !gameLocal.isMultiplayer && w == weapon_soulcube ) || !spawnArgs.GetBool( va( "weapon%d_cycle", w ) ) ) {
			continue;
		}
		if ( !weap[ 0 ] ) {
			continue;
		}
		if ( ( inventory.weapons & ( 1 << w ) ) == 0 ) {
			continue;
		}
		if ( !HasAmmoForSelection( weap ) ) continue;
		if ( w != currentWeapon && w != idealWeapon ) {
			idealWeapon = w;
			weaponSwitchTime = gameLocal.time + WEAPON_SWITCH_DELAY;
			UpdateHudWeapon();
		}
		return;
	}
}

/*
===============
idPlayer::SelectWeapon
===============
*/
void idPlayer::SelectWeapon( int num, bool force ) {
	const char *weap;

	if ( !weaponEnabled || spectating || gameLocal.inCinematic || health < 0 ) {
		return;
	}

	if ( ( num < 0 ) || ( num >= MAX_WEAPONS ) || ( !gameLocal.isMultiplayer && mountedFlashlight && num == flashlightSlot ) ) {
		return;
	}

	if ( gameLocal.isClient && (!gameLocal.mpGame.IsGametypeCoopBased() || num != weapon_pda) ) {
		return;
	}

	if ( !gameLocal.isMultiplayer && num == weapon_soulcube ) {
		if ( !( inventory.weapons & ( 1 << num ) ) || !CanMelee() || focusGUIent || quickStart >= 0 ||
		     shieldReloadSlot >= 0 || gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) return;
		if ( CanPairSoulCube() ) {
			SetSoulCubeOffhand( !SoulCubeOffhandSelected() );
			return;
		}
		// With a two-handed weapon the same key selects the retail primary cube.
		if ( currentWeapon != idealWeapon || soulCubeProjectile.GetEntity() ) return;
	}

	if ( ( num != weapon_pda ) && gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) {
		num = weapon_fists;
		hiddenWeapon ^= 1;
		if ( hiddenWeapon && weapon.GetEntity() ) {
			weapon.GetEntity()->LowerWeapon();
		} else {
			weapon.GetEntity()->RaiseWeapon();
		}
	}

	weap = spawnArgs.GetString( va( "def_weapon%d", num ) );
	if ( !weap[ 0 ] ) {
		gameLocal.Printf( "Invalid weapon\n" );
		return;
	}

	if ( force || ( inventory.weapons & ( 1 << num ) ) ) {
		if ( !HasAmmoForSelection( weap ) && !spawnArgs.GetBool( va( "weapon%d_allowempty", num ) ) ) {
			return;
		}
		if ( ( previousWeapon >= 0 ) && ( gameLocal.isMultiplayer || previousWeapon != weapon_soulcube ) && ( idealWeapon == num ) && ( spawnArgs.GetBool( va( "weapon%d_toggle", num ) ) ) ) {
			weap = spawnArgs.GetString( va( "def_weapon%d", previousWeapon ) );
			if ( !HasAmmoForSelection( weap ) && !spawnArgs.GetBool( va( "weapon%d_allowempty", previousWeapon ) ) ) {
				return;
			}
			idealWeapon = previousWeapon;
		} else if ( ( weapon_pda >= 0 ) && ( num == weapon_pda ) && ( inventory.pdas.Num() == 0 ) ) {
			ShowTip( spawnArgs.GetString( "text_infoTitle" ), spawnArgs.GetString( "text_noPDA" ), true );
			return;
		} else {
			idealWeapon = num;
		}
		UpdateHudWeapon();
	}
	if ( num == weapon_pda ) {
		gameLocal.DebugPrintf("[DEBUG] pda weapon selected\n");
	}
}

/*
=================
idPlayer::DropWeapon
=================
*/
void idPlayer::DropWeapon( bool died ) {
	idVec3 forward, up;
	int inclip, ammoavailable;

	assert( !gameLocal.isClient );

	if ( spectating || weaponGone || weapon.GetEntity() == NULL ) {
		return;
	}

	if ( ( !died && !weapon.GetEntity()->IsReady() ) || weapon.GetEntity()->IsReloading() ) {
		return;
	}
	// ammoavailable is how many shots we can fire
	// inclip is which amount is in clip right now
	ammoavailable = weapon.GetEntity()->AmmoAvailable();
	inclip = weapon.GetEntity()->AmmoInClip();

	// don't drop a grenade if we have none left
	if ( !idStr::Icmp( idWeapon::GetAmmoNameForNum( weapon.GetEntity()->GetAmmoType() ), "ammo_grenades" ) && ( ammoavailable - inclip <= 0 ) ) {
		return;
	}

	// expect an ammo setup that makes sense before doing any dropping
	// ammoavailable is -1 for infinite ammo, and weapons like chainsaw
	// a bad ammo config usually indicates a bad weapon state, so we should not drop
	// used to be an assertion check, but it still happens in edge cases
	if ( ( ammoavailable != -1 ) && ( ammoavailable - inclip < 0 ) ) {
		common->DPrintf( "idPlayer::DropWeapon: bad ammo setup\n" );
		return;
	}
	idEntity *item = NULL;
	if ( died ) {
		// ain't gonna throw you no weapon if I'm dead
		item = weapon.GetEntity()->DropItem( vec3_origin, 0, WEAPON_DROP_TIME, died );
	} else {
		viewAngles.ToVectors( &forward, NULL, &up );
		item = weapon.GetEntity()->DropItem( 250.0f * forward + 150.0f * up, 500, WEAPON_DROP_TIME, died );
	}
	if ( !item ) {
		return;
	}
	// set the appropriate ammo in the dropped object
	const idKeyValue * keyval = item->spawnArgs.MatchPrefix( "inv_ammo_" );
	if ( keyval ) {
		item->spawnArgs.SetInt( keyval->GetKey(), ammoavailable );
		idStr inclipKey = keyval->GetKey();
		inclipKey.Insert( "inclip_", 4 );
		item->spawnArgs.SetInt( inclipKey, inclip );
	}
	if ( !died ) {
		// remove from our local inventory completely
		inventory.Drop( spawnArgs, item->spawnArgs.GetString( "inv_weapon" ), -1 );
		weapon.GetEntity()->ResetAmmoClip();
		NextWeapon();
		weapon.GetEntity()->WeaponStolen();
		weaponGone = true;
	}
}

/*
=================
idPlayer::StealWeapon
steal the target player's current weapon
=================
*/
void idPlayer::StealWeapon( idPlayer *player ) {
	assert( !gameLocal.isClient );

	// make sure there's something to steal
	idWeapon *player_weapon = static_cast< idWeapon * >( player->weapon.GetEntity() );
	if ( !player_weapon || !player_weapon->CanDrop() || weaponGone ) {
		return;
	}
	// steal - we need to effectively force the other player to abandon his weapon
	int newweap = player->currentWeapon;
	if ( newweap == -1 ) {
		return;
	}
	// might be just dropped - check inventory
	if ( ! ( player->inventory.weapons & ( 1 << newweap ) ) ) {
		return;
	}
	const char *weapon_classname = spawnArgs.GetString( va( "def_weapon%d", newweap ) );
	assert( weapon_classname );
	int ammoavailable = player->weapon.GetEntity()->AmmoAvailable();
	int inclip = player->weapon.GetEntity()->AmmoInClip();
	if ( ( ammoavailable != -1 ) && ( ammoavailable - inclip < 0 ) ) {
		// see DropWeapon
		common->DPrintf( "idPlayer::StealWeapon: bad ammo setup\n" );
		// we still steal the weapon, so let's use the default ammo levels
		inclip = -1;
		const idDeclEntityDef *decl = gameLocal.FindEntityDef( weapon_classname );
		assert( decl );
		const idKeyValue *keypair = decl->dict.MatchPrefix( "inv_ammo_" );
		assert( keypair );
		ammoavailable = atoi( keypair->GetValue() );
	}

	player->weapon.GetEntity()->WeaponStolen();
	player->inventory.Drop( player->spawnArgs, NULL, newweap );
	player->SelectWeapon( weapon_fists, false );
	// in case the robbed player is firing rounds with a continuous fire weapon like the chaingun/plasma etc.
	// this will ensure the firing actually stops
	player->weaponGone = true;

	// give weapon, setup the ammo count
	Give( "weapon", weapon_classname );
	ammo_t ammo_i = player->inventory.AmmoIndexForWeaponClass( weapon_classname, NULL );
	idealWeapon = newweap;
	inventory.ammo[ ammo_i ] += ammoavailable;
	inventory.clip[ newweap ] = inclip;
}

/*
===============
idPlayer::ActiveGui
===============
*/
idUserInterface *idPlayer::ActiveGui( void ) {
	if ( objectiveSystemOpen ) {
		return objectiveSystem;
	}

	return focusUI;
}

// Only the pending presentation lives in the level save. Owning the upgrade is permanent.
void idPlayer::RedrawModuleWeapon( int slot ) {
	if ( slot == currentWeapon && slot == idealWeapon ) {
		idWeapon *right = weapon.GetEntity();
		idWeapon *left = DualWielding() ? dualWeapon.GetEntity() : NULL;
		if ( hiddenWeapon || ActiveGui() || focusCharacter || quickStart >= 0 || shieldGuard ||
		     !right->IsReady() || right->ReloadUsesOffhand() ||
		     ( DualWielding() && ( !left || !left->IsReady() || left->ReloadUsesOffhand() ||
		                           spawnArgs.GetInt( "reprisal_dual_reload" ) ) ) ) return;
		MaskDualTriggers();
		idWeapon *hands[] = { right, left };
		for ( idWeapon *gun : hands ) {
			if ( !gun ) continue;
			gun->CancelInspection();
			gun->EndAttack();
			gun->PutAway();
		}
	}
	spawnArgs.Delete( "reprisal_module_redraw" );
}

static bool IsGuardianOrb( const idEntity *part ) {
	return part && part->IsType( idAI::Type ) && part->GetBindMaster() &&
		   !idStr::Icmp( part->GetEntityDefName(), "monster_boss_guardian_spawner" );
}

// GetTraceEntity normally maps attachments to their owner. The Guardian's
// orb is itself a damageable actor and must keep its own lock and HUD marker.
static idEntity *RocketTraceTarget( const trace_t &hit ) {
	if ( hit.fraction >= 1.0f ) return NULL;
	idEntity *part = gameLocal.entities[hit.c.entityNum];
	if ( IsGuardianOrb( part ) ) {
		return part;
	}
	return gameLocal.GetTraceEntity( hit );
}

bool idPlayer::CanUseRocketLock() const {
	return currentWeapon >= 0 && currentWeapon == idealWeapon && weaponEnabled && !hiddenWeapon &&
	       health > 0 && !spectating && !gameLocal.inCinematic && !privateCameraView &&
	       !objectiveSystemOpen && HasWeaponModule( "reprisal_rocket_guidance_owned" ) &&
	       !idStr::Icmp( spawnArgs.GetString( va( "def_weapon%d", currentWeapon ) ), "weapon_rocketlauncher" );
}

idActor *idPlayer::RocketLockTarget() const {
	idEntityPtr<idEntity> ref;
	const int id = spawnArgs.GetInt( "reprisal_rocket_target" );
	if ( !id || !CanUseRocketLock() || !ref.SetSpawnId( id ) ) return NULL;
	idEntity *target = ref.GetEntity();
	if ( !target || !target->IsType( idAI::Type ) || target->IsHidden() || target->health <= 0 ) return NULL;
	idAI *actor = static_cast<idAI *>( target );
	return actor->team != team || actor->GetEnemy() == this ? actor : NULL;
}

void idPlayer::DrawRocketLockMarker( const renderView_t &view ) {
	idActor *target = RocketLockTarget();
	if ( !target ) return;

	// Use the same point the guided rocket seeks and the final unjittered camera used for this frame.
	const idVec3 point = target->GetPhysics()->GetAbsBounds().GetCenter();
	const idVec3 delta = point - view.vieworg;
	const float depth = delta * view.viewaxis[0];
	if ( depth <= 0.01f ) return;

	const float right = -( delta * view.viewaxis[1] ) / ( depth * idMath::Tan( DEG2RAD( view.fov_x * 0.5f ) ) );
	const float up = ( delta * view.viewaxis[2] ) / ( depth * idMath::Tan( DEG2RAD( view.fov_y * 0.5f ) ) );
	if ( idMath::Fabs( right ) >= 1.0f || idMath::Fabs( up ) >= 1.0f ) return;

	trace_t sight;
	gameLocal.clip.TracePoint( sight, view.vieworg, point, MASK_OPAQUE | CONTENTS_SOLID, this );
	if ( sight.fraction < 1.0f && RocketTraceTarget( sight ) != target ) return;

	if ( !rocketLockHud ) rocketLockHud = uiManager->FindGui( "guis/reprisal_rocket_lock.gui", true, false, true );
	if ( !rocketLockHud ) return;
	const float width = Max( float( SCREEN_WIDTH ), float( SCREEN_HEIGHT ) * renderSystem->GetScreenWidth() / Max( 1, renderSystem->GetScreenHeight() ) );
	const float x = 0.5f * ( 1.0f + right ) * width;
	const float y = 0.5f * ( 1.0f - up ) * SCREEN_HEIGHT;
	idUserInterface::SetWindowRect( rocketLockHud, "TargetFrame", va( "%.2f %.2f 40 40", x - 20.0f, y - 20.0f ) );
	rocketLockHud->Redraw( gameLocal.realClientTime );
}

int idPlayer::GaussShots() const {
	return spawnArgs.GetInt( "reprisal_gauss_shots" );
}

void idPlayer::RecordPlasmaBolts( int count ) {
	if ( gameLocal.isClient || count <= 0 || !HasWeaponModule( "reprisal_plasma_gauss_owned" ) ) return;
	const idDict *module = gameLocal.FindEntityDefDict( "item_reprisal_plasma_gauss", false );
	if ( !module ) return;
	const int capacity = GaussCapacity( module );
	const int shots = GaussShots();
	if ( shots >= capacity ) return;
	const int cost = Max( 1, module->GetInt( "bolts_per_charge", "50" ) );
	const int progress = spawnArgs.GetInt( "reprisal_gauss_progress" ) + count;
	const int charged = Min( capacity, shots + progress / cost );
	if ( charged != shots ) {
		spawnArgs.SetInt( "reprisal_gauss_shots", charged );
		const char *cue = module->GetString( "snd_charged" );
		if ( *cue ) StartSoundShader( declManager->FindSound( cue ), SND_CHANNEL_ANY, 0, CoopScenery::Host(), NULL );
	}
	spawnArgs.SetInt( "reprisal_gauss_progress", charged == capacity ? 0 : progress % cost );
}

bool idPlayer::SpendGaussShot() {
	const int shots = GaussShots();
	if ( shots <= 0 ) return false;
	spawnArgs.SetInt( "reprisal_gauss_shots", shots - 1 );
	return true;
}

bool idPlayer::HasAmmoForSelection( const char *weaponName ) {
	return inventory.HasAmmo( weaponName ) ||
	       ( !idStr::Icmp(weaponName,"weapon_bfg") && HasWeaponModule("reprisal_bfg_epd_owned") && spawnArgs.GetInt("reprisal_epd_ms") > 0 ) ||
	       ( !idStr::Icmp( weaponName, "weapon_plasmagun" ) && HasWeaponModule( "reprisal_plasma_gauss_owned" ) && GaussShots() > 0 );
}

bool idPlayer::CanUseGauss() const {
	return CoopScenery::Gore() && currentWeapon >= 0 && currentWeapon == idealWeapon &&
	       !idStr::Icmp( spawnArgs.GetString( va( "def_weapon%d", currentWeapon ) ), "weapon_plasmagun" ) &&
	       HasWeaponModule( "reprisal_plasma_gauss_owned" ) && dualSlot < 0 && !SoulCubeOffhandSelected() &&
	       !SoulCubeOffhandPresented() && (!ownsSecurityShield || shieldStowed) && !gameLocal.inCinematic &&
	       !objectiveSystemOpen && weaponEnabled && !hiddenWeapon && !spectating && !privateCameraView && health > 0;
}

// Client: module state that only the server may decide.
void idPlayer::UnpackModules() {
	if ( spawnArgs.FindKey( "coop_epd_ms" ) && ( !weapon.GetEntity() || !weapon.GetEntity()->BeamActive() ) )
		spawnArgs.SetInt( "reprisal_epd_ms", spawnArgs.GetInt( "coop_epd_ms" ) );
	const int number = spawnArgs.GetInt( "coop_rocket_target", "-1" );
	idEntity *target = number >= 0 && number < MAX_GENTITIES ? gameLocal.coopentities[number] : NULL;
	if ( target ) spawnArgs.SetInt( "reprisal_rocket_target", gameLocal.GetSpawnId( target ) );
	else spawnArgs.Delete( "reprisal_rocket_target" );
}

void idPlayer::ToggleRocketLock() {
	if ( gameLocal.isClient ) return;
	if ( !CanUseRocketLock() || quickStart >= 0 || !weapon.GetEntity()->IsReady() || ActiveGui() || focusCharacter ) return;
	const idVec3 eye = GetEyePosition();
	trace_t hit;
	gameLocal.clip.TracePoint( hit, eye, eye + viewAngles.ToForward() * 4096.0f, MASK_SHOT_RENDERMODEL | CONTENTS_BODY, this );
	idEntity *target = RocketTraceTarget( hit );
	if ( target && target->IsType( idAI::Type ) && !idStr::Icmp( target->GetEntityDefName(), "monster_boss_guardian" ) ) {
		// At close range the movement hull can extend above the visible back.
		// Confirm that the actual rocket trace reaches the exposed orb first.
		trace_t shot;
		gameLocal.clip.TracePoint( shot, eye, eye + viewAngles.ToForward() * 4096.0f, MASK_SHOT_RENDERMODEL, this );
		idEntity *part = RocketTraceTarget( shot );
		if ( IsGuardianOrb( part ) && part->GetBindMaster() == target ) target = part;
	}
	idActor *previous = RocketLockTarget();
	spawnArgs.Delete( "reprisal_rocket_target" );
	if ( !target || target == previous || !target->IsType( idAI::Type ) ) return;
	spawnArgs.SetInt( "reprisal_rocket_target", gameLocal.GetSpawnId( target ) );
	if ( RocketLockTarget() ) {
		StartSoundShader( declManager->FindSound( "sound/ed/gui/beep1.ogg" ), SND_CHANNEL_ITEM, 0, CoopScenery::Host(), NULL );
	} else {
		spawnArgs.Delete( "reprisal_rocket_target" );
	}
}

namespace {
bool ExecutionGun( const char *held ) {
	return !idStr::Icmp(held,"weapon_pistol") || !idStr::Icmp(held,"weapon_machinegun") ||
	       !idStr::Icmp(held,"weapon_shotgun") || !idStr::Icmp(held,"weapon_shotgun_double") ||
	       !idStr::Icmp(held,"weapon_chaingun") || !idStr::Icmp(held,"weapon_plasmagun") || !idStr::Icmp(held,"weapon_reaper");
}
bool ExecutionInReach( idPlayer &player );
}

/*
===============
idPlayer::Weapon_Combat
===============
*/
void idPlayer::Weapon_Combat( void ) {
	if ( influenceActive || !weaponEnabled || gameLocal.inCinematic || privateCameraView ) {
		return;
	}
	// Module triggers have edges and charge clocks. A client runs them once, on the new tick of its own marine.
	const bool moduleInput = CoopScenery::Gore() && ( !gameLocal.isClient || ( gameLocal.isNewFrame && entityNumber == gameLocal.localClientNum ) );

	if ( !DualWielding() ) weapon.GetEntity()->RaiseWeapon();
	if ( weapon.GetEntity()->IsReloading() ) {
		if ( !AI_RELOAD ) {
			AI_RELOAD = true;
			// ReloadWeapon only starts the marine's two-handed tube loop.
			// Let the break action drive the right arm while the left holds
			// the shield. Keep AI_RELOAD and the weapon script on their own clock.
			if ( HasSecurityShieldEquipped() && weapon.GetEntity()->CanReloadBehindShield() ) {
				SetAnimState( ANIMCHANNEL_TORSO, "Torso_Idle", 4 );
			} else {
				SetState( "ReloadWeapon" );
				UpdateScript();
			}
		}
	} else {
		AI_RELOAD = false;
	}

	if ( idealWeapon == weapon_soulcube && soulCubeProjectile.GetEntity() != NULL ) {
		idealWeapon = currentWeapon;
	}

	if ( idealWeapon != currentWeapon ) {
		if ( weaponCatchup ) {
			assert( gameLocal.isClient );

			currentWeapon = idealWeapon;
			weaponGone = false;
			animPrefix = spawnArgs.GetString( va( "def_weapon%d", currentWeapon ) );
			weapon.GetEntity()->GetWeaponDef( animPrefix, inventory.clip[ currentWeapon ] );
			animPrefix.Strip( "weapon_" );
			if ( !animPrefix.Icmp("reaper") ) animPrefix = "machinegun";

			weapon.GetEntity()->NetCatchup();
			const function_t *newstate = GetScriptFunction( "NetCatchup" );
			if ( newstate ) {
				SetState( newstate );
				UpdateScript();
			}
			weaponCatchup = false;
		} else {
			if ( weapon.GetEntity()->IsReady() ) {
				weapon.GetEntity()->PutAway();
			}

			if ( weapon.GetEntity()->IsHolstered() ) {
				assert( idealWeapon >= 0 );
				assert( idealWeapon < MAX_WEAPONS );

				if ( currentWeapon != weapon_pda && ( gameLocal.isMultiplayer || currentWeapon != weapon_soulcube ) &&
				     !spawnArgs.GetBool( va( "weapon%d_toggle", currentWeapon ) ) ) {
					previousWeapon = currentWeapon;
				}
				if ( !gameLocal.isMultiplayer && idealWeapon == flashlightSlot && currentWeapon >= 0 ) {
					spawnArgs.SetInt( "reprisal_flashlight_return", currentWeapon );
				}
				if ( dualStowing ) StopDualWield();
				currentWeapon = idealWeapon;
				weaponGone = false;
				animPrefix = spawnArgs.GetString( va( "def_weapon%d", currentWeapon ) );
				weapon.GetEntity()->GetWeaponDef( animPrefix, inventory.clip[ currentWeapon ] );
				animPrefix.Strip( "weapon_" );
				if ( !animPrefix.Icmp("reaper") ) animPrefix = "machinegun";
				if ( !animPrefix.Icmp("fireaxe") ) animPrefix = "pistol";
				if ( CoopScenery::Gore() && currentWeapon == DOUBLE_SHOTGUN_SLOT ) {
					// The original campaign marine has the two-handed shotgun poses.
					animPrefix = "shotgun";
				}

				weapon.GetEntity()->Raise();
			}
		}
	} else {
		weaponGone = false;	// if you drop and re-get weap, you may miss the = false above
		if ( weapon.GetEntity()->IsHolstered() ) {
			if ( !weapon.GetEntity()->AmmoAvailable() && ( gameLocal.isMultiplayer || weapon.GetEntity()->ClipSize() == 0 ) ) {
				// weapons can switch automatically if they have no more ammo
				NextBestWeapon();
			} else {
				weapon.GetEntity()->Raise();
				state = GetScriptFunction( "RaiseWeapon" );
				if ( state ) {
					SetState( state );
				}
			}
		}
	}

	const int moduleSlot = spawnArgs.GetInt( "reprisal_module_redraw", "-1" );
	if ( moduleSlot >= 0 ) RedrawModuleWeapon( moduleSlot );
	// The campaign intercepts clicks on an empty magazine for dry-fire. Start
	// a normal reload on returning to Idle even if the trigger was released.
	if ( !gameLocal.isMultiplayer && ui_autoReload.GetBool() && currentWeapon == idealWeapon &&
	     !hiddenWeapon && !weaponGone && !objectiveSystemOpen && health > 0 && !spectating &&
	     quickStart < 0 && shieldReloadSlot < 0 && moduleSlot < 0 && !ShieldBashActive() &&
	     gameLocal.time >= meleeEndTime && !spawnArgs.FindKey("reprisal_stomp_target") &&
	     !gameLocal.world->spawnArgs.GetBool("no_Weapons") ) {
		if ( DualWielding() ) {
			StartDualReload( true );
		} else if ( weapon.GetEntity()->NeedsAutoReload() ) {
			weapon.GetEntity()->EndAttack();
			AI_ATTACK_HELD = false;
			Reload();
		}
	}
	if ( moduleInput && (usercmd.buttons & BUTTON_6) && currentWeapon == idealWeapon &&
	     !hiddenWeapon && !weaponGone && !objectiveSystemOpen && quickStart < 0 &&
	     (gameLocal.time < meleeStartTime || gameLocal.time >= meleeEndTime) ) {
		const bool sprinting = (usercmd.buttons & BUTTON_RUN) && (usercmd.forwardmove || usercmd.rightmove) &&
			usercmd.upmove >= 0 && !physicsObj.IsCrouching() && !physicsObj.OnLadder() && bobFrac > 0.0f;
		if ( !sprinting ) weapon.GetEntity()->RequestSpinMotor();
	}
	// Process both edges once per input change, even while primary fire is held.
	if ( moduleInput && ((usercmd.buttons ^ oldButtons) & BUTTON_6) && currentWeapon == idealWeapon &&
	     !hiddenWeapon && !weaponGone && !objectiveSystemOpen && quickStart < 0 &&
	     (gameLocal.time < meleeStartTime || gameLocal.time >= meleeEndTime) ) {
		weapon.GetEntity()->PlaySlugSwitch();
	}
	bool suctionThrow = false;
	if ( moduleInput && ( usercmd.buttons & BUTTON_6 ) && !(oldButtons & BUTTON_6) ) {
		if ( currentWeapon == idealWeapon && !hiddenWeapon && !weaponGone && !objectiveSystemOpen &&
		     !ActiveGui() && !focusCharacter && quickStart < 0 && !(usercmd.buttons & BUTTON_ATTACK) &&
		     (gameLocal.time < meleeStartTime || gameLocal.time >= meleeEndTime) ) {
			suctionThrow = weapon.GetEntity()->QueueSuctionThrow();
			if ( currentWeapon==REAPER_SLOT && !influenceActive &&
			     !DualWielding() && !SoulCubeOffhandSelected() && !HasSecurityShieldEquipped() &&
			     (!ownsSecurityShield || shieldHolster>=.96f) && quickProjectileDef &&
			     weapon.GetEntity()->LaunchRifleGrenade(quickAmmo) ) handling.fired=gameLocal.time;
			if ( !influenceActive && !DualWielding() && !SoulCubeOffhandPresented() && !HasSecurityShieldEquipped() )
				weapon.GetEntity()->ShotgunAlternate();
		}
		if ( CanUseGauss() ) {
			if ( (!ownsSecurityShield || shieldHolster >= 0.96f) && quickStart < 0 &&
			     (gameLocal.time < meleeStartTime || gameLocal.time >= meleeEndTime) && !ActiveGui() && !focusCharacter && !weaponGone ) weapon.GetEntity()->QueueGaussFire();
		} else ToggleRocketLock();
	}

	// check for attack
	AI_WEAPON_FIRED = false;
	// The phase module shares the existing offhand binding. The scripted BFG
	// retains priority while a primary shot is charging or being released.
	if ( moduleInput && (usercmd.buttons & BUTTON_6) && !(usercmd.buttons & BUTTON_ATTACK) &&
	     currentWeapon == idealWeapon && !hiddenWeapon && !weaponGone && !objectiveSystemOpen &&
	     !ActiveGui() && !focusCharacter && quickStart < 0 && !DualWielding() &&
	     !HasSecurityShieldEquipped() && !SoulCubeOffhandPresented() &&
	     (gameLocal.time < meleeStartTime || gameLocal.time >= meleeEndTime) &&
	     weapon.GetEntity()->FirePhaseBeam( !(oldButtons & BUTTON_6) ) ) {
		AI_WEAPON_FIRED = true;
		handling.fired = gameLocal.time;
	}
	if ( DualWielding() ) {
		DualCombat();
	} else if ( !influenceActive ) {
		const bool cubeBlocksFire = !gameLocal.isMultiplayer &&
			( ( currentWeapon == weapon_soulcube && soulCubeProjectile.GetEntity() ) || weapon.GetEntity()->ShotgunNeedsChamber() );
		const bool bashing = ShieldBashActive();
		bool fire = (usercmd.buttons & BUTTON_ATTACK) != 0 && !spawnArgs.FindKey("reprisal_stomp_target");
		// Primary normally fires before a second button can arrive. Only a
		// fresh press on an executable, already staggered target gets a chord
		// window. A tap without X fires on release, held bursts resume once.
		if ( !gameLocal.isMultiplayer && (fire || (oldButtons & BUTTON_ATTACK)) ) {
			const int until=spawnArgs.GetInt("reprisal_combo_until");
			const bool opening=fire && !(oldButtons & BUTTON_ATTACK);
			if ( until || opening ) {
				const bool ready=!weaponGone && currentWeapon==idealWeapon && !hiddenWeapon && !bashing &&
					!cubeBlocksFire && !objectiveSystemOpen && !ActiveGui() && !focusCharacter && quickStart<0 &&
					shieldReloadSlot<0 && !spawnArgs.FindKey("reprisal_stomp_target") && gameLocal.time>=meleeEndTime &&
					weapon.GetEntity()->IsReady() && weapon.GetEntity()->PinShotReady();
				if ( until && (!ready || opening || !fire || gameLocal.time>=until) ) {
					if ( ready && !opening && !fire && gameLocal.time<=until+34 &&
					     currentWeapon==spawnArgs.GetInt("reprisal_combo_slot") ) {
						fire=true;
						usercmd.buttons|=BUTTON_ATTACK;
					}
					spawnArgs.Delete("reprisal_combo_until");
					spawnArgs.Delete("reprisal_combo_slot");
				} else if ( until ) fire=false;
				if ( opening && ready && kickHoldStart<0 && !noclip && !GetBindMaster() &&
				     physicsObj.HasGroundContacts() && !physicsObj.IsCrouching() && !physicsObj.OnLadder() &&
				     ExecutionGun(spawnArgs.GetString(va("def_weapon%d",currentWeapon))) &&
				     GloryKillsUnlocked() && CanMelee() && ExecutionInReach(*this) ) {
					spawnArgs.SetInt("reprisal_combo_until",gameLocal.time+160);
					spawnArgs.SetInt("reprisal_combo_slot",currentWeapon);
					fire=false;
				}
			}
		}
		const bool feeder = CoopScenery::Gore() && currentWeapon >= 0 &&
			!idStr::Icmp( spawnArgs.GetString( va("def_weapon%d", currentWeapon) ), "weapon_rocketlauncher" ) &&
			HasWeaponModule( "reprisal_rocket_feeder_owned" );
		// Old ticks predicted again must neither restart a charge nor release it.
		const bool charging = feeder || ( currentWeapon==FIRE_AXE_SLOT && CoopScenery::Gore() );
		const bool replay = charging && !moduleInput && ( entityNumber == gameLocal.localClientNum );
		if ( feeder && moduleInput ) {
			if ( currentWeapon != idealWeapon || hiddenWeapon || weaponGone || quickStart >= 0 ||
			     objectiveSystemOpen || bashing || shieldReloadSlot >= 0 || cubeBlocksFire ||
			     (gameLocal.time >= meleeStartTime && gameLocal.time < meleeEndTime) ) {
				weapon.GetEntity()->CancelRocketFeed();
				fire = false;
			} else {
				fire = weapon.GetEntity()->RocketFeedTrigger( fire, (oldButtons & BUTTON_ATTACK) != 0 );
			}
		}
		if ( currentWeapon==FIRE_AXE_SLOT && moduleInput ) {
			const bool held=(usercmd.buttons & BUTTON_6)!=0;
			const bool enabled=!fire && !weaponGone && currentWeapon==idealWeapon && !hiddenWeapon && !privateCameraView &&
				!objectiveSystemOpen && !ActiveGui() && !focusCharacter && !gameLocal.inCinematic && health>0 &&
				!spawnArgs.FindKey("reprisal_stomp_target") && !gameLocal.world->spawnArgs.GetBool("no_Weapons") &&
				quickStart<0 && shieldReloadSlot<0 && !cubeBlocksFire && !bashing && gameLocal.time>=meleeEndTime;
			float spent;
			if ( weapon.GetEntity()->AxePowerInput(held,held && !(oldButtons & BUTTON_6),enabled,stamina,StaminaCapacity(),spent) && !held ) {
				fire=true;
				stamina=Max(0.f,stamina-spent);
				lastExertionTime=gameLocal.time;
			}
		}
		if ( replay ) {
			// Nothing to do until the new tick.
		} else if ( ( fire || suctionThrow ) && !weaponGone && shieldReloadSlot < 0 && !cubeBlocksFire && !bashing ) {
			FireWeapon();
		} else if ( oldButtons & BUTTON_ATTACK || (AI_ATTACK_HELD && (feeder || currentWeapon==FIRE_AXE_SLOT || (oldButtons & BUTTON_6))) || shieldReloadSlot >= 0 || cubeBlocksFire || bashing ) {
			if ( cubeBlocksFire && currentWeapon != weapon_soulcube && ( usercmd.buttons & BUTTON_ATTACK ) &&
			     !( oldButtons & BUTTON_ATTACK ) && weapon.GetEntity()->IsReady() && !weapon.GetEntity()->ReloadUsesOffhand() ) {
				weapon.GetEntity()->DryFire();
			}
			AI_ATTACK_HELD = false;
			weapon.GetEntity()->EndAttack();
		}
	}

	// update our ammo clip in our inventory
	if ( ( currentWeapon >= 0 ) && ( currentWeapon < MAX_WEAPONS ) ) {
		inventory.clip[ currentWeapon ] = weapon.GetEntity()->AmmoInClip();
		if ( hud && ( currentWeapon == idealWeapon ) ) {
			UpdateHudAmmo( hud );
		}
	}
}

/*
===============
idPlayer::Weapon_NPC
===============
*/
void idPlayer::Weapon_NPC( void ) {
	if ( idealWeapon != currentWeapon ) {
		Weapon_Combat();
	}
	StopFiring();
	weapon.GetEntity()->LowerWeapon();

	if ( ( usercmd.buttons & BUTTON_ATTACK ) && !( oldButtons & BUTTON_ATTACK ) ) {
		buttonMask |= BUTTON_ATTACK;
		focusCharacter->TalkTo( this );
	}
}

/*
===============
idPlayer::LowerWeapon
===============
*/
void idPlayer::LowerWeapon( void ) {
	if ( weapon.GetEntity() && !weapon.GetEntity()->IsHidden() ) {
		weapon.GetEntity()->LowerWeapon();
	}
}

/*
===============
idPlayer::RaiseWeapon
===============
*/
void idPlayer::RaiseWeapon( void ) {
	if ( weapon.GetEntity() && weapon.GetEntity()->IsHidden() ) {
		weapon.GetEntity()->RaiseWeapon();
	}
}

/*
===============
idPlayer::WeaponLoweringCallback
===============
*/
void idPlayer::WeaponLoweringCallback( void ) {
	SetState( "LowerWeapon" );
	UpdateScript();
}

/*
===============
idPlayer::WeaponRisingCallback
===============
*/
void idPlayer::WeaponRisingCallback( void ) {
	handling.drawn = gameLocal.time;
	handling.side = (++handling.sequence & 1) ? 1 : -1;
	handling.look = -1;
	SetState( "RaiseWeapon" );
	UpdateScript();
}

/*
===============
idPlayer::Weapon_GUI
===============
*/
void idPlayer::CoopGuiInput() {
	if ( gameLocal.gameType != GAME_COOP || !gameLocal.isNewFrame || spectating || health <= 0 ) return;
	if ( !( ( oldButtons ^ usercmd.buttons ) & BUTTON_ATTACK ) ) return;
	const bool down = ( usercmd.buttons & BUTTON_ATTACK ) != 0;
	sysEvent_t ev = sys->GenerateMouseButtonEvent( 1, down );
	if ( objectiveSystemOpen && objectiveSystem && entityNumber == gameLocal.localClientNum ) {
		if ( getenv( "COOP_CHECK" ) ) gameLocal.Printf( "COOP PDA click p=%d down=%d\n", entityNumber, down );
		HandleGuiCommands( this, objectiveSystem->HandleEvent( &ev, gameLocal.time ) );
		return;
	}
	if ( !gameLocal.isServer ) return;

	if ( down ) {
		coopPressedPanel = NULL;
		if ( objectiveSystemOpen || coopRemotePda || coopGuiTraceTime != gameLocal.time || !focusGUIent || !focusUI ) return;
		coopPressedPanel = focusGUIent;
		coopPressedSlot = sync_guip.guiId;
	}
	idEntity *panel = coopPressedPanel.GetEntity();
	if ( !panel || coopPressedSlot < 1 || coopPressedSlot > 3 ) return;
	idUserInterface *gui = panel->GetRenderEntity()->gui[coopPressedSlot - 1];
	if ( !gui || !gui->IsInteractive() ) return;

	const bool onPanel = coopGuiTraceTime == gameLocal.time && panel == focusGUIent && gui == focusUI;
	const float x = onPanel ? sync_guip.x : 0.0f;
	const float y = onPanel ? sync_guip.y : 0.0f;
	if ( !onPanel ) {
		gui->SetCursor( 0.0f, 0.0f );
		sysEvent_t move = sys->GenerateMouseMoveEvent( 0, 0 );
		gui->HandleEvent( &move, gameLocal.time );
	}
	const char *command = gui->HandleEvent( &ev, gameLocal.time );
	if ( onPanel ) HandleGuiCommands( panel, command );
	panel->UpdateVisuals();

	byte buffer[MAX_EVENT_PARAM_SIZE];
	idBitMsg msg;
	msg.Init( buffer, sizeof( buffer ) );
	msg.BeginWriting();
	// Most wall panels are static map entities without a coop number. Their entity number is the same on every client.
	msg.WriteInt( panel->entityCoopNumber < ENTITYNUM_MAX_NORMAL ? panel->entityCoopNumber : panel->isMapEntity ? MAX_GENTITIES + panel->entityNumber : -1 );
	msg.WriteInt( coopPressedSlot );
	msg.WriteFloat( x );
	msg.WriteFloat( y );
	msg.WriteBits( down, 1 );
	const bool vital = eventSyncVital;
	eventSyncVital = true; // Keep matched press and release for the GUI mirror.
	ServerSendEvent( EVENT_GUI_CLICK, &msg, false, -1 );
	eventSyncVital = vital;
	if ( down && onPanel && command && *command && panel->isMapEntity ) {
		// Remember what the panel reacted to, for late joiners and restored games.
		const idStr key = va( "coop_gui:%d:%d", panel->entityNumber, coopPressedSlot );
		idStr clicks = gameLocal.world->spawnArgs.GetString( key );
		if ( clicks.Length() < 160 ) gameLocal.world->spawnArgs.Set( key, clicks + va( "%d,%d ", int( x ), int( y ) ) );
	}
	if ( !down ) coopPressedPanel = NULL;
	if ( getenv( "COOP_CHECK" ) ) gameLocal.Printf( "COOP GUI %s p=%d down=%d command=%s\n", panel->GetName(), entityNumber, down, command ? command : "" );
}

void idPlayer::Weapon_GUI( void ) {

	if ( !objectiveSystemOpen ) {
		if ( idealWeapon != currentWeapon ) {
			Weapon_Combat();
		}
		StopFiring();
		weapon.GetEntity()->LowerWeapon();
	}

	if ( gameLocal.gameType == GAME_COOP ) return;

	// disable click prediction for the GUIs. handy to check the state sync does the right thing
	if ( gameLocal.isClient && !net_clientPredictGUI.GetBool() && (!gameLocal.mpGame.IsGametypeCoopBased() || (entityNumber != gameLocal.localClientNum)) ) {
		return;
	}

	if ( ( oldButtons ^ usercmd.buttons ) & BUTTON_ATTACK ) {
		sysEvent_t ev;
		const char *command = NULL;
		bool updateVisuals = false;
    bool uiPressed = ( usercmd.buttons & BUTTON_ATTACK ) != 0;
    //TODO: Here to sync GUI press button!! :3:3
		idUserInterface *ui = ActiveGui();
		if ( ui ) {
			ev = sys->GenerateMouseButtonEvent( 1, uiPressed );
			command = ui->HandleEvent( &ev, gameLocal.time, &updateVisuals );
			if ( updateVisuals && focusGUIent && ui == focusUI ) {
				focusGUIent->UpdateVisuals();
			}
		}

		if ( gameLocal.isClient && (!gameLocal.mpGame.IsGametypeCoopBased() || (entityNumber != gameLocal.localClientNum) || !ui || (ui != objectiveSystem) || !objectiveSystemOpen)) {
		  if ( focusGUIent && gameLocal.mpGame.IsGametypeCoopBased() ) { 
			  CS_HandleGuiCommands( focusGUIent, command );
      }
			// we predict enough, but don't want to execute commands
			return;
		}

		if ( focusGUIent ) {
      if (ui==focusUI && gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isServer) {
        idBitMsg	msg;
        byte		msgBuf[MAX_EVENT_PARAM_SIZE];
        msg.Init(msgBuf, sizeof(msgBuf));
        msg.BeginWriting();

        msg.WriteInt( focusGUIent->entityCoopNumber );
        msg.WriteInt( sync_guip.guiId );
        msg.WriteFloat( sync_guip.x );
        msg.WriteFloat( sync_guip.y );
        msg.WriteBits(uiPressed,1);
        ServerSendEvent(EVENT_GUI_CLICK, &msg, false, entityNumber);
      }

			HandleGuiCommands( focusGUIent, command );
#ifdef COOP_TEST
			if(getenv("COOP_ROUTE")) gameLocal.Printf("PANEL_INPUT p=%d down=%d\n",entityNumber,int(uiPressed));
#endif
		} else {
			HandleGuiCommands( this, command );
		}
	}
}

/*
===============
idPlayer::UpdateWeapon
===============
*/
void idPlayer::UpdateWeapon( void ) {
	if ( spawnArgs.FindKey( "reprisal_rocket_target" ) && !RocketLockTarget() ) spawnArgs.Delete( "reprisal_rocket_target" );
	if ( CoopScenery::Host() ) {
		const idActor *locked = RocketLockTarget();
		if ( locked ) spawnArgs.SetInt( "coop_rocket_target", locked->entityCoopNumber );
		else if ( spawnArgs.FindKey( "coop_rocket_target" ) ) spawnArgs.Delete( "coop_rocket_target" );
	}
    // A cutscene can end a few frames before the script gives back
    // weapon control. Use the normal draw path once the same gun is ready.
    if(spawnArgs.FindKey("rp_cutscene_dual") && !gameLocal.inCinematic && !gameLocal.GetCamera()) {
        const int slot=spawnArgs.GetInt("rp_cutscene_dual","-1");
        if(slot<0 || slot>=MAX_WEAPONS || gameLocal.isMultiplayer || health<=0 || spectating ||
           (idealWeapon>=0 && idealWeapon!=slot) || (currentWeapon>=0 && currentWeapon!=slot) ||
           !(dualOwned & inventory.weapons & (1<<slot)) || !shieldStowed || SoulCubeOffhandSelected() ||
           dualSlot>=0 || pendingDualSlot>=0) {
            spawnArgs.Delete("rp_cutscene_dual");
        } else if(idealWeapon==slot && currentWeapon==slot && weaponEnabled && !hiddenWeapon &&
                  !privateCameraView && !objectiveSystemOpen && !gameLocal.world->spawnArgs.GetBool("no_Weapons") &&
                  influenceActive==INFLUENCE_NONE && !IsHidden()) {
            spawnArgs.Delete("rp_cutscene_dual");
            pendingDualSlot=slot;
        }
    }
	if ( pendingDualSlot >= 0 ) TryDrawDualWeapon();
	if ( dualSlot >= 0 && !gameLocal.isClient ) SyncDualWeapon();
	if ( health <= 0 ) {
		return;
	}

	assert( !spectating );

	if ( gameLocal.isClient ) {
		// clients need to wait till the weapon and it's world model entity
		// are present and synchronized ( weapon.worldModel idEntityPtr to idAnimatedEntity )
		if ( !weapon.GetEntity()->IsWorldModelReady() ) {
			//common->Printf("Not world model yet...\n");
			return;
		}
	}

	// Old saves can carry a live handheld weapon script and its render lights.
	// Wait until every saved entity has been restored before clearing that object.
	if ( !gameLocal.isMultiplayer && mountedFlashlight && flashlightSlot >= 0 && currentWeapon == flashlightSlot ) {
		weapon.GetEntity()->Clear();
		currentWeapon = -1;
	}
	// Reconcile every switch path, including wheel, scripts and old two-handed saves.
	// An unlinked player can still be raising a supported primary after a map change.
	if ( SoulCubeOffhandSelected() && ( !SupportsOffhandItem( idealWeapon ) ||
	     ( currentWeapon >= 0 && !SupportsOffhandItem( currentWeapon ) ) ) ) {
		SetSoulCubeOffhand( false );
	}
	// always make sure the weapon is correctly setup before accessing it
	if ( !weapon.GetEntity()->IsLinked() ) {
		if ( idealWeapon != -1 ) {

			if (!weapon.GetEntity()->GetOwner() && gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased()) { //crash fix in coop
				weapon.forceCoopEntity = true; //little hack
				weapon.GetEntity()->SetOwner(this);
				weapon.GetCoopEntity()->SetOwner(this);
				gameLocal.DWarning("[FATAL]: Avoid crash at idPlayer::UpdateWeapon\n");
			}
			animPrefix = spawnArgs.GetString( va( "def_weapon%d", idealWeapon ) );
			weapon.GetEntity()->GetWeaponDef( animPrefix, inventory.clip[ idealWeapon ] );

			if (gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased() && !weapon.GetEntity()->IsLinked()) {
				gameLocal.DWarning("[FATAL]: Avoid crash at idPlayer::UpdateWeapon (2)\n");
				return; //More duct tape :(
			}

			assert( weapon.GetEntity()->IsLinked() );
		} else {
			return;
		}
	}

	if ( MarineHelmet::Busy( *this ) ) {
		StopFiring();
		weapon.GetEntity()->LowerWeapon();
		weapon.GetEntity()->PresentWeapon( false );
		if ( dualWeapon.GetEntity() ) dualWeapon.GetEntity()->PresentWeapon( false );
		return;
	}

	if ( hiddenWeapon && tipUp && usercmd.buttons & BUTTON_ATTACK ) {
		HideTip();
	}

	if ( g_dragEntity.GetBool() ) {
		StopFiring();
		weapon.GetEntity()->LowerWeapon();
		dragEntity.Update( this );
	} else if ( ActiveGui() ) {
		// gui handling overrides weapon use
		Weapon_GUI();
	} else	if ( focusCharacter && ( focusCharacter->health > 0 ) ) {
		Weapon_NPC();
	} else {
		if ( ( usercmd.buttons & BUTTON_6 ) && !( oldButtons & BUTTON_6 ) && SoulCubeOffhandSelected() ) {
			LaunchSoulCubeOffhand();
		}
		Weapon_Combat();
	}

	if ( weapon.GetEntity()->spawnArgs.FindKey("reprisal_hook_start") )
		weapon.GetEntity()->UpdateDoomstickHook( currentWeapon == idealWeapon && !hiddenWeapon && !weaponGone &&
			!objectiveSystemOpen && !ActiveGui() && !focusCharacter && !influenceActive && quickStart < 0 );
	if ( hiddenWeapon ) {
		weapon.GetEntity()->LowerWeapon();
	}

	// update weapon state, particles, dlights, etc
	weapon.GetEntity()->PresentWeapon( CanShowWeaponViewmodel() && !DualReloadHand( true ) );
	if ( dualWeapon.GetEntity() ) {
		idWeapon *left = dualWeapon.GetEntity();
		if ( hiddenWeapon || ActiveGui() || (focusCharacter && focusCharacter->health > 0) || g_dragEntity.GetBool() ) {
			left->EndAttack();
			left->LowerWeapon();
		}
		left->PresentWeapon( CanShowWeaponViewmodel() && !DualReloadHand( false ) );
		const char *key = va( "reprisal_left_clip_%d", dualSlot );
		if ( left->AmmoInClip() != spawnArgs.GetInt( key, "-1" ) ) spawnArgs.SetInt( key, left->AmmoInClip() );
	}
	UpdateSoulCubeReloadState();
}

/*
===============
idPlayer::SpectateFreeFly
===============
*/
void idPlayer::SpectateFreeFly( bool force ) {
	idPlayer	*player;
	idVec3		newOrig;
	idVec3		spawn_origin;
	idAngles	spawn_angles;

	player = gameLocal.GetClientByNum( spectator );
	if ( force || gameLocal.time > lastSpectateChange ) {
		spectator = entityNumber;
		if ( player && player != this && !player->spectating && !player->IsInTeleport() ) {
			newOrig = player->GetPhysics()->GetOrigin();
			if ( player->physicsObj.IsCrouching() ) {
				newOrig[ 2 ] += pm_crouchviewheight.GetFloat();
			} else {
				newOrig[ 2 ] += pm_normalviewheight.GetFloat();
			}
			newOrig[ 2 ] += SPECTATE_RAISE;
			idBounds b = idBounds( vec3_origin ).Expand( pm_spectatebbox.GetFloat() * 0.5f );
			idVec3 start = player->GetPhysics()->GetOrigin();
			start[2] += pm_spectatebbox.GetFloat() * 0.5f;
			trace_t t;
			// assuming spectate bbox is inside stand or crouch box
			gameLocal.clip.TraceBounds( t, start, newOrig, b, MASK_PLAYERSOLID, player );
			newOrig.Lerp( start, newOrig, t.fraction );
			SetOrigin( newOrig );
			idAngles angle = player->viewAngles;
			angle[ 2 ] = 0;
			SetViewAngles( angle );
		} else {
			SelectInitialSpawnPoint( spawn_origin, spawn_angles );
			spawn_origin[ 2 ] += pm_normalviewheight.GetFloat();
			spawn_origin[ 2 ] += SPECTATE_RAISE;
			SetOrigin( spawn_origin );
			SetViewAngles( spawn_angles );
		}
		lastSpectateChange = gameLocal.time + 500;
	}
}

/*
===============
idPlayer::SpectateCycle
===============
*/
void idPlayer::SpectateCycle( void ) {
	idPlayer *player;

	if ( gameLocal.time > lastSpectateChange ) {
		int latchedSpectator = spectator;
		spectator = gameLocal.GetNextClientNum( spectator );
		player = gameLocal.GetClientByNum( spectator );
		assert( player ); // never call here when the current spectator is wrong
		// ignore other spectators
		while ( latchedSpectator != spectator && player->spectating ) {
			spectator = gameLocal.GetNextClientNum( spectator );
			player = gameLocal.GetClientByNum( spectator );
		}
		lastSpectateChange = gameLocal.time + 500;
	}
}

/*
===============
idPlayer::UpdateSpectating
===============
*/
void idPlayer::UpdateSpectating( void ) {
	assert( spectating );
	assert( !gameLocal.isClient );
	assert( IsHidden() );
	idPlayer *player;
	if ( !gameLocal.isMultiplayer ) {
		return;
	}
	player = gameLocal.GetClientByNum( spectator );
	if ( !player || ( player->spectating && player != this ) ) {
		SpectateFreeFly( true );
	} else if ( usercmd.upmove > 0 ) {
		SpectateFreeFly( false );
	} else if ( usercmd.buttons & BUTTON_ATTACK ) {
		SpectateCycle();
	}
}

/*
===============
idPlayer::HandleSingleGuiCommand
===============
*/
namespace {
const char *const rangeGui = "guis/reprisal_zsec_range.gui";
const char *const rangeDesk = "tim_func_static_2418";
const char *const rangeLobbyDesk = "func_static_5383";
const char *const rangeTarget = "remake_preview_revenant";

bool InstallRangeScreen( idEntity &screen, const char *path = rangeGui ) {
	idUserInterface *&gui = screen.GetRenderEntity()->gui[0];
	if ( !gui || idStr::IcmpPath(gui->Name(), path) ) gui = uiManager->FindGui( path, true, true );
	if ( !gui ) return false;
	screen.spawnArgs.Set( "gui", path );
	screen.spawnArgs.SetBool( "gui_noninteractive", false );
	screen.UpdateChangeableSpawnArgs( NULL );
	screen.UpdateVisuals();
	screen.Present();
	return true;
}

// Check occupancy once per button press. A resurrection pair also needs a clear channel between its pads.
bool SelectRangePads( const idPlayer &player, idVec3 &first, idVec3 *second = NULL, bool large = false ) {
	const idVec3 pads[] = {
		idVec3(-64,-629,0), idVec3(0,-590,0), idVec3(-120,-630,0), idVec3(-60,-730,0),
		idVec3(-64,-780,0), idVec3(-64,-696,0), idVec3(-352,-424,32),
		idVec3(-280,-464,32), idVec3(184,-424,0)
	};
	const int count = sizeof(pads) / sizeof(pads[0]);
	const float radius = large ? 43.0f : 24.0f;
	const idBounds box( idVec3(-radius,-radius,0), idVec3(radius,radius,98) );
	const idTraceModel shape( box );
	const idClipModel hull( shape );
	idVec3 open[count];
	int n = 0;
	for ( int i = 0; i < count; ++i ) {
		const idVec3 &pad = pads[(i + (second ? 1 : 0)) % count];
		trace_t floor;
		gameLocal.clip.TraceBounds( floor, pad + idVec3(0,0,64), pad - idVec3(0,0,12), box, MASK_MONSTERSOLID, NULL );
		if ( floor.fraction <= 0 || floor.fraction >= 1 || floor.c.normal.z < 0.7f ||
		     idMath::Fabs(floor.endpos.z - pad.z) > 8.0f ) continue;
		const idVec3 spot = floor.endpos + idVec3(0,0,2);
		if ( (spot - player.GetPhysics()->GetOrigin()).LengthSqr() < 220.0f * 220.0f ) continue;
		if ( gameLocal.clip.Contents(spot, &hull, mat3_identity, MASK_MONSTERSOLID | CONTENTS_CORPSE, NULL) ) continue;
		trace_t fit;
		gameLocal.clip.TraceBounds( fit, spot, spot + idVec3(0,0,1), box, MASK_MONSTERSOLID | CONTENTS_CORPSE, NULL );
		if ( fit.fraction < 1.0f || CampaignHordes::ReservedActorAt( box + spot ) ) continue;
		if ( !second ) {
			first = spot;
			return true;
		}
		open[n++] = spot;
	}
	for ( int i = 0; i < n; ++i ) {
		for ( int offset = 1; offset < n; ++offset ) {
			const idVec3 &imp = open[(i + offset) % n];
			const float distance = (open[i] - imp).LengthSqr();
			if ( distance < 80.0f * 80.0f || distance > 400.0f * 400.0f ) continue;
			trace_t sight;
			gameLocal.clip.TracePoint( sight, open[i] + idVec3(0,0,70), imp + idVec3(0,0,16), MASK_OPAQUE, NULL );
			if ( sight.fraction < 1.0f ) continue;
			first = open[i];
			*second = imp;
			return true;
		}
	}
	return false;
}

void RefillRangeAmmo( idPlayer &player, idEntity *desk ) {
	for ( int i = 1; i < AMMO_NUMTYPES; ++i ) {
		const char *ammo = idWeapon::GetAmmoNameForNum( static_cast<ammo_t>(i) );
		if ( !ammo || player.inventory.ammo[i] < 0 ) continue;
		const int capacity = Max( player.inventory.MaxAmmoForAmmoClass( &player, ammo ), desk->spawnArgs.GetInt(va("range_%s", ammo)) );
		player.inventory.ammo[i] = Max( player.inventory.ammo[i], capacity );
	}
}

bool IsTrialSubject( idEntity *entity, int deskId ) {
	if ( entity->spawnArgs.GetInt("reprisal_test_desk") == deskId ) return true;
	// A Z-Sec's separate head and equipment must release their names before
	// the same console can create its next guard in this frame.
	const idEntity *actor = entity->GetBindMaster();
	if ( actor && actor->spawnArgs.GetInt("reprisal_test_desk") == deskId ) return true;
	if ( !entity->IsType(idProjectile::Type) ) return false;
	const idEntity *owner = static_cast<idProjectile *>(entity)->GetOwner();
	return owner && owner->spawnArgs.GetInt("reprisal_test_desk") == deskId;
}

void RetireTrialSubject( idEntity *subject ) {
	if ( subject->IsType(idProjectile::Type) ) {
		subject->CancelEvents(NULL);
		subject->StopSound(SND_CHANNEL_ANY, false);
	}
	if ( subject->IsType(idAFEntity_Base::Type) ) static_cast<idAFEntity_Base *>(subject)->UnlinkCombat();
	if ( subject->IsType( idAI::Type ) ) subject->health = 0;
	subject->Hide();
	subject->GetPhysics()->DisableClip();
	subject->SetName( va("reprisal_retired_trial_%d", subject->entityNumber) );
	subject->PostEventMS( &EV_Remove, 0 );
}

void ClearTrialEntities( int deskId ) {
	for ( int i = 0; i < gameLocal.num_entities; ++i ) {
		idEntity *ent = gameLocal.entities[i];
		if ( ent && IsTrialSubject(ent, deskId) ) RetireTrialSubject( ent );
	}
}

bool BeginRangeTrial( idPlayer &player, idEntity *desk ) {
	if ( gameLocal.time < desk->spawnArgs.GetInt("reprisal_next_trial") ) return false;
	player.spawnArgs.Delete("reprisal_watch_lab");
	player.spawnArgs.Delete("reprisal_demon_queue");
	desk->spawnArgs.SetInt( "reprisal_next_trial", gameLocal.time + 450 );
	RefillRangeAmmo( player, desk );
	const int deskId = gameLocal.GetSpawnId( desk );
	// The original Revenant practice target predates console ownership in older saves.
	idEntity *revenant = gameLocal.FindEntity( rangeTarget );
	if ( revenant ) revenant->spawnArgs.SetInt( "reprisal_test_desk", deskId );
	ClearTrialEntities( deskId );
	return true;
}

void ActivateRangeTarget( idEntity *target, idPlayer &player ) {
	if ( target->IsType( idAI::Type ) ) static_cast<idAI *>( target )->ActivateSpawn( &player );
	else target->PostEventMS( &EV_Activate, 1, &player );
}

void UseRevenantRange( idPlayer &player, idEntity *desk ) {
	idEntity *previous = gameLocal.FindEntity( rangeTarget );
	if ( previous && previous->health > 0 && !previous->IsHidden() ) {
		RefillRangeAmmo( player, desk );
		idPlayer::SetRangeStatus( desk, "TARGET ACTIVE  /  AMMO FULL" );
		return;
	}
	if ( !BeginRangeTrial( player, desk ) ) return;
	idVec3 spot;
	if ( !SelectRangePads( player, spot ) ) { idPlayer::SetRangeStatus( desk, "LANE BLOCKED  /  AMMO FULL" ); return; }
	idDict args;
	args.Set( "classname", "monster_demon_revenant" );
	args.Set( "name", rangeTarget );
	args.SetInt( "reprisal_test_desk", gameLocal.GetSpawnId( desk ) );
	args.SetVector( "origin", spot );
	args.SetFloat( "angle", (player.GetPhysics()->GetOrigin()-spot).ToYaw() );
	idEntity *target = NULL;
	if ( !gameLocal.SpawnEntityDef( args, &target ) || !target ) { idPlayer::SetRangeStatus( desk, "TARGET OFFLINE  /  AMMO FULL" ); return; }
	ActivateRangeTarget( target, player );
	idPlayer::SetRangeStatus( desk, "TARGET DEPLOYED  /  AMMO FULL" );
}

// Put ordinary, solid props on the range floor before the fight. The console
// owns only these test props, so restarting a trial also resets the debris.
void SupplyVagaryRange( const idPlayer &player, const idVec3 &origin, int deskId ) {
	const char *const rock = "models/mapobjects/alphalabs3/vagary/vagary_throwable1.lwo";
	idRenderModel *model = renderModelManager->CheckModel( rock );
	const idDict *box = gameLocal.FindEntityDefDict( "moveable_cartonbox1", false );
	if ( !model || model->IsDefaultModel() || !box ) return;
	idTraceModel rockShape, boxShape;
	rockShape.SetupDodecahedron( model->Bounds( NULL ) );
	const char *clip = box->GetString( "clipmodel" );
	if ( !collisionModelManager->TrmFromModel( *clip ? clip : box->GetString( "model" ), boxShape ) ) return;
	const int shrink = box->GetInt( "clipshrink" );
	if ( shrink ) boxShape.Shrink( shrink * CM_CLIP_EPSILON );

	int placed = 0;
	for ( int i = 0; i < 36 && placed < 6; ++i ) {
		const float yaw = i * 137.5f;
		const idVec3 pad = origin + idAngles(0,yaw,0).ToForward() * (122.0f + 18.0f*(i%3));
		if ( (pad - player.GetPhysics()->GetOrigin()).LengthSqr() < Square(53.0f) ) continue;
		const bool carton = ( placed % 2 ) != 0;
		const idTraceModel &shape = carton ? boxShape : rockShape;
		const idClipModel hull( shape );
		const idVec3 top = pad + idVec3( 0,0,46 );
		trace_t lane;
		gameLocal.clip.Translation( lane, origin + idVec3(0,0,46), top, &hull, idAngles(0,yaw,0).ToMat3(), MASK_SOLID, NULL );
		if ( lane.fraction < 1.0f ) continue;
		idDict args;
		args.Set( "classname", carton ? "moveable_cartonbox1" : "moveable_base" );
		if ( !carton ) {
			args.Set( "model", rock );
			args.Set( "snd_bounce", "stone_impact" );
			args.SetFloat( "mass", 100 );
		}
		args.SetInt( "reprisal_test_desk", deskId );
		if ( idAI_Vagary::PlaceDebris( args, shape, top, pad - idVec3(0,0,32), yaw ) ) ++placed;
	}
}

void UseVagaryRange( idPlayer &player, idEntity *desk ) {
	if ( !BeginRangeTrial( player, desk ) ) return;
	idVec3 spot;
	if ( !SelectRangePads(player, spot, NULL, true) ) {
		idPlayer::SetRangeStatus( desk, "CLEAR THE LARGE TARGET LANE" );
		return;
	}
	idDict args;
	args.Set( "classname", "monster_boss_vagary" );
	args.Set( "name", "reprisal_test_vagary" );
	args.SetInt( "reprisal_test_desk", gameLocal.GetSpawnId(desk) );
	args.SetVector( "origin", spot );
	args.SetFloat( "angle", (player.GetPhysics()->GetOrigin()-spot).ToYaw() );
	idEntity *boss = NULL;
	if ( !gameLocal.SpawnEntityDef(args, &boss) || !boss ) {
		idPlayer::SetRangeStatus( desk, "VAGARY OFFLINE" );
		return;
	}
	SupplyVagaryRange( player, spot, gameLocal.GetSpawnId(desk) );
	boss->health = Max( 1, boss->spawnArgs.GetInt("reprisal_boss_max_health") / 2 );
	boss->spawnArgs.SetInt( "reprisal_volley_ready", gameLocal.time + 1400 );
	ActivateRangeTarget( boss, player );
	idPlayer::SetRangeStatus( desk, "VAGARY AT 50%  /  AMMO FULL" );
}

void UsePinkyRange( idPlayer &player, idEntity *desk ) {
	if ( !BeginRangeTrial( player, desk ) ) return;
	idVec3 spot;
	if ( !SelectRangePads( player, spot, NULL, true ) ) {
		idPlayer::SetRangeStatus( desk, "CLEAR THE LARGE TARGET LANE" );
		return;
	}
	idDict args;
	args.Set( "classname", "monster_demon_pinky" );
	args.Set( "name", "reprisal_test_pinky" );
	args.SetVector( "origin", spot );
	args.SetFloat( "angle", (player.GetPhysics()->GetOrigin()-spot).ToYaw() );
	args.SetInt( "reprisal_test_desk", gameLocal.GetSpawnId(desk) );
	idEntity *target = NULL;
	if ( !gameLocal.SpawnEntityDef( args, &target ) || !target ) {
		idPlayer::SetRangeStatus( desk, "PINKY TEST OFFLINE" );
		return;
	}
	ActivateRangeTarget( target, player );
	idPlayer::SetRangeStatus( desk, "PINKY DEPLOYED  /  AMMO FULL" );
}

// The reception lobby has a narrow approach from the lift and two wider side
// bays. The crate by the desk gives the player a cover edge; the far crate
// leaves a walkable side lane for the second guard.
struct zsecRangeLayout_t {
	idVec3 shooter, mover, goal, playerCrate, flankCrate;
};

bool DrillFloor( const idVec3 &pad, const idBounds &box, idVec3 &spot, float abovePad=42.f ) {
	trace_t floor;
	gameLocal.clip.TraceBounds( floor, pad + idVec3(0,0,abovePad), pad - idVec3(0,0,12), box, MASK_MONSTERSOLID, NULL );
	if ( floor.fraction <= 0.0f || floor.fraction >= 1.0f || floor.c.normal.z < 0.7f ||
		 idMath::Fabs(floor.endpos.z-pad.z) > 8.0f ) return false;
	spot = floor.endpos + idVec3(0,0,0.5f);
	const idTraceModel shape( box );
	const idClipModel hull( shape );
	return !gameLocal.clip.Contents( spot, &hull, mat3_identity, MASK_MONSTERSOLID | CONTENTS_CORPSE, NULL ) &&
	       !CampaignHordes::ReservedActorAt( box + spot );
}

// Keep the old 1.6 tree available for save restoration. Heavy targets
// have their own navigation files and reserve larger pads below.
const char *const moduleConsoleName = "range_module_console";
const char *const moduleConsoleGui = "guis/reprisal_grapple.gui";
const char *const impactConsoleName = "range_impact_console";
const char *const impactConsoleGui = "guis/reprisal_impact_arsenal.gui";
struct moduleTarget_t {
	const char *command;
	const char *definition;
};
const moduleTarget_t moduleTargets[] = {
	{ "zombie",    "monster_zombie_maint" },
	{ "imp",       "monster_demon_imp" },
	{ "maggot",    "monster_demon_maggot" },
	{ "commando",  "monster_zombie_commando" },
	{ "revenant",  "monster_demon_revenant" },
	{ "pistol",    "monster_zsec_pistol" },
	{ "smg",       "monster_zsec_machinegun" },
	{ "shotgun",   "monster_zsec_shotgun" },
	{ "plasma",    "monster_zsec_plasma" },
	{ "shield",    "monster_zsec_shield" },
	{ "pinky",     "monster_demon_pinky" },
	{ "manc",      "monster_demon_mancubus" },
	{ "caco",      "monster_flying_cacodemon" },
	{ "finishknee","monster_demon_revenant" },
	{ "finishrev", "monster_demon_revenant" },
	{ "finishjaw", "monster_demon_pinky" },
	{ "finisheye", "monster_flying_cacodemon" },
	{ "finishsaw", "monster_zombie_maint" },
	{ "finishrip", "monster_demon_imp" },
	{ "finishclash","monster_demon_maggot" },
	{ "finishgut", "monster_demon_mancubus" },
	{ "finishsnap","monster_demon_hellknight" }
};

// Doom 3 saves the resolved text of every window. Reparse only on entry
// from a different language (or an old, unmarked save), after deserialization.
// Keep the GUI object itself: the player may be looking at it in the save.
void RestoreRangeLanguage( idEntity &panel, const char *path, bool restored ) {
	idUserInterface *gui = panel.GetRenderEntity()->gui[0];
	if ( !gui || idStr::IcmpPath(gui->Name(),path) ) return;
	const idStr language = cvarSystem->GetCVarString("sys_lang");
	const bool lab=!idStr::IcmpPath(path,"guis/reprisal_range_master.gui");
	const bool perf=!idStr::IcmpPath(path,"guis/reprisal_fps.gui");
	if ( restored && (language.Icmp(gui->GetStateString("range_language")) ||
	     (lab && !gui->GetStateBool("rp_field_page")) || (perf && !gui->GetStateBool("rp_stress_menu"))) ) {
		const bool finishers = gui->GetStateBool("range_finishers");
		const bool scenes = gui->GetStateBool("range_scenes");
		const bool field = gui->GetStateBool("range_field");
		const bool extra=gui->GetStateBool("range_encounter");
		if ( !gui->InitFromFile(path) ) return;
		if ( extra ) gui->HandleNamedEvent("showEncounter");
		else if ( field ) gui->HandleNamedEvent("showField");
		else if ( scenes ) gui->HandleNamedEvent("showScenes");
		else if ( finishers ) gui->HandleNamedEvent("showFinishers");
	}
	gui->SetStateString( "range_language", language.c_str() );
	if(perf) gui->SetStateBool("rp_stress_menu",true);
	if(lab) gui->SetStateBool("rp_field_page",true);
}

void ModuleConsoleStatus( idEntity &panel, const char *message ) {
	idUserInterface *gui = panel.GetRenderEntity()->gui[0];
	if ( !gui ) return;
	if ( panel.name=="range_trauma_console" ) gui->SetStateString("trauma_mode",common->GetLanguageDict()->GetString(
		panel.spawnArgs.GetBool("reprisal_manual")?"#str_91420":"#str_91414"));
	gui->SetStateString( "range_status", common->GetLanguageDict()->GetString( message ) );
	gui->StateChanged( gameLocal.time );
	panel.UpdateVisuals();
}

void UseModuleConsole( idPlayer &player, idEntity &panel, const idToken &choice ) {
	const bool reset = !choice.Icmp( "reset" );
	const moduleTarget_t *subject = NULL;
	for ( const auto &entry : moduleTargets ) {
		if ( !choice.Icmp( entry.command ) ) { subject = &entry; break; }
	}
	if ( !subject && !reset ) return;
	if ( gameLocal.time < panel.spawnArgs.GetInt( "reprisal_next_trial" ) ) return;
	player.spawnArgs.Delete("reprisal_watch_lab");
	player.spawnArgs.Delete("reprisal_demon_queue");
	panel.spawnArgs.SetInt( "reprisal_next_trial", gameLocal.time + 350 );

	const int deskId = gameLocal.GetSpawnId( &panel );
	int active = 0;
	bool formation = false;
	for ( int i = 0; i < gameLocal.num_entities; ++i ) {
		const idEntity *ent = gameLocal.entities[i];
		if ( !ent || ent->spawnArgs.GetInt( "reprisal_test_desk" ) != deskId ) continue;
		if ( ent->spawnArgs.GetBool("reprisal_finisher_lane") ) formation = true;
		if ( ent->health > 0 && !ent->IsHidden() && ent->IsType( idAI::Type ) ) ++active;
	}
	// A finisher formation is one exercise. Never mix it with free targets.
	const bool practice=!idStr::Icmpn(choice.c_str(),"finish",6);
	if ( formation || practice ) active = 0;
	if ( !reset && active >= 4 ) {
		ModuleConsoleStatus( panel, "#str_91058" );
		return;
	}

	// Keep the default imp and zombie encounter for a walk-in visit. Choosing
	// a drill takes over that lane, so stepping forward won't call a second wave.
	if ( idEntity *line = gameLocal.FindEntity( "range_firing_line" ) ) {
		line->GetPhysics()->SetContents( 0 );
		line->PostEventMS( &EV_Remove, 0 );
	}
	if ( reset || !active ) {
		ClearTrialEntities( deskId );
		RefillRangeAmmo( player, &panel );
		if ( formation || reset ) {
			if ( idEntity *lab = gameLocal.FindEntity( impactConsoleName ) ) ModuleConsoleStatus( *lab, "#str_91059" );
		}
	}
	if ( reset ) {
		player.health = player.inventory.maxHealth;
		player.inventory.armor = player.inventory.maxarmor;
		ModuleConsoleStatus( panel, "#str_91059" );
		return;
	}

	// Try a different lane for each additional actor. Check standing room,
	// dead bodies and reserved spawn points before creating the AI.
	const idVec3 pads[] = {
		idVec3(452,0,1), idVec3(524,132,1), idVec3(532,-134,1), idVec3(643,0,1),
		idVec3(390,124,1), idVec3(395,-124,1), idVec3(654,146,1), idVec3(658,-146,1)
	};
	const bool flying=!choice.Icmp("finisheye") || !choice.Icmp("caco");
	const bool pinky=!choice.Icmp("finishjaw") || !choice.Icmp("pinky");
	const bool knight=!choice.Icmp("finishsnap");
	const float half=(!choice.Icmp("manc") || !choice.Icmp("finishgut")) ? 62.f : (knight || pinky) ? 48.f : flying ? 34.f : 26.f;
	const idBounds box( idVec3(-half,-half,0), idVec3(half,half,flying?120:half>40?98:85) );
	const int count = sizeof(pads) / sizeof(pads[0]);
	idVec3 spot;
	for ( int i = 0; i < count; ++i ) {
		if ( !DrillFloor( pads[(active+i)%count], box, spot ) ) continue;
		idDict args;
		args.Set( "classname", subject->definition );
		if ( flying ) spot.z+=24;
		if ( practice ) {
			args.SetBool("reprisal_finisher_lane",true);
			args.SetBool("ignore_flashlight",true);
			args.SetBool(flying?"reprisal_wing_drill":"reprisal_impact_dummy",true);
		}
		args.SetInt( "reprisal_test_desk", deskId );
		args.SetVector( "origin", spot );
		args.SetFloat( "angle", (player.GetPhysics()->GetOrigin()-spot).ToYaw() );
		if ( !choice.Icmp( "pistol" ) ) {
			// Preserve the disarm drill, including the rounds in a dropped pistol.
			const idDict *pistol = gameLocal.FindEntityDefDict( "weapon_pistol", false );
			const int rounds = pistol ? pistol->GetInt( "clipSize", "15" ) : 15;
			args.SetBool( "reprisal_range_pistol", true );
			args.SetInt( "reprisal_range_clip", rounds );
			args.SetInt( "reprisal_range_rounds", rounds );
		}
		idEntity *target = NULL;
		if ( !gameLocal.SpawnEntityDef( args, &target ) || !target ) {
			ModuleConsoleStatus( panel, "#str_91060" );
			return;
		}
		ActivateRangeTarget( target, player );
		const char *kit=!choice.Icmp("finishsaw") ? "weapon_chainsaw" :
			(!choice.Icmp("finishknee") || !choice.Icmp("finishrip") || !choice.Icmp("finishclash") ||
			 !choice.Icmp("finishgut") || knight) ? "weapon_fists" : !choice.Icmp("finishrev") ? "weapon_pistol" : NULL;
		if ( kit ) {
			const int slot=player.SlotForWeapon(kit);
			if ( slot>=0 && slot<MAX_WEAPONS ) {
				if ( !(player.inventory.weapons&(1<<slot)) ) player.Give("weapon",kit);
				player.SelectWeapon(slot,true);
			}
		}
		ModuleConsoleStatus( panel, practice ? "#str_91169" : "#str_91057" );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Module range: %s (%s) at %s, live %d\n",
			subject->definition, target->GetName(), spot.ToString(1), active+1 );
		return;
	}
	ModuleConsoleStatus( panel, "#str_91061" );
}

// Left to right, looking downrange. Names also identify the untagged fixtures
// in the original Last Stand and Glory Kill Trio saves.
enum finisherPose_t { DRILL_STANDING, DRILL_SEATED, DRILL_CRAWLING, DRILL_FIRE, DRILL_TETHER, DRILL_FEAR, DRILL_OBSERVER };
struct finisherLane_t {
	const char *name, *definition;
	int x, y, halfWidth, yaw;
	finisherPose_t pose;
};
const finisherLane_t finisherLanes[] = {
	{ "practice_zombie", "monster_zombie_maint", 685, 137, 24, 180, DRILL_STANDING },
	{ "practice_guard",  "monster_zsec_pistol",  775,  66, 20, 180, DRILL_STANDING },
	{ "seat_actor",      "monster_zsec_pistol",  754,   0, 20, 180, DRILL_SEATED },
	{ "practice_slide",  "monster_zombie_maint", 775, -66, 24, 180, DRILL_STANDING },
	{ "practice_imp",    "monster_demon_imp",    685,-137, 24, 180, DRILL_STANDING }
};
const int laneCount = sizeof(finisherLanes) / sizeof(finisherLanes[0]);
// The open-floor trio has the same facing and spacing as the original save.
// Keep the floor behind each actor clear for side and rear approaches.
const finisherLane_t staggerTrio[] = {
	{ "practice_zombie", "monster_zombie_maint", 443, 45, 24, 209, DRILL_STANDING },
	{ "practice_guard",  "monster_zsec_pistol",  375,  0, 20, 180, DRILL_STANDING },
	{ "practice_imp",    "monster_demon_imp",    443,-45, 24, 151, DRILL_STANDING }
};
const finisherLane_t crawlLane =
	{ "practice_crawler", "monster_zombie_maint", 414, 0, 24, 180, DRILL_CRAWLING };
const finisherLane_t fireLane =
	{ "practice_backfire", "monster_demon_imp", 419, 0, 24, 180, DRILL_FIRE };
const finisherLane_t twinLane =
	{ "practice_double", "monster_demon_maggot", 419, 0, 27, 180, DRILL_STANDING };
// These are alternatives at one pad, never a four-actor formation. Keep
// the original name for saves that already have a live hook target.
const finisherLane_t pullLanes[] = {
	{ "practice_impaler", "monster_zombie_maint", 560, 0, 24, 180, DRILL_TETHER },
	{ "practice_impaler", "monster_demon_imp",    560, 0, 24, 180, DRILL_TETHER },
	{ "practice_impaler", "monster_zsec_pistol",  560, 0, 20, 180, DRILL_TETHER },
	{ "practice_impaler", "monster_demon_maggot", 560, 0, 27, 180, DRILL_TETHER }
};
const finisherLane_t sceneLane =
	{ "practice_environment", "monster_zombie_maint", 532, 0, 24, 180, DRILL_STANDING };
const finisherLane_t fearLanes[] = {
	{ "practice_witness_mark", "monster_zombie_maint", 465, 0, 24, 180, DRILL_FEAR },
	{ "practice_hesitate", "monster_zombie_maint", 562, 65, 24, 214, DRILL_OBSERVER },
	{ "practice_recoil", "monster_zsec_pistol", 600, 0, 20, 180, DRILL_OBSERVER },
	{ "practice_roar", "monster_demon_imp", 562, -65, 24, 146, DRILL_OBSERVER }
};
struct finisherDrill_t {
	const char *command, *ready;
	const finisherLane_t *lanes;
	int count;
	bool UsesImpaler() const { return count == 1 && lanes[0].pose == DRILL_TETHER; }
};
const finisherLane_t axeLanes[] = {
	{ "axe_face","monster_zombie_maint",416,0,24,180,DRILL_STANDING },
	{ "axe_left","monster_zsec_pistol",416,0,23,90,DRILL_STANDING },
	{ "axe_right","monster_demon_imp",416,0,24,270,DRILL_STANDING },
	{ "axe_rear","monster_zombie_maint",416,0,24,0,DRILL_STANDING },
	{ "axe_guard","monster_zsec_shield",416,0,26,180,DRILL_STANDING },
	{ "axe_shot","monster_zsec_machinegun",416,0,23,180,DRILL_STANDING },
	{ "axe_grip","monster_zombie_commando",416,0,30,180,DRILL_STANDING },
	{ "axe_edge1","monster_zombie_maint",391,-54,23,130,DRILL_STANDING },
	{ "axe_edge2","monster_zombie_maint",429,0,23,180,DRILL_STANDING },
	{ "axe_edge3","monster_zombie_maint",391,54,23,230,DRILL_STANDING }
};
const finisherDrill_t finisherDrills[] = {
	{ "axfront", "#str_91440", &axeLanes[0], 1 },
	{ "axleft", "#str_91440", &axeLanes[1], 1 },
	{ "axright", "#str_91440", &axeLanes[2], 1 },
	{ "axrear", "#str_91440", &axeLanes[3], 1 },
	{ "axhook", "#str_91440", &axeLanes[4], 1 },
	{ "axshot", "#str_91441", &axeLanes[5], 1 },
	{ "axbite", "#str_91442", &axeLanes[6], 1 },
	{ "axedge", "#str_91442", &axeLanes[7], 3 },
	{ "cabinet", "#str_91149", &sceneLane, 1 },
	{ "steps", "#str_91150", &sceneLane, 1 },
	{ "corner", "#str_91151", &sceneLane, 1 },
	{ "bench", "#str_91152", &sceneLane, 1 },
	{ "crate", "#str_91153", &sceneLane, 1 },
	{ "witness", "#str_91154", fearLanes, 4 },
	{ "glass",   "#str_91110", &finisherLanes[0], 1 },
	{ "slam",    "#str_91111", &finisherLanes[1], 1 },
	{ "seat",    "#str_91112", &finisherLanes[2], 1 },
	{ "slide",   "#str_91113", &finisherLanes[3], 1 },
	{ "rail",    "#str_91114", &finisherLanes[4], 1 },
	{ "allfive", "#str_91115", finisherLanes, laneCount },
	{ "backfire", "#str_91123", &fireLane, 1 },
	{ "twins",    "#str_91124", &twinLane, 1 },
	{ "impaler",     "#str_91130", &pullLanes[0], 1 },
	{ "pullimp",     "#str_91114", &pullLanes[1], 1 },
	{ "pullguard",   "#str_91131", &pullLanes[2], 1 },
	{ "pullmaggot",  "#str_91132", &pullLanes[3], 1 },
	{ "crawler", "#str_91118", &crawlLane, 1 },
	{ "trio",    "#str_91119", staggerTrio, sizeof(staggerTrio)/sizeof(staggerTrio[0]) }
};
struct finisherProp_t {
	const finisherLane_t *lane;
	const char *name, *model;
	int y;
	bool pane;
};
const finisherProp_t finisherProps[] = {
	{ &finisherLanes[0], "range_safety_frame", "test_frame",    137, false },
	{ &finisherLanes[0], "range_safety_pane",  "safety_glass",  137, true  },
	{ &finisherLanes[4], "range_safety_rail",  "safety_rail",  -137, false }
};

void OwnFinisherObjects( const idEntity &desk ) {
	const int owner = gameLocal.GetSpawnId( &desk );
	auto tag = [owner]( idEntity *ent ) {
		ent->spawnArgs.SetInt( "reprisal_test_desk", owner );
		ent->spawnArgs.SetBool( "reprisal_finisher_lane", true );
	};
	auto ownActor = [&tag]( const finisherLane_t &lane ) {
		idEntity *ent = gameLocal.FindEntity( lane.name );
		if ( ent && ent->IsType(idAI::Type) && !idStr::Icmp( ent->GetEntityDefName(), lane.definition ) ) tag(ent);
	};
	for ( const auto &lane : finisherLanes ) ownActor(lane); // also matches the three original practice names
	ownActor(sceneLane);
	for ( const auto &lane : fearLanes ) ownActor(lane);
	ownActor(crawlLane);
	ownActor(fireLane);
	ownActor(twinLane);
	for ( const auto &lane : pullLanes ) ownActor(lane);
	for ( const auto &prop : finisherProps ) {
		idEntity *ent = gameLocal.FindEntity( prop.name );
		if ( ent && !idStr::IcmpPath( ent->spawnArgs.GetString("model"), va("models/reprisal/range/%s.ase",prop.model) ) ) tag(ent);
	}
}

// Only range furnishings are spawned. Campaign finishers query the real scene.
bool FurnishStation( const char *choice, int desk ) {
	const bool display=!idStr::Icmp(choice,"cabinet");
	const char *model=display?"display_case":!idStr::Icmp(choice,"steps")?"test_steps":
		!idStr::Icmp(choice,"corner")?"test_corner":!idStr::Icmp(choice,"bench")?"workbench":"cargo_crate";
	for ( int i=0; i<(display?2:1); ++i ) {
		idDict a;
		a.Set("classname",i?"func_fracture":"func_static");
		a.Set("name",i?"range_case_glass":"range_scenery");
		a.Set("model",va("models/reprisal/range/%s.ase",i?"safety_glass":model));
		a.SetVector("origin",idVec3(560,0,0));
		a.SetInt("reprisal_test_desk",desk);
		a.SetBool("reprisal_finisher_lane",true);
		a.SetBool("solid",true);
		if ( i ) {
			a.SetInt("health",12);
			a.SetInt("maxShardArea",235);
			a.SetInt("maxShatterRadius",80);
			a.SetInt("minShatterRadius",37);
		}
		idEntity *e=NULL;
		if ( !gameLocal.SpawnEntityDef(a,&e) || !e ) return false;
	}
	return true;
}

bool StartFinisherDrill( idPlayer &player, idEntity &panel, int owner, const finisherDrill_t &drill ) {
	// Validate the full formation before creating anything. A railing or
	// glass pane gets its own collision and must be replaced on every replay.
	idVec3 pads[laneCount];
	if ( drill.count > laneCount ) return false;
	const bool stage=drill.lanes==&sceneLane;
	if ( stage && !FurnishStation(drill.command,owner) ) {
		ModuleConsoleStatus(panel,"#str_91060");
		return false;
	}
	const int z=stage && !idStr::Icmp(drill.command,"steps") ? 46 : 1;
	for ( int i=0; i<drill.count; ++i ) {
		const finisherLane_t &lane = drill.lanes[i];
		const int w = lane.halfWidth;
		const idBounds box( idVec3(-w,-w,0), idVec3(w,w,76) );
		if ( gameLocal.FindEntity(lane.name) || !DrillFloor(idVec3(lane.x,lane.y,z),box,pads[i]) ) {
			ModuleConsoleStatus( panel, "#str_91061" );
			return false;
		}
	}
	idDict base;
	base.SetInt( "reprisal_test_desk", owner );
	base.SetBool( "reprisal_finisher_lane", true );
	for ( const auto &prop : finisherProps ) {
		bool needed = false;
		for ( int i=0; i<drill.count; ++i ) if ( &drill.lanes[i] == prop.lane ) needed = true;
		if ( !needed ) continue;
		idDict args = base;
		args.Set( "classname", prop.pane ? "func_fracture" : "func_static" );
		args.Set( "name", prop.name );
		args.Set( "model", va("models/reprisal/range/%s.ase",prop.model) );
		args.SetVector( "origin", idVec3(710,prop.y,0) );
		args.SetBool( "solid", true );
		if ( prop.pane ) {
			args.SetInt( "health", 12 );
			args.SetInt( "maxShardArea", 280 );
			args.SetInt( "maxShatterRadius", 43 );
			args.SetInt( "minShatterRadius", 22 );
		}
		idEntity *ent = NULL;
		if ( gameLocal.FindEntity(prop.name) || !gameLocal.SpawnEntityDef(args,&ent) || !ent ) {
			ModuleConsoleStatus( panel, "#str_91060" );
			return false;
		}
	}
	for ( int i=0; i<drill.count; ++i ) {
		const finisherLane_t &lane = drill.lanes[i];
		idDict args = base;
		args.Set( "classname", lane.definition );
		args.Set( "name", lane.name );
		args.SetVector( "origin", pads[i] );
		args.SetFloat( "angle", lane.yaw );
		args.SetBool( "ignore_flashlight", true );
		args.SetBool( "reprisal_impact_dummy", true );
		if ( drill.lanes==&axeLanes[6] || drill.lanes==&axeLanes[7] ) {
			args.Delete("reprisal_finisher_lane");
			if ( drill.lanes==&axeLanes[6] ) {
				args.SetInt("health",40);
				args.SetBool("axeHeavy",true);
			}
		}
		if ( lane.pose == DRILL_SEATED ) args.SetBool( "reprisal_range_seated", true );
		if ( lane.pose == DRILL_FIRE ) args.SetBool("reprisal_range_backfire",true);
		if ( lane.pose == DRILL_TETHER ) args.SetBool("reprisal_range_tether",true);
		if ( lane.pose == DRILL_FEAR ) args.SetBool("reprisal_fear_demo",true);
		if ( lane.pose == DRILL_OBSERVER ) args.SetBool("reprisal_fear_witness",true);
		if ( lane.pose == DRILL_CRAWLING ) args.SetBool( "reprisal_range_crawler", true );
		idEntity *target = NULL;
		if ( !gameLocal.SpawnEntityDef(args,&target) || !target || !target->IsType(idAI::Type) ) {
			ModuleConsoleStatus( panel, "#str_91060" );
			return false;
		}
		if ( lane.pose == DRILL_CRAWLING && !static_cast<idAI *>(target)->CanCrawl() ) {
			ModuleConsoleStatus( panel, "#str_91060" );
			return false;
		}
		ActivateRangeTarget( target, player );
	}
	if ( !idStr::Icmpn(drill.command,"ax",2) && idStr::Icmp(drill.command,"axshot") ) {
		if ( !(player.inventory.weapons&(1<<FIRE_AXE_SLOT)) ) player.Give("weapon","weapon_fireaxe");
		player.SelectWeapon(FIRE_AXE_SLOT,false);
	}
	if ( drill.UsesImpaler() ) {
		// Supply the actual imported module only within the practice map.
		const int slot=player.SlotForWeapon("weapon_shotgun_double");
		if ( slot<0 || slot>=MAX_WEAPONS ) return false;
		if ( !(player.inventory.weapons & (1<<slot)) ) player.Give("weapon","weapon_shotgun_double");
		if ( !(player.inventory.weapons & (1<<slot)) ) {
			ModuleConsoleStatus(panel,"#str_91126");
			return false;
		}
		player.spawnArgs.SetBool("reprisal_doomstick_hook_owned",true);
		player.spawnArgs.Delete("reprisal_hook_ready");
		player.SelectWeapon(slot,true);
	}
	ModuleConsoleStatus( panel, drill.ready );
	return true;
}

// Shared test ownership makes Reset safe even during a cast or a live fuse.
enum fieldTest_t { FIELD_NONE, FIELD_KICK, FIELD_RETURN, FIELD_RAM, FIELD_SMEAR,
	FIELD_RISE, FIELD_DEMON, FIELD_JAW, FIELD_BLEED, FIELD_RIBS, FIELD_BURN,
	FIELD_PITCH, FIELD_DROP, FIELD_SWEEP, FIELD_PARRY, FIELD_TWICE, FIELD_LAMP,
	FIELD_ROOF, FIELD_DUCT, FIELD_MARINE, FIELD_ECHO, FIELD_SKIN, FIELD_GUT };
static fieldTest_t FieldTest( const idToken &choice ) {
	const char *const names[]={"","punt","returnfrag","ram","smear","revive","raiseimp","jaw","pulse","ribs","bones","grenadier","fumble","sweep","parry","twice","lamp","roof","duct","marine","echo","skin","viscera"};
	for ( int i=1;i<sizeof(names)/sizeof(names[0]);i++ )
		if ( !choice.Icmp(names[i]) ) return static_cast<fieldTest_t>(i);
	return FIELD_NONE;
}

static bool StartEncounter( idPlayer &p, idEntity &panel, int owner, fieldTest_t test ) {
	const bool frag=test==FIELD_PITCH || test==FIELD_DROP;
	const bool prop=test==FIELD_DUCT || test==FIELD_ECHO;
	const bool marine=test==FIELD_MARINE;
	const bool imp=test==FIELD_ROOF || test==FIELD_PARRY;
	const bool gunner=frag || test==FIELD_LAMP;
	const bool pair=test==FIELD_TWICE;
	const idBounds box=test==FIELD_GUT ? idBounds(idVec3(-62,-62,0),idVec3(62,62,99)) :
		idBounds(idVec3(-24,-24,0),idVec3(24,24,87));
	for ( int i=0;i<(pair?2:1);++i ) {
		idVec3 spot;
		if ( !DrillFloor(idVec3(frag?530:prop?744:398,pair?(i?25:-25):0,1),box,spot) ) return false;
		idDict a;
		a.Set("name",va("range_impact_%i",i));
		a.SetInt("reprisal_test_desk",owner);
		a.SetFloat("angle",180);
		a.Set("classname",prop?"func_static":marine?"env_ragdoll_marine1":gunner?"monster_zsec_machinegun":
			test==FIELD_GUT?"monster_demon_mancubus":imp?"monster_demon_imp":"monster_zombie_maint");
		if ( prop ) {
			spot.z+=test==FIELD_DUCT?31:80;
			a.SetFloat("angle",-90);
			a.Set("model","models/mapobjects/utility/vent/vent.lwo");
			a.SetBool("solid",false);
		} else if ( marine ) {
			spot.z+=22;
			a.SetBool("sleep",false);
		} else if ( frag ) {
			a.SetBool("reprisal_grenadier",true);
			a.SetBool("reprisal_lab_frag",true);
			a.SetInt("reprisal_frag_check",gameLocal.time+1600);
			a.SetBool("reprisal_lab_wait",true);
		} else if ( test==FIELD_ROOF ) {
			a.SetBool("reprisal_perch",true); a.SetBool("reprisal_lab_perch",true);
		} else if ( test!=FIELD_PARRY ) {
			a.SetBool("reprisal_impact_dummy",true);
			if ( pair ) a.SetBool("reprisal_finisher_lane",true);
			if ( test==FIELD_LAMP ) { a.SetInt("health",20); a.SetBool("reprisal_lab_lamp",true); }
			if ( test==FIELD_SKIN || test==FIELD_SWEEP ) a.SetInt("health",175);
		}
		a.SetVector("origin",spot);
		idEntity *e=NULL;
		if ( !gameLocal.SpawnEntityDef(a,&e) || !e ) return false;
		if ( prop || marine ) {
			e->spawnArgs.SetInt("reprisal_demo_event",marine?2:test==FIELD_DUCT?1:3);
			p.spawnArgs.SetInt("reprisal_demo_id",gameLocal.GetSpawnId(e));
			p.spawnArgs.SetInt("reprisal_demo_at",gameLocal.time+(marine?3650:1800));
			if ( prop ) e->StartSoundShader(declManager->FindSound("al2_maggot_rattlecage"),SND_CHANNEL_BODY,0,false,NULL);
		} else ActivateRangeTarget(e,p);
	}
	ModuleConsoleStatus(panel,va("#str_%d",91348+test-FIELD_PITCH));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Encounter %d ready\n",test);
	return true;
}

static bool StartFieldTest( idPlayer &player, idEntity &panel, int owner, fieldTest_t test ) {
	if ( test>=FIELD_PITCH ) return StartEncounter(player,panel,owner,test);
	const bool rite=test==FIELD_RISE || test==FIELD_DEMON;
	const bool frag=test==FIELD_KICK || test==FIELD_RETURN;
	const int count=rite || test==FIELD_JAW ? 2 : test==FIELD_RAM ? 3 : 1;
	const idBounds box(idVec3(-25,-25,0),idVec3(25,25,82));
	idEntity *first=NULL;
	for ( int i=0;i<count;++i ) {
		const bool caster=rite && i==1;
		const bool imp=(test==FIELD_DEMON && !i) || (test==FIELD_JAW && i);
		const idVec3 pad=rite ? (caster ? idVec3(600,-82,1) : idVec3(407,10,1)) :
			frag ? idVec3(655,0,1) : test==FIELD_RAM ? idVec3(370+i*72,i==1 ? -14 : 14,1) :
			test==FIELD_SMEAR ? idVec3(756,66,1) : test==FIELD_JAW ? idVec3(384,i ? -58 : 58,1) : idVec3(390,0,1);
		idVec3 spot;
		if ( !DrillFloor(pad,box,spot) ) return false;
		idDict args;
		args.Set("classname",caster ? "monster_demon_archvile" : imp ? "monster_demon_imp" : "monster_zombie_maint");
		args.Set("name",va("range_impact_%i",i));
		args.SetInt("reprisal_test_desk",owner);
		args.SetVector("origin",spot);
		args.SetFloat("angle",caster ? (first->GetPhysics()->GetOrigin()-spot).ToYaw() : 180.f);
		if ( caster ) {
			args.SetBool("reprisal_test_hold",true);
			args.SetBool("reprisal_field_rite",true);
			args.SetInt("reprisal_test_imp",gameLocal.GetSpawnId(first));
			args.SetInt("reprisal_trial_ready",gameLocal.time+1900);
		} else {
			args.SetBool("reprisal_impact_dummy",true);
			if ( test==FIELD_JAW || test==FIELD_BLEED || test==FIELD_RAM ) args.SetInt("health",160);
		}
		idEntity *target=NULL;
		if ( !gameLocal.SpawnEntityDef(args,&target) || !target || !target->IsType(idAI::Type) ) return false;
		ActivateRangeTarget(target,player);
		if ( !i ) first=target;
		if ( rite && !caster ) {
			target->spawnArgs.Delete("reprisal_impact_dummy");
			target->Damage(gameLocal.world,gameLocal.world,idVec3(.95f,.25f,0),"damage_reprisal_stomp",float(target->health+1),INVALID_JOINT);
			if ( target->health>0 ) return false;
		}
	}
	if ( frag ) {
		const idVec3 start(286,0,12), aim(1,0,0);
		idVec3 floor;
		if ( !DrillFloor(idVec3(286,0,1),idBounds(idVec3(-5,-5,0),idVec3(5,5,18)),floor) ) return false;
		idDict args;
		args.Set("classname","projectile_grenade");
		args.SetInt("reprisal_test_desk",owner);
		args.Set("name","range_grenade");
		args.SetFloat("fuse",8.f);
		args.SetVector("velocity",aim);
		args.SetBool("reprisal_grenade_enemy_contact",true);
		idEntity *entity=NULL;
		if ( !gameLocal.SpawnEntityDef(args,&entity) || !entity || !entity->IsType(idProjectile::Type) ) return false;
		idProjectile *grenade=static_cast<idProjectile*>(entity);
		grenade->Create(test==FIELD_KICK ? static_cast<idEntity*>(&player) : first,start,aim);
		grenade->Launch(start,aim,vec3_origin);
	}
	ModuleConsoleStatus(panel,va("#str_%d",91324+int(test)-1));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field lab %i ready at %d\n",int(test),gameLocal.time);
	return true;
}

// The range uses game time for the performance scene and wall time only for
// sampling completed frames. No save layout changes and no per-frame files.
static idCVar rangeRun("g_rangeBenchmark","0",CVAR_GAME|CVAR_INTEGER|CVAR_NOCHEAT,
	"Module range: 1 quick benchmark, 2 endurance run, -1 cancel",-1,2);
static idCVar stressMinutes("g_rangeStressMinutes","120",CVAR_GAME|CVAR_INTEGER|CVAR_NOCHEAT,
	"Minutes for the console endurance run (the panel runs the full two hours)",1,120);
static int RangePrivateMB() {
#ifdef _WIN32
	PROCESS_MEMORY_COUNTERS_EX info={};
	info.cb=sizeof(info);
	if ( GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info),sizeof(info)) )
		return int(info.PrivateUsage/(1024*1024));
#endif
	return 0;
}
struct rangeBench_t {
	int start,owner,round,shot,frames,kills;
	int duration,initialMB,peakMB,currentMB,nextSample;
	// Quarter-millisecond bins keep the two-hour run bounded at any frame rate.
	int bins[4097];
	bool endurance;
	bool active;
	int slots[4];
	double previous,elapsed,worst;
	float ms[32768];
	// Overwrite just one short CSV per stress run. Checkpoint each minute
	// and close immediately so an abnormal exit leaves the last good sample.
	void Checkpoint(const char *state,bool first=false) {
		if (!endurance) return;
		const char *path="range-stress.csv";
		idFile *file=first ? fileSystem->OpenFileWrite(path) : fileSystem->OpenFileAppend(path,false,"fs_savepath");
		if(!file) return;
		if(first) file->Printf("state,game_seconds,private_MiB,peak_MiB,delta_MiB,kills,casings,frames,wall_ms\n");
		file->Printf("%s,%d,%d,%d,%d,%d,%d,%d,%d\n",state,Max(0,gameLocal.time-start)/1000,
			currentMB,peakMB,currentMB-initialMB,kills,SpentCasings::CaseCount(),frames,int(elapsed));
		fileSystem->CloseFile(file);
	}
	void Reset() { if (active) Checkpoint("interrupted"); active=false; }
	void Stop( const char *why ) {
		if ( !active ) return;
		active=false;
		ClearTrialEntities(owner);
		idEntity *panel=gameLocal.FindEntity("range_effects_console");
		if ( why ) {
			Checkpoint("cancelled");
			if ( panel ) ModuleConsoleStatus(*panel,why);
			gameLocal.Printf("Range benchmark cancelled (%s)\n",why);
			return;
		}
		if ( !endurance ) std::sort(ms,ms+frames);
		const int tail=Max(1,(frames+99)/100);
		double slow=0, p99=0;
		if ( endurance ) {
			int left=tail;
			for ( int i=4096; i>=0 && left; --i ) if ( bins[i] ) {
				const int n=Min(left,bins[i]);
				p99=(i+.5)*.25;
				slow+=p99*n;
				left-=n;
			}
			currentMB=RangePrivateMB();
			peakMB=Max(peakMB,currentMB);
			Checkpoint("complete");
			gameLocal.Printf("Range endurance completed %d min, private MiB %d -> %d, peak %d, cases %d\n",
				duration/60000,initialMB,currentMB,peakMB,SpentCasings::CaseCount());
		} else {
			for ( int i=0;i<tail;++i ) slow+=ms[frames-1-i];
			p99=ms[frames-tail];
		}
		const double avg=1000.0*frames/elapsed, low=1000.0*tail/slow;
		const idStr score=va("%.1f FPS  /  1%% %.1f",avg,low);
		if ( panel ) {
			const int requested=cvarSystem->GetCVarInteger("g_adaptiveGore");
            const int cap=cvarSystem->GetCVarInteger("com_remakeFPS");
            const int hz=(requested==30 || requested==120)?requested:60;
            const double target=(cap>0 && cap<hz)?cap:hz;
            // Do not suggest raising detail if the current run already sheds effects.
            int tier=(avg<target*.80 || low<target*.46)?0:(avg<target*.96 || low<target*.68)?1:
                (avg>=target*1.35 && low>=target*.95 && !GorePressure())?3:2;
            if (g_performanceMode.GetBool() && tier>1) tier=1;
            ModuleConsoleStatus(*panel,va("#str_%d",93928+tier));
            gameLocal.Printf("Range recommended FX %s (target %.0f)\n",common->GetLanguageDict()->GetString(va("#str_%d",93928+tier)),target);
			auto *ui=panel->GetRenderEntity()->gui[0];
			if ( ui ) {
				ui->SetStateString("lab_score",score);
				ui->SetStateString("lab_ms",endurance && initialMB ? va("MiB   %d  >  %d    /    MAX %d",initialMB,currentMB,peakMB) :
					va("%.2f ms   /   P99 %.2f ms",elapsed/frames,p99));
				ui->StateChanged(gameLocal.time);
			}
		}
		gameLocal.Printf("Range benchmark | %dx%d | gore %d | %d kills | %d frames in %.2f s | avg %.2f FPS | 1%% low %.2f FPS | mean %.2f ms | P99 %.2f ms | max %.2f ms\n",
			renderSystem->GetScreenWidth(),renderSystem->GetScreenHeight(),g_goreQuality.GetInteger(),kills,frames,elapsed*.001,avg,low,elapsed/frames,p99,worst);
	}
	void Start( idPlayer &p, bool stress ) {
		idEntity *desk=gameLocal.FindEntity(moduleConsoleName);
		idEntity *panel=gameLocal.FindEntity("range_effects_console");
		if ( !desk || !panel || gameLocal.isMultiplayer || gameLocal.inCinematic || p.health<=0 || p.objectiveSystemOpen ) return;
		if ( p.GetPhysics()->GetOrigin().x>206 ) { ModuleConsoleStatus(*panel,"#str_91366"); return; }
		owner=gameLocal.GetSpawnId(desk);
		ClearTrialEntities(owner);
		p.spawnArgs.Delete("reprisal_demo_at"); p.spawnArgs.Delete("reprisal_demo_id");
		start=gameLocal.time; round=-2; shot=frames=kills=0; previous=elapsed=worst=0;
		endurance=stress;
		duration=stress?stressMinutes.GetInteger()*60000+3000:15000;
		initialMB=currentMB=peakMB=0;
		nextSample=3000;
		memset(bins,0,sizeof(bins));
		active=true;
		Checkpoint("warmup",true);
		ModuleConsoleStatus(*panel,"#str_91365");
		gameLocal.Printf("Range benchmark warmup\n");
	}
	void Wave( int next ) {
		round=next; shot=0;
		for ( int i=0;i<4;i++ ) {
			idVec3 spot;
			const idVec3 initial(405.f+((i+next+1)%2)*69,(i-1.5f)*69,1);
			if ( !DrillFloor(initial,idBounds(idVec3(-20,-20,0),idVec3(20,20,78)),spot) ) { Stop("#str_91061"); return; }
			idDict args;
			args.Set("classname",((i+next+1)%2)?"monster_demon_imp":"monster_zombie_maint");
			args.SetVector("origin",spot); args.SetFloat("angle",180);
			args.SetInt("reprisal_test_desk",owner);
			args.SetBool("reprisal_impact_dummy",true);
			args.SetBool("reprisal_bench_target",true);
			idEntity *e=NULL;
			if ( !gameLocal.SpawnEntityDef(args,&e) || !e || !e->IsType(idAI::Type) ) { Stop("#str_91061"); return; }
			slots[i]=gameLocal.GetSpawnId(e);
			ActivateRangeTarget(e,*gameLocal.GetLocalPlayer());
		}
	}
	bool Step( idPlayer &p, const usercmd_t &cmd ) {
		if ( rangeRun.GetInteger() ) {
			const int op=rangeRun.GetInteger(); rangeRun.SetInteger(0);
			if ( active ) Stop("#str_91367");
			else if ( op>0 ) Start(p,op==2);
		}
		if ( !active ) return false;
		const int age=gameLocal.time-start;
		if ( age<0 || p.health<=0 || p.objectiveSystemOpen || gameLocal.inCinematic ||
		     (age>500 && (cmd.forwardmove || cmd.rightmove || cmd.upmove || (cmd.buttons & BUTTON_ATTACK))) ) {
			Stop("#str_91367"); return false;
		}
		if ( age>=duration ) {
			Stop(frames>=12 && kills==4*((duration-3000)/4000) && elapsed>0 ? NULL : "#str_91367");
			return false;
		}
		if ( endurance && age>=nextSample ) {
			currentMB=RangePrivateMB();
			if ( nextSample==3000 ) initialMB=currentMB;
			peakMB=Max(peakMB,currentMB);
			if ( nextSample==3000 || nextSample%60000==0 ) {
				Checkpoint("running");
				gameLocal.Printf("Range endurance %ds private %d MiB peak %d cases %d kills %d\n",
					age/1000,currentMB,peakMB,SpentCasings::CaseCount(),kills);
			}
			nextSample=(age/5000+1)*5000;
		}
		const int wave=age<3000?-1:(age-3000)/4000;
		if ( wave!=round ) {
			if ( round!=-2 ) ClearTrialEntities(owner);
			Wave(wave);
		}
		if ( !active ) return false;
		const int timeInWave=wave<0 ? age : (age-3000)%4000;
		while ( shot<24 && timeInWave>=380+shot*82 ) {
			const int i=shot%4;
			idEntityPtr<idAI> ref; ref.SetSpawnId(slots[i]);
			idAI *actor=ref.GetEntity();
			if ( !actor || actor->health<=0 ) { Stop("#str_91367"); return false; }
			const idVec3 aim=actor->GetPhysics()->GetOrigin()+idVec3(0,0,39+(shot*7)%17);
			const idVec3 source(227,shot%2?-28:28,51);
			idVec3 dir=aim-source; dir.Normalize();
			const bool fatal=shot>=20;
			corpseGore::AreaImpact(actor,source,aim,fatal?corpseGore::BLAST_HIT:corpseGore::PELLET_HIT,shot+100);
			if ( fatal ) {
				actor->Damage(gameLocal.world,gameLocal.world,dir,"damage_reprisal_stomp",float(actor->health+1),INVALID_JOINT);
				if ( actor->health<=0 ) {
					if ( wave>=0 ) kills++;
					corpseGore::FatalContact(actor,aim,dir,0,44,true,true,"damage_shotgun");
					if ( gameLocal.world ) gameLocal.world->BlastBlood(*actor,aim,"damage_rocketSplash");
				}
			} else actor->Damage(gameLocal.world,gameLocal.world,dir,"damage_reprisal_stomp",2,INVALID_JOINT);
			shot++;
		}
		return true;
	}
	bool Draw( idPlayer &p ) {
		if ( !active || !p.GetRenderView() ) return false;
		const int age=gameLocal.time-start;
		const double now=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
		if ( age>=3000 ) {
			const double dt=now-previous;
			if ( previous>0 && dt>0 ) {
				if ( endurance ) ++bins[int(Min(dt,1024.0)*4)];
				else if ( frames<32768 ) ms[frames]=float(dt);
				else { Stop("#str_91367"); return false; }
				frames++; elapsed+=dt; if ( dt>worst ) worst=dt;
			}
			previous=now;
		}
		renderView_t view=*p.GetRenderView();
		view.viewID=0; view.vieworg=idVec3(206,0,72); view.viewaxis=idAngles(9,0,0).ToMat3();
		gameRenderWorld->RenderScene(&view);
		const idVec4 ice(.5f,.95f,1,1);
		renderSystem->SetColor(idVec4(.01f,.035f,.055f,.87f));
		const idMaterial *white=declManager->FindMaterial("_white");
		renderSystem->DrawStretchPic(13,15,614,36,0,0,1,1,white);
		renderSystem->SetColor(ice);
		renderSystem->DrawStretchPic(13,49,614.f*idMath::ClampFloat(0,1,float(age)/duration),2,0,0,1,1,white);
		if ( endurance ) {
			const int remain=Max(0,(duration-age+999)/1000);
			renderSystem->DrawSmallStringExt(22,25,va("UAC  /  STRESS   %02d:%02d:%02d    %.1f FPS    %d MiB   [ESC]",
				remain/3600,(remain/60)%60,remain%60,elapsed>0?1000.0*frames/elapsed:0,currentMB),ice,true,declManager->FindMaterial("textures/bigchars"));
		} else
		renderSystem->DrawSmallStringExt(22,25,va("UAC  /  %s    %4.1f s    %6.1f FPS     %5.1f ms     [ESC]",
			age<3000?"WARMUP ":"COMBAT ",Max(0,15000-age)*.001,elapsed>0?1000.0*frames/elapsed:0,frames?elapsed/frames:0),ice,true,declManager->FindMaterial("textures/bigchars"));
		renderSystem->SetColor(colorWhite);
		return true;
	}
};
static rangeBench_t bench;


void UseImpactConsole( idPlayer &player, idEntity &panel, const idToken &choice ) {
	idEntity *desk = gameLocal.FindEntity( moduleConsoleName );
	if ( !desk || gameLocal.time < desk->spawnArgs.GetInt("reprisal_next_trial") ) return;
	const bool portal = !choice.Icmp("presence");
	const bool wall = !choice.Icmp("wall");
	const bool combo = !choice.Icmp("combo");
	const bool tracks = !choice.Icmp("tracks");
	const bool reset = !choice.Icmp("reset");
	const bool commando = !choice.Icmp("commando");
	const bool zsec = !choice.Icmp("zsec");
	const bool pin = !choice.Icmp("pin");
	const bool pounce = !choice.Icmp("pounce");
	const bool injured = !choice.Icmp("wounds");
	const bool solo = commando || zsec || pin || pounce || injured;
	const finisherDrill_t *finishers = NULL;
	for ( const auto &entry : finisherDrills ) if ( !choice.Icmp(entry.command) ) { finishers = &entry; break; }
	const fieldTest_t field=FieldTest(choice);
	if ( !field && !finishers && !solo && !portal && !wall && !combo && !tracks && !reset && choice.Icmp("domino") ) return;
	// Leave the current exercise untouched on installations without an import.
	if ( finishers && finishers->UsesImpaler() &&
	     (!gameLocal.FindEntityDef("weapon_shotgun_double",false) ||
	      !gameLocal.FindEntityDef("item_reprisal_doomstick_hook",false) ||
	      player.SlotForWeapon("weapon_shotgun_double")<0) ) {
		ModuleConsoleStatus(panel,"#str_91126");
		return;
	}
	// Reuse the main desk's ownership and cleanup, including corpses and projectiles.
	idToken clear;
	clear = "reset";
	UseModuleConsole( player, *desk, clear );
	player.spawnArgs.Delete("reprisal_demo_at"); player.spawnArgs.Delete("reprisal_demo_id");
	if ( reset ) { ModuleConsoleStatus( panel, "#str_91059" ); return; }
	if ( field ) {
		const int owner=gameLocal.GetSpawnId(desk);
		if ( !StartFieldTest(player,panel,owner,field) ) {
			ClearTrialEntities(owner);
			ModuleConsoleStatus(panel,"#str_91061");
		}
		return;
	}
	if ( finishers ) {
		const int owner = gameLocal.GetSpawnId(desk);
		if ( !StartFinisherDrill(player,panel,owner,*finishers) ) ClearTrialEntities(owner);
		return;
	}
	if ( tracks ) {
		if ( !gameLocal.world || !g_decals.GetBool() || !g_bloodEffects.GetBool() ) {
			ModuleConsoleStatus( panel, "#str_91074" );
			return;
		}
		gameLocal.world->PoolBlood( idVec3(272,0,6), idVec3(0,0,-1), 31.0f, 85 );
		ModuleConsoleStatus( panel, "#str_91072" );
		return;
	}

	const int deskId = gameLocal.GetSpawnId( desk );
	const int count = (portal || solo) ? 1 : 3;
	const char *actor = commando ? "monster_zombie_commando" : (zsec || pin) ? "monster_zsec_pistol" :
		(portal || pounce) ? "monster_demon_imp" : "monster_zombie_maint";
	const idBounds box( idVec3(-26,-26,0), idVec3(26,26,85) );
	idVec3 spots[3];
	for ( int i=0; i<count; ++i ) {
		const idVec3 pad = pin ? idVec3(765,66,1) : pounce ? idVec3(561,0,1) : injured ? idVec3(532,0,1) :
			solo ? idVec3(360,0,1) : portal ? idVec3(423,0,1) : wall ? idVec3(688,(i-1)*108,1) :
			combo ? idVec3(380+110*i,0,1) : idVec3(504+96*i,0,1);
		if ( !DrillFloor(pad,box,spots[i]) ) {
			ModuleConsoleStatus( panel, "#str_91061" );
			return;
		}
	}
	for ( int i=0; i<count; ++i ) {
		idDict args;
		args.Set( "classname", actor );
		args.Set( "name", va("range_impact_%d",i) );
		args.SetVector( "origin", spots[i] );
		args.SetFloat( "angle", 180.0f );
		args.SetInt( "reprisal_test_desk", deskId );
		if ( portal ) {
			args.SetBool( "remake_horde_reinforcement", true );
			args.Set( "trigger_anim", "teleport" );
			args.SetBool( "reprisal_impact_pending", true );
			args.Set( "enemy", player.name );
		} else {
			// A lone target faces the firing line until contact, with its normal health.
			if ( !solo || pin ) args.SetInt( "health", 160 );
			if ( pounce ) args.SetBool("reprisal_trial_leap",true);
			if ( injured ) args.SetBool("reprisal_trial_wound",true);
			args.SetBool( "reprisal_impact_dummy", true );
		}
		idEntity *target = NULL;
		if ( !gameLocal.SpawnEntityDef(args, &target) || !target || !target->IsType(idAI::Type) ) {
			ClearTrialEntities( deskId );
			ModuleConsoleStatus( panel, "#str_91060" );
			return;
		}
		if ( portal ) static_cast<idAI *>(target)->BeginReservePortal( false );
		else ActivateRangeTarget( target, player );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Impact drill %s %s at %s\n", choice.c_str(), target->GetName(), spots[i].ToString(1) );
	}
	ModuleConsoleStatus( panel, pin ? "#str_91303" : pounce ? "#str_91304" : injured ? "#str_91305" :
		commando ? "#str_91075" : zsec ? "#str_91076" :
		portal ? "#str_91073" : "#str_91071" );
}

static bool UseEffectsDesk( idPlayer &p, idEntity &panel, const idToken &choice ) {
	idEntity *desk=gameLocal.FindEntity(moduleConsoleName);
	if ( !desk || gameLocal.time<desk->spawnArgs.GetInt("reprisal_next_trial") || bench.active ) return false;
	const char *tests[]={"screen","panic","retort","dark","ally","wallfall"};
	int mode=0;
	while ( mode<6 && choice.Icmp(tests[mode]) ) ++mode;
	if ( mode>=6 ) return false;
	const int owner=gameLocal.GetSpawnId(desk);
	idToken clear; clear="reset";
	UseImpactConsole(p,panel,clear);
	if ( mode==3 ) {
		idLight::PulseCluster(p.GetPhysics()->GetOrigin(),false,true);
	} else if ( mode==0 ) {
		const idVec3 pos(794,0,62);
		trace_t tr;
		gameLocal.clip.TracePoint(tr,pos-idVec3(32,0,0),pos+idVec3(3,0,0),MASK_MONSTERSOLID,NULL);
		if ( tr.fraction<1 || (pos-p.GetEyePosition()).LengthSqr()<Square(52.f) ) return false;
		idDict a;
		a.Set("classname","func_static");
		a.Set("model","models/mapobjects/guiobjects/flatmonitor/flatmonitor.lwo");
		a.SetVector("origin",pos);
		a.SetFloat("angle",-90);
		a.SetBool("solid",true);
		a.SetInt("reprisal_test_desk",owner);
		idEntity *obj=NULL;
		if ( !gameLocal.SpawnEntityDef(a,&obj) || !obj ) return false;
	} else {
		const idBounds body(idVec3(-21,-21,0),idVec3(21,21,76));
		const idVec3 pos=mode==4?idVec3(554,46,1):mode==5?idVec3(400,198,1):idVec3(440,0,1);
		idVec3 pad,other;
		if ( !DrillFloor(pos,body,pad) || (mode==4 && !DrillFloor(idVec3(332,-66,1),body,other)) ) return false;
		idDict a;
		a.Set("classname",mode==4?"monster_demon_imp":mode==5?"monster_zombie_maint":"monster_zsec_machinegun");
		a.SetVector("origin",pad);
		a.SetFloat("angle",mode==5?-90.f:180.f);
		a.SetInt("reprisal_test_desk",owner);
		a.SetBool("reprisal_impact_dummy",mode!=4);
		if ( mode==2 ) { a.SetBool("reprisal_retort",true); a.SetInt("health",16); }
		if ( mode==5 ) a.SetInt("health",20);
		idEntity *target=NULL;
		if ( !gameLocal.SpawnEntityDef(a,&target) || !target || !target->IsType(idAI::Type) ) return false;
		ActivateRangeTarget(target,p);
		if ( mode==4 && !idAI::SpawnSurvivor(other,(pad-other).ToYaw(),owner) ) return false;
		if ( mode==1 ) {
			const idVec3 start(232,-49,19),aim(1,0,0);
			if ( (start-p.GetPhysics()->GetOrigin()).LengthSqr()<Square(52.f) ) return false;
			idDict grenade;
			grenade.Set("classname","projectile_grenade");
			grenade.SetInt("reprisal_test_desk",owner);
			grenade.SetFloat("fuse",2.45f);
			grenade.SetBool("detonate_on_actor",false);
			grenade.SetBool("detonate_on_world",false);
			grenade.SetVector("velocity",aim);
			idEntity *ent=NULL;
			if ( !gameLocal.SpawnEntityDef(grenade,&ent) || !ent || !ent->IsType(idProjectile::Type) ) return false;
			idProjectile *frag=static_cast<idProjectile*>(ent);
			frag->Create(target,start,aim);
			frag->Launch(start,aim,vec3_origin);
			frag->BootGrenade(p,idVec3(320,0,100));
		}
	}
	ModuleConsoleStatus(panel,va("#str_%d",91376+mode));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Effects exercise %s ready\n",choice.c_str());
	return true;
}

static void ChooseDemonLab(idPlayer &p,idEntity &panel,const idToken &choice) {
	if ( bench.active || gameLocal.isMultiplayer || p.health<=0 ) return;
	if ( !choice.Icmp("mode") ) {
		const bool manual=!panel.spawnArgs.GetBool("reprisal_manual");
		panel.spawnArgs.SetBool("reprisal_manual",manual);
		ModuleConsoleStatus(panel,manual?"#str_91417":"#str_91418");
		return;
	}
	const char *keys[]={"reset","eye","jaw","right","left","barrel","pods","rush","duo","knight","slide","reload","rampage","feud","suppress","wounded","hinge","bone","chain","stain","ash","crossfire","shatter","samples","glasslane","circuit","props",
		"blind","relay","withdraw","pressure","dodge","breach","wave","berserk","fuel","fracture","tear","rupture","flush","bank","salvo","smear","whisper","swallow","skid","stompers","frenzy","blowtorch","ambush","snatch","dazed","sidestep","fallback","edge","wrench","reverse","rifleend",
        "guillotine","axehook","turnpod","overpressure","doubletap","jawbreak",
        "stampede","hurl","lastpod","impretreat","misfire","hkpalm","airshot","hotgrid","hotjet","pressdoor","puncture","rescue","rinse"};
	const int count=sizeof(keys)/sizeof(*keys);
	int mode=0;
	while ( mode<count && choice.Icmp(keys[mode]) ) ++mode;
	idEntity *desk=gameLocal.FindEntity(moduleConsoleName);
	if ( mode>=count || !desk || gameLocal.time<desk->spawnArgs.GetInt("reprisal_next_trial") ) return;
	idToken clear; clear="reset";
	UseImpactConsole(p,panel,clear);
	if ( !mode ) return;
	p.spawnArgs.SetInt("reprisal_demon_queue",mode);
	p.spawnArgs.SetInt("reprisal_queue_at",gameLocal.time+465);
	ModuleConsoleStatus(panel,"#str_91415");
}
void UseZSecPairRange( idPlayer &player, idEntity *desk, bool riflePair=false, bool reactive=false );

static bool SpawnBattleLab( idPlayer &p, idEntity &panel, idEntity &desk, int mode ) {
	const int owner=gameLocal.GetSpawnId(&desk);
	if ( mode==14 ) {
		UseZSecPairRange(p,&desk,true);
		ModuleConsoleStatus(panel,"#str_91517");
		return gameLocal.FindEntity("reprisal_test_cover_guard")!=NULL;
	}
	const idVec3 pos=p.GetPhysics()->GetOrigin();
	const bool demo=!panel.spawnArgs.GetBool("reprisal_manual");
	const int n=mode==12?3:(mode==13 || mode==19)?2:1;
	idEntity *first=NULL;
	for ( int i=0;i<n;++i ) {
		const bool big=i==0 && (mode==12 || mode==15);
		idVec3 pad( mode==12?595:mode==15?446:mode==18 || mode==19?237:380, 0,1 );
		if ( mode==12 && i ) {
			const float x=i==1 ? 432.f:289.f;
			if ( x<pos.x+77 ) continue;
			pad.y=pos.y*(595-x)/(595-pos.x)+(i==1?27:-25); pad.x=x;
		}
		if ( mode==13 ) pad=idVec3(i?502:315,i?72:-45,1);
		if ( mode==19 ) pad=idVec3(i?343:250,i?-36:18,1);
		const float h=big?47.f:25.f;
		idVec3 spot;
		if ( !DrillFloor(pad,idBounds(idVec3(-h,-h,0),idVec3(h,h,big?101:86)),spot) ) {
			if ( i && mode==12 ) continue;
			ClearTrialEntities(owner); return false;
		}
		const char *kind=mode==12 && !i ? "monster_demon_pinky" : mode==15 ? "monster_demon_hellknight" :
		                 mode==13 ? "monster_demon_imp" : "monster_zombie_maint";
		idDict a;
		a.Set("classname",kind); a.SetInt("reprisal_test_desk",owner);
		a.SetBool("reprisal_response_trial",true);
		a.SetVector("origin",spot); a.SetFloat("angle",(pos-spot).ToYaw());
		if ( big ) a.SetBool("reprisal_drive_lab",true);
		if ( (mode==12 && i) || (mode>=16 && mode!=19) ) a.SetBool("reprisal_lab_wait",true);
		if ( mode==16 || mode==17 ) {
			a.SetInt("health",165);
			if ( demo ) {
				a.SetInt("reprisal_anatomy_demo",mode);
				a.SetInt("reprisal_anatomy_at",gameLocal.time+1180);
			}
		}
		idEntity *e=NULL;
		if ( !gameLocal.SpawnEntityDef(a,&e) || !e || !e->IsType(idAI::Type) ) {
			ClearTrialEntities(owner); return false;
		}
		ActivateRangeTarget(e,p);
		if ( mode==15 ) e->health=idMath::ClampInt(1,10000,e->health*3/10);
		if ( i==0 ) first=e;
		if ( mode==13 && i && demo ) {
			first->spawnArgs.SetInt("reprisal_trial_peer",gameLocal.GetSpawnId(e));
			first->spawnArgs.SetInt("reprisal_trial_start",gameLocal.time);
			e->spawnArgs.SetInt("reprisal_trial_peer",gameLocal.GetSpawnId(first));
			e->spawnArgs.SetInt("reprisal_trial_start",gameLocal.time);
			e->spawnArgs.SetBool("reprisal_trial_thrower",true);
		}
	}
	if ( mode==12 && pos.x<185 && idMath::Fabs(pos.y)<210 ) {
		// Solid until the shoulder actually contacts it. Leave an exit on each side.
		idVec3 spot;
		const float y=pos.y*241.f/(595.f-pos.x);
		if ( DrillFloor(idVec3(354,y,1),idBounds(idVec3(-3,-42,0),idVec3(3,42,93)),spot) ) {
			idDict glass;
			glass.Set("classname","func_fracture");
			glass.Set("model","models/reprisal/range/charge_pane.ase");
			glass.SetVector("origin",spot);
			glass.SetInt("reprisal_test_desk",owner);
			glass.SetBool("solid",true);
			glass.SetInt("health",12);
			glass.SetInt("maxShardArea",365);
			glass.SetInt("minShatterRadius",62);
			glass.SetInt("maxShatterRadius",105);
			idEntity *pane=NULL;
			if ( gameLocal.SpawnEntityDef(glass,&pane) && pane && g_debugDamage.GetBool() ) gameLocal.Printf("Rampage pane ready\n");
		}
	}
	ModuleConsoleStatus(panel,mode==13 && !demo?"#str_91417":va("#str_%d",91515+mode-12));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Battle lab %d players %d demo %d\n",mode,n,int(demo));
	return true;
}

// The same live-fire squad and AI as the cover drill. No scripted hits or
// invulnerability. All added props belong to the desk, including the lamp.
static bool SpawnBallisticsLab(idPlayer &p,idEntity &panel,idEntity &desk,int mode,int drill=0) {
	const int owner=gameLocal.GetSpawnId(&desk);
	if ( mode<=22 ) {
		UseZSecPairRange(p,&desk,true,true);
		if ( !gameLocal.FindEntity("reprisal_test_cover_guard") || !gameLocal.FindEntity("reprisal_test_flank_guard") ) return false;
	} else if ( !BeginRangeTrial(p,&desk) ) return false;
	bool ok=true;
	auto add=[&](const char *name,const char *model,float x,float y,float z,const char *kind="func_static",float yaw=0.f,const char *tag="") {
		if ( !ok ) return;
		const idVec3 at(x,y,z);
		if ( idMath::Fabs(p.GetPhysics()->GetOrigin().x-x)<45 && idMath::Fabs(p.GetPhysics()->GetOrigin().y-y)<56 ) { ok=false; return; }
		idDict a;
		a.Set("name",va("range_ball_%s",name));
		a.Set("classname",kind); a.SetInt("reprisal_test_desk",owner);
		a.SetVector("origin",at); a.SetFloat("angle",yaw);
		if ( *model ) a.Set("model",model);
		if ( *tag ) a.SetBool(tag,true);
		if ( !idStr::Icmp(kind,"func_fracture") ) {
			a.SetBool("solid",true); a.SetInt("health",12); a.SetInt("maxShardArea",365);
			a.SetInt("minShatterRadius",62); a.SetInt("maxShatterRadius",105);
		} else if ( !idStr::Icmp(kind,"func_static") ) {
			a.SetBool("solid",true);
		} else if ( !idStr::Icmp(kind,"light") ) {
			bool fill=!idStr::Icmp(name,"fill");
			a.Set("_color",fill?"0.42 0.49 0.56":"0.51 0.81 1");
			a.Set("light_radius",fill?"250 300 192":mode<=22?"201 208 193":"105 102 105"); a.SetBool("noshadows",true);
		}
		idEntity *e=NULL;
		ok=gameLocal.SpawnEntityDef(a,&e) && e;
		if ( ok && mode==22 && !idStr::Icmp(kind,"func_fracture") ) {
			// A clear lane for the AI sight check. Shots still intersect every shard.
			e->GetPhysics()->SetContents(CONTENTS_RENDERMODEL | CONTENTS_PLAYERCLIP | CONTENTS_MONSTERCLIP);
		}
		if ( ok && g_debugDamage.GetBool() ) gameLocal.Printf("Ballistics target %s at %s\n",name,e->GetPhysics()->GetAbsBounds().GetCenter().ToString(1));
	};
	// Warm the damage variants once per setup, never on a burst of impacts.
	if ( mode<=23 ) {
		declManager->FindSkin("skins/reprisal/plate1");
		declManager->FindSkin("skins/reprisal/plate2");
		declManager->FindSkin("skins/reprisal/stave1");
	}
	// Real solid staves. A shot through a broken section has to clear the
	// physical gap, not just a hole painted in the texture.
	auto panelPart=[&](const char *name,const char *model,const idVec3 &at,float yaw,bool steel,idEntity *guard,bool center) {
		add(name,model,at.x,at.y,at.z,"func_static",yaw);
		if ( !ok ) return;
		idEntity *e=gameLocal.FindEntity(va("range_ball_%s",name));
		if ( !e ) { ok=false; return; }
		e->GetPhysics()->SetContents(CONTENTS_SOLID|CONTENTS_OPAQUE);
		e->spawnArgs.SetInt("reprisal_panel_hp",steel?128:40);
		e->spawnArgs.SetBool("reprisal_panel_steel",steel);
		if ( guard ) {
			e->spawnArgs.SetInt("reprisal_guard_id",gameLocal.GetSpawnId(guard));
			e->spawnArgs.SetBool("reprisal_panel_center",center);
		}
	};
	auto boards=[&](const char *name,const char *model,const idVec3 &at,float yaw,float width,idEntity *guard) {
		for ( int i=-1;i<=1;++i ) {
			const idStr part=idStr(name)+(i<0?"_a":i>0?"_b":"");
			panelPart(part.c_str(),model,at+idAngles(0,yaw,0).ToMat3()[1]*(i*width),yaw,false,guard,i==0);
		}
	};
	if ( mode<=22 ) {
		if ( drill==28 ) {
			idEntity *box=gameLocal.FindEntity("reprisal_test_flank_cover");
			if ( box ) { box->Hide(); box->GetPhysics()->SetContents(0); }
		}
		for ( int i=0;i<2;++i ) {
			idEntity *guard=gameLocal.FindEntity(i?"reprisal_test_flank_guard":"reprisal_test_cover_guard");
			const idVec3 foot=guard->GetPhysics()->GetOrigin();
			const float yaw=(idVec3(110,0,1)-foot).ToYaw();
			const idMat3 axis=idAngles(0,yaw,0).ToMat3();
			idVec3 at=foot+axis[0]*49.f-axis[1]*3.f;
			at.z=1;
			const bool demo=!panel.spawnArgs.GetBool("reprisal_manual");
			if ( drill==27 ) guard->spawnArgs.SetBool("rp_overhead",true);
			if ( drill==28 || (drill==29 && !i) ) {
				const float side=foot.y>=0?1.f:-1.f;
				const idVec3 goal(drill==28?430:704,side*(drill==28?165:142),foot.z);
				guard->spawnArgs.SetFloat("rp_corner",side);
				guard->spawnArgs.SetVector("rp_goal",goal);
				if ( !i && (demo || drill==28) ) guard->spawnArgs.SetInt("rp_go_at",gameLocal.time+2330);
				if ( drill==28 ) {
					const float turn=(idVec3(110,0,1)-goal).ToYaw();
					const idMat3 aim=idAngles(0,turn,0).ToMat3();
					idVec3 pos=goal+aim[0]*49.f-aim[1]*3.f; pos.z=1;
					panelPart(i?"fallback1":"fallback2","models/reprisal/range/plate.ase",pos,turn,true,NULL,true);
				} else {
					guard->spawnArgs.SetBool("rp_withdraw",true);
					if ( demo ) guard->health=Max(1,guard->health*45/100);
				}
			}
			if ( i ) boards("timber","models/reprisal/range/stave.ase",at,yaw,10.5f,guard);
			else panelPart("armor","models/reprisal/range/plate.ase",at,yaw,true,guard,true);
		}
		add("lamp","models/mapobjects/lights/cagelight/cagelight.lwo",476,0,168,"func_static",0,"reprisal_lab_lamp");
		add("light","",463,0,140,"light");
	}
	switch ( mode ) {
		case 21:
			boards("wood","models/reprisal/range/crate_stave.ase",idVec3(239,-66,1),0,19.3f,NULL);
			break;
		case 22:
			add("pane","models/reprisal/range/ballistic_pane.ase",358,0,1,"func_fracture");
			gameLocal.FindEntity("reprisal_test_cover_guard")->spawnArgs.SetBool("reprisal_glass_drill",true);
			gameLocal.FindEntity("reprisal_test_flank_guard")->spawnArgs.SetBool("reprisal_glass_drill",true);
			break;
		case 23:
			if ( drill==30 ) {
				add("pipe","models/reprisal/range/pipe.ase",284,151,35,"func_static",0,"reprisal_lab_tube");
				add("post","models/reprisal/range/rig.ase",331,151,1);
			}
			add("stone","models/reprisal/range/slab_stone.ase",315,90,1);
			panelPart("steel","models/reprisal/range/plate_wide.ase",idVec3(315,0,1),0,true,NULL,true);
			boards("wood","models/reprisal/range/stave_wide.ase",idVec3(315,-90,1),0,17.3f,NULL);
			break;
		case 24:
			add("pane","models/reprisal/range/ballistic_pane.ase",316,65,1,"func_fracture");
			add("basin","models/reprisal/range/basin.ase",242,-58,1);
			break;
		case 25:
			add("rig","models/reprisal/range/rig.ase",311,0,1);
			add("pipe","models/reprisal/range/pipe.ase",294,106,35,"func_static",0,"reprisal_lab_tube");
			add("box","models/reprisal/range/utility.ase",294,53,43,"func_static",0,"reprisal_lab_box");
			add("screen","models/mapobjects/guiobjects/flatmonitor/flatmonitor.lwo",294,-5,52,"func_static",-90,"reprisal_lab_monitor");
			add("lamp","models/mapobjects/lights/cagelight/cagelight.lwo",294,-63,57,"func_static",0,"reprisal_lab_lamp");
			add("light","",274,-63,57,"light");
			add("grate","models/reprisal/range/grille.ase",294,-121,44,"func_static",0,"reprisal_lab_grate");
			break;
		case 26:
			add("extinguisher","",264,68,22,"moveable_fireext");
			add("chair","",286,0,37,"moveable_chair1",202);
			add("stand","models/reprisal/range/crate_wood.ase",267,-76,1);
			add("can","",267,-76,48,"moveable_cokecan");
			break;
	}
	if ( mode>=23 ) add("fill","",188,0,101,"light");
	if ( !ok ) { ClearTrialEntities(owner); return false; }
	ModuleConsoleStatus(panel,va("#str_%d",91614+mode-21));
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ballistics Lab ready %d\n",mode);
	return true;
}

#include "FieldLab.inl"
#include "ResponseLab.inl"
#include "FieldRange.inl"

static bool SpawnDemonLab(idPlayer &p,idEntity &panel,int mode) {
	const char *names[]={"","monster_flying_cacodemon","monster_demon_pinky","monster_demon_imp","monster_demon_imp",
		"monster_demon_mancubus","monster_demon_revenant","monster_zombie_maint","monster_demon_imp",
		"monster_demon_hellknight","monster_demon_imp","monster_zsec_machinegun"};
	idEntity *desk=gameLocal.FindEntity(moduleConsoleName);
	if ( !desk || mode<1 || mode>76 || bench.active ) return false;
	if(mode>=69)return FieldRange(p,panel,*desk,mode);
	if (mode>=64) return SpawnDemonDrill(p,panel,*desk,mode);
	if (mode>=54) return SpawnExecutionLane(p,panel,*desk,mode);
	if (mode>=49) return SpawnResponsePair(p,panel,*desk,mode);
	if ( mode>=44 ) {
        const char *type[]={"monster_flying_cacodemon","monster_demon_pinky","monster_demon_hellknight","monster_demon_revenant","monster_demon_mancubus"};
        const bool demo=!panel.spawnArgs.GetBool("reprisal_manual");
        idVec3 pad;
        const float h=mode==48?64.f:mode==46?50.f:mode==45?48.f:36.f;
        const idBounds hull(idVec3(-h,-h,0),idVec3(h,h,mode==46?127.f:115.f));
        if(!DrillFloor(idVec3(mode==48?562:480,0,1),hull,pad)) return false;
        if(mode==44) pad.z+=43.f;
        idDict a;
        a.Set("classname",type[mode-44]);
        a.SetInt("reprisal_test_desk",gameLocal.GetSpawnId(desk));
        a.SetBool("reprisal_response_trial",true);
        a.SetInt("rp_field_mode",mode);
        a.SetVector("origin",pad);
        a.SetFloat("angle",(p.GetPhysics()->GetOrigin()-pad).ToYaw());
        if(mode==45) a.SetBool("reprisal_drive_lab",true);
        if(demo) {
            a.SetInt("rp_demo_at",gameLocal.time+1780);
            a.SetBool("rp_hold_trial",true);
        }
        idEntity *e=NULL;
        if(!gameLocal.SpawnEntityDef(a,&e) || !e || !e->IsType(idAI::Type)) return false;
        ActivateRangeTarget(e,p);
        ModuleConsoleStatus(panel,va("#str_%d",(demo?91761:91756)+mode-44));
        if(g_debugDamage.GetBool()) gameLocal.Printf("Reaction lab %d demo=%d\n",mode,int(demo));
        return true;
    }
    if ( mode>=39 ) return SpawnEncounterLab(p,panel,*desk,mode);
	if ( mode>=27 ) return SpawnFieldLab(p,panel,*desk,mode);
	if ( mode>=21 ) return SpawnBallisticsLab(p,panel,*desk,mode);
	if ( mode>=12 ) return SpawnBattleLab(p,panel,*desk,mode);
	const int owner=gameLocal.GetSpawnId(desk);
	const bool demo=mode<=6 && !panel.spawnArgs.GetBool("reprisal_manual");
	const float half=mode==5?62.f:(mode==2 || mode==9)?48.f:mode==1?34.f:26.f;
	idVec3 pads[2];
	const idBounds box(idVec3(-half,-half,0),idVec3(half,half,mode==1?117:half>40?99:88));
	if ( !DrillFloor(mode==8?idVec3(584,76,1):idVec3(mode==5?556:466,0,1),box,pads[0]) ||
	     (mode==8 && !DrillFloor(idVec3(322,-62,1),box,pads[1])) ) return false;
	if ( mode==1 ) pads[0].z+=25;
	for ( int i=0;i<(mode==8?2:1);++i ) {
		idDict a;
		a.Set("classname",i?"monster_zombie_maint":names[mode]);
		a.SetInt("reprisal_test_desk",owner);
		a.SetBool("reprisal_response_trial",true);
		a.SetVector("origin",pads[i]);
		a.SetFloat("angle",(p.GetPhysics()->GetOrigin()-pads[i]).ToYaw());
		if ( mode==7 ) a.SetBool("reprisal_lab_rush",true);
		if ( demo ) {
			a.SetInt("reprisal_demo_socket",mode);
			a.SetInt("reprisal_socket_at",gameLocal.time+765);
			a.SetInt("reprisal_socket_end",gameLocal.time+2760);
		}
		idEntity *e=NULL;
		if ( !gameLocal.SpawnEntityDef(a,&e) || !e || !e->IsType(idAI::Type) ) {
			ClearTrialEntities(owner); return false;
		}
		ActivateRangeTarget(e,p);
	}
	ModuleConsoleStatus(panel,demo?"#str_91416":"#str_91417");
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Demon lab %d demo %d\n",mode,int(demo));
	return true;
}

bool FindZSecRangeLayout( const idPlayer &player, zsecRangeLayout_t &spots ) {
	const idBounds guard( idVec3(-23,-23,0), idVec3(23,23,76) );
	const idBounds tallCrate( idVec3(-32,-33,0), idVec3(32,33,85) );
	const idBounds lowCrate( idVec3(-21,-25,0), idVec3(21,25,51) );
	const idVec3 &playerPos = player.GetPhysics()->GetOrigin();
	// The lift doorway narrows towards the rear. Use the deeper row when the
	// console is clicked from the far edge of its interaction distance.
	const idVec2 rows[] = { idVec2(-636,44), idVec2(-676,28) };
	const float sides[] = { 1.0f, -1.0f };
	for ( float side : sides ) {
		if ( !DrillFloor( idVec3(-64-52*side,-484,0), tallCrate, spots.playerCrate ) ||
			 !DrillFloor( idVec3(-64+180*side,-428,side > 0 ? 0 : 24), lowCrate, spots.flankCrate ) ||
			 !DrillFloor( idVec3(-64+163*side,-477,side > 0 ? 0 : 16), guard, spots.goal ) ) continue;
		for ( const idVec2 &row : rows ) {
			if ( !DrillFloor( idVec3(-64-row.y*side,row.x,0), guard, spots.shooter ) ||
				 !DrillFloor( idVec3(-64+row.y*side,row.x-4,0), guard, spots.mover ) ) continue;
			if ( (spots.shooter-playerPos).LengthSqr() >= Square(205.0f) &&
				 (spots.mover-playerPos).LengthSqr() >= Square(205.0f) ) return true;
		}
	}
	return false;
}

void UseZSecPairRange( idPlayer &player, idEntity *desk, bool riflePair, bool reactive ) {
	if ( !BeginRangeTrial( player, desk ) ) return;
	zsecRangeLayout_t layout;
	if ( riflePair ) {
		// In the forward lane the player can peek along the crate's right
		// edge, then slip left while the second rifle crosses to the right.
		const idBounds guard(idVec3(-22,-22,0),idVec3(22,22,78));
		if ( !DrillFloor(idVec3(212,64,1),idBounds(idVec3(-34,-34,0),idVec3(34,34,88)),layout.playerCrate) ||
		     !DrillFloor(idVec3(375,-118,1),idBounds(idVec3(-24,-26,0),idVec3(24,26,52)),layout.flankCrate) ||
		     !DrillFloor(idVec3(442,-110,1),guard,layout.goal) ||
		     !DrillFloor(reactive?idVec3(582,76,1):idVec3(608,37,1),guard,layout.shooter) ||
		     !DrillFloor(reactive?idVec3(582,-76,1):idVec3(609,-43,1),guard,layout.mover) ) {
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Blocked rifle lanes\n");
			return;
		}
	} else if ( !FindZSecRangeLayout( player, layout ) ) {
		idPlayer::SetRangeStatus( desk, "CLEAR THE COVER LANES" );
		return;
	}
	const char *const names[] = { "reprisal_test_player_cover", "reprisal_test_flank_cover",
								 "reprisal_test_cover_guard", "reprisal_test_flank_guard" };
	const idVec3 pads[] = { layout.playerCrate, layout.flankCrate, layout.shooter, layout.mover };
	const int deskId = gameLocal.GetSpawnId( desk );
	const idStr pair = va( "reprisal_range_%d_%d", deskId, gameLocal.time );
	idEntity *subjects[4] = {};
	for ( int i = 0; i < 4; ++i ) {
		idDict args;
		args.Set( "name", names[i] );
		args.SetVector( "origin", pads[i] );
		args.SetInt( "reprisal_test_desk", deskId );
		if ( i < 2 ) {
			args.Set( "classname", "func_static" );
			args.Set( "model", i == 0 ? "models/mapobjects/shipping_crates/shipping_crates.lwo" :
									   "models/mapobjects/shipping_crates/shipping_crates3.lwo" );
			args.SetBool( "solid", true );
		} else {
			args.Set( "classname", i == 2 || riflePair ? "monster_zsec_machinegun" : "monster_zsec_pistol" );
			if ( reactive ) {
				args.SetInt("reprisal_guard",i-1);
				args.SetFloat("angle",(idVec3(110,0,1)-pads[i]).ToYaw());
			} else {
				args.Set( "reprisal_drill_pair", pair );
				args.SetInt( "reprisal_drill_role", i-1 );
				args.SetFloat( "angle", (player.GetPhysics()->GetOrigin()-pads[i]).ToYaw() );
			}
			if ( !reactive && i == 3 ) {
				args.SetVector( "reprisal_drill_goal", layout.goal );
				args.Set( "snd_squad_move", "enpro_moving_in" );
			}
		}
		if ( !gameLocal.SpawnEntityDef(args, &subjects[i]) || !subjects[i] ) {
			for ( int j = 0; j < i; ++j ) RetireTrialSubject( subjects[j] );
			idPlayer::SetRangeStatus( desk, "Z-SEC PAIR OFFLINE" );
			return;
		}
		if ( i < 2 ) {
			// Static props normally block walking and bullets; the squad also traces for opaque cover.
			subjects[i]->GetPhysics()->SetContents( CONTENTS_SOLID | CONTENTS_OPAQUE );
		}
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Cover lanes ready\n");
	if ( reactive ) {
		subjects[2]->spawnArgs.SetInt("rp_peer",gameLocal.GetSpawnId(subjects[3]));
		subjects[3]->spawnArgs.SetInt("rp_peer",gameLocal.GetSpawnId(subjects[2]));
	}
	ActivateRangeTarget( subjects[2], player );
	ActivateRangeTarget( subjects[3], player );
	idPlayer::SetRangeStatus( desk, "PEEK, THEN HIDE AT THE TALL CRATE" );
}

void UseResurrectionRange( idPlayer &player, idEntity *desk ) {
	if ( !BeginRangeTrial( player, desk ) ) return;
	const int deskId = gameLocal.GetSpawnId( desk );
	idVec3 impPad, archPad;
	if ( !SelectRangePads(player, archPad, &impPad) ) {
		idPlayer::SetRangeStatus( desk, "TWO CLEAR LANES REQUIRED" );
		return;
	}
	idDict args;
	args.SetInt( "reprisal_test_desk", deskId );
	args.Set( "classname", "monster_demon_imp" );
	args.SetBool( "no_sight", true );
	args.Set( "name", "reprisal_test_imp" );
	args.SetVector( "origin", impPad );
	args.SetFloat( "angle", (player.GetPhysics()->GetOrigin() - impPad).ToYaw() );
	idEntity *imp = NULL;
	if ( !gameLocal.SpawnEntityDef(args, &imp) || !imp ) { idPlayer::SetRangeStatus(desk, "IMP OFFLINE"); return; }
	args.Delete( "no_sight" );
	args.Set( "classname", "monster_demon_archvile" );
	args.Set( "name", "reprisal_test_archvile" );
	args.SetBool( "reprisal_test_hold", true );
	args.SetInt( "reprisal_test_imp", gameLocal.GetSpawnId(imp) );
	args.SetVector( "origin", archPad );
	args.SetFloat( "angle", (impPad - archPad).ToYaw() );
	idEntity *caster = NULL;
	if ( !gameLocal.SpawnEntityDef(args, &caster) || !caster ) {
		RetireTrialSubject( imp );
		idPlayer::SetRangeStatus( desk, "ARCH-VILE OFFLINE" );
		return;
	}
	ActivateRangeTarget( caster, player );
	idPlayer::SetRangeStatus( desk, "KILL THE IMP WITH A BODY SHOT" );
}
}

bool idPlayer::DrawBenchmark(idPlayer &p) {
	static auto last=std::chrono::steady_clock::now();
	const auto now=std::chrono::steady_clock::now();
	RecordGoreFrame(std::chrono::duration<double,std::milli>(now-last).count());
	last=now;
	return bench.Draw(p);
}
bool idPlayer::EndBenchmark(bool clear) {
	if ( !bench.active ) return false;
	if ( clear ) bench.Reset(); else bench.Stop("#str_91367");
	return true;
}

void idPlayer::InstallModuleConsole() {
	// Never change the window hierarchy of the original disarm GUI in place:
	// the engine restores that hierarchy from older saves before we get here.
	idEntity *panel = gameLocal.FindEntity( moduleConsoleName );
	const bool savedPanel = panel && !idStr::IcmpPath(panel->spawnArgs.GetString("gui"),moduleConsoleGui);
	if ( !panel ) {
		idDict args;
		args.Set( "classname", "func_static" );
		args.Set( "name", moduleConsoleName );
		args.Set( "model", "models/mapobjects/guiobjects/flatmonitor/flatmonitor.lwo" );
		args.Set( "gui", moduleConsoleGui );
		args.Set( "origin", "108 219 66" );
		args.SetBool( "solid", true );
		if ( !gameLocal.SpawnEntityDef( args, &panel ) || !panel ) return;
	} else if ( !savedPanel && !InstallRangeScreen(*panel,moduleConsoleGui) ) {
		return;
	}
	if ( idEntity *old = gameLocal.FindEntity( "range_pistol_panel" ) ) {
		old->Hide();
		old->GetPhysics()->SetContents( 0 );
		old->PostEventMS( &EV_Remove, 0 );
	}
	const char *const originals[] = { "range_imp", "range_zombie", "range_pistol_guard" };
	for ( const char *name : originals ) {
		idEntity *actor = gameLocal.FindEntity( name );
		if ( actor && actor->IsType( idAI::Type ) )
			actor->spawnArgs.SetInt( "reprisal_test_desk", gameLocal.GetSpawnId( panel ) );
	}
	// Precache on entry to this map only, before a player clicks a target.
	OwnFinisherObjects( *panel );
	for ( const auto &entry : moduleTargets ) gameLocal.FindEntityDef( entry.definition, false );
	RestoreRangeLanguage( *panel, moduleConsoleGui, savedPanel );
	ModuleConsoleStatus( *panel, "#str_91056" );
	idEntity *lab = gameLocal.FindEntity( impactConsoleName );
	const bool savedLab = lab && !idStr::IcmpPath(lab->spawnArgs.GetString("gui"), impactConsoleGui);
	if ( !lab ) {
		idDict args;
		args.Set( "classname", "func_static" );
		args.Set( "name", impactConsoleName );
		args.Set( "model", "models/mapobjects/guiobjects/flatmonitor/flatmonitor.lwo" );
		args.Set( "gui", impactConsoleGui );
		args.Set( "origin", "50 219 66" );
		args.SetBool( "solid", true );
		if ( !gameLocal.SpawnEntityDef( args, &lab ) || !lab ) return;
	} else if ( !savedLab ) {
		// The old GUI's exact window tree must deserialize before replacement.
		// Preserve the tab when loading a save made at the Finishers monitor.
		idUserInterface *oldGui = lab->GetRenderEntity()->gui[0];
		const bool onField = oldGui && oldGui->GetStateBool("range_field");
		const bool onScenes = oldGui && oldGui->GetStateBool( "range_scenes" );
		const bool onFinishers = oldGui && oldGui->GetStateBool( "range_finishers" );
		if ( !InstallRangeScreen( *lab, impactConsoleGui ) ) return;
		idUserInterface *newGui = lab->GetRenderEntity()->gui[0];
		if ( onField && newGui ) newGui->HandleNamedEvent("showField");
		else if ( onScenes && newGui ) {
			newGui->HandleNamedEvent("showScenes");
		} else if ( onFinishers && newGui ) {
			newGui->SetStateBool( "range_finishers", true );
			newGui->HandleNamedEvent( "showFinishers" );
		}
	}
	RestoreRangeLanguage( *lab, impactConsoleGui, savedLab );
	ModuleConsoleStatus( *lab, "#str_91070" );
	idEntity *effects=gameLocal.FindEntity("range_effects_console");
	const bool restored=effects!=NULL;
	if ( !effects ) {
		idDict a;
		a.Set("classname","func_static");
		a.Set("name","range_effects_console");
		a.Set("model","models/mapobjects/guiobjects/flatmonitor/flatmonitor.lwo");
		a.Set("gui","guis/reprisal_fps.gui");
		a.Set("origin","-8 219 66");
		a.SetBool("solid",true);
		if ( !gameLocal.SpawnEntityDef(a,&effects) || !effects ) return;
	}
	if ( restored && !bench.active ) {
		// A save made mid-run cannot preserve real time measurements.
		for ( int i=0;i<gameLocal.num_entities;++i ) {
			idEntity *subject=gameLocal.entities[i];
			if ( subject && subject->spawnArgs.GetBool("reprisal_bench_target") ) RetireTrialSubject(subject);
		}
	}
	RestoreRangeLanguage(*effects,"guis/reprisal_fps.gui",restored);
	ModuleConsoleStatus(*effects,"#str_91360");
	idEntity *trauma=gameLocal.FindEntity("range_trauma_console");
	const bool existing=trauma!=NULL;
	if ( !trauma ) {
		idDict a;
		a.Set("classname","func_static"); a.Set("name","range_trauma_console");
		a.Set("model","models/mapobjects/guiobjects/flatmonitor/flatmonitor.lwo");
		a.Set("gui","guis/reprisal_range_master.gui");
		a.Set("origin","-66 219 66");
		a.SetBool("solid",true);
		if ( !gameLocal.SpawnEntityDef(a,&trauma) || !trauma ) return;
	}
	if ( existing && idStr::IcmpPath(trauma->spawnArgs.GetString("gui"),"guis/reprisal_range_master.gui") &&
	     !InstallRangeScreen(*trauma,"guis/reprisal_range_master.gui") ) return;
	RestoreRangeLanguage(*trauma,"guis/reprisal_range_master.gui",existing);
	ModuleConsoleStatus(*trauma,trauma->spawnArgs.GetBool("reprisal_manual")?"#str_91417":"#str_91418");
}

void idPlayer::SetRangeStatus( idEntity *desk, const char *text ) {
	idEntity *screens[] = { desk, gameLocal.FindEntity(rangeLobbyDesk) };
	// Both controls describe the same encounter, including after loading a mid-trial save.
	idStr status = text;
	for ( idEntity *screen : screens ) {
		if ( !screen ) continue;
		idUserInterface *gui = screen->GetRenderEntity()->gui[0];
		if ( !gui || idStr::IcmpPath(gui->Name(), rangeGui) ) continue;
		gui->SetStateString( "range_status", status );
		gui->StateChanged( gameLocal.time );
	}
}

void idPlayer::InstallRevenantRange( const char *saveName ) {
	if ( gameLocal.isMultiplayer ) return;
	idStr map = gameLocal.GetMapName(), slot = saveName;
	map.StripPath(); map.StripFileExtension();
	if ( map.Icmp( "admin" ) ) return;
	idEntity *desk = gameLocal.FindEntity( rangeDesk );
	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( !desk || !player ) return;
	slot.StripPath(); slot.StripFileExtension();
	if ( slot.Icmp( "ZSecPreview" ) && !gameLocal.FindEntity("remake_preview_impact") && !desk->spawnArgs.GetBool("remake_range") ) return;
	// The bundled range saves retain two failed console grants at the world
	// origin. Both were addressed directly to the player without a map origin.
	for ( idEntity *e = gameLocal.spawnedEntities.Next(); e; e = e->spawnNode.Next() ) {
		if ( !e->IsType( idItem::Type ) || e->IsHidden() || e->GetBindMaster() || e->targets.Num() ||
		     e->spawnArgs.FindKey( "origin" ) || e->GetPhysics()->GetOrigin() != vec3_origin ||
		     idStr::Icmp( e->spawnArgs.GetString( "owner" ), player->GetName() ) ) continue;
		const char *kind = e->GetEntityDefName();
		if ( idStr::Icmp( kind, "weapon_pistol" ) && idStr::Icmp( kind, "weapon_shotgun" ) ) continue;
		e->Hide();
		e->GetPhysics()->SetContents( 0 );
		e->PostEventMS( &EV_Remove, 0 );
	}
	if ( !slot.Icmp( "ZSecPreview" ) ) {
		const medStationOffer_t offer( *player );
		int budget = 0;
		for ( int tab = 0; tab < MED_PAGE_COUNT; ++tab ) {
			for ( int i = 0; i < medPages[tab].rows; ++i ) {
				budget += offer.Row( static_cast<medPage_t>( tab ), i ).price;
			}
		}
		player->spawnArgs.SetInt( MED_KILLS, Max( budget, player->spawnArgs.GetInt( MED_KILLS ) ) );
	}
	if ( !desk->spawnArgs.GetBool("remake_range") ) {
		for ( int i = 1; i < AMMO_NUMTYPES; ++i ) {
			const char *ammo = idWeapon::GetAmmoNameForNum( static_cast<ammo_t>(i) );
			if ( ammo ) desk->spawnArgs.SetInt( va("range_%s", ammo), player->inventory.ammo[i] );
		}
		desk->spawnArgs.SetBool( "remake_range", true );
	}
	if ( !InstallRangeScreen(*desk) ) return;
	// Turn the second reception screen towards the lift, within normal interaction range from the lobby floor.
	idEntity *lobbyScreen = gameLocal.FindEntity( rangeLobbyDesk );
	if ( lobbyScreen ) {
		lobbyScreen->SetOrigin( idVec3(-64, -383, 59) );
		lobbyScreen->SetAxis( mat3_identity );
		InstallRangeScreen( *lobbyScreen );
	}
	const char *status = desk->GetRenderEntity()->gui[0]->GetStateString("range_status");
	SetRangeStatus( desk, *status ? status : "RANGE READY" );
}

// Temporary close command for nearby ordinary automatic doors only.
// Never change locked, portal, script, objective or airlock state.
static idDoor *QuickDoor(idPlayer &p) {
	if(gameLocal.inCinematic || gameLocal.isMultiplayer || p.spawnArgs.GetInt("rp_lockout")>gameLocal.time) return NULL;
	const idVec3 eye=p.GetEyePosition();
	idDoor *best=NULL;float limit=Square(176.f);
	idEntity *nearby[64];
	const int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(eye).Expand(176),CONTENTS_SOLID,nearby,64);
	for(int i=0;i<n;i++) {
		if(!nearby[i]->IsType(idDoor::Type))continue;
		idDoor *leaf=static_cast<idDoor*>(nearby[i]);
		idMover_Binary *m=leaf->GetMoveMaster();
		if(!m || !m->IsType(idDoor::Type))continue;
		idDoor *door=static_cast<idDoor*>(m);
		const idDict &s=door->spawnArgs;
		if(door->IsNoTouch() || door->IsLocked() || !door->IsOpen() || door->IsHidden() || s.GetBool("crusher") ||
		   s.GetBool("toggle") || s.GetBool("start_open") || s.GetFloat("wait","3")<0 || s.MatchPrefix("target") ||
		   s.FindKey("syncLock") || s.FindKey("requires") || s.FindKey("companion") || s.FindKey("bind") ||
		   idStr::FindText(door->GetName(),"airlock",false)>=0)continue;
		const idVec3 c=leaf->GetPhysics()->GetAbsBounds().GetCenter();
		float d=(c-eye).LengthSqr();
		if(d>=limit)continue;
		trace_t tr;
		if(gameLocal.clip.TracePoint(tr,eye,c,MASK_SOLID,&p) && tr.c.entityNum!=leaf->entityNumber)continue;
		best=door;limit=d;
	}
	return best;
}
bool idPlayer::HandleSingleGuiCommand( idEntity *entityGui, idLexer *src ) {
	idToken token;

	if ( !src->ReadToken( &token ) ) {
		return false;
	}

	if ( token == ";" ) {
		return false;
	}

	if ( !token.Icmp("reprisalTrauma") ) {
		idToken cmd;
		if ( src->ReadToken(&cmd) && entityGui && entityGui==focusGUIent && focusUI &&
		     entityGui->name=="range_trauma_console" && entityGui->GetRenderEntity()->gui[0]==focusUI )
			ChooseDemonLab(*this,*entityGui,cmd);
		return true;
	}
	if ( !token.Icmp("reprisalLab") ) {
		idToken cmd;
		if ( !src->ReadToken(&cmd) || !entityGui || focusGUIent!=entityGui || !focusUI ||
		     entityGui->name!="range_effects_console" || entityGui->GetRenderEntity()->gui[0]!=focusUI ||
		     gameLocal.isMultiplayer || health<=0 || bench.active ) return true;
		spawnArgs.Delete("reprisal_watch_lab");
		// One hit region with a static label on top keeps the serialized
		// window types and event list compatible with existing range saves.
		if ( !cmd.Icmp("run") ) {
			const bool stress=focusUI->CursorX()>=409;
			if ( stress ) stressMinutes.SetInteger(120);
			rangeRun.SetInteger(stress?2:1);
		}
		else if ( !cmd.Icmp("panic") || !cmd.Icmp("ally") || !cmd.Icmp("dark") ) {
			// Give the player time to turn away from the screen. The monitor
			// points across the room, perpendicular to the actual exercise.
			spawnArgs.Set("reprisal_watch_lab",cmd);
			spawnArgs.SetInt("reprisal_watch_after",gameLocal.time+750);
			ModuleConsoleStatus(*entityGui,!cmd.Icmp("panic")?"#str_91377":!cmd.Icmp("ally")?"#str_91380":"#str_91379");
		}
		else if ( !cmd.Icmp("reset") ) {
			UseImpactConsole(*this,*entityGui,cmd);
			ModuleConsoleStatus(*entityGui,"#str_91360");
		} else if ( !UseEffectsDesk(*this,*entityGui,cmd) ) ModuleConsoleStatus(*entityGui,"#str_91061");
		return true;
	}
	if ( !token.Icmp( "reprisalImpact" ) ) {
		idToken choice;
		if ( src->ReadToken( &choice ) && !gameLocal.isMultiplayer && health > 0 &&
		     entityGui && entityGui == focusGUIent && entityGui->name == impactConsoleName &&
		     focusUI && focusUI == entityGui->GetRenderEntity()->gui[0] &&
		     !idStr::IcmpPath( focusUI->Name(), impactConsoleGui ) ) {
			const fieldTest_t field=FieldTest(choice);
			if ( field ) {
				idEntity *desk=gameLocal.FindEntity(moduleConsoleName);
				if ( !desk || gameLocal.time<desk->spawnArgs.GetInt("reprisal_next_trial") ) return true;
				stamina=StaminaCapacity();
				if ( field==FIELD_SKIN || field==FIELD_GUT || field==FIELD_BURN || field==FIELD_SMEAR || field==FIELD_RIBS || field==FIELD_JAW || field==FIELD_BLEED ) {
					const char *gun=field==FIELD_BURN ? "weapon_plasmagun" : (field==FIELD_SKIN || field==FIELD_JAW) ? "weapon_pistol" : "weapon_shotgun";
					const int slot=SlotForWeapon(gun);
					if ( slot<0 || slot>=MAX_WEAPONS ) return true;
					if ( !(inventory.weapons & (1<<slot)) ) Give("weapon",gun);
					if ( DualWielding() ) HolsterDualWeapon(true);
					if ( SoulCubeOffhandSelected() ) SetSoulCubeOffhand(false);
					if ( ownsSecurityShield ) {
						shieldStowed=true;
						spawnArgs.SetBool("shield_stowed",true);
					}
					if ( field==FIELD_BURN ) {
						spawnArgs.SetBool("reprisal_plasma_gauss_owned",true);
						spawnArgs.SetInt("reprisal_gauss_shots",1);
					}
					SelectWeapon(slot,true);
					UpdateHudWeapon();
				}
			}
			const bool practiceGuard = !choice.Icmp("pin") || !choice.Icmp("pounce") || field==FIELD_RAM || field==FIELD_PARRY;
			if ( practiceGuard || !choice.Icmp("shieldpump") || !choice.Icmp("shielddouble") ) {
				// Repeat Shield Pin with the chosen gun, including the optional Doomstick.
				const bool keepGun=!choice.Icmp("pin") && SupportsShield(idealWeapon) && (inventory.weapons & (1<<idealWeapon));
				const idStr kind=keepGun ? spawnArgs.GetString(va("def_weapon%d",idealWeapon)) :
					practiceGuard ? "weapon_pistol" : !choice.Icmp("shieldpump") ? "weapon_shotgun" : "weapon_shotgun_double";
				const int slot=SlotForWeapon(kind);
				idEntity *desk=gameLocal.FindEntity(moduleConsoleName);
				if ( !desk || slot<0 || slot>=MAX_WEAPONS || !gameLocal.FindEntityDef(kind,false) ) {
					ModuleConsoleStatus(*entityGui,"#str_91126");
					return true;
				}
				if ( !(inventory.weapons & (1<<slot)) ) Give("weapon",kind);
				if ( !(inventory.weapons & (1<<slot)) ) return true;
				RefillRangeAmmo(*this,desk);
				if ( DualWielding() ) HolsterDualWeapon(true);
				if ( SoulCubeOffhandSelected() ) SetSoulCubeOffhand(false);
				ownsSecurityShield=true;
				spawnArgs.SetBool("has_zsec_shield",true);
				shieldStowed=false;
				spawnArgs.SetBool("shield_stowed",false);
				if ( !keepGun ) SelectWeapon(slot,true);
				UpdateHudWeapon();
				if ( !practiceGuard ) {
					ModuleConsoleStatus(*entityGui,"#str_91156");
					return true;
				}
			}
			UseImpactConsole( *this, *entityGui, choice );
			// A tether drill needs the secondary trigger back, even after shield practice.
			if ( ( !choice.Icmp("impaler") || !choice.Icmpn("pull",4) ) &&
			     gameLocal.FindEntity("practice_impaler") && ownsSecurityShield ) {
				shieldStowed=true;
				spawnArgs.SetBool("shield_stowed",true);
				UpdateHudWeapon();
			}
		}
		return true;
	}

	if ( !token.Icmp( "reprisalRange" ) ) {
		idToken choice;
		if ( src->ReadToken( &choice ) && !gameLocal.isMultiplayer && health > 0 &&
		     entityGui && entityGui == focusGUIent && entityGui->name == moduleConsoleName &&
		     focusUI && focusUI == entityGui->GetRenderEntity()->gui[0] &&
		     !idStr::IcmpPath( focusUI->Name(), moduleConsoleGui ) ) {
			UseModuleConsole( *this, *entityGui, choice );
		}
		return true;
	}
	const bool resurrectionTest = token.Icmp( "remakeResurrectionTest" ) == 0;
	const bool vagaryTest = token.Icmp( "reprisalVagaryTest" ) == 0;
	const bool pinkyTest = token.Icmp( "reprisalPinkyTest" ) == 0;
	const bool zsecPairTest = token.Icmp( "reprisalZSecPairTest" ) == 0;
	if ( zsecPairTest || pinkyTest || vagaryTest || resurrectionTest || token.Icmp( "remakeSpawnRevenant" ) == 0 ) {
		if ( !gameLocal.isMultiplayer && health > 0 && entityGui && entityGui == focusGUIent && focusUI &&
		     !idStr::IcmpPath(focusUI->Name(), rangeGui) ) {
			idEntity *desk = gameLocal.FindEntity( rangeDesk );
			if ( desk && desk->spawnArgs.GetBool("remake_range") &&
			     ( entityGui == desk || entityGui == gameLocal.FindEntity(rangeLobbyDesk) ) ) {
				if ( zsecPairTest ) UseZSecPairRange( *this, desk );
				else if ( pinkyTest ) UsePinkyRange( *this, desk );
				else if ( vagaryTest ) UseVagaryRange( *this, desk );
				else if ( resurrectionTest ) UseResurrectionRange( *this, desk );
				else UseRevenantRange( *this, desk );
			}
		}
		return true;
	}
	const char *const buyCommands[] = { "medBuy1", "medBuy2", "medBuy3", "medBuy4" };
	const bool atStation = (!gameLocal.isMultiplayer || (gameLocal.gameType==GAME_COOP && gameLocal.isServer)) && health > 0 && entityGui && entityGui == focusGUIent &&
		focusUI && IsMedUpgradeGui( focusUI->Name() );
	for ( int i = MED_SERUM; i < MED_PAGE_COUNT; ++i ) {
		if ( token.Icmp( medPages[i].command ) == 0 ) {
			if ( atStation ) {
				focusUI->SetStateInt( "med_page", i );
				UpdateMedPanel( *this, focusUI );
			}
			return true;
		}
	}
	for ( int line = 0; line < MED_LEVELS; ++line ) {
		if ( token.Icmp( buyCommands[line] ) != 0 ) {
			continue;
		}
		if ( atStation ) {
			const medPage_t page = MedPage( *focusUI );
			const int row = line;
			if ( row >= medPages[page].rows ) return true;
			const medStationOffer_t offer( *this );
			const medUpgrade_t item = offer.Row( page, row );
			if ( item.CanBuy( offer.credits ) ) {
				spawnArgs.SetInt( MED_SPENT, offer.spent + item.price );
				InstallMedUpgrade( page, row );
				const idDict *pickup = gameLocal.FindEntityDefDict( medPages[page].pickup, false );
				if ( pickup ) {
					const char *acquire = pickup->GetString( "snd_acquire" );
					if ( *acquire ) StartSoundShader( declManager->FindSound( acquire ), SND_CHANNEL_ITEM, 0, false, NULL );
					inventory.AddPickupName( item.name.c_str(), pickup->GetString( "inv_icon" ) );
				}
				if ( hud ) hud->HandleNamedEvent( page == MED_SUIT ? "armorPulse" : "healthPulse" );
			}
			UpdateMedPanel( *this, focusUI );
		}
		return true;
	}

	if ( token.Icmp( "addhealth" ) == 0 ) {
		if ( gameLocal.IsReaper() ) return true;
		if ( (!gameLocal.isMultiplayer || (gameLocal.gameType==GAME_COOP && gameLocal.isServer)) && entityGui && entityGui == focusGUIent && health > 0 &&
				focusUI && IsMedUpgradeGui( focusUI->Name() ) ) {
			const int stock = entityGui->spawnArgs.GetInt( "gui_parm1" );
			const int needed = idMath::ClampInt( 0, HEALTH_PER_DOSE, inventory.maxHealth - health );
			const int dose = idMath::ClampInt( 0, needed, stock );
			if ( dose > 0 ) {
				health += dose;
				entityGui->spawnArgs.SetInt( "gui_parm1", stock - dose );
				focusUI->SetStateInt( "gui_parm1", stock - dose );
				focusUI->SetStateInt( "player_health", health );
				focusUI->StateChanged( gameLocal.time );
			}
			return true;
		}
		if ( entityGui && health < 100 ) {
			int _health = entityGui->spawnArgs.GetInt( "gui_parm1" );
			int amt = ( _health >= HEALTH_PER_DOSE ) ? HEALTH_PER_DOSE : _health;
			_health -= amt;
			entityGui->spawnArgs.SetInt( "gui_parm1", _health );
			if ( entityGui->GetRenderEntity() && entityGui->GetRenderEntity()->gui[ 0 ] ) {
				entityGui->GetRenderEntity()->gui[ 0 ]->SetStateInt( "gui_parm1", _health );
			}
			health += amt;
			if ( health > 100 ) {
				health = 100;
			}
		}
		return true;
	}

	if ( token.Icmp( "ready" ) == 0 ) {
		PerformImpulse( IMPULSE_17 );
		return true;
	}

	if (!token.Icmp("rpSealDoor")) {
		if(objectiveSystemOpen && objectiveSystem && objectiveSystem->GetStateBool("pda_module_open")) {
			idDoor *door=QuickDoor(*this);
			if(door && objectiveSystem->GetStateInt("rp_door_id")==gameLocal.GetSpawnId(door)) {
				door->spawnArgs.SetInt("rp_lock_until",gameLocal.time+4000);
				spawnArgs.SetInt("rp_lockout",gameLocal.time+10500);
				door->Close();
			}
			objectiveSystem->SetStateBool("rp_door",false);
		}
		return true;
	}
	if (!token.Icmp("rpTrackModules")) {
		if (objectiveSystem && objectiveSystemOpen) {
			objectiveSystem->SetStateBool("rp_tracking",!objectiveSystem->GetStateBool("rp_tracking"));
			UpdatePDAModules();
		}
		return true;
	}
	if ( token.Icmp( "pdaModuleArchive" ) == 0 || token.Icmp( "pdaSelectModule" ) == 0 ) {
		if ( objectiveSystemOpen && objectiveSystem && !gameLocal.isMultiplayer && objectiveSystem->GetStateBool( "pda_personal" ) ) {
			objectiveSystem->SetStateBool( "pda_module_open", true );
			UpdatePDAModules( token.Icmp( "pdaSelectModule" ) == 0 );
		}
		return true;
	}

	if ( token.Icmp( "updatepda" ) == 0 ) {
		UpdatePDAInfo( true );
		return true;
	}

	if ( token.Icmp( "updatepda2" ) == 0 ) {
		UpdatePDAInfo( false );
		return true;
	}

	if ( token.Icmp( "stoppdavideo" ) == 0 ) {
		if ( objectiveSystem && objectiveSystemOpen && pdaVideoWave.Length() > 0 ) {
			StopSound( SND_CHANNEL_PDA, false );
		}
		return true;
	}

	if ( token.Icmp( "close" ) == 0 ) {
		if ( objectiveSystem && objectiveSystemOpen ) {
			TogglePDA();
		}
	}

	if ( token.Icmp( "playpdavideo" ) == 0 ) {
		if ( objectiveSystem && objectiveSystemOpen && pdaVideo.Length() > 0 ) {
			const idMaterial *mat = declManager->FindMaterial( pdaVideo );
			if ( mat ) {
				int c = mat->GetNumStages();
				for ( int i = 0; i < c; i++ ) {
					const shaderStage_t *stage = mat->GetStage(i);
					if ( stage && stage->texture.cinematic ) {
						stage->texture.cinematic->ResetTime( gameLocal.time );
					}
				}
				if ( pdaVideoWave.Length() ) {
					const idSoundShader *shader = declManager->FindSound( pdaVideoWave );
					StartSoundShader( shader, SND_CHANNEL_PDA, 0, false, NULL );
				}
			}
		}
	}

	if ( token.Icmp( "playpdaaudio" ) == 0 ) {
		if ( objectiveSystem && objectiveSystemOpen && pdaAudio.Length() > 0 ) {
			const idSoundShader *shader = declManager->FindSound( pdaAudio );
			int ms;
			StartSoundShader( shader, SND_CHANNEL_PDA, 0, false, &ms );
			StartAudioLog();
			spawnArgs.SetInt("rp_pda_voice_end",gameLocal.time+ms+150);
			CancelEvents( &EV_Player_StopAudioLog );
			PostEventMS( &EV_Player_StopAudioLog, ms + 150 );
		}
		return true;
	}

	if ( token.Icmp( "stoppdaaudio" ) == 0 ) {
		if ( objectiveSystem && objectiveSystemOpen && pdaAudio.Length() > 0 ) {
			// idSoundShader *shader = declManager->FindSound( pdaAudio );
			StopAudioLog();
			StopSound( SND_CHANNEL_PDA, false );
		}
		return true;
	}

	src->UnreadToken( &token );
	return false;
}

/*
==============
idPlayer::Collide
==============
*/
bool idPlayer::Collide( const trace_t &collision, const idVec3 &velocity ) {
	idEntity *other;

	if ( gameLocal.isClient ) {
		return false;
	}

	other = gameLocal.entities[ collision.c.entityNum ];
	if ( other ) {
		other->Signal( SIG_TOUCH );
		if ( !spectating ) {
			if ( other->RespondsTo( EV_Touch ) ) {
				other->ProcessEvent( &EV_Touch, this, &collision );
			}
		} else {
			if ( other->RespondsTo( EV_SpectatorTouch ) ) {
				other->ProcessEvent( &EV_SpectatorTouch, this, &collision );
			}
		}
	}
	return false;
}


/*
================
idPlayer::UpdateLocation

Searches nearby locations
================
*/
void idPlayer::UpdateLocation( void ) {
	if ( hud ) {
		idLocationEntity *locationEntity = gameLocal.LocationForPoint( GetEyePosition() );
		if ( locationEntity ) {
			hud->SetStateString( "location", locationEntity->GetLocation() );
		} else {
			hud->SetStateString( "location", common->GetLanguageDict()->GetString( "#str_02911" ) );
		}
	}
}

/*
================
idPlayer::ClearFocus

Clears the focus cursor
================
*/
void idPlayer::ClearFocus( void ) {
	focusCharacter	= NULL;
	focusGUIent		= NULL;
	focusUI			= NULL;
	focusVehicle	= NULL;
	talkCursor		= 0;
}

/*
================
idPlayer::UpdateFocus

Searches nearby entities for interactive guis, possibly making one of them
the focus and sending it a mouse move event
================
*/
void idPlayer::UpdateFocus( void ) {
	idClipModel *clipModelList[ MAX_GENTITIES ];
	idClipModel *clip;
	int			listedClipModels;
	idEntity	*oldFocus;
	idEntity	*ent;
	idUserInterface *oldUI;
	idAI		*oldChar;
	int			oldTalkCursor;
	int			i, j;
	idVec3		start, end;
	bool		allowFocus;
	const char *command;
	trace_t		trace;
	guiPoint_t	pt;
	const idKeyValue *kv;
	sysEvent_t	ev;
	idUserInterface *ui;

	if ( gameLocal.inCinematic ) {
		return;
	}

	// only update the focus character when attack button isn't pressed so players
	// can still chainsaw NPC's
	if ( (gameLocal.isMultiplayer && gameLocal.gameType!=GAME_COOP) || ( !focusCharacter && ( usercmd.buttons & BUTTON_ATTACK ) ) ) {
		allowFocus = false;
	} else {
		allowFocus = true;
	}

	oldFocus		= focusGUIent;
	oldUI			= focusUI;
	oldChar			= focusCharacter;
	oldTalkCursor	= talkCursor;

	if ( focusTime <= gameLocal.time ) {
		ClearFocus();
	}

	// don't let spectators interact with GUIs
	if ( spectating ) {
		return;
	}

	start = GetEyePosition();
	end = start + viewAngles.ToForward() * 80.0f;

	// player identification -> names to the hud
	if ( gameLocal.isMultiplayer && entityNumber == gameLocal.localClientNum ) {
		idVec3 end = start + viewAngles.ToForward() * 768.0f;
		gameLocal.clip.TracePoint( trace, start, end, MASK_SHOT_BOUNDINGBOX, this );
		int iclient = -1;
		if ( ( trace.fraction < 1.0f ) && ( trace.c.entityNum < MAX_CLIENTS ) ) {
			iclient = trace.c.entityNum;
		}
		if ( MPAim != iclient ) {
			lastMPAim = MPAim;
			MPAim = iclient;
			lastMPAimTime = gameLocal.realClientTime;
		}
	}

	idBounds bounds( start );
	bounds.AddPoint( end );

	listedClipModels = gameLocal.clip.ClipModelsTouchingBounds( bounds, -1, clipModelList, MAX_GENTITIES );

	// no pretense at sorting here, just assume that there will only be one active
	// gui within range along the trace
	for ( i = 0; i < listedClipModels; i++ ) {
		clip = clipModelList[ i ];
		ent = clip->GetEntity();

		if ( ent->IsHidden() ) {
			continue;
		}

		if ( allowFocus ) {
			if ( ent->IsType( idAFAttachment::Type ) ) {
				idEntity *body = static_cast<idAFAttachment *>( ent )->GetBody();
				if ( body && body->IsType( idAI::Type ) && ( static_cast<idAI *>( body )->GetTalkState() >= TALK_OK ) ) {
					gameLocal.clip.TracePoint( trace, start, end, MASK_SHOT_RENDERMODEL, this );
					if ( ( trace.fraction < 1.0f ) && ( trace.c.entityNum == ent->entityNumber ) ) {
						ClearFocus();
						focusCharacter = static_cast<idAI *>( body );
						talkCursor = 1;
						focusTime = gameLocal.time + FOCUS_TIME;
						break;
					}
				}
				continue;
			}

			if ( ent->IsType( idAI::Type ) ) {
				if ( static_cast<idAI *>( ent )->GetTalkState() >= TALK_OK ) {
					// The pistol guard's visible surface moves around the crosshair
					// when he turns. Use his solid body, still respecting walls.
					const bool guard = ent->spawnArgs.GetInt("rp_escort")==1 && ent->spawnArgs.GetBool("reprisal_ally");
					gameLocal.clip.TracePoint( trace, start, end, guard ? MASK_SHOT_BOUNDINGBOX : MASK_SHOT_RENDERMODEL, this );
					if ( ( trace.fraction < 1.0f ) && ( trace.c.entityNum == ent->entityNumber ) ) {
						ClearFocus();
						focusCharacter = static_cast<idAI *>( ent );
						talkCursor = 1;
						focusTime = gameLocal.time + FOCUS_TIME;
						break;
					}
				}
				continue;
			}

			if ( ent->IsType( idAFEntity_Vehicle::Type ) ) {
				gameLocal.clip.TracePoint( trace, start, end, MASK_SHOT_RENDERMODEL, this );
				if ( ( trace.fraction < 1.0f ) && ( trace.c.entityNum == ent->entityNumber ) ) {
					ClearFocus();
					focusVehicle = static_cast<idAFEntity_Vehicle *>( ent );
					focusTime = gameLocal.time + FOCUS_TIME;
					break;
				}
				continue;
			}
		}

		if ( !ent->GetRenderEntity() || !ent->GetRenderEntity()->gui[ 0 ] || !ent->GetRenderEntity()->gui[ 0 ]->IsInteractive() ) {
			continue;
		}

		if ( ent->spawnArgs.GetBool( "inv_item" ) ) {
			// don't allow guis on pickup items focus
			continue;
		}

		pt = gameRenderWorld->GuiTrace( ent->GetModelDefHandle(), start, end );
		if ( pt.x != -1 ) {
			// we have a hit
			renderEntity_t *focusGUIrenderEntity = ent->GetRenderEntity();
			if ( !focusGUIrenderEntity ) {
				continue;
			}

			if ( pt.guiId == 1 ) {
				ui = focusGUIrenderEntity->gui[ 0 ];
			} else if ( pt.guiId == 2 ) {
				ui = focusGUIrenderEntity->gui[ 1 ];
			} else {
				ui = focusGUIrenderEntity->gui[ 2 ];
			}

			if ( ui == NULL ) {
				continue;
			}

			ClearFocus();
			focusGUIent = ent;
			focusUI = ui;
			coopGuiTraceTime = gameLocal.time;
			sync_guip.guiId=pt.guiId;
			sync_guip.x=pt.x*SCREEN_WIDTH;
			sync_guip.y=pt.y*SCREEN_HEIGHT;
#ifdef COOP_TEST
			if (getenv("COOP_ROUTE") && oldFocus!=ent) gameLocal.Printf("PANEL p=%d name=%s xy=%g,%g\n",entityNumber,ent->GetName(),sync_guip.x,sync_guip.y);
#endif
			if ( oldFocus != ent || ui != oldUI ) {
				UpdateMedPanel( *this, ui );
			}

			if ( oldFocus != ent ) {
				// new activation
				// going to see if we have anything in inventory a gui might be interested in
				// need to enumerate inventory items
				focusUI->SetStateInt( "inv_count", inventory.items.Num() );
				for ( j = 0; j < inventory.items.Num(); j++ ) {
					idDict *item = inventory.items[ j ];
					const char *iname = item->GetString( "inv_name" );
					const char *iicon = item->GetString( "inv_icon" );
					const char *itext = item->GetString( "inv_text" );

					focusUI->SetStateString( va( "inv_name_%i", j), iname );
					focusUI->SetStateString( va( "inv_icon_%i", j), iicon );
					focusUI->SetStateString( va( "inv_text_%i", j), itext );
					kv = item->MatchPrefix("inv_id", NULL);
					if ( kv ) {
						focusUI->SetStateString( va( "inv_id_%i", j ), kv->GetValue() );
					}
					focusUI->SetStateInt( iname, 1 );
				}


				for( j = 0; j < inventory.pdaSecurity.Num(); j++ ) {
					const char *p = inventory.pdaSecurity[ j ];
					if ( p && *p ) {
						focusUI->SetStateInt( p, 1 );
					}
				}

				int staminapercentage = ( StaminaCapacity() > 0.0f ? (int)( 100.0f * stamina / StaminaCapacity() ) : 100 );
				focusUI->SetStateString( "player_health", va("%i", health ) );
				focusUI->SetStateString( "player_stamina", va( "%i%%", staminapercentage ) );
				focusUI->SetStateString( "player_armor", va( "%i%%", inventory.armor ) );

				kv = focusGUIent->spawnArgs.MatchPrefix( "gui_parm", NULL );
				while ( kv ) {
					focusUI->SetStateString( kv->GetKey(), kv->GetValue() );
					kv = focusGUIent->spawnArgs.MatchPrefix( "gui_parm", kv );
				}
			}

			if(gameLocal.isClient && entityNumber==gameLocal.localClientNum && gameLocal.panelRevision &&
				(oldFocus!=ent || oldUI!=ui || appliedPanelRevision!=gameLocal.panelRevision)){
				for(int j=0;j<gameLocal.panelKeys.GetNumKeyVals();++j){
					const idKeyValue *kvp=gameLocal.panelKeys.GetKeyVal(j);
					ui->SetStateString(kvp->GetKey(),kvp->GetValue());
				}
				ui->StateChanged(gameLocal.time);
				appliedPanelRevision=gameLocal.panelRevision;
			}
			if ( gameLocal.gameType == GAME_COOP ) {
				focusUI->SetCursor( sync_guip.x, sync_guip.y );
				ev = sys->GenerateMouseMoveEvent( 0, 0 );
				command = focusUI->HandleEvent( &ev, gameLocal.time );
				if ( gameLocal.isServer ) HandleGuiCommands( focusGUIent, command );
			} else {
				// clamp the mouse to the corner
				ev = sys->GenerateMouseMoveEvent( -2000, -2000 );
				command = focusUI->HandleEvent( &ev, gameLocal.time );
				HandleGuiCommands( focusGUIent, command );

				// move to an absolute position
				ev = sys->GenerateMouseMoveEvent( pt.x * SCREEN_WIDTH, pt.y * SCREEN_HEIGHT );
				command = focusUI->HandleEvent( &ev, gameLocal.time );
				HandleGuiCommands( focusGUIent, command );
			}
			focusTime = gameLocal.time + FOCUS_GUI_TIME;
			break;
		}
	}

	if ( focusGUIent && focusUI ) {
		if ( !oldFocus || oldFocus != focusGUIent ) {
			// DG: tell the old UI it isn't focused anymore
			if ( oldFocus != NULL && oldUI != NULL ) {
				command = oldUI->Activate( false, gameLocal.time );
				// TODO: HandleGuiCommands( oldFocus, command ); ?
			} // DG end
			command = focusUI->Activate( true, gameLocal.time );
			HandleGuiCommands( focusGUIent, command );
			StartSound( "snd_guienter", SND_CHANNEL_ANY, 0, false, NULL );
			// HideTip();
			// HideObjective();
		}
	} else if ( oldFocus && oldUI ) {
		command = oldUI->Activate( false, gameLocal.time );
		HandleGuiCommands( oldFocus, command );
		StartSound( "snd_guiexit", SND_CHANNEL_ANY, 0, false, NULL );
	}

	if ( cursor && ( oldTalkCursor != talkCursor ) ) {
		cursor->SetStateInt( "talkcursor", talkCursor );
	}

	if ( oldChar != focusCharacter && hud ) {
		if ( focusCharacter ) {
			hud->SetStateString( "npc", focusCharacter->spawnArgs.GetString( "npc_name", "Joe" ) );
			hud->HandleNamedEvent( "showNPC" );
			// HideTip();
			// HideObjective();
		} else {
			hud->SetStateString( "npc", "" );
			hud->HandleNamedEvent( "hideNPC" );
		}
	}
}

/*
=================
idPlayer::CrashLand

Check for hard landings that generate sound events
=================
*/
void idPlayer::CrashLand( const idVec3 &oldOrigin, const idVec3 &oldVelocity ) {
	idVec3		origin, velocity;
	idVec3		gravityVector, gravityNormal;
	float		delta;
	float		hardDelta, fatalDelta;
	float		dist;
	float		vel, acc;
	float		t;
	float		a, b, c, den;
	waterLevel_t waterLevel;
	bool		noDamage;

	AI_SOFTLANDING = false;
	AI_HARDLANDING = false;

	// if the player is not on the ground
	if ( !physicsObj.HasGroundContacts() ) {
		return;
	}

	gravityNormal = physicsObj.GetGravityNormal();

	// if the player wasn't going down
	if ( ( oldVelocity * -gravityNormal ) >= 0.0f ) {
		return;
	}

	waterLevel = physicsObj.GetWaterLevel();

	// never take falling damage if completely underwater
	if ( waterLevel == WATERLEVEL_HEAD ) {
		return;
	}

	// no falling damage if touching a nodamage surface
	noDamage = false;
	for ( int i = 0; i < physicsObj.GetNumContacts(); i++ ) {
		const contactInfo_t &contact = physicsObj.GetContact( i );
		if ( contact.material->GetSurfaceFlags() & SURF_NODAMAGE ) {
			noDamage = true;
			StartSound( "snd_land_hard", SND_CHANNEL_ANY, 0, false, NULL );
			break;
		}
	}

	origin = GetPhysics()->GetOrigin();
	gravityVector = physicsObj.GetGravity();

	// calculate the exact velocity on landing
	dist = ( origin - oldOrigin ) * -gravityNormal;
	vel = oldVelocity * -gravityNormal;
	acc = -gravityVector.Length();

	a = acc / 2.0f;
	b = vel;
	c = -dist;

	den = b * b - 4.0f * a * c;
	if ( den < 0 ) {
		return;
	}
	t = ( -b - idMath::Sqrt( den ) ) / ( 2.0f * a );

	delta = vel + t * acc;
	delta = delta * delta * 0.0001;

	// reduce falling damage if there is standing water
	if ( waterLevel == WATERLEVEL_WAIST ) {
		delta *= 0.25f;
	}
	if ( waterLevel == WATERLEVEL_FEET ) {
		delta *= 0.5f;
	}

	if ( delta < 1.0f ) {
		return;
	}

	// allow falling a bit further for multiplayer
	if ( gameLocal.isMultiplayer ) {
		fatalDelta	= 75.0f;
		hardDelta	= 50.0f;
	} else {
		fatalDelta	= 65.0f;
		hardDelta	= 45.0f;
	}

	if ( delta > fatalDelta ) {
		AI_HARDLANDING = true;
		landChange = -32;
		landTime = gameLocal.time;
		if ( !noDamage ) {
			pain_debounce_time = gameLocal.time + pain_delay + 1;  // ignore pain since we'll play our landing anim
			Damage( NULL, NULL, idVec3( 0, 0, -1 ), "damage_fatalfall", 1.0f, 0 );
		}
	} else if ( delta > hardDelta ) {
		AI_HARDLANDING = true;
		landChange	= -24;
		landTime	= gameLocal.time;
		if ( !noDamage ) {
			pain_debounce_time = gameLocal.time + pain_delay + 1;  // ignore pain since we'll play our landing anim
			Damage( NULL, NULL, idVec3( 0, 0, -1 ), "damage_hardfall", 1.0f, 0 );
		}
	} else if ( delta > 30 ) {
		AI_HARDLANDING = true;
		landChange	= -16;
		landTime	= gameLocal.time;
		if ( !noDamage ) {
			pain_debounce_time = gameLocal.time + pain_delay + 1;  // ignore pain since we'll play our landing anim
			Damage( NULL, NULL, idVec3( 0, 0, -1 ), "damage_softfall", 1.0f, 0 );
		}
	} else if ( delta > 7 ) {
		AI_SOFTLANDING = true;
		landChange	= -8;
		landTime	= gameLocal.time;
	} else if ( delta > 3 ) {
		// just walk on
	}
}

/*
===============
idPlayer::BobCycle
===============
*/
static const char *SprintSoundForFloor( const idMaterial *floor ) {
	if ( !floor ) return NULL;
	const surfTypes_t type = floor->GetSurfaceType();
	if ( type == SURFTYPE_METAL || type == SURFTYPE_RICOCHET ) return "remake_sprint_metal";
	if ( type == SURFTYPE_STONE ) return "remake_sprint_concrete";
	if ( type != SURFTYPE_NONE ) return NULL;

	// Many retail floors have artwork and a collision model but no surface-type keyword.
	const char *name = floor->GetName();
	static const char *const masonry[] = { "concrete", "conc_panel", "cement", "brick", "stone", "marble" };
	for ( const char *part : masonry ) if ( idStr::FindText( name, part, false ) >= 0 ) return "remake_sprint_concrete";
	static const char *const metal[] = { "metal", "steel", "grate", "grill", "diamond", "stectile", "sflpanel",
		"sfloor", "sofloor", "diafloor", "gothallpanel", "coldstair", "reactorwalk", "reactorfloor" };
	for ( const char *part : metal ) if ( idStr::FindText( name, part, false ) >= 0 ) return "remake_sprint_metal";
	return NULL;
}

const char *idPlayer::SprintFootstepSound() const {
	if ( gameLocal.isMultiplayer || health <= 0 || bobFrac < 0.5f || physicsObj.IsCrouching() ||
		 !physicsObj.HasGroundContacts() || !( usercmd.buttons & BUTTON_RUN ) || !( usercmd.forwardmove || usercmd.rightmove ) ) return NULL;
	const idVec3 up = -physicsObj.GetGravityNormal();
	bool clipFloor = false;
	for ( int i = 0; i < physicsObj.GetNumContacts(); ++i ) {
		const contactInfo_t &contact = physicsObj.GetContact( i );
		if ( contact.normal * up < 0.65f ) continue;
		const idMaterial *floor = contact.material;
		if ( !floor || !idStr::Icmpn( floor->GetName(), "textures/common/", 16 ) ||
			 !idStr::Icmpn( floor->GetName(), "textures/decals/", 16 ) ) {
			clipFloor = true;
			continue;
		}
		return SprintSoundForFloor( floor );
	}
	if ( clipFloor ) {
		// Stairs and grates often put an invisible collision brush just above the visible surface.
		const idVec3 feet = physicsObj.GetOrigin();
		modelTrace_t trace;
		if ( gameRenderWorld->Trace( trace, feet + up * 4.0f, feet - up * 24.0f, 0.0f, true, true ) )
			return SprintSoundForFloor( trace.material );
	}
	return NULL;
}

void idPlayer::BobCycle( const idVec3 &pushVelocity ) {
	float		bobmove;
	int			deltaTime;
	idVec3		vel, gravityDir, velocity;
	idMat3		viewaxis;
	float		bob;
	float		delta;
	float		speed;
	float		f;

	//
	// calculate speed and cycle to be used for
	// all cyclic walking effects
	//
	velocity = physicsObj.GetLinearVelocity() - pushVelocity;

	gravityDir = physicsObj.GetGravityNormal();
	vel = velocity - ( velocity * gravityDir ) * gravityDir;
	xyspeed = vel.LengthFast();

	// do not evaluate the bob for other clients
	// when doing a spectate follow, don't do any weapon bobbing
	if ( gameLocal.isClient && entityNumber != gameLocal.localClientNum ) {
		viewBobAngles.Zero();
		viewBob.Zero();
		return;
	}

	if ( !physicsObj.HasGroundContacts() || influenceActive == INFLUENCE_LEVEL2 || ( gameLocal.isMultiplayer && spectating ) ) {
		// airborne
		bobCycle = 0;
		sprintStepTravel = 0.0f;
		bobFoot = 0;
		bobfracsin = 0;
	} else if ( ( !usercmd.forwardmove && !usercmd.rightmove ) || ( xyspeed <= MIN_BOB_SPEED ) ) {
		// start at beginning of cycle again
		bobCycle = 0;
		sprintStepTravel = 0.0f;
		bobFoot = 0;
		bobfracsin = 0;
	} else {
		if ( physicsObj.IsCrouching() ) {
			bobmove = pm_crouchbob.GetFloat();
			// ducked characters never play footsteps
		} else {
			// vary the bobbing based on the speed of the player
			bobmove = pm_walkbob.GetFloat() * ( 1.0f - bobFrac ) + pm_runbob.GetFloat() * bobFrac;
		}

		bobCycle = (int)( bobCycle + bobmove * gameLocal.msec ) & 255;
		bobFoot = ( bobCycle & 128 ) >> 7;
		// Players can turn view bobbing off. Pace the boot sounds by distance
		// travelled across the floor, excluding the velocity of a moving platform.
		if ( !gameLocal.isMultiplayer && bobFrac >= 0.5f && !physicsObj.IsCrouching() ) {
			sprintStepTravel += xyspeed * MS2SEC( gameLocal.msec );
			if ( sprintStepTravel >= SPRINT_STEP_DISTANCE ) {
				sprintStepTravel = fmodf( sprintStepTravel, SPRINT_STEP_DISTANCE );
				const char *step = SprintFootstepSound();
				if ( step ) StartSoundShader( declManager->FindSound( step ), SND_CHANNEL_BODY, 0, false, NULL );
			}
		} else {
			sprintStepTravel = 0.0f;
		}
		bobfracsin = idMath::Fabs( sin( ( bobCycle & 127 ) / 127.0 * idMath::PI ) );
	}

	// calculate angles for view bobbing
	viewBobAngles.Zero();

	viewaxis = viewAngles.ToMat3() * physicsObj.GetGravityAxis();

	// add angles based on velocity
	delta = velocity * viewaxis[0];
	viewBobAngles.pitch += delta * pm_runpitch.GetFloat();

	delta = velocity * viewaxis[1];
	viewBobAngles.roll -= delta * pm_runroll.GetFloat();

	// add angles based on bob
	// make sure the bob is visible even at low speeds
	speed = xyspeed > 200 ? xyspeed : 200;

	delta = bobfracsin * pm_bobpitch.GetFloat() * speed;
	if ( physicsObj.IsCrouching() ) {
		delta *= 3;		// crouching
	}
	viewBobAngles.pitch += delta;
	delta = bobfracsin * pm_bobroll.GetFloat() * speed;
	if ( physicsObj.IsCrouching() ) {
		delta *= 3;		// crouching accentuates roll
	}
	if ( bobFoot & 1 ) {
		delta = -delta;
	}
	viewBobAngles.roll += delta;

	// calculate position for view bobbing
	viewBob.Zero();

	if ( physicsObj.HasSteppedUp() ) {

		// check for stepping up before a previous step is completed
		deltaTime = gameLocal.time - stepUpTime;
		if ( deltaTime < STEPUP_TIME ) {
			stepUpDelta = stepUpDelta * ( STEPUP_TIME - deltaTime ) / STEPUP_TIME + physicsObj.GetStepUp();
		} else {
			stepUpDelta = physicsObj.GetStepUp();
		}
		if ( stepUpDelta > 2.0f * pm_stepsize.GetFloat() ) {
			stepUpDelta = 2.0f * pm_stepsize.GetFloat();
		}
		stepUpTime = gameLocal.time;
	}

	idVec3 gravity = physicsObj.GetGravityNormal();

	// if the player stepped up recently
	deltaTime = gameLocal.time - stepUpTime;
	if ( deltaTime < STEPUP_TIME ) {
		viewBob += gravity * ( stepUpDelta * ( STEPUP_TIME - deltaTime ) / STEPUP_TIME );
	}

	// add bob height after any movement smoothing
	bob = bobfracsin * xyspeed * pm_bobup.GetFloat();
	if ( bob > 6 ) {
		bob = 6;
	}
	viewBob[2] += bob;

	// add fall height
	delta = gameLocal.time - landTime;
	if ( delta < LAND_DEFLECT_TIME ) {
		f = delta / LAND_DEFLECT_TIME;
		viewBob -= gravity * ( landChange * f );
	} else if ( delta < LAND_DEFLECT_TIME + LAND_RETURN_TIME ) {
		delta -= LAND_DEFLECT_TIME;
		f = 1.0 - ( delta / LAND_RETURN_TIME );
		viewBob -= gravity * ( landChange * f );
	}
}

/*
================
idPlayer::UpdateDeltaViewAngles
================
*/
void idPlayer::UpdateDeltaViewAngles( const idAngles &angles ) {
	// set the delta angle
	idAngles delta;
	for( int i = 0; i < 3; i++ ) {
		delta[ i ] = angles[ i ] - SHORT2ANGLE( usercmd.angles[ i ] );
	}
	SetDeltaViewAngles( delta );
}

/*
================
idPlayer::SetViewAngles
================
*/
void idPlayer::SetViewAngles( const idAngles &angles ) {
	UpdateDeltaViewAngles( angles );
	viewAngles = angles;
}

/*
================
idPlayer::UpdateViewAngles
================
*/
void idPlayer::UpdateViewAngles( void ) {
	int i;
	idAngles delta;

	if ( !noclip && ( gameLocal.inCinematic || privateCameraView || gameLocal.GetCamera() || influenceActive == INFLUENCE_LEVEL2 || objectiveSystemOpen || coopRemotePda ) ) {
		// no view changes at all, but we still want to update the deltas or else when
		// we get out of this mode, our view will snap to a kind of random angle
		UpdateDeltaViewAngles( viewAngles );
		return;
	}

	if ( health > 0 && spawnArgs.FindKey("reprisal_stomp_target") && gameLocal.time - meleeStartTime < Max(560,
		DualStrike(spawnArgs) ? DUAL_IMPACT+136 : BootBeat(spawnArgs) ? BootBeat(spawnArgs)+155 :
		GloryImpact(spawnArgs.GetInt(gloryStyle),false,spawnArgs.GetInt("reprisal_pull_motion"))+84) ) {
		UpdateDeltaViewAngles(viewAngles);
		return;
	}

	// if dead
	if ( health <= 0 ) {
		if ( pm_thirdPersonDeath.GetBool() ) {
			viewAngles.roll = 0.0f;
			viewAngles.pitch = 30.0f;
		} else {
			viewAngles.roll = 40.0f;
			viewAngles.pitch = -15.0f;
		}
		return;
	}

	// circularly clamp the angles with deltas
	for ( i = 0; i < 3; i++ ) {
		cmdAngles[i] = SHORT2ANGLE( usercmd.angles[i] );
		if ( influenceActive == INFLUENCE_LEVEL3 ) {
			viewAngles[i] += idMath::ClampFloat( -1.0f, 1.0f, idMath::AngleDelta( idMath::AngleNormalize180( SHORT2ANGLE( usercmd.angles[i]) + deltaViewAngles[i] ) , viewAngles[i] ) );
		} else {
			viewAngles[i] = idMath::AngleNormalize180( SHORT2ANGLE( usercmd.angles[i]) + deltaViewAngles[i] );
		}
	}
	if ( !centerView.IsDone( gameLocal.time ) ) {
		viewAngles.pitch = centerView.GetCurrentValue(gameLocal.time);
	}

	// clamp the pitch
	if ( noclip ) {
		if ( viewAngles.pitch > 89.0f ) {
			// don't let the player look down more than 89 degrees while noclipping
			viewAngles.pitch = 89.0f;
		} else if ( viewAngles.pitch < -89.0f ) {
			// don't let the player look up more than 89 degrees while noclipping
			viewAngles.pitch = -89.0f;
		}
	} else {
		if ( viewAngles.pitch > pm_maxviewpitch.GetFloat() ) {
			// don't let the player look down enough to see the shadow of his (non-existant) feet
			viewAngles.pitch = pm_maxviewpitch.GetFloat();
		} else if ( viewAngles.pitch < pm_minviewpitch.GetFloat() ) {
			// don't let the player look up more than 89 degrees
			viewAngles.pitch = pm_minviewpitch.GetFloat();
		}
	}

	UpdateDeltaViewAngles( viewAngles );

	// orient the model towards the direction we're looking
	SetAngles( idAngles( 0, viewAngles.yaw, 0 ) );

	// save in the log for analyzing weapon angle offsets
	loggedViewAngles[ gameLocal.framenum & (NUM_LOGGED_VIEW_ANGLES-1) ] = viewAngles;
}

/*
==============
idPlayer::AdjustHeartRate

Player heartrate works as follows

DEF_HEARTRATE is resting heartrate

Taking damage when health is above 75 adjusts heart rate by 1 beat per second
Taking damage when health is below 75 adjusts heart rate by 5 beats per second
Maximum heartrate from damage is MAX_HEARTRATE

Firing a weapon adds 1 beat per second up to a maximum of COMBAT_HEARTRATE

Being at less than 25% stamina adds 5 beats per second up to ZEROSTAMINA_HEARTRATE

All heartrates are target rates.. the heart rate will start falling as soon as there have been no adjustments for 5 seconds
Once it starts falling it always tries to get to DEF_HEARTRATE

The exception to the above rule is upon death at which point the rate is set to DYING_HEARTRATE and starts falling
immediately to zero

Heart rate volumes go from zero ( -40 db for DEF_HEARTRATE to 5 db for MAX_HEARTRATE ) the volume is
scaled linearly based on the actual rate

Exception to the above rule is once the player is dead, the dying heart rate starts at either the current volume if
it is audible or -10db and scales to 8db on the last few beats
==============
*/
void idPlayer::AdjustHeartRate( int target, float timeInSecs, float delay, bool force ) {

	if ( heartInfo.GetEndValue() == target ) {
		return;
	}

	if ( AI_DEAD && !force ) {
		return;
	}

	lastHeartAdjust = gameLocal.time;

	heartInfo.Init( gameLocal.time + delay * 1000, timeInSecs * 1000, heartRate, target );
}

/*
==============
idPlayer::GetBaseHeartRate
==============
*/
float idPlayer::HealthForFeedback() const {
	return gameLocal.IsReaper() && health > 0 ? 100.f : float( health );
}

int idPlayer::GetBaseHeartRate( void ) {
	int base = idMath::FtoiFast( ( BASE_HEARTRATE + LOWHEALTH_HEARTRATE_ADJ ) - ( HealthForFeedback() / 100.0f ) * LOWHEALTH_HEARTRATE_ADJ );
	int rate = idMath::FtoiFast( base + ( ZEROSTAMINA_HEARTRATE - base ) * ( StaminaCapacity() > 0.0f ? 1.0f - stamina / StaminaCapacity() : 0.0f ) );
	int diff = ( lastDmgTime ) ? gameLocal.time - lastDmgTime : 99999;
	rate += ( diff < 5000 ) ? ( diff < 2500 ) ? ( diff < 1000 ) ? 15 : 10 : 5 : 0;
	return rate;
}

/*
==============
idPlayer::SetCurrentHeartRate
==============
*/
void idPlayer::SetCurrentHeartRate( void ) {

	int base = idMath::FtoiFast( ( BASE_HEARTRATE + LOWHEALTH_HEARTRATE_ADJ ) - ( HealthForFeedback() / 100.0f ) * LOWHEALTH_HEARTRATE_ADJ );

	if ( PowerUpActive( ADRENALINE )) {
		heartRate = 135;
	} else {
		heartRate = idMath::FtoiFast( heartInfo.GetCurrentValue( gameLocal.time ) );
		int currentRate = GetBaseHeartRate();
		if ( health >= 0 && gameLocal.time > lastHeartAdjust + 2500 ) {
			AdjustHeartRate( currentRate, 2.5f, 0.0f, false );
		}
	}

	int bps = idMath::FtoiFast( 60.0f / heartRate * 1000.0f );
	if ( gameLocal.time - lastHeartBeat > bps ) {
		int dmgVol = DMG_VOLUME;
		int deathVol = DEATH_VOLUME;
		int zeroVol = ZERO_VOLUME;
		float pct = 0.0;
		if ( heartRate > BASE_HEARTRATE && health > 0 ) {
			pct = (float)(heartRate - base) / (MAX_HEARTRATE - base);
			pct *= ((float)dmgVol - (float)zeroVol);
		} else if ( health <= 0 ) {
			pct = (float)(heartRate - DYING_HEARTRATE) / (BASE_HEARTRATE - DYING_HEARTRATE);
			if ( pct > 1.0f ) {
				pct = 1.0f;
			} else if (pct < 0.0f) {
				pct = 0.0f;
			}
			pct *= ((float)deathVol - (float)zeroVol);
		}

		pct += (float)zeroVol;

		if ( pct != zeroVol ) {
			StartSound( "snd_heartbeat", SND_CHANNEL_HEART, SSF_PRIVATE_SOUND, false, NULL );
			// modify just this channel to a custom volume
			soundShaderParms_t	parms;
			memset( &parms, 0, sizeof( parms ) );
			parms.volume = pct;
			refSound.referenceSound->ModifySound( SND_CHANNEL_HEART, &parms );
		}

		lastHeartBeat = gameLocal.time;
	}
}

/*
==============
idPlayer::UpdateAir
==============
*/
void idPlayer::TouchRecyclingGas() {
	recyclingGasContact = gameLocal.time;
}

void idPlayer::UpdateAir( void ) {
	if ( health <= 0 ) {
		return;
	}

	// see if the player is connected to the info_vacuum
	bool	newAirless = false;

	if ( gameLocal.vacuumAreaNum != -1 ) {
		int	num = GetNumPVSAreas();
		if ( num > 0 ) {
			int		areaNum;

			// if the player box spans multiple areas, get the area from the origin point instead,
			// otherwise a rotating player box may poke into an outside area
			if ( num == 1 ) {
				const int	*pvsAreas = GetPVSAreas();
				areaNum = pvsAreas[0];
			} else {
				areaNum = gameRenderWorld->PointInArea( this->GetPhysics()->GetOrigin() );
			}
			newAirless = gameRenderWorld->AreasAreConnected( gameLocal.vacuumAreaNum, areaNum, PS_BLOCK_AIR );
		}
	}

	const bool inPurgeGas = recyclingGasContact == gameLocal.time;
	const int capacity = Max( 1, pm_airTics.GetInteger() );
	if ( inPurgeGas ) {
		newAirless = true;
	} else if ( airless ) {
		spawnArgs.Delete( recyclingAirUntil );
	}

	if ( newAirless ) {
		if ( !airless ) {
			StartSound( "snd_decompress", SND_CHANNEL_ANY, SSF_GLOBAL, false, NULL );
			StartSound( "snd_noAir", SND_CHANNEL_BODY2, 0, false, NULL );
			if ( hud ) {
				hud->HandleNamedEvent( "noAir" );
			}
		}
		if ( inPurgeGas ) {
			// spawnArgs is saved by the base entity. Older saves enter with their existing air.
			int deadline;
			if ( !spawnArgs.GetInt( recyclingAirUntil, "0", deadline ) ) {
				deadline = RecyclingAirDeadline( airTics, capacity );
				spawnArgs.SetInt( recyclingAirUntil, deadline );
			}
			const int left = idMath::ClampInt( 0, RECYCLING_GAS_AIR_MS, deadline - gameLocal.time );
			airTics = left ? int( (static_cast<int64_t>( left ) * capacity + RECYCLING_GAS_AIR_MS - 1) / RECYCLING_GAS_AIR_MS ) : -1;
		} else {
			airTics--;
		}
		if ( airTics < 0 ) {
			airTics = 0;
			// check for damage
			const idDict *damageDef = gameLocal.FindEntityDefDict( "damage_noair", false );
			int dmgTiming = 1000 * ((damageDef) ? damageDef->GetFloat( "delay", "3.0" ) : 3.0f );
			if ( gameLocal.time > lastAirDamage + dmgTiming ) {
				Damage( NULL, NULL, vec3_origin, "damage_noair", 1.0f, 0 );
				lastAirDamage = gameLocal.time;
			}
		}

	} else {
		if ( airless ) {
			StartSound( "snd_recompress", SND_CHANNEL_ANY, SSF_GLOBAL, false, NULL );
			StopSound( SND_CHANNEL_BODY2, false );
			if ( hud ) {
				hud->HandleNamedEvent( "Air" );
			}
		}
		airTics+=2;	// regain twice as fast as lose
		if ( airTics > pm_airTics.GetInteger() ) {
			airTics = pm_airTics.GetInteger();
		}
	}

	airless = newAirless;

	if ( hud ) {
		hud->SetStateInt( "player_air", 100 * airTics / capacity );
	}
}

/*
==============
idPlayer::AddGuiPDAData
==============
 */
int idPlayer::AddGuiPDAData( const declType_t dataType, const char *listName, const idDeclPDA *src, idUserInterface *gui ) {
	int c, i;
	idStr work;
	if ( dataType == DECL_EMAIL ) {
		c = src->GetNumEmails();
		for ( i = 0; i < c; i++ ) {
			const idDeclEmail *email = src->GetEmailByIndex( i );
			if ( email == NULL ) {
				work = va( "-\tEmail %d not found\t-", i );
			} else {
				work = email->GetFrom();
				work += "\t";
				work += email->GetSubject();
				work += "\t";
				work += email->GetDate();
			}
			gui->SetStateString( va( "%s_item_%i", listName, i ), work );
		}
		return c;
	} else if ( dataType == DECL_AUDIO ) {
		c = src->GetNumAudios();
		for ( i = 0; i < c; i++ ) {
			const idDeclAudio *audio = src->GetAudioByIndex( i );
			if ( audio == NULL ) {
				work = va( "Audio Log %d not found", i );
			} else {
				work = audio->GetAudioName();
			}
			gui->SetStateString( va( "%s_item_%i", listName, i ), work );
		}
		return c;
	} else if ( dataType == DECL_VIDEO ) {
		c = inventory.videos.Num();
		for ( i = 0; i < c; i++ ) {
			const idDeclVideo *video = GetVideo( i );
			if ( video == NULL ) {
				work = va( "Video CD %s not found", inventory.videos[i].c_str() );
			} else {
				work = video->GetVideoName();
			}
			gui->SetStateString( va( "%s_item_%i", listName, i ), work );
		}
		return c;
	}
	return 0;
}

/*
==============
idPlayer::GetPDA
==============
 */
const idDeclPDA *idPlayer::GetPDA( void ) const {
	if ( inventory.pdas.Num() ) {
		return static_cast< const idDeclPDA* >( declManager->FindType( DECL_PDA, inventory.pdas[ 0 ] ) );
	} else {
		return NULL;
	}
}


/*
==============
idPlayer::GetVideo
==============
*/
const idDeclVideo *idPlayer::GetVideo( int index ) {
	if ( index >= 0 && index < inventory.videos.Num() ) {
		return static_cast< const idDeclVideo* >( declManager->FindType( DECL_VIDEO, inventory.videos[index], false ) );
	}
	return NULL;
}


// Use the same definitions as the PDA. The optional Doomstick attachments
// require its weapon definition, not an actual Doomstick in the inventory.
static const char *ModuleOwnerKey( const idDict &item ) {
	return item.GetString( "module_owner", item.GetString( "reprisal_lamp_owner" ) );
}

void idPlayer::GrantAllModules() {
	const idDict *catalog = gameLocal.FindEntityDefDict( "reprisal_pda_modules", false );
	if ( !catalog ) {
		gameLocal.Printf( "Weapon module catalog missing.\n" );
		return;
	}
	int granted = 0, available = 0;
	bool redraw = false;
	for ( const idKeyValue *entry = catalog->MatchPrefix( "entry_" ); entry; entry = catalog->MatchPrefix( "entry_", entry ) ) {
		const idDict *item = gameLocal.FindEntityDefDict( entry->GetValue(), false );
		if ( !item || idItem::MissingModuleWeapon( *item ) ) continue;
		const char *key = ModuleOwnerKey( *item );
		if ( !*key ) continue;
		++available;
		if ( HasWeaponModule( key ) ) continue;
		spawnArgs.SetBool( key, true );
		++granted;
		if ( !idStr::Icmp( key, SHIELD_COIL_OWNER ) ) {
			redraw |= HasSecurityShieldEquipped();
		} else {
			redraw |= currentWeapon >= 0 && currentWeapon == SlotForWeapon( item->GetString( "module_weapon", "weapon_pistol" ) );
		}
	}
	// Refresh the two live guns only once, without changing weapon, ammo or charges.
	if ( granted ) {
		if ( weapon.GetEntity() ) weapon.GetEntity()->RefreshMagazineCapacity();
		if ( dualWeapon.GetEntity() ) dualWeapon.GetEntity()->RefreshMagazineCapacity();
		if ( redraw && currentWeapon >= 0 && currentWeapon == idealWeapon && weapon.GetEntity() && weaponEnabled &&
		     !gameLocal.inCinematic && !gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) {
			spawnArgs.SetInt( "reprisal_module_redraw", currentWeapon );
		}
		UpdatePDAModules();
		inventory.weaponPulse = true;
	}
	gameLocal.Printf( "Weapon modules unlocked: %d new, %d available. Shield coil: %s.\n",
		granted, available, HasWeaponModule( SHIELD_COIL_OWNER ) ? "installed" : "unavailable" );
}

// Ownership is already persisted with the upgrade. The archive is rebuilt from the pickup
// definitions so old saves, new pickups and campaign transitions use the same source.
void idPlayer::UpdatePDAModules( bool useListSelection ) {
	if ( (gameLocal.isMultiplayer && gameLocal.gameType!=GAME_COOP) || !objectiveSystem ) return;

	const idDict *catalog = gameLocal.FindEntityDefDict( "reprisal_pda_modules", false );
	if ( !catalog ) return;
	idDoor *door=QuickDoor(*this);
	objectiveSystem->SetStateBool("rp_door",door!=NULL);
	objectiveSystem->SetStateInt("rp_door_id",door?gameLocal.GetSpawnId(door):0);
	// Stable catalog keys map to sectors, never to locker combinations.
	const bool tracker=objectiveSystem->GetStateBool("rp_tracking");
	objectiveSystem->SetStateString("rp_module_heading",common->GetLanguageDict()->GetGuiString(tracker?"#str_94158":"#str_91011"));
	const auto sector=[](int entry)->const char*{
		static const int sectors[]={0,2,1,3,4,5,9,11,10,7,6,11,8,4,4,9,8,10,11,10,12,10};
		return common->GetLanguageDict()->GetGuiString(va("#str_%d",94140+((entry>0 && entry<22)?sectors[entry]:0)));
	};
	int total=0,unlocked=0,chosenEntry=0;
	const idStr previous = objectiveSystem->GetStateString( "pda_module_id" );
	const int requested = objectiveSystem->GetStateInt( "listModules_sel_0", "-1" );
	int count = 0, selectedIndex = -1;
	const idDict *selected = NULL;
	idStr selectedId;
	for ( const idKeyValue *entry = catalog->MatchPrefix( "entry_" ); entry; entry = catalog->MatchPrefix( "entry_", entry ) ) {
		const idStr &id = entry->GetValue();
		const idDict *item = gameLocal.FindEntityDefDict( id, false );
		if (!item || idItem::MissingModuleWeapon(*item)) continue;
		total++;
		bool have=HasWeaponModule(ModuleOwnerKey(*item));
		if(have) unlocked++; else if(!tracker) continue;
		const char *title = common->GetLanguageDict()->GetGuiString( item->GetString( "pda_title", item->GetString( "inv_name" ) ) );
		idStr label;
		if (tracker) label=have?"+  ":"-  ";
		label+=title;
		objectiveSystem->SetStateString(va("listModules_item_%d",count),label);
		if ( !selected || ( useListSelection ? count == requested : !previous.Icmp( id ) ) ) {
			selected = item;
			selectedId = id;
			chosenEntry=atoi(entry->GetKey().c_str()+6);
			selectedIndex = count;
		}
		++count;
	}
	// The native list stops at its first absent key, including after loading fewer modules.
	for ( int i = count; objectiveSystem->State().FindKey( va( "listModules_item_%d", i ) ); ++i ) {
		objectiveSystem->DeleteStateVar( va( "listModules_item_%d", i ) );
	}
	objectiveSystem->SetStateInt( "pda_module_count", count );
	objectiveSystem->SetStateString("rp_module_count",va("%s  %d / %d",common->GetLanguageDict()->GetGuiString(tracker?"#str_94106":"#str_94105"),unlocked,total));
	objectiveSystem->SetStateInt( "listModules_sel_0", selectedIndex );
	objectiveSystem->SetStateString( "pda_module_id", selectedId );
	if ( selected ) {
		const idDict *weaponDef = gameLocal.FindEntityDefDict( selected->GetString( "module_weapon" ), false );
		const char *equipment = selected->GetString( "pda_equipment", weaponDef ? weaponDef->GetString( "inv_name" ) : "" );
		const idLangDict *lang = common->GetLanguageDict();
		objectiveSystem->SetStateString( "pda_module_weapon", lang->GetGuiString( equipment ) );
		objectiveSystem->SetStateString( "pda_module_title", lang->GetGuiString( selected->GetString( "pda_title", selected->GetString( "inv_name" ) ) ) );
		objectiveSystem->SetStateString( "pda_module_image", selected->GetString( "inv_icon" ) );
		objectiveSystem->SetStateFloat( "pda_module_aspect", selected->GetFloat( "pda_image_aspect", "2" ) );
		objectiveSystem->SetStateString( "pda_module_description", lang->GetGuiString( selected->GetString( "pda_description" ) ) );
		idStr control = lang->GetGuiString( "Passive upgrade" );
		const char *binding = selected->GetString( "pda_binding" );
		if ( *binding ) {
			const char *empty = common->GetLanguageDict()->GetString( "#str_07133" );
			idStr keys = common->KeysFromBinding( binding );
			const char *alias = selected->GetString( "pda_binding_alias" );
			if ( *alias && !keys.Icmp( empty ) ) keys = common->KeysFromBinding( alias );
			if ( !keys.Icmp( empty ) ) keys = lang->GetGuiString( "Unbound" );
			control = lang->GetGuiString( selected->GetString( "pda_action" ) );
			control += "  [ ";
			control += keys;
			control += " ]";
		}
		if(tracker) {
			const bool have=HasWeaponModule(ModuleOwnerKey(*selected));
			control=common->GetLanguageDict()->GetGuiString(have?"#str_94107":"#str_94108");
			control+="   /   ";control+=sector(chosenEntry);
		}
		objectiveSystem->SetStateString( "pda_module_control", control );
	} else {
		static const char *const details[] = { "pda_module_weapon", "pda_module_title", "pda_module_image", "pda_module_description", "pda_module_control" };
		for ( const char *key : details )
			objectiveSystem->SetStateString( key, "" );
	}
	objectiveSystem->StateChanged( gameLocal.time );
}

/*
==============
idPlayer::UpdatePDAInfo
==============
*/
void idPlayer::UpdatePDAInfo( bool updatePDASel ) {
	int j, sel;

	if ( objectiveSystem == NULL ) {
		return;
	}

	assert( hud );

	int currentPDA = objectiveSystem->State().GetInt( "listPDA_sel_0", "0" );
	if ( currentPDA == -1 ) {
		currentPDA = 0;
	}

	if ( updatePDASel ) {
		objectiveSystem->SetStateInt( "listPDAVideo_sel_0", 0 );
		objectiveSystem->SetStateInt( "listPDAEmail_sel_0", 0 );
		objectiveSystem->SetStateInt( "listPDAAudio_sel_0", 0 );
	}

	if ( currentPDA > 0 ) {
		currentPDA = inventory.pdas.Num() - currentPDA;
	}

	// Mark in the bit array that this pda has been read
	if ( currentPDA < 128 ) {
		inventory.pdasViewed[currentPDA >> 5] |= 1 << (currentPDA & 31);
	}

	pdaAudio = "";
	pdaVideo = "";
	pdaVideoWave = "";
	idStr name, data, preview, info, wave;
	for ( j = 0; j < MAX_PDAS; j++ ) {
		objectiveSystem->SetStateString( va( "listPDA_item_%i", j ), "" );
	}
	for ( j = 0; j < MAX_PDA_ITEMS; j++ ) {
		objectiveSystem->SetStateString( va( "listPDAVideo_item_%i", j ), "" );
		objectiveSystem->SetStateString( va( "listPDAAudio_item_%i", j ), "" );
		objectiveSystem->SetStateString( va( "listPDAEmail_item_%i", j ), "" );
		objectiveSystem->SetStateString( va( "listPDASecurity_item_%i", j ), "" );
	}
	for ( j = 0; j < inventory.pdas.Num(); j++ ) {

		const idDeclPDA *pda = static_cast< const idDeclPDA* >( declManager->FindType( DECL_PDA, inventory.pdas[j], false ) );

		if ( pda == NULL ) {
			continue;
		}

		int index = inventory.pdas.Num() - j;
		if ( j == 0 ) {
			// Special case for the first PDA
			index = 0;
		}

		if ( j != currentPDA && j < 128 && inventory.pdasViewed[j >> 5] & (1 << (j & 31)) ) {
			// This pda has been read already, mark in gray
			objectiveSystem->SetStateString( va( "listPDA_item_%i", index), va(S_COLOR_GRAY "%s", pda->GetPdaName()) );
		} else {
			// This pda has not been read yet
		objectiveSystem->SetStateString( va( "listPDA_item_%i", index), pda->GetPdaName() );
		}

		const char *security = pda->GetSecurity();
		if ( j == currentPDA || (currentPDA == 0 && security && *security ) ) {
			if ( *security == 0 ) {
				security = common->GetLanguageDict()->GetString( "#str_00066" );
			}
			objectiveSystem->SetStateString( "PDASecurityClearance", security );
		}

		if ( j == currentPDA ) {

			objectiveSystem->SetStateString( "pda_icon", pda->GetIcon() );
			objectiveSystem->SetStateString( "pda_id", pda->GetID() );
			objectiveSystem->SetStateString( "pda_title", pda->GetTitle() );

			if ( j == 0 ) {
				// Selected, personal pda
				// Add videos
				if ( updatePDASel || !inventory.pdaOpened ) {
				objectiveSystem->HandleNamedEvent( "playerPDAActive" );
				objectiveSystem->SetStateString( "pda_personal", "1" );
					inventory.pdaOpened = true;
				}
				objectiveSystem->SetStateString( "pda_location", hud->State().GetString("location") );
				objectiveSystem->SetStateString( "pda_name", cvarSystem->GetCVarString( "ui_name") );
				AddGuiPDAData( DECL_VIDEO, "listPDAVideo", pda, objectiveSystem );
				sel = objectiveSystem->State().GetInt( "listPDAVideo_sel_0", "0" );
				const idDeclVideo *vid = NULL;
				if ( sel >= 0 && sel < inventory.videos.Num() ) {
					vid = static_cast< const idDeclVideo * >( declManager->FindType( DECL_VIDEO, inventory.videos[ sel ], false ) );
				}
				if ( vid ) {
					pdaVideo = vid->GetRoq();
					pdaVideoWave = vid->GetWave();
					objectiveSystem->SetStateString( "PDAVideoTitle", vid->GetVideoName() );
					objectiveSystem->SetStateString( "PDAVideoVid", vid->GetRoq() );
					objectiveSystem->SetStateString( "PDAVideoIcon", vid->GetPreview() );
					objectiveSystem->SetStateString( "PDAVideoInfo", vid->GetInfo() );
				} else {
					//FIXME: need to precache these in the player def
					objectiveSystem->SetStateString( "PDAVideoVid", "sound/vo/video/welcome.tga" );
					objectiveSystem->SetStateString( "PDAVideoIcon", "sound/vo/video/welcome.tga" );
					objectiveSystem->SetStateString( "PDAVideoTitle", "" );
					objectiveSystem->SetStateString( "PDAVideoInfo", "" );
				}
			} else {
				// Selected, non-personal pda
				// Add audio logs
				if ( updatePDASel ) {
				objectiveSystem->HandleNamedEvent( "playerPDANotActive" );
				objectiveSystem->SetStateString( "pda_personal", "0" );
				objectiveSystem->SetStateBool( "pda_module_open", false );
					inventory.pdaOpened = true;
				}
				objectiveSystem->SetStateString( "pda_location", pda->GetPost() );
				objectiveSystem->SetStateString( "pda_name", pda->GetFullName() );
				int audioCount = AddGuiPDAData( DECL_AUDIO, "listPDAAudio", pda, objectiveSystem );
				objectiveSystem->SetStateInt( "audioLogCount", audioCount );
				sel = objectiveSystem->State().GetInt( "listPDAAudio_sel_0", "0" );
				const idDeclAudio *aud = NULL;
				if ( sel >= 0 ) {
					aud = pda->GetAudioByIndex( sel );
				}
				if ( aud ) {
					pdaAudio = aud->GetWave();
					objectiveSystem->SetStateString( "PDAAudioTitle", aud->GetAudioName() );
					objectiveSystem->SetStateString( "PDAAudioIcon", aud->GetPreview() );
					objectiveSystem->SetStateString( "PDAAudioInfo", aud->GetInfo() );
				} else {
					objectiveSystem->SetStateString( "PDAAudioIcon", "sound/vo/video/welcome.tga" );
					objectiveSystem->SetStateString( "PDAAutioTitle", "" );
					objectiveSystem->SetStateString( "PDAAudioInfo", "" );
				}
			}
			// add emails
			name = "";
			data = "";
			int numEmails = pda->GetNumEmails();
			if ( numEmails > 0 ) {
				AddGuiPDAData( DECL_EMAIL, "listPDAEmail", pda, objectiveSystem );
				sel = objectiveSystem->State().GetInt( "listPDAEmail_sel_0", "-1" );
				if ( sel >= 0 && sel < numEmails ) {
					const idDeclEmail *email = pda->GetEmailByIndex( sel );
					name = email->GetSubject();
					data = email->GetBody();
				}
			}
			objectiveSystem->SetStateString( "PDAEmailTitle", name );
			objectiveSystem->SetStateString( "PDAEmailText", data );
		}
	}
	if ( objectiveSystem->State().GetInt( "listPDA_sel_0", "-1" ) == -1 ) {
		objectiveSystem->SetStateInt( "listPDA_sel_0", 0 );
	}
	objectiveSystem->StateChanged( gameLocal.time );
}

/*
==============
idPlayer::TogglePDA
==============
*/
void idPlayer::TogglePDA( void ) {
	if ( objectiveSystem == NULL ) {
		return;
	}

	if ( inventory.pdas.Num() == 0 ) {
		ShowTip( spawnArgs.GetString( "text_infoTitle" ), spawnArgs.GetString( "text_noPDA" ), true );
		return;
	}

	assert( hud );

	if ( !objectiveSystemOpen ) {
		int j, c = inventory.items.Num();
		objectiveSystem->SetStateInt( "inv_count", c );
		for ( j = 0; j < MAX_INVENTORY_ITEMS; j++ ) {
			objectiveSystem->SetStateString( va( "inv_name_%i", j ), "" );
			objectiveSystem->SetStateString( va( "inv_icon_%i", j ), "" );
			objectiveSystem->SetStateString( va( "inv_text_%i", j ), "" );
		}
		for ( j = 0; j < c; j++ ) {
			idDict *item = inventory.items[j];
			if ( !item->GetBool( "inv_pda" ) ) {
				const char *iname = item->GetString( "inv_name" );
				const char *iicon = item->GetString( "inv_icon" );
				const char *itext = item->GetString( "inv_text" );
				objectiveSystem->SetStateString( va( "inv_name_%i", j ), iname );
				objectiveSystem->SetStateString( va( "inv_icon_%i", j ), iicon );
				objectiveSystem->SetStateString( va( "inv_text_%i", j ), itext );
				const idKeyValue *kv = item->MatchPrefix( "inv_id", NULL );
				if ( kv ) {
					objectiveSystem->SetStateString( va( "inv_id_%i", j ), kv->GetValue() );
				}
			}
		}

		for ( j = 0; j < MAX_WEAPONS; j++ ) {
			const char *weapnum = va( "def_weapon%d", j );
			const char *hudWeap = va( "weapon%d", j );
			int weapstate = 0;
			if ( inventory.weapons & ( 1 << j ) ) {
				const char *weap = spawnArgs.GetString( weapnum );
				if ( weap && *weap ) {
					weapstate++;
				}
			}
			objectiveSystem->SetStateInt( hudWeap, weapstate );
		}

		objectiveSystem->SetStateBool( "pda_security_shield", ownsSecurityShield );
		SyncDoomstickCard( objectiveSystem, spawnArgs, inventory.weapons );
		objectiveSystem->SetStateInt( "listPDA_sel_0", inventory.selPDA );
		objectiveSystem->SetStateInt( "listPDAVideo_sel_0", inventory.selVideo );
		objectiveSystem->SetStateInt( "listPDAAudio_sel_0", inventory.selAudio );
		objectiveSystem->SetStateInt( "listPDAEmail_sel_0", inventory.selEMail );
		UpdatePDAInfo( false );
		UpdateObjectiveInfo();
		objectiveSystem->SetStateBool( "pda_module_open", false );
		UpdatePDAModules();
		bool interference=false;
		if(cvarSystem->GetCVarBool("g_horrorFX") && !gameLocal.inCinematic && !gameLocal.isMultiplayer) {
			idEntity *nearby[48]; const idVec3 eye=GetEyePosition();
			const int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(eye).Expand(310),CONTENTS_BODY,nearby,48);
			for(int i=0;i<n;i++) {
				idEntity *e=nearby[i];
				if(e->health>0 && !e->IsHidden() && e->IsType(idAI::Type) &&
				   !idStr::Icmpn(e->GetEntityDefName(),"monster_demon_",14) &&
				   (e->GetPhysics()->GetOrigin()-eye).LengthSqr()<Square(310.f)){interference=true;break;}
			}
		}
		objectiveSystem->SetStateBool("rp_interference",interference);
		objectiveSystem->Activate( true, gameLocal.time );
		hud->HandleNamedEvent( "pdaPickupHide" );
		hud->HandleNamedEvent( "videoPickupHide" );
	} else {
		inventory.selPDA = objectiveSystem->State().GetInt( "listPDA_sel_0" );
		inventory.selVideo = objectiveSystem->State().GetInt( "listPDAVideo_sel_0" );
		inventory.selAudio = objectiveSystem->State().GetInt( "listPDAAudio_sel_0" );
		inventory.selEMail = objectiveSystem->State().GetInt( "listPDAEmail_sel_0" );
		objectiveSystem->Activate( false, gameLocal.time );
	}
	objectiveSystemOpen ^= 1;
	if ( gameLocal.isClient && gameLocal.gameType == GAME_COOP && entityNumber == gameLocal.localClientNum ) {
		byte buffer[1];
		idBitMsg msg;
		msg.Init( buffer, sizeof( buffer ) );
		msg.BeginWriting();
		msg.WriteBits( objectiveSystemOpen, 1 );
		ClientSendEvent( EVENT_COOP_PDA_STATE, &msg );
	}
	if ( gameLocal.gameType == GAME_COOP && getenv( "COOP_CHECK" ) ) gameLocal.Printf( "COOP PDA open=%d p=%d\n", objectiveSystemOpen, entityNumber );
	if ( objectiveSystemOpen && !gameLocal.isMultiplayer && !gameLocal.inCinematic && !g_skipFX.GetBool() &&
	     gameLocal.time>=spawnArgs.GetInt("reprisal_static_next") ) {
		const idVec3 here=GetPhysics()->GetOrigin();
		for ( idEntity *e=gameLocal.activeEntities.Next();e;e=e->activeNode.Next() ) {
			if ( !e->IsType(idAI::Type) || e->IsHidden() || e->health<=0 || e->fl.isDormant ||
			     (e->GetPhysics()->GetOrigin()-here).LengthSqr()>Square(535.f) ||
			     idStr::Icmpn(e->GetEntityDefName(),"monster_demon_",14) || !gameLocal.InPlayerPVS(e) ) continue;
			spawnArgs.SetInt("reprisal_static_next",gameLocal.time+39000);
			spawnArgs.SetBool("reprisal_static_pda",true);
			break;
		}
	}
}

/*
==============
idPlayer::ToggleScoreboard
==============
*/
void idPlayer::ToggleScoreboard( void ) {
	scoreBoardOpen ^= 1;
}

/*
==============
idPlayer::Spectate
==============
*/
void idPlayer::Spectate( bool spectate ) {
	idBitMsg	msg;
	byte		msgBuf[MAX_EVENT_PARAM_SIZE];

	// track invisible player bug
	// all hiding and showing should be performed through Spectate calls
	// except for the private camera view, which is used for teleports
	assert( ( teleportEntity.GetEntity() != NULL ) || ( IsHidden() == spectating ) );

	if ( spectating == spectate ) {
		return;
	}

	spectating = spectate;

	if ( gameLocal.isServer ) {
		msg.Init( msgBuf, sizeof( msgBuf ) );
		msg.WriteBits( spectating, 1 );
		ServerSendEvent( EVENT_SPECTATE, &msg, false, -1 );
	}

	if ( spectating ) {
		// join the spectators
		ClearPowerUps();
		spectator = this->entityNumber;
		Init();
		StopRagdoll();
		SetPhysics( &physicsObj );
		physicsObj.DisableClip();
		Hide();
		Event_DisableWeapon();
		if ( hud ) {
			hud->HandleNamedEvent( "aim_clear" );
			MPAimFadeTime = 0;
		}
	} else {
		// put everything back together again
		currentWeapon = -1;	// to make sure the def will be loaded if necessary
		Show();
		Event_EnableWeapon();
	}
	SetClipModel();
}

/*
==============
idPlayer::SetClipModel
==============
*/
void idPlayer::SetClipModel( void ) {
	idBounds bounds;

	if ( spectating ) {
		bounds = idBounds( vec3_origin ).Expand( pm_spectatebbox.GetFloat() * 0.5f );
	} else {
		bounds[0].Set( -pm_bboxwidth.GetFloat() * 0.5f, -pm_bboxwidth.GetFloat() * 0.5f, 0 );
		bounds[1].Set( pm_bboxwidth.GetFloat() * 0.5f, pm_bboxwidth.GetFloat() * 0.5f, pm_normalheight.GetFloat() );
	}
	// the origin of the clip model needs to be set before calling SetClipModel
	// otherwise our physics object's current origin value gets reset to 0
	idClipModel *newClip;
	if ( pm_usecylinder.GetBool() ) {
		newClip = new idClipModel( idTraceModel( bounds, 8 ) );
		newClip->Translate( physicsObj.PlayerGetOrigin() );
		physicsObj.SetClipModel( newClip, 1.0f );
	} else {
		newClip = new idClipModel( idTraceModel( bounds ) );
		newClip->Translate( physicsObj.PlayerGetOrigin() );
		physicsObj.SetClipModel( newClip, 1.0f );
	}
}

/*
==============
idPlayer::UseVehicle
==============
*/
void idPlayer::UseVehicle( void ) {
	trace_t	trace;
	idVec3 start, end;
	idEntity *ent;

	if ( GetBindMaster() && GetBindMaster()->IsType( idAFEntity_Vehicle::Type ) ) {
		Show();
		static_cast<idAFEntity_Vehicle*>(GetBindMaster())->Use( this );
	} else {
		start = GetEyePosition();
		end = start + viewAngles.ToForward() * 80.0f;
		gameLocal.clip.TracePoint( trace, start, end, MASK_SHOT_RENDERMODEL, this );
		if ( trace.fraction < 1.0f ) {
			ent = gameLocal.entities[ trace.c.entityNum ];
			if ( ent && ent->IsType( idAFEntity_Vehicle::Type ) ) {
				Hide();
				static_cast<idAFEntity_Vehicle*>(ent)->Use( this );
			}
		}
	}
}

/*
==============
idPlayer::PerformImpulse
==============
*/
#include "StationLife.inl"
#include "StationSeat.inl"
#include "Washroom.inl"

#include "anim/GroundCastPose.inl"

bool idPlayer::StowWorldWeaponForHands() const {
    return (!gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP) && !gameLocal.inCinematic && health>0 && !spectating &&
        ((hiddenWeapon && !gameLocal.isMultiplayer) || ((fixtureKind==-Station::DryPalms || Sitting::Active(*this)) && FixtureDip(gameLocal.time)>.36f));
}

void idPlayer::RestWorldHands(idJointMat *joints,const int *parents,int now) {
    if(Sitting::Active(*this) && !gameLocal.inCinematic && health>0) {
        GroundCast::Rig rig={animator,joints,parents};
        const float yaw=idMath::AngleNormalize180(viewAngles.yaw-spawnArgs.GetFloat("rp_sit_yaw"));
        rig.Sit(spawnArgs.GetVector("rp_sit_target").z-renderEntity.origin.z,
            Sitting::Age(spawnArgs,now),idMath::ClampFloat(-94,94,yaw),viewAngles.pitch);
        return;
    }
    if(fixtureKind && abs(fixtureKind)==Station::DryPalms && HasFixtureControl()) {
        GroundCast::Rig rig={animator,joints,parents};
        const int age=now-fixtureStart;
        const idVec3 nozzle=(fixturePoint-renderEntity.origin)*renderEntity.axis.Transpose();
        for(int side:{1,-1}){
            const int a=rig.Find(side>0?"Luparm":"Ruparm");
            const int b=rig.Find(side>0?"Lloarm":"Rloarm");
            const int c=rig.Find(side>0?"Lhand":"Rhand");
            if(a<0 || b<0 || c<0)continue;
            const int t=age-(side<0?52:0);
            const float blend=GroundCast::Ramp(t,64,471)*(1-GroundCast::Ramp(t,2310,2750));
            const float pass=idMath::Sin((age-516)*.0069f);
            idVec3 target=nozzle+idVec3(-5.f+side*pass,side*4.f,.45f*side*pass);
            target.Lerp(rig.P(c),target,blend);
            rig.Reach(a,b,c,target,idVec3(-.72f,.55f*side,-.93f),blend);
        }
        return;
    }
    if(gameLocal.isMultiplayer || health<=0 || gameLocal.inCinematic || spectating ||
       af.IsActive() || privateCameraView || gameLocal.GetCamera() || quickStart>=0 ||
       (meleeStartTime>=0 && now<meleeEndTime) || shieldGuard || dualWeapon.GetEntity() ||
       (!hiddenWeapon && weaponEnabled && !(currentWeapon==weapon_fists &&
          (!weapon.GetEntity() || weapon.GetEntity()->IsHidden() || weapon.GetEntity()->IsHolstered()))))return;
    if(!hiddenWeapon && (idealWeapon!=weapon_fists || currentWeapon!=weapon_fists))return;
    const float walk=idMath::ClampFloat(0,1,GetPhysics()->GetLinearVelocity().ToVec2().Length()/125.f);
    GroundCast::Rig rig={animator,joints,parents};
    rig.RestArms(1.f,walk,fixtureKind!=0);
}



void idPlayer::PerformImpulse( int impulse ) {
	if (gameLocal.gameType==GAME_COOP && gameLocal.isServer && health>0 && !spectating) {
		if ( Sitting::Active(*this) && impulse!=IMPULSE_19 && impulse!=IMPULSE_37 ) { Sitting::Rise(*this); return; }
		if (impulse==IMPULSE_37) {
			// The press arrives in the user command and again as an event.
			if ( gameLocal.time-coopUseTime<150 ) return;
			coopUseTime=gameLocal.time;
			if ( Sitting::Active(*this) ) { Sitting::Rise(*this); return; }
			if ( !fixtureKind && HasFixtureControl() &&
			     (!ActiveGui() || spawnArgs.FindKey("rp_play") || spawnArgs.FindKey("rp_held_id")) && Station::ExtraUse(*this) ) return;
			TryFixture();
			return;
		}
		if (impulse==IMPULSE_31) { ToggleSecurityShield(); return; }
		if (impulse==IMPULSE_28) { UpdateKickInput( true ); return; }
		if (impulse==IMPULSE_32) { StartQuickGrenade(); return; }
		if (impulse==IMPULSE_34) {
			// The press arrives in the user command and again as an event.
			if ( gameLocal.time-coopLampTime<150 ) return;
			coopLampTime=gameLocal.time;
			if ( weapon.GetEntity() && weaponEnabled && !hiddenWeapon && !gameLocal.inCinematic && !privateCameraView )
				weapon.GetEntity()->ToggleTacticalLamp();
			return;
		}
		if (impulse==IMPULSE_33) { ToggleDualWield(); return; }
		if (impulse==IMPULSE_35 && !spawnArgs.FindKey("reprisal_stomp_target")) { StartGloryStomp(); return; }
	}
    if(!gameLocal.isMultiplayer && Sitting::Active(*this)) {
        Sitting::Rise(*this);
        return;
    }
	if ( !gameLocal.isMultiplayer ) {
		switch ( impulse ) {
			case IMPULSE_37: {
				if(!fixtureKind && HasFixtureControl() && !Sitting::Active(*this)) {
					if((!ActiveGui() || spawnArgs.FindKey("rp_play") || spawnArgs.FindKey("rp_held_id")) && Station::ExtraUse(*this))return;
					if(!ActiveGui() && spawnArgs.GetInt("rp_squad")) {
						trace_t tr;
						const idVec3 eye=GetEyePosition();
						const bool empty=!gameLocal.clip.TracePoint(tr,eye,eye+viewAngles.ToForward()*95,MASK_SHOT_RENDERMODEL,this);
						if(SquadUI::Begin(*this,empty))return;
					}
				}
				TryFixture();return;
			}
			case IMPULSE_36: {
				const idWeapon *gun = weapon.GetEntity();
				if ( handling.look >= 0 ) {
					if ( handling.leave < 0 ) handling.leave = gameLocal.time;
				} else if ( gun && weaponEnabled && !weaponGone && !hiddenWeapon && !spectating &&
				            !gameLocal.inCinematic && !privateCameraView && !objectiveSystemOpen && !ActiveGui() &&
				            currentWeapon == idealWeapon && health > 0 && gun->IsReady() && !gun->IsReloading() &&
				            !gun->IsInspecting() && !shieldGuard && gameLocal.time >= meleeEndTime && quickStart < 0 &&
				            !(usercmd.buttons & (BUTTON_6 | BUTTON_ATTACK | BUTTON_ZOOM)) ) {
					handling.look = gameLocal.time;
					handling.leave = -1;
					handling.slot = currentWeapon;
				}
				return;
			}
			case IMPULSE_28: UpdateKickInput( true ); return;
			case IMPULSE_35:
				if ( ShieldBashActive() && spawnArgs.FindKey("reprisal_pin_target") ) {
					spawnArgs.SetBool("reprisal_pin_queued",true);
				} else StartGloryStomp();
				return;
			case IMPULSE_31: ToggleSecurityShield(); return;
			case IMPULSE_32: StartQuickGrenade(); return;
			case IMPULSE_33: ToggleDualWield(); return;
			case IMPULSE_34:
				if ( weapon.GetEntity() && weaponEnabled && !hiddenWeapon && health > 0 &&
				     !spectating && !gameLocal.inCinematic && !privateCameraView )
					weapon.GetEntity()->ToggleTacticalLamp();
				return;
		}
	}

	if ( gameLocal.isClient ) {
		idBitMsg	msg;
		byte		msgBuf[MAX_EVENT_PARAM_SIZE];

		assert( entityNumber == gameLocal.localClientNum );
		msg.Init( msgBuf, sizeof( msgBuf ) );
		msg.BeginWriting();
		msg.WriteBits( impulse, 6 );
		ClientSendEvent( EVENT_IMPULSE, &msg );
	}

	if ( impulse >= IMPULSE_0 && impulse <= IMPULSE_12 ) {
		if ( ( !gameLocal.isMultiplayer || gameLocal.gameType == GAME_COOP ) && impulse == flashlightSlot ) {
			if ( gameLocal.isClient && gameLocal.gameType == GAME_COOP ) return;
			if ( health > 0 && !spectating && !gameLocal.inCinematic && !privateCameraView ) {
				if ( mountedFlashlight ) {
					SetArmorFlashlight( !armorLightOn );
				} else if ( ownsArmorFlashlight && weaponEnabled && !hiddenWeapon && !gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) {
					if ( idealWeapon == flashlightSlot ) {
						idealWeapon = FlashlightReturnWeapon();
						UpdateHudWeapon();
					} else {
						SelectWeapon( flashlightSlot, false );
					}
				}
			}
			return;
		}
		// Press the existing fists key a second time to take the axe.
		if ( CoopScenery::Gore() && impulse == weapon_fists && idealWeapon == weapon_fists &&
		     (inventory.weapons & (1<<FIRE_AXE_SLOT)) && !idStr::Icmp(spawnArgs.GetString("def_weapon14"),"weapon_fireaxe") ) {
			SelectWeapon(FIRE_AXE_SLOT,false);
			return;
		}
		if ( CoopScenery::Gore() && impulse==IMPULSE_3 && (idealWeapon==3 || !(inventory.weapons & (1<<3))) &&
		     (inventory.weapons & (1<<REAPER_SLOT)) && !idStr::Icmp(spawnArgs.GetString("def_weapon15"),"weapon_reaper") ) {
			SelectWeapon(REAPER_SLOT,false);
			return;
		}
		// The shotgun binding also works when only the double has been found.
		if ( CoopScenery::Gore() && impulse == IMPULSE_2 &&
				( inventory.weapons & ( 1 << DOUBLE_SHOTGUN_SLOT ) ) &&
				( idealWeapon == 2 || !( inventory.weapons & ( 1 << 2 ) ) ) ) {
			SelectWeapon( DOUBLE_SHOTGUN_SLOT, false );
			return;
		}
		const bool manualPistol = !gameLocal.isMultiplayer && impulse == shieldPistolSlot &&
			currentWeapon == idealWeapon && currentWeapon != impulse && !hiddenWeapon && !gameLocal.inCinematic && !privateCameraView;
		SelectWeapon( impulse, false );
		if ( manualPistol && idealWeapon == impulse && weapon.GetEntity() && weapon.GetEntity()->StartPistolQuickDraw() ) {
			buttonMask |= usercmd.buttons & BUTTON_ATTACK;
		}
		return;
	}

	switch( impulse ) {
		case IMPULSE_13: {
			Reload();
			break;
		}
		case IMPULSE_14: {
			NextWeapon();
			break;
		}
		case IMPULSE_15: {
			PrevWeapon();
			break;
		}
		case IMPULSE_17: {
			if ( gameLocal.isClient || entityNumber == gameLocal.localClientNum ) {
				gameLocal.mpGame.ToggleReady();
			}
			break;
		}
		case IMPULSE_18: {
			centerView.Init(gameLocal.time, 200, viewAngles.pitch, 0);
			break;
		}
		case IMPULSE_19: {
			if (gameLocal.gameType==GAME_COOP) {
				if ( entityNumber == gameLocal.localClientNum && !spectating && health > 0 ) TogglePDA();
				break;
			}
			// when we're not in single player, IMPULSE_19 is used for showScores
			// otherwise it opens the pda
			if ( !gameLocal.isMultiplayer ) {
				if ( objectiveSystemOpen ) {
					TogglePDA();
				} else if ( weapon_pda >= 0 ) {
					SelectWeapon( weapon_pda, true );
				}
			}
			break;
		}
		case IMPULSE_20: {
			if ( gameLocal.isClient || entityNumber == gameLocal.localClientNum ) {
				gameLocal.mpGame.ToggleTeam();
			}
			break;
		}
		case IMPULSE_22: {
			if ( gameLocal.isClient || entityNumber == gameLocal.localClientNum ) {
				gameLocal.mpGame.ToggleSpectate();
			}
			break;
		}
		case IMPULSE_28: {
			// The kick key. The server decides, votes stay on the console.
			if ( gameLocal.gameType == GAME_COOP ) break;
			if ( gameLocal.isClient || entityNumber == gameLocal.localClientNum ) {
				gameLocal.mpGame.CastVote( gameLocal.localClientNum, true );
			}
			break;
		}
		case IMPULSE_29: {
			if ( gameLocal.isClient || entityNumber == gameLocal.localClientNum ) {
				gameLocal.mpGame.CastVote( gameLocal.localClientNum, false );
			}
			break;
		}
		case IMPULSE_40: {
			UseVehicle();
			break;
		}
	}
}

bool idPlayer::HandleESC( void ) {
	if ( gameLocal.inCinematic ) {
		return SkipCinematic();
	}

	if ( objectiveSystemOpen ) {
		TogglePDA();
		return true;
	}

	return false;
}

bool idPlayer::SkipCinematic( void ) {
	StartSound( "snd_skipcinematic", SND_CHANNEL_ANY, 0, false, NULL );
	return gameLocal.SkipCinematic();
}

/*
==============
idPlayer::EvaluateControls
==============
*/
void idPlayer::EvaluateControls( void ) {
	UpdateQuickGrenade();
	UpdateShieldGuard();
	UpdateShieldCharge();
	if ( spawnArgs.FindKey("reprisal_demo_at") && gameLocal.time>=spawnArgs.GetInt("reprisal_demo_at") ) {
		idEntityPtr<idEntity> ref;
		if ( ref.SetSpawnId(spawnArgs.GetInt("reprisal_demo_id")) && ref.GetEntity() && !ref.GetEntity()->IsHidden() ) {
			idEntity *e=ref.GetEntity();
			if ( e->spawnArgs.GetInt("reprisal_test_desk") )
				CampaignHordes::TestAtmosphere(*this,*e,e->spawnArgs.GetInt("reprisal_test_desk"));
		}
		spawnArgs.Delete("reprisal_demo_at"); spawnArgs.Delete("reprisal_demo_id");
	}
	// check for respawning
	if ( health <= 0 ) {
		if ( ( gameLocal.time > minRespawnTime ) && ( usercmd.buttons & BUTTON_ATTACK ) ) {
			forceRespawn = true;
		} else if ( gameLocal.time > maxRespawnTime ) {
			forceRespawn = true;
		}
	}

	// in MP, idMultiplayerGame decides spawns
	if ( forceRespawn && !gameLocal.isMultiplayer && !g_testDeath.GetBool() ) {
		// in single player, we let the session handle restarting the level or loading a game
		gameLocal.sessionCommand = "died";
	}

	const bool newImpulse = ( ( usercmd.flags ^ oldFlags ) & UCF_IMPULSE_SEQUENCE ) != 0;
	if ( newImpulse && !spawnArgs.FindKey("reprisal_stomp_target") ) PerformImpulse( usercmd.impulse );
	// A single press can lead the moving target. Do not retry an old X on a new cast.
	if ( spawnArgs.FindKey("reprisal_finish_queue") && !spawnArgs.FindKey("reprisal_stomp_target") ) {
		if ( gameLocal.time > spawnArgs.GetInt("reprisal_finish_expiry") || !CanMelee() ||
		     currentWeapon != idealWeapon || (newImpulse && usercmd.impulse!=IMPULSE_35) ) ClearReelRequest();
		else if ( !newImpulse ) StartGloryStomp();
	}
	if ( spawnArgs.FindKey("reprisal_pin_target") ) {
		idEntityPtr<idAI> pin;
		pin.SetSpawnId(spawnArgs.GetInt("reprisal_pin_target"));
		idAI *actor=pin.GetEntity();
		if ( !actor || actor->health<=0 || actor->spawnArgs.GetInt("reprisal_pin_actor","-1")!=gameLocal.GetSpawnId(this) ||
		     actor->GloryTarget()==idAI::GLORY_NONE || !HasSecurityShieldEquipped() || !CanMelee() ||
		     currentWeapon!=idealWeapon || (actor->GetPhysics()->GetOrigin()-GetPhysics()->GetOrigin()).LengthSqr()>Square(85.f) ||
		     (actor->GetPhysics()->GetOrigin()-GetPhysics()->GetOrigin())*viewAngles.ToForward()<16.f ) {
			spawnArgs.Delete("reprisal_pin_target");
			spawnArgs.Delete("reprisal_pin_queued");
		} else if ( spawnArgs.GetBool("reprisal_pin_queued") && !ShieldBashActive() ) {
			if ( !spawnArgs.FindKey("reprisal_stomp_target") ) StartGloryStomp();
			spawnArgs.Delete("reprisal_pin_queued");
		}
	}
	if ( spawnArgs.FindKey("reprisal_stomp_target") ) UpdateGloryStomp();
	if ( kickHoldStart >= 0 ) UpdateKickInput( false );

	scoreBoardOpen = gameLocal.gameType != GAME_COOP && ( ( usercmd.buttons & BUTTON_SCORES ) != 0 || forceScoreBoard );

	oldFlags = usercmd.flags;

	AdjustSpeed();
	if ( shieldGuard ) CheckShieldStamina(); // Sprinting can lower the reserve in the same tick.

	// update the viewangles
	UpdateViewAngles();
    if(Sitting::Active(*this)) {
        Sitting::Aim(*this);
        SetAngles(idAngles(0,viewAngles.yaw,0));
    }
}

/*
==============
idPlayer::AdjustSpeed
==============
*/
void idPlayer::AdjustSpeed( void ) {
	float speed;
	bool recover = false;

	if ( spectating ) {
		speed = pm_spectatespeed.GetFloat();
		bobFrac = 0.0f;
	} else if ( noclip ) {
		speed = pm_noclipspeed.GetFloat();
		bobFrac = 0.0f;
	} else if ( !physicsObj.OnLadder() && ( usercmd.buttons & BUTTON_RUN ) && ( usercmd.forwardmove || usercmd.rightmove ) && ( usercmd.upmove >= 0 ) ) {
		const bool unlimitedSprint = CampaignBosses::HasUnlimitedSprint( *this );
		recover = unlimitedSprint;
		if ( !unlimitedSprint && !gameLocal.isMultiplayer && stamina > 0.0f && !physicsObj.IsCrouching() && !PowerUpActive( ADRENALINE ) ) {
			stamina -= SPRINT_DRAIN_PER_SECOND * MS2SEC( gameLocal.msec );
			lastExertionTime = gameLocal.time;
		}
		if ( stamina < 0 ) {
			stamina = 0;
		}
		if ( unlimitedSprint || !pm_stamina.GetFloat() || stamina > pm_staminathreshold.GetFloat() ) {
			bobFrac = 1.0f;
		} else if ( pm_staminathreshold.GetFloat() <= 0.0001f ) {
			bobFrac = 0.0f;
		} else {
			bobFrac = stamina / pm_staminathreshold.GetFloat();
		}
		const float runSpeed = pm_runspeed.GetFloat() * ( gameLocal.isMultiplayer ? 1.0f : 1.188f );
		speed = pm_walkspeed.GetFloat() * ( 1.0f - bobFrac ) + runSpeed * bobFrac;
	} else {
		speed = pm_walkspeed.GetFloat();
		bobFrac = 0.0f;
		recover = true;
	}
	if ( recover ) {
		float rate = pm_staminarate.GetFloat();
        if(!gameLocal.isMultiplayer && gameLocal.time<spawnArgs.GetInt("rp_java_until"))rate*=1.35f;
		if ( HasSteroid( *this, MED_RECOVERY ) ) {
			rate *= MED_RECOVERY_FACTOR;
		}

		// increase 25% faster when not moving
		if ( ( usercmd.forwardmove == 0 ) && ( usercmd.rightmove == 0 ) && ( !physicsObj.OnLadder() || ( usercmd.upmove == 0 ) ) ) {
			 rate *= 1.25f;
		}

		if ( !shieldGuard ) {
			const int sinceSpend = gameLocal.time - Max( lastExertionTime, shieldLastImpact );
			const int regenMsec = idMath::ClampInt( 0, gameLocal.msec, sinceSpend - STAMINA_RECHARGE_DELAY_MS );
			stamina = Min( StaminaCapacity(), stamina + rate * MS2SEC( regenMsec ) );
		}
	}

	if ( shieldGuard && spawnArgs.FindKey("reprisal_ram_start") ) {
		const int age=gameLocal.time-spawnArgs.GetInt("reprisal_ram_start");
		const float drive=KickCameraPulse(age,0,155,680);
		speed+=185.f*drive;
	}
	speed *= PowerUpModifier(SPEED);

	if ( influenceActive == INFLUENCE_LEVEL3 ) {
		speed *= 0.33f;
	}

	// Short leases expire even if a gripping actor is removed by a map event.
	if (spawnArgs.FindKey("rp_held_until")) {
		idEntityPtr<idAI> captor; captor.SetSpawnId(spawnArgs.GetInt("rp_gripped_by"));
		if(captor.GetEntity() && captor.GetEntity()->health>0 && gameLocal.time<spawnArgs.GetInt("rp_held_until")) {
			physicsObj.SetSpeed(8.f,8.f); return;
		}
		spawnArgs.Delete("rp_held_until");spawnArgs.Delete("rp_gripped_by");
	}
	physicsObj.SetSpeed( speed, pm_crouchspeed.GetFloat() );
}

/*
==============
idPlayer::AdjustBodyAngles
==============
*/
void idPlayer::AdjustBodyAngles( void ) {
	idMat3	lookAxis;
	idMat3	legsAxis;
	bool	blend;
	float	diff;
	float	frac;
	float	upBlend;
	float	forwardBlend;
	float	downBlend;

	if ( health < 0 ) {
		return;
	}

	blend = true;

	if ( !physicsObj.HasGroundContacts() ) {
		idealLegsYaw = 0.0f;
		legsForward = true;
	} else if ( usercmd.forwardmove < 0 ) {
		idealLegsYaw = idMath::AngleNormalize180( idVec3( -usercmd.forwardmove, usercmd.rightmove, 0.0f ).ToYaw() );
		legsForward = false;
	} else if ( usercmd.forwardmove > 0 ) {
		idealLegsYaw = idMath::AngleNormalize180( idVec3( usercmd.forwardmove, -usercmd.rightmove, 0.0f ).ToYaw() );
		legsForward = true;
	} else if ( ( usercmd.rightmove != 0 ) && physicsObj.IsCrouching() ) {
		if ( !legsForward ) {
			idealLegsYaw = idMath::AngleNormalize180( idVec3( idMath::Abs( usercmd.rightmove ), usercmd.rightmove, 0.0f ).ToYaw() );
		} else {
			idealLegsYaw = idMath::AngleNormalize180( idVec3( idMath::Abs( usercmd.rightmove ), -usercmd.rightmove, 0.0f ).ToYaw() );
		}
	} else if ( usercmd.rightmove != 0 ) {
		idealLegsYaw = 0.0f;
		legsForward = true;
	} else {
		legsForward = true;
		diff = idMath::Fabs( idealLegsYaw - legsYaw );
		idealLegsYaw = Sitting::Active(*this) ? 0.f : idealLegsYaw - idMath::AngleNormalize180( viewAngles.yaw - oldViewYaw );
		if ( diff < 0.1f ) {
			legsYaw = idealLegsYaw;
			blend = false;
		}
	}

	if ( !physicsObj.IsCrouching() ) {
		legsForward = true;
	}

	oldViewYaw = viewAngles.yaw;

	AI_TURN_LEFT = false;
	AI_TURN_RIGHT = false;
	if ( idealLegsYaw < -45.0f ) {
		idealLegsYaw = 0;
		AI_TURN_RIGHT = true;
		blend = true;
	} else if ( idealLegsYaw > 45.0f ) {
		idealLegsYaw = 0;
		AI_TURN_LEFT = true;
		blend = true;
	}

	if ( blend ) {
		legsYaw = legsYaw * 0.9f + idealLegsYaw * 0.1f;
	}
	legsAxis = idAngles( 0.0f, legsYaw, 0.0f ).ToMat3();
	animator.SetJointAxis( hipJoint, JOINTMOD_WORLD, legsAxis );

	// calculate the blending between down, straight, and up
	frac = Sitting::Active(*this) ? 0.f : viewAngles.pitch / 90.0f;
	if ( frac > 0.0f ) {
		downBlend		= frac;
		forwardBlend	= 1.0f - frac;
		upBlend			= 0.0f;
	} else {
		downBlend		= 0.0f;
		forwardBlend	= 1.0f + frac;
		upBlend			= -frac;
	}

	animator.CurrentAnim( ANIMCHANNEL_TORSO )->SetSyncedAnimWeight( 0, downBlend );
	animator.CurrentAnim( ANIMCHANNEL_TORSO )->SetSyncedAnimWeight( 1, forwardBlend );
	animator.CurrentAnim( ANIMCHANNEL_TORSO )->SetSyncedAnimWeight( 2, upBlend );

	animator.CurrentAnim( ANIMCHANNEL_LEGS )->SetSyncedAnimWeight( 0, downBlend );
	animator.CurrentAnim( ANIMCHANNEL_LEGS )->SetSyncedAnimWeight( 1, forwardBlend );
	animator.CurrentAnim( ANIMCHANNEL_LEGS )->SetSyncedAnimWeight( 2, upBlend );
}

/*
==============
idPlayer::InitAASLocation
==============
*/
void idPlayer::InitAASLocation( void ) {
	int		i;
	int		num;
	idVec3	size;
	idBounds bounds;
	idAAS	*aas;
	idVec3	origin;

	GetFloorPos( 64.0f, origin );

	num = gameLocal.NumAAS();
	aasLocation.SetGranularity( 1 );
	aasLocation.SetNum( num );
	for( i = 0; i < aasLocation.Num(); i++ ) {
		aasLocation[ i ].areaNum = 0;
		aasLocation[ i ].pos = origin;
		aas = gameLocal.GetAAS( i );
		if ( aas && aas->GetSettings() ) {
			size = aas->GetSettings()->boundingBoxes[0][1];
			bounds[0] = -size;
			size.z = 32.0f;
			bounds[1] = size;

			aasLocation[ i ].areaNum = aas->PointReachableAreaNum( origin, bounds, AREA_REACHABLE_WALK );
		}
	}
}

/*
==============
idPlayer::SetAASLocation
==============
*/
void idPlayer::SetAASLocation( void ) {
	int		i;
	int		areaNum;
	idVec3	size;
	idBounds bounds;
	idAAS	*aas;
	idVec3	origin;

	if ( !GetFloorPos( 64.0f, origin ) ) {
		return;
	}

	for( i = 0; i < aasLocation.Num(); i++ ) {
		aas = gameLocal.GetAAS( i );
		if ( !aas ) {
			continue;
		}

		size = aas->GetSettings()->boundingBoxes[0][1];
		bounds[0] = -size;
		size.z = 32.0f;
		bounds[1] = size;

		areaNum = aas->PointReachableAreaNum( origin, bounds, AREA_REACHABLE_WALK );
		if ( areaNum ) {
			aasLocation[ i ].pos = origin;
			aasLocation[ i ].areaNum = areaNum;
		}
	}
}

/*
==============
idPlayer::GetAASLocation
==============
*/
void idPlayer::GetAASLocation( idAAS *aas, idVec3 &pos, int &areaNum ) const {
	int i;

	if ( aas != NULL ) {
		for( i = 0; i < aasLocation.Num(); i++ ) {
			if ( aas == gameLocal.GetAAS( i ) ) {
				areaNum = aasLocation[ i ].areaNum;
				pos = aasLocation[ i ].pos;
				return;
			}
		}
	}

	areaNum = 0;
	pos = physicsObj.GetOrigin();
}

/*
==============
idPlayer::Move
==============
*/
void idPlayer::Move( void ) {
	float newEyeOffset;
	idVec3 oldOrigin;
	idVec3 oldVelocity;
	idVec3 pushVelocity;

	// save old origin and velocity for crashlanding
	oldOrigin = physicsObj.GetOrigin();
	oldVelocity = physicsObj.GetLinearVelocity();
	pushVelocity = physicsObj.GetPushedLinearVelocity();

	// set physics variables
	physicsObj.SetMaxStepHeight( pm_stepsize.GetFloat() );
	physicsObj.SetMaxJumpHeight( pm_jumpheight.GetFloat() );

	if ( noclip ) {
		physicsObj.SetContents( 0 );
		physicsObj.SetMovementType( PM_NOCLIP );
	} else if ( spectating ) {
		physicsObj.SetContents( 0 );
		physicsObj.SetMovementType( PM_SPECTATOR );
	} else if ( health <= 0 ) {
		physicsObj.SetContents( CONTENTS_CORPSE | CONTENTS_MONSTERCLIP );
		physicsObj.SetMovementType( PM_DEAD );
	} else if ( gameLocal.inCinematic || gameLocal.GetCamera() || privateCameraView || ( influenceActive == INFLUENCE_LEVEL2 ) ) {
		physicsObj.SetContents( CONTENTS_BODY );
		physicsObj.SetMovementType( PM_FREEZE );
	} else {
		physicsObj.SetContents( CONTENTS_BODY );
		physicsObj.SetMovementType( PM_NORMAL );
	}

	if ( spectating ) {
		physicsObj.SetClipMask( MASK_DEADSOLID );
	} else if ( health <= 0 ) {
		physicsObj.SetClipMask( MASK_DEADSOLID );
	} else {
		physicsObj.SetClipMask( MASK_PLAYERSOLID );
	}

	physicsObj.SetDebugLevel( g_debugMove.GetBool() );
	physicsObj.SetPlayerInput( usercmd, viewAngles );

	// FIXME: physics gets disabled somehow
	BecomeActive( TH_PHYSICS );
	RunPhysics();

	// update our last valid AAS location for the AI
	SetAASLocation();

	if ( spectating ) {
		newEyeOffset = 0.0f;
	} else if ( health <= 0 ) {
		newEyeOffset = pm_deadviewheight.GetFloat();
	} else if ( physicsObj.IsCrouching() ) {
		newEyeOffset = pm_crouchviewheight.GetFloat();
	} else if ( GetBindMaster() && GetBindMaster()->IsType( idAFEntity_Vehicle::Type ) ) {
		newEyeOffset = 0.0f;
	} else {
		newEyeOffset = pm_normalviewheight.GetFloat();
	}

	if ( EyeHeight() != newEyeOffset ) {
		if ( spectating ) {
			SetEyeHeight( newEyeOffset );
		} else {
			// smooth out duck height changes
			SetEyeHeight( EyeHeight() * pm_crouchrate.GetFloat() + newEyeOffset * ( 1.0f - pm_crouchrate.GetFloat() ) );
		}
	}

	if ( noclip || gameLocal.inCinematic || ( influenceActive == INFLUENCE_LEVEL2 ) ) {
		AI_CROUCH	= false;
		AI_ONGROUND	= ( influenceActive == INFLUENCE_LEVEL2 );
		AI_ONLADDER	= false;
		AI_JUMP		= false;
	} else {
		AI_CROUCH	= physicsObj.IsCrouching();
		AI_ONGROUND	= physicsObj.HasGroundContacts();
		AI_ONLADDER	= physicsObj.OnLadder();
		AI_JUMP		= physicsObj.HasJumped();

		// check if we're standing on top of a monster and give a push if we are
		idEntity *groundEnt = physicsObj.GetGroundEntity();
		if ( groundEnt && groundEnt->IsType( idAI::Type ) ) {
			idVec3 vel = physicsObj.GetLinearVelocity();
			if ( vel.ToVec2().LengthSqr() < 0.1f ) {
				vel.ToVec2() = physicsObj.GetOrigin().ToVec2() - groundEnt->GetPhysics()->GetAbsBounds().GetCenter().ToVec2();
				vel.ToVec2().NormalizeFast();
				vel.ToVec2() *= pm_walkspeed.GetFloat();
			} else {
				// give em a push in the direction they're going
				vel *= 1.1f;
			}
			physicsObj.SetLinearVelocity( vel );
		}
	}

	if ( AI_JUMP ) {
		// bounce the view weapon
		loggedAccel_t	*acc = &loggedAccel[currentLoggedAccel&(NUM_LOGGED_ACCELS-1)];
		currentLoggedAccel++;
		acc->time = gameLocal.time;
		acc->dir[2] = 200;
		acc->dir[0] = acc->dir[1] = 0;
	}

	if ( AI_ONLADDER ) {
		int old_rung = oldOrigin.z / LADDER_RUNG_DISTANCE;
		int new_rung = physicsObj.GetOrigin().z / LADDER_RUNG_DISTANCE;

		if ( old_rung != new_rung ) {
			StartSound( "snd_stepladder", SND_CHANNEL_ANY, 0, false, NULL );
		}
	}

	BobCycle( pushVelocity );
	if ( !noclip && !spectating && !AI_ONLADDER && ( usercmd.forwardmove || usercmd.rightmove ) && physicsObj.HasGroundContacts() ) {
		const idVec3 forward = idAngles( 0, viewAngles.yaw, 0 ).ToForward() * physicsObj.GetGravityAxis();
		const float stride = physicsObj.IsCrouching() ? 24.0f : 32.0f + 16.0f * bobFrac;
		WalkThroughBlood( oldOrigin, forward, stride, physicsObj.GetGroundEntity() );
	}
	CrashLand( oldOrigin, oldVelocity );
}

/*
==============
idPlayer::UpdateHud
==============
*/
void idPlayer::UpdateHud( void ) {
	idPlayer *aimed;

	if ( !hud ) {
		return;
	}

	if ( entityNumber != gameLocal.localClientNum ) {
		return;
	}

	// Retail pickup lines animate for 1.7 seconds. Feed one line per interval
	// instead of restarting several timelines on the same frame at the station.
	if ( inventory.pickupItemNames.Num() && gameLocal.time > inventory.nextItemPickup ) {
		if ( inventory.nextItemNum < 1 || inventory.nextItemNum > 5 ||
		     ( inventory.nextItemPickup && gameLocal.time - inventory.nextItemPickup > 2000 ) ) {
			inventory.nextItemNum = 1;
		}
		const int row = inventory.nextItemNum;
		if ( row == 1 ) inventory.onePickupTime = gameLocal.time;
		hud->SetStateString( va( "itemtext%i", row ), inventory.pickupItemNames[0].name );
		hud->SetStateString( va( "itemicon%i", row ), inventory.pickupItemNames[0].icon );
		hud->HandleNamedEvent( va( "itemPickup%i", row ) );
		inventory.pickupItemNames.RemoveIndex( 0 );
		inventory.nextItemNum = row == 5 ? 1 : row + 1;
		inventory.nextItemPickup = gameLocal.time + 400;
	}

	if ( gameLocal.realClientTime == lastMPAimTime ) {
		if ( MPAim != -1 && gameLocal.gameType == GAME_TDM
			&& gameLocal.entities[ MPAim ] && gameLocal.entities[ MPAim ]->IsType( idPlayer::Type )
			&& static_cast< idPlayer * >( gameLocal.entities[ MPAim ] )->team == team ) {
				aimed = static_cast< idPlayer * >( gameLocal.entities[ MPAim ] );
				hud->SetStateString( "aim_text", gameLocal.userInfo[ MPAim ].GetString( "ui_name" ) );
				hud->SetStateFloat( "aim_color", aimed->colorBarIndex );
				hud->HandleNamedEvent( "aim_flash" );
				MPAimHighlight = true;
				MPAimFadeTime = 0;	// no fade till loosing focus
		} else if ( MPAimHighlight ) {
			hud->HandleNamedEvent( "aim_fade" );
			MPAimFadeTime = gameLocal.realClientTime;
			MPAimHighlight = false;
		}
	}
	if ( MPAimFadeTime ) {
		assert( !MPAimHighlight );
		if ( gameLocal.realClientTime - MPAimFadeTime > 2000 ) {
			MPAimFadeTime = 0;
		}
	}

	hud->SetStateInt( "g_showProjectilePct", g_showProjectilePct.GetInteger() );
	if ( numProjectilesFired ) {
		hud->SetStateString( "projectilepct", va( "Hit %% %.1f", ( (float) numProjectileHits / numProjectilesFired ) * 100 ) );
	} else {
		hud->SetStateString( "projectilepct", "Hit % 0.0" );
	}

	if ( isLagged && gameLocal.isMultiplayer && gameLocal.localClientNum == entityNumber ) {
		hud->SetStateString( "hudLag", "1" );
	} else {
		hud->SetStateString( "hudLag", "0" );
	}
}

/*
==============
idPlayer::UpdateDeathSkin
==============
*/
void idPlayer::UpdateDeathSkin( bool state_hitch ) {
	if ( !( gameLocal.isMultiplayer || g_testDeath.GetBool() ) ) {
		return;
	}
	if ( health <= 0 ) {
		if ( !doingDeathSkin ) {
			deathClearContentsTime = spawnArgs.GetInt( "deathSkinTime" );
			doingDeathSkin = true;
			renderEntity.noShadow = true;
			if ( state_hitch ) {
				renderEntity.shaderParms[ SHADERPARM_TIME_OF_DEATH ] = gameLocal.time * 0.001f - 2.0f;
			} else {
				renderEntity.shaderParms[ SHADERPARM_TIME_OF_DEATH ] = gameLocal.time * 0.001f;
			}
			UpdateVisuals();
		}

		// wait a bit before switching off the content
		if ( deathClearContentsTime && gameLocal.time > deathClearContentsTime ) {
			SetCombatContents( false );
			deathClearContentsTime = 0;
		}
	} else {
		renderEntity.noShadow = false;
		renderEntity.shaderParms[ SHADERPARM_TIME_OF_DEATH ] = 0.0f;
		UpdateVisuals();
		doingDeathSkin = false;
	}
}

/*
==============
idPlayer::StartFxOnBone
==============
*/
void idPlayer::StartFxOnBone( const char *fx, const char *bone ) {
	idVec3 offset;
	idMat3 axis;
	jointHandle_t jointHandle = GetAnimator()->GetJointHandle( bone );

	if ( jointHandle == INVALID_JOINT ) {
		gameLocal.Printf( "Cannot find bone %s\n", bone );
		return;
	}

	if ( GetAnimator()->GetJointTransform( jointHandle, gameLocal.time, offset, axis ) ) {
		offset = GetPhysics()->GetOrigin() + offset * GetPhysics()->GetAxis();
		axis = axis * GetPhysics()->GetAxis();
	}

	idEntityFx::StartFx( fx, &offset, &axis, this, true );
}

/*
==============
idPlayer::Think

Called every tic for each player
==============
*/
void idPlayer::Think( void ) {
	if ( gameLocal.isServer && gameLocal.gameType == GAME_COOP && !coopProfileChecked && !spectating && !firstTimeSpawnedInMap ) {
		const idStr identity = CoopProfileKey();
		if ( identity != "name:" && identity != "name:Player" ) {
			coopProfileChecked = true;
			if ( gameLocal.RestoreCoopProfile( this ) ) {
				SpawnFromSpawnSpot();
				gameLocal.LoadGlobalInventory( entityNumber );
			}
		}
	}
	// Mirror only GUI flags. Access checks and item consumption remain server-side.
	if(gameLocal.isServer && gameLocal.gameType==GAME_COOP && !spectating && gameLocal.time>=panelCheckTime){
		panelCheckTime=gameLocal.time+100;
		idDict keys;
		for(int j=0;j<inventory.items.Num();++j){
			const char *key=inventory.items[j]->GetString("inv_name");
			if(*key)keys.Set(key,"1");
		}
		for(int j=0;j<inventory.pdaSecurity.Num();++j)
			if(inventory.pdaSecurity[j].Length())keys.Set(inventory.pdaSecurity[j],"1");
		idDict records;
		for ( int client = 0; client < gameLocal.numClients; ++client ) {
			idPlayer *other = gameLocal.GetClientByNum( client );
			if ( !other ) continue;
			for ( int j = 0; j < other->inventory.pdas.Num(); ++j ) records.Set( va( "pda:%s", other->inventory.pdas[j].c_str() ), "1" );
			for ( int j = 0; j < other->inventory.emails.Num(); ++j ) records.Set( va( "email:%s", other->inventory.emails[j].c_str() ), "1" );
			for ( int j = 0; j < other->inventory.videos.Num(); ++j ) records.Set( va( "video:%s", other->inventory.videos[j].c_str() ), "1" );
		}
		for ( const idKeyValue *kv = gameLocal.world->spawnArgs.MatchPrefix( "coop_objective:" ); kv; kv = gameLocal.world->spawnArgs.MatchPrefix( "coop_objective:", kv ) ) {
			records.Set( kv->GetKey().c_str() + 5, "1" );
		}
		if ( gameLocal.world->spawnArgs.FindKey( "coop_primary" ) ) records.Set( "primary", gameLocal.world->spawnArgs.GetString( "coop_primary" ) );
		const int sum=keys.Checksum() ^ records.Checksum();
		if(!panelSent || panelChecksum!=sum){
			if ( !panelSent ) {
				int room = 3000;
				for ( const idKeyValue *kv = gameLocal.world->spawnArgs.MatchPrefix( "coop_gui:" ); kv && room > 0; kv = gameLocal.world->spawnArgs.MatchPrefix( "coop_gui:", kv ) ) {
					records.Set( kv->GetKey().c_str() + 5, kv->GetValue() );
					room -= kv->GetKey().Length() + kv->GetValue().Length();
				}
			}
			byte buf[MAX_GAME_MESSAGE_SIZE];
			idBitMsg out;
			out.Init(buf,sizeof(buf)); out.BeginWriting();
			out.WriteByte(GAME_RELIABLE_MESSAGE_PANEL_KEYS);
			out.WriteDeltaDict(keys,NULL);
			out.WriteDeltaDict(records,NULL);
			networkSystem->ServerSendReliableMessage(entityNumber,out);
			panelSent=true; panelChecksum=sum;
		}
	}
	renderEntity_t *headRenderEnt;

	if ( !gameLocal.isMultiplayer && flashlightSlot >= 0 && mountedFlashlight != g_mountedFlashlight.GetBool() ) {
		ApplyFlashlightMode( mountedFlashlight ? armorLightOn : idealWeapon == flashlightSlot );
		UpdateHudWeapon();
	}
	UpdatePlayerIcons();
    const bool scenery=!gameLocal.isMultiplayer || CoopScenery::Host();
    if(scenery && !fixtureKind && !spawnArgs.FindKey("rp_drink_time") && !spectating && health>0){
        if(Sitting::Active(*this) && !spawnArgs.FindKey("rp_sit_lift") && HasFixtureControl() &&
           gameLocal.time-spawnArgs.GetInt("rp_sit_start")>=8900 && gameLocal.time>=spawnArgs.GetInt("rp_stretch_next")){
            if(Washroom::Hands(meleeAnimator,Station::Stretch)) {
                gripJoint=INVALID_JOINT;fixtureKind=-Station::Stretch;fixtureStart=gameLocal.time;
                spawnArgs.SetInt("rp_stretch_next",gameLocal.time+24300);
                if(g_debugDamage.GetBool())gameLocal.Printf("Seat stretch\n");
            }
        } else if((usercmd.buttons&BUTTON_ATTACK) && !(oldButtons&BUTTON_ATTACK) && !Sitting::Active(*this) &&
           gameLocal.world->spawnArgs.GetBool("no_Weapons") && HasMeleeControl() && !ActiveGui() &&
           quickStart<0 && gameLocal.time>meleeEndTime && (hiddenWeapon || !weaponEnabled)) {
            modelTrace_t hit;
            idEntity *e=NULL;
            if(Washroom::Aim(*this,hit,e)==Station::Screen && e && Station::Passive(*e) && Washroom::Hands(meleeAnimator,Station::Punch)){
                gripJoint=INVALID_JOINT;fixtureKind=Station::Punch;fixtureStart=gameLocal.time;
                fixturePoint=hit.point;spawnArgs.SetInt("rp_device",gameLocal.GetSpawnId(e));
            }
        }
    }
	if(fixtureKind || spawnArgs.FindKey("rp_drink_time"))UpdateFixture();
	if(scenery && gameLocal.world && health>0 && !spectating)Station::Update(*this);
	if(gameLocal.isMultiplayer && scenery && gameLocal.time>=spawnArgs.GetInt("rp_prompt_next")) {
		spawnArgs.SetInt("rp_prompt_next",gameLocal.time+160);
		spawnArgs.Set("rp_use_hint",HasFixtureControl() ? Washroom::Prompt(*this,!fixtureKind && !ActiveGui() && !focusCharacter && quickStart<0) : "");
	}

	if(scenery && gameLocal.time>=spawnArgs.GetInt("rp_wash_tick") &&
	   (physicsObj.GetWaterLevel()>=WATERLEVEL_WAIST || spawnArgs.GetInt("rp_wash_until")>gameLocal.time)) {
		spawnArgs.SetInt("rp_wash_tick",gameLocal.time+465);
		auto rinse=[&](const char *key) {
			const int n=spawnArgs.GetInt(key);
			if(n>0)spawnArgs.SetInt(key,n-1);
		};
		rinse("reprisal_hand_stains"); rinse("reprisal_visor_stains"); rinse("reprisal_saw_stains");
		for(int i=0;i<MAX_WEAPONS;i++) {
			const char *def=spawnArgs.GetString(va("def_weapon%d",i));
			if(*def)rinse(va("reprisal_spray_%s",def));
		}
		if(g_debugDamage.GetBool())gameLocal.Printf("Rinse hands %d shield %d\n",spawnArgs.GetInt("reprisal_hand_stains"),spawnArgs.GetInt("reprisal_visor_stains"));
	}
	if(gameLocal.world && gameLocal.world->spawnArgs.GetInt("rp_shadows")>0 &&
	   ((usercmd.buttons & BUTTON_ATTACK) || (armorLightOn && !armorLampEmpUntil) || (weapon.GetEntity() && weapon.GetEntity()->LampCastsLight())))
		spawnArgs.SetInt("rp_no_stealth",gameLocal.time+1180);
	// latch button actions
	oldButtons = usercmd.buttons;

	// grab out usercmd
	usercmd_t oldCmd = usercmd;
	usercmd = gameLocal.usercmds[ entityNumber ];



	if(scenery && gameLocal.world) {
		const bool freeHands=!fixtureKind && HasFixtureControl() && !Sitting::Active(*this) && !physicsObj.OnLadder() && quickStart<0;
		Station::PlayTick(*this,freeHands);
		Station::Carry(*this,freeHands);
	}
	if(!gameLocal.isMultiplayer && SquadUI::Tick(*this,!fixtureKind && HasFixtureControl() && !ActiveGui()))TryFixture();
	if ( spawnArgs.FindKey("reprisal_demon_queue") ) {
		const int waited=gameLocal.time-spawnArgs.GetInt("reprisal_queue_at");
		idEntity *panel=gameLocal.FindEntity("range_trauma_console");
		if ( !panel || health<=0 || bench.active || rangeRun.GetInteger() || waited>24000 ) spawnArgs.Delete("reprisal_demon_queue");
		else if ( waited>=0 && !objectiveSystemOpen && viewAngles.ToForward().x>.68f ) {
			const int mode=spawnArgs.GetInt("reprisal_demon_queue");
			spawnArgs.Delete("reprisal_demon_queue");
			if ( !SpawnDemonLab(*this,*panel,mode) ) ModuleConsoleStatus(*panel,"#str_91061");
				else if ( mode>=54 && mode<=63 ) {
					const char *kit[]={"weapon_pistol","weapon_fireaxe","weapon_fists","weapon_reaper",
                        "weapon_pistol","weapon_fireaxe","weapon_pistol","weapon_fists","weapon_pistol","weapon_fists"};
					const int slot=SlotForWeapon(kit[mode-54]);
					if ( slot>=0 && slot<MAX_WEAPONS ) {
						if ( DualWielding() ) HolsterDualWeapon(true);
						if ( SoulCubeOffhandSelected() ) SetSoulCubeOffhand(false);
						if ( !(inventory.weapons&(1<<slot)) ) Give("weapon",kit[mode-54]);
						if ( mode==54 || mode==58 ) { ownsSecurityShield=true; spawnArgs.SetBool("has_zsec_shield",true); }
						shieldStowed=mode!=54 && mode!=58;
						spawnArgs.SetBool("shield_stowed",shieldStowed);
						if ( mode==57 || mode==62 ) RefillRangeAmmo(*this,gameLocal.FindEntity(moduleConsoleName));
						SelectWeapon(slot,true);
                        if(mode==62 && (cvarSystem->GetCVarBool("g_allowDual") && cvarSystem->GetCVarInteger("g_campaignStyle")!=2)) {
                            dualOwned|=1<<slot;
                            spawnArgs.SetInt("rp_mix_draw",gameLocal.time+2600);
                        } else spawnArgs.Delete("rp_mix_draw");
                        UpdateHudWeapon();
					}
				}
		}
	}
	if ( spawnArgs.FindKey("rp_mix_draw") ) {
        if (gameLocal.time>spawnArgs.GetInt("rp_mix_draw") || DualWielding() || !(cvarSystem->GetCVarBool("g_allowDual") && cvarSystem->GetCVarInteger("g_campaignStyle")!=2)) spawnArgs.Delete("rp_mix_draw");
        else if(currentWeapon==idealWeapon && currentWeapon==SlotForWeapon("weapon_pistol") && weapon.GetEntity() && weapon.GetEntity()->IsReady() && pendingDualSlot<0) {
            spawnArgs.Delete("rp_mix_draw");
            ToggleDualWield();
        }
    }
    if ( spawnArgs.FindKey("reprisal_watch_lab") ) {
		const int waited=gameLocal.time-spawnArgs.GetInt("reprisal_watch_after");
		idEntity *panel=gameLocal.FindEntity("range_effects_console");
		if ( !panel || health<=0 || bench.active || rangeRun.GetInteger() || waited>24000 ) spawnArgs.Delete("reprisal_watch_lab");
		else if ( waited>=0 && !objectiveSystemOpen && viewAngles.ToForward().x>.68f ) {
			idToken choice; choice=spawnArgs.GetString("reprisal_watch_lab");
			spawnArgs.Delete("reprisal_watch_lab");
			if ( !UseEffectsDesk(*this,*panel,choice) ) ModuleConsoleStatus(*panel,"#str_91061");
		}
	}
	if ( (bench.active || rangeRun.GetInteger()) && bench.Step(*this,usercmd) ) {
		usercmd.forwardmove=usercmd.rightmove=usercmd.upmove=usercmd.buttons=0;
		usercmd.flags=oldCmd.flags; usercmd.impulse=oldCmd.impulse;
	}
	if(DualWielding() && !dualStowing && !(cvarSystem->GetCVarBool("g_allowDual") && cvarSystem->GetCVarInteger("g_campaignStyle")!=2) && meleeEndTime<=gameLocal.time) HolsterDualWeapon();
    // Reserve this click through release so it cannot also raise the
    // shield or fire a weapon when the hand returns to the grip.
    if (fixtureKind && (usercmd.buttons & BUTTON_6) && !((oldButtons | buttonMask) & BUTTON_6) &&
        HasFixtureControl() && Washroom::DrinkButton(*this, fixtureKind, fixtureStart)) {
        buttonMask |= BUTTON_6;
    }
	if ( !bench.active && !rangeRun.GetInteger() ) MapDualTriggers();
	// Clicks in a remote player's PDA must not reach the weapon. Hold them until released.
	if ( coopRemotePda ) buttonMask |= usercmd.buttons;
	buttonMask &= usercmd.buttons;
	usercmd.buttons &= ~buttonMask;
    // The seat sees only unconsumed requests to stand. Keep buttonMask
    // latched until the physical release, including a long drink press.
    if(Sitting::Active(*this))Sitting::Tick(*this,HasFixtureControl() && !af.IsActive());

	if ( gameLocal.inCinematic && gameLocal.skipCinematic ) {
		return;
	}

	// clear the ik before we do anything else so the skeleton doesn't get updated twice
	walkIK.ClearJointMods();

	// if this is the very first frame of the map, set the delta view angles
	// based on the usercmd angles
	if ( !spawnAnglesSet && ( gameLocal.GameState() != GAMESTATE_STARTUP ) ) {
		spawnAnglesSet = true;
		SetViewAngles( spawnAngles );
		oldFlags = usercmd.flags;
	}

	if ( objectiveSystemOpen || coopRemotePda || gameLocal.inCinematic || influenceActive ) {
		if ( objectiveSystemOpen && AI_PAIN ) {
			TogglePDA();
		}
		usercmd.forwardmove = 0;
		usercmd.rightmove = 0;
		usercmd.upmove = 0;
	}

	// log movement changes for weapon bobbing effects
	if ( usercmd.forwardmove != oldCmd.forwardmove ) {
		loggedAccel_t	*acc = &loggedAccel[currentLoggedAccel&(NUM_LOGGED_ACCELS-1)];
		currentLoggedAccel++;
		acc->time = gameLocal.time;
		acc->dir[0] = usercmd.forwardmove - oldCmd.forwardmove;
		acc->dir[1] = acc->dir[2] = 0;
	}

	if ( usercmd.rightmove != oldCmd.rightmove ) {
		loggedAccel_t	*acc = &loggedAccel[currentLoggedAccel&(NUM_LOGGED_ACCELS-1)];
		currentLoggedAccel++;
		acc->time = gameLocal.time;
		acc->dir[1] = usercmd.rightmove - oldCmd.rightmove;
		acc->dir[0] = acc->dir[2] = 0;
	}

	// freelook centering
	if ( ( usercmd.buttons ^ oldCmd.buttons ) & BUTTON_MLOOK ) {
		centerView.Init( gameLocal.time, 200, viewAngles.pitch, 0 );
	}

	// zooming
	if ( ( usercmd.buttons ^ oldCmd.buttons ) & BUTTON_ZOOM ) {
		if ( ( usercmd.buttons & BUTTON_ZOOM ) && weapon.GetEntity() ) {
			zoomFov.Init( gameLocal.time, 200.0f, CalcFov( false ), weapon.GetEntity()->GetZoomFov() );
		} else {
			zoomFov.Init( gameLocal.time, 200.0f, zoomFov.GetCurrentValue( gameLocal.time ), DefaultFov() );
		}
	}

	// if we have an active gui, we will unrotate the view angles as
	// we turn the mouse movements into gui events
	idUserInterface *gui = ActiveGui();
	if ( gui && gui != focusUI ) {
		RouteGuiMouse( gui );
	}

	// set the push velocity on the weapon before running the physics
	if ( weapon.GetEntity() ) {
		weapon.GetEntity()->SetPushVelocity( physicsObj.GetPushedLinearVelocity() );
	}

	EvaluateControls();

	if ( !af.IsActive() ) {
		AdjustBodyAngles();
		CopyJointsFromBodyToHead();
	}

	Move();

	if ( !g_stopTime.GetBool() ) {
		if ( !gameLocal.isMultiplayer && spawnArgs.GetInt("rp_squad") )
			idAI::UpdateEscorts( *this );

		if ( !noclip && !spectating && ( health > 0 ) && !IsHidden() ) {
			TouchTriggers();
		}

		// not done on clients for various reasons. don't do it on server and save the sound channel for other things
		if ( !gameLocal.isMultiplayer ) {
			SetCurrentHeartRate();
		}

		// update GUIs, Items, and character interactions
		if ( Sitting::Active( *this ) ) ClearFocus();
		else {
			UpdateFocus();
			CoopGuiInput();
		}

		UpdateLocation();

		// update player script
		UpdateScript();

		// service animations
		if ( !spectating && !af.IsActive() && !gameLocal.inCinematic ) {
			UpdateConditions();
			UpdateAnimState();
			CheckBlink();
		}

		// clear out our pain flag so we can tell if we recieve any damage between now and the next time we think
		AI_PAIN = false;
	}

	// calculate the exact bobbed view position, which is used to
	// position the view weapon, among other things
	CalculateFirstPersonView();

	// this may use firstPersonView, or a thirdPeroson / camera view
	CalculateRenderView();

	inventory.UpdateArmor();
	UpdateArmourGloves();
	AdvanceShieldHandoff();

	if ( spectating ) {
		UpdateSpectating();
	} else if ( health > 0 ) {
		UpdateWeapon();
	}
	if ( weapon.GetEntity() ) weapon.GetEntity()->FinishPhaseFrame();
	UpdateShieldPose();
	UpdateArmorFlashlight();

	UpdateAir();

	UpdateHud();

	UpdatePowerUps();

	UpdateDeathSkin( false );

	if ( gameLocal.isMultiplayer ) {
		DrawPlayerIcons();
	}

	if ( head.GetEntity() ) {
		headRenderEnt = head.GetEntity()->GetRenderEntity();
	} else {
		headRenderEnt = NULL;
	}

	if ( headRenderEnt ) {
		if ( influenceSkin ) {
			headRenderEnt->customSkin = influenceSkin;
		} else {
			headRenderEnt->customSkin = NULL;
		}
	}

	if ( gameLocal.isMultiplayer || g_showPlayerShadow.GetBool() ) {
		renderEntity.suppressShadowInViewID	= 0;
		if ( headRenderEnt ) {
			headRenderEnt->suppressShadowInViewID = 0;
		}
	} else {
		renderEntity.suppressShadowInViewID	= entityNumber+1;
		if ( headRenderEnt ) {
			headRenderEnt->suppressShadowInViewID = entityNumber+1;
		}
	}
	// never cast shadows from our first-person muzzle flashes
	renderEntity.suppressShadowInLightID = LIGHTID_VIEW_MUZZLE_FLASH + entityNumber;
	if ( headRenderEnt ) {
		headRenderEnt->suppressShadowInLightID = LIGHTID_VIEW_MUZZLE_FLASH + entityNumber;
	}

	if ( !g_stopTime.GetBool() ) {
		UpdateAnimation();

		Present();

		UpdateDamageEffects();

		LinkCombat();

		playerView.CalculateShake();
	}

	if ( !( thinkFlags & TH_THINK ) ) {
		gameLocal.Printf( "player %d not thinking?\n", entityNumber );
	}

	if ( g_showEnemies.GetBool() ) {
		idActor *ent;
		int num = 0;
		for( ent = enemyList.Next(); ent != NULL; ent = ent->enemyNode.Next() ) {
			gameLocal.Printf( "enemy (%d)'%s'\n", ent->entityNumber, ent->name.c_str() );
			gameRenderWorld->DebugBounds( colorRed, ent->GetPhysics()->GetBounds().Expand( 2 ), ent->GetPhysics()->GetOrigin() );
			num++;
		}
		gameLocal.Printf( "%d: enemies\n", num );
	}
}

/*
=================
idPlayer::RouteGuiMouse
=================
*/
void idPlayer::RouteGuiMouse( idUserInterface *gui ) {
	sysEvent_t ev;

	if ( usercmd.mx != oldMouseX || usercmd.my != oldMouseY ) {
		ev = sys->GenerateMouseMoveEvent( usercmd.mx - oldMouseX, usercmd.my - oldMouseY );
		gui->HandleEvent( &ev, gameLocal.time );
		oldMouseX = usercmd.mx;
		oldMouseY = usercmd.my;
	}
}

/*
==================
idPlayer::LookAtKiller
==================
*/
void idPlayer::LookAtKiller( idEntity *inflictor, idEntity *attacker ) {
	idVec3 dir;

	if ( attacker && attacker != this ) {
		dir = attacker->GetPhysics()->GetOrigin() - GetPhysics()->GetOrigin();
	} else if ( inflictor && inflictor != this ) {
		dir = inflictor->GetPhysics()->GetOrigin() - GetPhysics()->GetOrigin();
	} else {
		dir = viewAxis[ 0 ];
	}

	idAngles ang( 0, dir.ToYaw(), 0 );
	SetViewAngles( ang );
}

/*
==============
idPlayer::Kill
==============
*/
void idPlayer::Kill( bool delayRespawn, bool nodamage ) {
	if ( spectating ) {
		SpectateFreeFly( false );
	} else if ( health > 0 ) {
		godmode = false;
		if ( nodamage ) {
			ServerSpectate( true );
			forceRespawn = true;
		} else {
			Damage( this, this, vec3_origin, "damage_suicide", 1.0f, INVALID_JOINT );
			if ( delayRespawn ) {
				forceRespawn = false;
				int delay = spawnArgs.GetFloat( "respawn_delay" );
				minRespawnTime = gameLocal.time + SEC2MS( delay );
				maxRespawnTime = minRespawnTime + MAX_RESPAWN_TIME;
			}
		}
	}
}

/*
==================
idPlayer::Killed
==================
*/
static void DescribeLostRun(idPlayer &p,idEntity *attacker,const char *damage) {
	if(gameLocal.isMultiplayer || !cvarSystem->GetCVarBool("g_deathRecap")) return;
	auto loc=[](int key) { return common->GetLanguageDict()->GetString(va("#str_%d",key)); };
	idStr cause=damage?damage:"";
	cause.ToLower();
	auto has=[&](const char *s){return cause.Find(s)>=0;};
	int why=has("gas")?91828:has("noair")||has("drown")?91822:has("fall")?91823:
		has("crush")?91826:has("melee")||has("claw")||has("bite")||has("kick")?91820:
		has("splash")||has("expl")||has("grenade")||has("rocket")?91821:
		has("burn")||has("flame")?91824:has("plasma")||has("fireball")||has("bullet")||has("shot")||has("projectile")?91825:91827;
	idStr who=loc(attacker==&p?91819:91818);
	if(attacker && attacker!=&p && (attacker->IsType(idAI::Type)||attacker->IsType(idProjectile::Type))) {
		idStr label=attacker->GetEntityDefName();
		label.Replace("monster_","");label.Replace("demon_","");label.Replace("projectile_","");
		label.Replace("boss_","");label.Replace("hellknight","Hell Knight");label.Replace("zsec","Z-Sec");
		label.Replace("imp_","Imp ");label.Replace("machinegun","SMG");label.Replace("_"," ");
		if(label.Length()>0) { label[0]=idStr::ToUpper(label[0]);who=label; }
		const char *def=attacker->GetEntityDefName();
		if ( !idStr::Icmp(def,"monster_demon_imp") ) who=loc(91841);
		else if ( !idStr::Icmp(def,"monster_demon_hellknight") ) who=loc(91842);
		else if ( !idStr::Icmpn(def,"monster_zombie_",15) ) who=loc(91843);
		else if ( !idStr::Icmpn(def,"monster_zsec_",13) ) who=loc(91844);
		else if ( !idStr::Icmp(def,"monster_demon_revenant") ) who=loc(91845);
		else if ( !idStr::Icmp(def,"monster_demon_pinky") ) who=loc(91846);
		else if ( !idStr::Icmp(def,"monster_boss_cyberdemon") ) who=loc(91847);
		else if ( !idStr::Icmp(def,"monster_demon_mancubus") ) who=loc(91848);
		else if ( !idStr::Icmp(def,"monster_flying_cacodemon") ) who=loc(91849);
	}
	idStr place=gameLocal.GetMapName();place.StripPath();place.StripFileExtension();
	if(place=="reprisal_module_range") place=loc(91840);
	if(auto *room=gameLocal.LocationForPoint(p.GetEyePosition())) {
		const char *r=room->GetLocation();
		if(r && *r) place=common->GetLanguageDict()->GetString(r);
	}
	idStr message=loc(91815);message+="   ";message+=who;
	message+="\n";message+=loc(91816);message+="   ";message+=loc(why);
	message+="\n";message+=loc(91817);message+="   ";message+=place;
	message+="\n"; message+=loc(94104); message+="   ";
	for(int i=2;i>=0;--i) {
		const int time=p.spawnArgs.GetInt(va("rp_hitwhen%d",i),"-9999");
		if (time<0 || time>gameLocal.time || time+5000<gameLocal.time) continue;
		message+=p.spawnArgs.GetString(va("rp_hitlog%d",i)); if(i) message+="   /   ";
	}
	cvarSystem->SetCVarString("g_runLoss",message);
	if(g_debugDamage.GetBool()) gameLocal.Printf("Run report %s\n",message.c_str());
}
void idPlayer::Killed( idEntity *inflictor, idEntity *attacker, int damage, const idVec3 &dir, int location ) {
	float delay;

	assert( !gameLocal.isClient );

	// stop taking knockback once dead
	fl.noknockback = true;
	if ( health < -999 ) {
		health = -999;
	}

	if ( AI_DEAD ) {
		AI_PAIN = true;
		return;
	}

	if ( gameLocal.isServer && gameLocal.gameType == GAME_COOP && !spectating ) {
		coopDeathOrigin = GetPhysics()->GetOrigin();
		coopDeathYaw = viewAngles.yaw;
		coopDeathSpawnPending = true;
	}
	heartInfo.Init( 0, 0, 0, BASE_HEARTRATE );
	AdjustHeartRate( DEAD_HEARTRATE, 10.0f, 0.0f, true );

	if ( !g_testDeath.GetBool() ) {
		playerView.Fade( colorBlack, 12000 );
	}

	AI_DEAD = true;
	SetAnimState( ANIMCHANNEL_LEGS, "Legs_Death", 4 );
	SetAnimState( ANIMCHANNEL_TORSO, "Torso_Death", 4 );
	SetWaitState( "" );

	animator.ClearAllJoints();

	if ( StartRagdoll() ) {
		pm_modelView.SetInteger( 0 );
		minRespawnTime = gameLocal.time + RAGDOLL_DEATH_TIME;
		maxRespawnTime = minRespawnTime + MAX_RESPAWN_TIME;
	} else {
		// don't allow respawn until the death anim is done
		// g_forcerespawn may force spawning at some later time
		delay = spawnArgs.GetFloat( "respawn_delay" );
		minRespawnTime = gameLocal.time + SEC2MS( delay );
		maxRespawnTime = minRespawnTime + MAX_RESPAWN_TIME;
	}

	if (gameLocal.isServer && gameLocal.gameType == GAME_COOP) {
		maxRespawnTime = minRespawnTime + 1500;
	}
	physicsObj.SetMovementType( PM_DEAD );
	StartSound( "snd_death", SND_CHANNEL_VOICE, 0, false, NULL );
	StopSound( SND_CHANNEL_BODY2, false );

	fl.takedamage = true;		// can still be gibbed

	// get rid of weapon
	weapon.GetEntity()->OwnerDied();

	// drop the weapon as an item
	DropWeapon( true );

	if ( !g_testDeath.GetBool() ) {
		LookAtKiller( inflictor, attacker );
	}

	if ( gameLocal.isMultiplayer || g_testDeath.GetBool() ) {
		idPlayer *killer = NULL;
		// no gibbing in MP. Event_Gib will early out in MP
		if ( attacker->IsType( idPlayer::Type ) ) {
			killer = static_cast<idPlayer*>(attacker);
			if ( health < -20 || killer->PowerUpActive( BERSERK ) ) {
				gibDeath = true;
				gibsDir = dir;
				gibsLaunched = false;
			}
		}
		gameLocal.mpGame.PlayerDeath( this, killer, isTelefragged );
	} else {
		physicsObj.SetContents( CONTENTS_CORPSE | CONTENTS_MONSTERCLIP );
	}

	ClearPowerUps();

	UpdateVisuals();

	isChatting = false;
}

/*
=====================
idPlayer::GetAIAimTargets

Returns positions for the AI to aim at.
=====================
*/
void idPlayer::GetAIAimTargets( const idVec3 &lastSightPos, idVec3 &headPos, idVec3 &chestPos ) {
	idVec3 offset;
	idMat3 axis;
	idVec3 origin;

	origin = lastSightPos - physicsObj.GetOrigin();

	GetJointWorldTransform( chestJoint, gameLocal.time, offset, axis );
	headPos = offset + origin;

	GetJointWorldTransform( headJoint, gameLocal.time, offset, axis );
	chestPos = offset + origin;
}

/*
================
idPlayer::DamageFeedback

callback function for when another entity received damage from this entity.  damage can be adjusted and returned to the caller.
================
*/
void idPlayer::DamageFeedback( idEntity *victim, idEntity *inflictor, int &damage ) {
	assert( !gameLocal.isClient );
	damage *= PowerUpModifier( BERSERK );
	if ( damage && ( victim != this ) && victim->IsType( idActor::Type ) ) {
		SetLastHitTime( gameLocal.time );
	}
}

/*
=================
idPlayer::CalcDamagePoints

Calculates how many health and armor points will be inflicted, but
doesn't debit either.
Melee AI also calls this to predict whether an attack would kill the player.
=================
*/
void idPlayer::CalcDamagePoints( idEntity *inflictor, idEntity *attacker, const idDict *damageDef,
							   const float damageScale, const int location, int *health, int *armor ) {
	*health = IncomingDamagePoints( inflictor, attacker, damageDef, damageScale, location, false );
	SplitArmorDamage( attacker, damageDef, *health, *armor );
}

int idPlayer::IncomingDamagePoints( idEntity *inflictor, idEntity *attacker, const idDict *damageDef,
                                    float damageScale, int location, bool applyHit, int *guardPoints ) {
	int damage;
	damageDef->GetInt( "damage", "20", damage );
	damage = GetDamageForLocation( damage, location );

	const bool positiveHit = damage > 0 && damageScale > 0.0f;
	damage = ScaleCampaignHit( damage, damageScale, *damageDef );

	// always give half damage if hurting self
	if ( attacker == this ) {
		if ( gameLocal.isMultiplayer ) {
			// only do this in mp so single player plasma and rocket splash is very dangerous in close quarters
			damage *= damageDef->GetFloat( "selfDamageScale", "0.5" );
		} else {
			damage *= damageDef->GetFloat( "selfDamageScale", "1" );
		}
	}

	// Only health has a one-point minimum on The Reaper. Sub-point splash
	// must not spend stamina or advance the next AI damage rounding bonus.
	const bool immune = godmode && !damageDef->GetBool( "noGod" );
	if ( immune ) damage = 0;
	const bool lethalFraction = !immune && !damage && positiveHit && gameLocal.IsReaper() &&
		( attacker != this || damageDef->GetFloat( "selfDamageScale", "1" ) > 0.f );
	attacker->DamageFeedback( this, inflictor, damage );
	damage = CampaignAttackDamage( attacker, damage, applyHit );
	if ( guardPoints ) *guardPoints = damage;
	return lethalFraction ? 1 : damage;
}

void idPlayer::SplitArmorDamage( idEntity *attacker, const idDict *damageDef, int &damage, int &armorSave ) {
	idPlayer *player = attacker->IsType( idPlayer::Type ) ? static_cast<idPlayer *>( attacker ) : NULL;
	armorSave = ApplyBodyArmor( damage, inventory.armor, *damageDef );

	// check for team damage
	if ( gameLocal.gameType == GAME_TDM
		&& !gameLocal.serverInfo.GetBool( "si_teamDamage" )
		&& !damageDef->GetBool( "noTeam" )
		&& player
		&& player != this		// you get self damage no matter what
		&& player->team == team ) {
			damage = 0;
	}

}

/*
============
Damage

this		entity that is being damaged
inflictor	entity that is causing the damage
attacker	entity that caused the inflictor to damage targ
	example: this=monster, inflictor=rocket, attacker=player

dir			direction of the attack for knockback in global space

damageDef	an idDict with all the options for damage effects

inflictor, attacker, dir, and point can be NULL for environmental effects
============
*/
void idPlayer::Damage( idEntity *inflictor, idEntity *attacker, const idVec3 &dir,
					   const char *damageDefName, const float damageScale, const int location, const bool canBeClientDamage ) {
	if ( gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased() ) return;
	if ( gameLocal.time < coopFinisherUntil ) return;
	DamageWithOrigin( inflictor, attacker, dir, damageDefName, damageScale, location, NULL );
}

// Enemy scripts can deliver the same round damage directly, without a projectile entity.
static bool IsFirearmDamage( const char *damageName ) {
	return !idStr::Icmpn( damageName, "damage_bullet_", sizeof( "damage_bullet_" ) - 1 ) ||
	       !idStr::Icmp( damageName, "damage_zombie_commando_cgun" ) ||
	       !idStr::Icmp( damageName, "damage_sentry_bullet" ) ||
	       !idStr::Icmp( damageName, "damage_shotgun" ) || !idStr::Icmp( damageName, "damage_shotgun_double" ) ||
	       !idStr::Icmp( damageName, "damage_reprisal_slug" );
}

// A plate often hits the feet with a corner while its center has rotated
// past the marine. Project its footprint into the current view, then the
// incoming path. Avoid using the boss's location as a proxy for the throw.
static idVec3 DebrisGuardRay( const idEntity &prop, const idVec3 &contact, const idVec3 &travel,
                              const idVec3 &center, const idVec3 &eye, const idMat3 &view,
                              float fovX, float fovY ) {
	const idBounds &box=prop.GetPhysics()->GetAbsBounds();
	const idVec3 hub=box.GetCenter(), radius=box[1]-hub;
	const idMat3 inverse=view.Transpose();
	const float x=idMath::Tan(DEG2RAD(.5f*fovX)), y=idMath::Tan(DEG2RAD(.5f*fovY));
	auto halfWidth=[&](const idVec3 &axis) {
		return idMath::Fabs(axis.x)*radius.x+idMath::Fabs(axis.y)*radius.y+idMath::Fabs(axis.z)*radius.z;
	};
	const float wide=halfWidth(view[1]), tall=halfWidth(view[2]);
	idVec3 ray=vec3_origin;
	auto visible=[&](const idVec3 &p,float padX,float padY) {
		const idVec3 v=p*inverse;
		if ( v.x<=.05f || idMath::Fabs(v.y)>v.x*x+padX || idMath::Fabs(v.z)>v.x*y+padY ) return false;
		ray=idVec3(1,idMath::ClampFloat(-x,x,v.y/v.x),idMath::ClampFloat(-y,y,v.z/v.x))*view;
		return true;
	};
	const float face=(contact-center)*view[0], origin=(hub-center)*view[0];
	if ( origin<0 && face<0 ) return vec3_origin;
	if ( visible(hub-eye,wide,tall) || visible(contact-eye,0,0) ) return ray;
	// Just before contact the whole fragment can be below the near plane.
	// Use a short look-back and the visible launch point for descending arcs.
	if ( visible(hub-eye-travel*64.f,wide,tall) ) return ray;
	idVec3 from;
	if ( prop.spawnArgs.GetVector("rp_vagary_from","0 0 0",from) && visible(from-eye,wide,tall) ) return ray;
	return vec3_origin;
}

idPlayer::shieldHit_t idPlayer::DamageWithOrigin( idEntity *inflictor, idEntity *attacker, const idVec3 &dir,
								 const char *damageDefName, float damageScale, int location, const idVec3 *blastOrigin, const idVec3 *contact, bool reflectableProjectile ) {
	idVec3		kick;
	int			damage;
	int			armorSave;
	int			knockback;
	idVec3		damage_from;
	idVec3		localDamageVector;
	float		attackerPushScale;

	// damage is only processed on server
	if ( gameLocal.isClient ) {
		return SHIELD_MISS;
	}

	if (gameLocal.gameType == GAME_COOP && !coopFriendlyFire.GetBool() &&
		attacker && attacker != this && attacker->IsType(idPlayer::Type)) return SHIELD_MISS;

	if ( !fl.takedamage || noclip || spectating || gameLocal.inCinematic ) {
		return SHIELD_MISS;
	}

	if ( !inflictor ) {
		inflictor = gameLocal.world;
	}
	if ( !attacker ) {
		attacker = gameLocal.world;
	}

	if ( attacker->IsType( idAI::Type ) ) {
		if ( PowerUpActive( BERSERK ) ) {
			return SHIELD_MISS;
		}
		// don't take damage from monsters during influences
		if ( influenceActive != 0 ) {
			return SHIELD_MISS;
		}
	}

	const idDeclEntityDef *damageDef = gameLocal.FindEntityDef( damageDefName, false );
	if ( !damageDef ) {
		gameLocal.Warning( "Unknown damageDef '%s'", damageDefName );
		return SHIELD_MISS;
	}

	if ( damageDef->dict.GetBool( "ignore_player" ) ) {
		return SHIELD_MISS;
	}

	int guardPoints;
	damage = IncomingDamagePoints( inflictor, attacker, &damageDef->dict, damageScale, location, true, &guardPoints );
	const bool debris=contact && !blastOrigin && inflictor->IsType(idMoveable::Type) &&
	                  damageDef->dict.GetBool("reprisal_debris") && !gameLocal.isMultiplayer;
	if ( debris ) damage=Min(damage,24);
	const bool cyber = attacker->IsType( idAI::Type ) && CampaignBosses::IsFinalCyberdemon( *static_cast<idAI *>( attacker ) );
	shieldHit_t block = SHIELD_MISS;
	if ( damage > 0 && GuardingWithShield() && damageScale > 0.0f && damageDef->dict.GetInt( "damage", "20" ) > 0 &&
		 !damageDef->dict.GetBool( "telefrag" ) && ( cyber || !damageDef->dict.GetBool( "bypassShield" ) ) ) {
		const bool ballistic = !blastOrigin && IsFirearmDamage( damageDefName );
		const bool melee = !ballistic && !blastOrigin && inflictor == attacker && attacker->IsType( idActor::Type );
		idVec3 towardSource = vec3_origin;
		if ( blastOrigin ) {
			// RadiusDamage's knockback direction includes an artificial upward push.
			towardSource = *blastOrigin - firstPersonViewOrigin;
		} else if ( debris ) {
			float fx,fy;
			if ( renderView && renderView->fov_x>0 && renderView->fov_y>0 ) {
				fx=renderView->fov_x; fy=renderView->fov_y;
			} else gameLocal.CalcFov(CalcFov(true),fx,fy);
			towardSource=DebrisGuardRay(*inflictor,*contact,dir,physicsObj.GetAbsBounds().GetCenter(),
			                             firstPersonViewOrigin,firstPersonViewAxis,fx,fy);
		} else if ( melee && !cyber && attacker != this ) {
			// A claw can reach the plate while the attacker's head is above or below the camera.
			// Use the collision bodies; the authored kick direction can point sideways even on a frontal hit.
			towardSource = attacker->GetPhysics()->GetAbsBounds().GetCenter() - physicsObj.GetAbsBounds().GetCenter();
			const idVec3 down = physicsObj.GetGravityNormal();
			if ( (towardSource - down * (towardSource * down)).LengthSqr() < 1.0f ) {
				// Bodies can overlap horizontally at the top of a leap. Use the side it arrived from.
				const idVec3 approach = physicsObj.GetLinearVelocity() - attacker->GetPhysics()->GetLinearVelocity();
				towardSource = approach - down * (approach * down);
			}
		} else if ( inflictor == attacker && attacker != this && attacker->IsType( idActor::Type ) ) {
			towardSource = static_cast<idActor *>( attacker )->GetEyePosition() - firstPersonViewOrigin;
		} else if ( inflictor != gameLocal.world && inflictor != this ) {
			towardSource = -dir;
		}
		if ( cyber ) {
			const idVec3 down = physicsObj.GetGravityNormal();
			const idVec3 level = towardSource - down * (towardSource * down);
			// A blast directly underfoot or an almost vertical missile has no reliable
			// horizontal arrival direction. Use the shooter's side in that case.
			if ( (!blastOrigin && inflictor == attacker) || level.LengthSqr() < (blastOrigin ? Square(12.0f) : 0.0025f) ) {
				towardSource = attacker->GetPhysics()->GetOrigin() - physicsObj.GetOrigin();
			}
		}
		const float force = blastOrigin ? 1.50f : ( melee ? 1.35f : 1.0f );
		const idDict *missile = inflictor->IsType( idProjectile::Type ) ? &inflictor->spawnArgs : NULL;
		idAI *striker = melee && attacker->IsType( idAI::Type ) ? static_cast<idAI *>( attacker ) : NULL;
		const bool perfect = gameLocal.time < parryUntil && ( reflectableProjectile || ( striker && striker->health > 0 && striker->team != team ) );
		const int beforeBlock = damage;
		guardPoints = Min( guardPoints, damage ); // Include the cap for Vagary's props.
		block = AbsorbShieldHit( towardSource, guardPoints, debris?1.5f:force, missile, contact, perfect, ballistic, melee, cyber, debris );
		if ( block != SHIELD_MISS ) damage = guardPoints;
		if ( striker && !perfect && (block==SHIELD_ABSORB || block==SHIELD_PARTIAL) &&
		     !idStr::Icmp(striker->GetEntityDefName(),"monster_demon_hellknight") &&
		     gameLocal.time>=spawnArgs.GetInt("reprisal_guard_break_after") ) {
			// A properly timed parry remains the counter. Only an absorbed
			// melee blow taxes the guard, never a projectile or a rear hit.
			stamina=Max(0.f,stamina-StaminaCapacity()*.32f);
			spawnArgs.SetInt("reprisal_guard_break_after",gameLocal.time+820);
			spawnArgs.SetInt("reprisal_guard_brace",gameLocal.time);
			// A partial block already receives the regular impact below. On a
			// full block yield one short step without launching the player.
			if ( block==SHIELD_ABSORB && !fl.noknockback && physicsObj.HasGroundContacts() ) {
				const idVec3 down=physicsObj.GetGravityNormal();
				idVec3 back=down*(towardSource*down)-towardSource;
				if ( back.Normalize()>.01f ) {
					const idVec3 v=physicsObj.GetLinearVelocity();
					const float push=idMath::ClampFloat(0,86,96-v*back);
					physicsObj.SetLinearVelocity(v+back*push);
					physicsObj.SetKnockBack(90);
				}
			}
			if ( stamina<=.01f ) { shieldNeedsRelease=true; shieldGuard=false; }
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Knight guard shock %.1f\n",stamina);
		}
		if ( block == SHIELD_ABSORB && perfect ) {
			if ( reflectableProjectile ) {
				parryUntil = 0;
				return SHIELD_REFLECT;
			}
			if ( striker ) {
				const bool pounce = striker->CounterPounce( this );
				if ( pounce ) spawnArgs.SetInt("reprisal_pounce_at",gameLocal.time);
				const bool reacted = pounce || striker->ParryMelee( this );
				if ( reacted && !pounce ) {
					shieldCoilFlashUntil = HasWeaponModule(SHIELD_COIL_OWNER) ? gameLocal.time+SHIELD_COIL_FLASH_MS : shieldCoilFlashUntil;
					if ( !CombatSteroid(*this,MED_COUNTERSTRIKE) )
						StartSoundShader(declManager->FindSound("remake_shield_melee"),SND_CHANNEL_BODY3,0,CoopScenery::Host(),NULL);
				}
				const bool counter = CombatSteroid( *this, MED_COUNTERSTRIKE );
				if ( reacted || counter ) parryUntil = 0;
				if ( counter ) {
					spawnArgs.SetInt( COUNTER_UNTIL, gameLocal.time + COUNTER_WINDOW_MS );
					StartSoundShader( declManager->FindSound( "reprisal_counter_ready" ), SND_CHANNEL_ANY, 0, false, NULL );
				}
			}
		}
		if ( striker && striker->team != team && striker->health > 0 && striker->fl.takedamage &&
		     damage < beforeBlock && HasWeaponModule( SHIELD_COIL_OWNER ) ) {
			shieldCoilFlashUntil = gameLocal.time + SHIELD_COIL_FLASH_MS;
			shieldCoilNextLightUpdate = 0;
			SendCoopShield( NULL );
			towardSource.Normalize();
			striker->Damage( this, this, towardSource, "damage_reprisal_shield_coil", 1.0f, INVALID_JOINT );
		}
		if ( block == SHIELD_ABSORB ) return block;
	}
	if ( debris && damage>0 ) {
		// Cap only the unguarded physical pieces in one short salvo. A
		// blocked hit must not give immunity to an unrelated hit from behind.
		if ( gameLocal.time>=spawnArgs.GetInt("rp_vagary_batch_until") ) {
			spawnArgs.SetInt("rp_vagary_batch_until",gameLocal.time+350);
			spawnArgs.SetInt("rp_vagary_batch_left",36);
		}
		const int left=spawnArgs.GetInt("rp_vagary_batch_left");
		if ( left<=0 ) return block;
		damage=Min(left,damage);
		spawnArgs.SetInt("rp_vagary_batch_left",left-damage);
	}
	SplitArmorDamage( attacker, &damageDef->dict, damage, armorSave );
	if ( !gameLocal.isMultiplayer && health > 0 && !damageDef->dict.GetBool("no_air") &&
	     (attacker != gameLocal.world || damageDef->dict.GetBool("burn")) )
		MarineHelmet::BattleDamage(*this,damageDefName,damageDef->dict.GetBool("burn"),damage,armorSave);

	// determine knockback
	damageDef->dict.GetInt( "knockback", "20", knockback );

	if ( knockback != 0 && !fl.noknockback ) {
		if ( attacker == this ) {
			damageDef->dict.GetFloat( "attackerPushScale", "0", attackerPushScale );
		} else {
			attackerPushScale = 1.0f;
		}

		kick = dir;
		kick.Normalize();
		kick *= g_knockback.GetFloat() * knockback * attackerPushScale / 200.0f;
		physicsObj.SetLinearVelocity( physicsObj.GetLinearVelocity() + kick );

		// set the timer so that the player can't cancel out the movement immediately
		physicsObj.SetKnockBack( idMath::ClampInt( 50, 200, knockback * 2 ) );
	}

	// give feedback on the player view and audibly when armor is helping
	if ( armorSave ) {
		inventory.armor -= armorSave;

		if ( gameLocal.time > lastArmorPulse + 200 ) {
			StartSound( "snd_hitArmor", SND_CHANNEL_ITEM, 0, false, NULL );
		}
		lastArmorPulse = gameLocal.time;
	}

	if ( damageDef->dict.GetBool( "burn" ) ) {
		StartSound( "snd_burn", SND_CHANNEL_BODY3, 0, false, NULL );
	} else if ( damageDef->dict.GetBool( "no_air" ) ) {
		if ( !armorSave && health > 0 ) {
			StartSound( "snd_airGasp", SND_CHANNEL_ITEM, 0, false, NULL );
		}
	}

	if ( g_debugDamage.GetInteger() ) {
		gameLocal.Printf( "client:%i health:%i damage:%i armor:%i\n",
			entityNumber, health, damage, armorSave );
	}

	// move the world direction vector to local coordinates
	damage_from = dir;
	damage_from.Normalize();

	viewAxis.ProjectVector( damage_from, localDamageVector );

	// add to the damage inflicted on a player this frame
	// the total will be turned into screen blends and view angle kicks
	// at the end of the frame
	if ( health > 0 ) {
		playerView.DamageImpulse( localDamageVector, &damageDef->dict );
	}

	// do the damage
	if ( damage > 0 ) {

		if ( damage < 1 ) {
			damage = 1;
		}

		if ( gameLocal.IsReaper() ) health = Min( health, 1 );
		if(!gameLocal.isMultiplayer && health>0 && cvarSystem->GetCVarBool("g_deathRecap")) {
			for(int i=2;i>0;--i) {
				spawnArgs.SetInt(va("rp_hitwhen%d",i),spawnArgs.GetInt(va("rp_hitwhen%d",i-1),"-9999"));
				const idStr previous=spawnArgs.GetString(va("rp_hitlog%d",i-1));
				spawnArgs.Set(va("rp_hitlog%d",i),previous);
			}
			spawnArgs.SetInt("rp_hitwhen0",gameLocal.time);
			spawnArgs.Set("rp_hitlog0",va("%d + %d",damage,armorSave));
		}
		health -= damage;

		if ( health <= 0 ) {

			if ( health < -999 ) {
				health = -999;
			}

			isTelefragged = damageDef->dict.GetBool( "telefrag" );

			lastDmgTime = gameLocal.time;
			if(!AI_DEAD) DescribeLostRun(*this,attacker,damageDefName);
			Killed( inflictor, attacker, damage, dir, location );

		} else {
			// force a blink
			blink_time = 0;

			// let the anim script know we took damage
			AI_PAIN = Pain( inflictor, attacker, damage, dir, location );
			if ( !g_testDeath.GetBool() ) {
				lastDmgTime = gameLocal.time;
			}
		}
	} else {
		// don't accumulate impulses
		if ( af.IsLoaded() ) {
			// clear impacts
			af.Rest();

			// physics is turned off by calling af.Rest()
			BecomeActive( TH_PHYSICS );
		}
	}

	lastDamageDef = damageDef->Index();
	lastDamageDir = damage_from;
	lastDamageLocation = location;
	return block;
}

/*
===========
idPlayer::Teleport
============
*/
void idPlayer::Teleport( const idVec3 &origin, const idAngles &angles, idEntity *destination ) {
	lastViewTick = -1;
	previousViewID = 0;
	idVec3 org;

	if ( weapon.GetEntity() ) {
		weapon.GetEntity()->LowerWeapon();
	}

	SetOrigin( origin + idVec3( 0, 0, CM_CLIP_EPSILON ) );
	if ( !gameLocal.isMultiplayer && GetFloorPos( 16.0f, org ) ) {
		SetOrigin( org );
	}

	// clear the ik heights so model doesn't appear in the wrong place
	walkIK.EnableAll();

	GetPhysics()->SetLinearVelocity( vec3_origin );

	SetViewAngles( angles );

	legsYaw = 0.0f;
	idealLegsYaw = 0.0f;
	oldViewYaw = viewAngles.yaw;

	if ( gameLocal.isMultiplayer ) {
		playerView.Flash( colorWhite, 140 );
	}

	UpdateVisuals();

	teleportEntity = destination;

	if ( !gameLocal.isClient && !noclip ) {
		if ( gameLocal.isMultiplayer ) {
			// kill anything at the new position or mark for kill depending on immediate or delayed teleport
			gameLocal.KillBox( this, destination != NULL );
		} else {
			// kill anything at the new position
			gameLocal.KillBox( this, true );
		}
	}
}

/*
====================
idPlayer::SetPrivateCameraView
====================
*/
void idPlayer::SetPrivateCameraView( idCamera *camView ) {
	privateCameraView = camView;
	if ( camView ) {
		StopFiring();
		Hide();
	} else {
		if ( !spectating ) {
			Show();
		}
	}
}

/*
====================
idPlayer::DefaultFov

Returns the base FOV
====================
*/
float idPlayer::DefaultFov( void ) const {
	float fov;

	fov = g_fov.GetFloat();
	if ( gameLocal.isMultiplayer ) {
		if ( fov < 90.0f ) {
			return 90.0f;
		} else if ( fov > 110.0f ) {
			return 110.0f;
		}
	}

	return fov;
}

/*
====================
idPlayer::CalcFov

Fixed fov at intermissions, otherwise account for fov variable and zooms.
====================
*/
float idPlayer::CalcFov( bool honorZoom ) {
	float fov;

	if ( fxFov ) {
		return DefaultFov() + 10.0f + cos( ( gameLocal.time + 2000 ) * 0.01 ) * 10.0f;
	}

	if ( influenceFov ) {
		return influenceFov;
	}

	if ( zoomFov.IsDone( gameLocal.time ) ) {
		fov = ( honorZoom && usercmd.buttons & BUTTON_ZOOM ) && weapon.GetEntity() ? weapon.GetEntity()->GetZoomFov() : DefaultFov();
	} else {
		fov = zoomFov.GetCurrentValue( gameLocal.time );
	}

	// bound normal viewsize
	if ( fov < 1 ) {
		fov = 1;
	} else if ( fov > 179 ) {
		fov = 179;
	}

	return fov;
}

/*
==============
idPlayer::GunTurningOffset

generate a rotational offset for the gun based on the view angle
history in loggedViewAngles
==============
*/
idAngles idPlayer::GunTurningOffset( void ) {
	idAngles	a;

	a.Zero();

	if ( gameLocal.framenum < NUM_LOGGED_VIEW_ANGLES ) {
		return a;
	}

	idAngles current = loggedViewAngles[ gameLocal.framenum & (NUM_LOGGED_VIEW_ANGLES-1) ];

	idAngles	av, base;
	int weaponAngleOffsetAverages;
	float weaponAngleOffsetScale, weaponAngleOffsetMax;

	weapon.GetEntity()->GetWeaponAngleOffsets( &weaponAngleOffsetAverages, &weaponAngleOffsetScale, &weaponAngleOffsetMax );

	av = current;

	// calcualte this so the wrap arounds work properly
	for ( int j = 1 ; j < weaponAngleOffsetAverages ; j++ ) {
		idAngles a2 = loggedViewAngles[ ( gameLocal.framenum - j ) & (NUM_LOGGED_VIEW_ANGLES-1) ];

		idAngles delta = a2 - current;

		if ( delta[1] > 180 ) {
			delta[1] -= 360;
		} else if ( delta[1] < -180 ) {
			delta[1] += 360;
		}

		av += delta * ( 1.0f / weaponAngleOffsetAverages );
	}

	a = ( av - current ) * weaponAngleOffsetScale;

	for ( int i = 0 ; i < 3 ; i++ ) {
		if ( a[i] < -weaponAngleOffsetMax ) {
			a[i] = -weaponAngleOffsetMax;
		} else if ( a[i] > weaponAngleOffsetMax ) {
			a[i] = weaponAngleOffsetMax;
		}
	}

	return a;
}

/*
==============
idPlayer::GunAcceleratingOffset

generate a positional offset for the gun based on the movement
history in loggedAccelerations
==============
*/
idVec3	idPlayer::GunAcceleratingOffset( void ) {
	idVec3	ofs;

	float weaponOffsetTime, weaponOffsetScale;

	ofs.Zero();

	weapon.GetEntity()->GetWeaponTimeOffsets( &weaponOffsetTime, &weaponOffsetScale );

	int stop = currentLoggedAccel - NUM_LOGGED_ACCELS;
	if ( stop < 0 ) {
		stop = 0;
	}
	for ( int i = currentLoggedAccel-1 ; i > stop ; i-- ) {
		loggedAccel_t	*acc = &loggedAccel[i&(NUM_LOGGED_ACCELS-1)];

		float	f;
		float	t = gameLocal.time - acc->time;
		if ( t >= weaponOffsetTime ) {
			break;	// remainder are too old to care about
		}

		f = t / weaponOffsetTime;
		f = ( cos( f * 2.0f * idMath::PI ) - 1.0f ) * 0.5f;
		ofs += f * weaponOffsetScale * acc->dir;
	}

	return ofs;
}

// The low pose of the axe has the edge 50.5 degrees below the sight line.
// Let a slight downward aim reach the ground. When already looking down,
// roll the shoulders back to keep the blade in front of the player.
static float AxeDropTilt( const idVec3 &forward, const idVec3 &down ) {
	const float pitch=RAD2DEG(idMath::ASin(idMath::ClampFloat(-1.f,1.f,forward*down)));
	// At standing eye height the 76-unit melee arc needs at least 64
	// degrees to touch a level floor. Leave room for idle breathing.
	const float low=50.5f+pitch;
	return idMath::ClampFloat(-49.f,15.5f,idMath::ClampFloat(66.f,84.f,low)-low)*
		PoseEase((pitch+12.f)/12.f);
}

/*
==============
idPlayer::CalculateViewWeaponPos

Calculate the bobbing position of the view weapon
==============
*/
void idPlayer::CalculateViewWeaponPos( idVec3 &origin, idMat3 &axis, bool shieldReference ) {
	float		scale;
	float		fracsin;
	idAngles	angles;
	int			delta;

	// CalculateRenderView must have been called first
	const idVec3 &viewOrigin = firstPersonViewOrigin;
	const idMat3 &viewAxis = firstPersonViewAxis;

	// these cvars are just for hand tweaking before moving a value to the weapon def
	idVec3	gunpos( g_gun_x.GetFloat(), g_gun_y.GetFloat(), g_gun_z.GetFloat() );

	// as the player changes direction, the gun will take a small lag
	idVec3	gunOfs = GunAcceleratingOffset();
	origin = viewOrigin + ( gunpos + gunOfs ) * viewAxis;

	// on odd legs, invert some angles
	if ( bobCycle & 128 ) {
		scale = -xyspeed;
	} else {
		scale = xyspeed;
	}

	// gun angles from bobbing
	angles.roll		= scale * bobfracsin * 0.005f;
	angles.yaw		= scale * bobfracsin * 0.01f;
	angles.pitch	= xyspeed * bobfracsin * 0.005f;

	// gun angles from turning
	if ( gameLocal.isMultiplayer ) {
		idAngles offset = GunTurningOffset();
		offset *= g_mpWeaponAngleScale.GetFloat();
		angles += offset;
	} else {
		angles += GunTurningOffset();
	}

	idVec3 gravity = physicsObj.GetGravityNormal();

	// drop the weapon when landing after a jump / fall
	delta = gameLocal.time - landTime;
	if ( delta < LAND_DEFLECT_TIME ) {
		origin -= gravity * ( landChange*0.25f * delta / LAND_DEFLECT_TIME );
	} else if ( delta < LAND_DEFLECT_TIME + LAND_RETURN_TIME ) {
		origin -= gravity * ( landChange*0.25f * (LAND_DEFLECT_TIME + LAND_RETURN_TIME - delta) / LAND_RETURN_TIME );
	}

	// speed sensitive idle drift
	scale = xyspeed + 40.0f;
	fracsin = scale * sin( MS2SEC( gameLocal.time ) ) * 0.01f;
	angles.roll		+= fracsin;
	angles.yaw		+= fracsin;
	angles.pitch	+= fracsin;

	if ( shieldHolster > 0.0f && shieldHolster < 1.0f && SupportsShield( currentWeapon ) ) {
		const float settle = PoseEase( shieldHolster );
		const float transfer = 4.0f * settle * ( 1.0f - settle );
		origin += ( -0.42f * viewAxis[0] - 0.72f * viewAxis[1] - 0.56f * viewAxis[2] ) * transfer;
		angles.roll -= 3.2f * transfer;
		angles.pitch += 1.1f * transfer;
	}
	if ( !shieldReference && currentWeapon==FIRE_AXE_SLOT && SupportsShield(currentWeapon) ) {
		// Blend the upright, one-handed carry out before the first shoulder
		// key so the centre of the swing and its two extremes stay in sync.
		const float age=gameLocal.time-spawnArgs.GetInt("reprisal_axe_swing","-1000");
		const int drop=spawnArgs.GetInt("reprisal_axe_drop","-1");
		if ( drop>=spawnArgs.GetInt("reprisal_axe_swing","0") && gameLocal.time-drop<556 ) {
			const float t=gameLocal.time-drop;
			// Keep the same shoulder angle while the grip compresses.
			angles.pitch+=AxeDropTilt(viewAxis[0],physicsObj.GetGravityNormal())*
				PoseEase(t/117.f)*(1.f-PoseEase((t-246.f)/310.f));
		}
		const bool locked=spawnArgs.GetInt("reprisal_axe_lodge","-1")>=spawnArgs.GetInt("reprisal_axe_swing") && spawnArgs.FindKey("reprisal_axe_lodge");
		const float cut=PoseEase(age/146.f)*(1.f-PoseEase((age-(locked?940.f:603.f))/197.f));
		const float carry=WeaponHandWithdrawal()*(1.f-cut);
		angles.roll-=30.f*carry;
		origin+=(viewAxis[0]-.65f*viewAxis[1]-.7f*viewAxis[2])*carry;
		// With a wide lens keep the haft cropped at the bottom of the view.
		// The swing itself stays in camera space at its authored distances.
		const float wide=idMath::ClampFloat(0.f,1.f,(DefaultFov()-90.f)/30.f);
		origin-=(viewAxis[0]*3.65f+viewAxis[2]*1.45f)*(wide*(1.f-cut)*(1.f-shieldRaise));
	}
	if ( shieldRaise > 0.0f && SupportsShield( currentWeapon ) ) {
		const float brace = PoseEase( shieldRaise );
		const float clearing = 4.0f * brace * (1.0f - brace);
		const idWeapon *gun = weapon.GetEntity();
		const bool animatedView = gun && gun->spawnArgs.GetBool( "remakeAnimatedView" );
		// The long guns carry their magazine display on the model.
		const char *gunName = spawnArgs.GetString( va( "def_weapon%d", currentWeapon ) );
		float lateral = animatedView ? 2.35f : 0.75f;
		if ( !shieldReference && !idStr::Icmp(gunName,"weapon_fireaxe") ) {
			lateral=8.6f;
			angles.roll+=18.4f*brace;
			origin+=viewAxis[2]*(.7f*brace);
		}
		if ( shieldReference || currentWeapon == shieldPistolSlot ) {
			lateral = animatedView ? 9.2f : 2.45f;
		} else if ( !idStr::Icmp( gunName, "weapon_machinegun" ) ) {
			lateral = animatedView ? 3.85f : 4.6f;
		} else if ( ShieldShotgun(currentWeapon) ) {
			lateral = 3.4f;
		}
		origin += ( 0.50f * viewAxis[0] - lateral * viewAxis[1] + 0.35f * viewAxis[2] ) * brace;
		// Make room for the rim during the crossing, then settle back on the sights.
		origin -= (0.65f * viewAxis[1] + 0.45f * viewAxis[2]) * clearing;
		angles.roll -= 2.4f * brace + 1.3f * clearing;
	}
	axis = angles.ToMat3() * viewAxis;
}

/*
===============
idPlayer::OffsetThirdPersonView
===============
*/
void idPlayer::OffsetThirdPersonView( float angle, float range, float height, bool clip ) {
	idVec3			view;
	idVec3			focusAngles;
	trace_t			trace;
	idVec3			focusPoint;
	float			focusDist;
	float			forwardScale, sideScale;
	idVec3			origin;
	idAngles		angles;
	idMat3			axis;
	idBounds		bounds;

	angles = viewAngles;
	GetViewPos( origin, axis );

	if ( angle ) {
		angles.pitch = 0.0f;
	}

	if ( angles.pitch > 45.0f ) {
		angles.pitch = 45.0f;		// don't go too far overhead
	}

	focusPoint = origin + angles.ToForward() * THIRD_PERSON_FOCUS_DISTANCE;
	focusPoint.z += height;
	view = origin;
	view.z += 8 + height;

	angles.pitch *= 0.5f;
	renderView->viewaxis = angles.ToMat3() * physicsObj.GetGravityAxis();

	idMath::SinCos( DEG2RAD( angle ), sideScale, forwardScale );
	view -= range * forwardScale * renderView->viewaxis[ 0 ];
	view += range * sideScale * renderView->viewaxis[ 1 ];

	if ( clip ) {
		// trace a ray from the origin to the viewpoint to make sure the view isn't
		// in a solid block.  Use an 8 by 8 block to prevent the view from near clipping anything
		bounds = idBounds( idVec3( -4, -4, -4 ), idVec3( 4, 4, 4 ) );
		gameLocal.clip.TraceBounds( trace, origin, view, bounds, MASK_SOLID, this );
		if ( trace.fraction != 1.0f ) {
			view = trace.endpos;
			view.z += ( 1.0f - trace.fraction ) * 32.0f;

			// try another trace to this position, because a tunnel may have the ceiling
			// close enough that this is poking out
			gameLocal.clip.TraceBounds( trace, origin, view, bounds, MASK_SOLID, this );
			view = trace.endpos;
		}
	}

	// select pitch to look at focus point from vieword
	focusPoint -= view;
	focusDist = idMath::Sqrt( focusPoint[0] * focusPoint[0] + focusPoint[1] * focusPoint[1] );
	if ( focusDist < 1.0f ) {
		focusDist = 1.0f;	// should never happen
	}

	angles.pitch = - RAD2DEG( atan2( focusPoint.z, focusDist ) );
	angles.yaw -= angle;

	renderView->vieworg = view;
	renderView->viewaxis = angles.ToMat3() * physicsObj.GetGravityAxis();
	renderView->viewID = 0;
}

/*
===============
idPlayer::GetEyePosition
===============
*/
idVec3 idPlayer::GetEyePosition( void ) const {
	idVec3 org;

	// use the smoothed origin if spectating another player in multiplayer
	if ( gameLocal.isClient && entityNumber != gameLocal.localClientNum ) {
		org = smoothedOrigin;
	} else {
		org = GetPhysics()->GetOrigin();
	}
	return org + ( GetPhysics()->GetGravityNormal() * -eyeOffset.z );
}

/*
===============
idPlayer::GetViewPos
===============
*/
void idPlayer::GetViewPos( idVec3 &origin, idMat3 &axis ) const {
	idAngles angles;

	// if dead, fix the angle and don't add any kick
	if ( health <= 0 ) {
		angles.yaw = viewAngles.yaw;
		angles.roll = 40;
		angles.pitch = -15;
		axis = angles.ToMat3();
		origin = GetEyePosition();
	} else {
		origin = GetEyePosition() + viewBob;
		angles = viewAngles + viewBobAngles + playerView.AngleOffset();
        if(Sitting::Active(*this))Sitting::View(spawnArgs,origin,angles);
        if(fixtureKind==-Station::Lean)Washroom::LeanView(*this,gameLocal.time-fixtureStart,origin,angles,fixturePoint);

		axis = angles.ToMat3() * physicsObj.GetGravityAxis();

		// adjust the origin based on the camera nodal distance (eye distance from neck)
		origin += physicsObj.GetGravityNormal() * g_viewNodalZ.GetFloat();
		origin += axis[0] * g_viewNodalX.GetFloat() + axis[2] * g_viewNodalZ.GetFloat();
	}
}

/*
===============
idPlayer::CalculateFirstPersonView
===============
*/
void idPlayer::CalculateFirstPersonView( void ) {
	if ( ( pm_modelView.GetInteger() == 1 ) || ( ( pm_modelView.GetInteger() == 2 ) && ( health <= 0 ) ) ) {
		//	Displays the view from the point of view of the "camera" joint in the player model

		idMat3 axis;
		idVec3 origin;
		idAngles ang;

		ang = viewBobAngles + playerView.AngleOffset();
		ang.yaw += viewAxis[ 0 ].ToYaw();

		jointHandle_t joint = animator.GetJointHandle( "camera" );
		animator.GetJointTransform( joint, gameLocal.time, origin, axis );
		firstPersonViewOrigin = ( origin + modelOffset ) * ( viewAxis * physicsObj.GetGravityAxis() ) + physicsObj.GetOrigin() + viewBob;
		firstPersonViewAxis = axis * ang.ToMat3() * physicsObj.GetGravityAxis();
	} else {
		// offset for local bobbing and kicks
		GetViewPos( firstPersonViewOrigin, firstPersonViewAxis );
#if 0
		// shakefrom sound stuff only happens in first person
		firstPersonViewAxis = firstPersonViewAxis * playerView.ShakeAxis();
#endif
	}
}

/*
==================
idPlayer::GetRenderView

Returns the renderView that was calculated for this tic
==================
*/
renderView_t *idPlayer::GetRenderView( void ) {
	return renderView;
}

/*
==================
idPlayer::CalculateRenderView

create the renderView for the current tic
==================
*/
void idPlayer::CalculateRenderView( void ) {
	if( lastViewTick != gameLocal.framenum )
	{
		previousViewID = renderView && lastViewTick >= 0 && lastViewTick == gameLocal.framenum - 1 ? renderView->viewID : 0;
		if( previousViewID != 0 )
		{
			previousViewOrigin = renderView->vieworg;
			previousViewOrientation = renderView->viewaxis.ToQuat();
		}
		lastViewTick = gameLocal.framenum;
	}
	int i;
	float range;

	if ( !renderView ) {
		renderView = new renderView_t;
	}
	memset( renderView, 0, sizeof( *renderView ) );

	// copy global shader parms
	for( i = 0; i < MAX_GLOBAL_SHADER_PARMS; i++ ) {
		renderView->shaderParms[ i ] = gameLocal.globalShaderParms[ i ];
	}
	renderView->globalMaterial = gameLocal.GetGlobalMaterial();
	renderView->time = gameLocal.time;

	// calculate size of 3D view
	renderView->x = 0;
	renderView->y = 0;
	renderView->width = SCREEN_WIDTH;
	renderView->height = SCREEN_HEIGHT;
	renderView->viewID = 0;

	// check if we should be drawing from a camera's POV
	if ( !noclip && (gameLocal.GetCamera() || privateCameraView) ) {
		// get origin, axis, and fov
		if ( privateCameraView ) {
			privateCameraView->GetViewParms( renderView );
		} else {
			gameLocal.GetCamera()->GetViewParms( renderView );
		}
	} else {
		if ( g_stopTime.GetBool() ) {
			renderView->vieworg = firstPersonViewOrigin;
			renderView->viewaxis = firstPersonViewAxis;

			if ( !pm_thirdPerson.GetBool() ) {
				// set the viewID to the clientNum + 1, so we can suppress the right player bodies and
				// allow the right player view weapons
				renderView->viewID = entityNumber + 1;
			}
		} else if ( pm_thirdPerson.GetBool() ) {
			OffsetThirdPersonView( pm_thirdPersonAngle.GetFloat(), pm_thirdPersonRange.GetFloat(), pm_thirdPersonHeight.GetFloat(), pm_thirdPersonClip.GetBool() );
		} else if ( pm_thirdPersonDeath.GetBool() ) {
			range = gameLocal.time < minRespawnTime ? ( gameLocal.time + RAGDOLL_DEATH_TIME - minRespawnTime ) * ( 120.0f / RAGDOLL_DEATH_TIME ) : 120.0f;
			OffsetThirdPersonView( 0.0f, 20.0f + range, 0.0f, false );
		} else {
			renderView->vieworg = firstPersonViewOrigin;
			renderView->viewaxis = firstPersonViewAxis;

			// set the viewID to the clientNum + 1, so we can suppress the right player bodies and
			// allow the right player view weapons
			renderView->viewID = entityNumber + 1;
		}

		// field of view
		if(fixtureKind==-Station::Can && spawnArgs.GetInt("rp_refresh")!=Station::Giving && !pm_thirdPerson.GetBool() && HasFixtureControl()) {
            const float t=float(gameLocal.time-fixtureStart);
            const bool coffee=spawnArgs.GetInt("rp_refresh")==Station::Java;
            const float up=coffee ? Station::Ease((t-1030)/426)*(1-Station::Ease((t-1660)/548)) :
                Station::Ease((t-1108)/497)*(1-Station::Ease((t-1978)/483));
            const float nod=Station::Ease((t-Washroom::CanRest)/147)*(1-Station::Ease((t-965)/217));
            renderView->viewaxis=idAngles(nod-2.1f*up,0,-.55f*up).ToMat3()*renderView->viewaxis;
        }
        gameLocal.CalcFov( CalcFov( true ), renderView->fov_x, renderView->fov_y );
	}

	if ( renderView->fov_y == 0 ) {
		common->Error( "renderView->fov_y == 0" );
	}

	if ( g_showviewpos.GetBool() ) {
		gameLocal.Printf( "%s : %s\n", renderView->vieworg.ToString(), renderView->viewaxis.ToAngles().ToString() );
	}
}

// Both the last soul and an exposed Cyberdemon can ask for the same spoken cue.
void idPlayer::PlaySoulCubeReady( bool phaseHint ) {
	int left = 0;
	idSoundEmitter *speaker = GetSoundEmitter();
	const int played = speaker ? speaker->PlaybackMilliseconds( SND_CHANNEL_SOULCUBE_READY, NULL, &left ) : -1;
	if ( played >= 0 && left > 0 && ( !phaseHint || played < 180 ) ) return;
	StartSound( "snd_soulcube_ready", SND_CHANNEL_SOULCUBE_READY, 0, false, NULL );
}

/*
=============
idPlayer::AddAIKill
=============
*/
void idPlayer::AddAIKill( void ) {
	int max_souls;
	int ammo_souls;

	if ( ( weapon_soulcube < 0 ) || ( inventory.weapons & ( 1 << weapon_soulcube ) ) == 0 ) {
		return;
	}

	assert( hud );

	ammo_souls = idWeapon::GetAmmoNumForName( "ammo_souls" );
	max_souls = inventory.MaxAmmoForAmmoClass( this, "ammo_souls" );
	if ( inventory.ammo[ ammo_souls ] < max_souls ) {
		inventory.ammo[ ammo_souls ]++;
		if ( inventory.ammo[ ammo_souls ] >= max_souls ) {
			hud->HandleNamedEvent( "soulCubeReady" );
			PlaySoulCubeReady();
		}
	}
}

/*
=============
idPlayer::SetSoulCubeProjectile
=============
*/
void idPlayer::SetSoulCubeProjectile( idProjectile *projectile ) {
	if ( !projectile && soulCubeProjectile.GetEntity() && SoulCubeOffhandSelected() ) {
		spawnArgs.SetInt( "reprisal_soulcube_return", gameLocal.time );
	}
	soulCubeProjectile = projectile;
}

bool idPlayer::CanPairSoulCube() const {
	return SupportsOffhandItem( currentWeapon ) && SupportsOffhandItem( idealWeapon );
}

bool idPlayer::SoulCubeOffhandSelected() const {
	return !gameLocal.isMultiplayer && weapon_soulcube >= 0 && ( inventory.weapons & ( 1 << weapon_soulcube ) ) &&
	       spawnArgs.GetBool( "reprisal_soulcube_offhand" );
}

static const int SOULCUBE_DRAW_MS = 410;
static const int SOULCUBE_HOLSTER_MS = 120;
static const int SOULCUBE_STOW_MS = 320;
static const int OFFHAND_EXCHANGE_CUBE_MS = 560;
static const char *const OFFHAND_EXCHANGE = "reprisal_offhand_exchange";
static const char *const CUBE_WAIT_FOR_SHIELD = "reprisal_cube_wait_for_shield";

static int CubeTravelDuration( const idDict &args ) {
	return args.GetBool( OFFHAND_EXCHANGE ) ? OFFHAND_EXCHANGE_CUBE_MS : SOULCUBE_STOW_MS;
}

static const char *const SOULCUBE_STOW_END = "reprisal_soulcube_stow_end";
static const char *const SOULCUBE_STOW_START = "reprisal_soulcube_stow_start";

static int SoulCubeDrawTime( const idDict &args ) {
	const int draw = Max( args.GetInt( "reprisal_soulcube_draw", "-10000" ), args.GetInt( "reprisal_soulcube_return", "-10000" ) );
	const int reloadEnd = args.GetInt( "reprisal_soulcube_reload_end", "-10000" );
	const int reloadStart = args.GetInt( "reprisal_soulcube_reload_start", "-10000" );
	if ( reloadEnd <= draw || reloadStart > reloadEnd ) return draw;
	// If a reload was cancelled as the hand started ducking, resume partway up.
	const float hidden = PoseEase( ( reloadEnd - reloadStart ) / float( SOULCUBE_HOLSTER_MS ) );
	return reloadEnd - idMath::Ftoi( ( 1.0f - hidden ) * SOULCUBE_DRAW_MS );
}

static int SoulCubeDrawAge( const idDict &args, int now ) {
	const int draw = SoulCubeDrawTime( args );
	const int stopped = args.GetInt( SOULCUBE_STOW_START, "-1" );
	// Keep a partial draw in its current pose while lowering. Idle fingers and
	// charged blades continue to animate when the cube was already fully raised.
	const int poseTime = stopped >= 0 && stopped - draw < SOULCUBE_DRAW_MS ? Min( now, stopped ) : now;
	return Max( 0, poseTime - draw );
}

// A second press reverses the travel at its current position. The gameplay
// selection changes on the press; these timestamps only describe the left hand.
float idPlayer::SoulCubeStowFraction( int now ) const {
	if ( !SupportsOffhandItem( currentWeapon ) ) return 1.0f;
	const bool selected = SoulCubeOffhandSelected();
	if ( selected && spawnArgs.GetBool( CUBE_WAIT_FOR_SHIELD ) ) return 1.0f;
	const int end = spawnArgs.GetInt( SOULCUBE_STOW_END, "-1" );
	if ( !selected && ( end <= now || weapon_soulcube < 0 || !( inventory.weapons & ( 1 << weapon_soulcube ) ) ||
	     quickStart >= 0 || ( weapon.GetEntity() && weapon.GetEntity()->ReloadUsesOffhand() && !weapon.GetEntity()->ShotgunNeedsChamber() ) ||
	     ( HasSecurityShieldEquipped() && shieldHolster < SHIELD_HAND_CHANGE ) ) ) return 1.0f;
	const float remaining = idMath::ClampFloat( 0.0f, 1.0f, ( end - now ) / float( CubeTravelDuration( spawnArgs ) ) );
	return selected ? remaining : 1.0f - remaining;
}

void idPlayer::SetSoulCubeOffhand( bool selected ) {
	if ( selected && CanPairSoulCube() ) StopDualWield();
	if ( ( selected && !CanPairSoulCube() ) || selected == SoulCubeOffhandSelected() ) return;
	const int now = gameLocal.time;
	const float stow = SoulCubeStowFraction( now );
	const bool lowering = !selected && SoulCubeOffhandPresented() && !soulCubeProjectile.GetEntity() && CanMelee();
	const bool visibleShield = selected && CanPoseShield() && shieldHolster < SHIELD_HAND_CHANGE;
	if ( visibleShield || ( ownsSecurityShield && !shieldStowed && SupportsShield( idealWeapon ) ) ) {
		spawnArgs.SetBool( OFFHAND_EXCHANGE, true );
	}
	if ( visibleShield ) spawnArgs.SetBool( CUBE_WAIT_FOR_SHIELD, true );
	else spawnArgs.Delete( CUBE_WAIT_FOR_SHIELD );
	const int duration = CubeTravelDuration( spawnArgs );
	spawnArgs.SetBool( "reprisal_soulcube_offhand", selected );
	if ( lowering ) {
		spawnArgs.SetInt( SOULCUBE_STOW_START, now );
		spawnArgs.SetInt( SOULCUBE_STOW_END, now + idMath::Ftoi( ( 1.0f - stow ) * duration + 0.5f ) );
	} else if ( selected && stow < 1.0f ) {
		// If we put it away during the draw, resume the same pose on the way back.
		const int stopped = spawnArgs.GetInt( SOULCUBE_STOW_START );
		const int draw = SoulCubeDrawTime( spawnArgs );
		if ( stopped - draw < SOULCUBE_DRAW_MS ) spawnArgs.SetInt( "reprisal_soulcube_draw", draw + Max( 0, now - stopped ) );
		spawnArgs.SetInt( SOULCUBE_STOW_END, now + idMath::Ftoi( stow * duration + 0.5f ) );
	} else {
		spawnArgs.Delete( SOULCUBE_STOW_END );
		if ( selected ) {
			spawnArgs.SetInt( "reprisal_soulcube_draw", now );
			if ( spawnArgs.GetBool( OFFHAND_EXCHANGE ) && !visibleShield ) spawnArgs.SetInt( SOULCUBE_STOW_END, now + duration );
		}
	}
	if ( !lowering ) spawnArgs.Delete( SOULCUBE_STOW_START );
	const idDict *cube = gameLocal.FindEntityDefDict( "weapon_soulcube", false );
	if ( cube && !visibleShield ) {
		const char *sound = cube->GetString( selected ? "snd_raise" : "snd_lower" );
		if ( sound[0] ) StartSoundShader( declManager->FindSound( sound ), SND_CHANNEL_ANY, 0, false, NULL );
	}
	if ( selected ) {
		shieldStowed = true;
		spawnArgs.SetBool( "shield_stowed", true );
		shieldGuard = false;
		parryUntil = 0;
	}
	// A held secondary trigger must be released before its new action can begin.
	if ( usercmd.buttons & BUTTON_6 ) shieldNeedsRelease = true;
	UpdateHudWeapon();
}

bool idPlayer::SoulCubeOffhandPresented() const {
	return SupportsOffhandItem( currentWeapon ) && SoulCubeOffhandSelected() && !spawnArgs.GetBool( CUBE_WAIT_FOR_SHIELD ) &&
	       !( weapon.GetEntity() && ( weapon.GetEntity()->ReloadUsesOffhand() || weapon.GetEntity()->IsInspecting() ) );
}

void idPlayer::UpdateSoulCubeReloadState() {
	if ( gameLocal.isMultiplayer ) return;
	const bool selected = SoulCubeOffhandSelected();
	const bool reloading = weapon.GetEntity() && weapon.GetEntity()->ReloadUsesOffhand();
	// Once another action takes over a withdrawing hand, a cancelled reload
	// or a fast second shield toggle must not briefly bring the cube back.
	if ( !selected && spawnArgs.FindKey( SOULCUBE_STOW_END ) &&
	     ( gameLocal.previousTime >= spawnArgs.GetInt( SOULCUBE_STOW_END ) || ( reloading && !weapon.GetEntity()->ShotgunNeedsChamber() ) || quickStart >= 0 ||
	       ( HasSecurityShieldEquipped() && shieldHolster < SHIELD_HAND_CHANGE ) ) ) {
		spawnArgs.Delete( SOULCUBE_STOW_END );
		spawnArgs.Delete( SOULCUBE_STOW_START );
	}
	// An inspection animates the same support hand as a reload.
	const bool busy = selected && ( reloading || ( weapon.GetEntity() && weapon.GetEntity()->IsInspecting() ) );
	const bool wasBusy = spawnArgs.FindKey( "reprisal_soulcube_reload_start" ) && !spawnArgs.FindKey( "reprisal_soulcube_reload_end" );
	if ( busy == wasBusy ) return;
	if ( busy ) {
		spawnArgs.SetInt( "reprisal_soulcube_reload_start", gameLocal.time );
		spawnArgs.Delete( "reprisal_soulcube_reload_end" );
	} else {
		spawnArgs.SetInt( "reprisal_soulcube_reload_end", gameLocal.time );
	}
}

void idPlayer::LaunchSoulCubeOffhand() {
	if ( !SupportsOffhandItem( idealWeapon ) || !SoulCubeOffhandPresented() || shieldNeedsRelease || soulCubeProjectile.GetEntity() || !CanMelee() ||
	     ( spawnArgs.GetBool( OFFHAND_EXCHANGE ) && SoulCubeStowFraction( gameLocal.time ) > 0.1f ) ||
	     focusGUIent || quickStart >= 0 || gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) return;

	const idDict *cube = gameLocal.FindEntityDefDict( "weapon_soulcube", false );
	if ( !cube ) return;
	const ammo_t ammo = idWeapon::GetAmmoNumForName( cube->GetString( "ammoType" ) );
	const int cost = cube->GetInt( "ammoRequired" );
	if ( !inventory.HasAmmo( ammo, cost ) ) return;

	idDict args;
	args.Set( "classname", cube->GetString( "def_projectile" ) );
	// The stock weapon offsets its muzzle forward. This origin is already at the left palm.
	args.SetFloat( "launchDist", 0.0f );
	args.SetVector( "launchOffset", vec3_origin );
	idEntity *entity = NULL;
	if ( !gameLocal.SpawnEntityDef( args, &entity ) || !entity ) return;
	const idVec3 launchOrigin = SoulCubeLaunchOrigin();
	if ( !entity->IsType( idSoulCubeMissile::Type ) || !inventory.UseAmmo( ammo, cost ) ) {
		entity->PostEventMS( &EV_Remove, 0 );
		return;
	}

	idVec3 eye;
	idMat3 axis;
	GetViewPos( eye, axis );
	idSoulCubeMissile *cubeMissile = static_cast<idSoulCubeMissile *>( entity );
	cubeMissile->Create( this, eye, axis[0] );
	trace_t trace;
	gameLocal.clip.Translation( trace, physicsObj.GetAbsBounds().GetCenter(), launchOrigin,
		cubeMissile->GetPhysics()->GetClipModel(), cubeMissile->GetPhysics()->GetAxis(), MASK_SHOT_RENDERMODEL, this );
	cubeMissile->Launch( trace.endpos, axis[0], physicsObj.GetPushedLinearVelocity() );
	spawnArgs.SetInt( "reprisal_soulcube_last_cast", gameLocal.time );
	AddProjectilesFired( 1 );
	gameLocal.AlertAI( this );
	const char *launchSound = cube->GetString( "snd_fire_start" );
	if ( launchSound[0] ) StartSoundShader( declManager->FindSound( launchSound ), SND_CHANNEL_BODY2, 0, false, NULL );
	if ( hud && !inventory.HasAmmo( ammo, cost ) ) hud->HandleNamedEvent( "soulCubeNotReady" );
}

/*
=============
idPlayer::AddProjectilesFired
=============
*/
void idPlayer::AddProjectilesFired( int count ) {
	numProjectilesFired += count;
}

/*
=============
idPlayer::AddProjectileHites
=============
*/
void idPlayer::AddProjectileHits( int count ) {
	numProjectileHits += count;
}

/*
=============
idPlayer::SetLastHitTime
=============
*/
void idPlayer::SetLastHitTime( int time ) {
	idPlayer *aimed = NULL;

	if ( time && lastHitTime != time ) {
		lastHitToggle ^= 1;
	}
	lastHitTime = time;
	if ( !time ) {
		// level start and inits
		return;
	}
	if ( gameLocal.isMultiplayer && gameLocal.gameType != GAME_COOP && ( time - lastSndHitTime ) > 10 ) {
		lastSndHitTime = time;
		StartSound( "snd_hit_feedback", SND_CHANNEL_ANY, SSF_PRIVATE_SOUND, false, NULL );
	}
	if ( cursor ) {
		cursor->HandleNamedEvent( "hitTime" );
	}
	if ( hud ) {
		if ( MPAim != -1 ) {
			if ( gameLocal.entities[ MPAim ] && gameLocal.entities[ MPAim ]->IsType( idPlayer::Type ) ) {
				aimed = static_cast< idPlayer * >( gameLocal.entities[ MPAim ] );
			}
			assert( aimed );
			// full highlight, no fade till loosing aim
			hud->SetStateString( "aim_text", gameLocal.userInfo[ MPAim ].GetString( "ui_name" ) );
			if ( aimed ) {
				hud->SetStateFloat( "aim_color", aimed->colorBarIndex );
			}
			hud->HandleNamedEvent( "aim_flash" );
			MPAimHighlight = true;
			MPAimFadeTime = 0;
		} else if ( lastMPAim != -1 ) {
			if ( gameLocal.entities[ lastMPAim ] && gameLocal.entities[ lastMPAim ]->IsType( idPlayer::Type ) ) {
				aimed = static_cast< idPlayer * >( gameLocal.entities[ lastMPAim ] );
			}
			assert( aimed );
			// start fading right away
			hud->SetStateString( "aim_text", gameLocal.userInfo[ lastMPAim ].GetString( "ui_name" ) );
			if ( aimed ) {
				hud->SetStateFloat( "aim_color", aimed->colorBarIndex );
			}
			hud->HandleNamedEvent( "aim_flash" );
			hud->HandleNamedEvent( "aim_fade" );
			MPAimHighlight = false;
			MPAimFadeTime = gameLocal.realClientTime;
		}
	}
}

/*
=============
idPlayer::SetInfluenceLevel
=============
*/
void idPlayer::SetInfluenceLevel( int level ) {
	if ( level != influenceActive ) {
		if ( level ) {
			for ( idEntity *ent = gameLocal.spawnedEntities.Next(); ent != NULL; ent = ent->spawnNode.Next() ) {
				if ( ent->IsType( idProjectile::Type ) ) {
					// remove all projectiles
					ent->PostEventMS( &EV_Remove, 0 );
				}
			}
			if ( weaponEnabled && weapon.GetEntity() ) {
				weapon.GetEntity()->EnterCinematic();
			}
		} else {
			physicsObj.SetLinearVelocity( vec3_origin );
			if ( weaponEnabled && weapon.GetEntity() ) {
				weapon.GetEntity()->ExitCinematic();
			}
		}
		influenceActive = level;
	}
}

/*
=============
idPlayer::SetInfluenceView
=============
*/
void idPlayer::SetInfluenceView( const char *mtr, const char *skinname, float radius, idEntity *ent ) {
	influenceMaterial = NULL;
	influenceEntity = NULL;
	influenceSkin = NULL;
	if ( mtr && *mtr ) {
		influenceMaterial = declManager->FindMaterial( mtr );
	}
	if ( skinname && *skinname ) {
		influenceSkin = declManager->FindSkin( skinname );
		if ( head.GetEntity() ) {
			head.GetEntity()->GetRenderEntity()->shaderParms[ SHADERPARM_TIMEOFFSET ] = -MS2SEC( gameLocal.time );
		}
		UpdateVisuals();
	}
	influenceRadius = radius;
	if ( radius > 0.0f ) {
		influenceEntity = ent;
	}
}

/*
=============
idPlayer::SetInfluenceFov
=============
*/
void idPlayer::SetInfluenceFov( float fov ) {
	influenceFov = fov;
}

/*
================
idPlayer::OnLadder
================
*/
bool idPlayer::OnLadder( void ) const {
	return physicsObj.OnLadder();
}

/*
==================
idPlayer::Event_GetButtons
==================
*/
void idPlayer::Event_GetButtons( void ) {
	idThread::ReturnInt( usercmd.buttons );
}

/*
==================
idPlayer::Event_GetMove
==================
*/
void idPlayer::Event_GetMove( void ) {
	idVec3 move( usercmd.forwardmove, usercmd.rightmove, usercmd.upmove );
	idThread::ReturnVector( move );
}

/*
================
idPlayer::Event_GetViewAngles
================
*/
void idPlayer::Event_GetViewAngles( void ) {
	idThread::ReturnVector( idVec3( viewAngles[0], viewAngles[1], viewAngles[2] ) );
}

/*
==================
idPlayer::Event_StopFxFov
==================
*/
void idPlayer::Event_StopFxFov( void ) {
	fxFov = false;
}

/*
==================
idPlayer::StartFxFov
==================
*/
void idPlayer::StartFxFov( float duration ) {
	fxFov = true;
	PostEventSec( &EV_Player_StopFxFov, duration );
}

/*
==================
idPlayer::Event_EnableWeapon
==================
*/
void idPlayer::Event_EnableWeapon( void ) {
	hiddenWeapon = gameLocal.world->spawnArgs.GetBool( "no_Weapons" );
	weaponEnabled = true;
	if ( weapon.GetEntity() ) {
		weapon.GetEntity()->ExitCinematic();
	}
}

/*
==================
idPlayer::Event_DisableWeapon
==================
*/
void idPlayer::Event_DisableWeapon( void ) {
	hiddenWeapon = gameLocal.world->spawnArgs.GetBool( "no_Weapons" );
	weaponEnabled = false;
	if ( weapon.GetEntity() ) {
		weapon.GetEntity()->EnterCinematic();
	}
}

/*
==================
idPlayer::Event_GetCurrentWeapon
==================
*/
void idPlayer::Event_GetCurrentWeapon( void ) {
	const char *weapon;

	if ( currentWeapon >= 0 ) {
		weapon = spawnArgs.GetString( va( "def_weapon%d", currentWeapon ) );
		idThread::ReturnString( weapon );
	} else {
		idThread::ReturnString( "" );
	}
}

/*
==================
idPlayer::Event_GetPreviousWeapon
==================
*/
void idPlayer::Event_GetPreviousWeapon( void ) {
	const char *weapon;

	if ( previousWeapon >= 0 ) {
		int pw = ( gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) ? 0 : previousWeapon;
		weapon = spawnArgs.GetString( va( "def_weapon%d", pw) );
		idThread::ReturnString( weapon );
	} else {
		idThread::ReturnString( spawnArgs.GetString( "def_weapon0" ) );
	}
}

/*
==================
idPlayer::Event_SelectWeapon
==================
*/
void idPlayer::Event_SelectWeapon( const char *weaponName ) {
	int i;
	int weaponNum;

	if ( gameLocal.isClient ) {
		gameLocal.Warning( "Cannot switch weapons from script in multiplayer" );
		return;
	}

	if ( !gameLocal.isMultiplayer && mountedFlashlight && !idStr::Icmp( weaponName, "weapon_flashlight" ) ) {
		SetArmorFlashlight( true );
		return;
	}
	if ( hiddenWeapon && gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) {
		idealWeapon = weapon_fists;
		weapon.GetEntity()->HideWeapon();
		return;
	}

	weaponNum = -1;
	for( i = 0; i < MAX_WEAPONS; i++ ) {
		if ( inventory.weapons & ( 1 << i ) ) {
			const char *weap = spawnArgs.GetString( va( "def_weapon%d", i ) );
			if ( !idStr::Cmp( weap, weaponName ) ) {
				weaponNum = i;
				break;
			}
		}
	}

	if ( weaponNum < 0 ) {
		gameLocal.Warning( "%s is not carrying weapon '%s'", name.c_str(), weaponName );
		return;
	}

	hiddenWeapon = false;
	if ( !gameLocal.isMultiplayer && weaponNum == weapon_soulcube ) {
		if ( CanPairSoulCube() ) {
			SetSoulCubeOffhand( true );
			return;
		}
		if ( soulCubeProjectile.GetEntity() ) return;
	}
	idealWeapon = weaponNum;

	UpdateHudWeapon();
}

/*
==================
idPlayer::Event_GetWeaponEntity
==================
*/
void idPlayer::Event_GetWeaponEntity( void ) {
	idThread::ReturnEntity( weapon.GetEntity() );
}

/*
==================
idPlayer::Event_OpenPDA
==================
*/
void idPlayer::Event_OpenPDA( void ) {
	if ( !gameLocal.isMultiplayer ) {
		TogglePDA();
	}
}

/*
==================
idPlayer::Event_InPDA
==================
*/
void idPlayer::Event_InPDA( void ) {
	idThread::ReturnInt( objectiveSystemOpen );
}

/*
==================
idPlayer::TeleportDeath
==================
*/
void idPlayer::TeleportDeath( int killer ) {
	teleportKiller = killer;
}

/*
==================
idPlayer::Event_ExitTeleporter
==================
*/
void idPlayer::Event_ExitTeleporter( void ) {
	idEntity	*exitEnt;
	float		pushVel;

	// verify and setup
	exitEnt = teleportEntity.GetEntity();
	if ( !exitEnt ) {
		common->DPrintf( "Event_ExitTeleporter player %d while not being teleported\n", entityNumber );
		return;
	}

	pushVel = exitEnt->spawnArgs.GetFloat( "push", "300" );

	if ( gameLocal.isServer ) {
		ServerSendEvent( EVENT_EXIT_TELEPORTER, NULL, false, -1 );
	}

	SetPrivateCameraView( NULL );
	// setup origin and push according to the exit target
	SetOrigin( exitEnt->GetPhysics()->GetOrigin() + idVec3( 0, 0, CM_CLIP_EPSILON ) );
	SetViewAngles( exitEnt->GetPhysics()->GetAxis().ToAngles() );
	physicsObj.SetLinearVelocity( exitEnt->GetPhysics()->GetAxis()[ 0 ] * pushVel );
	physicsObj.ClearPushedVelocity();
	// teleport fx
	playerView.Flash( colorWhite, 120 );

	// clear the ik heights so model doesn't appear in the wrong place
	walkIK.EnableAll();

	UpdateVisuals();

	StartSound( "snd_teleport_exit", SND_CHANNEL_ANY, 0, false, NULL );

	if ( teleportKiller != -1 ) {
		// we got killed while being teleported
		Damage( gameLocal.entities[ teleportKiller ], gameLocal.entities[ teleportKiller ], vec3_origin, "damage_telefrag", 1.0f, INVALID_JOINT );
		teleportKiller = -1;
	} else {
		// kill anything that would have waited at teleport exit
		gameLocal.KillBox( this );
	}
	teleportEntity = NULL;
}

/*
================
idPlayer::ClientPredictionThink
================
*/
void idPlayer::ClientPredictionThink( void ) {
	if ( gameLocal.isNewFrame && entityNumber == gameLocal.localClientNum && pendingCoopPickupSounds.Num() ) {
		for ( int i = 0; i < pendingCoopPickupSounds.Num(); ++i ) {
			StartSoundShader( declManager->SoundByIndex( pendingCoopPickupSounds[i], false ), SND_CHANNEL_ITEM, 0, false, NULL );
		}
		pendingCoopPickupSounds.Clear();
	}
	renderEntity_t *headRenderEnt;

	oldFlags = usercmd.flags;
	oldButtons = usercmd.buttons;

	usercmd = gameLocal.usercmds[ entityNumber ];

	if ( entityNumber != gameLocal.localClientNum ) {
		// ignore attack button of other clients. that's no good for predictions
		usercmd.buttons &= ~BUTTON_ATTACK;
	}

	const bool coopSeated = gameLocal.gameType == GAME_COOP && Sitting::Active( *this ) && HasFixtureControl();
	if ( gameLocal.gameType == GAME_COOP ) {
		FollowFixture();
		// These clicks belong to the held item, not to the shield or the weapon.
		if ( ( fixtureKind == -Station::Can || spawnArgs.FindKey( "rp_play" ) ) && HasFixtureControl() ) buttonMask |= usercmd.buttons & BUTTON_6;
	}
	buttonMask &= usercmd.buttons;
	usercmd.buttons &= ~buttonMask;
	if ( gameLocal.gameType == GAME_COOP ) Sitting::Follow( *this, coopSeated );

	// Being hurt closes the PDA, as in single player.
	// Snapshots report pain in predicted frames, which cannot send events. Wait for a new one.
	if ( gameLocal.gameType == GAME_COOP && entityNumber == gameLocal.localClientNum ) {
		coopHurtPda = objectiveSystemOpen && ( coopHurtPda || AI_PAIN || health <= 0 || spectating );
		if ( coopHurtPda && gameLocal.isNewFrame ) {
			coopHurtPda = false;
			TogglePDA();
		}
	}
	if ( objectiveSystemOpen ) {
		usercmd.forwardmove = 0;
		usercmd.rightmove = 0;
		usercmd.upmove = 0;
	}

	if (IsPhysicsFrameClientside()) {
		// clear the ik before we do anything else so the skeleton doesn't get updated twice
		walkIK.ClearJointMods();
	}

	if ( gameLocal.isNewFrame ) {
		if ( ( usercmd.flags & UCF_IMPULSE_SEQUENCE ) != ( oldFlags & UCF_IMPULSE_SEQUENCE ) ) {
			PerformImpulse( usercmd.impulse );
		}
	}

	scoreBoardOpen = gameLocal.gameType != GAME_COOP && ( ( usercmd.buttons & BUTTON_SCORES ) != 0 || forceScoreBoard );

	if (IsPhysicsFrameClientside()) {
		AdjustSpeed();
	}

	UpdateViewAngles();
	if ( coopSeated && entityNumber == gameLocal.localClientNum ) {
		Sitting::Aim( *this );
		SetAngles( idAngles( 0, viewAngles.yaw, 0 ) );
	}

	// update the smoothed view angles
	if ( gameLocal.framenum >= smoothedFrame && entityNumber != gameLocal.localClientNum ) {
		idAngles anglesDiff = viewAngles - smoothedAngles;
		anglesDiff.Normalize180();
		if ( idMath::Fabs( anglesDiff.yaw ) < 90.0f && idMath::Fabs( anglesDiff.pitch ) < 90.0f ) {
			// smoothen by pushing back to the previous angles
			viewAngles -= gameLocal.clientSmoothing * anglesDiff;
			viewAngles.Normalize180();
		}
		smoothedAngles = viewAngles;
	}
	if (IsPhysicsFrameClientside()) {
		smoothedOriginUpdated = false;
	}

	// if we have an active gui, we will unrotate the view angles as
	// we turn the mouse movements into gui events
	idUserInterface *gui = ActiveGui();
	if ( gui && gui != focusUI ) {
		RouteGuiMouse( gui );
	}

	if ( !af.IsActive() && IsPhysicsFrameClientside() ) {
		AdjustBodyAngles();
	}


	if ((!isLagged && !CanHaveClientsideMovement()) || (gameLocal.isNewFrame && CanHaveClientsideMovement())) {
		// don't allow client to move when lagged
		Move();

		if ( !noclip && !spectating && ( health > 0 ) && !IsHidden() && gameLocal.isNewFrame && gameLocal.mpGame.IsGametypeCoopBased() ) { //Touch triggers COOP
			ClientTouchTriggers(); //specific client-side triggers
		}
	}

	// update GUIs, Items, and character interactions
	UpdateFocus();
	CoopGuiInput();

	// service animations
	if ( !spectating && !af.IsActive() && IsPhysicsFrameClientside() ) {
		UpdateConditions();
		UpdateAnimState();
		CheckBlink();
	}

	// clear out our pain flag so we can tell if we recieve any damage between now and the next time we think
	AI_PAIN = false;

	if (IsPhysicsFrameClientside()) {
		// calculate the exact bobbed view position, which is used to
		// position the view weapon, among other things
		CalculateFirstPersonView();

		// this may use firstPersonView, or a thirdPerson / camera view
		CalculateRenderView();
		if ( gameLocal.gameType == GAME_COOP && gameLocal.isNewFrame && entityNumber == gameLocal.localClientNum && renderView &&
			coopViewCurrent.frame != gameLocal.framenum ) {
			coopViewPrevious = coopViewCurrent;
			coopViewCurrent = { gameLocal.framenum, renderView->viewID, renderView->vieworg, renderView->viewaxis.ToQuat() };
		}
	}

	if ( !gameLocal.inCinematic && weapon.GetEntity() && ( health > 0 ) && !( gameLocal.isMultiplayer && spectating ) ) {
		UpdateWeapon();
	}
	if ( CoopScenery::Coop() && weapon.GetEntity() ) weapon.GetEntity()->FinishPhaseFrame();

	if ( gameLocal.gameType == GAME_COOP && gameLocal.isNewFrame ) {
		// The server owns the guard and the holster. The pose of the plate is worked out here.
		UpdateShieldPose();
		UpdateArmorFlashlight();
	}
	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isNewFrame) {

		if (g_clientsideDamage.GetBool() && playerDamageReceived > 0 && gameLocal.localClientNum == this->entityNumber  ) {
			if (gameLocal.clientsideTime >= nextTimeSendDamage) {
				idBitMsg	msg;
				byte		msgBuf[MAX_EVENT_PARAM_SIZE];
				msg.Init(msgBuf, sizeof(msgBuf));
				msg.BeginWriting();
				msg.WriteShort(playerDamageReceived);
				msg.WriteShort(lastDamageLocation);
				msg.WriteFloat(lastDamageDir.x);
				msg.WriteFloat(lastDamageDir.y);
				msg.WriteFloat(lastDamageDir.z);
				ClientSendEvent(EVENT_SENDDAMAGE, &msg);
				nextTimeSendDamage = gameLocal.clientsideTime + SENDDAMAGE_DELAY_MS;
				playerDamageReceived = 0;
			}
			nextTimeReadHealth = gameLocal.clientsideTime + READHEALTH_DELAY_AFTERDAMAGE;
		}

		UpdateAir();
	}

	UpdateHud();

	if ( gameLocal.isNewFrame ) {
		UpdatePowerUps();
	}

	UpdateDeathSkin( false );

	if ( head.GetEntity() ) {
		headRenderEnt = head.GetEntity()->GetRenderEntity();
	} else {
		headRenderEnt = NULL;
	}

	if ( headRenderEnt ) {
		if ( influenceSkin ) {
			headRenderEnt->customSkin = influenceSkin;
		} else {
			headRenderEnt->customSkin = NULL;
		}
	}

	if ( ( gameLocal.isMultiplayer && !ShieldInView() ) || g_showPlayerShadow.GetBool() ) {
		renderEntity.suppressShadowInViewID	= 0;
		if ( headRenderEnt ) {
			headRenderEnt->suppressShadowInViewID = 0;
		}
	} else {
		renderEntity.suppressShadowInViewID	= entityNumber+1;
		if ( headRenderEnt ) {
			headRenderEnt->suppressShadowInViewID = entityNumber+1;
		}
	}
	// never cast shadows from our first-person muzzle flashes
	renderEntity.suppressShadowInLightID = LIGHTID_VIEW_MUZZLE_FLASH + entityNumber;
	if ( headRenderEnt ) {
		headRenderEnt->suppressShadowInLightID = LIGHTID_VIEW_MUZZLE_FLASH + entityNumber;
	}

	if ( !gameLocal.inCinematic && IsPhysicsFrameClientside() ) {
		UpdateAnimation();
	}

	if ( gameLocal.isMultiplayer ) {
		DrawPlayerIcons();
	}

	if (gameLocal.mpGame.IsGametypeCoopBased() && net_clientSideMovement.GetBool() && (gameLocal.localClientNum == entityNumber)) {
		ClientsideMovementThink();
	}

	// service animations
	if (IsPhysicsFrameClientside()) {
		Present();
	}

	UpdateDamageEffects();

	LinkCombat();

	if ( gameLocal.isNewFrame && entityNumber == gameLocal.localClientNum ) {
		playerView.CalculateShake();
	}
}

/*
================
idPlayer::GetPhysicsToVisualTransform
================
*/
bool idPlayer::GetPhysicsToVisualTransform( idVec3 &origin, idMat3 &axis ) {
	if ( af.IsActive() ) {
		af.GetPhysicsToVisualTransform( origin, axis );
		return true;
	}

	// smoothen the rendered origin and angles of other clients
	// smooth self origin if snapshots are telling us prediction is off
	if ( gameLocal.isClient && gameLocal.framenum >= smoothedFrame && ( entityNumber != gameLocal.localClientNum || selfSmooth ) ) {
		// render origin and axis
		idMat3 renderAxis = viewAxis * GetPhysics()->GetAxis();
		idVec3 renderOrigin = GetPhysics()->GetOrigin() + modelOffset * renderAxis;

		// update the smoothed origin
		if ( !smoothedOriginUpdated ) {
			idVec2 originDiff = renderOrigin.ToVec2() - smoothedOrigin.ToVec2();
			if ( originDiff.LengthSqr() < Square( 100.0f ) ) {
				// smoothen by pushing back to the previous position
				if ( selfSmooth ) {
					assert( entityNumber == gameLocal.localClientNum );
					renderOrigin.ToVec2() -= net_clientSelfSmoothing.GetFloat() * originDiff;
				} else {
					renderOrigin.ToVec2() -= gameLocal.clientSmoothing * originDiff;
				}
			}
			smoothedOrigin = renderOrigin;

			smoothedFrame = gameLocal.framenum;
			smoothedOriginUpdated = true;
		}

		axis = idAngles( 0.0f, smoothedAngles.yaw, 0.0f ).ToMat3();
		origin = ( smoothedOrigin - GetPhysics()->GetOrigin() ) * axis.Transpose();
		if ( Sitting::Active( *this ) && health > 0 ) Sitting::Body( *this, origin, axis );

	} else {

		axis = viewAxis;
		origin = modelOffset;
        if(Sitting::Active(*this) && health>0)Sitting::Body(*this,origin,axis);
	}
	return true;
}

/*
================
idPlayer::GetPhysicsToSoundTransform
================
*/
bool idPlayer::GetPhysicsToSoundTransform( idVec3 &origin, idMat3 &axis ) {
	idCamera *camera;

	if ( privateCameraView ) {
		camera = privateCameraView;
	} else {
		camera = gameLocal.GetCamera();
	}

	if ( camera ) {
		renderView_t view;

		memset( &view, 0, sizeof( view ) );
		camera->GetViewParms( &view );
		origin = view.vieworg;
		axis = view.viewaxis;
		return true;
	} else {
		return idActor::GetPhysicsToSoundTransform( origin, axis );
	}
}

/*
================
idPlayer::WriteToSnapshot
================
*/
#ifdef COOP_TEST
void idPlayer::ProbeGear(int t) {
	if(getenv("COOP_VERIFY")){
		if(t<1600)return;
		const int pistol=SlotForWeapon("weapon_pistol");
		if(t<3000 || (t>10500 && t<12100))gameLocal.Printf("START p=%d pistol=%d weapon=%d bits=%d dual=%d spec=%d\n",entityNumber,pistol>=0 && !!(inventory.weapons&(1<<pistol)),currentWeapon,inventory.weapons,dualOwned,spectating);
		if(entityNumber!=0)return;
		static int phase=0;
		static int npcStep=0;
		if(gameLocal.isServer && !npcStep){
			idDict args;args.Set("classname","char_betruger");args.Set("name","probe_actor");
			args.SetVector("origin",physicsObj.GetOrigin()+idVec3(-64,0,4));
			SetViewAngles(idAngles(0,0,0));args.SetBool("neverDormant",true);
			idEntity *npc=NULL;gameLocal.SpawnEntityDef(args,&npc);npcStep++;
			if(npc){
				int hp=npc->health;
				npc->Damage(this,this,idVec3(1,0,0),"damage_bullet_pistol",30,INVALID_JOINT);
				gameLocal.Printf("PROTECT hp=%d/%d damageable=%d\n",hp,npc->health,npc->fl.takedamage);
			}
		}
		for(idEntity *e=gameLocal.spawnedEntities.Next();e;e=e->spawnNode.Next()){
			if(!e->IsType(idAI::Type) || idStr::Icmp(e->GetEntityDefName(),"char_betruger") || e->IsHidden())continue;
			idAnimator *model=e->GetAnimator();
			if(gameLocal.isServer && npcStep<=3 && t>npcStep*2000){
				const char *anims[]={"","idle","walk","operate_computer6"};
				int num=model->GetAnim(anims[npcStep++]);
				if(num>0)model->CycleAnim(ANIMCHANNEL_ALL,num,gameLocal.time,0);
			}
			idAnimBlend *b=model->CurrentAnim(ANIMCHANNEL_ALL);
			gameLocal.Printf("NPC t=%d clock=%d front=%d hp=%d joints=%d anim=%d frame=%d\n",t,gameLocal.time,int((e->GetPhysics()->GetOrigin()-physicsObj.GetOrigin())*viewAngles.ToForward()>0),e->health,model->NumJoints(),b->AnimNum(),b->GetFrameNumber(gameLocal.time));
		}
		if(gameLocal.isServer && phase==0 && t>=2500){
			phase=1;
			idDict args;args.Set("classname","monster_demon_imp");args.Set("name","probe_persist");
			idVec3 at=physicsObj.GetOrigin();
			for(int j=0;j<12;j++){
				idVec3 spot=at+idAngles(0,j*30.f,0).ToForward()*73+idVec3(0,0,15);
				trace_t floor;
				gameLocal.clip.TracePoint(floor,spot,spot-idVec3(0,0,36),CONTENTS_SOLID,this);
				if(floor.fraction<1 && floor.c.normal.z>.9f){at=floor.endpos;break;}
			}
			args.SetVector("origin",at+idVec3(0,0,4));
			args.SetBool("neverDormant",true);
			idEntity *e=NULL;gameLocal.SpawnEntityDef(args,&e);
			if(e && e->IsType(idAI::Type)){
				idAI *ai=static_cast<idAI*>(e);
				const int j=ai->GetAnimator()->GetJointHandle("Lshldr");
				idDict def;def.Set("classname","projectile_bullet_pistol");
				idEntity *shot=NULL;gameLocal.SpawnEntityDef(def,&shot);
				if(shot && shot->IsType(idProjectile::Type)){
					static_cast<idProjectile*>(shot)->Create(this,GetEyePosition(),viewAngles.ToForward());
					int before=ai->health;
					ai->Damage(shot,this,idVec3(1,0,0),"damage_bullet_pistol",4.f,j);
					int alive=ai->health,first=ai->spawnArgs.GetInt("remake_sever_mask");
					ai->Damage(shot,this,idVec3(1,0,0),"damage_bullet_pistol",12.f,j);
					corpseGore::FatalHit(ai,j,idVec3(1,0,0),1,true,true,"damage_bullet_pistol");
					corpseGore::FatalHit(ai,ai->GetAnimator()->GetJointHandle("Neck"),idVec3(1,0,0),1,true,true,"damage_bullet_pistol");
					gameLocal.Printf("PISTOL hp=%d/%d/%d masks=%d/%d\n",before,alive,ai->health,first,ai->spawnArgs.GetInt("remake_sever_mask"));
					shot->PostEventMS(&EV_Remove,0);
				}
				corpseGore::FatalHit(ai,j,idVec3(1,0,0),1,true,true,"damage_bullet_shotgun");
			}
		}
		for(idEntity *e=gameLocal.spawnedEntities.Next();e;e=e->spawnNode.Next()){
			if(!e->IsType(idAI::Type) || !(e->spawnArgs.GetInt("remake_sever_mask")&2))continue;
			idEntityPtr<idEntity> ref;ref.SetSpawnId(e->spawnArgs.GetInt("coop_piece_2"));
			if(gameLocal.isServer && phase==1 && t>=9600){
				phase=2;
				e->ApplyImpulse(this,0,e->GetPhysics()->GetOrigin(),idVec3(800,0,2400));
				gameLocal.Printf("WAKE active=%d\n",!e->GetPhysics()->IsAtRest());
			}
			if(ref.GetEntity())gameLocal.Printf("PART rest=%d pos=%s\n",ref.GetEntity()->GetPhysics()->IsAtRest(),ref.GetEntity()->GetPhysics()->GetOrigin().ToString());
			gameLocal.Printf("PERSIST t=%d hp=%d hidden=%d af=%d piece=%d rest=%d bones=%d synced=%d pos=%s\n",t,e->health,e->IsHidden(),static_cast<idAI*>(e)->IsActiveAF(),ref.GetEntity()!=NULL,e->GetPhysics()->IsAtRest(),static_cast<idAI*>(e)->GetAFPhysics()->GetNumBodies(),e->spawnArgs.GetBool("coop_sync_pose"),e->GetPhysics()->GetOrigin().ToString());
		}
		return;
	}
	if (spectating || health<=0 || t<2000) return;
	if(getenv("COOP_FOCUS")){
		static int phases[2]={};
		const bool limb=getenv("COOP_LIMB")!=NULL;
		if(limb && !entityNumber && t>3500){
			idEntity *lift=gameLocal.FindEntity("func_elevator_1");
			if(lift)gameLocal.Printf("LIFT t=%d z=%g\n",t,lift->GetPhysics()->GetOrigin().z);
		}
		int &phase=phases[entityNumber];
		if(gameLocal.isServer && !phase && currentWeapon>=0){
			phase++;
			if(entityNumber==1){
				ownsSecurityShield=true; shieldStowed=false; InstallMedUpgrade(MED_COMBAT,0);
			}
		}
		if(!entityNumber){
			idEntity *item=gameLocal.FindEntity("item_armor_security_6");
			if(limb && item && t>5000)gameLocal.Printf("CAB t=%d hidden=%d contents=%d\n",t,item->IsHidden(),item->GetPhysics()->GetContents());
			bool cabinet=limb && phase>=2 && phase<=4 && t>6000;
			if(gameLocal.isServer && ((phase==1 && t>4200) || cabinet)){
				phase++;
				idEntity *panel=gameLocal.FindEntity(cabinet?"func_static_2027":limb?"func_static_4362":"func_static_53017");
				if(panel && panel->GetRenderEntity()->gui[0]){
					focusGUIent=panel; focusUI=panel->GetRenderEntity()->gui[0];
					sync_guip.guiId=1;sync_guip.x=cabinet?(phase==3?425:phase==4?530:320):320;sync_guip.y=cabinet?(phase==5?330:260):240;
					health=50;
					focusUI->SetStateInt("player_health",health);
					focusUI->Activate(true,gameLocal.time);
					sysEvent_t ev=sys->GenerateMouseMoveEvent(-2000,-2000);
					focusUI->HandleEvent(&ev,gameLocal.time);
					ev=sys->GenerateMouseMoveEvent(sync_guip.x,sync_guip.y);focusUI->HandleEvent(&ev,gameLocal.time);
					int stock=panel->spawnArgs.GetInt("gui_parm1");
					const int saved=oldButtons,buttons=usercmd.buttons;
					oldButtons=0;usercmd.buttons=BUTTON_ATTACK;Weapon_GUI();
					oldButtons=BUTTON_ATTACK;usercmd.buttons=0;Weapon_GUI();
					oldButtons=saved;usercmd.buttons=buttons;
					gameLocal.Printf("FOCUS click %s stock=%d->%d hp=50->%d\n",focusUI->Name(),stock,panel->spawnArgs.GetInt("gui_parm1"),health);
					ClearFocus();
				}else gameLocal.Printf("FOCUS panel absent\n");
			}
			if(t>4500 && t<5500)gameLocal.Printf("FOCUS hp=%d\n",health);
			return;
		}
		if(gameLocal.isServer && phase==1 && t>3500){
			phase++;
			idDict args;args.Set("classname","monster_demon_imp");args.Set("name","probe_imp");
			args.SetVector("origin",physicsObj.GetOrigin()+viewAngles.ToForward()*76+idVec3(0,0,4));
			args.Set("angle","270");args.SetBool("ambush",true);args.SetBool("neverDormant",true);
			idEntity *e=NULL;gameLocal.SpawnEntityDef(args,&e);
		}
		for(idEntity *e=gameLocal.spawnedEntities.Next();e;e=e->spawnNode.Next()){
			if(!e->IsType(idAI::Type)||(e->GetPhysics()->GetOrigin()-physicsObj.GetOrigin()).Length()>180)continue;
			idAI *ai=static_cast<idAI*>(e);
			if(gameLocal.isServer && limb && atoi(getenv("COOP_LIMB"))==8 && phase>=4 && phase<=7 &&
			   ai->health<=0 && ai==gameLocal.FindEntity("probe_imp") && t>5000+600*(phase-4)){
				const int cuts[]={2,4,16,1};
				int part=cuts[phase++-4];
				const idDict *profile=gameLocal.FindEntityDefDict(va("remake_gore/%s",ai->GetAnimator()->ModelHandle()->Name()),false);
				for(int j=0;profile && j<ai->GetAnimator()->NumJoints();++j){
					const char *joint=ai->GetAnimator()->GetJointName(static_cast<jointHandle_t>(j));
					if(profile->GetInt(joint)!=part)continue;
					corpseGore::FatalContact(ai,ai->GetPhysics()->GetOrigin(),viewAngles.ToForward(),JOINT_HANDLE_TO_CLIPMODEL_ID(j),0,true,true,"damage_bullet_pistol");
					gameLocal.Printf("CUT joint=%s bit=%d mask=%d\n",joint,part,ai->spawnArgs.GetInt("remake_sever_mask"));
					break;
				}
			}
			if(gameLocal.isServer && phase==2 && t>(limb?3500:8500) && ai->health>0){
				if(limb){
					phase=4;
					const idDict *profile=gameLocal.FindEntityDefDict(va("remake_gore/%s",ai->GetAnimator()->ModelHandle()->Name()),false);
					idDict args;args.Set("classname","projectile_bullet_pistol");
					idEntity *e=NULL;
					if(profile && gameLocal.SpawnEntityDef(args,&e) && e && e->IsType(idProjectile::Type)){
						idProjectile *shot=static_cast<idProjectile*>(e);
						shot->Create(this,GetEyePosition(),viewAngles.ToForward());
						int part=atoi(getenv("COOP_LIMB"));
						for(int j=0;j<ai->GetAnimator()->NumJoints();++j){
							const char *joint=ai->GetAnimator()->GetJointName(static_cast<jointHandle_t>(j));
							if(profile->GetInt(joint)!=part)continue;
							gameLocal.Printf("LIMB joint=%s part=%d damage=%s\n",joint,part,shot->spawnArgs.GetString("def_damage"));
							const float scale=part==2?4.f:10.f;
							ai->Damage(shot,this,viewAngles.ToForward(),shot->spawnArgs.GetString("def_damage"),scale,j);
							gameLocal.Printf("WOUND part=%d damage=%d hp=%d\n",part,ai->spawnArgs.GetInt(va("reprisal_limb_damage_%d",part)),ai->health);
							break;
						}
						shot->PostEventMS(&EV_Remove,0);
					}
					continue;
				}
				phase++;ai->TryGloryStagger(ai->health,true);
				idVec3 toPlayer=physicsObj.GetOrigin()-ai->GetPhysics()->GetOrigin();
				toPlayer.z=0;
				float dist=toPlayer.Normalize();
				if(dist>50) SetOrigin(physicsObj.GetOrigin()-toPlayer*(dist-50));
			}else if(gameLocal.isServer && phase==3 && t>9000){
				phase++;
				idVec3 head;
				if(corpseGore::GloryHeadPoint(*ai,head))SetViewAngles((head-GetEyePosition()).ToAngles());
				gameLocal.Printf("FOCUS try allow=%d melee=%d weapon=%d/%d target=%d dist=%g perk=%d\n",cvarSystem->GetCVarBool("g_allowFinishers"),CanMelee(),currentWeapon,idealWeapon,ai->GloryTarget(),(ai->GetPhysics()->GetOrigin()-physicsObj.GetOrigin()).Length(),GloryKillsUnlocked());
				StartGloryStomp();
			}
			gameLocal.Printf("FOCUS t=%d p=%d ai=%d h=%d daze=%s stomp=%s mask=%d render=%g\n",t,health,ai->entityNumber,ai->health,ai->spawnArgs.GetString("reprisal_daze_kind"),spawnArgs.GetString("reprisal_stomp_target"),ai->spawnArgs.GetInt("remake_sever_mask"),ai->GetRenderEntity()->shaderParms[SHADERPARM_MD5_CORPSE_PARTS]);
		}
		return;
	}
	static int step[2]={};
	int &s=step[entityNumber];
	if(gameLocal.isServer && s==0 && currentWeapon>=0){
		s++;
		if(entityNumber==0){
			ownsSecurityShield=true;
			shieldStowed=false;
			InstallMedUpgrade(MED_COMBAT,0);
			InstallMedUpgrade(MED_SERUM,0);
			spawnArgs.SetBool(PISTOL_MODULE_OWNED,true);
		}else{
			dualOwned|=1<<currentWeapon;
			ToggleDualWield();
		}
	}
	if(gameLocal.isClient && entityNumber==gameLocal.localClientNum && s==0 && t>3000){
		s++;
		GivePDA("personal",NULL);
		PerformImpulse(IMPULSE_19);
	}
	if(gameLocal.isClient && s==1 && t>6000){s++;PerformImpulse(IMPULSE_19);}
	if (dualWeapon.GetEntity() && weapon.GetEntity()) gameLocal.Printf("PAIR_AMMO t=%d right=%d left=%d\n",t,weapon.GetEntity()->AmmoInClip(),dualWeapon.GetEntity()->AmmoInClip());
	gameLocal.Printf("GEAR t=%d p=%d w=%d dual=%d left=%d shield=%d guard=%d parry=%d glory=%d module=%d med=%d pda=%d ui=%d\n",
		t,entityNumber,currentWeapon,dualSlot,dualWeapon.GetEntity()!=NULL,int(ownsSecurityShield),int(shieldGuard),parryUntil,int(GloryKillsUnlocked()),int(HasWeaponModule(PISTOL_MODULE_OWNED)),MedLevel(*this),inventory.pdas.Num(),int(objectiveSystemOpen));
}
#endif
void idPlayer::WriteToSnapshot( idBitMsgDelta &msg ) const {
	physicsObj.WriteToSnapshot( msg );
	WriteBindToSnapshot( msg );
	msg.WriteDeltaFloat( 0.0f, deltaViewAngles[0] );
	msg.WriteDeltaFloat( 0.0f, deltaViewAngles[1] );
	msg.WriteDeltaFloat( 0.0f, deltaViewAngles[2] );
	msg.WriteShort( health );
	msg.WriteBits( gameLocal.ServerRemapDecl( -1, DECL_ENTITYDEF, lastDamageDef ), gameLocal.entityDefBits );
	msg.WriteDir( lastDamageDir, 9 );
	msg.WriteShort( lastDamageLocation );
	msg.WriteBits( idealWeapon, idMath::BitsForInteger( MAX_WEAPONS ) );
	msg.WriteBits( inventory.weapons, MAX_WEAPONS );
	
	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		msg.WriteBits( weapon.GetCoopId(), 32 );
	} else {
		msg.WriteBits( weapon.GetSpawnId(), 32 );
	}
	
	msg.WriteBits( spectator, idMath::BitsForInteger( MAX_CLIENTS ) );
	msg.WriteBits( lastHitToggle, 1 );
	msg.WriteBits( weaponGone, 1 );
	msg.WriteBits( isLagged, 1 );
	msg.WriteBits( isChatting, 1 );

	//extra added for coop
	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		msg.WriteBits( objectiveSystemOpen, 1);
		msg.WriteInt( airTics );
		msg.WriteBits( noclip, 1 );
		msg.WriteBits( fl.hidden, 1);
		msg.WriteBits(serverReadPlayerPhysics, 1);
		msg.WriteBits(weaponEnabled, 1);
		msg.WriteBits(hiddenWeapon, 1);
		msg.WriteFloat(stamina);
		msg.WriteInt(dualOwned);
		msg.WriteShort(dualSlot);
		msg.WriteBits(dualStowing,1);
		msg.WriteInt(dualWeapon.GetCoopId());
		msg.WriteBits(ownsArmorFlashlight,1);
		msg.WriteBits(mountedFlashlight,1);
		msg.WriteBits(armorLightOn,1);
		msg.WriteBits(ownsSecurityShield,1);
		msg.WriteBits(shieldStowed,1);
		msg.WriteBits(shieldGuard,1);
		msg.WriteInt(parryUntil);
		msg.WriteFloat(shieldRaise);
		msg.WriteFloat(shieldHolster);
		msg.WriteInt(spawnArgs.GetInt(MED_STEROID_FLAGS));
		msg.WriteBits(MedLevel(*this),3);
		msg.WriteInt(spawnArgs.GetInt(MED_KILLS));
		msg.WriteInt(MedSpent(*this,MedLevel(*this)));
		msg.WriteInt(spawnArgs.GetInt(MED_ALLOWANCE));
		msg.WriteBits(SuitLevel(*this),3);
		msg.WriteShort(inventory.maxHealth);
		msg.WriteShort(inventory.maxarmor);
		msg.WriteInt(CoopModuleMask(spawnArgs));
		msg.WriteInt(dualDrawStart);
		msg.WriteFloat(dualDrawFrom);
		msg.WriteFloat(dualDrawTangent);
		msg.WriteInt(quickStart);
		msg.WriteInt(meleeStartTime);
		msg.WriteInt(meleeEndTime);
		msg.WriteShort(spawnArgs.GetInt(gloryStyle,"-1"));
		msg.WriteShort(spawnArgs.GetInt(gloryMove,"-1"));
		msg.WriteBits(spawnArgs.GetBool(gloryShield),1);
		idEntityPtr<idEntity> target;
		if(spawnArgs.FindKey("reprisal_stomp_target"))target.SetSpawnId(spawnArgs.GetInt("reprisal_stomp_target"));
		const int finishId=target.GetEntity() && target.GetEntity()->fl.coopNetworkSync?gameLocal.GetCoopId(target.GetEntity()):0;
		msg.WriteInt(finishId);
		if(finishId){
			const idVec3 point=spawnArgs.GetVector("reprisal_stomp_point");
			for(int j=0;j<3;j++)msg.WriteFloat(point[j]);
			msg.WriteShort(spawnArgs.GetInt("reprisal_boot_hit"));
			msg.WriteShort(spawnArgs.GetInt("rp_signature"));
			msg.WriteShort(spawnArgs.GetInt(gloryApproach));
			msg.WriteShort(spawnArgs.GetInt("reprisal_glory_slot"));
		}
		msg.WriteShort(spawnArgs.GetInt("rp_close_move"));
		msg.WriteBits(spawnArgs.GetBool("remake_kick_contact"),1);
	}
}

/*
================
idPlayer::ReadFromSnapshot
================
*/
void idPlayer::ReadFromSnapshot( const idBitMsgDelta &msg ) {
	int					i, oldHealth, newIdealWeapon, weaponSpawnId, weaponCoopId;
	bool				newHitToggle, stateHitch;
	float				newStamina;

	if ( snapshotSequence - lastSnapshotSequence > 1 ) {
		stateHitch = true;
	} else {
		stateHitch = false;
	}
	lastSnapshotSequence = snapshotSequence;

	oldHealth = health;

	physicsObj.ReadFromSnapshot( msg );
	ReadBindFromSnapshot( msg );

	if (!spectating && CanHaveClientsideMovement()) { //clientside movement CODE
		msg.ReadDeltaFloat( 0.0f );  //just read but do nothing with this
		msg.ReadDeltaFloat( 0.0f ); //just read but do nothing with this
		msg.ReadDeltaFloat( 0.0f ); //just read but do nothing with this
	} else { //normal netcode
		deltaViewAngles[0] = msg.ReadDeltaFloat( 0.0f );
		deltaViewAngles[1] = msg.ReadDeltaFloat( 0.0f );
		deltaViewAngles[2] = msg.ReadDeltaFloat( 0.0f );
	}

	health = msg.ReadShort();
	lastDamageDef = gameLocal.ClientRemapDecl( DECL_ENTITYDEF, msg.ReadBits( gameLocal.entityDefBits ) );
	lastDamageDir = msg.ReadDir( 9 );
	lastDamageLocation = msg.ReadShort();
	newIdealWeapon = msg.ReadBits( idMath::BitsForInteger( MAX_WEAPONS ) );
	inventory.weapons = msg.ReadBits( MAX_WEAPONS );

	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		weaponCoopId = msg.ReadBits( 32 );
	} else {
		weaponSpawnId = msg.ReadBits( 32 );
	}
	spectator = msg.ReadBits( idMath::BitsForInteger( MAX_CLIENTS ) );
	newHitToggle = msg.ReadBits( 1 ) != 0;
	weaponGone = msg.ReadBits( 1 ) != 0;
	isLagged = msg.ReadBits( 1 ) != 0;
	isChatting = msg.ReadBits( 1 ) != 0;

	//extra added for coop
	if (gameLocal.mpGame.IsGametypeCoopBased()) {

		bool shouldHide=false;

		const bool remotePda=msg.ReadBits( 1 ) != 0;
		if(entityNumber!=gameLocal.localClientNum) objectiveSystemOpen=remotePda;
		airTics = msg.ReadInt();
		noclip = msg.ReadBits( 1 ) != 0;
		shouldHide = msg.ReadBits( 1 ) != 0;
		if ( entityNumber != gameLocal.localClientNum ) {
			if (shouldHide && !fl.hidden) {
				Hide();
			} else if (!shouldHide && fl.hidden) {
				Show();
			}
		}

		serverReadPlayerPhysics = msg.ReadBits(1) != 0;
		weaponEnabled = msg.ReadBits(1) != 0;
		hiddenWeapon = msg.ReadBits(1) != 0;
		newStamina = msg.ReadFloat();
		dualOwned = msg.ReadInt();
		const int slot = msg.ReadShort();
		dualSlot = slot >= 0 && slot < MAX_WEAPONS ? slot : -1;
		dualStowing = msg.ReadBits(1)!=0;
		const int leftId=msg.ReadInt();
		const int leftIndex=leftId & (MAX_GENTITIES-1);
		idEntity *left=gameLocal.coopentities[leftIndex];
		if (dualSlot>=0 && left && left->IsType(idWeapon::Type) && gameLocal.GetCoopId(left)==leftId)
			{
				dualWeapon=static_cast<idWeapon*>(left);
				if(!dualWeapon.GetEntity()->GetOwner()) {
					left->spawnArgs.SetBool("reprisal_dual_left",true);
					dualWeapon.GetEntity()->SetOwner(this);
				}
			}
		else dualWeapon=NULL;
		ownsArmorFlashlight=msg.ReadBits(1)!=0;
		mountedFlashlight=msg.ReadBits(1)!=0;
		SetArmorFlashlight( msg.ReadBits(1)!=0, entityNumber == gameLocal.localClientNum );
		ownsSecurityShield=msg.ReadBits(1)!=0;
		shieldStowed=msg.ReadBits(1)!=0;
		shieldGuard=msg.ReadBits(1)!=0;
		parryUntil=msg.ReadInt();
		shieldRaise=msg.ReadFloat();
		shieldHolster=msg.ReadFloat();
		const int steroids=msg.ReadInt(), level=msg.ReadBits(3), kills=msg.ReadInt();
		if(spawnArgs.GetInt(MED_STEROID_FLAGS)!=steroids) spawnArgs.SetInt(MED_STEROID_FLAGS,steroids);
		if(MedLevel(*this)!=level) spawnArgs.SetInt(MED_LEVEL,Min(level,MED_LEVELS));
		if(spawnArgs.GetInt(MED_KILLS)!=kills) spawnArgs.SetInt(MED_KILLS,kills);
		const int spent=msg.ReadInt(), allowance=msg.ReadInt(), suit=msg.ReadBits(3);
		if(spawnArgs.GetInt(MED_SPENT)!=spent) spawnArgs.SetInt(MED_SPENT,spent);
		if(spawnArgs.GetInt(MED_ALLOWANCE)!=allowance) spawnArgs.SetInt(MED_ALLOWANCE,allowance);
		if(SuitLevel(*this)!=suit) spawnArgs.SetInt(MED_SUIT_LEVEL,suit);
		inventory.maxHealth=msg.ReadShort();
		inventory.maxarmor=msg.ReadShort();
		const unsigned mask=msg.ReadInt(), changed=mask^CoopModuleMask(spawnArgs);
		if(changed) {
			for(unsigned i=0;i<sizeof(coopModules)/sizeof(*coopModules);++i)
				if(changed&(1u<<i)) spawnArgs.SetBool(coopModules[i],(mask&(1u<<i))!=0);
			if(weapon.GetEntity() && weapon.GetEntity()->IsLinked()) {
				weapon.GetEntity()->RefreshMagazineCapacity();
				weapon.GetEntity()->ApplyWeaponModuleModel();
			}
			if(objectiveSystemOpen && objectiveSystem) UpdatePDAModules();
		}
		dualDrawStart=msg.ReadInt();
		dualDrawFrom=msg.ReadFloat();
		dualDrawTangent=msg.ReadFloat();
		const int throwStart=msg.ReadInt();
		if(throwStart!=quickStart) {
			if(throwStart<0) ClearQuickGrenade();
			else { quickStart=throwStart; quickThrown=false; }
		}
		meleeStartTime=msg.ReadInt();
		meleeEndTime=msg.ReadInt();
		const int style=msg.ReadShort(), move=msg.ReadShort();
		const bool guard=msg.ReadBits(1)!=0;
		const int target=msg.ReadInt();
		const bool beginFinish=target && spawnArgs.GetInt("coop_finish_target")!=target;
		if(target){
			idVec3 point;
			for(int j=0;j<3;j++)point[j]=msg.ReadFloat();
			spawnArgs.SetVector("reprisal_stomp_point",point);
			spawnArgs.SetInt("reprisal_boot_hit",msg.ReadShort());
			spawnArgs.SetInt("rp_signature",msg.ReadShort());
			spawnArgs.SetInt(gloryApproach,msg.ReadShort());
			spawnArgs.SetInt("reprisal_glory_slot",msg.ReadShort());
		}else if(spawnArgs.FindKey("coop_finish_target")){
			spawnArgs.Delete("reprisal_stomp_point");
			spawnArgs.Delete("reprisal_boot_hit");
			spawnArgs.Delete("rp_signature");
			spawnArgs.Delete(gloryApproach);
			spawnArgs.Delete("reprisal_glory_slot");
		}
		const int closeMove=msg.ReadShort();
		const bool contact=msg.ReadBits(1)!=0;
		if(target || spawnArgs.FindKey("coop_finish_target")){
			if(target)spawnArgs.SetInt("coop_finish_target",target);
			else spawnArgs.Delete("coop_finish_target");
			spawnArgs.SetInt("rp_close_move",closeMove);
			spawnArgs.SetBool("remake_kick_contact",contact);
#ifdef COOP_TEST
			if(getenv("COOP_FOCUS")) gameLocal.Printf("FINISH target=%d style=%d contact=%d\n",target,style,contact);
#endif
		}
		if(style>=0) spawnArgs.SetInt(gloryStyle,style);
		else if(spawnArgs.FindKey(gloryStyle)) spawnArgs.Delete(gloryStyle);
		if(move>=0) spawnArgs.SetInt(gloryMove,move);
		else if(spawnArgs.FindKey(gloryMove)) spawnArgs.Delete(gloryMove);
		if(guard!=spawnArgs.GetBool(gloryShield)) spawnArgs.SetBool(gloryShield,guard);
		if(beginFinish && entityNumber==gameLocal.localClientNum){
			int serverEnd=meleeEndTime;
			PlayMeleeAnimation();
			meleeEndTime=serverEnd;
		}
		if (entityNumber != gameLocal.localClientNum || !net_clientSideMovement.GetBool() || !allowClientsideMovement) {
			stamina = newStamina;
		}
	}

	// no msg reading below this

	if (gameLocal.mpGame.IsGametypeCoopBased()) {

		if (g_clientsideDamage.GetBool() && gameLocal.clientsideTime < nextTimeReadHealth && oldHealth > 0 && health > 0) {
			health = oldHealth; //bit of delay for reading health clientside after local clientside damage 
		}

		if ( weapon.SetCoopId( weaponCoopId ) ) {
			if ( weapon.GetCoopEntity() ) {
				// maintain ownership locally
				weapon.GetCoopEntity()->SetOwner( this );
			}
			currentWeapon = -1;
		}
	} else {
		if ( weapon.SetSpawnId( weaponSpawnId ) ) {
			if ( weapon.GetEntity() ) {
				// maintain ownership locally
				weapon.GetEntity()->SetOwner( this );
			}
			currentWeapon = -1;
		}
	}


	// if not a local client assume the client has all ammo types
	if ( entityNumber != gameLocal.localClientNum ) {
		for( i = 0; i < AMMO_NUMTYPES; i++ ) {
			inventory.ammo[ i ] = 999;
		}
	}

	if ( oldHealth > 0 && health <= 0 ) {
		if ( stateHitch ) {
			// so we just hide and don't show a death skin
			UpdateDeathSkin( true );
		}
		// die
		clientSpawnedByServer = false;
		AI_DEAD = true;
		ClearPowerUps();
		SetAnimState( ANIMCHANNEL_LEGS, "Legs_Death", 4 );
		SetAnimState( ANIMCHANNEL_TORSO, "Torso_Death", 4 );
		SetWaitState( "" );
		animator.ClearAllJoints();
		if ( entityNumber == gameLocal.localClientNum ) {
			playerView.Fade( colorBlack, 12000 );
		}
		StartRagdoll();
		physicsObj.SetMovementType( PM_DEAD );
		if ( !stateHitch ) {
			StartSound( "snd_death", SND_CHANNEL_VOICE, 0, false, NULL );
		}
		if ( weapon.GetEntity() ) {
			weapon.GetEntity()->OwnerDied();
		}
	} else if ( oldHealth <= 0 && health > 0 ) {
		// Init restores map defaults. Preserve the authoritative health of this snapshot.
		const int respawnHP=health;
		Init();
		health=respawnHP;
		clientSpawnedByServer = true;
		StopRagdoll();
		SetPhysics( &physicsObj );
		physicsObj.EnableClip();
		SetCombatContents( true );
	} else if ( health < oldHealth && health > 0 ) {
		if ( stateHitch ) {
			lastDmgTime = gameLocal.time;
		} else {

			const idDeclEntityDef *def;
			//ugly avoid crash in coop
			int declTypeCount = declManager->GetNumDecls(DECL_ENTITYDEF);
			if (lastDamageDef < 0 || lastDamageDef >= declTypeCount) {
				def = NULL;
			} else {
				// damage feedback
				def = static_cast<const idDeclEntityDef *>( declManager->DeclByIndex( DECL_ENTITYDEF, lastDamageDef, false ) );
			}
			//avoid crash in coop
			
			if ( def ) {
				playerView.DamageImpulse( lastDamageDir * viewAxis.Transpose(), &def->dict );
				AI_PAIN = Pain( NULL, NULL, oldHealth - health, lastDamageDir, lastDamageLocation );
				lastDmgTime = gameLocal.time;
			} else {
				common->Warning( "NET: no damage def for damage feedback '%d'\n", lastDamageDef );
			}
		}
	} else if ( health > oldHealth && PowerUpActive( MEGAHEALTH ) && !stateHitch ) {
		// just pulse, for any health raise
		healthPulse = true;
	}

	// If the player is alive, restore proper physics object
	if ( health > 0 && IsActiveAF() ) {
		StopRagdoll();
		SetPhysics( &physicsObj );
		physicsObj.EnableClip();
		SetCombatContents( true );
	}
	
	if ( idealWeapon != newIdealWeapon ) {
		if ( stateHitch ) {
			weaponCatchup = true;
		}
		if (newIdealWeapon == weapon_pda) {
			gameLocal.Printf("[DEBUG] PDA weapon selected...\n");
		}
		idealWeapon = newIdealWeapon;
		UpdateHudWeapon();
	}

	if ( lastHitToggle != newHitToggle ) {
		SetLastHitTime( gameLocal.realClientTime );
	}

	if ( msg.HasChanged() ) {
		UpdateVisuals();
	}
}

/*
================
idPlayer::WritePlayerStateToSnapshot
================
*/
void idPlayer::WritePlayerStateToSnapshot( idBitMsgDelta &msg ) const {
	int i;

	msg.WriteByte( bobCycle );
	msg.WriteInt( stepUpTime );
	msg.WriteFloat( stepUpDelta );
	msg.WriteBits( inventory.weapons, MAX_WEAPONS ); // slot 15 does not fit a signed short
	msg.WriteByte( inventory.armor );

	for( i = 0; i < AMMO_NUMTYPES; i++ ) {
		msg.WriteBits( inventory.ammo[i], ASYNC_PLAYER_INV_AMMO_BITS );
	}
	for( i = 0; i < MAX_WEAPONS; i++ ) {
		msg.WriteBits( inventory.clip[i], ASYNC_PLAYER_INV_CLIP_BITS );
	}
}

/*
================
idPlayer::ReadPlayerStateFromSnapshot
================
*/
void idPlayer::ReadPlayerStateFromSnapshot( const idBitMsgDelta &msg ) {
	int i, ammo;

	if (gameLocal.mpGame.IsGametypeCoopBased() && CanHaveClientsideMovement()) {
		msg.ReadByte();
		msg.ReadInt();
		msg.ReadFloat();
	} else {
		bobCycle = msg.ReadByte();
		stepUpTime = msg.ReadInt();
		stepUpDelta = msg.ReadFloat();
	}
	inventory.weapons = msg.ReadBits( MAX_WEAPONS );
	inventory.armor = msg.ReadByte();

	for( i = 0; i < AMMO_NUMTYPES; i++ ) {
		ammo = msg.ReadBits( ASYNC_PLAYER_INV_AMMO_BITS );
		if ( gameLocal.time >= inventory.ammoPredictTime ) {
			inventory.ammo[ i ] = ammo;
		}
	}
	for( i = 0; i < MAX_WEAPONS; i++ ) {
		inventory.clip[i] = msg.ReadBits( ASYNC_PLAYER_INV_CLIP_BITS );
	}
}

/*
================
idPlayer::ServerReceiveEvent
================
*/
bool idPlayer::ServerReceiveEvent( int event, int time, const idBitMsg &msg ) {

	if ( idEntity::ServerReceiveEvent( event, time, msg ) ) {
		return true;
	}

	// client->server events
	switch( event ) {
		case EVENT_COOP_PDA_STATE: {
			if ( gameLocal.gameType == GAME_COOP ) coopRemotePda = msg.ReadBits( 1 ) != 0;
			return true;
		}
		case EVENT_IMPULSE: {
			const int impulse = msg.ReadBits( 6 );
			PerformImpulse( impulse );
			return true;
		}
		default: {
			return false;
		}
	}
}

/*
================
idPlayer::ClientReceiveEvent
================
*/
bool idPlayer::ClientReceiveEvent( int event, int time, const idBitMsg &msg ) {
	int powerup;
	bool start;

	switch ( event ) {
		case EVENT_GUI_CLICK: {
			const int index=msg.ReadInt(), panel=msg.ReadInt();
			const float x=msg.ReadFloat(), y=msg.ReadFloat();
			const bool down=msg.ReadBits(1)!=0;
			if (index<0 || index>=2*MAX_GENTITIES || panel<1 || panel>3 ||
			    !(x>=0 && x<=SCREEN_WIDTH && y>=0 && y<=SCREEN_HEIGHT)) return true;
			idEntity *ent=index<MAX_GENTITIES?gameLocal.coopentities[index]:gameLocal.entities[index-MAX_GENTITIES];
			if (index>=MAX_GENTITIES && ent && !ent->isMapEntity) return true;
			renderEntity_t *model=ent?ent->GetRenderEntity():NULL;
			idUserInterface *gui=model?model->gui[panel-1]:NULL;
			if (!gui || !gui->IsInteractive()) return true;
			// Replay pointer feedback only. Map commands execute on the server.
			gui->SetCursor( x, y );
			sysEvent_t ev=sys->GenerateMouseMoveEvent(0,0);
			gui->HandleEvent(&ev,gameLocal.time);
			ev=sys->GenerateMouseButtonEvent(1,down);
			const char *feedback=gui->HandleEvent(&ev,gameLocal.time);
			if (getenv("COOP_CHECK")) gameLocal.Printf("COOP GUI mirror %s down=%d %s\n",ent->GetName(),down,feedback?feedback:"");
			ent->UpdateVisuals();
			return true;
		}
		case EVENT_COOP_KICK: {
			const int start = msg.ReadInt();
			const bool bash = msg.ReadBits( 1 ) != 0, sweep = msg.ReadBits( 1 ) != 0, sprint = msg.ReadBits( 1 ) != 0;
			const bool mirror = msg.ReadBits( 1 ) != 0, contact = msg.ReadBits( 1 ) != 0;
			const float rate = msg.ReadFloat();
			const int touch = msg.ReadInt(), slot = msg.ReadByte();
			if ( entityNumber != gameLocal.localClientNum ) return true;
			if ( !contact && weapon.GetEntity() ) weapon.GetEntity()->CancelInspection();
			parryUntil = 0;
			meleeStartTime = start;
			spawnArgs.SetInt( "melee_start_time", start );
			spawnArgs.SetBool( "reprisal_bash", bash );
			spawnArgs.SetInt( "reprisal_bash_slot", slot );
			spawnArgs.SetBool( "reprisal_sweep", sweep );
			spawnArgs.SetBool( "reprisal_sprint_kick", sprint );
			spawnArgs.SetBool( "reprisal_mirror_kick", mirror );
			spawnArgs.SetFloat( "reprisal_kick_rate", rate );
			spawnArgs.SetBool( "remake_kick_contact", contact );
			if ( contact ) spawnArgs.SetInt( "reprisal_kick_contact_time", touch );
			else spawnArgs.Delete( "reprisal_kick_contact_time" );
			PlayMeleeAnimation();
			return true;
		}
		case EVENT_COOP_SHIELD: {
			if ( msg.ReadBits( 1 ) ) {
				shieldCoilFlashUntil = gameLocal.time + SHIELD_COIL_FLASH_MS;
				shieldCoilNextLightUpdate = 0;
				return true;
			}
			shieldImpact_t &impact = shieldImpacts[nextShieldImpact];
			nextShieldImpact = ( nextShieldImpact + 1 ) % MAX_SHIELD_IMPACTS;
			for ( int i = 0; i < 3; ++i ) impact.contact[i] = msg.ReadFloat();
			for ( int i = 0; i < 3; ++i ) impact.spray[i] = msg.ReadFloat();
			for ( int i = 0; i < 3; ++i ) impact.color[i] = msg.ReadFloat();
			impact.force = msg.ReadFloat();
			impact.ballistic = msg.ReadBits( 1 ) != 0;
			if ( msg.ReadBits( 1 ) ) shieldFireFlashUntil = gameLocal.time + SHIELD_FIRE_FLASH_MS;
			impact.diversity = gameLocal.random.RandomFloat();
			impact.time = shieldLastImpact = gameLocal.time;
			return true;
		}
		case EVENT_COOP_FINISHER_KEY: {
			char key[32], value[64];
			msg.ReadString( key, sizeof( key ) );
			msg.ReadString( value, sizeof( value ) );
			if ( idStr::Icmpn( key, "glory_", 6 ) ) return true;
			spawnArgs.Set( key, value );
			if ( entityNumber == gameLocal.localClientNum ) CoopFinisherKey( key, value );
			return true;
		}
		case EVENT_EXIT_TELEPORTER:
			Event_ExitTeleporter();
			return true;
		case EVENT_ABORT_TELEPORTER:
			SetPrivateCameraView( NULL );
			return true;
		case EVENT_POWERUP: {
			powerup = msg.ReadShort();
			start = msg.ReadBits( 1 ) != 0;
			if ( start ) {
				GivePowerUp( powerup, 0 );
			} else {
				ClearPowerup( powerup );
			}
			return true;
		}
		case EVENT_SPECTATE: {
			bool spectate = ( msg.ReadBits( 1 ) != 0 );
			Spectate( spectate );
			return true;
		}
		case EVENT_ADD_DAMAGE_EFFECT: {
			if ( spectating ) {
				// if we're spectating, ignore
				// happens if the event and the spectate change are written on the server during the same frame (fraglimit)
				return true;
			}
			break;
		}
		default:
			break;
	}

	return idActor::ClientReceiveEvent( event, time, msg );
}

/*
================
idPlayer::Hide
================
*/
void idPlayer::Hide( void ) {
	idWeapon *weap;

	idActor::Hide();
	weap = weapon.GetEntity();
	if ( weap ) {
		weap->HideWorldModel();
	}
	if ( dualWeapon.GetEntity() ) dualWeapon.GetEntity()->HideWorldModel();
}

/*
================
idPlayer::Show
================
*/
void idPlayer::Show( void ) {
	idWeapon *weap;

	idActor::Show();
	weap = weapon.GetEntity();
	if ( weap ) {
		weap->ShowWorldModel();
	}
	if ( dualWeapon.GetEntity() ) dualWeapon.GetEntity()->ShowWorldModel();
}

/*
===============
idPlayer::StartAudioLog
===============
*/
void idPlayer::StartAudioLog( void ) {
	if ( hud ) {
		hud->HandleNamedEvent( "audioLogUp" );
	}
}

/*
===============
idPlayer::StopAudioLog
===============
*/
void idPlayer::StopAudioLog( void ) {
	spawnArgs.Delete("rp_pda_voice_end");
	if ( hud ) {
		hud->HandleNamedEvent( "audioLogDown" );
	}
}

/*
===============
idPlayer::ShowTip
===============
*/
void idPlayer::ShowTip( const char *title, const char *tip, bool autoHide ) {
	if ( !hud || ( ( !title || !*title ) && ( !tip || !*tip ) ) ) return;
	if ( tipUp ) {
		return;
	}
	hud->SetStateString( "tip", tip );
	hud->SetStateString( "tiptitle", title );
	hud->HandleNamedEvent( "tipWindowUp" );
	if ( autoHide ) {
		PostEventSec( &EV_Player_HideTip, 5.0f );
	}
	tipUp = true;
}

/*
===============
idPlayer::HideTip
===============
*/
void idPlayer::HideTip( void ) {
	hud->HandleNamedEvent( "tipWindowDown" );
	tipUp = false;
}

/*
===============
idPlayer::Event_HideTip
===============
*/
void idPlayer::Event_HideTip( void ) {
	HideTip();
}

/*
===============
idPlayer::ShowObjective
===============
*/
void idPlayer::ShowObjective( const char *obj ) {
	if ( !hud ) return;
	hud->HandleNamedEvent( obj );
	objectiveUp = true;
}

/*
===============
idPlayer::HideObjective
===============
*/
void idPlayer::HideObjective( void ) {
	hud->HandleNamedEvent( "closeObjective" );
	objectiveUp = false;
}

/*
===============
idPlayer::Event_StopAudioLog
===============
*/
void idPlayer::Event_StopAudioLog( void ) {
	StopAudioLog();
}

/*
===============
idPlayer::SetSpectateOrigin
===============
*/
void idPlayer::SetSpectateOrigin( void ) {
	idVec3 neworig;

	neworig = GetPhysics()->GetOrigin();
	neworig[ 2 ] += EyeHeight();
	neworig[ 2 ] += 25;
	SetOrigin( neworig );
}

/*
===============
idPlayer::RemoveWeapon
===============
*/
void idPlayer::RemoveWeapon( const char *weap ) {
	if ( weap && *weap ) {
		const char *classname = spawnArgs.GetString( weap );
		if ( SoulCubeOffhandSelected() && !idStr::Icmp( classname, "weapon_soulcube" ) ) {
			SetSoulCubeOffhand( false );
		}
		const int slot = SlotForWeapon( classname );
		if ( slot >= 0 && (dualOwned & (1 << slot)) ) {
			if ( dualSlot == slot ) StopDualWield();
			dualOwned &= ~(1 << slot);
			spawnArgs.SetInt( "reprisal_dual_owned", dualOwned );
			spawnArgs.Delete( va( "reprisal_left_clip_%d", slot ) );
		}
		inventory.Drop( spawnArgs, spawnArgs.GetString( weap ), -1 );
	}
}

/*
===============
idPlayer::CanShowWeaponViewmodel
===============
*/
bool idPlayer::CanShowWeaponViewmodel( void ) const {
	// Campaign transition saves may contain an empty network userinfo dictionary.
	// The local profile owns this display preference, including when restoring an older save.
	return gameLocal.isMultiplayer ? showWeaponViewModel : ui_showGun.GetBool();
}

/*
===============
idPlayer::SetLevelTrigger
===============
*/
void idPlayer::SetLevelTrigger( const char *levelName, const char *triggerName ) {
	if ( levelName && *levelName && triggerName && *triggerName ) {
		idLevelTriggerInfo lti;
		lti.levelName = levelName;
		lti.triggerName = triggerName;
		inventory.levelTriggers.Append( lti );
	}
}

/*
===============
idPlayer::Event_LevelTrigger
===============
*/
void idPlayer::Event_LevelTrigger( void ) {
	idStr mapName = gameLocal.GetMapName();
	mapName.StripPath();
	mapName.StripFileExtension();
	for ( int i = inventory.levelTriggers.Num() - 1; i >= 0; i-- ) {
		if ( idStr::Icmp( mapName, inventory.levelTriggers[i].levelName) == 0 ){
			idEntity *ent = gameLocal.FindEntity( inventory.levelTriggers[i].triggerName );
			if ( ent ) {
				ent->PostEventMS( &EV_Activate, 1, this );
			}
		}
	}
}

/*
===============
idPlayer::Event_Gibbed
===============
*/
void idPlayer::Event_Gibbed( void ) {
}

/*
==================
idPlayer::Event_GetIdealWeapon
==================
*/
void idPlayer::Event_GetIdealWeapon( void ) {
	const char *weapon;

	if ( idealWeapon >= 0 ) {
		weapon = spawnArgs.GetString( va( "def_weapon%d", idealWeapon ) );
		idThread::ReturnString( weapon );
	} else {
		idThread::ReturnString( "" );
	}
}

/*
===============
idPlayer::UpdatePlayerIcons
===============
*/
void idPlayer::UpdatePlayerIcons( void ) {
	int time = networkSystem->ServerGetClientTimeSinceLastPacket( entityNumber );
	if ( time > cvarSystem->GetCVarInteger( "net_clientMaxPrediction" ) ) {
		isLagged = true;
	} else {
		isLagged = false;
	}
}

/*
===============
idPlayer::DrawPlayerIcons
===============
*/
void idPlayer::DrawPlayerIcons( void ) {
	if ( !NeedsIcon() ) {
		playerIcon.FreeIcon();
		return;
	}
	playerIcon.Draw( this, headJoint );
}

/*
===============
idPlayer::HidePlayerIcons
===============
*/
void idPlayer::HidePlayerIcons( void ) {
	playerIcon.FreeIcon();
}

/*
===============
idPlayer::NeedsIcon
==============
*/
bool idPlayer::NeedsIcon( void ) {
	// local clients don't render their own icons... they're only info for other clients
	return entityNumber != gameLocal.localClientNum && ( isLagged || isChatting );
}

void idPlayer::InterpolateRenderView( renderView_t& view ) const
{
	if ( gameLocal.isClient && gameLocal.gameType == GAME_COOP && !privateCameraView && view.viewID != entityNumber + 1 &&
		CoopPresentation::Camera( view ) ) return;
	const float fraction = RemakeRenderFraction();
	if ( gameLocal.isClient && gameLocal.gameType == GAME_COOP && view.viewID == entityNumber + 1 &&
		coopViewCurrent.viewID == view.viewID && coopViewCurrent.frame == gameLocal.framenum ) {
		if ( coopViewPrevious.frame == coopViewCurrent.frame - 1 && coopViewPrevious.viewID == view.viewID &&
			( coopViewCurrent.origin - coopViewPrevious.origin ).LengthSqr() <= Square( 64.0f ) ) {
			view.vieworg.Lerp( coopViewPrevious.origin, coopViewCurrent.origin, fraction );
			view.viewaxis = idQuat().Slerp( coopViewPrevious.orientation, coopViewCurrent.orientation, fraction ).ToMat3();
		} else {
			view.vieworg = coopViewCurrent.origin;
			view.viewaxis = coopViewCurrent.orientation.ToMat3();
		}
		return;
	}
	if( fraction >= 1.0f || view.viewID != entityNumber + 1 || view.viewID != previousViewID )
	{
		return;
	}
	// A discontinuity may also come from a script moving the player directly.
	if( ( view.vieworg - previousViewOrigin ).LengthSqr() > Square( 64.0f ) )
	{
		return;
	}
	const idMat3 axis = idQuat().Slerp( previousViewOrientation, view.viewaxis.ToQuat(), fraction ).ToMat3();
	idVec3 origin;
	origin.Lerp( previousViewOrigin, view.vieworg, fraction );

	view.vieworg = origin;
	view.viewaxis = axis;
}


bool idPlayer::HasMeleeControl() const {
	return !MarineHelmet::Busy( *this ) && (!gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP) && health > 0 && !spectating && !objectiveSystemOpen &&
	       !gameLocal.inCinematic && !privateCameraView && !gameLocal.GetCamera() &&
	       !focusCharacter && !Sitting::Active(*this) && influenceActive == INFLUENCE_NONE;
}

bool idPlayer::HasFixtureControl() const {
	return !MarineHelmet::Busy( *this ) && (!gameLocal.isMultiplayer || gameLocal.gameType==GAME_COOP) && !coopRemotePda && health > 0 && !spectating && !objectiveSystemOpen &&
	       !gameLocal.inCinematic && !privateCameraView && !gameLocal.GetCamera() && influenceActive == INFLUENCE_NONE;
}

bool idPlayer::CanMelee() const {
	return weaponEnabled && !hiddenWeapon && HasMeleeControl();
}

bool idPlayer::FacingPeacefulMirror() const {
	if ( !gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) || !HasMeleeControl() ) return false;
	idVec3 eye;
	idMat3 axis;
	GetViewPos( eye, axis );
	trace_t reflection;
	return gameLocal.clip.TracePoint( reflection, eye, eye + axis[0] * 192.0f, MASK_SHOT_RENDERMODEL, this ) &&
	       reflection.c.material && !idStr::Icmp( reflection.c.material->GetName(), "textures/washroom/mirror" );
}

void idPlayer::SetMovementCvars() {
	// Definitions are copied into spawnArgs before this point, including the
	// retail movement settings serialized inside older campaign saves.
	if ( !gameLocal.isMultiplayer ) {
		spawnArgs.SetFloat( "pm_stamina", 100.0f );
		spawnArgs.SetFloat( "pm_staminathreshold", 15.0f );
		spawnArgs.SetFloat( "pm_staminarate", 12.0f );
	}
	for ( const idKeyValue *kv = spawnArgs.MatchPrefix( "pm_" ); kv; kv = spawnArgs.MatchPrefix( "pm_", kv ) ) {
		cvarSystem->SetCVarString( kv->GetKey(), kv->GetValue() );
	}
}

float idPlayer::BaseStaminaCapacity() const {
	return pm_stamina.GetFloat();
}

float idPlayer::StaminaCapacity() const {
	return BaseStaminaCapacity() * ( HasSteroid( *this, MED_ENDURANCE ) ? MED_ENDURANCE_FACTOR : 1.0f );
}

bool idPlayer::SupportsOffhandItem( int slot ) const {
	if ( slot < 0 || slot >= MAX_WEAPONS ) return false;
	if ( slot == shieldPistolSlot ) return true;
	const char *weaponName = spawnArgs.GetString( va( "def_weapon%d", slot ) );
	return !idStr::Icmp( weaponName, "weapon_machinegun" ) || !idStr::Icmp( weaponName, "weapon_plasmagun" ) ||
	       !idStr::Icmp( weaponName, "weapon_reaper" );
}

// Only the carried shield gains these two combinations. The cube, duplicate
// pickups, and dual wield continue to use their original, narrower allowlist.
bool idPlayer::ShieldShotgun( int slot ) const {
	if(!(cvarSystem->GetCVarBool("g_allowBreach") && cvarSystem->GetCVarInteger("g_campaignStyle")!=2)) return false;
	if ( (gameLocal.isMultiplayer && gameLocal.gameType!=GAME_COOP) || slot<0 || slot>=MAX_WEAPONS ) return false;
	const char *name=spawnArgs.GetString(va("def_weapon%d",slot));
	return ( !idStr::Icmp(name,"weapon_shotgun") || !idStr::Icmp(name,"weapon_shotgun_double") ) &&
	       CombatSteroid(*this, MED_HEAVY_GRIP);
}
bool idPlayer::SupportsShield( int slot ) const {
	return SupportsOffhandItem(slot) || ShieldShotgun(slot) ||
	       (CoopScenery::Gore() && slot==FIRE_AXE_SLOT && !idStr::Icmp(spawnArgs.GetString("def_weapon14"),"weapon_fireaxe"));
}

bool idPlayer::HasSecurityShieldEquipped() const {
	return ownsSecurityShield && !shieldStowed && SupportsShield( currentWeapon );
}

float idPlayer::WeaponHandWithdrawal() const {
	if ( !ownsSecurityShield || !SupportsShield( currentWeapon ) ) return 0.0f;
	// The same hand takes the shield at the hip. Keep it off the primary's foregrip.
	if ( dualStowing && !shieldStowed && weapon.GetEntity() && !weapon.GetEntity()->NeedsSupportHand() ) return 1.0f;
	return 1.0f - PoseEase( ( shieldHolster - SHIELD_HAND_CHANGE ) / ( 1.0f - SHIELD_HAND_CHANGE ) );
}

bool idPlayer::PrepareShieldReload() {
	if ( DualWielding() || !CanPoseShield() || currentWeapon != idealWeapon || shieldHolster >= 1.0f ) return false;
	idWeapon *gun = weapon.GetEntity();
	if ( gun->CanReloadBehindShield() ) return false;
	shieldReloadSlot = currentWeapon;
	// Buffer R during the vertical stroke. Finish that motion with the shield
	// still in hand before starting the normal two-handed reload handoff.
	if ( gun->IsCyclingShotgun() ) return true;
	shieldGuard = false;
	parryUntil = 0;
	return true;
}

void idPlayer::ToggleSecurityShield()
{
	if ( currentWeapon==FIRE_AXE_SLOT && weapon.GetEntity() && weapon.GetEntity()->AxeSwingActive() ) return;
	if ( !ownsSecurityShield || !CanMelee() || focusGUIent || quickStart >= 0 || gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) return;
	pendingDualSlot = -1;
	if ( !shieldStowed && ( HasSecurityShieldEquipped() || ( spawnArgs.GetBool( OFFHAND_EXCHANGE ) && SupportsShield( idealWeapon ) ) ) ) {
		shieldStowed = true;
	} else {
		int slot = idealWeapon;
		if ( !SupportsShield( slot ) ) {
			slot = shieldPistolSlot;
			if ( slot < 0 || !(inventory.weapons & (1 << slot)) ) slot = SlotForWeapon( "weapon_machinegun" );
			if ( slot < 0 || !(inventory.weapons & (1 << slot)) ) slot = SlotForWeapon( "weapon_plasmagun" );
		}
		if ( slot < 0 || !(inventory.weapons & (1 << slot)) ) return;
		if ( idealWeapon != slot ) SelectWeapon( slot, false );
		if ( idealWeapon != slot ) return;
		// Reuse the reversible wrist track, including its current position and velocity.
		// A second press can cancel the shield without restarting an ongoing holster.
		if ( DualWielding() ) HolsterDualWeapon( true );
		shieldStowed = false;
		if ( SoulCubeOffhandSelected() ) SetSoulCubeOffhand( false );
	}
	spawnArgs.SetBool( "shield_stowed", shieldStowed );
	UpdateHudWeapon();
	shieldGuard = false;
	parryUntil = 0;
}

bool idPlayer::CanPoseShield() const
{
	return quickStart < 0 && ownsSecurityShield && ( !SoulCubeOffhandSelected() || spawnArgs.GetBool( CUBE_WAIT_FOR_SHIELD ) ) && SupportsShield( currentWeapon ) && CanMelee() && !focusGUIent &&
		weapon.GetEntity() && !weapon.GetEntity()->IsHidden() && !weapon.GetEntity()->IsHolstered();
}

bool idPlayer::CanDisplayShield() const
{
	return dualSlot < 0 && !shieldStowed && shieldHolster < 0.17f && currentWeapon == idealWeapon && CanPoseShield() &&
	       ( shieldReloadSlot < 0 || weapon.GetEntity()->IsCyclingShotgun() );
}

bool idPlayer::ShieldBashActive() const {
	return gameLocal.time >= meleeStartTime && gameLocal.time < meleeEndTime && spawnArgs.GetBool( "reprisal_bash" );
}

bool idPlayer::CheckShieldStamina() {
	// A bash continues an existing block. Its upfront cost can bring the
	// reserve below the start threshold, but never grants free absorption.
	if ( stamina > 0.0f && ( stamina >= SHIELD_MIN_GUARD_FRACTION * StaminaCapacity() ||
	     ShieldBashActive() ||
	     ( shieldGuard && CampaignBosses::FightingCyberdemon( *this ) ) ) ) return true;
	if ( !shieldNeedsRelease ) {
		shieldNeedsRelease = true;
		spawnArgs.SetBool( "shield_depleted", true );
	}
	shieldGuard = false;
	parryUntil = 0;
	return false;
}

bool idPlayer::ExposedReload() const {
	return !shieldGuard && !objectiveSystemOpen && weapon.GetEntity() && weapon.GetEntity()->IsReloading();
}

void idPlayer::UpdateShieldGuard()
{
	const bool pressed = ( usercmd.buttons & BUTTON_6 ) && !( oldButtons & BUTTON_6 );
	const bool togglePressed = usercmd.impulse == IMPULSE_31 && ( ( usercmd.flags ^ oldFlags ) & UCF_IMPULSE_SEQUENCE );
	// Guard evaluation precedes the weapon script by one tick. Cover both
	// the initial trigger and the entire Fire state, including recovery.
	const bool axe = currentWeapon == FIRE_AXE_SLOT && CoopScenery::Gore();
	const bool swinging = axe && weapon.GetEntity() &&
		(weapon.GetEntity()->AxeSwingActive() || ((usercmd.buttons & BUTTON_ATTACK) && !ShieldBashActive() &&
		 weapon.GetEntity()->IsReady() && !ActiveGui() && !focusCharacter && !hiddenWeapon && quickStart<0));
	if ( pressed && !swinging && dualSlot < 0 && !togglePressed && !SoulCubeOffhandSelected() && currentWeapon == idealWeapon && CanPoseShield() ) {
		if ( weapon.GetEntity() ) weapon.GetEntity()->CancelInspection();
		// Reserve the press for two-handed axe charging even if stamina is low.
		// An equipped shield still uses the same button to guard.
		// With the plate stowed, reserve the offhand input for the launcher,
		// including on an empty chamber. The shield key still equips it.
		const bool launcher = currentWeapon == REAPER_SLOT && CoopScenery::Gore() &&
			HasWeaponModule( "reprisal_reaper_launcher_owned" );
		if ( shieldStowed && !axe && !launcher && !CanUseGauss() && !ShieldShotgun(currentWeapon) ) ToggleSecurityShield();
		// Check the press even if the shield is still drawing and stamina is regenerating.
		if ( !shieldStowed ) CheckShieldStamina();
	}
	bool bashing = ShieldBashActive();
	if ( bashing && ( !CanDisplayShield() || currentWeapon != spawnArgs.GetInt( "reprisal_bash_slot" ) ) ) {
		// Once interrupted, re-equipping the plate cannot land a pending swing.
		CancelEvents( &EV_Player_ShieldBashImpact );
		meleeStartTime = meleeEndTime = -1000;
		spawnArgs.Delete( "melee_start_time" );
		bashing = false;
	}
	// The plate covers the entire strike and recovery, even after button-up.
	// A depleted guard must stay broken until the swing and input both end.
	const bool guardRequested = bashing || ( usercmd.buttons & BUTTON_6 );
	if ( !guardRequested && shieldNeedsRelease ) {
		spawnArgs.Delete( "shield_depleted" );
		shieldNeedsRelease = false;
	}
	shieldGuard = !swinging && guardRequested && !shieldNeedsRelease && CanDisplayShield() && CheckShieldStamina() &&
		weapon.GetEntity()->IsReady() && ( !weapon.GetEntity()->IsReloading() || weapon.GetEntity()->CanReloadBehindShield() ) &&
		!weapon.GetEntity()->IsInspecting() &&
		( bashing || gameLocal.time < meleeStartTime || gameLocal.time >= meleeEndTime );
	if ( !shieldGuard || bashing ) {
		parryUntil = 0;
	} else if ( pressed ) {
		parryUntil = gameLocal.time + SHIELD_PARRY_MS;
#ifdef COOP_TEST
		if(gameLocal.isServer && entityNumber==1 && getenv("COOP_FOCUS")){
			idEntity *imp=gameLocal.FindEntity("probe_imp"),*e=NULL;
			idDict args;args.Set("classname","projectile_impfireball");
			if(imp && gameLocal.SpawnEntityDef(args,&e) && e && e->IsType(idProjectile::Type)){
				idProjectile *shot=static_cast<idProjectile*>(e);
				idVec3 dir=-viewAngles.ToForward(),start=GetEyePosition()-dir*48-idVec3(0,0,12);
				shot->Create(imp,start,dir);shot->Launch(start,dir,vec3_origin);
				gameLocal.Printf("FOCUS fire\n");
			}
		}
#endif
	}
	const float dt = Max( 0, gameLocal.time - gameLocal.previousTime );
	const bool committed = bashing && (gameLocal.time - meleeStartTime) * KickRate( spawnArgs ) <
		( spawnArgs.GetBool( "remake_kick_contact" ) ? 720 : 505 );
	shieldRaise = idMath::ClampFloat( 0.0f, 1.0f, shieldRaise + ( shieldGuard || committed ? dt / (committed ? 120.0f : 205.0f) : -dt / 255.0f ) );
}

// Settle back past the resting position once before the arm takes the weight again.
static float ShieldImpulse( int elapsed, int duration )
{
	if( elapsed < 0 || elapsed >= duration )
	{
		return 0.0f;
	}
	const float phase = float( elapsed ) / duration;
	const float compression = PoseEase( phase / 0.18f ) * (1.0f - PoseEase( (phase - 0.18f) / 0.44f ));
	const float rebound = PoseEase( (phase - 0.40f) / 0.23f ) * (1.0f - PoseEase( (phase - 0.63f) / 0.37f ));
	return compression - 0.24f * rebound;
}

void idPlayer::AdvanceShieldHandoff() {
	const bool canPose = CanPoseShield();
	const bool exchanging = spawnArgs.GetBool( OFFHAND_EXCHANGE );
	const bool cubeSelected = SoulCubeOffhandSelected();
	const bool waiting = spawnArgs.GetBool( CUBE_WAIT_FOR_SHIELD );
	if ( waiting && ( !canPose || shieldHolster >= SHIELD_HAND_CHANGE ) ) {
		// The shield rim is now outside the view. Start the cube at the hip.
		spawnArgs.Delete( CUBE_WAIT_FOR_SHIELD );
		spawnArgs.SetInt( "reprisal_soulcube_draw", gameLocal.time );
		spawnArgs.SetInt( SOULCUBE_STOW_END, gameLocal.time + OFFHAND_EXCHANGE_CUBE_MS );
		const idDict *cube = gameLocal.FindEntityDefDict( "weapon_soulcube", false );
		if ( cube && *cube->GetString( "snd_raise" ) ) StartSoundShader( declManager->FindSound( cube->GetString( "snd_raise" ) ), SND_CHANNEL_ANY, 0, false, NULL );
	}
	const bool cubeMoving = spawnArgs.GetInt( SOULCUBE_STOW_END, "-1" ) > gameLocal.previousTime;
	const bool drawingShield = !shieldStowed && ownsSecurityShield && SupportsShield( idealWeapon );
	if ( exchanging && !waiting && !cubeMoving && ( cubeSelected || ( drawingShield ? shieldHolster <= 0.0f : shieldHolster >= 1.0f ) ) ) {
		spawnArgs.Delete( OFFHAND_EXCHANGE );
	}
	if ( !canPose ) {
		shieldHolster = 1.0f;
		shieldTravelSpeed = 0.0f;
		shieldReloadSlot = -1;
		return;
	}
	if ( shieldReloadSlot != idealWeapon || currentWeapon != idealWeapon ) shieldReloadSlot = -1;
	idWeapon *gun = weapon.GetEntity();
	const bool startReload = shieldReloadSlot >= 0 && !gun->IsCyclingShotgun();
	const bool handling = startReload || gun->NeedsSupportHand();
	// Do not begin to draw a second object until the first has left the hand.
	// Use the last half of the holster to clear the right arm. The shield stays
	// outside the view until SyncDualWeapon releases the left hand.
	const bool fromDual = dualStowing && !shieldStowed;
	const bool puttingAway = shieldStowed || currentWeapon != idealWeapon || handling || ( exchanging && !cubeSelected && cubeMoving ) ||
	                         ( fromDual && DualDrawFraction( gameLocal.time ) > 0.62f );
	const float target = puttingAway ? 1.0f : 0.0f;
	const float dt = MS2SEC( Max( 0, gameLocal.time - gameLocal.previousTime ) );
	if ( shieldHolster != target && dt > 0.0f ) {
		float acceleration = handling ? 46.0f : 22.0f;
		float topSpeed = handling ? 5.2f : 3.2f;
		if ( exchanging && !handling ) {
			// Cover the invisible part faster, then ease the plate into the player's view.
			const float hidden = PoseEase( ( shieldHolster - SHIELD_HAND_CHANGE ) / ( 1.0f - SHIELD_HAND_CHANGE ) );
			acceleration = 9.0f + 15.0f * hidden;
			topSpeed = 1.45f + 1.9f * hidden;
		}
		const float distance = idMath::Fabs( target - shieldHolster );
		const float goalSpeed = ( puttingAway ? 1.0f : -1.0f ) * Min( topSpeed, idMath::Sqrt( 2.0f * acceleration * distance ) );
		const float previousSpeed = shieldTravelSpeed;
		shieldTravelSpeed += idMath::ClampFloat( -acceleration * dt, acceleration * dt, goalSpeed - shieldTravelSpeed );
		shieldHolster = idMath::ClampFloat( 0.0f, 1.0f, shieldHolster + 0.5f * ( previousSpeed + shieldTravelSpeed ) * dt );
	}
	if ( shieldHolster == 0.0f || shieldHolster == 1.0f ) shieldTravelSpeed = 0.0f;
	if ( dualStowing && shieldStowed && shieldHolster < SHIELD_HAND_CHANGE ) {
		shieldHolster = SHIELD_HAND_CHANGE;
		shieldTravelSpeed = 0.0f;
	} else if ( fromDual && shieldHolster < 0.46f ) {
		// Start at the bottom of the visible stroke on the first free frame.
		shieldHolster = 0.46f;
		shieldTravelSpeed = Max( shieldTravelSpeed, -1.45f );
	}
	if ( startReload && shieldHolster >= 1.0f ) {
		shieldReloadSlot = -1;
		gun->Reload();
	}
}

struct MeleePoseKey {
	float phase;
	idVec3 grip;    // position in the first-person view
	idVec3 tilt;    // pitch, yaw, roll in degrees
	idVec3 wrist;   // target relative to the corresponding shoulder in the world model
};

// Draw and stow share the same rear handle. The rim tips away from the gun
// before the elbow drops to the hip. These keys are offsets from the carry.
static const MeleePoseKey shieldStowKeys[] = {
	{ 0.00f, idVec3( 0, 0, 0 ),          idVec3( 0, 0, 0 ),        idVec3( 0, 0, 0 ) },
	{ 0.14f, idVec3( 0.8f, 1.0f, 0.7f ), idVec3( -2, 4, -3 ),     idVec3( 0.3f, 0.5f, 0.4f ) },
	{ 0.30f, idVec3( 1.5f, 3.2f, 0.9f ), idVec3( -1, 10, -5 ),    idVec3( 0.5f, 1.5f, 0.5f ) },
	{ 0.48f, idVec3( -0.5f, 6.4f, -4 ),  idVec3( 6, 18, 2 ),      idVec3( -0.8f, 3, -1.5f ) },
	{ 0.68f, idVec3( -5, 10, -14 ),      idVec3( 14, 24, 14 ),    idVec3( -3, 4, -5 ) },
	{ 0.84f, idVec3( -24, 12, -25 ),     idVec3( 21, 26, 26 ),    idVec3( -6, 3, -10 ) },
	{ 1.00f, idVec3( -55, 10.5f, -32 ),  idVec3( 21, 22, 30 ),    idVec3( -8, 1, -14 ) }
};

// Lift the grip, roll the viewport across the eye, catch the weight, then
// settle into the original aiming pose. The last two beats are deliberately small.
static const MeleePoseKey shieldGuardKeys[] = {
	{ 0.00f, idVec3( 24, 17.5f, -16 ),        idVec3( -6, 174, 2 ),         idVec3( 9, 8, -9 ) },
	{ 0.14f, idVec3( 24.5f, 18, -15.1f ),     idVec3( -8, 172, 4 ),         idVec3( 9.1f, 8.4f, -8.3f ) },
	{ 0.32f, idVec3( 22.4f, 16.7f, -12.4f ),  idVec3( -11, 155, 8 ),        idVec3( 9.8f, 7.6f, -6.4f ) },
	{ 0.54f, idVec3( 17.4f, 10.7f, -9.0f ),   idVec3( -9, 123, 6 ),         idVec3( 11.6f, 5.2f, -3.4f ) },
	{ 0.73f, idVec3( 12.6f, 3.3f, -7.5f ),    idVec3( -4.5f, 99, 0 ),       idVec3( 12.9f, 2.2f, -1.8f ) },
	{ 0.86f, idVec3( 10.45f, 0.25f, -7.8f ),  idVec3( -1.5f, 90.5f, -3 ),  idVec3( 13.2f, 0.9f, -1.9f ) },
	{ 1.00f, idVec3( 10.8f, 0.5f, -8 ),       idVec3( -2, 92, -2 ),         idVec3( 13, 1, -2 ) }
};

template< int N >
static MeleePoseKey SampleMeleeTrack( const MeleePoseKey (&keys)[N], float phase ) {
	if ( phase <= keys[0].phase ) return keys[0];
	if ( phase >= keys[N-1].phase ) return keys[N-1];
	int i = 1;
	while ( phase > keys[i].phase ) ++i;
	const MeleePoseKey &a = keys[i-1], &b = keys[i];
	const MeleePoseKey &prev = keys[Max( 0, i-2 )], &next = keys[Min( N-1, i+1 )];
	const float span = b.phase - a.phase;
	const float t = (phase - a.phase) / span, s = 1.0f - t;
	const float mix = t * t * (3.0f - 2.0f * t);
	// Nonuniform cubic Hermite. Adjacent spans share tangents and both ends rest.
	const float leave = i > 1 ? span * t * s * s / (b.phase - prev.phase) : 0.0f;
	const float arrive = i < N-1 ? -span * t * t * s / (next.phase - a.phase) : 0.0f;
	const auto sample = [&]( idVec3 MeleePoseKey::*field ) {
		return a.*field + (b.*field - a.*field) * mix + (b.*field - prev.*field) * leave + (next.*field - a.*field) * arrive;
	};
	return { phase, sample( &MeleePoseKey::grip ), sample( &MeleePoseKey::tilt ), sample( &MeleePoseKey::wrist ) };
}

#include "Handling.inl" // weapon posture

// The forearm draws in before the cut and clears the path of the blade.
// Backhand needs that clearance on the windup instead of the follow-through.
static MeleePoseKey AxeShieldPose( const idDict &args, int now ) {
	static const MeleePoseKey sweep[] = {
		{ 0,   vec3_origin,                      vec3_origin,             vec3_origin },
		{ 112, idVec3(1.7f,-1.2f,1.3f),          idVec3(-3,-8,4),         idVec3(1,-.8f,.9f) },
		{ 198, idVec3(.2f,1.2f,-1.6f),           idVec3(2,2,-2),          idVec3(.1f,.6f,-.5f) },
		{ 312, idVec3(-3.2f,5.1f,-4.7f),         idVec3(6,11,-9),         idVec3(-1.9f,2,-2.5f) },
		{ 433, idVec3(-4.3f,6.7f,-6.9f),         idVec3(9,15,-14),        idVec3(-2.6f,3.8f,-4) },
		{ 609, idVec3(-1.5f,3,-2.7f),            idVec3(3,5,-4),          idVec3(-.8f,1.5f,-1) },
		{ 736, idVec3(.45f,-.2f,.37f),           idVec3(-1,-1,1),         idVec3(.2f,0,.2f) },
		{ 813, vec3_origin,                      vec3_origin,             vec3_origin }
	};
	float t=now-args.GetInt("reprisal_axe_swing","-1000");
	if ( t>300.f && args.GetInt("reprisal_axe_lodge","-1")>=args.GetInt("reprisal_axe_swing") )
		t-=Min(338.f,(t-300.f)*.73f);
	if ( args.GetInt("reprisal_axe_dir")==1 )
		return SampleMeleeTrack(sweep,t<180.f ? 813.f-t*380.f/180.f : 433.f-(t-180.f)*433.f/590.f);
	return SampleMeleeTrack(sweep,t);
}

// Additive poses in eye space (grip, tilt) and in shoulder space (mirror wrist).
// Wind up with the leading edge, square up on contact, arrest the wrist, then
// absorb the rebound in the elbow. Sample the same motion for both views.
static const MeleePoseKey bashKeys[] = {
	{   0, idVec3(0,0,0),           idVec3(0,0,0),              idVec3(0,0,0) },
	{  33, idVec3(-.25f,.40f,-.2f),idVec3(1,-2,1.5f),          idVec3(-.6f,.2f,-.3f) },
	{  70, idVec3(-1.3f,1.9f,-1),   idVec3(3,-7.5f,5),         idVec3(-2.2f,1.8f,-1) },
	{  98, idVec3(-1.6f,2.7f,-1.5f),idVec3(4,-10,7.5f),        idVec3(-3.2f,2.5f,-1.5f) },
	{ 116, idVec3(-.7f,2.6f,-1.4f), idVec3(4,-10,7),           idVec3(-2.5f,2.4f,-1.3f) },
	{ 136, idVec3(2.6f,1.9f,-.9f),  idVec3(2,-7,4.5f),         idVec3(.6f,1.6f,-.8f) },
	{ 155, idVec3(8.1f,.65f,.2f),   idVec3(-1,-2,0),           idVec3(5.2f,.3f,.4f) },
	{ 171, idVec3(13.2f,-.45f,1),   idVec3(-3.5f,3.8f,-4),     idVec3(9,-1.4f,1.3f) },
	{ POWER_IMPACT, idVec3(14.5f,-.65f,1.2f), idVec3(-4,5,-5), idVec3(10,-1.8f,1.5f) },
	{ 200, idVec3(14.4f,-.7f,1.1f), idVec3(-3.8f,5.2f,-5.1f),  idVec3(10,-1.9f,1.5f) },
	{ 245, idVec3(14.1f,-.5f,.85f), idVec3(-3,4,-4.5f),        idVec3(9.8f,-1.7f,1.2f) },
	{ 288, idVec3(14,-.5f,.8f),     idVec3(-3,4,-4),           idVec3(9.7f,-1.7f,1.2f) },
	{ POWER_RELEASE, idVec3(14,-.5f,.8f), idVec3(-3,4,-4),     idVec3(9.7f,-1.7f,1.2f) },
	{ 381, idVec3(13.4f,-.4f,.42f), idVec3(-2,3,-3),          idVec3(9,-1.4f,.6f) },
	{ 438, idVec3(9.5f,.5f,-.8f),   idVec3(1,-.5f,.5f),        idVec3(6.6f,-.4f,-.5f) },
	{ 510, idVec3(4.3f,1.65f,-2),   idVec3(4,-5.5f,4.3f),      idVec3(2.5f,1.1f,-1.8f) },
	{ 584, idVec3(.45f,1.15f,-1.6f),idVec3(3,-4.5f,4),         idVec3(-.4f,.9f,-1.4f) },
	{ 652, idVec3(-.6f,.25f,-.55f), idVec3(.8f,-1.1f,1),       idVec3(-.7f,.2f,-.5f) },
	{ 750, idVec3(.18f,-.12f,.1f),  idVec3(-.26f,.45f,-.38f),  idVec3(.2f,-.1f,.1f) },
	{ 865, idVec3(0,0,0),           idVec3(0,0,0),              idVec3(0,0,0) }
};

static float BashTime( const idDict &args, float age ) {
	const float t = age * KickRate( args );
	// Freeze the extended pose, never the simulation, input or camera.
	return args.GetBool( "remake_kick_contact" ) && t > POWER_RELEASE ? Max( float( POWER_RELEASE ), t - POWER_HOLD ) : t;
}

static MeleePoseKey BashPose( const idDict &args, float age ) {
	const float t = BashTime( args, age );
	MeleePoseKey pose = SampleMeleeTrack( bashKeys, t );
	const float stop = KickCameraPulse( t, POWER_IMPACT, 219, 284 );
	if ( args.GetBool( "remake_kick_contact" ) ) {
		pose.grip += idVec3( -1.32f, .22f, -.34f ) * stop;
		pose.tilt += idVec3( 2.8f, -1.1f, 2.3f ) * stop;
		pose.wrist.x -= 1.1f * stop;
	} else {
		pose.grip.x += 1.35f * stop;
		pose.tilt.y += 2.4f * stop;
	}
	return pose;
}

// Both arms pass the target on frame 450 of their tracks. Retiming happens
// during the wind-up and recovery so speed is continuous through contact.
static float GloryPhase( float age, float impact ) {
	const float entry = PoseEase( age / (impact - 140.f) );
	const float exit = PoseEase( (age - impact - 150.f) / (STOMP_END - impact - 150.f) );
	return age + (450.f - impact) * entry * (1.f - exit);
}

// Fold the elbow to load the outside shoulder, lead with the inside rim,
// then carry the fist across the sightline. Never lift the grip above the eye.
// Keep a bent elbow on the reflected arm at both ends of the arc.
static const MeleePoseKey gloryShieldKeys[] = {
	{   0, idVec3(24,17.5f,-16),      idVec3(-6,174,2),   idVec3(9,8,-9) },
	{  52, idVec3(23,16.9f,-14.5f),   idVec3(-5,171,2),   idVec3(9,8,-8) },
	{ 103, idVec3(21.3f,14,-11.2f),   idVec3(-6,163,-1),  idVec3(11,6,-5) },
	{ 154, idVec3(18.9f,12,-8.5f),    idVec3(-7,159,-5),  idVec3(11,5,-2) },
	{ 198, idVec3(16.6f,12.6f,-6.3f), idVec3(-7,166,-9),  idVec3(9,7,0) },
	{ 249, idVec3(15,14.4f,-5.2f),    idVec3(-5,180,-13), idVec3(6,10,1) },
	{ 292, idVec3(14.5f,16.6f,-5.1f), idVec3(-4,190,-15), idVec3(4,13,2) },
	{ 325, idVec3(14.9f,17.7f,-5.3f), idVec3(-3,193,-16), idVec3(4,14,2) },
	{ 348, idVec3(16,18,-5.2f),       idVec3(-2,190,-16), idVec3(6,14,2) },
	{ 375, idVec3(19,17.4f,-4.6f),    idVec3(-1,181,-15), idVec3(10,12,2) },
	{ 400, idVec3(22.7f,15.2f,-4),    idVec3(1,168,-15),  idVec3(15,9,2) },
	{ 423, idVec3(26.1f,11.3f,-3.6f), idVec3(3,154,-16),  idVec3(19,5,2) },
	{ 439, idVec3(27.5f,8.05f,-3.6f), idVec3(4,144,-17),  idVec3(21,2,2) },
	{ 450, idVec3(27.9f,5.6f,-3.7f),  idVec3(5,137,-18),  idVec3(22,-1,1) },
	{ 466, idVec3(27.7f,2.4f,-4),     idVec3(6,128,-19),  idVec3(21,-4,1) },
	{ 487, idVec3(26.9f,-.5f,-4.2f),  idVec3(7,119,-20),  idVec3(20,-7,0) },
	{ 520, idVec3(25.1f,-3.1f,-4.6f), idVec3(8,111,-21),  idVec3(18,-10,0) },
	{ 557, idVec3(23.7f,-3.85f,-5),   idVec3(10,109,-21), idVec3(17,-11,-1) },
	{ 597, idVec3(22,-2.8f,-5.9f),    idVec3(10,114,-19), idVec3(15,-9,-2) },
	{ 651, idVec3(19.8f,1.8f,-8.3f),  idVec3(8,129,-15),  idVec3(13,-6,-4) },
	{ 714, idVec3(19.3f,9.3f,-11.8f), idVec3(5,149,-10),  idVec3(11,1,-7) },
	{ 795, idVec3(21,16.3f,-15.5f),   idVec3(-1,168,-4),  idVec3(9,7,-9) },
	{ 873, idVec3(23.5f,18.1f,-16.5f),idVec3(-6,177,1),   idVec3(8,9,-10) },
	{ 940, idVec3(24.1f,17.6f,-16.1f),idVec3(-6,174,2),   idVec3(9,8,-9) },
	{ STOMP_END,idVec3(24,17.5f,-16), idVec3(-6,174,2),   idVec3(9,8,-9) }
};

static MeleePoseKey GloryShieldPose( const idDict &args, float age, float &weight ) {
	const int kind = args.GetInt(gloryStyle);
	const float t = GloryPhase( age, GloryImpact(kind,true) );
	if ( args.GetInt("rp_close_move")==CLOSE_DROP ) {
		// First plant the face of the shield. Roll the grip while the knees
		// buckle, accelerate the lower edge and stop it for three frames.
		static const MeleePoseKey chop[]={
			{0,idVec3(21,14,-14),idVec3(-5,164,1),idVec3(14,8,-9)},
			{56,idVec3(17,11,-11),idVec3(-9,153,9),idVec3(12,7,-8)},
			{103,idVec3(21,7,-8),idVec3(5,126,5),idVec3(16,5,-4)},
			{146,idVec3(28,3,-7),idVec3(15,102,2),idVec3(23,1,-4)},
			{171,idVec3(28,4,-8),idVec3(18,103,4),idVec3(22,2,-5)},
			{229,idVec3(21,9,-3),idVec3(2,118,12),idVec3(16,5,-2)},
			{302,idVec3(16,12,6),idVec3(-21,121,22),idVec3(12,8,2)},
			{350,idVec3(16,11,10),idVec3(-26,113,24),idVec3(12,7,5)},
			{379,idVec3(18,9,10),idVec3(-24,107,21),idVec3(14,6,6)},
			{402,idVec3(22,7,8),idVec3(-14,101,14),idVec3(17,5,4)},
			{432,idVec3(26,4,2),idVec3(2,94,5),idVec3(22,3,1)},
			{450,idVec3(28,2,-5),idVec3(14,91,-3),idVec3(24,2,-3)},
			{468,idVec3(28,2,-6),idVec3(16,91,-4),idVec3(24,2,-4)},
			{498,idVec3(27,2,-5),idVec3(14,93,-2),idVec3(23,2,-4)},
			{561,idVec3(27,3,-9),idVec3(21,98,-1),idVec3(22,3,-5)},
			{639,idVec3(24,5,-11),idVec3(16,113,-4),idVec3(19,4,-7)},
			{748,idVec3(18,10,-10),idVec3(1,145,-9),idVec3(13,6,-6)},
			{877,idVec3(20,14,-15),idVec3(-8,169,3),idVec3(11,7,-9)},
			{STOMP_END,idVec3(24,17,-16),idVec3(-6,174,2),idVec3(9,8,-9)}
		};
		weight=PoseEase(t/113.f)*(1.f-PoseEase((t-695.f)/295.f));
		return SampleMeleeTrack(chop,t);
	}
	if ( args.GetInt("rp_close_move")==CLOSE_SHIELD ) {
		// Seat the plate, raise the lower rim, then drop it past the chin.
		static const MeleePoseKey edge[]={
			{0,idVec3(21,14,-14),idVec3(-5,164,1),idVec3(14,8,-9)},
			{68,idVec3(19,10,-11),idVec3(-2,144,6),idVec3(14,6,-7)},
			{153,idVec3(26,3,-10),idVec3(7,101,-4),idVec3(22,2,-6)},
			{182,idVec3(25,3,-9),idVec3(5,100,-6),idVec3(21,2,-5)},
			{226,idVec3(23,5,-7),idVec3(1,111,-8),idVec3(19,3,-4)},
			{305,idVec3(18,9,1),idVec3(-13,127,-15),idVec3(14,6,0)},
			{362,idVec3(17,9,6),idVec3(-19,121,-18),idVec3(14,7,3)},
			{397,idVec3(19,7,6.6f),idVec3(-17,112,-13),idVec3(16,5,4)},
			{427,idVec3(24,4,4),idVec3(-11,99,-8),idVec3(21,3,3)},
			{450,idVec3(27,1,-1),idVec3(1,95,-3),idVec3(23,1,-1)},
			{471,idVec3(27,1,-2),idVec3(3,95,-3),idVec3(23,1,-2)},
			{526,idVec3(25,1,-6),idVec3(9,99,1),idVec3(21,2,-4)},
			{612,idVec3(23,5,-11),idVec3(10,109,3),idVec3(19,4,-7)},
			{741,idVec3(18,10,-14),idVec3(4,137,-3),idVec3(14,8,-8)},
			{886,idVec3(22,16,-16),idVec3(-5,172,0),idVec3(10,8,-9)},
			{STOMP_END,idVec3(24,17.5f,-16),idVec3(-6,174,2),idVec3(9,8,-9)}
		};
		weight=PoseEase(t/152.f)*(1.f-PoseEase((t-680.f)/310.f));
		return SampleMeleeTrack(edge,t);
	}
	if ( args.GetInt(gloryMove)==FINISH_PIN ) {
		// Seat the plate across the sternum; cant its top edge away from
		// the sights. Contact, recoil and release share the pistol clock.
		static const MeleePoseKey press[] = {
			{0,   idVec3(21,3,-10), idVec3(-3,98,1), idVec3(21,2,-5)},
			{83,  idVec3(23,4,-11), idVec3(-2,101,-3),idVec3(22,3,-6)},
			{156, idVec3(25,5,-12), idVec3(4,106,-5), idVec3(23,4,-7)},
			{228, idVec3(24,5,-13), idVec3(5,107,-7), idVec3(22,4,-7)},
			{344, idVec3(24,6,-14), idVec3(5,109,-8), idVec3(22,5,-8)},
			{450, idVec3(25,6,-14), idVec3(4,108,-8), idVec3(23,5,-8)},
			{516, idVec3(24,6,-14), idVec3(5,109,-6), idVec3(22,5,-8)},
			{610, idVec3(23,6,-14), idVec3(4,109,-5), idVec3(21,5,-7)},
			{735, idVec3(19,5,-13), idVec3(2,106,-3), idVec3(18,4,-7)},
			{842, idVec3(15,3,-11), idVec3(0,100,-1), idVec3(15,3,-5)},
			{STOMP_END,idVec3(11,1,-8),idVec3(-2,92,-2),idVec3(13,1,-2)}
		};
		weight=PoseEase(t/152.f)*(1.f-PoseEase((t-667.f)/325.f));
		MeleePoseKey pose=SampleMeleeTrack(press,t);
		const float open=PoseEase((t-92.f)/199.f)*(1.f-PoseEase((t-593.f)/233.f));
		pose.grip+=idVec3(-1.3f,7.9f,-3.3f)*open;
		pose.wrist+=idVec3(-1.3f,7.9f,-3.3f)*open;
		pose.tilt.z-=6.f*open;
		return pose;
	}
	MeleePoseKey k = SampleMeleeTrack(gloryShieldKeys,t);
	const float arc = PoseEase(t/330.f)*(1.f-PoseEase((t-510.f)/270.f));
	const float height = (kind==idAI::GLORY_IMP ? -1.f : kind==idAI::GLORY_ZSEC ? 1.f : 0.f) * arc;
	k.grip.z += .9f*height;
	k.tilt.z += 3.f*height;
	k.wrist.z += 1.6f*height;
	const int approach = args.GetInt(gloryApproach);
	const int set=args.GetInt(gloryBackdrop);
	if ( kind==idAI::GLORY_SEATED ) {
		// Lower the body first and drive the inside rim down from the shoulder.
		const float wind=PoseEase(t/307.f)*(1.f-PoseEase((t-339.f)/111.f));
		const float press=PoseEase((t-382.f)/96.f)*(1.f-PoseEase((t-539.f)/235.f));
		k.grip+=idVec3(1,-2,3.8f)*wind+idVec3(-.6f,1.7f,-3.8f)*press;
		k.tilt+=idVec3(-18,-5,9)*wind+idVec3(15,9,-7)*press;
		k.wrist+=idVec3(0,-1,6)*wind+idVec3(-2,1,-11)*press;
	} else if ( set ) {
		const float thrust=PoseEase((t-338.f)/112.f)*(1.f-PoseEase((t-514.f)/230.f));
		const float low=set==idAI::BACK_RAIL ? 1.f : 0.f;
		k.grip+=idVec3(-1,-3,-1-4*low)*arc+idVec3(set==idAI::BACK_PANE?6:4,3,2+6*low)*thrust;
		k.tilt+=idVec3(-7,24,12)*thrust;
		k.wrist+=idVec3(2,2,2+5*low)*thrust;
	} else if ( approach ) {
		const float wind = PoseEase(t/295.f)*(1.f-PoseEase((t-321.f)/129.f));
		const float follow = PoseEase((t-450.f)/95.f)*(1.f-PoseEase((t-545.f)/242.f));
		if ( approach == GLORY_REAR ) {
			// Lift the rim and punch down, keeping the wrist outside the viewport.
			k.grip += idVec3(1,-5,6)*wind+idVec3(-2,1,-4)*follow;
			k.tilt += idVec3(-22,-7,7)*wind+idVec3(14,3,-4)*follow;
			k.wrist += idVec3(0,-4,7)*wind+idVec3(-2,2,-5)*follow;
		} else {
			k.grip += idVec3(-4,-5,-2)*wind+idVec3(1,-1,2+approach)*follow;
			k.tilt += idVec3(7,-14,12)*wind+idVec3(-5,-9,-8)*follow;
			k.wrist += idVec3(-3,-6,-2)*wind+idVec3(-1,-3,2+approach)*follow;
		}
	}
	weight = PoseEase(t/190.f)*(1.f-PoseEase((t-760.f)/232.f));
	return k;
}

void idPlayer::UpdateShieldPose() {
	if ( dualStowing || !CanPoseShield() || shieldHolster >= SHIELD_HAND_CHANGE ) {
		shieldPoseFrame = -1;
		return;
	}

	idWeapon *gun = weapon.GetEntity();
	const bool continuous = shieldPoseFrame == gameLocal.framenum - 1 && shieldPoseFrame >= 0;
	const float travel = shieldHolster / SHIELD_HAND_CHANGE;
	const MeleePoseKey stow = SampleMeleeTrack( shieldStowKeys, travel );
	const MeleePoseKey guard = SampleMeleeTrack( shieldGuardKeys, shieldRaise );
	const float brace = PoseEase( shieldRaise );
	// The wrist lifts the rim on the draw and rolls it out on the stow.
	// Tying the difference to actual velocity also covers a mid-swing reversal.
	const float follow = idMath::ClampFloat( -1, 1, shieldTravelSpeed / 3.2f ) * (4.0f * travel * (1.0f - travel));
	// Sum individual strikes so an automatic burst cannot continuously restart the
	// recoil at zero. Contact above or beside the grip twists the plate on that side.
	float kick = 0.0f, side = 0.0f, high = 0.0f;
	for ( int i = 0; i < MAX_SHIELD_IMPACTS; ++i ) {
		const shieldImpact_t &impact = shieldImpacts[i];
		const int age = gameLocal.time - impact.time;
		if ( impact.time < 0 || age < 0 || age >= SHIELD_SPARK_LIFE_MS ) continue;
		const float pulse = impact.force * ShieldImpulse( age, idMath::Ftoi( 185.0f + 47.0f * impact.force ) );
		kick += pulse;
		side += pulse * impact.contact.x / 9.0f;
		high += pulse * (impact.contact.z - 21.2f) / 14.0f;
	}
	kick = idMath::ClampFloat( -0.35f, 1.50f, kick );
	side = idMath::ClampFloat( -1.0f, 1.0f, side );
	high = idMath::ClampFloat( -0.70f, 1.15f, high );
	const float shot = ShieldImpulse( gameLocal.time - shieldLastShot, 175 );
	const MeleePoseKey recoil = BreakMotion( gameLocal.time - handling.broken, handling.breakSide );

	// Follow normal weapon sway. The axe's upright grip, wide-FOV
	// correction and block clearance belong to the right hand alone.
	const renderEntity_t *model = gun->GetRenderEntity();
	idVec3 referenceOrigin = model->origin;
	idMat3 referenceAxis = model->axis;
	if ( currentWeapon == FIRE_AXE_SLOT ) {
		CalculateViewWeaponPos( referenceOrigin, referenceAxis, true );
	}
	const idMat3 toEye = firstPersonViewAxis.Transpose();
	const idVec3 gunTravel = ( referenceOrigin - firstPersonViewOrigin ) * toEye;
	idAngles gunSwing = ( referenceAxis.OrthoNormalize() * toEye ).ToAngles();
	gunSwing.Normalize180();

	idVec3 hand = guard.grip + stow.grip;
	hand.x += 1.5f * brace;
	idVec3 movement( -1.66f * kick - 0.32f * shot, 1.1f * follow - 0.52f * side, -1.4f * follow - 0.43f * kick );
	idVec3 rotation = guard.tilt + stow.tilt;
	if ( physicsObj.HasGroundContacts() && !physicsObj.OnLadder() && !physicsObj.IsCrouching() ) {
		const float stride = ( bobCycle & 128 ) ? -bobfracsin : bobfracsin;
		const float motion = idMath::ClampFloat( 0.0f, 1.0f, xyspeed / Max( 1.0f, pm_walkspeed.GetFloat() ) ) *
		                     ( 0.55f + 0.65f * bobFrac ) * (1.0f - 0.85f * brace) * (1.0f - travel);
		movement += idVec3( -0.27f * bobfracsin, 0.44f * stride, 0.52f * bobfracsin ) * motion;
		rotation += idVec3( 0.95f * bobfracsin, 0.65f * stride, 1.50f * stride ) * motion;
	}
	if ( spawnArgs.GetInt("reprisal_execution") && spawnArgs.FindKey(gloryStyle) ) {
		const float age=gameLocal.time-meleeStartTime;
		const float clear=PoseEase(age/154.f)*(1.f-PoseEase((age-693)/(STOMP_END-693.f)));
		movement+=idVec3(-2,6,-6)*clear;
		rotation.y+=17.f*clear;
	}
	if ( currentWeapon==FIRE_AXE_SLOT && gun->AxeSwingActive() ) {
		const MeleePoseKey clear=AxeShieldPose(spawnArgs,gameLocal.time);
		movement+=clear.grip*(1.f-brace);
		rotation+=clear.tilt*(1.f-brace);
	}
	float lock = 0.0f;
	if ( ShieldBashActive() ) {
		const MeleePoseKey pose = BashPose( spawnArgs, gameLocal.time - meleeStartTime );
		lock = PoseEase( pose.phase / POWER_IMPACT ) * (1.0f - PoseEase( (pose.phase - POWER_RELEASE) / 250.0f ));
		movement = movement * (1.0f - .85f * lock) + pose.grip;
		rotation += pose.tilt;
	}
	if ( shieldGuard && spawnArgs.FindKey("reprisal_ram_start") ) {
		const float age=gameLocal.time-spawnArgs.GetInt("reprisal_ram_start");
		const float tuck=KickCameraPulse(age,0,58,158);
		const float drive=KickCameraPulse(age,42,184,680);
		movement+=idVec3(-.9f*tuck+2.4f*drive,-.48f*drive,-.85f*tuck+.45f*drive);
		rotation+=idVec3(3.2f*tuck-4.1f*drive,3.8f*drive,-3.3f*drive);
	}
	float strikeBlend = 0.f;
	const int rebound=gameLocal.time-spawnArgs.GetInt("reprisal_pounce_at","-1000");
	if ( rebound>=0 && rebound<690 && !ShieldBashActive() && !spawnArgs.GetBool(gloryShield) ) {
		const float catchArm=KickCameraPulse(rebound,0,45,128);
		const float throwArm=KickCameraPulse(rebound,48,152,352);
		const float settle=KickCameraPulse(rebound,213,330,487);
		const float dip=KickCameraPulse(rebound,200,419,690);
		movement+=idVec3(1.f,.8f,-2.1f)*dip;
		movement+=idVec3(-2.2f*catchArm+7.6f*throwArm-.65f*settle,1.3f*catchArm-.6f*throwArm,-1.7f*catchArm+.45f*throwArm);
		rotation+=idVec3(6*catchArm-4*throwArm,4*catchArm-2*throwArm,-7*catchArm+4*throwArm-1.6f*settle);
	}
	if ( spawnArgs.FindKey("reprisal_pin_target") ) {
		idEntityPtr<idAI> target;
		target.SetSpawnId(spawnArgs.GetInt("reprisal_pin_target"));
		if ( idAI *actor=target.GetEntity() ) {
			const float press=PoseEase((gameLocal.time-actor->spawnArgs.GetInt("reprisal_daze_start")-60.f)/190.f)*
				PoseEase((actor->spawnArgs.GetInt("reprisal_daze_end")-gameLocal.time)/250.f);
			strikeBlend=press;
			hand+=(idVec3(22,3,-10)-hand)*press;
			movement*=1.f-press;
			rotation+=(idVec3(-3,98,1)-rotation)*press;
			lock=Max(lock,press);
		}
	}
	if ( spawnArgs.GetBool(gloryShield) ) {
		float weight;
		const MeleePoseKey arc = GloryShieldPose(spawnArgs,gameLocal.time-meleeStartTime,weight);
		strikeBlend=Max(strikeBlend,weight);
		lock = weight;
		hand += (arc.grip-hand)*lock;
		rotation += (arc.tilt-rotation)*lock;
		movement *= 1.f-lock;
		lock = strikeBlend;
	}
	const float thrown = (1.f - lock) * (1.f - travel);
	hand += recoil.grip * thrown;
	rotation += recoil.tilt * thrown;
	const idAngles tilt( rotation.x - 1.6f * side, rotation.y + 6.6f * side,
	                     rotation.z + 4.5f * follow - 5.0f * high + 1.15f * shot );

	// Pivot the shield and arm together about the hand on the rear handle.
	const float followPistol = (0.72f - 0.48f * brace) * (1.0f - lock);
	const idMat3 swing = ( gunSwing * followPistol ).ToMat3();
	const idMat3 axis = tilt.ToMat3() * swing;
	previousShieldOrigin = shieldOrigin;
	previousShieldOrientation = shieldOrientation;
	shieldOrigin = hand * swing + gunTravel * followPistol - SHIELD_GRIP * axis;
	if ( brace > 0.0f ) {
		// Center the viewport on the eye line as the shield rises.
		const idVec3 glass = shieldOrigin + SHIELD_VIEWPORT * axis;
		const float align = brace * ( 1.0f - PoseEase( travel ) ) * (1.f - strikeBlend);
		shieldOrigin.y -= glass.y * align;
		shieldOrigin.z -= glass.z * align;
	}
	shieldOrigin += movement * swing;
	shieldOrientation = axis.ToQuat();
	if( !continuous )
	{
		previousShieldOrigin = shieldOrigin;
		previousShieldOrientation = shieldOrientation;
	}
	shieldPoseFrame = gameLocal.framenum;
}

void idPlayer::AddShieldImpact( const idVec3 &ray, float force, const idVec3 &color, const idVec3 *contact, bool ballistic )
{
	shieldImpact_t &impact = shieldImpacts[nextShieldImpact];
	idRandom random( ( gameLocal.time & 0x7fff ) ^ ( (nextShieldImpact + 1) * 3491 ) );
	nextShieldImpact = (nextShieldImpact + 1) % MAX_SHIELD_IMPACTS;

	// The projectile collides with the actor capsule, which is wider and taller
	// than the first-person plate. Project its path to the guard plane and map
	// the offset from the eye ray into the visible portion of the shield.
	idVec3 strike = ray * 14.0f;
	if ( contact ) {
		const idVec3 bodyHit = ( *contact - firstPersonViewOrigin ) * firstPersonViewAxis.Transpose();
		strike.y += ( bodyHit.y - ray.y * bodyHit.x ) * 0.57f;
		strike.z += ( bodyHit.z - ray.z * bodyHit.x ) * 0.38f;
	}
	const float x = idMath::ClampFloat( -9.0f, 9.0f, strike.y + 0.32f * random.CRandomFloat() );
	const float z = idMath::ClampFloat( 19.5f, 37.8f, 29.9f + strike.z + 0.30f * random.CRandomFloat() );
	// The clear aperture ends inside the raised gasket. Both the metalwork and the
	// outer laminate curve toward the bearer at the sides of the shield mesh.
	const bool glass = idMath::Fabs( x ) < 6.1f && z > 28.95f && z < 34.15f;
	const float slope = 0.052f * x;
	idVec3 normal( slope, -1.0f, 0.0f );
	normal.Normalize();
	const idVec3 tangent( -normal.y, normal.x, 0.0f );
	// Leave room for the contact flash and the initial width of the spark trails.
	impact.contact = idVec3( x, 0.026f * x * x - ( glass ? 0.63f : 2.10f ), z ) + normal * 1.35f;
	const float side = idMath::Fabs( x ) < 1.0f ? random.CRandomFloat() : ( x > 0.0f ? 1.0f : -1.0f );
	const bool belowVisor = z < 28.55f;
	impact.spray = normal + tangent * ( side * ( belowVisor ? 0.35f : 0.54f ) );
	impact.spray.z = belowVisor ? 0.72f : 0.38f;
	impact.spray.Normalize();
	impact.time = gameLocal.time;
	impact.force = force;
	impact.ballistic = ballistic;
	if ( ballistic && FullBallistics() ) {
		const bool low=z<27;
		const float across=low?-.34f:glass?.97f:.57f;
		impact.spray=normal+tangent*(side*across);
		impact.spray.z=low?1.42f:belowVisor?.87f:glass?.38f:.21f;
		impact.spray.Normalize();
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Field shield stopped round on %s at %s\n",glass?"glass":"rim",impact.contact.ToString(1));
	}
	impact.color = color;
	impact.diversity = random.RandomFloat();
	SendCoopShield( &impact );
}

// A blow against the plate, or without one the discharge of its coil.
void idPlayer::SendCoopShield( const shieldImpact_t *impact ) {
	if ( !CoopScenery::Host() ) return;
	idBitMsg msg;
	byte buffer[MAX_EVENT_PARAM_SIZE];
	msg.Init( buffer, sizeof( buffer ) );
	msg.WriteBits( !impact, 1 );
	if ( impact ) {
		for ( int i = 0; i < 3; ++i ) msg.WriteFloat( impact->contact[i] );
		for ( int i = 0; i < 3; ++i ) msg.WriteFloat( impact->spray[i] );
		for ( int i = 0; i < 3; ++i ) msg.WriteFloat( impact->color[i] );
		msg.WriteFloat( impact->force );
		msg.WriteBits( impact->ballistic, 1 );
		msg.WriteBits( shieldFireFlashUntil > gameLocal.time, 1 );
	}
	ServerSendEvent( EVENT_COOP_SHIELD, &msg, false, -1 );
}

void idPlayer::PresentPartnerShield() {
	renderView_t outside = {};
	outside.viewID = -1;
	PresentSecurityShield( outside );
}

idPlayer::shieldHit_t idPlayer::AbsorbShieldHit( const idVec3 &towardSource, int &damage, float force, const idDict *projectile, const idVec3 *contact, bool perfect, bool ballistic, bool melee, bool cyber, bool debris )
{
	const bool frontalMelee = melee && !cyber;
	if ( !GuardingWithShield() || !CheckShieldStamina() || !CanDisplayShield() || (!renderView && !frontalMelee && !debris) ) return SHIELD_MISS;
	const idMat3 guardAxis = (frontalMelee || cyber) ?
		idAngles( 0, viewAngles.yaw, 0 ).ToMat3() * physicsObj.GetGravityAxis() : firstPersonViewAxis;
	idVec3 local = towardSource * guardAxis.Transpose();
	if ( local.x <= 0.0f ) return SHIELD_MISS;
	if ( frontalMelee ) {
		// The raised plate covers the front 90 degrees. Camera pitch, view kick and
		// zoom do not move a close attacker from the front to the side of the shield.
		if ( idMath::Fabs( local.y ) > local.x ) return SHIELD_MISS;
		local.z = idMath::ClampFloat( -0.65f * local.x, 0.65f * local.x, local.z );
	} else if ( !debris ) {
		// Preserve the final boss's vertical allowance and the projectile/splash view cone.
		if ( cyber ) local.z = idMath::ClampFloat( -0.22f, 0.22f, local.z / Max( 0.001f, local.x ) ) * local.x;
		if ( idMath::Fabs( local.y ) > local.x * idMath::Tan( DEG2RAD( renderView->fov_x * 0.5f ) ) ||
		     idMath::Fabs( local.z ) > local.x * idMath::Tan( DEG2RAD( renderView->fov_y * 0.5f ) ) ) return SHIELD_MISS;
	}

	// Stamina regenerates fractionally. Only whole absorbed damage points
	// protect health, but breaking the guard exhausts the remaining fraction.
	const int incoming = damage;
	const float cost = debris ? Min(float(incoming),StaminaCapacity()*.2f) : float(incoming);
	const float spent = Min( stamina, cost );
	stamina -= spent;
	// Even a final sliver of stamina catches one frontal boss impact. The hit
	// still spends the reserve and breaks an empty guard before the next missile.
	damage = cyber || debris ? 0 : damage - static_cast<int>( spent );
	perfect = perfect && damage == 0;
	if ( g_debugDamage.GetBool() ) {
		gameLocal.Printf( "shield incoming:%d spent:%.2f stamina:%.2f remaining:%d\n", incoming, spent, stamina, damage );
	}

	idVec3 color = SHIELD_SPARK_METAL;
	const char *sound = melee ? "remake_shield_melee" : "remake_shield_thud";
	if ( perfect ) {
		force = 1.85f;
		if ( projectile ) {
			color.Set( 1.0f, 0.32f, 0.045f );
			sound = projectile->GetString( "snd_parry", "remake_shield_fireball_parry" );
			shieldFireFlashUntil = gameLocal.time + SHIELD_FIRE_FLASH_MS;
		} else {
			color.Set( 0.64f, 0.88f, 1.0f );
			sound = "remake_shield_counter";
		}
	} else if ( projectile && projectile->GetFloat( "light_radius" ) > 0.0f ) {
		// Use the projectile's own glow, so Imp fire and Hell Knight plasma retain their colors.
		const idVec3 light = projectile->GetVector( "light_color", "1 0.7 0.35" );
		const float peak = Max( light.x, Max( light.y, light.z ) );
		if ( peak > 0.0f ) color = idVec3( 0.28f, 0.28f, 0.28f ) + light * (0.72f / peak);
		force = 1.55f;
		sound = "remake_shield_energy";
	} else if ( projectile || ballistic ) {
		sound = "remake_shield_round";
	}
	AddShieldImpact( local / local.x, force, color, contact, ballistic && !perfect && spent >= 1.0f );
	shieldLastImpact = gameLocal.time;
	spawnArgs.SetInt( "shield_last_impact", shieldLastImpact );
	// Keep the confirmation ring audible through the next regular impact in a burst.
	StartSoundShader( declManager->FindSound( sound ), perfect ? SND_CHANNEL_SHIELD_PARRY : SND_CHANNEL_SHIELD, 0, CoopScenery::Host(), NULL );
	if ( melee && damage < incoming && HasWeaponModule(SHIELD_COIL_OWNER) ) {
		StartSoundShader( declManager->FindSound( "reprisal_shield_coil_contact" ), SND_CHANNEL_ANY, 0, CoopScenery::Host(), NULL );
	}
	if ( !CheckShieldStamina() && spent > 0.f && !gameLocal.isMultiplayer ) {
		handling.broken = gameLocal.time;
		handling.breakSide = idMath::ClampFloat( -1.f, 1.f, local.y / Max( .001f, local.x ) );
	}
	return damage ? SHIELD_PARTIAL : SHIELD_ABSORB;
}

static void SubmitHeldModel( renderEntity_t& model, int& handle )
{
	// Nearby world impacts can overlap both equipment views. The shield handles actual blocked hits separately.
	model.entityNum = RENDER_ENTITY_DECORATION;
	if( handle == -1 )
	{
		handle = gameRenderWorld->AddEntityDef( &model );
	}
	else
	{
		gameRenderWorld->UpdateEntityDef( handle, &model );
	}
}

static float KickRamp( float time, float begin, float end );
// The can, cup or bar in the hand of another marine. The first person rig is never drawn for him.
void idPlayer::PresentPartnerCan()
{
	const float clock = float( gameLocal.time - fixtureStart );
	const int refresh = spawnArgs.GetInt( "rp_refresh" );
	const renderEntity_t &body = *GetRenderEntity();
	const jointHandle_t hand = body.hModel ? body.hModel->GetJointHandle( "Lhand" ) : INVALID_JOINT;
	idVec3 origin;
	idMat3 axis;
	const idJointMat *joints = CoopPresentation::Shown( *this, origin, axis );
	if ( fixtureKind != -Station::Can || health <= 0 || spectating || IsHidden() || !joints || hand == INVALID_JOINT ||
	     clock < 120.0f || clock >= ( refresh == Station::Giving ? 1318.0f : refresh == Station::Soda ? 2742.0f : 2790.0f ) ) {
		FreeHeldModelHandle( drinkModelHandle );
		return;
	}
	const int left = refresh == Station::Java ? spawnArgs.GetInt( "rp_coffee_left", "3" ) : 3;
	const char *const cups[] = { "mocha0", "mocha1", "mocha2", "mocha" };
	const char *cup = cups[idMath::ClampInt( 0, 3, left )];
	const int offer = refresh == Station::Giving ? spawnArgs.GetInt( "rp_gift" ) : 0;
	const bool candy = refresh == Station::Chocolate;
	const char *prop = offer == Station::Chocolate ? "idbar" : offer == Station::Java ? "mocha" : refresh == Station::Java ? cup :
		candy ? ( clock < 892 ? "idbar" : "bite" ) : refresh == Station::Soda && clock >= 2410 ? "dent2" : refresh == Station::Soda && clock >= 2335 ? "dent1" : "drink";
	renderEntity_t can = {};
	const float lift = candy ? 0.0f : KickRamp( clock, 438, 1440 ) * ( 1 - KickRamp( clock, 2103, 2560 ) );
	const idVec3 wrist = joints[hand].ToVec3();
	idVec3 grip = joints[hand].ToMat3()[0];
	const jointHandle_t forearm = body.hModel->GetJointHandle( "Lloarm" );
	if ( forearm != INVALID_JOINT ) { grip = wrist - joints[forearm].ToVec3(); grip.Normalize(); }
	can.axis = idAngles( -52.0f * lift, 0, 0 ).ToMat3() * axis;
	// The fist of the body closes further than the articulated hand. Let the can stand out of it, on the palm side.
	const float size = candy || offer == Station::Chocolate ? 1.05f : 1.2f;
	can.axis *= size;
	can.origin = origin + ( wrist + grip * 4.6f + idVec3( 0.8f, -0.6f, 1.2f ) ) * axis;
	can.hModel = renderModelManager->FindModel( Station::Prop( prop ) );
	for ( int i = 0; i < 4; ++i ) can.shaderParms[i] = 1.0f;
	can.bounds = can.hModel->Bounds( &can );
	can.origin -= can.bounds.GetCenter() * can.axis;
	SubmitHeldModel( can, drinkModelHandle );
}

void idPlayer::ClearQuickGrenade()
{
	// Interrupting the offhand pose after release must not make another grenade ready early.
	if ( quickThrown && quickStart >= 0 && gameLocal.time < quickStart + QUICK_END_MS ) {
		spawnArgs.SetInt( QUICK_READY_TIME, quickStart + QUICK_END_MS );
	}
	quickStart = -1;
	quickThrown = false;
	spawnArgs.Delete( "quick_throw_start" );
	spawnArgs.Delete( "quick_grenade_thrown" );
	FreeHeldModelHandle( quickHandHandle );
}

void idPlayer::LaunchQuickGrenade( bool drop )
{
	// Mark the transfer before any damage events. A save on either side charges exactly one round.
	quickThrown = true;
	spawnArgs.SetBool( "quick_grenade_thrown", true );
	if ( !quickProjectileDef || !inventory.HasAmmo( quickAmmo, 1 ) ) return;

	idEntity *entity = NULL;
	if ( !gameLocal.SpawnEntityDef( *quickProjectileDef, &entity ) || !entity || !entity->IsType( idProjectile::Type ) ) {
		if ( entity ) entity->PostEventMS( &EV_Remove, 0 );
		return;
	}
	idProjectile *grenade = static_cast<idProjectile *>( entity );
	inventory.UseAmmo( quickAmmo, 1 );

	idVec3 eye;
	idMat3 view;
	GetViewPos( eye, view );
	const int elapsed = drop ? idMath::ClampInt( 0, QUICK_LAUNCH_MS, gameLocal.time - quickStart ) : QUICK_LAUNCH_MS;
	idVec3 handOffset, jointOffset;
	idMat3 handAxis, jointAxis;
	QuickThrowPose( elapsed, handOffset, handAxis );
	idVec3 release( 19.0f, 5.0f, -5.0f );
	const jointHandle_t grenadeJoint = quickAnimator.GetJointHandle( "nadebody" );
	if ( grenadeJoint != INVALID_JOINT && quickAnimator.GetJointTransform( grenadeJoint, QuickThrowSample( elapsed ), jointOffset, jointAxis ) ) {
		// Centre of the mirrored grenade shell in its own joint space.
		release = handOffset + (jointOffset + idVec3( 0, 0.42f, -0.03f ) * jointAxis) * handAxis;
	}
	const idVec3 fromHand = eye + release * view;
	const idVec3 dir = view[0];
	grenade->Create( this, eye, dir );
	// Sweep the full grenade from inside the player so it cannot be thrown through a thin wall.
	trace_t tr;
	gameLocal.clip.Translation( tr, physicsObj.GetAbsBounds().GetCenter(), fromHand,
		grenade->GetPhysics()->GetClipModel(), grenade->GetPhysics()->GetAxis(), MASK_SHOT_RENDERMODEL, this );
	// No elapsed fuse time at release. The uncharged throw uses the bouncing grenade rules.
	grenade->Launch( tr.endpos, dir, physicsObj.GetPushedLinearVelocity(), 0.0f,
		drop ? 0.0f : HANDGRENADE_BASE_POWER, 1.0f );
	AddProjectilesFired( 1 );
	gameLocal.AlertAI( this );
}

bool idPlayer::QuickGrenadeBlocked() const
{
	const idWeapon *gun = weapon.GetEntity();
	// The left hand stays occupied until the stow animation finishes.
	// DualWielding() alone becomes false as soon as the animation starts.
	return !gun || dualSlot >= 0 || shieldReloadSlot >= 0 || gun->ReloadUsesOffhand() ||
	       HasSecurityShieldEquipped() || shieldHolster < 1.0f || SoulCubeOffhandSelected();
}

void idPlayer::StartQuickGrenade()
{
	if ( quickStart >= 0 || gameLocal.time < spawnArgs.GetInt( QUICK_READY_TIME ) || QuickGrenadeBlocked() || !CanMelee() || focusGUIent || !quickProjectileDef ||
		 quickGrenadeSlot < 0 || !( inventory.weapons & ( 1 << quickGrenadeSlot ) ) ||
		 currentWeapon < 0 || currentWeapon == weapon_pda || gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ||
		 !inventory.HasAmmo( quickAmmo, 1 ) || gameLocal.time < meleeEndTime ) return;
	idWeapon *gun = weapon.GetEntity();
	if ( gun->IsHidden() || gun->HasPreparedProjectile() ) return;

	gun->CancelInspection();
	StopFiring();
	quickStart = gameLocal.time;
	spawnArgs.SetInt( "quick_throw_start", quickStart );
	StartSoundShader( quickPrimeSound, SND_CHANNEL_BODY2, 0, CoopScenery::Host(), NULL );
}

void idPlayer::UpdateQuickGrenade()
{
	if ( quickStart < 0 ) return;
	if ( gameLocal.isClient ) {
		// The server throws and pays for the grenade. Show the hand let go of it.
		quickThrown = gameLocal.time - quickStart >= QUICK_LAUNCH_MS;
		return;
	}
	// A reload can also start automatically after the press, or be restored from an older save.
	if ( QuickGrenadeBlocked() ) {
		ClearQuickGrenade();
		return;
	}
	if ( !CanMelee() ) {
		if ( health <= 0 && !quickThrown ) LaunchQuickGrenade( true );
		ClearQuickGrenade();
		return;
	}
	const int elapsed = gameLocal.time - quickStart;
	if ( !quickThrown && elapsed >= QUICK_LAUNCH_MS ) LaunchQuickGrenade( false );
	if ( elapsed >= QUICK_END_MS ) ClearQuickGrenade();
}

// The pose is sampled in model space so the gameplay muzzle and the rendered
// palm agree, including during a raise and on the returning frame.


static float SoulCubeReloadHolster( const idDict &args, int now ) {
	const int start = args.GetInt( "reprisal_soulcube_reload_start", "-10000" );
	const int end = args.GetInt( "reprisal_soulcube_reload_end", "-10000" );
	return start >= 0 && start > end ? PoseEase( ( now - start ) / float( SOULCUBE_HOLSTER_MS ) ) : 0.0f;
}

bool idPlayer::SoulCubeHandClearForShotgun() const {
	if ( !SoulCubeOffhandSelected() ) return gameLocal.time >= spawnArgs.GetInt( SOULCUBE_STOW_END, "-1" );
	if ( soulCubeProjectile.GetEntity() ) return gameLocal.time - spawnArgs.GetInt( "reprisal_soulcube_last_cast", "-10000" ) >= 300;
	return SoulCubeReloadHolster( spawnArgs, gameLocal.time ) >= 1.0f;
}

float idPlayer::SoulCubeHandOccupancy( int now ) const {
	if ( !SupportsOffhandItem( currentWeapon ) ) return 0.0f;
	// The primary cannot reclaim the support hand between two offhand items.
	if ( spawnArgs.GetBool( OFFHAND_EXCHANGE ) && ( SoulCubeOffhandSelected() || ( !shieldStowed && SupportsShield( idealWeapon ) ) ) &&
	     CanMelee() && !soulCubeProjectile.GetEntity() && weapon.GetEntity() &&
	     !weapon.GetEntity()->ReloadUsesOffhand() && !weapon.GetEntity()->IsInspecting() ) return 1.0f;
	const float stow = SoulCubeStowFraction( now );
	if ( stow >= 1.0f || !CanMelee() ) return 0.0f;
	float occupied;
	if ( soulCubeProjectile.GetEntity() ) {
		const int release = spawnArgs.GetInt( "reprisal_soulcube_last_cast", "-10000" );
		occupied = 1.0f - PoseEase( ( now - release - 120 ) / 180.0f );
	} else {
		occupied = PoseEase( SoulCubeDrawAge( spawnArgs, now ) / 105.0f );
	}
	// Keep the foregrip clear until the retreating hand has passed below it.
	return occupied * ( 1.0f - SoulCubeReloadHolster( spawnArgs, now ) ) * ( 1.0f - PoseEase( ( stow - 0.48f ) / 0.52f ) );
}

// Offset the visible primary and its muzzle effects together. The shield tracks the unshifted wrist.
idVec3 idPlayer::RightHandViewOffset( int now, float &yaw ) const {
	yaw = 0.0f;
	idVec3 offset = vec3_origin;
	if ( shieldRaise > 0.0f && dualSlot < 0 && SupportsShield( currentWeapon ) ) {
		const float brace = PoseEase( shieldRaise );
		// Bring the grip in against the shoulder and turn the sights back toward the viewport.
		if ( currentWeapon==FIRE_AXE_SLOT && !idStr::Icmp(spawnArgs.GetString("def_weapon14"),"weapon_fireaxe") )
			return idVec3(1.4f,-.5f,-.7f)*brace;
		const idVec3 tuck( -1.9f, -1.7f, 0.20f );
		offset = tuck * brace;
		idWeapon *gun = weapon.GetEntity();
		if ( gun ) {
			const bool pistol = currentWeapon == shieldPistolSlot;
			const bool smg = !pistol && !idStr::Icmp( spawnArgs.GetString( va("def_weapon%d", currentWeapon) ), "weapon_machinegun" );
			const bool rifle = currentWeapon==REAPER_SLOT && !idStr::Icmp(spawnArgs.GetString("def_weapon15"),"weapon_reaper");
			const float cant = rifle ? 12.0f : pistol ? (gun->spawnArgs.GetBool("remakeAnimatedView") ? 19.0f : 13.0f) : (smg ? 19.0f : 15.0f);
			yaw = (ShieldShotgun(currentWeapon) ? 4.0f : cant) * brace;
			idAnimator *rig = gun->GetAnimator();
			idVec3 contact;
			idMat3 jointAxis;
			const jointHandle_t joint = rig->GetJointHandle( rifle ? "Bod" : pistol ? "eject" : smg ? "Ext" : "newgui" );
			const bool anchored = pistol ? gun->ShieldPistolAnchor(joint,contact) :
				joint!=INVALID_JOINT && rig->GetJointTransform(joint,gameLocal.time,contact,jointAxis);
			if ( anchored ) {
				// Align the resting pistol and leave long gun readouts outside the rail.
				if ( smg ) contact += idVec3( -4.606f, 3.094f, 0.060f ) * jointAxis;
				// Brace the left face of the receiver, below the Reaper's raised sight.
				if ( rifle ) contact += idVec3( 1.55f, 0.f, 3.8f ) * jointAxis;
				const renderEntity_t *model = gun->GetRenderEntity();
				const idMat3 toEye = firstPersonViewAxis.Transpose();
				const idVec3 center = (model->origin-firstPersonViewOrigin)*toEye + offset +
				                      contact*model->axis*toEye*idAngles(0,yaw,0).ToMat3();
				const idVec3 rail = shieldOrigin + SHIELD_RIGHT_RAIL * shieldOrientation.ToMat3();
				const float edge = idMath::ClampFloat( -0.875f, -0.80f, rail.y / Max(1.0f,rail.x) );
				const float depth = Max( center.x, rifle ? 12.35f : pistol ? 13.0f : smg ? 17.5f : 15.5f );
				const float side = edge*depth - (rifle ? 1.15f : pistol ? 0.45f : smg ? 1.40f : 1.20f);
				offset.x += brace * (depth-center.x);
				offset.y += brace * (idMath::ClampFloat(side-0.09f, side+0.09f, center.y)-center.y);
				offset.z += brace * (idMath::ClampFloat(-0.41f*depth, -0.28f*depth, center.z)-center.z);
				// Keep the long handguard below the glass as the muzzle turns in.
				if ( rifle ) offset.z -= 3.85f * brace;
			}
		}
	}
	if ( now < meleeEndTime && spawnArgs.GetBool( "reprisal_bash" ) ) {
		const float t = BashTime( spawnArgs, now - meleeStartTime );
		const float retreat = PoseEase( t / 170.0f ) * (1.0f - PoseEase( (t - POWER_RELEASE) / 350.0f ));
		offset += idVec3( -2.35f, -1.7f, -2.1f ) * retreat;
		yaw += 6.0f * retreat;
	}
	const float stow = SoulCubeStowFraction( now );
	if ( stow >= 1.0f || !CanMelee() ) return offset;
	float raised = PoseEase( SoulCubeDrawAge( spawnArgs, now ) / float( SOULCUBE_DRAW_MS ) );
	if ( soulCubeProjectile.GetEntity() ) {
		const int release = spawnArgs.GetInt( "reprisal_soulcube_last_cast", "-10000" );
		raised *= 1.0f - PoseEase( ( now - release - 125 ) / 175.0f );
	}
	offset.y -= 2.25f * raised * ( 1.0f - PoseEase( stow ) ) * ( 1.0f - SoulCubeReloadHolster( spawnArgs, now ) );
	return offset;
}

int idPlayer::SampleSoulCubeView( int now, bool casting ) const {
	if ( !soulCubeViewAnimator.ModelHandle() ) {
		if ( !soulCubeViewAnimator.SetModel( "reprisal_soulcube_offhand" ) ) return -1;
		const idDict *cube = gameLocal.FindEntityDefDict( "weapon_soulcube", false );
		if ( !cube ) return -1;
		soulCubeViewAmmo = idWeapon::GetAmmoNumForName( cube->GetString( "ammoType" ) );
		soulCubeViewCost = cube->GetInt( "ammoRequired" );
	}
	const int age = SoulCubeDrawAge( spawnArgs, now );
	const bool raised = age >= SOULCUBE_DRAW_MS;
	const int charges = inventory.ammo[soulCubeViewAmmo];
	const char *clip = casting ? "cast" : !raised ? "draw" :
		( charges < 0 || charges >= soulCubeViewCost ? "charged" : "idle" );
	const int anim = soulCubeViewAnimator.GetAnim( clip );
	if ( !anim ) return -1;
	const int duration = Max( 1, soulCubeViewAnimator.AnimLength( anim ) );
	int sample;
	if ( casting ) {
		const int release = spawnArgs.GetInt( "reprisal_soulcube_last_cast", "-10000" );
		sample = idMath::ClampInt( 0, duration - 1, ( now - release ) * duration / 285 );
	} else if ( !raised ) {
		sample = age * duration / SOULCUBE_DRAW_MS;
	} else {
		sample = ( age - SOULCUBE_DRAW_MS ) % duration;
	}
	if ( soulCubeViewAnim != anim ) {
		soulCubeViewAnimator.CycleAnim( ANIMCHANNEL_ALL, anim, 0, 0 );
		soulCubeViewAnim = anim;
	}
	soulCubeViewAnimator.CreateFrame( sample, true );
	return sample;
}

// First roll the wrist inward, then carry the cube down past the left hip.
// Apply the same transform to the missile origin if the player fires midway
// through reversing a holster.
static void SoulCubeStowPose( float travel, idVec3 &offset, idMat3 &axis ) {
	const float tuck = PoseEase( travel );
	const float arc = 4.0f * tuck * ( 1.0f - tuck );
	const idVec3 pivot( 9.0f, 9.0f, -10.0f );
	axis = idAngles( 14.0f * tuck - 3.0f * arc, 8.0f * tuck, -17.0f * tuck - 7.0f * arc ).ToMat3();
	offset = pivot - pivot * axis + idVec3( -6.0f * tuck, 5.0f * tuck, -23.0f * tuck + 1.1f * arc );
}

idVec3 idPlayer::SoulCubeLaunchOrigin() const {
	idVec3 eye;
	idMat3 axis;
	GetViewPos( eye, axis );
	idVec3 center( 16.4f, 8.0f, -7.0f );
	const int sample = SampleSoulCubeView( gameLocal.time, false );
	if ( sample >= 0 ) {
		const jointHandle_t cube = soulCubeViewAnimator.GetJointHandle( "blah" );
		idMat3 rotation;
		if ( cube != INVALID_JOINT ) soulCubeViewAnimator.GetJointTransform( cube, sample, center, rotation );
	}
	const float stow = SoulCubeStowFraction( gameLocal.time );
	if ( stow > 0.0f ) {
		idVec3 offset;
		idMat3 tilt;
		SoulCubeStowPose( stow, offset, tilt );
		center = center * tilt + offset;
	}
	return eye + center * axis;
}

void idPlayer::PresentWorldSoulCube( int sample, int now, float stow ) {
	const jointHandle_t left = animator.GetJointHandle( "Lhand" );
	idVec3 wrist, center;
	idMat3 jointAxis;
	if ( sample < 0 || stow >= 1.0f || SoulCubeReloadHolster( spawnArgs, now ) >= 1.0f || IsHidden() ||
	     !CanMelee() || soulCubeProjectile.GetEntity() || left == INVALID_JOINT ||
	     !GetJointWorldTransform( left, gameLocal.time, wrist, jointAxis ) ||
	     !soulCubeViewAnimator.GetJointTransform( soulCubeViewAnimator.GetJointHandle("blah"), sample, center, jointAxis ) ) {
		FreeHeldModelHandle( soulCubeWorldHandle );
		return;
	}
	// Share the actual cube animation (including its charged blades) with
	// the viewmodel. The marine's own left arm supplies the reflected hand.
	renderEntity_t cube = {};
	cube.hModel = soulCubeViewAnimator.ModelHandle();
	soulCubeViewAnimator.GetJoints( &cube.numJoints, &cube.joints );
	soulCubeViewAnimator.GetBounds( sample, cube.bounds );
	cube.customSkin = declManager->FindSkin( "reprisal_soulcube_world" );
	// The viewmodel presents the engraved face toward its camera. Turn it
	// outward in the marine's palm when seen from across the room.
	cube.axis = idAngles( 0, 180, 0 ).ToMat3() * renderEntity.axis;
	cube.origin = wrist + idVec3( 2.4f, 0.6f, 6.2f ) * cube.axis - center * cube.axis;
	cube.suppressSurfaceInViewID = cube.suppressShadowInViewID = entityNumber + 1;
	for ( int i = 0; i < 4; ++i ) cube.shaderParms[i] = 1.0f;
	const int souls = inventory.ammo[soulCubeViewAmmo];
	cube.shaderParms[7] = souls < 0 ? soulCubeViewCost : souls;
	SubmitHeldModel( cube, soulCubeWorldHandle );
}

void idPlayer::PresentSoulCubeOffhand( const renderView_t &view ) {
	const int now = gameLocal.time - idMath::Ftoi( ( 1.0f - RemakeRenderFraction() ) * ( gameLocal.time - gameLocal.previousTime ) );
	const float stow = SoulCubeStowFraction( now );
	const bool casting = soulCubeProjectile.GetEntity() != NULL;
	const int sample = stow < 1.0f && CanMelee() ? SampleSoulCubeView( now, casting ) : -1;
	PresentWorldSoulCube( sample, now, stow );
	if ( stow >= 1.0f || view.viewID != entityNumber + 1 || pm_thirdPerson.GetBool() ||
	     !CanShowWeaponViewmodel() || !CanMelee() ) {
		FreeHeldModelHandle( soulCubeViewHandle );
		return;
	}
	const int age = now - spawnArgs.GetInt( "reprisal_soulcube_last_cast", "-10000" );
	const float holster = SoulCubeReloadHolster( spawnArgs, now );
	if ( sample < 0 || holster >= 1.0f || ( casting && age >= 300 ) ) {
		FreeHeldModelHandle( soulCubeViewHandle );
		return;
	}
	renderEntity_t hand = {};
	hand.hModel = soulCubeViewAnimator.ModelHandle();
	soulCubeViewAnimator.GetJoints( &hand.numJoints, &hand.joints );
	soulCubeViewAnimator.GetBounds( sample, hand.bounds );
	hand.origin = view.vieworg;
	hand.axis = view.viewaxis;
	if ( stow > 0.0f ) {
		idVec3 offset;
		idMat3 tilt;
		SoulCubeStowPose( stow, offset, tilt );
		hand.origin += offset * view.viewaxis;
		hand.axis = tilt * view.viewaxis;
	}
	if ( holster > 0.0f ) {
		const idVec3 pivot( 15.0f, 8.0f, -7.0f );
		const idMat3 tilt = idAngles( 14.0f * holster, 0.0f, -7.0f * holster ).ToMat3();
		hand.origin += ( pivot - pivot * tilt + idVec3( -2.0f, 2.0f, -15.0f ) * holster ) * view.viewaxis;
		hand.axis = tilt * hand.axis;
	}
	if ( casting ) {
		const float withdraw = PoseEase( ( age - 125 ) / 175.0f );
		hand.origin += idVec3( -2.0f, 1.6f, -11.0f ) * withdraw * view.viewaxis;
		hand.customSkin = declManager->FindSkin( "reprisal_soulcube_empty_hand" );
	}
	hand.allowSurfaceInViewID = entityNumber + 1;
	hand.weaponDepthHack = WEAPON_DEPTH_FOREGROUND;
	hand.handSkin = ArmourGloves();
	hand.noShadow = hand.noSelfShadow = true;
	for ( int i = 0; i < 4; ++i ) hand.shaderParms[i] = 1.0f;
	hand.origin+=idVec3(-2,4,-21)*(FreeHandBlend(spawnArgs,gameLocal.time-meleeStartTime)+FixtureDip(gameLocal.time))*view.viewaxis;
	SubmitHeldModel( hand, soulCubeViewHandle );
}

void idPlayer::PresentQuickGrenade( const renderView_t &view )
{
	if ( quickStart < 0 || view.viewID != entityNumber + 1 || pm_thirdPerson.GetBool() ||
		 !CanShowWeaponViewmodel() || !quickAnimator.ModelHandle() ) {
		FreeHeldModelHandle( quickHandHandle );
		return;
	}
	const int now = gameLocal.time - idMath::Ftoi( ( 1.0f - RemakeRenderFraction() ) * ( gameLocal.time - gameLocal.previousTime ) );
	const int elapsed = QuickThrowPoseTime( now - quickStart );
	const int sample = QuickThrowSample( elapsed );
	idVec3 handOffset;
	idMat3 handAxis;
	QuickThrowPose( elapsed, handOffset, handAxis );
	quickAnimator.CreateFrame( sample, false );
	renderEntity_t hand = {};
	hand.hModel = quickAnimator.ModelHandle();
	quickAnimator.GetJoints( &hand.numJoints, &hand.joints );
	quickAnimator.GetBounds( sample, hand.bounds );
	hand.origin = view.vieworg + handOffset * view.viewaxis;
	hand.axis = handAxis * view.viewaxis;
	hand.allowSurfaceInViewID = entityNumber + 1;
	hand.weaponDepthHack = WEAPON_DEPTH_FOREGROUND;
	hand.handSkin = ArmourGloves();
	hand.noShadow = hand.noSelfShadow = true;
	for ( int i = 0; i < 4; ++i ) hand.shaderParms[i] = 1.0f;
	const bool invisible = PowerUpActive( INVISIBILITY );
	hand.customSkin = declManager->FindSkin( quickThrown
		? ( invisible ? "skins/models/weapons/nonade_invis" : "skins/models/weapons/nonade" )
		: ( invisible ? "skins/models/weapons/nade_invis" : "skins/models/weapons/nade" ) );
	SubmitHeldModel( hand, quickHandHandle );
}

// Shared scratch for transient first-person poses. Never edit the animator's joints.
static void CopyViewJoints( renderEntity_t &gun, idJointMat *&scratch, int &capacity, int reserve=0 ) {
	if ( gun.joints == scratch ) return;
	if ( capacity < gun.numJoints+reserve ) {
		if ( scratch ) Mem_Free16( scratch );
		capacity = gun.numJoints+reserve;
		scratch = static_cast<idJointMat *>( Mem_Alloc16( sizeof( idJointMat ) * capacity ) );
	}
	memcpy( scratch, gun.joints, sizeof( idJointMat ) * gun.numJoints );
	gun.joints = scratch;
}

void idPlayer::PoseWeaponSupportHand( renderEntity_t &gun, const renderView_t &view, float leaveGrip )
{
	// Only the render copy lets go of the foregrip. The weapon's script joints and muzzle stay intact.
	if ( quickGunModel != gun.hModel ) {
		quickGunModel = gun.hModel;
		quickSupportJoints.Clear();
		const idMD5Joint *joints = gun.hModel->GetJoints();
		for ( int i = 0; joints && i < gun.numJoints; ++i ) {
			for ( const idMD5Joint *j = &joints[i]; j; j = j->parent ) {
				if ( j->name.Icmp( "Luparm" ) && j->name.Icmp( "Luparm1" ) && j->name.Icmp( "new_Luparm" ) &&
				     j->name.Icmp( "Lloarm" ) && j->name.Icmp( "Lloarm1" ) && j->name.Icmp( "new_Lloarm" ) ) continue;
				quickSupportJoints.Append( i );
				break;
			}
		}
	}
	if ( gun.joints && quickSupportJoints.Num() ) {
		CopyViewJoints(gun,quickGunJoints,quickGunCapacity);
		const idVec3 withdraw = idVec3( -6.0f, 5.0f, -22.0f ) * view.viewaxis * gun.axis.Transpose();
		for ( int i = 0; i < quickSupportJoints.Num(); ++i ) {
			idJointMat &joint = quickGunJoints[quickSupportJoints[i]];
			if ( leaveGrip >= 1.0f ) {
				joint.SetRotation( mat3_zero );
				joint.SetTranslation( vec3_origin );
			} else {
				joint.SetTranslation( joint.ToVec3() + withdraw * leaveGrip );
			}
		}
	}
}

void idPlayer::PoseQuickThrowWeapon( renderEntity_t &gun, const renderView_t &view, int poseTime )
{
	const int elapsed = QuickThrowPoseTime( poseTime - quickStart );
	const float leaveGrip = PoseEase( elapsed / 72.0f ) * (1.0f - PoseEase( (elapsed - (QUICK_POSE_END_MS - 98)) / 98.0f ));
	PoseWeaponSupportHand( gun, view, leaveGrip );
	const float tuck = PoseEase( elapsed / 145.0f ) * (1.0f - PoseEase( (elapsed - 360) / float(QUICK_POSE_END_MS - 360) ));
	const float counter = PoseEase( (elapsed - 208) / 102.0f ) * (1.0f - PoseEase( (elapsed - 315) / 144.0f ));
	const idMat3 turn = view.viewaxis.Transpose() * idAngles( 2.2f*tuck, -2.3f*tuck, 5.3f*tuck - 2.2f*counter ).ToMat3() * view.viewaxis;
	const idVec3 pivot = view.vieworg + idVec3( 5, -4, -6 ) * view.viewaxis;
	gun.origin = pivot + (gun.origin - pivot) * turn + idVec3( -1.2f*tuck, -1.6f*tuck, -1.4f*tuck + 0.4f*counter ) * view.viewaxis;
	gun.axis *= turn;
}

void idPlayer::ClearShieldImpacts()
{
	shieldFireFlashUntil = 0;
	for ( int i = 0; i < MAX_SHIELD_IMPACTS; ++i ) {
		shieldImpact_t &impact = shieldImpacts[i];
		FreeHeldModelHandle( impact.viewHandle );
		FreeHeldModelHandle( impact.worldHandle );
		impact.time = -1000;
	}
}

void idPlayer::PresentShieldImpacts( const idVec3 &worldOrigin, const idMat3 &worldAxis, const renderEntity_t *viewShield )
{
	for ( int i = 0; i < MAX_SHIELD_IMPACTS; ++i ) {
		shieldImpact_t &impact = shieldImpacts[i];
		if ( impact.time < 0 ) continue;
		const int age = gameLocal.time - impact.time;
		if ( age < 0 || age >= SHIELD_SPARK_LIFE_MS ) {
			FreeHeldModelHandle( impact.viewHandle );
			FreeHeldModelHandle( impact.worldHandle );
			impact.time = -1000;
			continue;
		}

		// First-person and reflected shields follow different hands. Place each
		// burst on its own presented plate throughout the short recoil animation.
		const idMat3 direction = impact.spray.ToMat3();
		const idMat3 localAxis( direction[1], direction[2], direction[0] );
		renderEntity_t sparks = {};
		// This replaces the old spark fan only for confirmed firearm blocks.
		// Its entire cone stays on the convex outer face in both presentations.
		const bool shower=impact.ballistic && FullBallistics();
		sparks.hModel = renderModelManager->FindModel( shower ? SHIELD_ROUND_MODEL : SHIELD_SPARK_MODEL );
		sparks.bounds = sparks.hModel->Bounds();
		sparks.noShadow = true;
		sparks.noSelfShadow = true;
		sparks.shaderParms[0] = impact.color.x;
		sparks.shaderParms[1] = impact.color.y;
		sparks.shaderParms[2] = impact.color.z;
		sparks.shaderParms[3] = 1.0f;
		sparks.shaderParms[SHADERPARM_TIMEOFFSET] = -MS2SEC( impact.time );
		sparks.shaderParms[SHADERPARM_DIVERSITY] = impact.diversity;
		sparks.origin = worldOrigin + ShieldShellPoint( impact.contact ) * worldAxis;
		sparks.axis = localAxis * worldAxis;
		sparks.suppressSurfaceInViewID = entityNumber + 1;
		SubmitHeldModel( sparks, impact.worldHandle );
		if ( viewShield ) {
			sparks.origin = viewShield->origin + ShieldShellPoint( impact.contact ) * viewShield->axis;
			sparks.axis = localAxis * viewShield->axis;
			sparks.suppressSurfaceInViewID = 0;
			sparks.allowSurfaceInViewID = viewShield->allowSurfaceInViewID;
			sparks.weaponDepthHack = viewShield->weaponDepthHack;
			SubmitHeldModel( sparks, impact.viewHandle );
		} else {
			FreeHeldModelHandle( impact.viewHandle );
		}
	}
}

void idPlayer::ApplyShieldVibration( float fraction, idVec3 &localOrigin, idMat3 &localAxis ) const {
	// Evaluate at presentation time so frames between physics ticks still follow the plate.
	const float interpolationLag = ( 1.0f - fraction ) * ( gameLocal.time - gameLocal.previousTime );
	float kick = 0.0f, twist = 0.0f, rim = 0.0f;
	for ( int i = 0; i < MAX_SHIELD_IMPACTS; ++i ) {
		const shieldImpact_t &impact = shieldImpacts[i];
		const float age = ( gameLocal.time - impact.time ) - interpolationLag;
		const float duration = impact.ballistic ? 225.0f : 300.0f;
		if ( impact.time < 0 || age <= 0.0f || age >= duration ) continue;

		const float remaining = 1.0f - age / duration;
		const float amplitude = impact.force * remaining * remaining;
		const float seconds = age * 0.001f;
		const float variation = 2.0f * impact.diversity - 1.0f;
		// Bullets ring the plate. A heavier block drives the grip back before the rim settles.
		const float recoilHz = impact.ballistic ? 13.5f : 5.5f;
		const float rimHz = impact.ballistic ? 19.0f : 9.0f;
		const float recoil = amplitude * idMath::Sin( idMath::TWO_PI * ( recoilHz + variation ) * seconds );
		const float ring = amplitude * idMath::Sin( idMath::TWO_PI * ( rimHz - 1.5f * variation ) * seconds );
		const float lateral = idMath::ClampFloat( -1.0f, 1.0f, impact.contact.x / 9.0f + 0.35f * variation );
		const float height = idMath::ClampFloat( 0.3f, 1.4f, ( impact.contact.z - SHIELD_GRIP.z ) / 9.0f );
		kick += recoil;
		twist += lateral * ( 0.60f * recoil + 0.78f * ring );
		rim += height * ring;
	}
	if ( kick == 0.0f && twist == 0.0f && rim == 0.0f ) return;

	// Overlapping impacts drive the same hand and plate. Limit the travel of the grip
	// and the twist of the rim even if a shotgun volley lands on one simulation tick.
	kick = idMath::ClampFloat( -1.4f, 1.4f, kick );
	twist = idMath::ClampFloat( -1.2f, 1.2f, twist );
	rim = idMath::ClampFloat( -1.3f, 1.3f, rim );
	const idVec3 hand = localOrigin + SHIELD_GRIP * localAxis;
	const idVec3 travel( -0.92f * kick, 0.53f * twist, 0.36f * rim );
	localAxis *= idAngles( 2.1f * kick + 1.1f * rim, 3.2f * twist, 1.3f * rim - 1.1f * twist ).ToMat3();
	localOrigin = hand + travel - SHIELD_GRIP * localAxis;
}

void idPlayer::PresentShieldCoil( const renderEntity_t &shield, int &handle ) {
	if ( !HasWeaponModule( SHIELD_COIL_OWNER ) ) {
		FreeHeldModelHandle( handle );
		return;
	}
	renderEntity_t coil = shield;
	coil.hModel = renderModelManager->FindModel( SHIELD_COIL_MODEL );
	coil.bounds = coil.hModel->Bounds();
	coil.shaderParms[6] = idMath::ClampFloat( 0.0f, 1.0f, float( shieldCoilFlashUntil - gameLocal.time ) / SHIELD_COIL_FLASH_MS );
	SubmitHeldModel( coil, handle );
}

void idPlayer::PresentShieldCoilLight( const renderEntity_t *shield ) {
	if ( !shield || shieldStowed || IsHidden() || health <= 0 || gameLocal.inCinematic || privateCameraView ||
	     !HasWeaponModule( SHIELD_COIL_OWNER ) ) {
		if ( shieldCoilLightHandle != -1 ) {
			gameRenderWorld->FreeLightDef( shieldCoilLightHandle );
			shieldCoilLightHandle = -1;
		}
		shieldCoilNextLightUpdate = 0;
		return;
	}
	if ( gameLocal.time < shieldCoilNextLightUpdate ) return;
	shieldCoilNextLightUpdate = gameLocal.time + 32;

	// One soft projection serves all ten electrodes and the outer rails. Local -Y
	// faces the threat. The short frustum ends before the far wall of a room.
	renderLight_t spill = {};
	spill.axis = shield->axis;
	const idVec3 emitter = shield->origin + ShieldShellPoint( idVec3( 0, -2.7f, 20.0f ) ) * shield->axis;
	trace_t clip;
	gameLocal.clip.TracePoint( clip, firstPersonViewOrigin, emitter, MASK_OPAQUE, this );
	spill.origin = clip.endpos + ( clip.fraction < 1.0f ? 0.75f * clip.c.normal : vec3_origin );
	spill.target.Set( 0, -32, -6 );
	spill.right.Set( 46, 0, 0 );
	spill.up.Set( 0, -7.5f, 40 );
	spill.end = spill.target * 1.875f;
	spill.noShadows = true;
	spill.noSpecular = true;
	spill.shader = declManager->FindMaterial( "lights/reprisal/shield_capacitor" );
	const float flash = idMath::ClampFloat( 0, 1, float( shieldCoilFlashUntil - gameLocal.time ) / SHIELD_COIL_FLASH_MS );
	spill.shaderParms[SHADERPARM_RED] = 0.045f + 0.095f * flash;
	spill.shaderParms[SHADERPARM_GREEN] = 0.17f + 0.22f * flash;
	spill.shaderParms[SHADERPARM_BLUE] = 0.39f + 0.27f * flash;
	spill.shaderParms[SHADERPARM_ALPHA] = 1.0f;
	if ( shieldCoilLightHandle == -1 ) {
		shieldCoilLightHandle = gameRenderWorld->AddLightDef( &spill );
	} else {
		gameRenderWorld->UpdateLightDef( shieldCoilLightHandle, &spill );
	}
}

// The thumb side and finger direction identify a palm regardless of the skeleton's joint axes.
static bool DualPalmFrame( idAnimator &body, bool right, const idVec3 &wrist, idMat3 &frame, idVec3 *knuckles = NULL ) {
	idVec3 index, pinky;
	idMat3 axis;
	// The campaign Marine groups three fingers on one joint. Other stock rigs have a separate pinky.
	jointHandle_t outer = body.GetJointHandle( right ? "Rfings1" : "Lfings1" );
	if ( outer == INVALID_JOINT ) outer = body.GetJointHandle( right ? "Rpinky1" : "Lpinky1" );
	if ( !body.GetJointTransform( body.GetJointHandle( right ? "Rindex1" : "Lindex1" ), gameLocal.time, index, axis ) ||
	     !body.GetJointTransform( outer, gameLocal.time, pinky, axis ) ) return false;
	const idVec3 middle = (index + pinky) * 0.5f;
	if ( knuckles ) *knuckles = middle;
	idVec3 fingers = middle - wrist;
	idVec3 across = index - pinky;
	if ( right ) { fingers.y = -fingers.y; across.y = -across.y; }
	idVec3 normal = fingers.Cross( across );
	if ( fingers.Normalize() < 0.001f || normal.Normalize() < 0.001f ) return false;
	frame = idMat3( fingers, normal.Cross( fingers ), normal );
	return true;
}

// Coordinates of the left palm on the inclined rubber handle, in shield space.
// The index is above the other fingers. The wrist approaches from the bearer's side.
static const idMat3 &ShieldPalmBasis() {
	static const idMat3 basis = []() {
		idVec3 across( 0.0f, -0.077f, 1.0f ), fingers( -0.92f, -0.39f, -0.39f*0.077f );
		across.Normalize();
		fingers.Normalize();
		return idMat3( fingers, across, fingers.Cross(across) );
	}();
	return basis;
}

void idPlayer::PresentSecurityShield( const renderView_t& view )
{
	const float fraction = RemakeRenderFraction();
	if( shieldPoseFrame < 0 || !CanPoseShield() )
	{
		FreeHeldModelHandle( shieldBloodHandle );
		FreeHeldModelHandle( shieldViewHandle );
		FreeHeldModelHandle( shieldArmHandle );
		FreeHeldModelHandle( shieldWorldHandle );
		FreeHeldModelHandle( shieldCoilViewHandle );
		FreeHeldModelHandle( shieldCoilWorldHandle );
		PresentShieldCoilLight( NULL );
		ClearShieldImpacts();
		return;
	}
	renderEntity_t shield = {};
	shield.hModel = renderModelManager->FindModel( ZSEC_SHIELD_MODEL );
	shield.bounds = shield.hModel->Bounds();
	// The world plate is present for mirrors even while the player sees the viewmodel.
	shield.noShadow = true;
	for( int i = 0; i < 4; ++i )
	{
		shield.shaderParms[i] = 1.0f;
	}
	const float fireFlash = idMath::ClampFloat( 0.0f, 1.0f, float( shieldFireFlashUntil - gameLocal.time ) / SHIELD_FIRE_FLASH_MS );
	shield.shaderParms[9] = fireFlash * fireFlash;
	// The illuminated gauge exposes one bar per eighth of stamina and turns amber on impact or low charge.
	const float capacity = StaminaCapacity();
	shield.shaderParms[10] = capacity > 0.0f ? idMath::ClampFloat( 0.0f, 1.0f, stamina / capacity ) : 0.0f;
	const int sinceImpact = gameLocal.time - shieldLastImpact;
	const float impact = sinceImpact >= 0 && sinceImpact < 180 ? 1.0f - sinceImpact / 180.0f : 0.0f;
	const float lowCharge = idMath::ClampFloat( 0.0f, 1.0f, ( 0.375f - shield.shaderParms[10] ) * 8.0f );
	shield.shaderParms[11] = Max( lowCharge, impact );
	// Keep a single warning segment visible even after the last point is spent.
	shield.shaderParms[8] = shieldNeedsRelease || shield.shaderParms[10] < SHIELD_MIN_GUARD_FRACTION ? 1.0f : 0.0f;
	idVec3 localOrigin;
	localOrigin.Lerp( previousShieldOrigin, shieldOrigin, fraction );
	idMat3 localAxis = idQuat().Slerp( previousShieldOrientation, shieldOrientation, fraction ).ToMat3();
	ApplyShieldVibration( fraction, localOrigin, localAxis );

	// Derive the world shell from the animated palm so fingers, handle and coil
	// travel together in a mirror, in third person and between animation frames.
	idVec3 wrist, knuckles;
	idMat3 wristAxis, palm;
	shield.axis = localAxis * renderEntity.axis;
	shield.origin = firstPersonViewOrigin + localOrigin * firstPersonViewAxis;
	if ( shieldHolster < 1.0f && !IsHidden() &&
	     animator.GetJointTransform( animator.GetJointHandle("Lhand"), gameLocal.time, wrist, wristAxis ) ) {
		if ( DualPalmFrame( animator, false, wrist, palm, &knuckles ) ) {
			const idVec3 center = knuckles + 0.12f*palm[0] + 1.42f*palm[2];
			shield.axis = ShieldPalmBasis().Transpose() * palm * renderEntity.axis;
			shield.origin = renderEntity.origin + center * renderEntity.axis -
			                ShieldShellPoint( idVec3(-0.75f,3.77f,21.75f) ) * shield.axis;
		} else {
			shield.axis = idAngles( 0, -42.0f * (1.0f - shieldRaise), 0 ).ToMat3() * shield.axis;
			shield.origin = renderEntity.origin + wrist * renderEntity.axis + renderEntity.axis[0] * 1.5f - SHIELD_GRIP * shield.axis;
		}
		shield.suppressSurfaceInViewID = entityNumber + 1;
		SubmitHeldModel( shield, shieldWorldHandle );
		PresentShieldCoil( shield, shieldCoilWorldHandle );
	} else {
		FreeHeldModelHandle( shieldWorldHandle );
		FreeHeldModelHandle( shieldCoilWorldHandle );
	}
	const idVec3 worldOrigin = shield.origin;
	const idMat3 worldAxis = shield.axis;

	if( view.viewID != entityNumber + 1 || pm_thirdPerson.GetBool() || !CanShowWeaponViewmodel() )
	{
		FreeHeldModelHandle( shieldViewHandle );
		FreeHeldModelHandle( shieldArmHandle );
		FreeHeldModelHandle( shieldBloodHandle );
		FreeHeldModelHandle( shieldCoilViewHandle );
		PresentShieldCoilLight( shieldWorldHandle >= 0 ? &shield : NULL );
		PresentShieldImpacts( worldOrigin, worldAxis, NULL );
		return;
	}
	localOrigin += idVec3(-3,6,-34)*(FreeHandBlend(spawnArgs,gameLocal.time-meleeStartTime)+FixtureDip(gameLocal.time));
	shield.origin = view.vieworg + localOrigin * view.viewaxis;
	shield.axis = localAxis * view.viewaxis;
	shield.suppressSurfaceInViewID = 0;
	shield.allowSurfaceInViewID = entityNumber + 1;
	shield.weaponDepthHack = WEAPON_DEPTH_FOREGROUND;
	SubmitHeldModel( shield, shieldViewHandle );
	PresentShieldCoil( shield, shieldCoilViewHandle );
	PresentShieldCoilLight( &shield );
	const int blood=spawnArgs.GetInt("reprisal_visor_stains");
	if ( blood && !gameLocal.isMultiplayer && g_goreExtras.GetBool() && g_decals.GetBool() && g_bloodEffects.GetBool() ) {
		renderEntity_t film=shield;
		film.hModel=renderModelManager->FindModel("models/reprisal/trace/visor.ase");
		film.bounds=film.hModel->Bounds();
		film.origin+=film.axis[1]*(.34f*spawnArgs.GetFloat("rp_visor_side"));
		film.shaderParms[3]=Min(1.0f,.35f+.16f*blood);
		// Scroll only the narrow wet layer. The underlying marks stay on the glass.
		const float flow=idMath::ClampFloat(0.f,1.f,(gameLocal.time-spawnArgs.GetInt("rp_guard_wet","-8000"))/6150.f);
		film.shaderParms[4]=-.33f*flow*(2.f-flow);
		film.shaderParms[5]=film.shaderParms[3]*(1.f-.69f*flow);
		SubmitHeldModel(film,shieldBloodHandle);
	} else FreeHeldModelHandle(shieldBloodHandle);
	PresentShieldImpacts( worldOrigin, worldAxis, &shield );
	shield.hModel = renderModelManager->FindModel( ZSEC_SHIELD_ARM );
	shield.handSkin = ArmourGloves();
	shield.bounds = shield.hModel->Bounds();
	SubmitHeldModel( shield, shieldArmHandle );
}


void idPlayer::GiveArmorFlashlight() {
	ownsArmorFlashlight = true;
	spawnArgs.SetBool( "remake_armor_flashlight_owned", true );
	if ( flashlightSlot >= 0 ) {
		if ( mountedFlashlight ) inventory.weapons &= ~( 1 << flashlightSlot );
		else inventory.weapons |= 1 << flashlightSlot;
	}
}

void idPlayer::SetArmorFlashlight( bool enabled, bool audible ) {
	const bool previous = armorLightOn;
	armorLightOn = ownsArmorFlashlight && mountedFlashlight && enabled;
	spawnArgs.SetBool( "remake_armor_light", armorLightOn );
	if ( previous != armorLightOn ) playerView.InvalidateTemporalHistory();
	if ( previous != armorLightOn && gameLocal.gameType == GAME_COOP && getenv( "COOP_CHECK" ) ) {
		gameLocal.Printf( "COOP lamp p=%d on=%d\n", entityNumber, armorLightOn );
	}
	if ( audible && previous != armorLightOn ) {
		StartSoundShader( declManager->FindSound( armorLightOn ? "remake_lamp_on" : "remake_lamp_off" ), SND_CHANNEL_ITEM, 0, false, NULL );
	}
}

void idPlayer::InterruptArmorFlashlight() {
	if ( armorLightOn && gameLocal.time >= armorLampEmpUntil ) playerView.InvalidateTemporalHistory();
	armorLampEmpUntil = gameLocal.time + 1200;
	// Entity spawnargs already round-trip in existing saves. Keep this deadline
	// separate from the player's switch, including if they press F during a pulse.
	spawnArgs.SetInt( "reprisal_lamp_emp_until", armorLampEmpUntil );
}

void idPlayer::RestoreArmorFlashlight( bool olderSave ) {
	if ( ( gameLocal.isMultiplayer && gameLocal.gameType != GAME_COOP ) || flashlightSlot < 0 ) return;
	armorLampEmpUntil = spawnArgs.GetInt( "reprisal_lamp_emp_until" );
	const bool legacyOn = spawnArgs.GetBool( "flashlight_pistol" ) ||
		currentWeapon == flashlightSlot || idealWeapon == flashlightSlot;
	const bool legacyOwner = ( !gameLocal.isMultiplayer && ( olderSave || spawnArgs.FindKey( "remake_armor_light" ) ) ) || legacyOn ||
		( inventory.weapons & ( 1 << flashlightSlot ) );
	ownsArmorFlashlight = spawnArgs.GetBool( "remake_armor_flashlight_owned", legacyOwner ? "1" : "0" );
	spawnArgs.SetBool( "remake_armor_flashlight_owned", ownsArmorFlashlight );
	const bool lit = spawnArgs.GetBool( "remake_armor_light", legacyOn ? "1" : "0" ) || idealWeapon == flashlightSlot;
	spawnArgs.Delete( "flashlight_pistol" );
	ApplyFlashlightMode( lit );
}

int idPlayer::FlashlightReturnWeapon() const {
	const int last = spawnArgs.GetInt( "reprisal_flashlight_return", "-1" );
	const int candidates[] = { currentWeapon, last, previousWeapon, shieldPistolSlot };
	for ( int slot : candidates ) {
		if ( slot >= 0 && slot < MAX_WEAPONS && slot != flashlightSlot && ( inventory.weapons & ( 1 << slot ) ) ) return slot;
	}
	return weapon_fists;
}

void idPlayer::ApplyFlashlightMode( bool lit ) {
	mountedFlashlight = g_mountedFlashlight.GetBool();
	if ( mountedFlashlight || !ownsArmorFlashlight ) {
		inventory.weapons &= ~( 1 << flashlightSlot );
		if ( previousWeapon == flashlightSlot ) previousWeapon = -1;
		if ( idealWeapon == flashlightSlot ) idealWeapon = FlashlightReturnWeapon();
	} else {
		inventory.weapons |= 1 << flashlightSlot;
		if ( lit && gameLocal.world && !gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) {
			if ( idealWeapon >= 0 && idealWeapon != flashlightSlot ) spawnArgs.SetInt( "reprisal_flashlight_return", idealWeapon );
			idealWeapon = flashlightSlot;
		}
	}
	SetArmorFlashlight( lit, false );
	if ( !mountedFlashlight ) ClearArmorFlashlight();
}

void idPlayer::ClearArmorFlashlight() {
	FreeHeldModelHandle( lampModelHandle );
	FreeHeldModelHandle( lampViewBeamHandle );
	if ( lampLightHandle != -1 ) {
		gameRenderWorld->FreeLightDef( lampLightHandle );
		lampLightHandle = -1;
	}
}

static const idVec3 armorLampViewOffset( 3.0f, 8.0f, -4.0f );

static void AimArmorFlashlight( renderLight_t& beam, const idVec3& eye, const idMat3& view, const idVec3& lens, const idPlayer* player ) {
	// Keep the projected light on the player's side of thin walls.
	trace_t clip;
	gameLocal.clip.TracePoint( clip, eye, lens, MASK_OPAQUE, player );
	beam.origin = clip.endpos + ( clip.fraction < 1.0f ? clip.c.normal : vec3_origin );
	// The BFG projection's local Z points forward and its local X points left.
	beam.axis = idMat3( view[1], view[2], view[0] );
}

void idPlayer::UpdateArmorFlashlight() {
	if ( armorLampEmpUntil && gameLocal.time >= armorLampEmpUntil ) {
		armorLampEmpUntil = 0;
		spawnArgs.Delete( "reprisal_lamp_emp_until" );
		if ( armorLightOn ) playerView.InvalidateTemporalHistory();
	}
	if ( !mountedFlashlight || !ownsArmorFlashlight || !armorLampDef || spectating || health <= 0 || IsHidden() || gameLocal.inCinematic || privateCameraView ) {
		ClearArmorFlashlight();
		return;
	}

	const bool lit = armorLightOn && !armorLampEmpUntil;
	const bool ownerView = gameLocal.GetLocalPlayer() == this && !pm_thirdPerson.GetBool() && !gameLocal.GetCamera();
	idVec3 lens = firstPersonViewOrigin + armorLampViewOffset * firstPersonViewAxis;
	if ( armorLamp.ModelHandle() && armorMountJoint != INVALID_JOINT ) {
		renderEntity_t housing = {};
		GetJointWorldTransform( armorMountJoint, gameLocal.time, housing.origin, housing.axis );
		housing.origin += idVec3( 3, 9, 2 ) * housing.axis;
		if ( !ownerView ) lens = housing.origin + armorBulb * housing.axis;
		housing.hModel = armorLamp.ModelHandle();
		armorLamp.GetJoints( &housing.numJoints, &housing.joints );
		armorLamp.GetBounds( gameLocal.time, housing.bounds );
		housing.customSkin = lit ? armorSkinOn : armorSkinOff;
		housing.suppressSurfaceInViewID = housing.suppressShadowInViewID = entityNumber + 1;
		housing.suppressShadowInLightID = LIGHTID_VIEW_MUZZLE_FLASH + entityNumber;
		for ( int i = 0; i < 4; ++i ) housing.shaderParms[i] = 1.0f;
		SubmitHeldModel( housing, lampModelHandle );
	}

	if ( !lit ) {
		FreeHeldModelHandle( lampViewBeamHandle );
		if ( lampLightHandle != -1 ) {
			gameRenderWorld->FreeLightDef( lampLightHandle );
			lampLightHandle = -1;
		}
		return;
	}

	AimArmorFlashlight( armorBeam, firstPersonViewOrigin, firstPersonViewAxis, lens, this );
	if ( lampLightHandle == -1 ) {
		lampLightHandle = gameRenderWorld->AddLightDef( &armorBeam );
	} else if ( !ownerView ) {
		const renderLight_t *previous = gameRenderWorld->GetRenderLight( lampLightHandle );
		if ( previous && ( previous->origin != armorBeam.origin || previous->axis != armorBeam.axis ) ) {
			gameRenderWorld->UpdateLightDef( lampLightHandle, &armorBeam );
		}
	}
	// In first person the presentation pass submits the interpolated beam once.
	// AI still sees the light at every simulation tick, including between renders.
	if ( !fl.notarget && weapon.GetEntity() ) weapon.GetEntity()->AlertMonsters( armorBeam );
}

void idPlayer::PresentArmorFlashlight( const renderView_t& view ) {
	if ( !ownsArmorFlashlight || lampLightHandle < 0 || view.viewID != entityNumber + 1 || pm_thirdPerson.GetBool() ) {
		FreeHeldModelHandle( lampViewBeamHandle );
		return;
	}
	const renderLight_t* active = gameRenderWorld->GetRenderLight( lampLightHandle );
	if ( !active ) return;
	renderLight_t beam = *active;
	// Place the view lamp on the left breast of the suit. The exterior rig
	// stays bound to the chest; this rig follows the interpolated eye even at
	// steep pitch angles, as BFG's separate flashlight viewmodel does.
	const idVec3 lens = view.vieworg + armorLampViewOffset * view.viewaxis;
	AimArmorFlashlight( beam, view.vieworg, view.viewaxis, lens, this );
	if ( beam.origin != active->origin || beam.axis != active->axis ) {
		gameRenderWorld->UpdateLightDef( lampLightHandle, &beam );
	}
	if ( armorSkinViewBeam && armorLamp.ModelHandle() ) {
		renderEntity_t glow = {};
		glow.hModel = armorLamp.ModelHandle();
		glow.axis = beam.axis;
		glow.origin = beam.origin - armorBulb * glow.axis;
		glow.customSkin = armorSkinViewBeam;
		const renderEntity_t* previous = lampViewBeamHandle < 0 ? NULL : gameRenderWorld->GetRenderEntity( lampViewBeamHandle );
		// The rig has one fixed pose. Its dust material animates on the render
		// clock even when the eye is still and the entity can keep its caches.
		if ( previous && previous->origin == glow.origin && previous->axis == glow.axis &&
			previous->hModel == glow.hModel && previous->customSkin == glow.customSkin ) {
			return;
		}
		armorLamp.GetJoints( &glow.numJoints, &glow.joints );
		armorLamp.GetBounds( gameLocal.time, glow.bounds );
		glow.noDynamicInteractions = true;
		glow.allowSurfaceInViewID = entityNumber + 1;
		glow.noShadow = true;
		// Ordinary scene depth lets walls, the pistol and the shield hide the shaft.
		for ( int i = 0; i < 4; ++i ) glow.shaderParms[i] = 1.0f;
		SubmitHeldModel( glow, lampViewBeamHandle );
	}
}

static float KickRate( const idDict &args ) {
	// Keep the speed of an in-progress kick, including when restoring an older save.
	return args.GetFloat( "reprisal_kick_rate", "1" );
}

void idPlayer::PlayMeleeAnimation()
{
	const int elapsed = gameLocal.time-meleeStartTime;
	const bool handStage = (spawnArgs.GetInt(gloryMove)==FINISH_SHOVE && elapsed<SHOVE_SWITCH) ||
	                       (LowFist(spawnArgs) && elapsed>=LOW_HAND_SWITCH);
	if ( handStage && meleeAnimator.SetModel("viewmodel_fists") ) {
		const int idle=meleeAnimator.GetAnim("idle");
		if ( idle ) meleeAnimator.CycleAnim(ANIMCHANNEL_ALL,idle,0,0);
		gripJoint=INVALID_JOINT;
		const int length=BootBeat(spawnArgs)+BOOT_RECOVERY;
		meleeEndTime=meleeStartTime+length;
		spawnArgs.SetInt("melee_anim_length",length);
		return;
	}
	if ( spawnArgs.FindKey(gloryStyle) && !BootBeat(spawnArgs) ) {
		// The standing strike is posed directly on the held weapon or shield.
		// For a two-hand catch, borrow the existing action view slot. Sample
		// the installed fists rig, leaving the equipped item and ammo alone.
		if ( !DualStrike(spawnArgs) && PairHands(spawnArgs.GetInt(gloryStyle)) && meleeAnimator.SetModel("viewmodel_fists") ) {
			const int idle=meleeAnimator.GetAnim("idle");
			if ( idle ) meleeAnimator.CycleAnim(ANIMCHANNEL_ALL,idle,0,0);
			gripJoint=INVALID_JOINT;
		}
		const int length=DualStrike(spawnArgs) ? STOMP_END : FinishLength(spawnArgs.GetInt(gloryStyle));
		meleeEndTime = meleeStartTime + length;
		spawnArgs.SetInt("melee_anim_length",length);
		return;
	}
	const bool contact = spawnArgs.GetBool( "remake_kick_contact" );
	if ( spawnArgs.GetBool( "reprisal_bash" ) ) {
		const int length = idMath::Ftoi( (bashKeys[sizeof(bashKeys)/sizeof(bashKeys[0])-1].phase + (contact ? POWER_HOLD : 0)) / KickRate( spawnArgs ) + .5f );
		meleeEndTime = meleeStartTime + length;
		spawnArgs.SetInt( "melee_anim_length", length );
		return;
	}
	const bool sprint = spawnArgs.GetBool( "reprisal_sprint_kick" );
	const char *model = sprint ? SPRINT_KICK_VIEW_MODEL : KICK_VIEW_MODEL;
	if ( !meleeAnimator.ModelDef() || idStr::Icmp( meleeAnimator.ModelDef()->GetName(), model ) ) {
		meleeAnimator.SetModel( model );
		gripJoint = meleeAnimator.GetJointHandle( "grip" );
	}
	const char *name = sprint ? ( contact ? "sprint_kick_hit" : "sprint_kick" ) : ( contact ? "kick_hit" : "kick" );
	const int anim = meleeAnimator.GetAnim( name );
	meleeAnimator.PlayAnim( ANIMCHANNEL_ALL, anim, meleeStartTime, 0 );
	const float rate = KickRate( spawnArgs );
	meleeAnimator.CurrentAnim( ANIMCHANNEL_ALL )->SetPlaybackRate( meleeStartTime, rate );
	const int length = BootBeat(spawnArgs) ? BootBeat(spawnArgs)+BOOT_RECOVERY : spawnArgs.FindKey("reprisal_stomp_target") ? STOMP_END : idMath::Ftoi( meleeAnimator.AnimLength( anim ) / rate + 0.5f );
	meleeEndTime = meleeStartTime + length;
	spawnArgs.SetInt( "melee_anim_length", length );
}

void idPlayer::ConfirmKickContact() {
	if ( spawnArgs.GetBool( "remake_kick_contact" ) ) return;
	spawnArgs.SetInt( "reprisal_kick_contact_time", gameLocal.time );
	spawnArgs.SetBool( "remake_kick_contact", true );
	// Both clips have the same approach. Switch at the current time without restarting the kick.
	PlayMeleeAnimation();
	SendCoopKick();
}

// The server resolves a kick or shield bash, the kicking player's client draws it.
void idPlayer::SendCoopKick() {
	if ( !CoopScenery::Host() || spawnArgs.FindKey( "reprisal_stomp_target" ) ) return;
	idBitMsg msg;
	byte buffer[MAX_EVENT_PARAM_SIZE];
	msg.Init( buffer, sizeof( buffer ) );
	msg.WriteInt( meleeStartTime );
	msg.WriteBits( spawnArgs.GetBool( "reprisal_bash" ), 1 );
	msg.WriteBits( spawnArgs.GetBool( "reprisal_sweep" ), 1 );
	msg.WriteBits( spawnArgs.GetBool( "reprisal_sprint_kick" ), 1 );
	msg.WriteBits( spawnArgs.GetBool( "reprisal_mirror_kick" ), 1 );
	msg.WriteBits( spawnArgs.GetBool( "remake_kick_contact" ), 1 );
	msg.WriteFloat( spawnArgs.GetFloat( "reprisal_kick_rate", "1" ) );
	msg.WriteInt( spawnArgs.GetInt( "reprisal_kick_contact_time" ) );
	msg.WriteByte( currentWeapon );
	ServerSendEvent( EVENT_COOP_KICK, &msg, false, -1 );
}

static float KickCameraPulse( float time, float start, float peak, float end ) {
	if ( time <= start || time >= end ) return 0.0f;
	const float t = time < peak ? ( time - start ) / ( peak - start ) : ( end - time ) / ( end - peak );
	return t * t * ( 3.0f - 2.0f * t );
}

static float KickRamp( float time, float begin, float end ) {
	const float t = idMath::ClampFloat( 0.0f, 1.0f, float( time - begin ) / ( end - begin ) );
	return t * t * ( 3.0f - 2.0f * t );
}

static float KickRenderAge( int start, float fraction ) {
	return float( gameLocal.time - start ) - (1.0f - fraction) * (gameLocal.time - gameLocal.previousTime);
}

static float KickContactMix( const idDict &args, int start, float age, bool sprint ) {
	if ( !args.GetBool( "remake_kick_contact" ) ) return 0.0f;
	const int impact = sprint ? 180 : 160;
	const int contact = args.GetInt( "reprisal_kick_contact_time", "-1" );
	// The initial heel plant is shared. A late intercept of a leaping imp can
	// happen during retraction, so blend back into the braced pose from that instant.
	const float contactAge = ( contact - start ) * KickRate( args );
	if ( contact < start || contactAge <= impact + 20 ) return 1.0f;
	return KickRamp( age, contactAge, contactAge + 75 );
}

// Rotate each bone from its animated direction to the two-bone solution,
// keeping its roll and leaving the right-hand weapon attachment untouched.
static idMat3 OffhandBoneRotation( idVec3 from, idVec3 to ) {
	if ( from.Normalize() < 0.001f || to.Normalize() < 0.001f ) return mat3_identity;
	idVec3 hinge = from.Cross( to );
	if ( hinge.Normalize() < 0.001f ) {
		if ( from * to > 0 ) return mat3_identity;
		hinge = from.ToMat3()[1];
	}
	return idMat3( from, hinge, from.Cross(hinge) ).Transpose() * idMat3( to, hinge, to.Cross(hinge) );
}

// Closed grip around the rubber handle. Each direction is expressed in the palm frame.
struct shieldFingerJoint_t {
	const char *joint, *child;
	idVec3 direction;
};
static const shieldFingerJoint_t shieldFingers[] = {
	{ "Lindex1", "Lindex2", idVec3( 0.80f, -0.03f, 0.59f ) },
	{ "Lindex2", "Lindex3", idVec3(-0.55f,  0.06f, 0.84f ) },
	{ "Lfings1", "Lfings2", idVec3( 0.88f,  0.04f, 0.47f ) },
	{ "Lfings2", "Lfings3", idVec3(-0.45f,  0.17f, 0.88f ) },
	{ "Lthumb1", "Lthumb2", idVec3( 0.58f,  0.38f, 0.72f ) },
	{ "Lthumb2", "Lthumb3", idVec3( 0.77f, -0.30f, 0.54f ) }
};

static const char *GripFingerName( const char *joint, bool right ) {
	return right ? va("R%s",joint+1) : joint;
}

static void PoseShieldFingers( idAnimator &body, const idMat3 &turn, const idMat3 &palm, float blend, bool right=false ) {
	const int count = sizeof(shieldFingers) / sizeof(shieldFingers[0]);
	jointHandle_t joints[count];
	idMat3 rotations[count];
	// Sample the unmodified hand once before writing any joint override.
	for ( int i = 0; i < count; ++i ) {
		const shieldFingerJoint_t &finger = shieldFingers[i];
		const jointHandle_t j = body.GetJointHandle( GripFingerName(finger.joint,right) );
		idVec3 a, b;
		idMat3 axis, childAxis;
		joints[i] = INVALID_JOINT;
		if ( !body.GetJointTransform( j, gameLocal.time, a, axis ) ||
		     !body.GetJointTransform( body.GetJointHandle(GripFingerName(finger.child,right)), gameLocal.time, b, childAxis ) ) continue;
		idVec3 direction = finger.direction;
		if ( right ) direction.z=-direction.z;
		const idMat3 bend = OffhandBoneRotation( (b-a)*turn, direction*palm );
		rotations[i] = axis * turn * bend;
		if ( blend < 1.0f ) rotations[i] = idQuat().Slerp( axis.ToQuat(), rotations[i].ToQuat(), blend ).ToMat3();
		joints[i] = j;
	}
	for ( int i = 0; i < count; ++i ) {
		if ( joints[i] != INVALID_JOINT ) body.SetJointAxis( joints[i], JOINTMOD_WORLD_OVERRIDE, rotations[i] );
	}
}

// The original two-handed stance crosses the centre of the shield. Solve
// the right arm as a chain so the wrist, forearm and socket travel together.
static bool PoseShieldShotgun( idAnimator &body, idIK &ik, idWeapon &gun, const jointHandle_t hand,
                              float pitch, float guard, float weight ) {
	const int now = gameLocal.time;
	const jointHandle_t arm = body.GetJointHandle( "Ruparm" ), forearm = body.GetJointHandle( "Rloarm" );
	const jointHandle_t socket = body.GetJointHandle( "SHOTGUN_ATTACHER" );
	idVec3 shoulder, elbow, wrist, mount;
	idMat3 a, b, c, base;
	if ( weight <= 0 || arm == INVALID_JOINT || forearm == INVALID_JOINT ||
	     hand == INVALID_JOINT || socket == INVALID_JOINT ||
	     !body.GetJointTransform(arm,now,shoulder,a) || !body.GetJointTransform(forearm,now,elbow,b) ||
	     !body.GetJointTransform(hand,now,wrist,c) || !body.GetJointTransform(socket,now,mount,base) ) return false;

	const idVec3 upper = elbow - shoulder, lower = wrist - elbow;
	const float l1 = upper.Length(), l2 = lower.Length();
	if ( l1 < 1.f || l2 < 1.f ) return false;
	const float aim = idMath::ClampFloat( -65.f, 65.f, pitch );
	idVec3 target( 9.6f + .25f*shoulder.x, -11.9f - 1.4f*guard, shoulder.z - 10.1f + 2.4f*guard );
	target.z -= .085f * aim;
	idVec3 slide(0,0,0);
	idAngles tilt( 3.f - 3.f*guard + aim, -1.5f, 0 );
	gun.ShieldShotgunWorldPose( target, tilt, slide );
	// Keep the forearm outside the stock. Turn the palm back
	// towards the grip, independently of the direction of the barrels.
	target.y += slide.x;

	idVec3 reach = target - shoulder, bend;
	// Draw back with the recoiling shoulder instead of locking the
	// elbow straight and passing the grip through the forearm.
	const float span = .83f * (l1+l2);
	reach.x = Min( reach.x, idMath::Sqrt( Max(36.f,span*span-reach.y*reach.y-reach.z*reach.z) ) );
	const float length = reach.Normalize();
	if ( length < .01f ) return false;
	target = shoulder + reach * idMath::ClampFloat( idMath::Fabs(l1-l2)+.1f, l1+l2-.25f, length );
	if ( !ik.SolveTwoBones(shoulder,target,idVec3(-.3f,-3.3f,-1),l1,l2,bend) ) return false;

	const idMat3 rest(0,-1,0, 0,0,1, -1,0,0);
	const idMat3 axis = rest * tilt.ToMat3();
	const idMat3 palm = idAngles(-9.0f*slide.x,0,0).ToMat3() * axis;
	const idMat3 turn = base.Transpose() * palm;
	const auto pose = [&]( jointHandle_t joint, const idMat3 &from, const idMat3 &to ) {
		body.SetJointAxis( joint, JOINTMOD_WORLD_OVERRIDE, weight >= 1.f ? to :
			idQuat().Slerp( from.ToQuat(), to.ToQuat(), weight ).ToMat3() );
	};
	pose(arm,a,a*OffhandBoneRotation(upper,bend-shoulder));
	pose(forearm,b,b*OffhandBoneRotation(lower,target-bend));
	pose(hand,c,c*turn);
	if ( slide.x != 0 ) pose(socket,base,axis);
	if ( slide.LengthSqr() > 0 ) body.SetJointPos( socket, JOINTMOD_WORLD, (slide*axis)*weight );
	return true;
}

// Mirrors and third person use the same head trajectory and hit stop as
// the view rig. Fit the Marine's elbows to it without stretching his arms.
static bool PoseWorldAxe( idAnimator &body, idIK &ik, idAnimator &tool, float pitch, bool shield, float guard ) {
	const int now = gameLocal.time;
	const jointHandle_t socket = body.GetJointHandle("PISTOL_ATTACHER");
	const jointHandle_t head = tool.GetJointHandle("axe");
	idVec3 grip;
	idMat3 edge;
	if ( socket==INVALID_JOINT || head==INVALID_JOINT || !tool.GetJointTransform(head,now,grip,edge) ) return false;
	const idMat3 aim = idAngles(idMath::ClampFloat(-50.f,50.f,pitch)*.76f,0,shield ? -25.f : 0.f).ToMat3();
	edge *= aim;
	const int count = shield ? 1 : 2;
	struct limb_t {
		jointHandle_t arm, fore, hand;
		idVec3 shoulder, elbow, wrist, target;
		idMat3 a,b,c,turn,palm;
		float upper,lower;
	} limbs[2];
	for ( int i=0; i<count; ++i ) {
		limb_t &l = limbs[i];
		const char *hand = i ? "Lhand" : "Rhand";
		l.arm=body.GetJointHandle(i?"Luparm":"Ruparm");
		l.fore=body.GetJointHandle(i?"Lloarm":"Rloarm");
		l.hand=body.GetJointHandle(hand);
		idVec3 palm;
		idMat3 fingers, source;
		const jointHandle_t handle=tool.GetJointHandle(hand);
		// Obtain both solutions before applying any overrides. A custom
		// player rig without our finger joints retains its normal stance.
		if ( handle==INVALID_JOINT || l.arm==INVALID_JOINT || l.fore==INVALID_JOINT || l.hand==INVALID_JOINT ||
		     !tool.GetJointTransform(handle,now,palm,fingers) ||
		     !body.GetJointTransform(l.arm,now,l.shoulder,l.a) ||
		     !body.GetJointTransform(l.fore,now,l.elbow,l.b) ||
		     !body.GetJointTransform(l.hand,now,l.wrist,l.c) ||
		     !DualPalmFrame(body,i==0,l.wrist,source) ) return false;
		if ( !i ) {
			grip=grip*aim+idVec3(0,shield ? -1.f-guard*3.1f : 0.f,l.shoulder.z);
		}
		palm=palm*aim+idVec3(0,shield ? -1.f-guard*3.1f : 0.f,limbs[0].shoulder.z);
		fingers *= aim;
		l.upper=(l.elbow-l.shoulder).Length();
		l.lower=(l.wrist-l.elbow).Length();
		if ( l.upper<1.f || l.lower<1.f ) return false;
		l.target=palm+3.45f*fingers[0]-.75f*fingers[2]+(i?-1.05f:1.05f)*fingers[1];
		// Undo the mirrored frame used for dual wield to obtain the
		// actual index and knuckle directions of the right fist.
		if ( !i ) {
			source[0].y=-source[0].y;
			source[1].y=-source[1].y;
			source[2]=source[0].Cross(source[1]);
		}
		const idMat3 desired(-fingers[0],fingers[2],fingers[1]);
		l.turn=source.Transpose()*desired;
		l.palm=desired;
		l.c*=l.turn;
	}
	// A correction for either wrist moves the entire handle, preserving
	// the separation of both grips at full extension.
	for ( int round=0; round<2; ++round ) for ( int i=0; i<count; ++i ) {
		const limb_t &l=limbs[i];
		idVec3 reach=l.target-l.shoulder;
		const float span=reach.Normalize(), limit=l.upper+l.lower-.6f;
		if ( span<=limit ) continue;
		const idVec3 move=reach*(limit-span);
		grip+=move;
		for ( int j=0; j<count; ++j ) limbs[j].target+=move;
	}
	for ( int i=0; i<count; ++i ) {
		limb_t &l=limbs[i];
		idVec3 bend;
		if ( !ik.SolveTwoBones(l.shoulder,l.target,idVec3(-.2f,i?1.2f:-1.2f,-1.f),l.upper,l.lower,bend) ) return false;
		l.a*=OffhandBoneRotation(l.elbow-l.shoulder,bend-l.shoulder);
		l.b*=OffhandBoneRotation(l.wrist-l.elbow,l.target-bend);
	}
	for ( int i=0; i<count; ++i )
		PoseShieldFingers(body,limbs[i].turn,limbs[i].palm,1.f,i==0);
	for ( int i=0; i<count; ++i ) {
		const limb_t &l=limbs[i];
		body.SetJointAxis(l.arm,JOINTMOD_WORLD_OVERRIDE,l.a);
		body.SetJointAxis(l.fore,JOINTMOD_WORLD_OVERRIDE,l.b);
		body.SetJointAxis(l.hand,JOINTMOD_WORLD_OVERRIDE,l.c);
	}
	// held.ase is exported in grip coordinates (z+5,-y,x).
	body.SetJointAxis(socket,JOINTMOD_WORLD_OVERRIDE,idMat3(edge[2],-edge[1],edge[0]));
	body.SetJointPos(socket,JOINTMOD_WORLD_OVERRIDE,grip-5.f*edge[2]);
	return true;
}


// The long rifle's forward grip is beyond the SMG support pose. Work in the
// moving mount frame so pitch, recoil and the reload follow the right hand.
// Keep the index outside the grip and curl it across the trigger shoe.
// Work in MGATTACHER space after any reload/guard wrist rotation. Retain
// the authored link lengths so this also works with the armoured skin.
static void PoseReaperTrigger( idAnimator &body ) {
	const int now = gameLocal.time;
	const jointHandle_t mount=body.GetJointHandle("MGATTACHER");
	const jointHandle_t first=body.GetJointHandle("Rindex1"), second=body.GetJointHandle("Rindex2"), tip=body.GetJointHandle("Rindex3");
	idVec3 origin, a, b, c;
	idMat3 frame, fa, fb, fc;
	if ( mount<0 || first<0 || second<0 || tip<0 ||
	     !body.GetJointTransform(mount,now,origin,frame) || !body.GetJointTransform(first,now,a,fa) ||
	     !body.GetJointTransform(second,now,b,fb) || !body.GetJointTransform(tip,now,c,fc) ) return;
	const idVec3 local=(a-origin)*frame.Transpose()-idVec3(.87414f,4.44007f,-2.22706f);
	const idVec3 knuckle(4.96f,-2.23f,2.13f);
	const idVec3 along=(knuckle-local)*frame;
	const idVec3 through=idVec3(.23f,-.08f,-2.04f)*frame;
	body.SetJointAxis(first,JOINTMOD_WORLD_OVERRIDE,fa*OffhandBoneRotation(b-a,along));
	body.SetJointAxis(second,JOINTMOD_WORLD_OVERRIDE,fb*OffhandBoneRotation(c-b,through));
}

// The shared raisewep clip reaches behind the back. With the long Reaper,
// that takes the supporting hand through the chest. Draw from low ready
// using the player's own three aim poses before solving the support arm.
int idPlayer::ReaperSwitchPose( const idAnimBlend &clip, int now, float &pitch ) const {
	const bool rifle = currentWeapon == REAPER_SLOT;
	if ( (!rifle && idealWeapon != REAPER_SLOT) || !clip.AnimNum() || !CoopScenery::Gore() ||
	     health <= 0 || gameLocal.inCinematic || !weapon.GetEntity() ) return 0;
	const char *name = clip.AnimName();
	const bool raising = rifle && !idStr::Icmp( name, "machinegun_raise" );
	const int len = idStr::Length( name );
	if ( !raising && (len < 6 || idStr::Icmp( name + len - 6, "_lower" )) ) return 0;
	if ( idStr::Icmp( spawnArgs.GetString("def_weapon15"), "weapon_reaper" ) ) return 0;
	// The outgoing clip can still be fading out for the first few frames
	// of the draw. Keep the low grip continuous across the slot change.
	const idDeclModelDef *rig = clip.Anim()->ModelDef();
	idStr readyName( "machinegun_idle" );
	if ( !rifle ) {
		readyName = name;
		readyName.StripTrailingOnce( "_lower" );
		readyName += "_idle";
	}
	const int ready = rig->GetSpecificAnim( readyName );
	if ( !ready || rig->GetAnim(ready)->NumAnims() != 3 ) return 0;
	const float t = PoseEase( clip.AnimTime(now) / ((raising ? 0.65f : 0.45f) * Max(1,clip.Length())) );
	const float low = raising ? 1.f-t : t;
	const float aim = idMath::ClampFloat( -1.f, 1.f, viewAngles.pitch/90.f );
	pitch = aim + (0.44f - aim) * low;
	return ready;
}

static bool PoseReaperSupport( idAnimator &body, idIK &ik, idWeapon &rifle ) {
	const int t = gameLocal.time;
	const jointHandle_t mount = body.GetJointHandle( "MGATTACHER" );
	const jointHandle_t upper = body.GetJointHandle( "Luparm" );
	const jointHandle_t lower = body.GetJointHandle( "Lloarm" );
	const jointHandle_t palm = body.GetJointHandle( "Lhand" );
	idVec3 origin, shoulder, elbow, hand;
	idMat3 axis, a, b, c;
	if ( mount == INVALID_JOINT || upper == INVALID_JOINT || lower == INVALID_JOINT || palm == INVALID_JOINT ||
	     !body.GetJointTransform( mount, t, origin, axis ) || !body.GetJointTransform( upper, t, shoulder, a ) ||
	     !body.GetJointTransform( lower, t, elbow, b ) || !body.GetJointTransform( palm, t, hand, c ) ) return false;
	const idVec3 humerus = elbow-shoulder, forearm = hand-elbow;
	const float l1 = humerus.Length(), l2 = forearm.Length();
	if ( l1 < 1.f || l2 < 1.f ) return false;

	const jointHandle_t fingers = body.GetJointHandle("Lhand1");
	if ( fingers == INVALID_JOINT ) return false;
	const idMat3 supportF(.17981f,.80102f,-.57095f, .84991f,.16572f,.50025f, .49534f,-.57525f,-.65097f);
	const idMat3 graspF(-.89891f,.33626f,-.28086f, .10061f,.78242f,.61456f, .42639f,.52416f,-.73712f);
	idMat3 knuckles = supportF;
	const idMat3 support(.6391f,.5303f,-.5570f, .7651f,-.3642f,.5311f, .0788f,-.7656f,-.6385f);
	const idMat3 grasp(-.5761f,.7603f,-.3001f, .6007f,.6428f,.4753f, .5543f,.0935f,-.8270f);
	idVec3 local(14.09f,-2.33f,-2.72f);
	idMat3 wrist = support;
	idAnimator *view = rifle.GetAnimator();
	const idAnimBlend *anim = view ? view->CurrentAnim( ANIMCHANNEL_ALL ) : NULL;
	if ( anim && anim->AnimNum() && !idStr::Icmp( anim->AnimName(), "reload" ) ) {
		const float phase = idMath::ClampFloat(0.f,1.f,anim->AnimTime(t)/2267.f);
		// Roll the rifle across the chest instead of raising the shorter SMG above
		// the head. This keeps the moving magazine within the left arm's reach.
		const float tilt = PoseEase(phase/.20f) * (1.f-PoseEase((phase-.76f)/.24f));
		const jointHandle_t rUpper=body.GetJointHandle("Ruparm"), rFore=body.GetJointHandle("Rloarm"), rPalm=body.GetJointHandle("Rhand");
		idVec3 rs,re,rh;
		idMat3 ra,rb,rc;
		if ( rUpper!=INVALID_JOINT && rFore!=INVALID_JOINT && rPalm!=INVALID_JOINT &&
		     body.GetJointTransform(rUpper,t,rs,ra) && body.GetJointTransform(rFore,t,re,rb) &&
		     body.GetJointTransform(rPalm,t,rh,rc) ) {
			const idMat3 rest(1,0,0, 0,0,1, 0,-1,0);
			const float flick = PoseEase((phase-.094f)/.104f)*(1.f-PoseEase((phase-.203f)/.144f));
			const idMat3 desired=rest*idAngles(-18.f-3.f*flick,30.f-24.f*flick,-8.f-32.f*flick).ToMat3();
			const idMat3 aimed=idQuat().Slerp(axis.ToQuat(),desired.ToQuat(),tilt).ToMat3();
			idVec3 target=rh+((rs+idVec3(5.5f,-.36f,-5.7f))-rh)*tilt, bend;
			if ( ik.SolveTwoBones(rs,target,idVec3(-.25f,-1.45f,-1.0f),(re-rs).Length(),(rh-re).Length(),bend) ) {
				const idMat3 turn=axis.Transpose()*aimed;
				body.SetJointAxis(rUpper,JOINTMOD_WORLD_OVERRIDE,ra*OffhandBoneRotation(re-rs,bend-rs));
				body.SetJointAxis(rFore,JOINTMOD_WORLD_OVERRIDE,rb*OffhandBoneRotation(rh-re,target-bend));
				body.SetJointAxis(rPalm,JOINTMOD_WORLD_OVERRIDE,rc*turn);
				origin=target+(origin-rh)*turn;
				axis=aimed;
			}
		}
		const float blend = PoseEase((phase-.065f)/.22f)*(1.f-PoseEase((phase-.775f)/.19f));
		idVec3 root, mag, travel(0,0,0);
		idMat3 base, unused;
		const jointHandle_t casing = view->GetJointHandle("Bod"), clip = view->GetJointHandle("Cli");
		if ( casing!=INVALID_JOINT && clip!=INVALID_JOINT && view->GetJointTransform(casing,t,root,base) &&
		     view->GetJointTransform(clip,t,mag,unused) ) {
			const idVec3 p = (mag-root)*base.Transpose();
			travel.Set(.38f*p.x,.35f*p.z,-.70f*p.y);
		}
		local += (idVec3(9.19f,-7.22f,-2.87f)+travel-local)*blend;
		local += idVec3(0,-2.7f,-2.1f)*(4.f*blend*(1.f-blend));
		knuckles = idQuat().Slerp(supportF.ToQuat(),graspF.ToQuat(),blend).ToMat3();
		wrist = idQuat().Slerp(support.ToQuat(),grasp.ToQuat(),blend).ToMat3();
	}
	idVec3 target = origin + (idVec3(.87414f,4.44007f,-2.22706f)+local)*axis;
	idVec3 reach = target-shoulder, bend;
	const float span=reach.Normalize();
	if ( span<.01f ) return false;
	target = shoulder+reach*idMath::ClampFloat(idMath::Fabs(l1-l2)+.05f,l1+l2-.08f,span);
	if ( !ik.SolveTwoBones(shoulder,target,idVec3(-.25f,1.15f,-1.f),l1,l2,bend) ) return false;
	body.SetJointAxis(upper,JOINTMOD_WORLD_OVERRIDE,a*OffhandBoneRotation(humerus,bend-shoulder));
	body.SetJointAxis(lower,JOINTMOD_WORLD_OVERRIDE,b*OffhandBoneRotation(forearm,target-bend));
	body.SetJointAxis(palm,JOINTMOD_WORLD_OVERRIDE,wrist*axis);
	body.SetJointAxis(fingers,JOINTMOD_WORLD_OVERRIDE,knuckles*axis);
	return true;
}

bool idPlayer::PoseWorldOffhand() {
	const int now = gameLocal.time;
	const float cube = CanMelee() && !soulCubeProjectile.GetEntity() ?
		1.0f - Max( SoulCubeStowFraction(now), SoulCubeReloadHolster(spawnArgs, now) ) : 0.0f;
	const float shield = CanPoseShield() ? 1.0f - shieldHolster : 0.0f;
	idWeapon *dual = dualWeapon.GetEntity();
	const float blend = dual ? DualDrawFraction( now ) : Max( cube, shield );
	const bool axe = currentWeapon==FIRE_AXE_SLOT && !dual && CoopScenery::Gore() && health>0 &&
		!gameLocal.inCinematic && weapon.GetEntity() && !spawnArgs.FindKey(gloryStyle) &&
		!idStr::Icmp(spawnArgs.GetString("def_weapon14"),"weapon_fireaxe");
	const bool reaper = currentWeapon==REAPER_SLOT && CoopScenery::Gore() &&
		health>0 && !gameLocal.inCinematic && weapon.GetEntity() && !spawnArgs.FindKey(gloryStyle) &&
		!idStr::Icmp(spawnArgs.GetString("def_weapon15"),"weapon_reaper");
	const bool reaching=fixtureKind && abs(fixtureKind)!=Station::DryPalms && abs(fixtureKind)!=Station::Salute && abs(fixtureKind)!=Station::Lean && abs(fixtureKind)!=Station::Stretch && !dual && blend<=0 && HasFixtureControl();
	if ( !reaching && !axe && !reaper && !worldOffhandPosed && !worldWeaponGripped && !worldShieldGripped && blend <= 0 ) return false;
	const jointHandle_t arm = animator.GetJointHandle( "Luparm" ), forearm = animator.GetJointHandle( "Lloarm" );
	const jointHandle_t hand = animator.GetJointHandle( "Lhand" );
	if ( arm == INVALID_JOINT || forearm == INVALID_JOINT || hand == INVALID_JOINT ) return false;
	const jointHandle_t rightHand = animator.GetJointHandle( "Rhand" );
	if ( worldOffhandPosed ) {
		animator.ClearJoint( arm );
		animator.ClearJoint( forearm );
		worldOffhandPosed = false;
	}
	if ( worldShieldGripped ) {
		animator.ClearJoint( hand );
		const jointHandle_t fingers=animator.GetJointHandle("Lhand1");
		if ( fingers!=INVALID_JOINT ) animator.ClearJoint(fingers);
		for ( const shieldFingerJoint_t &finger : shieldFingers ) animator.ClearJoint( animator.GetJointHandle(finger.joint) );
		worldShieldGripped = false;
	}
	if ( worldWeaponGripped ) {
		animator.ClearJoint( hand );
		animator.ClearJoint( rightHand );
		animator.ClearJoint( animator.GetJointHandle("Ruparm") );
		animator.ClearJoint( animator.GetJointHandle("Rloarm") );
		const jointHandle_t socket = animator.GetJointHandle("SHOTGUN_ATTACHER");
		if ( socket != INVALID_JOINT ) animator.ClearJoint( socket );
		const jointHandle_t tool = animator.GetJointHandle("PISTOL_ATTACHER");
		if ( tool!=INVALID_JOINT ) animator.ClearJoint(tool);
		for ( const shieldFingerJoint_t &finger : shieldFingers ) {
			const jointHandle_t right=animator.GetJointHandle(GripFingerName(finger.joint,true));
			if ( right!=INVALID_JOINT ) animator.ClearJoint(right);
		}
		worldWeaponGripped = false;
	}
	if ( af.IsActive() || IsHidden() ) return true;
	if(reaching) {
		// In the mirror the wrist follows the switch in world space. Keep the
		// weapon on its trigger hand and never scale bones to reach a distant tap.
		idVec3 shoulder,elbow,wrist;
		idMat3 a,b,c;
		if(animator.GetJointTransform(arm,now,shoulder,a) && animator.GetJointTransform(forearm,now,elbow,b) &&
		   animator.GetJointTransform(hand,now,wrist,c)) {
			const float age=Washroom::Phase(fixtureKind,float(now-fixtureStart));
			const float press=KickRamp(age,35,Washroom::Contact)*(1.f-KickRamp(age,362,Washroom::Duration-24));
			const idVec3 upper=elbow-shoulder,lower=wrist-elbow;
			const float u=upper.Length(),v=lower.Length();
			idVec3 reach=(fixturePoint-renderEntity.origin)*renderEntity.axis.Transpose()-shoulder;
			const float distance=reach.Normalize();
			const idVec3 contact=shoulder+reach*Min(u+v-.14f,Max(3.f,distance-3.f));
			idVec3 goal,bend;
			goal.Lerp(wrist,contact,press);
			goal.y+=press*(1.f-press)*6.f;
            const int mode=abs(fixtureKind);
            if(mode==Station::Can) {
                const float t=float(now-fixtureStart);
                const float lift=KickRamp(t,438,1440)*(1-KickRamp(t,2103,2560));
                const idVec3 lip=(GetEyePosition()+viewAngles.ToForward()*8-idVec3(0,0,6)-renderEntity.origin)*renderEntity.axis.Transpose();
                const float rest=KickRamp(t,431,Washroom::CanRest)*(1-KickRamp(t,Washroom::CanRest,1255));
                goal+=(lip-goal)*lift;
                goal+=(shoulder+idVec3(14.f,1.f,-10.f)-goal)*rest;
            }
            if(mode==Station::Window || mode==Station::Tank) {
                const float t=float(now-fixtureStart);
                const float cock=KickCameraPulse(t,80,213,308)+KickCameraPulse(t,308,421,537)+KickRamp(t,537,728);
                goal-=reach*(5.2f*cock*press);
                goal.z+=press*.85f*cock;
            }
            if(mode==Station::Wipe)goal.y+=5.f*press*idMath::Sin((now-fixtureStart-318)*.016f);
            if(mode==Station::Salute)goal=shoulder+idVec3(8,8,7)*press+(wrist-shoulder)*(1-press);
			if(u>1 && v>1 && press>.001f && walkIK.SolveTwoBones(shoulder,goal,idVec3(-.25f,1.1f,-1.f),u,v,bend)) {
				const idMat3 delta=OffhandBoneRotation(lower,goal-bend);
				animator.SetJointAxis(arm,JOINTMOD_WORLD_OVERRIDE,a*OffhandBoneRotation(upper,bend-shoulder));
				animator.SetJointAxis(forearm,JOINTMOD_WORLD_OVERRIDE,b*delta);
				animator.SetJointAxis(hand,JOINTMOD_WORLD_OVERRIDE,c*delta);
				worldOffhandPosed=worldShieldGripped=true;
				if(reaper){ PoseReaperTrigger(animator);worldWeaponGripped=true; }
				return true;
			}
		}
	}
	if ( reaper && blend<=0.f && !dual ) {
		// Always clear both chains on exit, including a partial solve on a custom player rig.
		worldOffhandPosed = worldShieldGripped = worldWeaponGripped = true;
		PoseReaperSupport(animator,walkIK,*weapon.GetEntity());
		PoseReaperTrigger(animator);
		return true;
	}
	if ( axe && PoseWorldAxe(animator,walkIK,*weapon.GetEntity()->GetAnimator(),viewAngles.pitch,blend>0.f,shieldRaise) ) {
		worldWeaponGripped=true;
		if ( blend<=0.f ) {
			worldShieldGripped=true;
			worldOffhandPosed=true;
			return true;
		}
	}
	if ( blend<=0.f ) return true;
	idVec3 shoulder, elbow, wrist;
	idMat3 armAxis, forearmAxis, handAxis;
	animator.GetJointTransform( arm, now, shoulder, armAxis );
	animator.GetJointTransform( forearm, now, elbow, forearmAxis );
	animator.GetJointTransform( hand, now, wrist, handAxis );
	// Model-space offsets keep the hand on the same side during turns and crouches.
	idVec3 offset( 11.0f, 7.0f, -5.0f );
	const bool longGun = !dual && shield > cube && ShieldShotgun( currentWeapon );
	const float guard = longGun ? PoseEase( Min(1.f, 2.35f*shieldRaise) ) : 0.f;
	// Keep the handle in the palm until the plate leaves the hip.
	const float hold = longGun ? WeaponHandWithdrawal() : PoseEase( blend );
	float weaponGuard = 0.0f;
	if ( shield > cube ) {
		offset = BreakMotion( now - handling.broken, handling.breakSide ).wrist * (1.f - shieldHolster) +
		         SampleMeleeTrack( shieldGuardKeys, shieldRaise ).wrist +
		         SampleMeleeTrack( shieldStowKeys, shieldHolster / SHIELD_HAND_CHANGE ).wrist;
		if ( axe && weapon.GetEntity()->AxeSwingActive() ) offset+=AxeShieldPose(spawnArgs,now).wrist*(1.f-guard);
		if ( longGun ) {
			// A full-body recoil can carry the left shoulder across the centre.
			// Keep the near rail clear even as the torso twists behind it.
			offset.y += guard * Max( 0.f, 8.6f - shoulder.y - offset.y );
			offset.x += guard * .75f * (2.f - shoulder.x);
		}
		if ( now < meleeEndTime && spawnArgs.GetBool( "reprisal_bash" ) )
			offset += BashPose( spawnArgs, now - meleeStartTime ).wrist;
		if ( !dual ) {
			const bool pistol = currentWeapon == shieldPistolSlot;
			const bool plasma = !pistol && !idStr::Icmp( spawnArgs.GetString( va( "def_weapon%d", currentWeapon ) ), "weapon_plasmagun" );
			if ( pistol || plasma || reaper ) {
				// Move the hand and plate together, leaving room for the rifle's wider receiver.
				weaponGuard = PoseEase( Min( 1.0f, 2.7f * shieldRaise ) );
				offset.y += pistol ? -0.75f + 7.0f * weaponGuard : -4.75f + 7.9f * weaponGuard;
			}
		}
		if ( spawnArgs.FindKey("reprisal_pin_target") ) {
			idEntityPtr<idAI> pin;
			pin.SetSpawnId(spawnArgs.GetInt("reprisal_pin_target"));
			if ( idAI *actor=pin.GetEntity() ) {
				const float w=PoseEase((now-actor->spawnArgs.GetInt("reprisal_daze_start")-60.f)/190.f)*
					PoseEase((actor->spawnArgs.GetInt("reprisal_daze_end")-now)/250.f);
				offset+=(idVec3(21,2,-5)-offset)*w;
			}
		}
		// Blend from the actual weapon-specific guard into the striking wrist.
		if ( spawnArgs.GetBool(gloryShield) ) {
			float weight;
			const MeleePoseKey arc = GloryShieldPose(spawnArgs,now-meleeStartTime,weight);
			offset += (arc.wrist-offset)*weight;
		}
	}
	idVec3 goal;
	goal.Lerp( wrist, shoulder + offset, hold );
	idVec3 rightWrist;
	idMat3 rightAxis, palmAxis, shieldTurn, shieldPalm;
	bool posePalm = false, gripShield = false;
	if ( (dual || weaponGuard > 0.0f) && weapon.GetEntity() && animator.GetJointTransform( rightHand, now, rightWrist, rightAxis ) ) {
		const idMat3 aim = weapon.GetEntity()->WorldGripRotation( rightWrist );
		const float grip = dual ? blend : weaponGuard * PoseEase( blend );
		const idMat3 turn = grip >= 1.0f ? aim : idQuat().Slerp( mat3_identity.ToQuat(), aim.ToQuat(), grip ).ToMat3();
		animator.SetJointAxis( rightHand, JOINTMOD_WORLD_OVERRIDE, rightAxis * turn );
		worldWeaponGripped = true;
	}
	if ( reaper ) {
		PoseReaperTrigger(animator);
		worldWeaponGripped = true;
	}
	if ( longGun && !spawnArgs.FindKey(gloryStyle) )
		worldWeaponGripped = PoseShieldShotgun( animator, walkIK, *weapon.GetEntity(), rightHand, viewAngles.pitch, guard, hold );
	if ( dual && worldWeaponGripped ) {
		goal = rightWrist;
		// Two-handed idle and aim poses normally bring the barrel to the middle of the chest.
		goal.y = Max( shoulder.y + 3.0f, -rightWrist.y + 4.0f );
		if ( blend < 1.0f ) {
			const idVec3 holster = shoulder + idVec3( 0.0f, 4.0f, -21.0f );
			const idVec3 grip = goal;
			if ( blend < 0.25f ) goal.Lerp( wrist, holster, PoseEase( blend * 4.0f ) );
			else goal.Lerp( holster, grip, PoseEase( (blend - 0.25f) / 0.75f ) );
		}
		idMat3 currentPalm, mirroredPalm;
		if ( DualPalmFrame( animator, false, wrist, currentPalm ) &&
		     DualPalmFrame( animator, true, rightWrist, mirroredPalm ) ) {
			palmAxis = handAxis * currentPalm.Transpose() * mirroredPalm;
			if ( blend < 1.0f ) palmAxis = idQuat().Slerp( handAxis.ToQuat(), palmAxis.ToQuat(), blend ).ToMat3();
			posePalm = true;
		}
	} else {
		dual = NULL;
		idMat3 currentPalm;
		if ( shield > cube && shieldPoseFrame >= 0 && DualPalmFrame( animator, false, wrist, currentPalm ) ) {
			const idMat3 carry = idAngles( 0, -42.0f*(1.0f-shieldRaise), 0 ).ToMat3() * shieldOrientation.ToMat3();
			shieldPalm = ShieldPalmBasis() * carry;
			shieldTurn = currentPalm.Transpose() * shieldPalm;
			palmAxis = handAxis * shieldTurn;
			const float grip = hold;
			if ( grip < 1.0f ) palmAxis = idQuat().Slerp( handAxis.ToQuat(), palmAxis.ToQuat(), grip ).ToMat3();
			gripShield = posePalm = true;
		}
	}
	const idVec3 upper = elbow - shoulder, lower = wrist - elbow;
	idVec3 reach = goal - shoulder;
	const float length = reach.Normalize();
	goal = shoulder + reach * idMath::ClampFloat( idMath::Fabs(upper.Length()-lower.Length())+0.01f,
		upper.Length()+lower.Length()-0.01f, length );
	idVec3 bend;
	if ( !walkIK.SolveTwoBones( shoulder, goal, idVec3(-0.3f,0.8f,-1.0f), upper.Length(), lower.Length(), bend ) ) return true;
	if ( gripShield ) {
		PoseShieldFingers( animator, shieldTurn, shieldPalm, hold );
		worldShieldGripped = true;
	}
	animator.SetJointAxis( arm, JOINTMOD_WORLD_OVERRIDE, armAxis * OffhandBoneRotation( upper, bend - shoulder ) );
	animator.SetJointAxis( forearm, JOINTMOD_WORLD_OVERRIDE, forearmAxis * OffhandBoneRotation( lower, goal - bend ) );
	if ( posePalm ) animator.SetJointAxis( hand, JOINTMOD_WORLD_OVERRIDE, palmAxis );
	if ( dual ) {
		if ( animator.GetJointTransform( hand, now, wrist, handAxis ) ) dual->AlignLeftWorldModel( rightWrist, handAxis );
	}
	worldOffhandPosed = true;
	return true;
}

#include "GloryStomp.inl"
#include "BootFinish.inl"
#include "PairedFinish.inl"

bool idPlayer::UpdateAnimationControllers() {
	const bool foot = spawnArgs.FindKey(bootHit)!=NULL;
	const bool standing = (!foot || LowStrike(spawnArgs)) && spawnArgs.FindKey(gloryStyle) != NULL;
	const bool swing = standing && !spawnArgs.GetBool(gloryShield);
	const bool dual=standing && DualStrike(spawnArgs);
	if ( swing ) ReleaseGloryArm(animator,dual || spawnArgs.GetInt(gloryStyle)==idAI::GLORY_KNEE || spawnArgs.GetInt("rp_signature")==2);
	const bool baseUpdated = idActor::UpdateAnimationControllers();
	// Lead with the striking shoulder in mirrors, before either arm solves
	// for its wrist. Keep the pelvis, feet and collision hull planted.
	if ( standing && !af.IsActive() && health > 0 && !gameLocal.inCinematic ) {
		const GloryCurve k(spawnArgs,gameLocal.time-meleeStartTime);
		const float distance = (spawnArgs.GetVector(stompPoint)-renderEntity.origin).ToVec2().Length();
		const float lean = KickRamp(distance,21.f,43.f);
		const float turn = dual ? 3.f*k.load-2.f*k.drive : (swing && !k.stock ? 1.f : -1.f) * ((k.Flank()?39.f:k.Rear()?13.f:26.f)*k.drive - 13.f*k.load);
		const float pitch = (6.f+19.f*lean+(k.Seated()?24.f:0.f))*k.drive - (k.Rear()?9.f:3.f)*k.load;
		animator.SetJointAxis(animator.GetJointHandle("Waist"),JOINTMOD_WORLD,
			idAngles(0,turn,0).ToMat3()*idAngles(pitch,0,0).ToMat3());
	}
	const bool updated = PoseWorldOffhand() || baseUpdated;
	if ( gameLocal.isMultiplayer || meleeStartTime < 0 || gameLocal.time < meleeStartTime ||
	     gameLocal.time >= meleeEndTime || health <= 0 || af.IsActive() || gameLocal.inCinematic || !walkIK.IsInitialized() ||
	     spawnArgs.GetBool( "reprisal_bash" ) ) return updated;

	if ( foot ) {
		const BootMotion k(spawnArgs,gameLocal.time-meleeStartTime);
		idVec3 line = (spawnArgs.GetVector(stompPoint)-physicsObj.GetOrigin())*renderEntity.axis.Transpose();
		const float height=line.z;
		line.z=0;
		const float reach=line.Normalize();
		if ( reach>.1f ) {
			const idMat3 local(line,idVec3(-line.y,line.x,0),idVec3(0,0,1));
			const BootPath path(k,reach,height);
			const float step=k.seated ? k.drive*idMath::ClampFloat(0.f,12.f,reach-47.f) : 0.f;
			walkIK.PoseFinishKick(1,local,path.ankle,path.tilt,path.pitch,k.lift,step);
			if ( !standing || k.lift>.03f )
				animator.SetJointAxis(animator.GetJointHandle("Waist"),JOINTMOD_WORLD,
					idAngles(-9*k.drive-4*k.lift+5*k.shove,12*k.load-19*k.drive+14*k.shove,
					         7*k.lift).ToMat3());
		}
		if ( !standing || k.lift>.03f ) return true;
	}
	if ( swing ) {
		// In mirrors the held weapon is bound to the hand. Solve for the
		// same impact beat as the viewmodel with the marine's real arm span.
		const int now = gameLocal.time;
		const GloryCurve k(spawnArgs,now-meleeStartTime);
		if ( dual || k.kind==idAI::GLORY_KNEE ) {
			const float t=now-meleeStartTime;
			const float bendIn=dual ? KickRamp(k.phase,0,275)*(1-KickRamp(k.phase,510,912)) : KickRamp(t,42,270)*(1-KickRamp(t,607,844));
			const idVec3 skull=(spawnArgs.GetVector(stompPoint)-renderEntity.origin)*renderEntity.axis.Transpose();
			for ( int side=0;side<2;++side ) {
				const float s=side?-1.f:1.f;
				const jointHandle_t arm=animator.GetJointHandle(side?"Ruparm":"Luparm");
				const jointHandle_t fore=animator.GetJointHandle(side?"Rloarm":"Lloarm");
				const jointHandle_t hand=animator.GetJointHandle(side?"Rhand":"Lhand");
				idVec3 a,b,c,bend; idMat3 x,y,z;
				if ( arm<0 || fore<0 || hand<0 || !animator.GetJointTransform(arm,now,a,x) ||
				     !animator.GetJointTransform(fore,now,b,y) || !animator.GetJointTransform(hand,now,c,z) ) continue;
				const idVec3 grip=dual ? idVec3(-9-12*k.load,s*(6+15*k.load+4*k.rebound),-2+6*k.load) : idVec3(-3,s*5,1);
				idVec3 reach; reach.Lerp(c-a,skull+grip-a,bendIn);
				const float u=(b-a).Length(),v=(c-b).Length(),len=reach.Normalize();
				if ( u<1 || v<1 || len<.01f ) continue;
				const idVec3 goal=a+reach*idMath::ClampFloat(idMath::Fabs(u-v)+.04f,u+v-.04f,len);
				idVec3 pole; pole.Lerp(b-a,idVec3(-.2f,s,-.67f)*u,bendIn);
				if ( !walkIK.SolveTwoBones(a,goal,pole,u,v,bend) ) continue;
				const idMat3 foreTurn=OffhandBoneRotation(c-b,goal-bend);
				animator.SetJointAxis(arm,JOINTMOD_WORLD_OVERRIDE,x*OffhandBoneRotation(b-a,bend-a));
				animator.SetJointAxis(fore,JOINTMOD_WORLD_OVERRIDE,y*foreTurn);
				animator.SetJointAxis(hand,JOINTMOD_WORLD_OVERRIDE,z*foreTurn);
			}
			if ( dual ) return true;
			idVec3 line=skull; line.z=0;
			const float chamber=KickRamp(t,367,558)*(1-KickRamp(t,631,893));
			if ( line.Normalize()>.01f ) walkIK.PoseFrontKick(1,line,chamber,0,false);
			return true;
		}
		const jointHandle_t arm = animator.GetJointHandle("Ruparm"), forearm = animator.GetJointHandle("Rloarm");
		const jointHandle_t hand = animator.GetJointHandle("Rhand");
		idVec3 shoulder, elbow, wrist, bend;
		idMat3 a,b,c;
		if ( arm == INVALID_JOINT || forearm == INVALID_JOINT || hand == INVALID_JOINT ||
		     !animator.GetJointTransform(arm,now,shoulder,a) || !animator.GetJointTransform(forearm,now,elbow,b) ||
		     !animator.GetJointTransform(hand,now,wrist,c) ) return updated;
		const idVec3 upper = elbow-shoulder, lower = wrist-elbow;
		const float span = upper.Length()+lower.Length();
		const idVec3 spot = (spawnArgs.GetVector(stompPoint)-renderEntity.origin)*renderEntity.axis.Transpose();
		idVec3 drive = spot-shoulder;
		if ( drive.Normalize() < .01f || span < 1.f ) return updated;
		const bool hook = currentWeapon == weapon_fists || LowFist(spawnArgs);
		const MeleePoseKey pose = hook ? GloryHookPose(k) : GlorySwingPose(k);
		const float blend = KickRamp(k.phase,0,200)*(1.f-KickRamp(k.phase,745,STOMP_END));
		// Track the head only across contact. Retain the sideways velocity
		// of the wrist as it passes the head and the elbow bends again.
		const float track = KickCameraPulse(k.phase,366,450,565);
		const bool leadElbow = hook && k.Flank();
		const idVec3 arc = pose.wrist + (drive*Min(span-.6f,glorySwingContact.Length())-glorySwingContact)*(leadElbow ? .35f : 1.f)*track;
		idVec3 reach;
		reach.Lerp(wrist-shoulder,arc,blend);
		const float length = reach.Normalize();
		const idVec3 goal = shoulder+reach*idMath::ClampFloat(idMath::Fabs(upper.Length()-lower.Length())+.05f,span-.05f,length);
		// Start and finish on the actual elbow plane of the equipped weapon.
		idVec3 pole;
		const idVec3 elbowGuide = leadElbow ? idVec3(1,-.8f,.3f) : idVec3(-.25f,-1,hook ? -.7f+.55f*k.drive : -.7f);
		pole.Lerp(upper,elbowGuide*upper.Length(),blend);
		if ( !walkIK.SolveTwoBones(shoulder,goal,pole,upper.Length(),lower.Length(),bend) ) return true;
		animator.SetJointAxis(arm,JOINTMOD_WORLD_OVERRIDE,a*OffhandBoneRotation(upper,bend-shoulder));
		const idMat3 lowerTurn = OffhandBoneRotation(lower,goal-bend);
		animator.SetJointAxis(forearm,JOINTMOD_WORLD_OVERRIDE,b*lowerTurn);
		const idMat3 handTurn = hook ? lowerTurn*idRotation(vec3_origin,(goal-bend)/lower.Length(),pose.tilt.z).ToMat3()
		                             : idAngles(pose.tilt.x,pose.tilt.y,pose.tilt.z).ToMat3();
		// Preserve the two-handed pump grip on the world rig as well.
		// Read both hands from the original pose and rotate their separation
		// around the trigger, clamping the reach to the marine's arm span.
		if ( k.stock && spawnArgs.GetInt("rp_signature")==2 ) {
			const jointHandle_t lu=animator.GetJointHandle("Luparm"), lf=animator.GetJointHandle("Lloarm");
			const jointHandle_t lh=animator.GetJointHandle("Lhand");
			idVec3 s,e,w,bent;
			idMat3 u,f,h;
			if ( lu>=0 && lf>=0 && lh>=0 && animator.GetJointTransform(lu,now,s,u) &&
			     animator.GetJointTransform(lf,now,e,f) && animator.GetJointTransform(lh,now,w,h) ) {
				const float l1=(e-s).Length(),l2=(w-e).Length();
				idVec3 line=goal+(w-wrist)*handTurn-s;
				const float length=line.Normalize();
				if ( l1>1.f && l2>1.f && length>.01f ) {
					const idVec3 dst=s+line*idMath::ClampFloat(idMath::Fabs(l1-l2)+.05f,l1+l2-.05f,length);
					idVec3 guide; guide.Lerp(e-s,idVec3(-.25f,1.f,-.85f)*l1,blend);
					if ( walkIK.SolveTwoBones(s,dst,guide,l1,l2,bent) ) {
						animator.SetJointAxis(lu,JOINTMOD_WORLD_OVERRIDE,u*OffhandBoneRotation(e-s,bent-s));
						animator.SetJointAxis(lf,JOINTMOD_WORLD_OVERRIDE,f*OffhandBoneRotation(w-e,dst-bent));
						animator.SetJointAxis(lh,JOINTMOD_WORLD_OVERRIDE,h*handTurn);
					}
				}
			}
		}
		animator.SetJointAxis(hand,JOINTMOD_WORLD_OVERRIDE,c*handTurn);
		return true;
	}
	if ( spawnArgs.FindKey(gloryStyle) ) return updated;
	if ( spawnArgs.FindKey(stompKey) ) {
		const StompCurve k( gameLocal.time - meleeStartTime );
		idVec3 forward = ( spawnArgs.GetVector(stompPoint) - physicsObj.GetOrigin() ) * renderEntity.axis.Transpose();
		forward.z = 0;
		const float reach = forward.Normalize();
		if ( reach > .1f ) walkIK.PoseFrontKick( 1, forward, k.lift, k.drive, false, reach );
		return true;
	}

	const float rate = KickRate( spawnArgs );
	const float age = ( gameLocal.time - meleeStartTime ) * rate;
	const float duration = ( meleeEndTime - meleeStartTime ) * rate;
	const bool sprint = spawnArgs.GetBool( "reprisal_sprint_kick" );
	const float brace = KickContactMix( spawnArgs, meleeStartTime, age, sprint );
	const int chamber = sprint ? 105 : 83;
	const int impact = sprint ? POWER_IMPACT : 160;
	const float release = sprint ? POWER_RELEASE + POWER_HOLD * brace : 200.0f + 190.0f * brace;
	const float rechamber = release + ( sprint ? 175 : 140 );
	const float lift = KickRamp( age, 0, chamber ) * ( 1.0f - KickRamp( age, release + 55, duration ) );
	const float compression = brace * KickCameraPulse( age, impact + 12, impact + 47, impact + 112 );
	const float extend = KickRamp( age, chamber, impact ) * ( 1.0f - KickRamp( age, release, rechamber ) ) - 0.075f * compression;
	idVec3 forward = viewAngles.ToMat3()[0] * renderEntity.axis.Transpose();
	forward.z = 0;
	if ( forward.Normalize() > 0.01f ) walkIK.PoseFrontKick( sprint ? 0 : 1, forward, lift, extend, sprint );
	return true;
}

void idPlayer::ApplyKickCamera( renderView_t& view ) const {
	if(view.viewID==entityNumber+1 && !pm_thirdPerson.GetBool() && !g_skipViewEffects.GetBool() && !gameLocal.inCinematic && health>0) {
		const int ms=gameLocal.time-spawnArgs.GetInt("rp_lift_start","-8000");
		const int fly=gameLocal.time-spawnArgs.GetInt("rp_throw_start","-8000");
		if((ms>=0 && ms<872) || (fly>=0 && fly<557)) {
			const float held=PoseEase(ms/224.f)*(1-PoseEase((ms-621)/208.f));
			const float impact=PoseEase(ms/98.f)*(1-PoseEase((ms-98)/173.f));
			const float toss=PoseEase(fly/88.f)*(1-PoseEase((fly-89)/458.f));
			view.viewaxis=idAngles(-4.2f*held+1.9f*impact-4.9f*toss,1.3f*held,-2.8f*held+2.2f*toss).ToMat3()*view.viewaxis;
		}
	}
	if ( currentWeapon == FIRE_AXE_SLOT && view.viewID==entityNumber+1 && !pm_thirdPerson.GetBool() &&
	     !g_skipViewEffects.GetBool() && !gameLocal.inCinematic && health>0 && spawnArgs.FindKey("reprisal_axe_swing") ) {
		const float age=KickRenderAge(spawnArgs.GetInt("reprisal_axe_swing"),RemakeRenderFraction());
		if ( age>=0 && age<1250 ) {
			const int stroke=spawnArgs.GetInt("reprisal_axe_dir");
			const float s=stroke==1 ? -1.f : stroke==5 ? .03f : stroke==2 ? .14f : 1.f;
			const float load=KickCameraPulse(age,0,164,309);
			const float arc=KickCameraPulse(age,171,333,720);
			const float contact=KickRenderAge(spawnArgs.GetInt("reprisal_axe_bite","-1000"),RemakeRenderFraction());
			const float jolt=KickCameraPulse(contact,0,31,132)-.37f*KickCameraPulse(contact,66,119,246);
			const float power=idMath::ClampFloat(0,1.3f,g_kickAmplitude.GetFloat()*10000.f);
			const float chop=stroke==1?.38f:stroke==2?1.32f:stroke==3?2.45f:stroke==4?-1.26f:stroke==5?2.72f:1.f;
			if ( stroke==5 ) {
				const float slam=KickCameraPulse(age,221,432,930);
				const int drop=spawnArgs.GetInt("reprisal_axe_drop","-1");
				float follow=0.f;
				if ( drop>=spawnArgs.GetInt("reprisal_axe_swing") ) {
					const float tilt=AxeDropTilt(view.viewaxis[0],physicsObj.GetGravityNormal());
					follow=idMath::ClampFloat(-14.f,23.f,11.f+tilt)*PoseEase((age-300.f)/123.f)*
						(1.f-PoseEase((age-512.f)/308.f))*PoseEase(1.f+5.f*(view.viewaxis[0]*physicsObj.GetGravityNormal()));
				}
				view.vieworg+=idVec3(1.7f*slam,0,-2.35f*slam)*power*view.viewaxis;
				// The general melee kick below already supplies the impact pulse.
				view.viewaxis=idAngles((9.f*slam+follow+2.35f*jolt)*power,0,0).ToMat3()*view.viewaxis;
			}
			if ( stroke==3 ) {
				const float drive=KickCameraPulse(age,108,322,695);
				view.vieworg+=idVec3(1.55f*drive,0,.65f*load-1.42f*drive)*power*view.viewaxis;
			}
			if ( spawnArgs.GetInt("reprisal_axe_lodge","-1")>=spawnArgs.GetInt("reprisal_axe_swing") ) {
				const float brace=KickCameraPulse(contact,42,339,466);
				const float tear=KickCameraPulse(contact,379,482,672)-.25f*KickCameraPulse(contact,525,688,847);
				view.vieworg+=idVec3(.78f*brace-1.77f*tear, .42f*s*(brace-tear),-.75f*brace+.72f*tear)*power*view.viewaxis;
				view.viewaxis=(idAngles(2.5f*brace-4.1f*tear,s*(brace-1.5f*tear),s*(1.9f*brace-3.f*tear))*power).ToMat3()*view.viewaxis;
			}
			view.vieworg+=idVec3(-.55f*load+.92f*arc-.47f*jolt,s*(.42f*arc-.28f*load),chop*(.3f*load-.55f*arc))*power*view.viewaxis;
			view.viewaxis=(idAngles(chop*(-1.45f*load+1.9f*arc-1.6f*jolt),s*(-1.1f*load+1.4f*arc-.7f*jolt),
			                        s*(1.55f*load-2.15f*arc+1.12f*jolt))*power).ToMat3()*view.viewaxis;
		}
	}
	if ( shieldGuard && spawnArgs.FindKey("reprisal_ram_start") && view.viewID==entityNumber+1 &&
	     !pm_thirdPerson.GetBool() && !g_skipViewEffects.GetBool() ) {
		const float t=KickRenderAge(spawnArgs.GetInt("reprisal_ram_start"),RemakeRenderFraction());
		const float dip=KickCameraPulse(t,0,82,239), lean=KickCameraPulse(t,27,178,680);
		const float scale=idMath::ClampFloat(0,1.4f,g_kickAmplitude.GetFloat()*10000);
		view.vieworg+=idVec3(.64f*lean,0,-1.7f*dip-.65f*lean)*scale*view.viewaxis;
		view.viewaxis=(idAngles(1.6f*dip-.6f*lean,0,-1.55f*lean)*scale).ToMat3()*view.viewaxis;
	}
	const float pounce=KickRenderAge(spawnArgs.GetInt("reprisal_pounce_at","-1000"),RemakeRenderFraction());
	if ( pounce>=0 && pounce<752 && view.viewID==entityNumber+1 && !pm_thirdPerson.GetBool() &&
	     !g_skipViewEffects.GetBool() && HasMeleeControl() && !spawnArgs.FindKey(stompKey) ) {
		const float compress=KickCameraPulse(pounce,0,49,157);
		const float push=KickCameraPulse(pounce,71,172,333);
		const float recover=KickCameraPulse(pounce,227,349,506);
		const float scale=idMath::ClampFloat(0,1.4f,g_kickAmplitude.GetFloat()*10000);
		const float follow=KickCameraPulse(pounce,207,423,752);
		const idAngles recoil(-4.3f*compress+3.1f*push-.7f*recover+7.8f*follow,1.4f*compress-.9f*push,
			-3.1f*compress+1.9f*push-.45f*recover);
		view.vieworg+=idVec3(-1.45f*compress+1.1f*push,.45f*compress,-1.1f*compress+.32f*push)*scale*view.viewaxis;
		view.viewaxis=(recoil*scale).ToMat3()*view.viewaxis;
	}
	if ( spawnArgs.FindKey("reprisal_guard_brace") && !pm_thirdPerson.GetBool() && !g_skipViewEffects.GetBool() ) {
		const float age=gameLocal.time-spawnArgs.GetInt("reprisal_guard_brace");
		if ( age>=0 && age<385.f ) {
			const float j=KickCameraPulse(age,0,62,264)-.21f*KickCameraPulse(age,150,246,385);
			view.viewaxis=idAngles(-4.3f*j,-2.f*j,3.8f*j).ToMat3()*view.viewaxis;
			view.vieworg+=idVec3(-1.3f*j,.45f*j,-1.7f*j)*view.viewaxis;
		}
	}
	const float elapsed = KickRenderAge( meleeStartTime, RemakeRenderFraction() );
	if ( elapsed < 0 || elapsed >= meleeEndTime - meleeStartTime || view.viewID != entityNumber + 1 ||
	     pm_thirdPerson.GetBool() || g_skipViewEffects.GetBool() || !HasMeleeControl() ) return;
	if ( BootBeat(spawnArgs) || spawnArgs.FindKey(gloryStyle) || spawnArgs.FindKey(stompKey) ) {
		const idVec3 from=view.vieworg;
		const idMat3 axis=view.viewaxis;
		const float weight=g_gloryCamera.GetInteger()*.01f;
		if ( weight<=0 ) return;
		if ( BootBeat(spawnArgs) ) BootCamera(view,spawnArgs,elapsed);
		else if ( spawnArgs.FindKey(gloryStyle) ) GloryCamera(view,spawnArgs,elapsed,currentWeapon == weapon_fists);
		else StompCamera(view,spawnArgs,elapsed);
		if ( weight<1 ) {
			view.vieworg=from+(view.vieworg-from)*weight;
			idQuat turn;
			turn.Slerp(axis.ToQuat(),view.viewaxis.ToQuat(),weight);
			view.viewaxis=turn.ToMat3();
		}
		return;
	}
	const bool sprint = spawnArgs.GetBool( "reprisal_sprint_kick" );
	const float time = elapsed * KickRate( spawnArgs );
	if ( spawnArgs.GetBool( "reprisal_bash" ) ) {
		const float t = BashTime( spawnArgs, elapsed );
		const float load = KickCameraPulse( t, 0, 100, POWER_IMPACT );
		const float drive = KickCameraPulse( t, 104, POWER_IMPACT, 320 );
		const float jolt = spawnArgs.GetBool( "remake_kick_contact" ) ? KickCameraPulse( t, POWER_IMPACT, 223, 306 ) : 0;
		const float settle = KickCameraPulse( t, POWER_RELEASE, 510, 750 );
		const idAngles tilt( -1.3f*load + 2.3f*drive - 3.5f*jolt + .48f*settle,
			.94f*load - 1.1f*drive + .54f*jolt, -1.4f*load + 1.9f*drive - 1.35f*jolt - .55f*settle );
		view.viewaxis = ( tilt * idMath::ClampFloat( 0.0f, 2.0f, g_kickAmplitude.GetFloat() * 10000.0f ) ).ToMat3() * view.viewaxis;
		return;
	}
	const float brace = KickContactMix( spawnArgs, meleeStartTime, time, sprint );
	const float chamber = sprint ? 105.0f : 83.0f, strike = sprint ? 180.0f : 160.0f;
	const float windup = KickCameraPulse( time, 0, chamber, strike );
	const float drive = KickCameraPulse( time, chamber, strike, sprint ? 365 : 330 );
	const float spring = brace * KickCameraPulse( time, strike + 8, strike + 48, strike + 195 );
	const float missLower = KickCameraPulse( time, sprint ? 335 : 200, sprint ? 510 : 365, sprint ? 865 : 680 );
	const float hitLower = KickCameraPulse( time, sprint ? 550 : 390, sprint ? 745 : 550, sprint ? 1080 : 860 );
	const float lower = missLower + ( hitLower - missLower ) * brace;
	const float side = sprint ? 1.0f : -1.0f;
	const float scale = idMath::ClampFloat( 0.0f, 2.0f, g_kickAmplitude.GetFloat() * 10000.0f );
	const idAngles tilt( (sprint ? -1.55f : -0.95f) * windup + (sprint ? 2.95f : 1.85f) * drive -
	                     (sprint ? 2.65f : 1.85f) * spring + 0.48f * lower,
	                     side * ( -0.40f * windup + 0.44f * drive - 0.16f * spring ),
	                     side * ( 1.12f * windup - 1.24f * drive - 0.48f * spring + 0.39f * lower ) );
	view.viewaxis = ( tilt * scale ).ToMat3() * view.viewaxis;
}

static idBrittleFracture *KickWindow( const trace_t &hit ) {
	if ( hit.fraction >= 1 ) return NULL;
	idEntity *entity = gameLocal.entities[hit.c.entityNum];
	if ( !entity || !entity->IsType( idBrittleFracture::Type ) ) return NULL;
	idBrittleFracture *pane = static_cast<idBrittleFracture *>( entity );
	return pane->IsBreakableGlass() ? pane : NULL;
}

bool idPlayer::TraceKickProp( trace_t &hit, const idVec3 &viewOrigin, const idMat3 &axis, float reach ) const {
	const idVec3 up = -physicsObj.GetGravityNormal();
	const idVec3 start = physicsObj.GetOrigin() + up * 27.0f;
	const idBounds boot( idVec3( -7, -7, -7 ), idVec3( 7, 7, 7 ) );
	gameLocal.clip.TraceBounds( hit, start, start + axis[0] * reach, boot, MASK_SHOT_BOUNDINGBOX, this );
	bool found = hit.fraction < 1 && (idMoveable::IsKickFurniture( gameLocal.entities[hit.c.entityNum] ) ||
		Station::IsVendor(gameLocal.entities[hit.c.entityNum]));
	// Remaining pieces of a fractured pane have render-model collision only.
	const idVec3 levels[] = { start, viewOrigin - up * 12.0f };
	for ( const idVec3 &level : levels ) {
		trace_t glass;
		gameLocal.clip.TraceBounds( glass, level, level + axis[0] * reach, boot, MASK_SHOT_BOUNDINGBOX | CONTENTS_RENDERMODEL, this );
		if ( ( KickWindow( glass ) || (glass.fraction<1 && Station::IsVendor(gameLocal.entities[glass.c.entityNum])) ) && ( !found || glass.fraction < hit.fraction ) ) {
			hit = glass;
			found = true;
		}
	}
	return found;
}

idProjectile *idPlayer::GrenadeAtBoot() const {
	if ( gameLocal.isMultiplayer || viewAngles.pitch < -17 ) return NULL;
	const idVec3 toe=physicsObj.GetOrigin()-physicsObj.GetGravityNormal()*10.f;
	const idMat3 aim=idAngles(0,viewAngles.yaw,0).ToMat3()*physicsObj.GetGravityAxis();
	idProjectile *nearest=NULL;
	float best=Square(67.f);
	// A resting grenade may have zero contents. Query on boot contact
	// only, never on a frame tick and never through doors or glass.
	for ( idEntity *e=gameLocal.spawnedEntities.Next(); e; e=e->spawnNode.Next() ) {
		if ( !e->IsType(idProjectile::Type) ) continue;
		idProjectile *grenade=static_cast<idProjectile*>(e);
		if ( !grenade->LooseGrenade() ) continue;
		const idVec3 p=e->GetPhysics()->GetOrigin(), delta=p-toe;
		const float along=delta*aim[0], side=idMath::Fabs(delta*aim[1]), h=delta*aim[2];
		if ( along < -4 || h < -13 || h>24 || side>Min(17.f,9.f+along*.25f) || delta.LengthSqr()>=best ) continue;
		trace_t sweep;
		if ( gameLocal.clip.TracePoint(sweep,toe,p,MASK_SHOT_BOUNDINGBOX,this) && sweep.c.entityNum!=e->entityNumber ) continue;
		nearest=grenade;
		best=delta.LengthSqr();
	}
	return nearest;
}

void idPlayer::UpdateKickInput( bool pressed ) {
	if(pressed && gameLocal.time<spawnArgs.GetInt("rp_held_until") && HasMeleeControl()) {
		idEntityPtr<idAI> foe; foe.SetSpawnId(spawnArgs.GetInt("rp_gripped_by"));
		if(foe.GetEntity() && foe.GetEntity()->CounterGrip(*this)) {
			kickHoldStart=-1;
			spawnArgs.SetInt(COUNTER_UNTIL,gameLocal.time+110);
			StartKick(false);return;
		}
	}
	if ( spawnArgs.FindKey("reprisal_ram_start") ) { kickHoldStart=-1; return; }
	const int recovery = Max( idMath::Ftoi(KICK_RECOVERY_MS / KickRate(spawnArgs) + 0.5f), meleeEndTime - meleeStartTime );
	const int elapsed = gameLocal.time - meleeStartTime;
	if ( !HasMeleeControl() || quickStart >= 0 || ( elapsed >= 0 && elapsed < recovery ) || ( usercmd.flags & UCF_KICK_CANCELLED ) ) {
		kickHoldStart = -1;
		return;
	}
	const bool planted = physicsObj.HasGroundContacts() && !physicsObj.IsCrouching() &&
		!physicsObj.OnLadder() && !noclip && usercmd.upmove >= 0;
	const bool held = ( usercmd.flags & UCF_KICK_HELD ) != 0;
	if ( pressed ) {
		if ( shieldGuard ) {
			kickHoldStart = -1;
			if ( GrenadeAtBoot() ) { StartKick(false); return; }
			StartKick( true, true );
			return;
		}
		idVec3 travel = physicsObj.GetLinearVelocity() - physicsObj.GetPushedLinearVelocity();
		const idVec3 down = physicsObj.GetGravityNormal();
		travel -= down * ( travel * down );
		const bool running = planted && ( usercmd.buttons & BUTTON_RUN ) && ( usercmd.forwardmove || usercmd.rightmove ) &&
			bobFrac >= 0.5f && travel.LengthSqr() > Square( pm_walkspeed.GetFloat() );
		if ( running || !planted || !held ) {
			kickHoldStart = -1;
			StartKick( running );
		} else {
			kickHoldStart = gameLocal.time;
		}
		return;
	}
	const bool charged = gameLocal.time - kickHoldStart >= POWER_KICK_HOLD_MS;
	if ( held && planted && !charged ) return;
	kickHoldStart = -1;
	if ( planted ) StartKick( charged );
}

void idPlayer::StartKick( bool sprint, bool bash ) {
	const bool peaceful = !CanMelee();
	bool prop = false;
	if ( peaceful ) {
		if ( !HasMeleeControl() || !gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) return;
		const idDict *kick = gameLocal.FindEntityDefDict( KICK_DAMAGE, false );
		idVec3 origin;
		idMat3 axis;
		GetViewPos( origin, axis );
		trace_t hit;
		prop = kick && TraceKickProp( hit, origin, axis, kick->GetFloat( "melee_distance", "76" ) );
		if ( !prop && !FacingPeacefulMirror() ) return;
	}
	if ( bash && ( !shieldGuard || peaceful ) ) return;
	const bool counter = !peaceful && gameLocal.time < spawnArgs.GetInt( COUNTER_UNTIL );
	const float cost = counter ? 0.0f : ( sprint ? SPRINT_KICK_STAMINA_COST : KICK_STAMINA_COST );
	if ( stamina < cost ) {
		return;
	}
	if ( weapon.GetEntity() ) weapon.GetEntity()->CancelInspection();
	// Commit on attack start, even on a miss. The impact event may arrive after the deadline.
	if ( counter ) {
		spawnArgs.Delete( COUNTER_UNTIL );
		spawnArgs.SetBool( COUNTER_KICK, true );
	} else {
		spawnArgs.Delete( COUNTER_KICK );
		stamina -= cost;
		lastExertionTime = gameLocal.time;
	}
	parryUntil = 0;
	meleeStartTime = gameLocal.time;
	const float rate = MeleeAttackRate();
	spawnArgs.SetBool( "reprisal_bash", bash );
	spawnArgs.SetBool("reprisal_sweep",!peaceful && !bash && !sprint && physicsObj.IsCrouching() &&
		physicsObj.HasGroundContacts() && !physicsObj.OnLadder());
	if ( bash ) spawnArgs.SetInt( "reprisal_bash_slot", currentWeapon );
	spawnArgs.SetFloat( "reprisal_kick_rate", rate );
	spawnArgs.SetBool( "reprisal_sprint_kick", sprint );
	spawnArgs.SetBool( "reprisal_mirror_kick", peaceful );
	spawnArgs.Delete( "remake_kick_contact" );
	spawnArgs.Delete( "reprisal_kick_contact_time" );
	spawnArgs.SetInt( "melee_start_time", meleeStartTime );
	PlayMeleeAnimation();
	SendCoopKick();
	// Check the remaining reserve once the active strike has its end time.
	if ( shieldGuard ) CheckShieldStamina();
	StartSoundShader( declManager->FindSound( "fist_whoosh" ), SND_CHANNEL_BODY2, 0, CoopScenery::Host(), NULL );
	// Resolve peaceful mirror kicks at full extension. The impact handler
	// keeps damage disabled in non-combat zones.
	PostEventMS( bash ? &EV_Player_ShieldBashImpact : &EV_Player_MeleeImpact, idMath::Ftoi( (sprint ? POWER_IMPACT : 160) / rate + 0.5f ) );
}


// Scripted first-person finishers (optional addon) run on the server. Their
// animation cues live in the player's keys, so forward the visible ones.
void idPlayer::CoopFinisherKey( const char *key, const char *value ) {
	const bool leg = !idStr::Icmp( key, "glory_leg" );
	if ( leg ) {
		// Damage comes from the script; show only the kick that has already landed.
		parryUntil = 0;
		meleeStartTime = gameLocal.time;
		spawnArgs.SetInt( "melee_start_time", meleeStartTime );
		spawnArgs.SetBool( "reprisal_bash", false );
		spawnArgs.SetBool( "reprisal_sweep", false );
		spawnArgs.SetFloat( "reprisal_kick_rate", 1.0f );
		spawnArgs.SetBool( "reprisal_sprint_kick", !idStr::Icmp( value, SPRINT_KICK_VIEW_MODEL ) );
		spawnArgs.Delete( "reprisal_kick_contact_time" );
		spawnArgs.SetBool( "remake_kick_contact", true );
		PlayMeleeAnimation();
	}
	if ( !gameLocal.isServer ) return;
	if ( !idStr::Icmp( key, "glory_quick" ) ) {
		// A lost script thread must never leave the player invulnerable.
		coopFinisherUntil = atoi( value ) ? gameLocal.time + 6000 : 0;
	} else if ( !leg && ( idStr::Icmp( key, "glory_punch" ) || !*value ) ) {
		// The server's weapon clears its cue at once; the client's weapon clears its own.
		return;
	}
	idBitMsg msg;
	byte buffer[MAX_EVENT_PARAM_SIZE];
	msg.Init( buffer, sizeof( buffer ) );
	msg.WriteString( key );
	msg.WriteString( value );
	ServerSendEvent( EVENT_COOP_FINISHER_KEY, &msg, false, -1 );
}

void idPlayer::Event_ImpKickCheck() {
	// Saves from the assisted version can still contain this queued event.
}

static float KickImpulseScale( const idPlayer &player ) {
	const float base = player.spawnArgs.GetBool( "reprisal_sprint_kick" ) ? SPRINT_KICK_STRENGTH : 1.0f;
	return base * ( HasSteroid( player, MED_STRENGTH ) ? MED_KICK_IMPULSE_FACTOR : 1.0f );
}

// Tune knockback separately from damage. Use the combat class, not the
// ragdoll mass, which can change during the killing blow.
static bool LightKickTarget( const idEntity &actor ) {
	if ( !CoopScenery::Gore() || actor.spawnArgs.GetBool("boss") || actor.spawnArgs.GetBool("big_monster") ||
	     actor.spawnArgs.GetBool("reprisal_portal_baron") ) return false;
	const char *def=actor.GetEntityDefName();
	const char *script=actor.spawnArgs.GetString("scriptobject");
	if ( !idStr::Icmpn(def,"monster_zombie_commando",23) || !idStr::Icmpn(def,"monster_zombie_fat",18) ) return false;
	return !idStr::Icmpn(def,"monster_zombie_",15) || !idStr::Icmpn(def,"monster_zsec_",13) ||
	       !idStr::Icmp(script,"monster_demon_imp") || !idStr::Icmp(script,"monster_demon_maggot") ||
	       !idStr::Icmp(script,"monster_demon_wraith") || !idStr::Icmp(script,"monster_demon_trite");
}

// Full forward sprint behind a raised plate. Use the normal player
// collision solver and one local query per tick only during the rush.
void idPlayer::UpdateShieldCharge() {
	const int now=gameLocal.time;
	const bool input=(usercmd.buttons & BUTTON_RUN) && (usercmd.buttons & BUTTON_6) && usercmd.forwardmove>80;
	if ( !input && !spawnArgs.FindKey("reprisal_ram_latched") && !spawnArgs.FindKey("reprisal_ram_start") ) return;
	if ( !input ) spawnArgs.Delete("reprisal_ram_latched");
	const bool valid=input && (cvarSystem->GetCVarBool("g_allowCharge") && cvarSystem->GetCVarInteger("g_campaignStyle")!=2) && CoopScenery::GoreRules() && shieldGuard && !ShieldBashActive() && !noclip &&
		CanMelee() && !weapon.GetEntity()->IsReloading() && quickStart<0 && !physicsObj.OnLadder() &&
		physicsObj.HasGroundContacts() && !physicsObj.IsCrouching() && usercmd.upmove==0 && !spawnArgs.FindKey(stompKey);
	if ( !valid ) {
		spawnArgs.Delete("reprisal_ram_start");
		return;
	}
	const idMat3 aim=idAngles(0,viewAngles.yaw,0).ToMat3()*physicsObj.GetGravityAxis();
	const idVec3 center=physicsObj.GetOrigin()+aim[2]*32.f;
	auto inPath=[&](idEntity *actor,float reach) {
		if ( !actor->IsType(idAI::Type) || actor->health<=0 || actor->IsHidden() || !actor->fl.takedamage ||
		     actor->cinematic || actor->GetBindMaster() || static_cast<idAI*>(actor)->team==team ||
		     static_cast<idAI*>(actor)->IsActiveAF() || actor->spawnArgs.GetInt("reprisal_trample_rise") ||
		     !LightKickTarget(*actor) ) return false;
		const idVec3 pos=actor->GetPhysics()->GetAbsBounds().GetCenter(), d=pos-center;
		if ( d*aim[0]<1 || d*aim[0]>reach || idMath::Fabs(d*aim[1])>32 || idMath::Fabs(d*aim[2])>31 ) return false;
		trace_t check;
		return !gameLocal.clip.TracePoint(check,center,pos,MASK_SHOT_BOUNDINGBOX,this) || check.c.entityNum==actor->entityNumber;
	};
	if ( !spawnArgs.FindKey("reprisal_ram_start") ) {
		const float cost=StaminaCapacity()*.25f;
		if ( shieldRaise<.78f || spawnArgs.GetBool("reprisal_ram_latched") || now<spawnArgs.GetInt("reprisal_ram_next") ||
		     stamina<cost+SHIELD_MIN_GUARD_FRACTION*StaminaCapacity() || physicsObj.GetLinearVelocity()*aim[0]<130 ) return;
		// Do not consume the rush crossing an empty corridor. Sample the
		// approach at most ten times per second while sprinting in guard.
		if ( now<spawnArgs.GetInt("reprisal_ram_scan") ) return;
		spawnArgs.SetInt("reprisal_ram_scan",now+100);
		idEntity *lane[48];
		const int nearby=gameLocal.clip.EntitiesTouchingBounds(idBounds(center+aim[0]*52.f).Expand(56.f),CONTENTS_BODY,lane,48);
		bool ready=false;
		for ( int i=0;i<nearby && !ready;++i ) ready=inPath(lane[i],104.f);
		if ( !ready ) return;
		stamina-=cost;
		lastExertionTime=now;
		spawnArgs.SetInt("reprisal_ram_start",now);
		spawnArgs.SetInt("reprisal_ram_next",now+1400);
		spawnArgs.SetBool("reprisal_ram_latched",true);
		kickHoldStart=-1;
		StartSoundShader(declManager->FindSound("fist_whoosh"),SND_CHANNEL_BODY2,0,CoopScenery::Host(), NULL);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Shield charge start %i stamina %.1f\n",now,stamina);
	}
	const int start=spawnArgs.GetInt("reprisal_ram_start");
	const int age=now-start;
	if ( age>=680 || age<0 || (age>150 && physicsObj.GetLinearVelocity()*aim[0]<36.f) ) {
		spawnArgs.Delete("reprisal_ram_start");
		return;
	}
	usercmd.buttons &= ~BUTTON_ATTACK;
	idEntity *nearby[64];
	const int count=gameLocal.clip.EntitiesTouchingBounds(idBounds(center+aim[0]*29.f).Expand(40.f),CONTENTS_BODY,nearby,64);
	for ( int i=0;i<count;i++ ) {
		idEntity *obj=nearby[i];
		if ( obj->spawnArgs.GetInt("reprisal_ram_hit","-1")==start || !inPath(obj,54.f) ) continue;
		idAI *victim=static_cast<idAI*>(obj);
		idEntityPtr<idAI> ref;
		ref=victim;
		const idVec3 point=victim->GetPhysics()->GetAbsBounds().GetCenter();
		const idVec3 dist=point-center;
		victim->spawnArgs.SetInt("reprisal_ram_hit",start);
		const idVec3 push=aim[0]*.80f+aim[1]*((dist*aim[1])>=0 ? .60f : -.60f);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Shield charge impact %s %i\n",victim->GetName(),age);
		victim->Damage(this,this,push,KICK_DAMAGE,.65f,INVALID_JOINT);
		if ( ref.GetEntity() && victim->health>0 && !victim->BeginImpactFall(push*252.f+aim[2]*61.f) ) {
			victim->StartBootPush(push,54,280);
			victim->TrackKickImpact(push);
		}
		if ( now>=spawnArgs.GetInt("reprisal_ram_sound") ) {
			spawnArgs.SetInt("reprisal_ram_sound",now+104);
			StartSoundShader(declManager->FindSound("reprisal_bash_enemy"),SND_CHANNEL_BODY2,0,CoopScenery::Host(), NULL);
			AddShieldImpact(idVec3(1,0,0),.55f,idVec3(1,.72f,.33f),&point,false);
		}
	}
}

static idEntity *KickBody( idEntity *surface ) {
	if ( surface && surface->IsType( idAFAttachment::Type ) ) {
		idEntity *body = static_cast<idAFAttachment *>( surface )->GetBody();
		if ( body && body->IsType( idActor::Type ) ) return body;
	}
	return surface;
}

static bool LivingKickEnemy( const trace_t &hit, const idPlayer &player ) {
	if ( hit.fraction >= 1 ) return false;
	idEntity *body = KickBody( gameLocal.entities[hit.c.entityNum] );
	return body && body->IsType( idAI::Type ) && body->health > 0 && !body->IsHidden() &&
	       static_cast<idAI *>( body )->team != player.team;
}

void idPlayer::Event_ShieldBashImpact() {
	// Legacy queued events have no active swing. Recheck ownership and the
	// current weapon at contact, including when loading a mid-swing save.
	if ( !spawnArgs.GetBool( "reprisal_bash" ) || spawnArgs.GetBool( "remake_kick_contact" ) ||
	     gameLocal.time < meleeStartTime || gameLocal.time >= meleeEndTime || !CanDisplayShield() ||
	     currentWeapon != spawnArgs.GetInt( "reprisal_bash_slot" ) || weapon.GetEntity()->IsReloading() ) return;
	const idDict *damage = gameLocal.FindEntityDefDict( KICK_DAMAGE, false );
	if ( !damage ) return;
	idVec3 origin;
	idMat3 axis;
	GetViewPos( origin, axis );
	const idVec3 up = -physicsObj.GetGravityNormal();
	const idVec3 center = origin - up * 13.0f;
	const float reach = damage->GetFloat( "melee_distance", "76" ) - 10.0f;
	const idBounds palm( idVec3(-5,-5,-5), idVec3(5,5,5) );
	// Fan out from one origin. Each strip stops at its first obstruction.
	// Prioritize a live enemy over scenery, and resolve only one contact.
	trace_t hit;
	hit.fraction = 1.0f;
	bool enemy = false;
	const idVec2 face[] = { idVec2(0,0), idVec2(0,-12), idVec2(10,0), idVec2(-10,0), idVec2(10,-12), idVec2(-10,-12) };
	for ( const idVec2 &p : face ) {
		trace_t trace;
		const idVec3 end = center + axis[0] * reach + axis[1] * p.x + axis[2] * p.y;
		gameLocal.clip.TraceBounds( trace, center, end, palm, MASK_SHOT_BOUNDINGBOX, this );
		trace_t pane;
		gameLocal.clip.TraceBounds( pane, center, end, palm, CONTENTS_RENDERMODEL, this );
		if ( pane.fraction < trace.fraction && KickWindow( pane ) ) trace = pane;
		if ( trace.fraction >= 1.0f || (trace.c.material && (trace.c.material->GetSurfaceFlags() & SURF_NOIMPACT) && !KickWindow(trace)) ) continue;
		const bool live = LivingKickEnemy( trace, *this );
		if ( (live && !enemy) || (live == enemy && trace.fraction < hit.fraction) ) {
			hit = trace;
			enemy = live;
		}
	}
	if ( hit.fraction < 1.0f ) {
		ApplyKickHit( hit, axis, up, *damage );
		if ( spawnArgs.GetBool( "remake_kick_contact" ) ) {
			// Classify the target before damage can remove it. The impact takes
			// over the swing channel even if the victim vanished on this frame.
			if ( enemy && gameLocal.world ) gameLocal.world->StainGuard(*this);
			const char *cue = enemy ? "reprisal_bash_enemy" : "remake_shield_melee";
			StartSoundShader( declManager->FindSound( cue ), SND_CHANNEL_BODY2, 0, CoopScenery::Host(), NULL );
			if ( enemy && HasWeaponModule(SHIELD_COIL_OWNER) ) {
				StartSoundShader( declManager->FindSound( "reprisal_shield_coil_contact" ), SND_CHANNEL_ANY, 0, CoopScenery::Host(), NULL );
			}
			if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Shield contact %s\n", cue );
			AddShieldImpact( idVec3(1,0,0), .8f, idVec3(1,.72f,.33f), &hit.c.point, false );
		}
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Shield bash: age %d contact %d target %d\n",
		gameLocal.time - meleeStartTime, spawnArgs.GetBool( "remake_kick_contact" ), hit.fraction < 1 ? hit.c.entityNum : -1 );
}

void idPlayer::Event_MeleeImpact()
{
	if( !HasMeleeControl() || spawnArgs.GetBool( "remake_kick_contact" ) )
	{
		return;
	}
	idVec3 origin;
	idMat3 axis;
	GetViewPos( origin, axis );
	const idVec3 up = -physicsObj.GetGravityNormal();
	if ( idProjectile *grenade=GrenadeAtBoot() ) {
		const bool heavy=spawnArgs.GetBool("reprisal_sprint_kick");
		const idVec3 aim=idAngles(0,viewAngles.yaw,0).ToForward()*physicsObj.GetGravityAxis();
		grenade->BootGrenade(*this,aim*(heavy ? 910.f : 660.f)+up*(heavy ? 284.f : 207.f));
		ConfirmKickContact();
		StartSoundShader(declManager->FindSound("remake_shield_melee"),SND_CHANNEL_BODY,0,CoopScenery::Host(), NULL);
		return;
	}
	const bool low=spawnArgs.GetBool("reprisal_sweep");
	if ( low ) axis=idAngles(0,viewAngles.yaw,0).ToMat3()*physicsObj.GetGravityAxis();
	const idVec3 start = low ? physicsObj.GetOrigin()+up*12.f : origin - up * 12.0f;
	const idDict* damageDef = gameLocal.FindEntityDefDict( KICK_DAMAGE, false );
	if( !damageDef )
	{
		return;
	}
	const float reach = low ? 57.f : damageDef->GetFloat( "melee_distance", "76" );
	trace_t hit, prop;
	const bool hitsProp = TraceKickProp( prop, origin, axis, reach );
	if(!low && !hitsProp) {
		trace_t glass;
		gameLocal.clip.TracePoint(glass,origin,origin+axis[0]*reach,MASK_SHOT_RENDERMODEL,this);
		if(glass.fraction<1.f && gameLocal.world->HitMirror(glass.c,true)) {
			ConfirmKickContact();
			return;
		}
	}
	if ( !CanMelee() ) {
		if ( spawnArgs.GetBool( "reprisal_mirror_kick" ) && gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) && hitsProp )
			ApplyKickHit( prop, axis, up, *damageDef );
		return;
	}
	const idBounds sweep( idVec3( -7, -7, -7 ), idVec3( 7, 7, 7 ) );
	gameLocal.clip.TraceBounds( hit, start, start + axis[0] * reach, sweep, MASK_SHOT_BOUNDINGBOX, this );
	const trace_t chest = hit;
	// The boot can strike a sleeping body in front of the first obstruction.
	trace_t corpse;
	gameLocal.clip.TraceBounds( corpse, start, start + axis[0] * reach, sweep, CONTENTS_CORPSE, this );
	if ( corpse.fraction < hit.fraction ) {
		idEntity *contact = gameLocal.entities[corpse.c.entityNum];
		const bool kickableFixture = contact && contact->IsType( idAFEntity_Base::Type ) &&
			!contact->IsType( idActor::Type ) && contact->GetPhysics()->IsPushable();
		if ( kickableFixture || idAFEntity_Base::ImpactRagdoll( contact ) || corpseGore::IsDetachedLimb( contact ) ) hit = corpse;
	}
	// Also sweep at boot height for short props. The first obstruction along either path wins.
	const float drop = Max( 0.0f, ( start - physicsObj.GetOrigin() ) * up - 13.0f );
	if ( drop > 0.0f ) {
		const idVec3 lowStart = start - up * drop;
		trace_t lowHit;
		gameLocal.clip.TraceBounds( lowHit, lowStart, lowStart + axis[0] * reach, sweep, MASK_SHOT_BOUNDINGBOX | CONTENTS_CORPSE, this );
		if ( lowHit.fraction < hit.fraction ) {
			idEntity *contact = gameLocal.entities[lowHit.c.entityNum];
			if ( idMoveable::CanKick( contact ) || idAFEntity_Base::ImpactRagdoll( contact ) || corpseGore::IsDetachedLimb( contact ) ) hit = lowHit;
		}
	}
	if ( hitsProp && prop.fraction < hit.fraction ) hit = prop;
	// A flat limb can sit below the shin. Sweep the toe forward just above the floor,
	// even when the player looks down and the shin trace ends early on the floor.
	if ( axis[0] * up < 0.25f ) {
		const idVec3 toe = physicsObj.GetOrigin() + up * 8.5f;
		const idVec3 forward = idAngles( 0, viewAngles.yaw, 0 ).ToForward() * physicsObj.GetGravityAxis();
		trace_t toeHit;
		gameLocal.clip.TraceBounds( toeHit, toe, toe + forward * reach, sweep, MASK_SHOT_BOUNDINGBOX | CONTENTS_CORPSE, this );
		if ( toeHit.fraction < hit.fraction ) {
			idEntity *contact = gameLocal.entities[toeHit.c.entityNum];
			if ( corpseGore::IsDetachedLimb( contact ) ) hit = toeHit;
		}

		// The boot can scatter loose chips on the way to its ordinary target.
		float clearReach = reach * toeHit.fraction;
		if ( hit.fraction < 1.0f && ( hit.c.entityNum != ENTITYNUM_WORLD || hit.c.normal * up < 0.65f ) ) {
			clearReach = Min( clearReach, Max( 0.0f, ( hit.c.point - toe ) * forward ) );
		}
		if ( SpentCasings::KickFleshFragments( toe, forward, up, clearReach, KickImpulseScale( *this ), this ) &&
		     ( hit.fraction == 1.0f || hit.c.entityNum == ENTITYNUM_WORLD ) ) {
			ConfirmKickContact();
			StartSoundShader( declManager->FindSound( damageDef->GetString( "snd_hit", "fist_impact" ) ), SND_CHANNEL_BODY, 0, CoopScenery::Host(), NULL );
			return;
		}
	}
	// A ragdoll or loose limb at the foot can win the nearest-hit comparison
	// across different heights. Prefer a reachable enemy on the same kick.
	if ( hit.fraction < 1 ) {
		idEntity *surface = gameLocal.entities[hit.c.entityNum];
		idEntity *body = KickBody( surface );
		if ( idAFEntity_Base::ImpactRagdoll( surface ) || corpseGore::IsDetachedLimb( surface ) ||
		     ( body && body->IsType( idActor::Type ) && body->health <= 0 ) ) {
			// The chest and seat-height traces already stop at walls, props and allies.
			if ( LivingKickEnemy( chest, *this ) ) hit = chest;
			else if ( LivingKickEnemy( prop, *this ) ) hit = prop;
			else if ( drop > 0 ) {
				const idVec3 shin = start - up * drop;
				trace_t lower;
				gameLocal.clip.TraceBounds( lower, shin, shin + axis[0] * reach, sweep, MASK_SHOT_BOUNDINGBOX, this );
				if ( LivingKickEnemy( lower, *this ) ) hit = lower;
			}
		}
	}
	// A target behind a remaining shard may have won the chest or shin trace.
	if ( hitsProp && prop.fraction < hit.fraction && (KickWindow( prop ) || Station::IsVendor(gameLocal.entities[prop.c.entityNum])) ) hit = prop;
	if( hit.fraction == 1.0f || ( hit.c.material && ( hit.c.material->GetSurfaceFlags() & SURF_NOIMPACT ) && !KickWindow( hit ) ) )
	{
		return;
	}
	ApplyKickHit( hit, axis, up, *damageDef );
}

void idPlayer::ApplyKickHit( const trace_t &hit, const idMat3 &axis, const idVec3 &up, const idDict &damageDef ) {
	idEntity* target = gameLocal.entities[ hit.c.entityNum ];
	if(gameLocal.world->HitMirror(hit.c,true)) { ConfirmKickContact(); return; }
	if(!spawnArgs.GetBool("reprisal_bash") && Station::IsVendor(target)) {
		Station::KickVendor(*target);
		ConfirmKickContact();
		return;
	}
	const bool sprint = spawnArgs.GetBool( "reprisal_sprint_kick" );
	const bool sweep=!sprint && !spawnArgs.GetBool("reprisal_bash") && spawnArgs.GetBool("reprisal_sweep");
	const float kickScale = sprint ? SPRINT_KICK_STRENGTH : sweep ? .55f : 1.0f;
	const float damageScale = kickScale * PowerUpModifier( MELEE_DAMAGE ) * ( spawnArgs.GetBool( COUNTER_KICK ) ? 2.0f : 1.0f );
	const float strength = KickImpulseScale( *this );
	if ( target && target->IsType( idBrittleFracture::Type ) ) {
		idBrittleFracture *pane = static_cast<idBrittleFracture *>( target );
		const idVec3 impulse = axis[0] * ( 1800.0f * strength );
		const int damage = idMath::Ftoi( damageDef.GetInt( "damage" ) * damageScale );
		if ( pane->KickGlass( *this, hit, axis[0], impulse, KICK_DAMAGE, damage ) ) {
			if ( !pane->IsBroken() ) StartSoundShader( declManager->FindSound( damageDef.GetString( "snd_glass", "solid_impact" ) ), SND_CHANNEL_BODY, 0, CoopScenery::Host(), NULL );
			ConfirmKickContact();
			return;
		}
	}
	const bool looseLimb = corpseGore::IsDetachedLimb( target );
	if ( looseLimb ) {
		const idVec3 forward = idAngles( 0, viewAngles.yaw, 0 ).ToForward() * physicsObj.GetGravityAxis();
		corpseGore::PushLimbAtContact( *target, hit.c.point, ( forward * 245.0f + up * 105.0f ) * strength );
	}
	idAFEntity_Base *fallen = idAFEntity_Base::ImpactRagdoll( target );
	if ( fallen ) {
		idVec3 direction = axis[0] + up * ( 0.18f - 0.94f * Min( 0.0f, axis[0] * up ) );
		direction.Normalize();
		const float force=(!spawnArgs.GetBool("reprisal_bash") && LightKickTarget(*fallen)) ? Min(1.13f,strength*.64f) : strength;
		fallen->PushRagdollAt( hit, direction, 205.0f * force, 255.0f * force,
			direction * ( 120.0f * force ) );
	}
	const bool berserkCorpse = fallen && corpseGore::BerserkMelee( *this, target, hit, axis[0], axis[0], damageScale, true );
	if ( looseLimb || berserkCorpse || corpseGore::Hit( target, hit.c.point, axis[0], KICK_DAMAGE, damageScale, hit.c.id ) || fallen ) {
		if ( !spawnArgs.GetBool("reprisal_bash") && (looseLimb || berserkCorpse || (fallen && fallen->spawnArgs.GetBool("bleed"))) )
			spawnArgs.SetInt("rp_boot_until",gameLocal.time+24000);
		ConfirmKickContact();
		StartSoundShader( declManager->FindSound( damageDef.GetString("snd_hit","fist_impact") ), SND_CHANNEL_BODY, 0, CoopScenery::Host(), NULL );
		return;
	}
	idEntity *surface = target;
	target = KickBody( target );
	if( !target )
	{
		return;
	}

	const idSoundShader* sound;
	if( target->IsType( idActor::Type ) )
	{
		if( !target->IsType( idAI::Type ) || target->health <= 0 || static_cast<idAI*>( target )->team == team )
		{
			return;
		}
		idVec3 forward = axis[0] - up * ( axis[0] * up );
		if( forward.Normalize() < 0.01f )
		{
			forward = viewAngles.ToMat3()[0] * physicsObj.GetGravityAxis();
			forward -= up * ( forward * up );
			forward.Normalize();
		}
		const float mass = idMath::ClampFloat( 1.0f, 125.0f, target->GetPhysics()->GetMass() );
		const bool light=!spawnArgs.GetBool("reprisal_bash") && LightKickTarget(*target);
		// Event_ShieldBashImpact owns the player's one confirmed bash cue.
		sound = spawnArgs.GetBool("reprisal_bash") ? NULL : declManager->FindSound( damageDef.GetString( "snd_hit", "fist_impact" ) );
		const bool combo = target->spawnArgs.GetInt("reprisal_hook_combo_until") > Max(0,meleeStartTime) &&
		                   target->spawnArgs.GetInt("reprisal_hook_combo_owner") == gameLocal.GetSpawnId(this);
		if ( combo || target->spawnArgs.FindKey("reprisal_hook_tug") ) {
			target->spawnArgs.Delete( "reprisal_hook_combo_until" );
			target->spawnArgs.Delete( "reprisal_hook_tug" );
			target->spawnArgs.SetBool( "reprisal_hook_stop", true );
			if ( combo && g_debugDamage.GetBool() ) gameLocal.Printf( "Impaler combo %s\n", target->GetName() );
		}
		idEntityPtr<idAI> victim;
		victim = static_cast<idAI *>( target );
		// A precisely timed guard exposes this one attacker. Counterstrike
		// already doubles the kick and waives its cost, so never stack both.
		const bool exposed=target->spawnArgs.GetInt("reprisal_open_guard")>gameLocal.time;
		const float blow=damageScale*(exposed && !spawnArgs.GetBool(COUNTER_KICK) ? 1.5f : 1.f);
		target->spawnArgs.Delete("reprisal_open_guard");
		if ( spawnArgs.GetBool("reprisal_bash") ) corpseGore::ToothImpact(target,hit.c.point,axis[0],true);
		const int beforeMask = target->spawnArgs.GetInt( "remake_sever_mask" );
		if ( !spawnArgs.GetBool("reprisal_bash") && !target->spawnArgs.GetBool("noblood") && target->spawnArgs.GetBool("bleed") )
			spawnArgs.SetInt("rp_boot_until",gameLocal.time+24000);
		if ( !corpseGore::BerserkMelee( *this, surface, hit, axis[0], forward, blow, true ) ) {
			target->Damage( this, this, forward, KICK_DAMAGE, blow, INVALID_JOINT );
		}
		idAI *struck = victim.GetEntity();
		if ( !struck ) { ConfirmKickContact(); return; }
		if ( struck->health <= 0 ) {
			corpseGore::FatalMelee( *struck, hit, axis[0], forward, beforeMask, spawnArgs.GetBool( "reprisal_bash" ), sprint );
		}
		if ( sweep && light && struck->health>0 && !struck->GetBindMaster() &&
		     struck->GetPhysics()->HasGroundContacts() && gameLocal.time>=struck->spawnArgs.GetInt("reprisal_trip_next") &&
		     struck->BeginImpactFall(forward*65.f-axis[1]*75.f-up*72.f) ) {
			struck->spawnArgs.Delete("reprisal_impact_dummy");
			struck->spawnArgs.SetInt("reprisal_trip_next",gameLocal.time+4650);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Leg sweep %s\n",struck->GetName());
		} else if ( spawnArgs.GetBool("reprisal_bash") && struck->health>0 && struck->TryShieldPin(this,forward) ) {
			spawnArgs.SetInt("reprisal_pin_target",gameLocal.GetSpawnId(struck));
			if ( hud ) {
				const idLangDict *lang=common->GetLanguageDict();
				idStr key=common->KeysFromBinding("_gloryKill");
				if ( !key.Icmp(lang->GetString("#str_07133")) ) key=common->KeysFromBinding("_impulse35");
				hud->SetStateString("message",va("%s  [ %s ]",lang->GetString("#str_91300"),key.c_str()));
				hud->HandleNamedEvent("Message");
			}
		} else if ( !target->GetBindMaster() && struck->IsType( idAI_Vagary::Type ) && struck->health > 0 ) {
			const float distance = sprint ? damageDef.GetFloat( "vagarySprintKickDistance", "76" ) : damageDef.GetFloat( "vagaryKickDistance", "15" );
			struck->StartBootPush( forward, distance * strength, sprint ? 360 : 150 );
		} else if ( !target->GetBindMaster() && struck->InterceptImpLeap( this, forward, light ? Min(.81f,strength*.45f) : strength ) ) {
			// The timed leap counter supplies its own velocity. Follow that
			// flight too, without adding the normal push a second time.
			if ( sprint || combo || spawnArgs.GetBool("reprisal_bash") ) struck->TrackKickImpact( forward, 0 );
		} else if ( !target->GetBindMaster() ) {
			// A sprint transfers more horizontal momentum to heavy targets. Keep
			// the ordinary lift and cap the gain for exceptionally massive bosses.
			const float bodyMass = target->GetPhysics()->GetMass();
			const float heavyBonus = sprint && !light ? idMath::ClampFloat( 0.0f, 1.4f, ( bodyMass - 200.0f ) / 250.0f ) : 0.0f;
			if ( heavyBonus > 0.0f ) struck->StartBootPush( forward, 36.0f * heavyBonus * strength, 360 );
			const idVec3 push = forward * ( 459.0f * ( 1.0f + heavyBonus ) ) + up * 205.0f;
			bool powered = sprint || combo || spawnArgs.GetBool("reprisal_bash");
			const float launch = combo ? Max(strength,1.98f) : strength;
			if ( light && struck->health<=0 && idAFEntity_Base::ImpactRagdoll(struck) ) {
				// Never apply the entire standing mass to a single loose AF joint.
				const float scale=Min(launch,1.88f);
				struck->PushRagdollAt(hit,forward,62.f*scale,235.f*scale,(forward*146.f+up*60.f)*scale);
			} else if ( light ) {
				// Limit the contribution of rapid follow-ups without braking unrelated movement.
				const idVec3 v=target->GetPhysics()->GetLinearVelocity();
				const float ahead=Min(245.f*launch,Max(0.f,425.f-v*forward));
				const float lift=Min(111.f*launch,Max(0.f,174.f-v*up));
				target->ApplyImpulse(this,0,hit.c.point,(forward*ahead+up*lift)*mass);
			} else if ( powered && struck->health <= 0 && !gameLocal.isMultiplayer &&
			     bodyMass <= 230.0f && !struck->spawnArgs.GetBool("boss") && !struck->spawnArgs.GetBool("reprisal_portal_baron") &&
			     idStr::Icmpn(struck->GetEntityDefName(),"monster_boss_",13) && idAFEntity_Base::ImpactRagdoll(struck) ) {
				struck->PushRagdollAt( hit, forward, 95.0f, 680.0f, push * Min(launch*.72f,1.29f) );
			} else {
				target->ApplyImpulse( this, 0, hit.c.point, push * ( mass * launch ) );
				if ( struck->health <= 0 ) powered = false;
			}
			struck->TrackKickImpact( forward, powered ? 0 : -1 );
		}
	}
	else
	{
		const int surface = hit.c.material ? hit.c.material->GetSurfaceType() : SURFTYPE_NONE;
		const char* surfaceKey = va( "snd_%s", gameLocal.sufaceTypeNames[surface] );
		const char* fallback = damageDef.GetString( surfaceKey, "solid_impact" );
		const char* bounce = target->spawnArgs.GetString( "snd_bounce" );
		sound = declManager->FindSound( *bounce ? bounce : fallback );
		idPhysics* physics = target->GetPhysics();
		idMoveable *kickProp = idMoveable::BodyForKick( *target );
		if ( kickProp ) {
			idVec3 forward = axis[0] - up * ( axis[0] * up );
			if ( forward.Normalize() < 0.01f ) {
				forward = idAngles( 0, viewAngles.yaw, 0 ).ToForward() * physicsObj.GetGravityAxis();
			}
			kickProp->Kick( *this, hit.c, forward, up, strength );
		} else if( physics->IsPushable() && !target->GetBindMaster() )
		{
			const float mass = idMath::ClampFloat( 1.0f, 32.0f, physics->GetMass( hit.c.id ) );
			const idVec3 direction = axis[0] - up * ( 0.8f * Min( 0.0f, axis[0] * up ) );
			const idVec3 push = direction * 210.0f + up * 24.0f;
			target->ApplyImpulse( this, hit.c.id, hit.c.point, push * ( mass * strength ) );
		}
		if( !kickProp && target->fl.takedamage )
		{
			target->Damage( this, this, axis[0], KICK_DAMAGE, damageScale, INVALID_JOINT );
		}
	}
	ConfirmKickContact();
	if ( !sound ) return;
	idSoundEmitter* impact = gameSoundWorld->AllocSoundEmitter();
	const soundShaderParms_t impactParms = {};
	impact->UpdateEmitter( hit.c.point, 0, &impactParms );
	if ( g_debugDamage.GetBool() && sound ) gameLocal.Printf("Melee contact %s\n", sound->GetName());
	impact->StartSound( sound, SND_CHANNEL_ANY );
	impact->Free( false );
}

void idPlayer::FreeDrinkModels() {
    for(int *h:{&drinkModelHandle,&drinkTabHandle}) {
        if(*h>=0)gameRenderWorld->FreeEntityDef(*h);
        *h=-1;
    }
}

void idPlayer::FreeKickModel()
{
    FreeDrinkModels();
	if( kickModelHandle != -1 )
	{
		gameRenderWorld->FreeEntityDef( kickModelHandle );
		kickModelHandle = -1;
	}
}

// Independent presentation can draw several views per simulation tick. Sample
// the six-joint view rig at the exact display time, including between milliseconds.
static void SampleKickClip( const idMD5Anim &clip, float age, const int *index, idJointQuat *pose, idBounds &bounds ) {
	const int last = clip.NumFrames() - 1;
	const float f = idMath::ClampFloat( 0.0f, float(last), age * last / Max( 1, clip.Length() ) );
	frameBlend_t sample = {};
	sample.frame1 = static_cast<int>( f );
	sample.frame2 = Min( last, sample.frame1 + 1 );
	sample.backlerp = f - sample.frame1;
	sample.frontlerp = 1.0f - sample.backlerp;
	clip.GetInterpolatedFrame( sample, pose, index, clip.NumJoints() );
	clip.GetBounds( bounds, static_cast<int>( age ), 1 );
}

// Render-time sampling keeps the blade, both wrists and the contact camera
// on the same clock, including immediately after loading a mid-move save.
static bool PoseExecutionAxe(idAnimator &rig,renderEntity_t &gun,const renderView_t &view,
                            const idDict &args,float age,idJointMat *&scratch,int &capacity,float offhand) {
	const int exec=args.GetInt("reprisal_execution");
	if ( (exec!=1 && exec!=2) || !rig.ModelDef() || gun.numJoints!=8 || !gun.joints ) return false;
	const int side=args.GetInt(gloryApproach);
	const bool draw=args.GetInt("rp_close_move")==CLOSE_HOOK;
	const char *clip=exec==2 || draw?"execute_hook":side==GLORY_REAR?"execute_crown":
		side==GLORY_LEFT?"execute_cross":side==GLORY_RIGHT?"execute_reverse":"execute_split";
	const int idx=rig.GetAnim(clip);
	const idAnim *take=idx?rig.GetAnim(idx):NULL;
	if ( !take || !take->MD5Anim(0) || take->MD5Anim(0)->NumJoints()!=gun.numJoints ) return false;
	float t=GloryPhase(age,GloryImpact(args.GetInt(gloryStyle),false));
	// Seat the head, hold under load, then withdraw sharply on the shoulder.
	const bool extract=args.GetInt("rp_close_move")==CLOSE_AXE && side==GLORY_FRONT;
	const bool buried=args.GetInt("rp_end_style")==END_EXECUTIONER &&
		(args.GetBool("remake_kick_contact") || args.GetBool("rp_axe_seated"));
	const float real=t;
	const float pull=buried?KickCameraPulse(t,636,759,952):0.f;
	if ( buried && t>450 ) {
		if ( t<649 ) t=450+22*KickRamp(t,450,649);
		else if ( t<854 ) t=472+382*KickRamp(t,649,854);
	}
	CopyViewJoints(gun,scratch,capacity);
	idJointQuat *pose=static_cast<idJointQuat*>(_alloca16(gun.numJoints*sizeof(idJointQuat)));
	SampleKickClip(*take->MD5Anim(0),t,rig.ModelDef()->GetChannelJoints(ANIMCHANNEL_ALL),pose,gun.bounds);
	if ( draw ) {
		// Sample two *skeletal* takes and blend local rotations. The right
		// wrist and the axe head never separate on the way back across.
		const int crossIndex=rig.GetAnim("execute_cross");
		const idAnim *cut=crossIndex?rig.GetAnim(crossIndex):NULL;
		if ( cut && cut->MD5Anim(0) && cut->MD5Anim(0)->NumJoints()==gun.numJoints ) {
			idJointQuat *strike=static_cast<idJointQuat*>(_alloca16(8*sizeof(idJointQuat)));
			const float sweep=KickRamp(t,204,372);
			SampleKickClip(*take->MD5Anim(0),Min(410.f,t*1.72f),rig.ModelDef()->GetChannelJoints(ANIMCHANNEL_ALL),pose,gun.bounds);
			SampleKickClip(*cut->MD5Anim(0),t,rig.ModelDef()->GetChannelJoints(ANIMCHANNEL_ALL),strike,gun.bounds);
			for ( int i=0;i<8;i++ ) {
				idQuat q; idVec3 v;
				pose[i].q=q.Slerp(pose[i].q,strike[i].q,sweep);
				v.Lerp(pose[i].t,strike[i].t,sweep);
				pose[i].t=v;
			}
		}
	}
	SIMDProcessor->ConvertJointQuatsToJointMats(gun.joints,pose,gun.numJoints);
	SIMDProcessor->TransformJoints(gun.joints,rig.ModelDef()->JointParents(),1,gun.numJoints-1);
	// The left arm is already carrying the shield. Do not duplicate its
	// forearm when sampling a two-hand animation into the view copy.
	if ( offhand>0 ) for ( int i=4; i<=6; ++i )
		gun.joints[i].SetTranslation(gun.joints[i].ToVec3()+idVec3(-80,6,-18)*offhand);
	const float lock=KickRamp(t,0,170)*(1-KickRamp(t,778,STOMP_END));
	idAngles correction=(gun.axis*view.viewaxis.Transpose()).ToAngles().Normalize180();
	gun.axis=(correction*(1.f-lock)).ToMat3()*view.viewaxis;
	gun.origin+=(view.vieworg-gun.origin)*lock;
	if (extract) {
		const float sink=KickRamp(real,263,448)*(1-KickRamp(real,677,821));
		const float load=KickCameraPulse(real,457,607,698);
		const float jerk=KickCameraPulse(real,660,735,918);
		const float shiver=load*idMath::Sin((real-450)*.054f)*.18f;
		gun.origin+=idVec3(1.7f*sink-.8f*load-4.1f*jerk,shiver-1.6f*jerk,-3.3f*sink+.9f*jerk)*view.viewaxis;
		gun.axis=idAngles(5.f*sink-7.f*jerk,2.f*jerk,3.f*load-7.f*jerk).ToMat3()*gun.axis;
		if(real>334 && real<748) {
			// Pin the cutting edge to the sternum as the view dips over the
			// boot. Keep both hands on the animated shaft during the pull.
			const idVec3 target=(args.FindKey("rp_axe_chest") ? args.GetVector("rp_axe_chest") :
				args.GetVector(stompPoint)-idVec3(0,0,12))-view.vieworg;
			const idVec3 blade=gun.joints[7].ToVec3()*gun.axis;
			const float depth=target*view.viewaxis[0];
			if (depth>8.f) {
				const idVec3 anchor=view.vieworg+target*(idMath::ClampFloat(23,33,depth)/depth);
				idVec3 adjust=anchor-gun.origin-blade;
				adjust.Truncate(12);
				gun.origin+=adjust*KickRamp(real,334,465)*(1-KickRamp(real,665,748));
			}
		}
	} else if ( pull>0 ) gun.origin+=idVec3(-3.1f,-1.7f,1.9f)*pull*view.viewaxis;
	if ( draw ) {
		const float catchUp=KickCameraPulse(t,27,146,224), haul=KickCameraPulse(t,165,280,415);
		gun.origin+=idVec3(3*catchUp-4*haul,2*catchUp-3*haul,-3*haul)*view.viewaxis;
	}
	return true;
}

static bool PoseKickView( idAnimator &rig, float age, bool sprint, float brace, renderEntity_t &leg ) {
	const idAnim *take = rig.CurrentAnim( ANIMCHANNEL_ALL )->Anim();
	if ( !take || !take->MD5Anim( 0 ) ) return false;
	const idMD5Anim *clip = take->MD5Anim( 0 );
	rig.GetJoints( &leg.numJoints, &leg.joints );
	if ( !leg.joints || clip->NumJoints() != leg.numJoints ) return false;
	const int *index = rig.ModelDef()->GetChannelJoints( ANIMCHANNEL_ALL );
	idJointQuat *pose = static_cast<idJointQuat *>( _alloca16( leg.numJoints * sizeof(idJointQuat) ) );
	SampleKickClip( *clip, age, index, pose, leg.bounds );
	if ( brace < 1.0f && !idStr::Cmp( take->Name(), sprint ? "sprint_kick_hit" : "kick_hit" ) ) {
		const idAnim *miss = rig.GetAnim( rig.GetAnim( sprint ? "sprint_kick" : "kick" ) );
		if ( miss && miss->MD5Anim( 0 ) && miss->MD5Anim( 0 )->NumJoints() == leg.numJoints ) {
			idJointQuat *from = static_cast<idJointQuat *>( _alloca16( leg.numJoints * sizeof(idJointQuat) ) );
			idBounds other;
			SampleKickClip( *miss->MD5Anim( 0 ), age, index, from, other );
			SIMDProcessor->BlendJoints( pose, from, 1.0f - brace, index, leg.numJoints );
			leg.bounds.AddBounds( other );
			leg.bounds.ExpandSelf( 3.0f );
		}
	}
	SIMDProcessor->ConvertJointQuatsToJointMats( leg.joints, pose, leg.numJoints );
	SIMDProcessor->TransformJoints( leg.joints, rig.ModelDef()->JointParents(), 1, leg.numJoints - 1 );
	rig.ForceUpdate(); // A subsequent integer-time joint query must evaluate its own pose.
	return true;
}

void idPlayer::PresentMelee( const renderView_t& view )
{
	const float fraction = RemakeRenderFraction();
	const int poseTime = gameLocal.time - idMath::Ftoi( ( 1.0f - fraction ) * ( gameLocal.time - gameLocal.previousTime ) );
	const float elapsed = KickRenderAge( meleeStartTime, fraction );
	const float age = elapsed * KickRate( spawnArgs );
	const bool active = elapsed >= 0.0f && elapsed < meleeEndTime - meleeStartTime && !spawnArgs.GetBool( "reprisal_bash" ) && view.viewID == entityNumber + 1 &&
		!pm_thirdPerson.GetBool() && HasMeleeControl() && ( ( weaponEnabled && !hiddenWeapon && CanShowWeaponViewmodel() ) ||
		spawnArgs.GetBool( "reprisal_mirror_kick" ) );
	idWeapon* gun = weapon.GetEntity();
	const bool alignGun = gun && gun->GetModelDefHandle() >= 0 && !gun->IsHidden() && renderView && view.viewID == entityNumber + 1;
	const float cubeGrip = alignGun ? SoulCubeHandOccupancy( poseTime ) : 0.0f;
	float guardYaw = 0.0f;
	const idVec3 rightOffset = alignGun ? RightHandViewOffset( poseTime, guardYaw ) : vec3_origin;
	const bool offhandPose = quickStart >= 0 || cubeGrip > 0.0f || rightOffset != vec3_origin;
	const bool renderCoopPose = gameLocal.gameType == GAME_COOP;
	idWeapon *leftGun = dualWeapon.GetEntity();
	const bool alignLeft = leftGun && leftGun->GetModelDefHandle() >= 0 && !leftGun->IsHidden() && renderView && view.viewID == entityNumber + 1;
	const float simDraw = DualDrawFraction( gameLocal.time );
	const float renderDraw = DualDrawFraction( gameLocal.previousTime + fraction * ( gameLocal.time - gameLocal.previousTime ) );
	renderEntity_t leftPose;
	if ( alignLeft ) {
		leftPose = *leftGun->GetRenderEntity();
		const idMat3 offset = renderView->viewaxis.Transpose() * view.viewaxis;
		leftPose.origin = view.vieworg + ( leftPose.origin - renderView->vieworg ) * offset;
		leftPose.axis *= offset;
		if ( !leftGun->InterpolateCoopViewModel( leftPose, view, fraction, poseTime ) && renderDraw != simDraw ) {
			leftPose.origin += ( leftGun->DualDrawOffset( renderDraw ) - leftGun->DualDrawOffset( simDraw ) ) * view.viewaxis;
			leftPose.axis = leftGun->DualDrawTilt( renderDraw ) * leftGun->DualDrawTilt( simDraw ).Transpose() * leftPose.axis;
		}
	}
	renderEntity_t posedGun;
	if ( alignGun ) {
		posedGun = *gun->GetRenderEntity();
		const idMat3 offset = renderView->viewaxis.Transpose() * view.viewaxis;
		posedGun.origin = view.vieworg + ( posedGun.origin - renderView->vieworg ) * offset;
		posedGun.axis *= offset;
		if ( !gun->InterpolateCoopViewModel( posedGun, view, fraction, poseTime ) && renderDraw != simDraw ) {
			posedGun.origin += ( gun->DualDrawOffset( renderDraw ) - gun->DualDrawOffset( simDraw ) ) * view.viewaxis;
		}
		posedGun.origin += rightOffset * view.viewaxis;
		if ( guardYaw != 0.0f ) {
			posedGun.axis *= view.viewaxis.Transpose() * idAngles( 0, guardYaw, 0 ).ToMat3() * view.viewaxis;
		}
		if ( quickStart >= 0 ) PoseQuickThrowWeapon( posedGun, view, poseTime );
		else if ( cubeGrip > 0.0f ) PoseWeaponSupportHand( posedGun, view, cubeGrip );
	}
	if((drinkModelHandle>=0 || drinkTabHandle>=0) &&
       (fixtureKind!=-Station::Can || active || pm_thirdPerson.GetBool() || !HasFixtureControl()))FreeDrinkModels();
    const bool seated=Sitting::Active(*this);
    if((fixtureKind || seated) && !active && view.viewID==entityNumber+1 && !pm_thirdPerson.GetBool() && HasFixtureControl()) {
		const float dip=FixtureDip(poseTime);
		if(alignGun) {
			if(cubeGrip<=0.f && !alignLeft && !HasSecurityShieldEquipped())
				PoseWeaponSupportHand(posedGun,view,dip);
			posedGun.origin+=idVec3(-2,-2.8f,seated || abs(fixtureKind)==Station::DryPalms || abs(fixtureKind)==Station::Salute || abs(fixtureKind)==Station::Lean?-35.f:currentWeapon==weapon_fists?-18.f:-4.8f)*dip*view.viewaxis;
			gameRenderWorld->UpdateEntityDef(gun->GetModelDefHandle(),&posedGun);
		}
		if(alignLeft) {
			leftPose.origin+=idVec3(-3,6,-27)*dip*view.viewaxis;
			gameRenderWorld->UpdateEntityDef(leftGun->GetModelDefHandle(),&leftPose);
		}
		meleeGunPosed=alignGun || alignLeft;
        const int handAge = fixtureKind == -Station::Can ?
            Washroom::DrinkPoseAge(spawnArgs, poseTime, fixtureStart) : poseTime-fixtureStart;
		if((seated && fixtureKind!=-Station::Stretch && fixtureKind!=-Station::Can) || !PresentFinishHands(view,float(handAge),true))FreeKickModel();
		return;
	}
	if ( active && spawnArgs.GetInt(gloryStyle)==idAI::GLORY_BACKFIRE ) PresentFinishEffects(elapsed);
	else if ( active && spawnArgs.GetInt("rp_close_move")==CLOSE_AXE )
		PresentFinishKnee(GloryPhase(elapsed,GloryImpact(spawnArgs.GetInt(gloryStyle),false)));
	else if ( (finishOrb>=0 || finishLight>=0) && (!active || (spawnArgs.GetInt(gloryStyle)!=idAI::GLORY_KNEE && spawnArgs.GetInt("rp_close_move")!=CLOSE_JAW)) ) FreeFinishEffects();
	const bool handStage=active && gripJoint==INVALID_JOINT && (LowFist(spawnArgs) || spawnArgs.GetInt(gloryMove)==FINISH_SHOVE);
	if ( active && spawnArgs.FindKey(gloryStyle) && (handStage || !BootBeat(spawnArgs)) ) {
		const bool hands=!DualStrike(spawnArgs) && (handStage || PairHands(spawnArgs.GetInt(gloryStyle))) && PresentFinishHands(view,elapsed);
		const bool jaw=spawnArgs.GetInt("rp_close_move")==CLOSE_JAW;
		const bool knee=(jaw || spawnArgs.GetInt(gloryStyle)==idAI::GLORY_KNEE) && !DualStrike(spawnArgs);
		if ( !hands ) FreeKickModel();
		if ( knee ) PresentFinishKnee(jaw ? elapsed*(560.f/608.f) : elapsed);
		if ( hands || knee ) {
			const float dip=FreeHandBlend(spawnArgs,elapsed);
			if ( alignGun ) {
				posedGun.origin+=idVec3(-4,-5,-34)*dip*view.viewaxis;
				gameRenderWorld->UpdateEntityDef(gun->GetModelDefHandle(),&posedGun);
			}
			if ( alignLeft ) {
				leftPose.origin+=idVec3(-4,5,-34)*dip*view.viewaxis;
				gameRenderWorld->UpdateEntityDef(leftGun->GetModelDefHandle(),&leftPose);
			}
			meleeGunPosed=alignGun || alignLeft;
			return;
		}
		if ( alignGun ) {
			const bool hook = currentWeapon == weapon_fists && !spawnArgs.GetBool(gloryShield) &&
				GloryHookView(posedGun,view,GloryCurve(spawnArgs,elapsed),walkIK,quickGunJoints,quickGunCapacity);
			if ( !hook && !PoseExecutionAxe(*gun->GetAnimator(),posedGun,view,spawnArgs,elapsed,quickGunJoints,quickGunCapacity,WeaponHandWithdrawal()) ) {
				const bool twoHandedPump=StockStrike(spawnArgs) && spawnArgs.GetInt("rp_signature")==2;
				if ( !twoHandedPump && spawnArgs.GetInt("rp_end_style")<END_POINT_BLANK && !spawnArgs.GetBool(gloryShield) && !alignLeft && cubeGrip <= 0.f ) {
					const float leave = KickRamp(elapsed,0,85)*(1.f-KickRamp(elapsed,STOMP_END-120,STOMP_END));
					PoseWeaponSupportHand(posedGun,view,leave);
				}
				GloryWeapon(posedGun,view,spawnArgs,elapsed,false,quickGunJoints,quickGunCapacity);
			}
			gameRenderWorld->UpdateEntityDef(gun->GetModelDefHandle(),&posedGun);
		}
		if ( alignLeft ) {
			GloryWeapon(leftPose,view,spawnArgs,elapsed,true,quickGunJoints,quickGunCapacity);
			gameRenderWorld->UpdateEntityDef(leftGun->GetModelDefHandle(),&leftPose);
		}
		meleeGunPosed = alignGun || alignLeft;
		return;
	}
	renderEntity_t leg = {};
	const bool sprint = active && spawnArgs.GetBool( "reprisal_sprint_kick" );
	const bool stomp = active && (spawnArgs.FindKey(stompKey) || spawnArgs.FindKey("coop_finish_target"));
	idMat3 stance = mat3_identity;
	if ( stomp ) {
		const idVec3 line = spawnArgs.GetVector(stompPoint)-physicsObj.GetOrigin();
		stance = idAngles(0, line.ToVec2().LengthSqr() > 4 ? line.ToYaw() : viewAngles.yaw, 0).ToMat3();
	}
	if ( !active || gripJoint == INVALID_JOINT ||
	     !(stomp && BootBeat(spawnArgs) ? FinishBootLeg(meleeAnimator,spawnArgs,physicsObj.GetOrigin(),stance,elapsed,leg) :
	       stomp ? StompLeg( meleeAnimator, spawnArgs, physicsObj.GetOrigin(), stance, age, leg ) :
	       PoseKickView( meleeAnimator, age, sprint, KickContactMix( spawnArgs, meleeStartTime, age, sprint ), leg )) )
	{
		FreeKickModel();
		if ( alignGun && ( renderCoopPose || offhandPose || fraction < 1.0f || meleeGunPosed ) )
		{
			gameRenderWorld->UpdateEntityDef( gun->GetModelDefHandle(), &posedGun );
		}
		if ( alignLeft && ( renderCoopPose || fraction < 1.0f || meleeGunPosed ) )
			gameRenderWorld->UpdateEntityDef( leftGun->GetModelDefHandle(), &leftPose );
		meleeGunPosed = ( alignGun || alignLeft ) && ( offhandPose || fraction < 1.0f );
		return;
	}

	// The animation drives the visible gun and hands, leaving the simulation muzzle and aim alone.
	if ( alignGun || alignLeft )
	{
		const idVec3 gripOffset = leg.joints[gripJoint].ToVec3();
		const idMat3 worldRotation = view.viewaxis.Transpose() * leg.joints[gripJoint].ToMat3() * view.viewaxis;
		if ( alignGun && stomp && LowStrike(spawnArgs) && !LowFist(spawnArgs) ) {
			const float lower=KickCameraPulse(elapsed,0,LOW_AT,504);
			posedGun.origin+=idVec3(-3,-3,-9)*lower*view.viewaxis;
			if ( !alignLeft && cubeGrip<=0.f )
				PoseWeaponSupportHand(posedGun,view,KickRamp(elapsed,0,160)*(1-KickRamp(elapsed,meleeEndTime-meleeStartTime-140,meleeEndTime-meleeStartTime)));
			GloryWeapon(posedGun,view,spawnArgs,elapsed,false,quickGunJoints,quickGunCapacity);
			gameRenderWorld->UpdateEntityDef(gun->GetModelDefHandle(),&posedGun);
		} else if ( alignGun ) {
			posedGun.origin = view.vieworg + ( posedGun.origin - view.vieworg ) * worldRotation + gripOffset * view.viewaxis;
			posedGun.axis *= worldRotation;
			gameRenderWorld->UpdateEntityDef( gun->GetModelDefHandle(), &posedGun );
		}
		if ( alignLeft ) {
			idVec3 leftOffset=gripOffset;
			if ( BootBeat(spawnArgs) ) leftOffset.y=-leftOffset.y;
			leftPose.origin = view.vieworg + ( leftPose.origin - view.vieworg ) * worldRotation + leftOffset * view.viewaxis;
			leftPose.axis *= worldRotation;
			gameRenderWorld->UpdateEntityDef( leftGun->GetModelDefHandle(), &leftPose );
		}
		meleeGunPosed = true;
	}

	leg.hModel = meleeAnimator.ModelHandle();
	if ( spawnArgs.GetInt("rp_boot_until")>gameLocal.time && !gameLocal.isMultiplayer &&
	     g_bloodEffects.GetBool() && g_goreExtras.GetBool() && g_decals.GetBool() )
		leg.customSkin=declManager->FindSkin("skins/reprisal/wet_boot");
	leg.axis = stomp ? stance : view.viewaxis;
	leg.origin = stomp ? physicsObj.GetOrigin() : view.vieworg;
	if ( !stomp && !sprint && spawnArgs.GetBool("reprisal_sweep") ) {
		const float extend=KickRamp(age,12,135)*(1-KickRamp(age,201,420));
		leg.axis=idAngles(19*extend,(-23+39*KickRamp(age,85,245))*extend,18*extend).ToMat3()*view.viewaxis;
		leg.origin+=idVec3(1,-2,-4)*extend*view.viewaxis;
	}
	leg.allowSurfaceInViewID = entityNumber + 1;
	leg.weaponDepthHack = !stomp || BootBeat(spawnArgs)>0;
	leg.noShadow = true;
	leg.noSelfShadow = true;
	for( int i = 0; i < 4; ++i )
	{
		leg.shaderParms[i] = 1.0f;
	}
	if( kickModelHandle == -1 )
	{
		kickModelHandle = gameRenderWorld->AddEntityDef( &leg );
	}
	else
	{
		gameRenderWorld->UpdateEntityDef( kickModelHandle, &leg );
	}
}



void idPlayer::CS_SavePersistantInfo( void ) {
	assert(gameLocal.isClient);

	if (spectating)
		return;

	idDict &playerInfo = gameLocal.persistentPlayerInfoClientside;
	playerInfo.Clear();
	inventory.CS_GetPersistantData( playerInfo );
}


bool idPlayer::CS_GiveItem( idItem *item )
{
	int					i;
	const idKeyValue	*arg;
	idDict				attr;
	bool				gave;

	if ( spectating ) {
		return false;
	}

	item->GetAttributes( attr );

	gave = false;
	for( i = 0; i < attr.GetNumKeyVals(); i++ ) {
		arg = attr.GetKeyVal( i );
		if ( CS_Give( arg->GetKey(), arg->GetValue() ) ) {
			gave = true;
		}
	}

	return gave;
}


void idPlayer::CS_GivePDA( const char *pdaName, idDict *item) {

	if ( item ) {
		inventory.pdaSecurity.AddUnique( item->GetString( "inv_name" ) );
	}

	if ( pdaName == NULL || *pdaName == 0 ) {
		pdaName = "personal";
	}

	const idDeclPDA *pda = static_cast< const idDeclPDA* >( declManager->FindType( DECL_PDA, pdaName ) );

	// The first record is always the player's own. A game started on a later map skips that pickup.
	if ( gameLocal.gameType == GAME_COOP && !inventory.pdas.Num() ) inventory.pdas.Append( "personal" );
	inventory.pdas.AddUnique( pdaName );

	// Copy any videos over
	for ( int i = 0; i < pda->GetNumVideos(); i++ ) {
		const idDeclVideo *video = pda->GetVideoByIndex( i );
		if ( video ) {
			inventory.videos.AddUnique( video->GetName() );
		}
	}

	// This is kind of a hack, but it works nicely
	// We don't want to display the 'you got a new pda' message during a map load
	if ( gameLocal.GetFrameNum() > 10 ) {
		if ( pda && hud ) {
			idStr pdaName = pda->GetPdaName();
			pdaName.RemoveColors();
			hud->SetStateString( "pda", "1" );
			hud->SetStateString( "pda_text", pdaName );
			const char *sec = pda->GetSecurity();
			hud->SetStateString( "pda_security", ( sec && *sec ) ? "1" : "0" );
			hud->HandleNamedEvent( "pdaPickup" );
		}

		if ( inventory.pdas.Num() == 1 && !spectating && gameLocal.localClientNum == entityNumber) {
			GetPDA()->RemoveAddedEmailsAndVideos();
			if ( !objectiveSystemOpen ) {
				PerformImpulse(IMPULSE_21); //coop pda hack
			}
			objectiveSystem->HandleNamedEvent( "showPDATip" );
			//ShowTip( spawnArgs.GetString( "text_infoTitle" ), spawnArgs.GetString( "text_firstPDA" ), true );
		}

		if ( inventory.pdas.Num() > 1 && pda->GetNumVideos() > 0 && hud ) {
			hud->HandleNamedEvent( "videoPickup" );
		}
	}

	gameLocal.CS_SavePersistentPlayerInfo(); //maybe save data every random betwen 5 and 10 frames instead per every single frame.
	return;
}


idAngles idPlayer::GetViewAngles( void ) {
	return viewAngles;
}


void idPlayer::Event_EnableFallDamage(void) {
	noFallDamage = false;
}


void idPlayer::Event_EnableReadClientPhysics(void) {

	assert(!gameLocal.isClient);
	serverReadPlayerPhysics = true;
}


void idPlayer::CS_GiveEmail( const char *emailName ) {
	return;
}


void idPlayer::CS_GiveSecurity( const char *security ) {
	return;
}


void idPlayer::DisableClientsideMovement(int timeMsec) {
	allowClientsideMovement = false;
	nextSendPhysicsInfoTime = gameLocal.clientsideTime + timeMsec;
}


idAI* idPlayer::GetFocusCharacter( void ) {
	return focusCharacter;
}


bool idPlayer::CanHaveClientsideMovement(void) {
	return net_clientSideMovement.GetBool() && allowClientsideMovement && clientSpawnedByServer && serverReadPlayerPhysics && entityNumber == gameLocal.localClientNum;
}

void idPlayer::Teleport( const idVec3 &origin, const idAngles &angles) {
	idVec3 org;

	if ( weapon.GetEntity() ) {
		weapon.GetEntity()->LowerWeapon();
	}

	SetOrigin( origin + idVec3( 0, 0, CM_CLIP_EPSILON ) );
	if ( !gameLocal.isMultiplayer && GetFloorPos( 16.0f, org ) ) {
		SetOrigin( org );
	}

	// clear the ik heights so model doesn't appear in the wrong place
	walkIK.EnableAll();

	GetPhysics()->SetLinearVelocity( vec3_origin );

	SetViewAngles( angles );

	legsYaw = 0.0f;
	idealLegsYaw = 0.0f;
	oldViewYaw = viewAngles.yaw;

	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		clientTeleported = true;
		if (gameLocal.isClient) {
			allowClientsideMovement = true;
			nextSendPhysicsInfoTime = gameLocal.clientsideTime;
		}
		else if (gameLocal.isServer) {
			CancelEvents(&EV_Player_EnableReadClientPhysics);
			PostEventSec(&EV_Player_EnableReadClientPhysics, 5.0f);
			serverReadPlayerPhysics = false;
		}
		//UGH, I am tired so this is the only fix I have right now
		noFallDamage = true;
		CancelEvents(&EV_Player_EnableFallDamage);
		PostEventSec(&EV_Player_EnableFallDamage, 5.0f);
	}


	if ( gameLocal.isMultiplayer ) {
		playerView.Flash( colorWhite, 140 );

		if (gameLocal.isServer && gameLocal.mpGame.IsGametypeCoopBased()) {

			idVec3 new_org;
			new_org = origin + idVec3( 0, 0, CM_CLIP_EPSILON );

			idBitMsg	msg;
			byte		msgBuf[MAX_EVENT_PARAM_SIZE];
			msg.Init( msgBuf, sizeof( msgBuf ) );
			msg.BeginWriting();
			msg.WriteFloat(new_org.x);
			msg.WriteFloat(new_org.y);
			msg.WriteFloat(new_org.z);
			msg.WriteDeltaFloat( 0.0f, deltaViewAngles[0] );
			msg.WriteDeltaFloat( 0.0f, deltaViewAngles[1] );
			msg.WriteDeltaFloat( 0.0f, deltaViewAngles[2] );
			msg.WriteShort(-1);
			ServerSendEvent( EVENT_PLAYERTELEPORT, &msg, false, -1);
		}
	}

	UpdateVisuals();
}


bool idPlayer::CS_Give( const char *statname, const char *value ) {
	int amount;

	if ( AI_DEAD ) {
		return false;
	}

	if ( !idStr::Icmp( statname, "health" ) ) {
		if ( health >= inventory.maxHealth ) {
			return false;
		}

	} else if ( !idStr::Icmp( statname, "stamina" ) ) {
		if ( stamina >= 100 ) {
			return false;
		}

	} else if ( !idStr::Icmp( statname, "air" ) ) {
		if ( airTics >= pm_airTics.GetInteger() ) {
			return false;
		}
	} else {
		return inventory.CS_Give( this, spawnArgs, statname, value, &idealWeapon, true );
	}
	return true;
}




bool idInventory::CS_Give( idPlayer *owner, const idDict &spawnArgs, const char *statname, const char *value, int *idealWeapon, bool updateHud ) {
	int						i;
	const char				*pos;
	const char				*end;
	int						len;
	idStr					weaponString;
	int						max;
	const idDeclEntityDef	*weaponDecl;
	bool					tookWeapon;
	int						amount;
	idItemInfo				info;
	const char				*name;

	if ( !idStr::Icmpn( statname, "ammo_", 5 ) ) {
		i = AmmoIndexForAmmoClass( statname );
		max = MaxAmmoForAmmoClass( owner, statname );
		if ( ammo[ i ] >= max ) {
			return false;
		}
	} else if ( !idStr::Icmp( statname, "armor" ) ) {
		if ( armor >= maxarmor ) {
			return false;	// can't hold any more, so leave the item
		}
	} else if ( !idStr::Icmp( statname, "weapon" ) ) {
		tookWeapon = false;
		for( pos = value; pos != NULL; pos = end ) {
			end = strchr( pos, ',' );
			if ( end ) {
				len = end - pos;
				end++;
			} else {
				len = strlen( pos );
			}

			idStr weaponName( pos, 0, len );

			// find the number of the matching weapon name
			for( i = 0; i < MAX_WEAPONS; i++ ) {
				if ( weaponName == spawnArgs.GetString( va( "def_weapon%d", i ) ) ) {
					break;
				}
			}

			if ( i >= MAX_WEAPONS ) {
				gameLocal.Error( "Unknown weapon '%s'", weaponName.c_str() );
			}

			// cache the media for this weapon
			weaponDecl = gameLocal.FindEntityDef( weaponName, false );

			// don't pickup "no ammo" weapon types twice
			// not for D3 SP .. there is only one case in the game where you can get a no ammo
			// weapon when you might already have it, in that case it is more conistent to pick it up
			if ( gameLocal.isMultiplayer && weaponDecl && ( weapons & ( 1 << i ) ) && !weaponDecl->dict.GetInt( "ammoRequired" ) ) {
				continue;
			}

			if ( !gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) || ( weaponName == "weapon_fists" ) || ( weaponName == "weapon_soulcube" ) ) {
				if ( ( weapons & ( 1 << i ) ) == 0 || gameLocal.isMultiplayer ) {
					tookWeapon = true;
				}
			}
		}
		return tookWeapon;
	} else if ( !idStr::Icmp( statname, "item" ) || !idStr::Icmp( statname, "icon" ) || !idStr::Icmp( statname, "name" ) ) {
		// ignore these as they're handled elsewhere
		return false;
	} else {
		// unknown item
		return false;
	}

	return true;
}

bool idPlayer::IsPhysicsFrameClientside( void ) {
	return !net_clientSideMovement.GetBool() || !allowClientsideMovement || entityNumber != gameLocal.localClientNum || gameLocal.isNewFrame;
}

void idPlayer::ClientsideMovementThink(void) {
	bool tmpBecameUnlocked = false;
	if (physicsObj.ClientPusherLocked(tmpBecameUnlocked)) {
		DisableClientsideMovement(PLAYER_CLIENT_SEND_MOVEMENT);
	}
	if (gameLocal.isNewFrame && !spectating && (gameLocal.clientsideTime >= nextSendPhysicsInfoTime)) {

		if (health > 0) { //alive
			if (allowClientsideMovement && clientSpawnedByServer) {

				//sending event to server
				idBitMsg	msg;
				byte		msgBuf[MAX_EVENT_PARAM_SIZE];

				assert(entityNumber == gameLocal.localClientNum);

				msg.Init(msgBuf, sizeof(msgBuf));
				msg.BeginWriting();
				physicsObj.WriteToEvent(msg);
				msg.WriteDeltaFloat(0.0f, deltaViewAngles[0]);
				msg.WriteDeltaFloat(0.0f, deltaViewAngles[1]);
				msg.WriteDeltaFloat(0.0f, deltaViewAngles[2]);
				msg.WriteBits(clientTeleported, 1);
				ClientSendEvent(EVENT_PLAYERPHYSICS, &msg);
				clientTeleported = false;
			}
			allowClientsideMovement = true;
		} else {
			allowClientsideMovement = false;
		}
		nextSendPhysicsInfoTime = gameLocal.clientsideTime + PLAYER_CLIENT_SEND_MOVEMENT;
	}
}
