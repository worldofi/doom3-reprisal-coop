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
#include "MarineHelmet.h"
#include "renderer/RenderSystem.h"
#include "framework/DeclEntityDef.h"
#include "framework/async/NetworkSystem.h"
#include "idlib/LangDict.h"

#include "gamesys/SysCvar.h"
#include "Player.h"
#include "ai/AI.h"
#include "Fx.h"
#include "SmokeParticles.h"

#include "Item.h"
#include "CampaignHordes.h"
#include "WorldSpawn.h"
#include "CoopScenery.h"

/*
===============================================================================

  idItem

===============================================================================
*/

const idEventDef EV_DropToFloor( "<dropToFloor>" );
const idEventDef EV_RespawnItem( "respawn" );
const idEventDef EV_RespawnFx( "<respawnFx>" );
const idEventDef EV_GetPlayerPos( "<getplayerpos>" );
const idEventDef EV_HideObjective( "<hideobjective>", "e" );
const idEventDef EV_CamShot( "<camshot>" );

CLASS_DECLARATION( idEntity, idItem )
	EVENT( EV_DropToFloor,		idItem::Event_DropToFloor )
	EVENT( EV_Touch,			idItem::Event_Touch )
	EVENT( EV_Activate,			idItem::Event_Trigger )
	EVENT( EV_RespawnItem,		idItem::Event_Respawn )
	EVENT( EV_RespawnFx,		idItem::Event_RespawnFx )
END_CLASS


/*
================
idItem::idItem
================
*/
idItem::idItem() {
	spin = false;
	inView = false;
	inViewTime = 0;
	lastCycle = 0;
	lastRenderViewTime = -1;
	itemShellHandle = -1;
	shellMaterial = NULL;
	orgOrigin.Zero();
	canPickUp = true;
	fl.networkSync = true;
	fl.coopNetworkSync = false; //don't sync items in coop

	//coop
	for ( int &spawn : coopPickupSpawns ) spawn = -1;
	firstTimePicked = true;
}

/*
================
idItem::~idItem
================
*/
idItem::~idItem() {
	// remove the highlight shell
	if ( itemShellHandle != -1 ) {
		gameRenderWorld->FreeEntityDef( itemShellHandle );
	}
}

/*
================
idItem::Save
================
*/
void idItem::Save( idSaveGame *savefile ) const {

	savefile->WriteVec3( orgOrigin );
	savefile->WriteBool( spin );
	savefile->WriteBool( pulse );
	savefile->WriteBool( canPickUp );

	savefile->WriteMaterial( shellMaterial );

	savefile->WriteBool( inView );
	savefile->WriteInt( inViewTime );
	savefile->WriteInt( lastCycle );
	savefile->WriteInt( lastRenderViewTime );
	if ( gameLocal.isMultiplayer && gameLocal.gameType == GAME_COOP ) {
		savefile->WriteBool( firstTimePicked );
		savefile->WriteInt( coopPickupOwners.Num() );
		for ( int i = 0; i < coopPickupOwners.Num(); ++i ) savefile->WriteString( coopPickupOwners[i] );
		for ( int spawn : coopPickupSpawns ) savefile->WriteInt( spawn );
	}
}

bool idItem::IsLegacyArmorLabel( const char *label ) {
	// Saves can contain expanded English or Windows-1251 Russian pickup text.
	return !idStr::Icmp(label,"Armor Shard") || !idStr::Icmp(label,"Armour Plates") ||
	       !idStr::Cmp(label,"\xc1\xf0\xee\xed\xe5\xef\xeb\xe0\xf1\xf2\xe8\xed\xfb");
}

/*
================
idItem::Restore
================
*/
void idItem::Restore( idRestoreGame *savefile ) {

	savefile->ReadVec3( orgOrigin );
	savefile->ReadBool( spin );
	savefile->ReadBool( pulse );
	savefile->ReadBool( canPickUp );

	savefile->ReadMaterial( shellMaterial );

	savefile->ReadBool( inView );
	savefile->ReadInt( inViewTime );
	savefile->ReadInt( lastCycle );
	savefile->ReadInt( lastRenderViewTime );
	if ( savefile->GetInternalSavegameVersion() >= 13 && gameLocal.gameType == GAME_COOP && gameLocal.isMultiplayer ) {
		savefile->ReadBool( firstTimePicked );
		int count = 0;
		savefile->ReadInt( count );
		if ( count < 0 || count > MAX_GENTITIES ) {
			savefile->Error( "Invalid COOP pickup claim count" );
			return;
		}
		coopPickupOwners.SetNum( count );
		for ( int i = 0; i < count; ++i ) savefile->ReadString( coopPickupOwners[i] );
		for ( int &spawn : coopPickupSpawns ) savefile->ReadInt( spawn );
	}

	itemShellHandle = -1;
	if ( RemoveRetiredModule() ) return;
	if ( spawnArgs.GetBool( "reprisal_helmet" ) && !idStr::Icmp( spawnArgs.GetString( "model" ), "models/characters/sarge2/w_helmet.lwo" ) ) {
		const idDict *current = gameLocal.FindEntityDefDict( GetEntityDefName(), false );
		if ( current ) {
			spawnArgs.Set( "model", current->GetString( "model" ) );
			SetModel( current->GetString( "model" ) );
		}
	}
	// Placed pickups in older saves retain their old defaults (60 in retail,
	// 90 in earlier Reprisal builds). Preserve other map-specific amounts.
	const int savedBelt = spawnArgs.GetInt( "inv_ammo_belt" );
	const bool oldBelt = ( savedBelt == 60 || savedBelt == 90 ) && !idStr::Icmp( GetEntityDefName(), "ammo_belt_small" );
	const bool oldRifle = !idStr::Icmp( GetEntityDefName(), "weapon_reaper" ) &&
		( !spawnArgs.FindKey( "inv_ammo_belt" ) ||
		  ( name == "reprisal_campaign_reaper" && spawnArgs.GetInt( "inv_ammo_belt" ) == 30 ) );
	if ( !gameLocal.isMultiplayer && ( !name.IcmpPrefix( "reprisal_ammo_" ) || oldBelt || oldRifle ) ) {
		const idDict *definition = gameLocal.FindEntityDefDict( GetEntityDefName(), false );
		if ( definition ) {
			for ( const idKeyValue *ammo = definition->MatchPrefix( "inv_ammo_" ); ammo; ammo = definition->MatchPrefix( "inv_ammo_", ammo ) ) {
				spawnArgs.Set( ammo->GetKey(), ammo->GetValue() );
			}
		}
	}
	// Pickup definitions are expanded into savegames, including their original label.
	const char *savedLabel = spawnArgs.GetString( "inv_name" );
	const bool oldArmorLabel = !idStr::Icmp( GetEntityDefName(), "item_armor_shard" ) && IsLegacyArmorLabel(savedLabel);
	const bool oldCannonLabel = !idStr::Icmp( savedLabel, "Plasma Gauss Module" ) && !idStr::Icmp( GetEntityDefName(), "item_reprisal_plasma_gauss" );
	const bool oldChokeLabel = !idStr::Icmp( savedLabel, "Shotgun Piercing Module" ) && !idStr::Icmp( GetEntityDefName(), "item_reprisal_shotgun_piercing" );
	if ( oldArmorLabel || oldCannonLabel || oldChokeLabel || !idStr::Icmp( GetEntityDefName(), "item_reprisal_shotgun_dragon" ) ) {
		const idDict *definition = gameLocal.FindEntityDefDict( GetEntityDefName(), false );
		if ( definition ) spawnArgs.Set( "inv_name", definition->GetString( "inv_name" ) );
	}
	if ( !idStr::Icmp( spawnArgs.GetString( "inv_weapon" ), "weapon_shotgun_double" ) ) {
		if ( !gameLocal.isMultiplayer && !gameLocal.FindEntityDef( "weapon_shotgun_double", false ) ) {
			canPickUp = pulse = false;
			GetPhysics()->SetContents( 0 );
			// The map checks whether this pickup had already been collected before removal.
			PostEventMS( &EV_Remove, 0 );
			return;
		}
		const idDict *definition = gameLocal.FindEntityDefDict( GetEntityDefName(), false );
		if ( definition ) {
			const char *const labels[] = { "inv_name", "display_name" };
			for ( const char *key : labels ) {
				if ( !idStr::Icmp( spawnArgs.GetString( key ), "Double Barrel Shotgun" ) ) {
					spawnArgs.Set( key, definition->GetString( key ) );
				}
			}
		}
	}
	const bool legacyMag = !idStr::Icmp( spawnArgs.GetString( "inv_name" ), "Clip" ) &&
		( !idStr::Icmp( GetEntityDefName(), "ammo_clip_small" ) || !idStr::Icmp( GetEntityDefName(), "ammo_clip_large" ) );
	const bool smgModule = spawnArgs.GetBool( "reprisal_smg_magazine" );
	if ( legacyMag || spawnArgs.GetBool( "remake_pistol_impact" ) || smgModule ) {
		const idDict *definition = gameLocal.FindEntityDefDict( GetEntityDefName(), false );
		if ( definition ) {
			const char *const iconKeys[] = { "hud_module_icon", "inv_icon" };
			for ( const char *key : iconKeys ) {
				// Old locker items saved the loose ammo icon. Keep any custom add-on art.
				if ( !smgModule || !idStr::Icmp( spawnArgs.GetString( key ), "guis/assets/hud/icons/weapsmallclip" ) ) {
					spawnArgs.Set( key, definition->GetString( key ) );
				}
			}
			if ( !smgModule ) spawnArgs.Set( "inv_name", definition->GetString( "inv_name" ) );
		}
	}
}

bool idItem::MissingModuleWeapon( const idDict &item ) {
	const char *required = item.GetString( "requires_weapon_def" );
	return *required && !gameLocal.FindEntityDef( required, false );
}

bool idItem::RemoveRetiredModule() {
	if ( !spawnArgs.GetBool( "remake_shotgun_magazine" ) && !spawnArgs.GetBool( "remake_shotgun_choke" ) &&
		 !spawnArgs.GetBool( "remake_plasma_cooler" ) && !MissingModuleWeapon( spawnArgs ) ) return false;
	canPickUp = false;
	pulse = false;
	GetPhysics()->SetContents( 0 );
	Hide();
	PostEventMS( &EV_Remove, 0 );
	return true;
}

/*
================
idItem::UpdateRenderEntity
================
*/
bool idItem::UpdateRenderEntity( renderEntity_s *renderEntity, const renderView_t *renderView ) const {

	if ( lastRenderViewTime == renderView->time ) {
		return false;
	}

	lastRenderViewTime = renderView->time;

	// check for glow highlighting if near the center of the view
	idVec3 dir = renderEntity->origin - renderView->vieworg;
	dir.Normalize();
	float d = dir * renderView->viewaxis[0];

	// two second pulse cycle
	float cycle = ( renderView->time - inViewTime ) / 2000.0f;

	if ( d > 0.94f ) {
		if ( !inView ) {
			inView = true;
			if ( cycle > lastCycle ) {
				// restart at the beginning
				inViewTime = renderView->time;
				cycle = 0.0f;
			}
		}
	} else {
		if ( inView ) {
			inView = false;
			lastCycle = ceil( cycle );
		}
	}

	// fade down after the last pulse finishes
	if ( !inView && cycle > lastCycle ) {
		renderEntity->shaderParms[4] = 0.0f;
	} else {
		// pulse up in 1/4 second
		cycle -= (int)cycle;
		if ( cycle < 0.1f ) {
			renderEntity->shaderParms[4] = cycle * 10.0f;
		} else if ( cycle < 0.2f ) {
			renderEntity->shaderParms[4] = 1.0f;
		} else if ( cycle < 0.3f ) {
			renderEntity->shaderParms[4] = 1.0f - ( cycle - 0.2f ) * 10.0f;
		} else {
			// stay off between pulses
			renderEntity->shaderParms[4] = 0.0f;
		}
	}

	// update every single time this is in view
	return true;
}

/*
================
idItem::ModelCallback
================
*/
bool idItem::ModelCallback( renderEntity_t *renderEntity, const renderView_t *renderView ) {
	const idItem *ent;

	// this may be triggered by a model trace or other non-view related source
	if ( !renderView ) {
		return false;
	}

	ent = static_cast<idItem *>(gameLocal.entities[ renderEntity->entityNum ]);
	if ( !ent ) {
		gameLocal.Error( "idItem::ModelCallback: callback with NULL game entity" );
	}

	return ent->UpdateRenderEntity( renderEntity, renderView );
}

/*
================
idItem::Think
================
*/
void idItem::Think( void ) {

	if ( thinkFlags & TH_THINK ) {
		if ( spin ) {
			idAngles	ang;
			idVec3		org;

			ang.pitch = ang.roll = 0.0f;
			ang.yaw = ( gameLocal.time & 4095 ) * 360.0f / -4096.0f;
			SetAngles( ang );

			float scale = 0.005f + entityNumber * 0.00001f;

			org = orgOrigin;
			org.z += 4.0f + cos( ( gameLocal.time + 2000 ) * scale ) * 4.0f;
			SetOrigin( org );
		}
	}

	Present();
}

/*
================
idItem::Present
================
*/
void idItem::Present( void ) {
	idEntity::Present();

	if ( !fl.hidden && pulse ) {
		// also add a highlight shell model
		renderEntity_t	shell;

		shell = renderEntity;

		// we will mess with shader parms when the item is in view
		// to give the "item pulse" effect
		shell.callback = idItem::ModelCallback;
		shell.entityNum = entityNumber;
		shell.customShader = shellMaterial;
		if ( itemShellHandle == -1 ) {
			itemShellHandle = gameRenderWorld->AddEntityDef( &shell );
		} else {
			gameRenderWorld->UpdateEntityDef( itemShellHandle, &shell );
		}

	}
}

/*
================
idItem::Spawn
================
*/
void idItem::Spawn( void ) {
	if ( IsPersonalCoopPickup() ) {
		fl.coopNetworkSync = true;
		// Registration ran before the flag was known. The client needs an entry for what the campaign places at run time.
		if ( gameLocal.isServer && !isMapEntity && !coopNode.InList() ) gameLocal.RegisterCoopEntity( this );
	}
	idStr		giveTo;
	idEntity *	ent;
	float		tsize;

	if ( RemoveRetiredModule() ) return;
	if ( spawnArgs.GetBool( "dropToFloor" ) ) {
		PostEventMS( &EV_DropToFloor, 0 );
	}

	if ( spawnArgs.GetFloat( "triggersize", "0", tsize ) ) {
		GetPhysics()->GetClipModel()->LoadModel( idTraceModel( idBounds( vec3_origin ).Expand( tsize ) ) );
		GetPhysics()->GetClipModel()->Link( gameLocal.clip );
	}

	if ( spawnArgs.GetBool( "start_off" ) ) {
		GetPhysics()->SetContents( 0 );
		Hide();
	} else {
		GetPhysics()->SetContents( CONTENTS_TRIGGER );
	}

	giveTo = spawnArgs.GetString( "owner" );
	if ( giveTo.Length() ) {
		ent = gameLocal.FindEntity( giveTo );
		if ( !ent ) {
			gameLocal.Error( "Item couldn't find owner '%s'", giveTo.c_str() );
		}
		PostEventMS( &EV_Touch, 0, ent, 0 );
	}

	if ( spawnArgs.GetBool( "spin" ) || (gameLocal.isMultiplayer && !gameLocal.mpGame.IsGametypeCoopBased()) ) {
		spin = true;
		BecomeActive( TH_THINK );
	}

	//pulse = !spawnArgs.GetBool( "nopulse" );
	//temp hack for tim
	pulse = false;
	orgOrigin = GetPhysics()->GetOrigin();

	canPickUp = !( spawnArgs.GetBool( "triggerFirst" ) || spawnArgs.GetBool( "no_touch" ) );

	inViewTime = -1000;
	lastCycle = -1;
	itemShellHandle = -1;
	shellMaterial = declManager->FindMaterial( "itemHighlightShell" );
}

/*
================
idItem::GetAttributes
================
*/
void idItem::GetAttributes( idDict &attributes ) {
	int					i;
	const idKeyValue	*arg;

	for( i = 0; i < spawnArgs.GetNumKeyVals(); i++ ) {
		arg = spawnArgs.GetKeyVal( i );
		if ( arg->GetKey().Left( 4 ) == "inv_" ) {
			attributes.Set( arg->GetKey().Right( arg->GetKey().Length() - 4 ), arg->GetValue() );
		}
	}
}

/*
================
idItem::GiveToPlayer
================
*/
bool idItem::GiveToPlayer( idPlayer *player ) {
	if ( player == NULL ) {
		return false;
	}
	if (gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased()) { //how the fuck this point is reached?
		return false;
	}

	if(!gameLocal.isMultiplayer && player->spawnArgs.FindKey("rp_packing") &&
	   player->spawnArgs.GetInt("rp_packing")==gameLocal.GetSpawnId(this)) {
		const int amount=spawnArgs.GetInt("inv_health");
		if(!canPickUp || IsHidden() || !GetPhysics()->GetContents() || amount<=0 || gameLocal.IsReaper() ||
		   player->spawnArgs.GetInt("rp_kit") || player->health<=0)return false;
		player->spawnArgs.SetInt("rp_kit",Min(100,amount));
		return true;
	}
	if ( spawnArgs.GetBool( "reprisal_helmet" ) ) return MarineHelmet::PickUp( *player );
	if ( spawnArgs.GetBool( "inv_carry" ) ) {

		if (gameLocal.isServer && gameLocal.mpGame.IsGametypeCoopBased()) {
			if (idStr::FindText(this->GetEntityDefName(), "item_key", false) >= 0) { //HACK: Key items

				gameLocal.SaveGlobalInventory(&spawnArgs);

				cmdSystem->BufferCommandText( CMD_EXEC_NOW, va( "say '%s^0' picked up Key: %s!\n", gameLocal.userInfo[ player->entityNumber ].GetString( "ui_name" ), spawnArgs.GetString( "inv_name" ) ) );
				for (int i=0; i < gameLocal.numClients; i++) {
					idPlayer* p = gameLocal.GetClientByNum(i);

					if (p && (p->entityNumber != player->entityNumber)) {
						p->GiveInventoryItem( &spawnArgs ); //giving key to all players
					}
				}
			}
		}

		return player->GiveInventoryItem( &spawnArgs );
	}

	// Some campaign pickups also operate a relay. A full ammo slot must not
	// prevent that relay from opening the next route through the map.
	return player->GiveItem( this ) ||
	       ( player->health > 0 && targets.Num() && spawnArgs.GetBool( "remake_ultra_replacement" ) );
}

// Upgrade a hand-placed pickup in an existing single-player save. A collected,
// bound or player-displaced item has already left its authored location.
bool idItem::RelocateMapPickup( const idVec3 &previous, const idVec3 &site ) {
	const idVec3 offset = GetPhysics()->GetOrigin() - previous;
	const float drop = spawnArgs.GetBool( "dropToFloor" ) ? 64.0f : 0.0f;
	if ( IsHidden() || GetBindMaster() || spawnArgs.GetBool( "dropped" ) || !orgOrigin.Compare( previous, 0.05f ) ||
	     idMath::Fabs( offset.x ) > 0.1f || idMath::Fabs( offset.y ) > 0.1f || offset.z < -drop - 0.1f ||
	     offset.z > 0.1f || !renderEntity.hModel ) return false;

	const idTraceModel shape( renderEntity.hModel->Bounds( &renderEntity ) );
	const idClipModel hull( shape );
	if ( gameLocal.clip.Contents( site, &hull, GetPhysics()->GetAxis(), MASK_SOLID | CONTENTS_BODY | CONTENTS_CORPSE, this ) ) return false;
	spawnArgs.SetVector( "origin", site );
	orgOrigin = site;
	SetOrigin( site );
	return true;
}

void idItem::PlaceWeaponModules() {
	if ( gameLocal.isMultiplayer && !CoopScenery::Host() ) return;
	// In coop a marine who already owns a module leaves it to the others.
	const bool shared = CoopScenery::Host();
	idStr map = gameLocal.GetMapName();
	map.StripFileExtension();

	// Retire named campaign pickups from older saves, leaving the preview desk alone.
	const bool admin = !map.Icmp( "maps/game/admin" );
	const bool recycling = !map.Icmp( "maps/game/recycling2" );
	const bool alpha = !map.Icmp( "maps/game/alphalabs1" );
	const bool magazine = !map.Icmp( "maps/game/alphalabs2" );
	if ( admin || recycling ) {
		idEntity *old = gameLocal.FindEntity( admin ? "remake_locker013_impact" : "remake_recycling_impact" );
		if ( old && old->IsType( idItem::Type ) && old->spawnArgs.GetBool( "remake_pistol_impact" ) ) {
			old->Hide();
			old->GetPhysics()->SetContents( 0 );
			old->PostEventMS( &EV_Remove, 0 );
		}
	}
	// The plasma rifle drops the floor in this side room. The extra bearing
	// is on the solid lower floor, outside both the pit and the ambush lanes.
	if ( !map.Icmp("maps/game/delta2b") && gameLocal.world &&
	     !gameLocal.world->spawnArgs.GetBool("rp_pit_cluster_placed") &&
	     gameLocal.FindEntity("drop_floor") && !gameLocal.FindEntity("rp_pit_cluster") ) {
		const idPlayer *player=gameLocal.GetLocalPlayer();
		if ( shared || !(player ? player->HasWeaponModule("reprisal_cluster_owned") :
		        gameLocal.persistentPlayerInfo[0].GetBool("reprisal_cluster_owned")) ) {
			idDict args;
			args.Set("classname","item_reprisal_barrel_cluster");
			args.Set("name","rp_pit_cluster");
			args.Set("origin","2094 2656 -127.8");
			args.Set("angle","110");
			if ( gameLocal.SpawnEntityDef(args) ) gameLocal.world->spawnArgs.SetBool("rp_pit_cluster_placed",true);
		}
	}
	// Populate saved versions of the range as well as a fresh visit.
	if ( !map.Icmp( "maps/game/reprisal_module_range" ) ) {
		idPlayer::InstallModuleConsole();
		const struct { const char *item, *owner, *origin; } bench[] = {
			{ "item_reprisal_plasma_gauss", "reprisal_plasma_gauss_owned", "118 148 2" },
			{ "item_reprisal_spin_motor", "reprisal_spin_motor_owned", "53 148 2" },
			{ "item_reprisal_barrel_cluster", "reprisal_cluster_owned", "185 148 2" },
			{ "item_reprisal_shield_coil", "reprisal_shield_coil_owned", "-12 148 2" },
			{ "item_reprisal_bfg_dispersal", "reprisal_bfg_dispersal_owned", "-147 87 32" },
			{ "item_reprisal_bfg_epd", "reprisal_bfg_epd_owned", "-117 85 31.3" },
			{ "item_reprisal_reaper_launcher", "reprisal_reaper_launcher_owned", "213 -129 2" },
			{ "item_reprisal_rocket_feeder", "reprisal_rocket_feeder_owned", "-5 -135 2" },
			{ "item_reprisal_twin_chain", "reprisal_twin_chain_owned", "-77 148 2" },
			{ "item_reprisal_shotgun_optic", "reprisal_shotgun_optic_owned", "-140 148 2" },
			{ "item_reprisal_grenade_suction", "reprisal_grenade_suction_owned", "-156 -135 2" },
			{ "item_reprisal_doomstick_brake", "reprisal_doomstick_brake_owned", "148 -134 2" },
			{ "item_reprisal_doomstick_hook", "reprisal_doomstick_hook_owned", "63 -135 2" },
			{ "item_reprisal_shotgun_dragon", "reprisal_shotgun_dragon_owned", "-64 -135 2" }
		};
		const idPlayer *player = gameLocal.GetLocalPlayer();
		for ( const auto &pickup : bench ) {
			const idStr name = va( "range_%s", pickup.item );
			const bool owned = shared ? false : player ? player->HasWeaponModule( pickup.owner ) : gameLocal.persistentPlayerInfo[0].GetBool( pickup.owner );
			if ( owned || gameLocal.FindEntity( name ) ) continue;
			const idDict *definition = gameLocal.FindEntityDefDict( pickup.item, false );
			if ( !definition || MissingModuleWeapon( *definition ) ) continue;
			idDict args;
			args.Set( "classname", pickup.item );
			args.Set( "name", name );
			args.Set( "origin", pickup.origin );
			args.SetBool( "nodrop", true );
			gameLocal.SpawnEntityDef( args );
		}
		// Old range saves may already have the prototype on the floor behind the desk.
		idEntity *muzzle = gameLocal.FindEntity( "range_item_reprisal_bfg_dispersal" );
		if ( muzzle && muzzle->IsType( idItem::Type ) ) {
			idItem *item = static_cast<idItem *>( muzzle );
			const idVec3 benchTop(-147,87,32);
			item->RelocateMapPickup( idVec3(-77,148,2), benchTop );
			item->RelocateMapPickup( idVec3(-81,83,32), benchTop );
		}
		const idDict *armory = gameLocal.FindEntityDefDict( "reprisal_module_range_supplies", false );
		if ( armory && gameLocal.world ) {
			const idKeyValue *entry = NULL;
			while ( ( entry = armory->MatchPrefix( "supply_", entry ) ) != NULL ) {
				const char *type = entry->GetKey().c_str() + 7;
				const idStr name = va( "range_%s", entry->GetKey().c_str() );
				// Remember each placement across loads, including optional imported weapons.
				if ( gameLocal.world->spawnArgs.GetBool( name ) || !gameLocal.FindEntityDef( type, false ) ) continue;
				idDict args;
				args.Set( "classname", type );
				args.Set( "name", name );
				args.Set( "origin", entry->GetValue() );
				args.SetBool( "dropToFloor", true );
				if ( gameLocal.FindEntity( name ) || gameLocal.SpawnEntityDef( args ) ) {
					gameLocal.world->spawnArgs.SetBool( name, true );
				}
			}
		}
	}
	struct lockerModule_t {
		const char *map, *relay, *stock, *itemClass, *name, *owner, *placed, *target;
		idVec3 origin;
	};
	static const lockerModule_t lockers[] = {
		{ "maps/game/comm1", "trigger_relay_306", "weapon_handgrenade_3", "item_reprisal_reaper_launcher",
		  "reprisal_locker054_launcher", "reprisal_reaper_launcher_owned", "rp_launcher054_placed", "target_reprisal_launcher", idVec3(-1518,3896,294) },
		{ "maps/game/delta2b", "trigger_relay_22", "ammo_cells_small_2", "item_reprisal_rocket_feeder",
		  "reprisal_locker103_feeder", "reprisal_rocket_feeder_owned", "reprisal_feeder103_placed", "target_reprisal_feeder", idVec3(-181,-715,-27.5f) },
		{ "maps/game/delta3", "trigger_relay_1", "ammo_clip_large_7", "item_reprisal_bfg_epd",
		  "reprisal_locker387_epd", "reprisal_bfg_epd_owned", "reprisal_epd387_placed", "target_reprisal_epd", idVec3(4208,-1666,-441.9f) },
		{ "maps/game/monorail", "trigger_relay_313", "ammo_cells_large_1", "item_reprisal_shotgun_dragon",
		  "reprisal_locker079_dragon", "reprisal_shotgun_dragon_owned", "reprisal_dragon079_placed", "target_reprisal_dragon", idVec3(8530,24338,452) },
		{ "maps/game/delta2b", "trigger_relay_31", "ammo_cells_large_5", "item_reprisal_doomstick_hook",
		  "reprisal_locker216_hook", "reprisal_doomstick_hook_owned", "reprisal_hook216_placed", "target_reprisal_hook", idVec3(1050,146,6) },
		{ "maps/game/monorail", "trigger_relay_306", "ammo_shells_large_8", "item_reprisal_twin_chain",
		  "reprisal_locker054_twin_chain", "reprisal_twin_chain_owned", "reprisal_twin054_placed", "target_reprisal_twin_chain", idVec3(8120,8464,389) },
		{ "maps/game/delta3", "trigger_relay_92", "ammo_belt_small_3", "item_reprisal_bfg_dispersal",
		  "reprisal_locker386_bfg_muzzle", "reprisal_bfg_dispersal_owned", "reprisal_bfg386_placed", "target_reprisal_bfg_dispersal", idVec3(4208,-1555,-441.9f) },
		{ "maps/game/admin", "cabinet_trigger_relay_146", "ammo_clip_large_13", "item_reprisal_pistol_lamp",
		  "reprisal_locker013_pistol_lamp", "reprisal_pistol_lamp_owned", "reprisal_lamp013_placed", "target_reprisal_pistol_lamp", idVec3(23,238,38.75f) },
		{ "maps/game/alphalabs1", "cabinet_trigger_relay_146", "ammo_clip_large_13", "item_remake_pistol_impact",
		  "reprisal_alpha009_barrel", "remake_pistol_impact_owned", "reprisal_alpha_barrel_placed", "target_reprisal_alpha_barrel", idVec3(-153,2337.6f,102.05f) },
		{ "maps/game/alphalabs3", "trigger_relay_259", "ammo_belt_small_6", "item_reprisal_grenade_suction",
		  "reprisal_locker049_suction", "reprisal_grenade_suction_owned", "reprisal_suction049_placed", "target_reprisal_suction", idVec3(1487,-755,-346) },
		{ "maps/game/alphalabs2", "trigger_relay_147", "ammo_clip_large_20", "item_reprisal_smg_magazine",
		  "reprisal_alpha039_magazine", "reprisal_smg_magazine_owned", "reprisal_alpha_magazine_placed", "target_reprisal_alpha_magazine", idVec3(1158,1418,-218) },
		{ "maps/game/alphalabs3", "trigger_relay_258", "ammo_cells_small_1", "item_reprisal_smg_lamp",
		  "reprisal_locker048_smg_lamp", "reprisal_smg_lamp_owned", "reprisal_lamp048_placed", "target_reprisal_smg_lamp", idVec3(2586,-905,-218) },
		{ "maps/game/recycling2", "trigger_relay_298", "ammo_cells_large_5", "item_reprisal_spin_motor",
		  "reprisal_locker003_spin_motor", "reprisal_spin_motor_owned", "reprisal_spin003_placed", "target_reprisal_spin_motor", idVec3(1071.2f,-143,134.04f) },
		{ "maps/game/delta2a", "trigger_relay_125", "ammo_clip_large_1", "item_reprisal_doomstick_brake",
		  "reprisal_locker114_brake", "reprisal_doomstick_brake_owned", "reprisal_brake114_placed", "target_reprisal_brake", idVec3(-1488,1544,176) },
		{ "maps/game/delta2a", "trigger_relay_127", "ammo_bfg_small_1", "item_reprisal_plasma_ricochet",
		  "reprisal_locker116_ricochet", "reprisal_plasma_ricochet_owned", "reprisal_ricochet116_placed", "target_reprisal_ricochet", idVec3(869,1461,-26) },
		{ "maps/game/delta2b", "trigger_relay_119", "ammo_cells_large_1", "item_reprisal_plasma_gauss",
		  "reprisal_locker213_gauss", "reprisal_plasma_gauss_owned", "reprisal_gauss213_placed", "target_reprisal_gauss", idVec3(758,3182,70) },
		{ "maps/game/delta3", "trigger_relay_101", "ammo_rockets_large_3", "item_reprisal_rocket_guidance",
		  "reprisal_locker317_guidance", "reprisal_rocket_guidance_owned", "reprisal_guidance317_placed", "target_reprisal_guidance", idVec3(3928,-191,-442) },
		{ "maps/game/enpro", "trigger_relay_298", "ammo_cells_large_5", "item_reprisal_shield_coil",
		  "reprisal_locker063_shield_coil", "reprisal_shield_coil_owned", "reprisal_coil063_placed", "target_reprisal_shield_coil", idVec3(-2010,150,-122) },
		{ "maps/game/alphalabs3", "trigger_relay_1", "ammo_clip_large_9", "item_reprisal_shotgun_optic",
		  "reprisal_locker047_optic", "reprisal_shotgun_optic_owned", "reprisal_optic047_placed", "target_reprisal_optic", idVec3(2189,1126,-186) },
		{ "maps/game/alphalabs4", "cabinet_trigger_relay_146", "ammo_cells_large_4", "item_reprisal_shotgun_piercing",
		  "reprisal_locker064_piercing", "reprisal_shotgun_piercing_owned", "reprisal_piercing064_placed", "target_reprisal_piercing", idVec3(-3502,555,-58) }
	};
	// Retire the shared target attached to cabinet relays in early releases.
	const char *legacy = (admin || alpha) ? "cabinet_trigger_relay_146" : magazine ? "trigger_relay_147" :
	                     recycling ? "trigger_relay_298" : !map.Icmp("maps/game/delta1") ? "trigger_relay_306" : "";
	idEntity *oldRelay = *legacy ? gameLocal.FindEntity(legacy) : NULL;
	if ( oldRelay && oldRelay->spawnArgs.FindKey("target_remake_module") ) {
		oldRelay->spawnArgs.Delete( "target_remake_module" );
		oldRelay->FindTargets();
	}
	for ( const lockerModule_t &locker : lockers ) {
		if ( map.Icmp(locker.map) ) continue;
		idEntity *relay = gameLocal.FindEntity( locker.relay );
		const idPlayer *player = gameLocal.GetLocalPlayer();
		if ( !relay ) continue;
		const idDict *definition = gameLocal.FindEntityDefDict( locker.itemClass, false );
		if ( !definition || MissingModuleWeapon( *definition ) ) {
			// A save can move between installs with different optional weapons.
			relay->spawnArgs.Delete( locker.placed );
			relay->spawnArgs.Delete( locker.target );
			relay->FindTargets();
			continue;
		}
		if ( relay->spawnArgs.GetBool(locker.placed) || gameLocal.FindEntity(locker.name) ||
		     (shared ? false : player ? player->HasWeaponModule(locker.owner) : gameLocal.persistentPlayerInfo[0].GetBool(locker.owner)) ) continue;
		// Stock supplies and the new pickup unlock on the same delayed keypad relay.
		idEntity *stock = gameLocal.FindEntity( locker.stock );
		const bool locked = stock && stock->IsType(idItem::Type) && !static_cast<idItem *>(stock)->canPickUp;
		idDict args;
		args.Set( "classname", locker.itemClass );
		args.Set( "name", locker.name );
		args.SetVector( "origin", locker.origin );
		args.SetBool( "triggerFirst", locked );
		args.SetInt( "triggersize", 26 );
		if ( !gameLocal.SpawnEntityDef(args) ) continue;
		if ( locked ) {
			relay->spawnArgs.Set( locker.target, locker.name );
			relay->FindTargets();
		}
		relay->spawnArgs.SetBool( locker.placed, true );
	}
}

/*
================
idItem::CS_GiveToPlayer
================
*/
bool idItem::CS_GiveToPlayer( idPlayer *player ) {
	if ( player == NULL ) {
		return false;
	}

	if ( spawnArgs.GetBool( "inv_carry" ) ) {
		return player->GiveInventoryItem( &spawnArgs );
	}

	return player->CS_GiveItem( this );
}

/*
================
idItem::Pickup
================
*/
bool idItem::IsPersonalCoopPickup() const {
	if ( gameLocal.gameType != GAME_COOP || spawnArgs.GetBool( "inv_carry" ) ||
		spawnArgs.GetBool( "inv_objective" ) || spawnArgs.GetBool( "dropped" ) ||
		( spawnArgs.GetBool( "no_touch" ) && name == "weapon_pistol_1" &&
		  !idStr::IcmpPath( gameLocal.GetMapName(), "maps/game/mc_underground.map" ) ) ) {
		return false;
	}
	return *spawnArgs.GetString( "inv_weapon" ) || spawnArgs.MatchPrefix( "inv_ammo_" ) ||
		spawnArgs.FindKey( "inv_health" ) || spawnArgs.FindKey( "inv_armor" ) || spawnArgs.GetBool( "reprisal_helmet" ) ||
		*spawnArgs.GetString( "module_owner" ) || *spawnArgs.GetString( "reprisal_lamp_owner" ) ||
		spawnArgs.GetBool( "remake_pistol_impact" ) || spawnArgs.GetBool( "reprisal_smg_magazine" ) ||
		name == "reprisal_mars_armory_shield";
}

void idItem::RememberCoopClaim( idPlayer *player ) {
	if ( coopPickupSpawns[player->entityNumber] != gameLocal.GetSpawnId( player ) ) return;
	const idStr profile = player->CoopProfileKey();
	if ( profile != "name:Player" ) coopPickupOwners.AddUnique( profile );
}

bool idItem::Pickup( idPlayer *player ) {
	if ( IsPersonalCoopPickup() ) {
		if ( !gameLocal.isServer || !player || player->health <= 0 || player->spectating ) {
			return false;
		}
		const int slot = player->entityNumber;
		const idStr owner = player->CoopProfileKey();
		const int spawn = gameLocal.GetSpawnId( player );
		const int oldHealth = player->health, oldArmor = player->inventory.armor, oldWeapons = player->inventory.weapons;
		if ( coopPickupSpawns[slot] == spawn || ( owner != "name:Player" && coopPickupOwners.FindIndex( owner ) >= 0 ) || !GiveToPlayer( player ) ) {
			return false;
		}
		coopPickupSpawns[slot] = spawn;
		RememberCoopClaim( player );
		// A resting item is sent only once. Send the claim too, so that it leaves the shelf of this marine.
		firstTimeInClientPVS[slot] = true;
		if ( getenv( "COOP_CHECK" ) ) gameLocal.Printf( "COOP pickup %s p=%d\n", name.c_str(), slot );
		const char *cue = spawnArgs.GetString( "snd_acquire" );
		const idSoundShader *sound = *cue ? declManager->FindSound( cue, false ) : NULL;
		if ( slot == gameLocal.localClientNum ) {
			player->StartSoundShader( sound, SND_CHANNEL_ITEM, 0, false, NULL );
		} else {
			byte buffer[256];
			idBitMsg msg;
			msg.Init( buffer, sizeof( buffer ) );
			msg.BeginWriting();
			msg.WriteByte( GAME_RELIABLE_MESSAGE_COOP_PICKUP );
			msg.WriteString( spawnArgs.GetString( "inv_name" ), 96, false );
			msg.WriteString( spawnArgs.GetString( "inv_icon" ), 96, false );
			msg.WriteInt( sound ? gameLocal.ServerRemapDecl( slot, DECL_SOUND, sound->Index() ) : -1 );
			// What changed, so that the HUD of the client can show it.
			msg.WriteInt( player->inventory.weapons & ~oldWeapons );
			msg.WriteBits( player->health > oldHealth, 1 );
			msg.WriteBits( player->inventory.armor > oldArmor, 1 );
			msg.WriteBits( spawnArgs.MatchPrefix( "inv_ammo_" ) != NULL, 1 );
			msg.WriteBits( *spawnArgs.GetString( "inv_weapon" ) != 0, 1 );
			networkSystem->ServerSendReliableMessage( slot, msg );
		}
		if ( firstTimePicked ) {
			firstTimePicked = false;
			ActivateTargets( player );
		}
		return true;
	}

	float respawn = spawnArgs.GetFloat( "respawn" );
	bool dropped = spawnArgs.GetBool( "dropped" );
	bool no_respawn = spawnArgs.GetBool( "no_respawn" );

	if ( (!gameLocal.mpGame.IsGametypeCoopBased() || gameLocal.serverInfo.GetBool("si_itemRespawn") ) && gameLocal.isMultiplayer && respawn == 0.0f ) {
		respawn = 20.0f;
	}

	if ( gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased() ) { //client-side pickup for coop
		if ( !CS_GiveToPlayer( player ) ) {
			return false;
		}

		StartSound( "snd_acquire", SND_CHANNEL_ITEM, 0, false, NULL );

		// clear our contents so the object isn't picked up twice
		GetPhysics()->SetContents( 0 );

		// hide the model
		Hide();
		// add the highlight shell
		if ( itemShellHandle != -1 ) {
			gameRenderWorld->FreeEntityDef( itemShellHandle );
			itemShellHandle = -1;
		}

		if ( respawn && !dropped && !no_respawn ) {
			//common->Printf("Item should respawn in %f seconds\n", respawn);
			const char *sfx = spawnArgs.GetString( "fxRespawn" );
			//if ( sfx && *sfx ) {
			//	PostEventSec( &EV_RespawnFx, respawn - 0.5f );
			//}
			CS_PostEventSec( &EV_RespawnItem, respawn );
		}
		BecomeInactive( TH_THINK );
		return true;
	}
	
	//server-side - Singleplayer pickup


	if ( !GiveToPlayer( player ) ) {
		// These Hell pickups arm trigger_once entities. A carried weapon and
		// full reserve must not skip the encounter. Leave the ammo available
		// for later and dispatch the original links at most once.
		if ( !gameLocal.isMultiplayer && player && player->health > 0 && targets.Num() &&
		     ( name == "weapon_chaingun_3" || name == "weapon_plasmagun_1" || name == "weapon_bfg_1" ) ) {
			idStr map = gameLocal.GetMapName();
			map.StripFileExtension();
			if ( !map.Icmp( "maps/game/hell1" ) ) {
				ActivateTargets( player );
				targets.Clear();
			}
		}
		return false;
	}

	if ( gameLocal.isServer && !gameLocal.mpGame.IsGametypeCoopBased() ) { //not sending events in coop
		ServerSendEvent( EVENT_PICKUP, NULL, false, -1 );
	}

	if(!gameLocal.isMultiplayer && gameLocal.world && name=="moveable_item_pistol_2" &&
	   idStr::FindText(gameLocal.GetMapName(),"mc_underground",false)>=0)
		gameLocal.world->spawnArgs.SetBool("rp_ryan_unarmed",true);
	const char *moduleIcon = spawnArgs.GetString( "hud_module_icon" );
	if ( *moduleIcon && player->hud && !gameLocal.isMultiplayer ) {
		player->hud->SetStateString( "module_icon", moduleIcon );
		player->hud->SetStateString( "module_name", common->GetLanguageDict()->GetString( spawnArgs.GetString( "inv_name" ) ) );
		player->hud->StateChanged( gameLocal.time );
		player->hud->HandleNamedEvent( "newWeaponModule" );
	}

	// play pickup sound
	StartSound( "snd_acquire", SND_CHANNEL_ITEM, 0, false, NULL );

	ActivateTargets( player );
	GetPhysics()->SetContents( 0 );
	Hide();

	// add the highlight shell
	if ( itemShellHandle != -1  ) {
		gameRenderWorld->FreeEntityDef( itemShellHandle );
		itemShellHandle = -1;
	}

	if ( respawn && !dropped && !no_respawn ) {
		const char *sfx = spawnArgs.GetString( "fxRespawn" );
		if ( sfx && *sfx ) {
			PostEventSec( &EV_RespawnFx, respawn - 0.5f );
		}
		PostEventSec( &EV_RespawnItem, respawn );
	} else if ( !spawnArgs.GetBool( "inv_objective" ) && !no_respawn ) {
		// give some time for the pickup sound to play
		// FIXME: Play on the owner
		if ( !spawnArgs.GetBool( "inv_carry" ) ) {
			PostEventMS( &EV_Remove, 5000 );
		}
	}

	BecomeInactive( TH_THINK );
	return true;
}

/*
================
idItem::ClientPredictionThink
================
*/
void idItem::ClientPredictionThink( void ) {
	// only think forward because the state is not synced through snapshots
	if ( !gameLocal.isNewFrame ) {
		return;
	}
	Think();
}

/*
================
idItem::WriteFromSnapshot
================
*/
void idItem::WriteToSnapshot( idBitMsgDelta &msg ) const {
	msg.WriteBits( IsHidden(), 1 );
	if ( gameLocal.gameType == GAME_COOP ) {
		// The client knows only the class of an item that the campaign placed at run time.
		const bool placed = !isMapEntity && !IsType( idMoveableItem::Type );
		msg.WriteBits( placed, 1 );
		if ( placed ) {
			const idVec3 &at = GetPhysics()->GetOrigin();
			const idCQuat turn = GetPhysics()->GetAxis().ToCQuat();
			for ( int i = 0; i < 3; ++i ) msg.WriteFloat( at[i] );
			for ( int i = 0; i < 3; ++i ) msg.WriteFloat( turn[i] );
			msg.WriteBits( name == "reprisal_mars_armory_shield", 1 );
		}
		const bool personal = IsPersonalCoopPickup();
		msg.WriteBits( personal, 1 );
		if ( personal ) {
			unsigned int claims = 0;
			for ( int i = 0; i < MAX_CLIENTS; ++i ) {
				idEntity *player = gameLocal.entities[i];
				if ( player && player->IsType( idPlayer::Type ) &&
					( coopPickupSpawns[i] == gameLocal.GetSpawnId( player ) ||
					  coopPickupOwners.FindIndex( static_cast<idPlayer *>( player )->CoopProfileKey() ) >= 0 ) ) {
					claims |= 1U << i;
				}
			}
			msg.WriteInt( claims );
		}
	}
}

/*
================
idItem::ReadFromSnapshot
================
*/
void idItem::ReadFromSnapshot( const idBitMsgDelta &msg ) {
	bool hidden = msg.ReadBits( 1 ) != 0;
	if ( gameLocal.gameType == GAME_COOP && msg.ReadBits( 1 ) ) {
		idVec3 at;
		idCQuat turn;
		for ( int i = 0; i < 3; ++i ) at[i] = msg.ReadFloat();
		for ( int i = 0; i < 3; ++i ) turn[i] = msg.ReadFloat();
		if ( msg.ReadBits( 1 ) && !spawnArgs.GetBool( "coop_bench_model" ) ) {
			spawnArgs.SetBool( "coop_bench_model", true );
			SetModel( "models/action/zsec_shield/assembly.ase" );
		}
		const idMat3 axis = turn.ToMat3();
		if ( at != GetPhysics()->GetOrigin() || !axis.Compare( GetPhysics()->GetAxis(), 0.001f ) ) {
			orgOrigin = at;
			SetOrigin( at );
			SetAxis( axis );
			UpdateVisuals();
		}
	}
	if ( gameLocal.gameType == GAME_COOP && msg.ReadBits( 1 ) ) {
		const unsigned int claims = msg.ReadInt();
		const bool picked = gameLocal.localClientNum >= 0 && ( claims & ( 1U << gameLocal.localClientNum ) ) != 0;
		const bool wasPicked = coopPickupHidden;
		if ( picked && !wasPicked ) {
			if ( itemShellHandle != -1 ) {
				gameRenderWorld->FreeEntityDef( itemShellHandle );
				itemShellHandle = -1;
			}
		}
		coopPickupHidden = picked;
		hidden |= picked;
	}
	if ( hidden ) {
		Hide();
	} else {
		Show();
	}
}

/*
================
idItem::ClientReceiveEvent
================
*/
bool idItem::ClientReceiveEvent( int event, int time, const idBitMsg &msg ) {

	switch( event ) {
		case EVENT_CANPICKUP: {
			canPickUp = msg.ReadBits( 1 );
#ifdef COOP_TEST
		if(getenv("COOP_LIMB")) gameLocal.Printf("UNLOCK %s pickup=%d\n",GetName(),canPickUp);
#endif
			return true;
		}

		case EVENT_PICKUP: {

			// play pickup sound
			StartSound( "snd_acquire", SND_CHANNEL_ITEM, 0, false, NULL );

			// hide the model
			Hide();

			// remove the highlight shell
			if ( itemShellHandle != -1 ) {
				gameRenderWorld->FreeEntityDef( itemShellHandle );
				itemShellHandle = -1;
			}
			return true;
		}
		case EVENT_RESPAWN: {
			Event_Respawn();
			return true;
		}
		case EVENT_RESPAWNFX: {
			Event_RespawnFx();
			return true;
		}
		default:
			break;
	}

	return idEntity::ClientReceiveEvent( event, time, msg );
}

/*
================
idItem::Event_DropToFloor
================
*/
void idItem::Event_DropToFloor( void ) {
	trace_t trace;

	// don't drop the floor if bound to another entity
	if ( GetBindMaster() != NULL && GetBindMaster() != this ) {
		return;
	}

	gameLocal.clip.TraceBounds( trace, renderEntity.origin, renderEntity.origin - idVec3( 0, 0, 64 ), renderEntity.bounds, MASK_SOLID | CONTENTS_CORPSE, this );
	SetOrigin( trace.endpos );
}

/*
================
idItem::Event_Touch
================
*/
void idItem::Event_Touch( idEntity *other, trace_t *trace ) {

	if ( !other || !other->IsType( idPlayer::Type ) ) {
		return;
	}

	if ( !canPickUp ) {
		return;
	}

	Pickup( static_cast<idPlayer *>(other) );
}

/*
================
idItem::Event_Trigger
================
*/
void idItem::Event_Trigger( idEntity *activator ) {
	// trigger_once_96 enables weapons, then trigger_relay_255 issues the pistol.
	if(gameLocal.isServer && gameLocal.gameType==GAME_COOP && !idStr::Icmp(GetName(),"weapon_pistol_1") &&
	   !idStr::Icmp(GetEntityDefName(),"weapon_pistol") && spawnArgs.GetBool("no_touch") &&
	   !gameLocal.world->spawnArgs.GetBool("no_Weapons") &&
	   !idStr::IcmpPath(gameLocal.GetMapName(),"maps/game/mc_underground.map")){
		if(gameLocal.world->spawnArgs.GetBool("coop_pistol_issued"))return;
		gameLocal.world->spawnArgs.SetBool("coop_pistol_issued",true);
		for(int j=0;j<gameLocal.numClients;j++){
			idPlayer *p=gameLocal.GetClientByNum(j);
			if(!p || p==activator || p->spectating)continue;
			const int slot=p->SlotForWeapon("weapon_pistol");
			if(slot>=0 && !(p->inventory.weapons&(1<<slot)))GiveToPlayer(p);
		}
	}

	// A story relay reveals the cabinet for a normal touch pickup. It must
	// never award the weapon remotely or respawn it on a repeat activation.
	const char *rackName = spawnArgs.GetString( "reprisal_reveal_rack" );
	if ( *rackName ) {
		idEntity *rack = gameLocal.FindEntity( rackName );
		if ( rack && rack->IsHidden() ) {
			rack->Show();
			Show();
			GetPhysics()->SetContents( CONTENTS_TRIGGER );
		}
		return;
	}

	if ( !canPickUp && spawnArgs.GetBool( "triggerFirst" ) ) {
		canPickUp = true;
#ifdef COOP_TEST
		if(getenv("COOP_LIMB")) gameLocal.Printf("UNLOCK %s pickup=%d\n",GetName(),canPickUp);
#endif
		if ( gameLocal.isServer && gameLocal.mpGame.IsGametypeCoopBased() ) {
			idBitMsg	msg;
			byte		msgBuf[MAX_EVENT_PARAM_SIZE];

			msg.Init( msgBuf, sizeof( msgBuf ) );
			msg.BeginWriting();
			msg.WriteBits( true, 1 );

			ServerSendEvent( EVENT_CANPICKUP, &msg, true, -1 , true);
		}
		return;
	}

	if ( gameLocal.isServer && IsPersonalCoopPickup() && spawnArgs.GetBool( "no_touch" ) ) {
		// Script-issued equipment keeps its original gate. Each player gets a claim.
		canPickUp = true;
		GetPhysics()->SetContents( CONTENTS_TRIGGER );
		for ( int i = 0; i < gameLocal.numClients; ++i ) {
			idPlayer *p = gameLocal.GetClientByNum( i );
			if ( p ) Pickup( p );
		}
		return;
	}
	if ( activator && activator->IsType( idPlayer::Type ) ) {
		Pickup( static_cast<idPlayer *>( activator ) );
	}
}

/*
================
idItem::Event_Respawn
================
*/
void idItem::Event_Respawn( void ) {
	if ( gameLocal.isServer && !gameLocal.mpGame.IsGametypeCoopBased() ) {  //not sending events in coop
		ServerSendEvent( EVENT_RESPAWN, NULL, false, -1 );
	}
	BecomeActive( TH_THINK );
	Show();
	inViewTime = -1000;
	lastCycle = -1;
	GetPhysics()->SetContents( CONTENTS_TRIGGER );
	SetOrigin( orgOrigin );
	StartSound( "snd_respawn", SND_CHANNEL_ITEM, 0, false, NULL );
	CancelEvents( &EV_RespawnItem ); // don't double respawn
}

/*
================
idItem::Event_RespawnFx
================
*/
void idItem::Event_RespawnFx( void ) {
	if ( gameLocal.isServer && !gameLocal.mpGame.IsGametypeCoopBased() ) { //not sending events in coop
		ServerSendEvent( EVENT_RESPAWNFX, NULL, false, -1 );
	}
	const char *sfx = spawnArgs.GetString( "fxRespawn" );
	if ( sfx && *sfx ) {
		idEntityFx::StartFx( sfx, NULL, NULL, this, true );
	}
}

/*
===============================================================================

  idItemPowerup

===============================================================================
*/

/*
===============
idItemPowerup
===============
*/

CLASS_DECLARATION( idItem, idItemPowerup )
END_CLASS

/*
================
idItemPowerup::idItemPowerup
================
*/
idItemPowerup::idItemPowerup() {
	time = 0;
	type = 0;
}

/*
================
idItemPowerup::Save
================
*/
void idItemPowerup::Save( idSaveGame *savefile ) const {
	savefile->WriteInt( time );
	savefile->WriteInt( type );
}

/*
================
idItemPowerup::Restore
================
*/
void idItemPowerup::Restore( idRestoreGame *savefile ) {
	savefile->ReadInt( time );
	savefile->ReadInt( type );
}

/*
================
idItemPowerup::Spawn
================
*/
void idItemPowerup::Spawn( void ) {
	time = spawnArgs.GetInt( "time", "30" );
	type = spawnArgs.GetInt( "type", "0" );
}

/*
================
idItemPowerup::GiveToPlayer
================
*/
bool idItemPowerup::GiveToPlayer( idPlayer *player ) {
	if ( player->spectating ) {
		return false;
	}

	if (gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased()){ //how the fuck this point is reached?
		return false;
	}

	player->GivePowerUp( type, time * 1000 );
	if ( type == BERSERK ) CampaignHordes::BerserkPickup( name, player );
	return true;
}

/*
===============================================================================

  idObjective

===============================================================================
*/

CLASS_DECLARATION( idItem, idObjective )
	EVENT( EV_Activate,			idObjective::Event_Trigger )
	EVENT( EV_HideObjective,	idObjective::Event_HideObjective )
	EVENT( EV_GetPlayerPos,		idObjective::Event_GetPlayerPos )
	EVENT( EV_CamShot,			idObjective::Event_CamShot )
END_CLASS

/*
================
idObjective::idObjective
================
*/
idObjective::idObjective() {
	playerPos.Zero();
}

/*
================
idObjective::Save
================
*/
void idObjective::Save( idSaveGame *savefile ) const {
	savefile->WriteVec3( playerPos );
}

/*
================
idObjective::Restore
================
*/
void idObjective::Restore( idRestoreGame *savefile ) {
	savefile->ReadVec3( playerPos );
	PostEventMS( &EV_CamShot, 250 );
}

/*
================
idObjective::Spawn
================
*/
void idObjective::Spawn( void ) {
	Hide();
	gameLocal.Printf("[COOP] idObjective spawned...\n");
	PostEventMS( &EV_CamShot, 250 );
}

/*
================
idObjective::Event_Screenshot
================
*/
void idObjective::Event_CamShot( ) {
	const char *camName;
	idStr shotName = gameLocal.GetMapName();
	shotName.StripFileExtension();
	shotName += "/";
	shotName += spawnArgs.GetString( "screenshot" );
	shotName.SetFileExtension( ".tga" );
	if ( spawnArgs.GetString( "camShot", "", &camName ) ) {
		idEntity *ent = gameLocal.FindEntity( camName );
		if ( ent && ent->cameraTarget ) {
			const renderView_t *view = ent->cameraTarget->GetRenderView();
			renderView_t fullView = *view;
			fullView.width = SCREEN_WIDTH;
			fullView.height = SCREEN_HEIGHT;
			// draw a view to a texture
			renderSystem->CropRenderSize( 256, 256, true );
			gameRenderWorld->RenderScene( &fullView );
			renderSystem->CaptureRenderToFile( shotName );
			renderSystem->UnCrop();
		}
	}
}

/*
================
idObjective::Event_Trigger
================
*/
// A completion notice and its successor can share the HUD for a frame.
// An old movement timer must never close the new objective.
static bool OwnsObjectiveNotice( idPlayer *player, const idDict &args, int kind ) {
	return player && player->hud && player->hud->State().GetInt( "objective" ) == kind &&
		!idStr::Icmp( player->hud->State().GetString( "objectivetitle" ), args.GetString( "objectivetitle" ) );
}

void idObjective::Event_Trigger( idEntity *activator ) {
	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isClient) {
		return;
	}
	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isServer) {
		ServerSendEvent( EVENT_TRIGGER, NULL, true, -1 );
		if ( spawnArgs.GetString( "inv_objective", NULL ) ) gameLocal.world->spawnArgs.Set( va( "coop_objective:%s", name.c_str() ), spawnArgs.GetString( "objectivetitle" ) );
	}
	gameLocal.Printf("[COOP] idObjective Event_Trigger...\n");

	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( player && !player->spectating ) {

		//Pickup( player );

		if ( spawnArgs.GetString( "inv_objective", NULL ) ) {
			if ( player && player->hud ) {
				idStr shotName = gameLocal.GetMapName();
				shotName.StripFileExtension();
				shotName += "/";
				shotName += spawnArgs.GetString( "screenshot" );
				shotName.SetFileExtension( ".tga" );
				player->hud->SetStateString( "screenshot", shotName );
				player->hud->SetStateString( "objective", "1" );
				player->hud->SetStateString( "objectivetext", spawnArgs.GetString( "objectivetext" ) );
				player->hud->SetStateString( "objectivetitle", spawnArgs.GetString( "objectivetitle" ) );
				player->GiveObjective( spawnArgs.GetString( "objectivetitle" ), spawnArgs.GetString( "objectivetext" ), shotName );
				idStr map = gameLocal.GetMapName();
				map.StripFileExtension();
				if ( !map.IcmpPath( "maps/game/mars_city1" ) && !name.Icmp( "item_objective_2" ) ) {
					spawnArgs.SetInt( "rp_read_until", gameLocal.time + 6000 );
					gameLocal.world->spawnArgs.SetBool( "rp_kelly_briefed", true );
					idEntity *guard = gameLocal.FindEntity( "reprisal_monorail_guard" );
					const idDict *profile = gameLocal.FindEntityDefDict( "reprisal_monorail_marine", false );
					if ( guard && guard->IsType( idAI::Type ) && profile ) static_cast<idAI *>( guard )->RestoreMarinePost( *profile );
				}

				// a tad slow but keeps from having to update all objectives in all maps with a name ptr
				for( int i = 0; i < gameLocal.num_entities; i++ ) {
					if ( gameLocal.entities[ i ] && gameLocal.entities[ i ]->IsType( idObjectiveComplete::Type ) ) {
						if ( idStr::Icmp( spawnArgs.GetString( "objectivetitle" ), gameLocal.entities[ i ]->spawnArgs.GetString( "objectivetitle" ) ) == 0 ){
							gameLocal.entities[ i ]->spawnArgs.SetBool( "objEnabled", true );
							break;
						}
					}
				}
				PostEventMS( &EV_GetPlayerPos, 2000 );
			}
		}
	}
}

/*
================
idObjective::Event_GetPlayerPos
================
*/
void idObjective::Event_GetPlayerPos() {
	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( player ) {
		playerPos = player->GetPhysics()->GetOrigin();
		if (gameLocal.isClient) {
			CS_PostEventMS( &EV_HideObjective, 100, player );
		} else {
			PostEventMS( &EV_HideObjective, 100, player );
		}
	}
}

/*
================
idObjective::Event_HideObjective
================
*/
void idObjective::Event_HideObjective(idEntity *e) {
	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( !OwnsObjectiveNotice( player, spawnArgs, 1 ) ) {
		PostEventMS( &EV_Remove, 0 );
		return;
	}
	if ( spawnArgs.FindKey( "rp_read_until" ) ) {
		if ( gameLocal.inCinematic || gameLocal.GetCamera() || player->GetPrivateCameraView() ) {
			spawnArgs.SetInt( "rp_read_until", gameLocal.time + 6000 );
		}
		if ( gameLocal.time < spawnArgs.GetInt( "rp_read_until" ) ) {
			PostEventMS( &EV_HideObjective, 100, player );
			return;
		}
	}
	{
		idVec3 v = player->GetPhysics()->GetOrigin() - playerPos;
		if ( v.Length() > 64.0f ) {
			player->HideObjective();
			if (gameLocal.isClient) {
				CS_PostEventMS( &EV_Remove, 0 );
			} else {
				PostEventMS( &EV_Remove, 0 );
			}
			
		} else {
			if (gameLocal.isClient) {
				CS_PostEventMS( &EV_HideObjective, 100, player );
			} else {
				PostEventMS( &EV_HideObjective, 100, player );
			}
		}
	}
}

/*
================
idObjective::CS_Event_Trigger
================
*/
void idObjective::CS_Event_Trigger( idEntity *activator ) {

	assert( gameLocal.isClient );

	gameLocal.Printf("[COOP] idObjective CS_Event_Trigger...\n");

	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( player ) {

		//Pickup( player );

		if ( spawnArgs.GetString( "inv_objective", NULL ) ) {
			if ( player && player->hud ) {
				idStr shotName = gameLocal.GetMapName();
				shotName.StripFileExtension();
				shotName += "/";
				shotName += spawnArgs.GetString( "screenshot" );
				shotName.SetFileExtension( ".tga" );
				player->hud->SetStateString( "screenshot", shotName );
				player->hud->SetStateString( "objective", "1" );
				player->hud->SetStateString( "objectivetext", spawnArgs.GetString( "objectivetext" ) );
				player->hud->SetStateString( "objectivetitle", spawnArgs.GetString( "objectivetitle" ) );
				player->GiveObjective( spawnArgs.GetString( "objectivetitle" ), spawnArgs.GetString( "objectivetext" ), shotName );

				// a tad slow but keeps from having to update all objectives in all maps with a name ptr
				for( int i = 0; i < gameLocal.num_entities; i++ ) {
					if ( gameLocal.entities[ i ] && gameLocal.entities[ i ]->IsType( idObjectiveComplete::Type ) ) {
						if ( idStr::Icmp( spawnArgs.GetString( "objectivetitle" ), gameLocal.entities[ i ]->spawnArgs.GetString( "objectivetitle" ) ) == 0 ){
							gameLocal.entities[ i ]->spawnArgs.SetBool( "objEnabled", true );
							break;
						}
					}
				}
				CS_PostEventMS( &EV_GetPlayerPos, 2000 );
			}
		}
	}
}

/*
================
idObjective::ClientReceiveEvent
================
*/
bool	idObjective::ClientReceiveEvent( int event, int time, const idBitMsg &msg )
{
	switch( event ) {
		case EVENT_TRIGGER: {
			CS_Event_Trigger(NULL);
			return true;
		}
		default:
			break;
	}

	return idItem::ClientReceiveEvent( event, time, msg );
}

/*
===============================================================================

  idVideoCDItem

===============================================================================
*/

CLASS_DECLARATION( idItem, idVideoCDItem )
END_CLASS

/*
================
idVideoCDItem::Spawn
================
*/
void idVideoCDItem::Spawn( void ) {
}

/*
================
idVideoCDItem::GiveToPlayer
================
*/
bool idVideoCDItem::GiveToPlayer( idPlayer *player ) {
	idStr str = spawnArgs.GetString( "video" );
	if ( player && str.Length() ) {
		player->GiveVideo( str, &spawnArgs );
	}
	return true;
}

/*
================
idVideoCDItem::CS_GiveToPlayer
================
*/
bool idVideoCDItem::CS_GiveToPlayer( idPlayer *player ) {
	return GiveToPlayer(player); //by now exactly the same
}


/*
===============================================================================

  idPDAItem

===============================================================================
*/

CLASS_DECLARATION( idItem, idPDAItem )
END_CLASS

/*
================
idPDAItem::GiveToPlayer
================
*/
bool idPDAItem::GiveToPlayer(idPlayer *player) {
	if (gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased()) { //disable pda pickup in COOP to avoid crash
		return true;
	}
	const char *str = spawnArgs.GetString( "pda_name" );
	if ( player ) {
		if (gameLocal.mpGame.IsGametypeCoopBased()) {
			gameLocal.SaveGlobalInventory(&spawnArgs);
		}
		player->GivePDA( str, &spawnArgs);
	}
	return true;
}

/*
================
idPDAItem::CS_GiveToPlayer
================
*/
bool idPDAItem::CS_GiveToPlayer(idPlayer *player) {
	const char *str = spawnArgs.GetString( "pda_name" );
	if ( player ) {
		player->CS_GivePDA( str, &spawnArgs );
	}
	return true;
}

/*
===============================================================================

  idMoveableItem

===============================================================================
*/

CLASS_DECLARATION( idItem, idMoveableItem )
	EVENT( EV_DropToFloor,	idMoveableItem::Event_DropToFloor )
	EVENT( EV_Gib,			idMoveableItem::Event_Gib )
END_CLASS

/*
================
idMoveableItem::idMoveableItem
================
*/
idMoveableItem::idMoveableItem() {
	trigger = NULL;
	smoke = NULL;
	smokeTime = 0;
	fl.coopNetworkSync = true; //sync moveable items in coop
}

/*
================
idMoveableItem::~idMoveableItem
================
*/
idMoveableItem::~idMoveableItem() {
	if ( trigger ) {
		delete trigger;
	}
}

/*
================
idMoveableItem::Save
================
*/
void idMoveableItem::Save( idSaveGame *savefile ) const {
	savefile->WriteStaticObject( physicsObj );

	savefile->WriteClipModel( trigger );

	savefile->WriteParticle( smoke );
	savefile->WriteInt( smokeTime );
}

/*
================
idMoveableItem::Restore
================
*/
static void SetShieldPickupModel( idMoveableItem& item ) {
	if ( !gameLocal.isMultiplayer && !idStr::Icmp( item.GetEntityDefName(), "moveable_item_shield" ) ) {
		item.SetModel( "models/action/zsec_shield/assembly.ase" );
	}
}

void idMoveableItem::Restore( idRestoreGame *savefile ) {
	savefile->ReadStaticObject( physicsObj );
	RestorePhysics( &physicsObj );

	savefile->ReadClipModel( trigger );

	savefile->ReadParticle( smoke );
	savefile->ReadInt( smokeTime );
	SetShieldPickupModel( *this );
}

/*
================
idMoveableItem::Spawn
================
*/
void idMoveableItem::Spawn( void ) {
	idTraceModel trm;
	float density, friction, bouncyness, tsize;
	idStr clipModelName;
	idBounds bounds;

	// create a trigger for item pickup
	spawnArgs.GetFloat( "triggersize", "16.0", tsize );
	trigger = new idClipModel( idTraceModel( idBounds( vec3_origin ).Expand( tsize ) ) );
	trigger->Link( gameLocal.clip, this, 0, GetPhysics()->GetOrigin(), GetPhysics()->GetAxis() );
	trigger->SetContents( CONTENTS_TRIGGER );

	// check if a clip model is set
	spawnArgs.GetString( "clipmodel", "", clipModelName );
	if ( !clipModelName[0] ) {
		clipModelName = spawnArgs.GetString( "model" );		// use the visual model
	}

	// load the trace model
	if ( spawnArgs.GetBool( "remake_ammo_box" ) && !*spawnArgs.GetString( "clipmodel" ) ) {
		// Retail static ammo models do not require a convex rigid-body hull.
		trm.SetupBox( renderEntity.hModel->Bounds( &renderEntity ) );
	} else if ( !collisionModelManager->TrmFromModel( clipModelName, trm ) ) {
		gameLocal.Error( "idMoveableItem '%s': cannot load collision model %s", name.c_str(), clipModelName.c_str() );
		return;
	}

	// if the model should be shrinked
	if ( spawnArgs.GetBool( "clipshrink" ) ) {
		trm.Shrink( CM_CLIP_EPSILON );
	}

	// get rigid body properties
	spawnArgs.GetFloat( "density", "0.5", density );
	density = idMath::ClampFloat( 0.001f, 1000.0f, density );
	spawnArgs.GetFloat( "friction", "0.05", friction );
	friction = idMath::ClampFloat( 0.0f, 1.0f, friction );
	spawnArgs.GetFloat( "bouncyness", "0.6", bouncyness );
	bouncyness = idMath::ClampFloat( 0.0f, 1.0f, bouncyness );

	// setup the physics
	physicsObj.SetSelf( this );
	physicsObj.SetClipModel( new idClipModel( trm ), density );
	physicsObj.SetOrigin( GetPhysics()->GetOrigin() );
	physicsObj.SetAxis( GetPhysics()->GetAxis() );
	physicsObj.SetBouncyness( bouncyness );
	physicsObj.SetFriction( 0.6f, 0.6f, friction );
	physicsObj.SetGravity( gameLocal.GetGravity() );
	physicsObj.SetContents( CONTENTS_RENDERMODEL );
	physicsObj.SetClipMask( MASK_SOLID | CONTENTS_MOVEABLECLIP );
	SetPhysics( &physicsObj );
	SetShieldPickupModel( *this );

	smoke = NULL;
	smokeTime = 0;
	const char *smokeName = spawnArgs.GetString( "smoke_trail" );
	if ( *smokeName != '\0' ) {
		smoke = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, smokeName ) );
		smokeTime = gameLocal.time;
		BecomeActive( TH_UPDATEPARTICLES );
	}
}

/*
================
idMoveableItem::Think
================
*/
void idMoveableItem::Think( void ) {

	RunPhysics();

	if ( thinkFlags & TH_PHYSICS ) {
		// update trigger position
		trigger->Link( gameLocal.clip, this, 0, GetPhysics()->GetOrigin(), mat3_identity );
	}

	if ( thinkFlags & TH_UPDATEPARTICLES ) {
		if ( !gameLocal.smokeParticles->EmitSmoke( smoke, smokeTime, gameLocal.random.CRandomFloat(), GetPhysics()->GetOrigin(), GetPhysics()->GetAxis() ) ) {
			smokeTime = 0;
			BecomeInactive( TH_UPDATEPARTICLES );
		}
	}

	Present();
}

/*
================
idMoveableItem::Pickup
================
*/
bool idMoveableItem::Pickup( idPlayer *player ) {
	
	bool ret = idItem::Pickup( player );
	if ( ret && !IsPersonalCoopPickup() ) {
		trigger->SetContents( 0 );
	}
	return ret;
}

/*
================
idMoveableItem::DropItem
================
*/
idEntity *idMoveableItem::DropItem( const char *classname, const idVec3 &origin, const idMat3 &axis, const idVec3 &velocity, int activateDelay, int removeDelay ) {
	idDict args;
	idEntity *item;

	args.Set( "classname", classname );
	args.Set( "dropped", "1" );

	// we sometimes drop idMoveables here, so set 'nodrop' to 1 so that it doesn't get put on the floor
	args.Set( "nodrop", "1" );

	if ( activateDelay ) {
		args.SetBool( "triggerFirst", true );
	}

	gameLocal.SpawnEntityDef( args, &item );
	if ( item ) {
		// set item position
		item->GetPhysics()->SetOrigin( origin );
		item->GetPhysics()->SetAxis( axis );
		item->GetPhysics()->SetLinearVelocity( velocity );
		item->UpdateVisuals();
		if ( activateDelay ) {
			item->PostEventMS( &EV_Activate, activateDelay, item );
		}
		if ( !removeDelay ) {
			removeDelay = 5 * 60 * 1000;
		}
		// always remove a dropped item after 5 minutes in case it dropped to an unreachable location
		item->PostEventMS( &EV_Remove, removeDelay );
	}
	return item;
}

/*
================
idMoveableItem::DropItems

  The entity should have the following key/value pairs set:
	"def_drop<type>Item"			"item def"
	"drop<type>ItemJoint"			"joint name"
	"drop<type>ItemRotation"		"pitch yaw roll"
	"drop<type>ItemOffset"			"x y z"
	"skin_drop<type>"				"skin name"
  To drop multiple items the following key/value pairs can be used:
	"def_drop<type>Item<X>"			"item def"
	"drop<type>Item<X>Joint"		"joint name"
	"drop<type>Item<X>Rotation"		"pitch yaw roll"
	"drop<type>Item<X>Offset"		"x y z"
  where <X> is an aribtrary string.
================
*/
void idMoveableItem::DropItems( idAnimatedEntity  *ent, const char *type, idList<idEntity *> *list ) {
	const idKeyValue *kv;
	const char *skinName, *c, *jointName;
	idStr key, key2;
	idVec3 origin;
	idMat3 axis;
	idAngles angles;
	const idDeclSkin *skin;
	jointHandle_t joint;
	idEntity *item;

	int volleyGun=0;
	// drop all items
	kv = ent->spawnArgs.MatchPrefix( va( "def_drop%sItem", type ), NULL );
	while ( kv ) {

		c = kv->GetKey().c_str() + kv->GetKey().Length();
		if ( idStr::Icmp( c - 5, "Joint" ) != 0 && idStr::Icmp( c - 8, "Rotation" ) != 0 ) {

			key = kv->GetKey().c_str() + 4;
			key2 = key;
			key += "Joint";
			key2 += "Offset";
			jointName = ent->spawnArgs.GetString( key );
			joint = ent->GetAnimator()->GetJointHandle( jointName );
			if ( !ent->GetJointWorldTransform( joint, gameLocal.time, origin, axis ) ) {
				gameLocal.Warning( "%s refers to invalid joint '%s' on entity '%s'\n", key.c_str(), jointName, ent->name.c_str() );
				origin = ent->GetPhysics()->GetOrigin();
				axis = ent->GetPhysics()->GetAxis();
			}
			if ( g_dropItemRotation.GetString()[0] ) {
				angles.Zero();
				sscanf( g_dropItemRotation.GetString(), "%f %f %f", &angles.pitch, &angles.yaw, &angles.roll );
			} else {
				key = kv->GetKey().c_str() + 4;
				key += "Rotation";
				ent->spawnArgs.GetAngles( key, "0 0 0", angles );
			}
			axis = angles.ToMat3() * axis;

			origin += ent->spawnArgs.GetVector( key2, "0 0 0" );

			item = DropItem( kv->GetValue(), origin, axis, vec3_origin, 0, 0 );
			if(item && ent->spawnArgs.GetInt("rp_escort") && ent->spawnArgs.GetBool("reprisal_ally") && !kv->GetKey().Icmp("def_dropDeathItem9")) {
				// Only a fallen squadmate's gun stays until collected or level change.
				item->CancelEvents(&EV_Remove);
				item->spawnArgs.SetBool("rp_squad_drop",true);
				if(g_debugDamage.GetBool())gameLocal.Printf("Field drop %s %s\n",ent->GetName(),item->GetEntityDefName());
			}
			if ( item && ent->spawnArgs.FindKey("reprisal_fall_volley") && !kv->GetValue().Icmp("moveable_item_machinegun") )
				volleyGun=gameLocal.GetSpawnId(item);
			if ( item && ent->spawnArgs.GetInt( "reprisal_test_desk" ) )
				item->spawnArgs.SetInt( "reprisal_test_desk", ent->spawnArgs.GetInt( "reprisal_test_desk" ) );
			if ( list && item ) {
				list->Append( item );
			}
		}

		kv = ent->spawnArgs.MatchPrefix( va( "def_drop%sItem", type ), kv );
	}

	if ( volleyGun ) ent->spawnArgs.SetInt("reprisal_fall_gun",volleyGun);
	// change the skin to hide all items
	skinName = ent->spawnArgs.GetString( va( "skin_drop%s", type ) );
	if ( skinName[0] ) {
		skin = declManager->FindSkin( skinName );
		ent->SetSkin( skin );
	}
}

/*
======================
idMoveableItem::WriteToSnapshot
======================
*/
void idMoveableItem::WriteToSnapshot( idBitMsgDelta &msg ) const {
	physicsObj.WriteToSnapshot( msg );
	if ( gameLocal.gameType == GAME_COOP ) idItem::WriteToSnapshot( msg );
}

/*
======================
idMoveableItem::ReadFromSnapshot
======================
*/
void idMoveableItem::ReadFromSnapshot( const idBitMsgDelta &msg ) {
	physicsObj.ReadFromSnapshot( msg );
	if ( gameLocal.gameType == GAME_COOP ) idItem::ReadFromSnapshot( msg );
	if ( msg.HasChanged() ) {
		UpdateVisuals();
	}
}

/*
============
idMoveableItem::Gib
============
*/
void idMoveableItem::Gib( const idVec3 &dir, const char *damageDefName ) {
	// spawn smoke puff
	const char *smokeName = spawnArgs.GetString( "smoke_gib" );
	if ( *smokeName != '\0' ) {
		const idDeclParticle *smoke = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, smokeName ) );
		gameLocal.smokeParticles->EmitSmoke( smoke, gameLocal.time, gameLocal.random.CRandomFloat(), renderEntity.origin, renderEntity.axis );
	}
	// remove the entity
	PostEventMS( &EV_Remove, 0 );
}

/*
================
idMoveableItem::Event_DropToFloor
================
*/
void idMoveableItem::Event_DropToFloor( void ) {
	// the physics will drop the moveable to the floor
}

/*
============
idMoveableItem::Event_Gib
============
*/
void idMoveableItem::Event_Gib( const char *damageDefName ) {
	Gib( idVec3( 0, 0, 1 ), damageDefName );
}

/*
===============================================================================

  idMoveablePDAItem

===============================================================================
*/

CLASS_DECLARATION( idMoveableItem, idMoveablePDAItem )
END_CLASS

/*
================
idMoveablePDAItem::GiveToPlayer
================
*/
bool idMoveablePDAItem::GiveToPlayer(idPlayer *player) {

	if (gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased()) { //disable pda pickup in COOP to avoid crash
		return true;
	}

	const char *str = spawnArgs.GetString( "pda_name" );
	if ( player ) {
		player->GivePDA( str, &spawnArgs);
	}
	return true;
}


/*
================
idMoveablePDAItem::CS_GiveToPlayer
================
*/
bool idMoveablePDAItem::CS_GiveToPlayer(idPlayer *player) {
	const char *str = spawnArgs.GetString( "pda_name" );
	if ( player ) {
		player->CS_GivePDA( str, &spawnArgs );
	}
	return true;
}

/*
===============================================================================

  idItemRemover

===============================================================================
*/

CLASS_DECLARATION( idEntity, idItemRemover )
	EVENT( EV_Activate,		idItemRemover::Event_Trigger )
END_CLASS

/*
================
idItemRemover::Spawn
================
*/
void idItemRemover::Spawn( void ) {
}

/*
================
idItemRemover::RemoveItem
================
*/
void idItemRemover::RemoveItem( idPlayer *player ) {
	const char *remove;

	remove = spawnArgs.GetString( "remove" );
	player->RemoveInventoryItem( remove );
}

/*
================
idItemRemover::Event_Trigger
================
*/
void idItemRemover::Event_Trigger( idEntity *activator ) {

	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isClient) {
		return; //clients can't touch this
	}

	if ( activator->IsType( idPlayer::Type ) ) {
		RemoveItem( static_cast<idPlayer *>(activator) );
	}
}

/*
===============================================================================

  idObjectiveComplete

===============================================================================
*/

CLASS_DECLARATION( idItemRemover, idObjectiveComplete )
	EVENT( EV_Activate,			idObjectiveComplete::Event_Trigger )
	EVENT( EV_HideObjective,	idObjectiveComplete::Event_HideObjective )
	EVENT( EV_GetPlayerPos,		idObjectiveComplete::Event_GetPlayerPos )
END_CLASS

/*
================
idObjectiveComplete::idObjectiveComplete
================
*/
idObjectiveComplete::idObjectiveComplete() {
	playerPos.Zero();
}

/*
================
idObjectiveComplete::Save
================
*/
void idObjectiveComplete::Save( idSaveGame *savefile ) const {
	savefile->WriteVec3( playerPos );
}

/*
================
idObjectiveComplete::Restore
================
*/
void idObjectiveComplete::Restore( idRestoreGame *savefile ) {
	savefile->ReadVec3( playerPos );
}

/*
================
idObjectiveComplete::Spawn
================
*/
void idObjectiveComplete::Spawn( void ) {
	spawnArgs.SetBool( "objEnabled", false );
	gameLocal.Printf("[COOP] idObjectiveComplete spawned...\n");
	Hide();
}

/*
================
idObjectiveComplete::Event_Trigger
================
*/
void idObjectiveComplete::Event_Trigger( idEntity *activator ) {

	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isClient) {
		return;
	}
	if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isServer) {
		ServerSendEvent( EVENT_TRIGGER, NULL, true, -1 );
		idDict &shared = gameLocal.world->spawnArgs;
		for ( int i = shared.GetNumKeyVals() - 1; i >= 0; --i ) {
			const idKeyValue *kv = shared.GetKeyVal( i );
			if ( kv->GetKey().Icmpn( "coop_objective:", 15 ) || kv->GetValue().Icmp( spawnArgs.GetString( "objectivetitle" ) ) ) continue;
			const idStr key = kv->GetKey();
			shared.Delete( key );
		}
	}

	if ( !spawnArgs.GetBool( "objEnabled" ) ) {
		return;
	}
	idPlayer *player = gameLocal.GetLocalPlayer();
	gameLocal.Printf("[COOP] idObjectiveComplete..\n");
	if ( player && !player->spectating ) {
		RemoveItem( player );

		if ( spawnArgs.GetString( "inv_objective", NULL ) ) {
			if ( player->hud ) {
				player->hud->SetStateString( "objective", "2" );
				player->hud->SetStateString( "objectivetext", spawnArgs.GetString( "objectivetext" ) );
				player->hud->SetStateString( "objectivetitle", spawnArgs.GetString( "objectivetitle" ) );
				player->CompleteObjective( spawnArgs.GetString( "objectivetitle" ) );
				PostEventMS( &EV_GetPlayerPos, 2000 );
			}
		}
	}
}

/*
================
idObjectiveComplete::Event_GetPlayerPos
================
*/
void idObjectiveComplete::Event_GetPlayerPos() {
	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( player ) {
		playerPos = player->GetPhysics()->GetOrigin();
		if (gameLocal.isClient) {
			CS_PostEventMS( &EV_HideObjective, 100, player );
		} else {
			PostEventMS( &EV_HideObjective, 100, player );
		}
	}
}

/*
================
idObjectiveComplete::Event_HideObjective
================
*/
void idObjectiveComplete::Event_HideObjective( idEntity *e ) {
	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( !OwnsObjectiveNotice( player, spawnArgs, 2 ) ) {
		PostEventMS( &EV_Remove, 0 );
		return;
	}
	{
		idVec3 v = player->GetPhysics()->GetOrigin();
		v -= playerPos;
		if ( v.Length() > 64.0f ) {
			player->HideObjective();
			PostEventMS( &EV_Remove, 0 );
		} else {
			if (gameLocal.isClient) {
				CS_PostEventMS( &EV_HideObjective, 100, player );
			} else {
				PostEventMS( &EV_HideObjective, 100, player );
			}
		}
	}
}

/*
================
idObjectiveComplete::CS_Event_Trigger
================
*/
void idObjectiveComplete::CS_Event_Trigger( idEntity *activator ) {

	assert(gameLocal.isClient);

	if ( !spawnArgs.GetBool( "objEnabled" ) ) {
		return;
	}
	idPlayer *player = gameLocal.GetLocalPlayer();
	gameLocal.Printf("[COOP] idObjectiveComplete..\n");
	if ( player && !player->spectating ) {
		RemoveItem( player );

		if ( spawnArgs.GetString( "inv_objective", NULL ) ) {
			if ( player->hud ) {
				player->hud->SetStateString( "objective", "2" );
				player->hud->SetStateString( "objectivetext", spawnArgs.GetString( "objectivetext" ) );
				player->hud->SetStateString( "objectivetitle", spawnArgs.GetString( "objectivetitle" ) );
				player->CompleteObjective( spawnArgs.GetString( "objectivetitle" ) );
				CS_PostEventMS( &EV_GetPlayerPos, 2000 );
			}
		}
	}
}

/*
================
idObjectiveComplete::ClientReceiveEvent
================
*/
bool idObjectiveComplete::ClientReceiveEvent( int event, int time, const idBitMsg &msg )
{
	switch( event ) {
		case EVENT_TRIGGER: {
			CS_Event_Trigger(NULL);
			return true;
		}
		default:
			break;
	}

	return idEntity::ClientReceiveEvent( event, time, msg );
}
