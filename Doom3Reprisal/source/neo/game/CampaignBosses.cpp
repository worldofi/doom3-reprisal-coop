#include "sys/platform.h"
#include "framework/DeclEntityDef.h"
#include "Game_local.h"
#include "Player.h"
#include "ai/AI.h"
#include "CampaignBosses.h"
#include "CorpseGore.h"
#include "idlib/MapFile.h"

namespace {

struct BossEntry {
	idEntityPtr<idAI> actor;
	float previous = 0.0f;
	float trail = 0.0f;
	int lastShown = -1;

	float DamageTrail( float health, int now ) {
		const int elapsed = now - lastShown;
		if ( lastShown < 0 || elapsed < 0 || elapsed > 700 || health > previous ) {
			trail = health;
		} else if ( trail > previous && elapsed > 0 ) {
			trail = previous + (trail - previous) * expf( -elapsed / 145.0f );
		}
		if ( trail - health < 0.001f && health == previous ) trail = health;
		previous = health;
		lastShown = now;
		return trail;
	}
};

idList<BossEntry> bosses;
idEntityPtr<idAI> finalBoss;
idEntityPtr<idAI> serverBoss;
idEntityPtr<idAI> guardianBoss;
int nextArenaCheck;
const char *const finalPortals[] = { "hellhole_maggot_1", "monster_demon_imp_3", "hellhole_maggot_2", "hellhole_imp_1" };
const char *const engagedKey = "reprisal_boss_engaged";
const char *const maxHealthKey = "reprisal_boss_max_health";
const char *const labelKey = "reprisal_boss_label";
const char *const healthSourceKey = "reprisal_boss_health_source";
const char *const cyberPhaseHealthKey = "reprisal_cyber_phase_health";
const int cyberCubeHits = 6;
const char *const baronPhaseKey = "reprisal_baron_phase";
const char *const sabaothPhaseKey = "reprisal_sabaoth_phase";
const char *const guardianPhaseKey = "reprisal_guardian_phase";

const char *const knightClass = "monster_demon_hellknight";
const char *const baronClass = "monster_demon_baron_of_hell";

bool PortalMap() {
	idStr map = gameLocal.GetMapName();
	map.StripFileExtension();
	return !map.Icmp( "maps/game/delta4" );
}

bool IsPortalKnight( const idEntity &actor ) {
	return ( !actor.name.Icmp( "monster_demon_hellknight_1" ) || !actor.name.Icmp( "monster_demon_hellknight_2" ) ) && PortalMap();
}

bool HellMap() {
	static const char hell[] = "maps/game/hell1";
	const char *map = gameLocal.GetMapName();
	if ( idStr::IcmpnPath( map, hell, sizeof( hell ) - 1 ) ) return false;
	const char *suffix = map + sizeof( hell ) - 1;
	return !*suffix || !idStr::Icmp( suffix, ".map" ) || !idStr::Icmp( suffix, ".reg" );
}

bool IsFinalArenaActor( const idEntity &actor ) {
	if ( actor.name != "monster_boss_cyberdemon_1" ) return false;
	idStr map = gameLocal.GetMapName();
	map.StripFileExtension();
	return !map.Icmp( "maps/game/hellhole" );
}

bool IsBerserkKnight( const idEntity &actor ) {
	const char arenaPrefix[] = "remake_horde_berserk_";
	return HellMap() && actor.spawnArgs.GetBool( "remake_horde_reinforcement" ) &&
	       !actor.name.Icmpn( arenaPrefix, sizeof( arenaPrefix ) - 1 );
}

// The retail scripts address the original actors by name and count their deaths.
void ChangeKnightClass( idAI &actor, const char *classname, int mapHealth = 0 ) {
	const idDeclEntityDef *definition = gameLocal.FindEntityDef( classname, false );
	if ( !definition ) return;
	const int maximum = mapHealth > 0 ? mapHealth : definition->dict.GetInt( "health" );
	const int oldMaximum = actor.spawnArgs.GetInt( maxHealthKey, actor.spawnArgs.GetString( "health" ) );
	if ( oldMaximum > 0 && actor.health > 0 ) {
		actor.health = idMath::ClampInt( 1, maximum, int( ( static_cast<long long>( actor.health ) * maximum + oldMaximum / 2 ) / oldMaximum ) );
	}
	actor.entityDefNumber = definition->Index();
	actor.spawnArgs.Set( "classname", classname );
	actor.spawnArgs.SetInt( "health", maximum );
	const char *skin = definition->dict.GetString( "skin" );
	if ( *skin ) actor.spawnArgs.Set( "skin", skin );
	else actor.spawnArgs.Delete( "skin" );
	const idDeclModelDef *model = actor.GetAnimator()->ModelDef();
	actor.SetSkin( *skin ? declManager->FindSkin( skin ) : ( model ? model->GetDefaultSkin() : NULL ) );
}

void ExtendHealth( idAI &actor ) {
	// The entity dictionary is part of the existing save format. Migrate a live
	// pre-upgrade save at its current percentage, exactly once.
	if ( actor.spawnArgs.FindKey( maxHealthKey ) ) {
		return;
	}
	const int base = actor.spawnArgs.GetInt( "health" );
	if ( base <= 0 ) {
		return;
	}
	const int maximum = base + ( base + 1 ) / 2;
	actor.spawnArgs.SetInt( maxHealthKey, maximum );
	if ( actor.health > 0 ) {
		actor.health = idMath::ClampInt( 1, maximum, actor.health + ( actor.health + 1 ) / 2 );
	}
}

void ConfigureGuardianCore( idAI &core ) {
	const int base = core.spawnArgs.GetInt( "health" );
	const int previous = core.spawnArgs.GetInt( maxHealthKey, core.spawnArgs.GetString( "health" ) );
	if ( base <= 0 || previous <= 0 ) return;
	const int standard = base + ( base + 1 ) / 2;
	const int maximum = core.name == "guardian_spawn" && HellMap() ? 1500 : standard + ( standard + 2 ) / 4;
	// Rescale a wounded core once on restore. The death script owns spent cores.
	if ( core.health > 0 && previous != maximum ) {
		const long long scaled = static_cast<long long>( core.health ) * maximum;
		core.health = idMath::ClampInt( 1, maximum, int( ( scaled + previous / 2 ) / previous ) );
	}
	core.spawnArgs.SetInt( maxHealthKey, maximum );
}

void ConfigureCyberPhases( idAI &boss ) {
	if ( boss.health <= 0 || boss.spawnArgs.FindKey( cyberPhaseHealthKey ) ) return;
	const int oldMax = boss.spawnArgs.GetInt( maxHealthKey, boss.spawnArgs.GetString( "health" ) );
	const int previousDamage = Max( 0, oldMax - boss.health );
	ExtendHealth( boss );
	const int phaseMax = CampaignBosses::CyberPhaseMaxHealth( boss );
	// Older saves tracked only the native damage_soulblast hits in actor.health.
	const idDict *soulDamage = gameLocal.FindEntityDefDict( "damage_soulblast", false );
	const int oldHit = soulDamage ? Max( 1, soulDamage->GetInt( "damage" ) ) : phaseMax;
	const int hitsLeft = Max( 1, cyberCubeHits - previousDamage / oldHit );
	const int wound = int( static_cast<long long>( previousDamage % oldHit ) * phaseMax / oldHit );
	boss.spawnArgs.SetInt( cyberPhaseHealthKey, Max( 1, phaseMax - wound ) );
	// The native Soul Cube auto-target and healing use this long-term health pool.
	boss.health = hitsLeft * phaseMax;
}

bool IsFighting( idAI &boss, const idPlayer &player ) {
	if ( boss.IsHidden() || boss.IsDead() ) return false;
	if ( boss.spawnArgs.GetBool( engagedKey ) ) return true;
	if ( boss.GetEnemy() != &player || !boss.enemyNode.InList() ) return false;
	boss.spawnArgs.SetBool( engagedKey, true );
	return true;
}

const idEntity *HealthPool( const idAI &boss ) {
	const char *source = boss.spawnArgs.GetString( healthSourceKey );
	return *source ? gameLocal.FindEntity( source ) : &boss;
}

idAI *FinalPortal( const char *name ) {
	idEntity *pad = gameLocal.FindEntity( name );
	return pad && pad->IsType( idAI::Type ) && pad->spawnArgs.GetInt( "spawner" ) == 1 ? static_cast<idAI *>(pad) : NULL;
}

struct BossRow {
	const idActor *actor;
	float fraction;
	float trail;
	int cubeHitsLeft;
	int twoStagePhase;
	int guardianPhase;
};

}

void CampaignBosses::Clear() {
	bosses.Clear();
	finalBoss = NULL;
	serverBoss = NULL;
	guardianBoss = NULL;
	nextArenaCheck = 0;
}

// Keep the retail animation slots and frame commands, including a cut already in progress in an old save.
const idDeclModelDef *CampaignBosses::VisualModel( const idEntity *entity, const idDeclModelDef *model ) {
	if ( !entity || !model || gameLocal.isMultiplayer ) return model;
	const char *name = model->GetName();
	const char *variant;
	// Rescue rigs inherit all of the original Z-Sec slots. Use the same
	// selection on first spawn and when restoring a guard from a prior save.
	if ( !idStr::Icmp( name, "model_monster_zsec_pistol" ) && entity->spawnArgs.GetInt("rp_escort")==1 && entity->spawnArgs.GetBool("reprisal_ally") ) {
		variant = "reprisal_escort_ryan";
	} else if ( !idStr::Icmp( name, "model_monster_zsec_machinegun" ) && entity->spawnArgs.GetInt("rp_escort")==2 && entity->spawnArgs.GetBool("reprisal_ally") ) {
		variant = "reprisal_escort_holmes";
	} else if ( !idStr::Icmp( name, "monster_boss_sabaoth" ) && SabaothArena::IsEncounter( *entity ) ) {
		variant = "reprisal_sabaoth_conduit";
	} else if ( !idStr::Icmp( name, "monster_boss_cyberdemon" ) && IsFinalArenaActor( *entity ) ) {
		variant = "reprisal_cyber_cannon_rig";
	} else if ( !idStr::Icmp( name, "monster_boss_guardian" ) && entity->name == "guardian" ) {
		variant = "reprisal_guardian_charge";
	} else if ( !idStr::Icmp( name, "reprisal_baron_portal" ) && PortalMap() ) {
		variant = "delta4_cin_hk";
	} else if ( IsPortalKnight( *entity ) ) {
		if ( idStr::Icmp( name, "reprisal_baron_combat" ) ) return model;
		variant = knightClass;
	} else if ( ( !idStr::Icmp( name, knightClass ) || !idStr::Icmp( name, "reprisal_baron_combat" ) ) &&
	            ( !idStr::Icmp( entity->spawnArgs.GetString( "classname" ), baronClass ) ||
	              IsBerserkKnight( *entity ) || !idStr::Icmp( entity->spawnArgs.GetString( "skin" ), "skins/reprisal/baron_of_hell" ) ) ) {
		variant = "reprisal_baron_phase_combat";
	} else {
		return model;
	}
	const idDeclModelDef *result = static_cast<const idDeclModelDef *>( declManager->FindType( DECL_MODELDEF, variant, false ) );
	return result && result->ModelHandle() && result->NumJoints() == model->NumJoints() ? result : model;
}

void CampaignBosses::RestorePortalCast() {
	if ( gameLocal.isMultiplayer || !PortalMap() ) return;
	// Old saves stored the Baron's skin on every camera-cut actor.
	for ( idEntity *actor = gameLocal.spawnedEntities.Next(); actor; actor = actor->spawnNode.Next() ) {
		const char *type = actor->GetEntityDefName();
		if ( idStr::Icmp( type, "delta4_cin_hk1" ) && idStr::Icmp( type, "delta4_cin_hk2" ) ) continue;
		if ( idStr::Icmp( actor->spawnArgs.GetString( "skin" ), "skins/reprisal/baron_of_hell" ) ) continue;
		actor->spawnArgs.Delete( "skin" );
		const idAnimator *anim = actor->GetAnimator();
		actor->SetSkin( anim && anim->ModelDef() ? anim->ModelDef()->GetDefaultSkin() : NULL );
	}
}

bool CampaignBosses::BattleEngaged( const idPlayer &player ) {
	for ( int i = 0; i < bosses.Num(); ++i ) {
		idAI *actor = bosses[i].actor.GetEntity();
		if ( !actor || !IsFighting( *actor, player ) ) continue;
		const idEntity *pool = HealthPool( *actor );
		if ( pool && pool->health > 0 ) return true;
	}
	return false;
}

void CampaignBosses::UpdateFinalArena( idPlayer *player ) {
	idAI *boss = finalBoss.GetEntity();
	if ( !boss || !player || player->health <= 0 || gameLocal.inCinematic || player->objectiveSystemOpen ||
	     gameLocal.time < nextArenaCheck || !IsFighting( *boss, *player ) ) return;
	nextArenaCheck = gameLocal.time + 500;

	const int count = sizeof(finalPortals) / sizeof(finalPortals[0]);
	const int start = idMath::ClampInt( 0, count - 1, boss->spawnArgs.GetInt( "reprisal_next_portal" ) );
	bool occupied = false;
	int available = -1;
	for ( int n = 0; n < count; ++n ) {
		const int i = (start + n) % count;
		idAI *pad = FinalPortal( finalPortals[i] );
		if ( !pad ) continue;
		// Each stock spawner looks up its one child by name. A persistent
		// ragdoll keeps that name occupied even after a save and reload.
		idEntity *child = gameLocal.FindEntity( va("%s0", pad->GetName()) );
		if ( child ) {
			if ( !child->IsType( idAI::Type ) || child->health > 0 ) {
				occupied = true;
				continue;
			}
			child->SetName( va("reprisal_arena_remains_%d", gameLocal.GetSpawnId(child)) );
			child->spawnArgs.Set( "name", child->GetName() );
		}
		if ( available < 0 && (pad->GetPhysics()->GetOrigin() - player->GetPhysics()->GetOrigin()).LengthSqr() >= Square(384.0f) &&
		     gameLocal.InPlayerPVS( pad ) && pad->CanBecomeSolid() ) available = i;
	}

	// The four retail touch triggers still run normally. Supply a soul even
	// when the player holds one part of the ring without crossing a trigger.
	int due = boss->spawnArgs.GetInt( "reprisal_arena_refill_at" );
	if ( occupied || !due ) {
		boss->spawnArgs.SetInt( "reprisal_arena_refill_at", gameLocal.time + 3000 );
	} else if ( available >= 0 && gameLocal.time >= due ) {
		FinalPortal( finalPortals[available] )->PostEventMS( &EV_Activate, 0, player );
		boss->spawnArgs.SetInt( "reprisal_next_portal", (available + 1) % count );
		boss->spawnArgs.SetInt( "reprisal_arena_refill_at", gameLocal.time + 6000 );
	}
}

void CampaignBosses::StopFinalArena( const idAI &actor ) {
	if ( &actor != finalBoss.GetEntity() ) return;
	for ( const char *name : finalPortals ) {
		idAI *pad = FinalPortal( name );
		if ( pad ) pad->PostEventMS( &EV_Remove, 0 );
	}
	finalBoss = NULL;
}

bool CampaignBosses::IsSabaoth( const idAI &actor ) {
	return serverBoss.GetEntity() == &actor;
}

bool CampaignBosses::IsFinalCyberdemon( const idAI &actor ) {
	return finalBoss.GetEntity() == &actor;
}

bool CampaignBosses::FightingCyberdemon( const idPlayer &player ) {
	idAI *boss = finalBoss.GetEntity();
	return boss && IsFighting( *boss, player );
}

bool CampaignBosses::HasUnlimitedSprint( const idPlayer &player ) {
	if ( gameLocal.isMultiplayer || player.health <= 0 || gameLocal.inCinematic || player.objectiveSystemOpen ) {
		return false;
	}
	return HellMap() || FightingCyberdemon( player );
}

int CampaignBosses::CyberCubeHitsTotal( const idActor &boss ) {
	return boss.spawnArgs.FindKey( cyberPhaseHealthKey ) ? cyberCubeHits : 0;
}

int CampaignBosses::CyberPhaseMaxHealth( const idActor &boss ) {
	const int maximum = boss.spawnArgs.GetInt( maxHealthKey );
	return Max( 1, ( maximum + cyberCubeHits - 1 ) / cyberCubeHits );
}

int CampaignBosses::CyberCubeHitsLeft( const idActor &boss ) {
	if ( boss.health <= 0 || !CyberCubeHitsTotal( boss ) ) return 0;
	return Min( cyberCubeHits, 1 + ( boss.health - 1 ) / CyberPhaseMaxHealth( boss ) );
}

int CampaignBosses::CyberPhaseHealth( const idActor &boss ) {
	return boss.spawnArgs.GetInt( cyberPhaseHealthKey );
}

bool CampaignBosses::CyberCubeBlocked( const idActor &boss ) {
	return CyberCubeHitsTotal( boss ) && ( CyberPhaseHealth( boss ) > 0 || boss.health <= 0 ||
		!boss.fl.takedamage || boss.IsHidden() || gameLocal.inCinematic );
}

void CampaignBosses::DrainCyberPhase( idActor &boss, int damage ) {
	const int previous = CyberPhaseHealth( boss );
	if ( previous <= 0 || damage <= 0 ) return;
	const int remaining = Max( 0, previous - damage );
	boss.spawnArgs.SetInt( cyberPhaseHealthKey, remaining );
	if ( remaining == 0 && &boss == finalBoss.GetEntity() ) {
		finalBoss.GetEntity()->CancelCyberStomp();
		finalBoss.GetEntity()->CancelCyberCannon();
		idPlayer *player = gameLocal.GetLocalPlayer();
		if ( player && player->health > 0 ) player->PlaySoulCubeReady( true );
	}
}

bool CampaignBosses::CyberBackSalvoAvailable( const idActor &boss ) {
	if ( &boss != finalBoss.GetEntity() || !boss.fl.takedamage || boss.IsHidden() || gameLocal.inCinematic ||
	     gameLocal.GetCamera() || CyberPhaseHealth( boss ) <= 0 ) return false;
	const int hitsLeft = CyberCubeHitsLeft( boss );
	return hitsLeft > 0 && hitsLeft <= 4;
}

int CampaignBosses::SelectRangedAnim( idActor &boss, int normalAnim ) {
	if ( &boss == serverBoss.GetEntity() ) return SabaothArena::SelectDischarge( *serverBoss.GetEntity(), normalAnim );
	if ( &boss != finalBoss.GetEntity() || !normalAnim || idStr::Icmp( boss.GetAnimator()->AnimName( normalAnim ), "range_attack" ) ) return normalAnim;
	if ( !CyberBackSalvoAvailable( boss ) ) return normalAnim;
	if ( CyberCubeHitsLeft( boss ) <= 2 ) {
		const int cannon = finalBoss.GetEntity()->TryCyberCannon();
		if ( cannon ) return cannon;
	}
	if ( gameLocal.time < boss.spawnArgs.GetInt( "reprisal_back_salvo_ready" ) ) return normalAnim;
	const int salvo = boss.GetAnimator()->GetAnim( "back_salvo" );
	if ( !salvo || gameLocal.random.RandomFloat() >= boss.spawnArgs.GetFloat( "reprisal_back_salvo_chance", "0.25" ) ) return normalAnim;
	boss.spawnArgs.SetInt( "reprisal_back_salvo_ready", gameLocal.time + 12000 );
	return salvo;
}

int CampaignBosses::FinishCyberPhase( idActor &boss ) {
	const int remaining = CyberCubeHitsLeft( boss ) - 1;
	const int phaseMax = CyberPhaseMaxHealth( boss );
	if ( remaining > 0 ) boss.spawnArgs.SetInt( cyberPhaseHealthKey, phaseMax );
	return boss.health - remaining * phaseMax;
}

void CampaignBosses::ApplyBaronWalkRate( idAnimBlend &blend ) {
	const char *anim = blend.AnimName();
	if ( !idStr::Icmp( anim, "walk" ) || !idStr::Icmp( anim, "walk_left" ) ) {
		blend.SetPlaybackRate( gameLocal.time, 1.15f );
	}
}

bool CampaignBosses::AdvancePhase( idActor &boss ) {
	idAI *guardian = guardianBoss.GetEntity();
	if ( guardian && boss.GetBindMaster() == guardian && boss.name == "guardian_spawn" ) {
		const int phase = guardian->spawnArgs.GetInt( guardianPhaseKey );
		if ( phase < 1 || phase >= 3 ) return false;
		guardian->spawnArgs.SetInt( guardianPhaseKey, phase + 1 );
		boss.spawnArgs.SetInt( "reprisal_baron_refilled_at", gameLocal.time );
		boss.health = boss.spawnArgs.GetInt( maxHealthKey );
		guardian->StartSound( "snd_pain", SND_CHANNEL_VOICE, 0, false, NULL );
		return true;
	}
	const bool sabaoth = &boss == serverBoss.GetEntity();
	const char *phaseKey = sabaoth ? sabaothPhaseKey : baronPhaseKey;
	if ( boss.spawnArgs.GetInt( phaseKey ) != 1 ) return false;
	boss.spawnArgs.SetInt( phaseKey, 2 );
	// Keep the existing same-tick protection for all pellets of the killing shot.
	boss.spawnArgs.SetInt( "reprisal_baron_refilled_at", gameLocal.time );
	boss.health = boss.spawnArgs.GetInt( maxHealthKey );
	if ( sabaoth ) {
		boss.StartSoundShader( declManager->FindSound( "cpu_shields" ), SND_CHANNEL_BODY3, 0, false, NULL );
		return true;
	}
	for ( int i = 0; i < ANIM_NumAnimChannels; ++i ) {
		ApplyBaronWalkRate( *boss.GetAnimator()->CurrentAnim( i ) );
	}
	return true;
}

void CampaignBosses::Configure( idAI &actor ) {
	if ( gameLocal.isMultiplayer ) {
		return;
	}
	const char *type = actor.spawnArgs.GetString( "classname" );
	const char *label;
	if ( !idStr::Icmp( type, "monster_boss_guardian" ) ) {
		// The Guardian's body ignores damage. Its bound energy core retains its
		// health even while hidden between seeker waves.
		label = "GUARDIAN OF HELL";
		if ( actor.name == "guardian" && HellMap() ) {
			guardianBoss = &actor;
			if ( !actor.spawnArgs.FindKey( guardianPhaseKey ) ) {
				// Preserve a charge already unlocked in a save from before the three-phase fight.
				const bool previouslyCharging = actor.spawnArgs.GetInt( "reprisal_guardian_ready" ) || actor.spawnArgs.GetInt( "reprisal_guardian_action" );
				actor.spawnArgs.SetInt( guardianPhaseKey, previouslyCharging ? 2 : 1 );
			}
			actor.spawnArgs.SetBool( "reprisal_guardian_pillars", true );
			const char *sounds[] = { "reprisal_guardian_mark", "reprisal_guardian_rake", "reprisal_guardian_stone" };
			for ( const char *sound : sounds ) declManager->FindSound( sound );
			declManager->FindType( DECL_FX, "fx/reprisal_guardian_collision", false );
			declManager->FindType( DECL_FX, "fx/reprisal_guardian_mark", false );
			declManager->FindType( DECL_FX, "fx/reprisal_guardian_rake", false );
		}
		actor.spawnArgs.Set( healthSourceKey, va( "%s_spawn", actor.name.c_str() ) );
	} else if ( !idStr::Icmp( type, "monster_boss_guardian_spawner" ) ) {
		// Older saves can contain a spent core whose scripted removal was suppressed.
		if ( actor.health <= 0 && !(actor.thinkFlags & TH_THINK) ) actor.PostEventMS( &EV_Remove, 0 );
		ConfigureGuardianCore( actor );
		return;
	} else if ( !idStr::Icmp( type, "monster_boss_vagary" ) || !idStr::Icmp( type, "caverns_vagary1" ) || !idStr::Icmp( type, "caverns_vagary2" ) ) {
		label = "VAGARY";
	} else if ( !idStr::Icmp( type, "monster_boss_sabaoth" ) ) {
		label = "SABAOTH";
		if ( SabaothArena::IsEncounter( actor ) && actor.health > 0 ) {
			serverBoss = &actor;
			if ( !actor.spawnArgs.FindKey( sabaothPhaseKey ) ) actor.spawnArgs.SetInt( sabaothPhaseKey, 1 );
			declManager->FindType( DECL_FX, "fx/reprisal_sabaoth_mark", false );
			declManager->FindType( DECL_FX, "fx/reprisal_sabaoth_claw", false );
			declManager->FindType( DECL_FX, "fx/reprisal_sabaoth_arc", false );
			declManager->FindType( DECL_FX, "fx/reprisal_sabaoth_flank", false );
			gameLocal.FindEntityDef( "damage_reprisal_sabaoth_floor", false );
			gameLocal.FindEntityDef( "reprisal_sabaoth_launcher_mount", false );
			gameLocal.FindEntityDef( "projectile_reprisal_sabaoth_rocket", false );
		}
	} else if ( !idStr::Icmp( type, "monster_boss_cyberdemon" ) ) {
		label = "CYBERDEMON";
		ConfigureCyberPhases( actor );
		gameLocal.FindEntityDef( actor.spawnArgs.GetString( "def_back_rocket", "projectile_rev_rocket" ), false );
		if ( IsFinalArenaActor( actor ) ) {
			finalBoss = &actor;
			gameLocal.FindEntityDef( "projectile_reprisal_cyber_cannon", false );
			declManager->FindMaterial( "fx/reprisal_cyber_sight" );
			declManager->FindSound( "player_bfg_firebegin" );
		}
	} else if ( IsPortalKnight( actor ) ) {
		if ( !idStr::Icmp( type, baronClass ) || actor.spawnArgs.GetBool( "reprisal_portal_baron" ) ) {
			// Promotion in older saves overwrote the map's health override.
			idMapFile *map = gameLocal.GetLevelMap();
			const idMapEntity *entry = map ? map->FindEntity( actor.GetName() ) : NULL;
			ChangeKnightClass( actor, knightClass, entry ? entry->epairs.GetInt( "health", "1400" ) : 1400 );
			actor.spawnArgs.Set( "model", knightClass );
			actor.spawnArgs.Delete( "reprisal_plasma_fan" );
			actor.spawnArgs.Delete( "reprisal_portal_baron" );
			corpseGore::ApplyAppearance( &actor );
		}
		actor.spawnArgs.SetInt( maxHealthKey, actor.spawnArgs.GetInt( "health" ) );
		label = "HELL KNIGHT";
	} else if ( !idStr::Icmp( type, baronClass ) || ( !idStr::Icmp( type, knightClass ) && IsBerserkKnight( actor ) ) ) {
		if ( idStr::Icmp( type, baronClass ) ) ChangeKnightClass( actor, baronClass );
		// Map knights promoted in place and Barons from older saves share the current throw.
		if ( !actor.spawnArgs.FindKey( "reprisal_plasma_fan" ) ) {
			const idDict *definition = gameLocal.FindEntityDefDict( baronClass, false );
			if ( definition ) actor.spawnArgs.SetFloat( "reprisal_plasma_fan", definition->GetFloat( "reprisal_plasma_fan" ) );
		}
		actor.spawnArgs.SetInt( maxHealthKey, actor.spawnArgs.GetInt( "health" ) );
		if ( actor.health > 0 && !actor.spawnArgs.FindKey( baronPhaseKey ) ) actor.spawnArgs.SetInt( baronPhaseKey, 1 );
		label = "BARON OF HELL";
	} else {
		return;
	}
	actor.spawnArgs.Set( labelKey, label );
	if ( actor.spawnArgs.FindKey( baronPhaseKey ) || actor.spawnArgs.FindKey( sabaothPhaseKey ) ) actor.LimitBossBlood();
	if ( !actor.spawnArgs.FindKey( healthSourceKey ) ) {
		ExtendHealth( actor );
	}
	BossEntry entry;
	entry.actor = &actor;
	bosses.Append( entry );
}

bool CampaignBosses::UpdateHud( idPlayer &player, idUserInterface &hud ) {
	BossRow rows[2];
	int count = 0;
	// Only encounter actors enter this list. Once the fight starts, it stays on
	// the HUD through lost sight or infighting and survives saving behind cover.
	for ( int i = bosses.Num() - 1; i >= 0; --i ) {
		idAI *enemy = bosses[i].actor.GetEntity();
		if ( !enemy ) {
			bosses.RemoveIndex( i );
			continue;
		}
		if ( !IsFighting( *enemy, player ) ) continue;
		const idEntity *pool = HealthPool( *enemy );
		if ( !pool || pool->health <= 0 ) continue;
		const int cubeHitsLeft = CyberCubeHitsLeft( *enemy );
		const int maximum = cubeHitsLeft ? CyberPhaseMaxHealth( *enemy ) : pool->spawnArgs.GetInt( maxHealthKey );
		if ( maximum <= 0 ) continue;
		const int health = cubeHitsLeft ? CyberPhaseHealth( *enemy ) : pool->health;
		const float fraction = idMath::ClampFloat( 0.0f, 1.0f, float( health ) / maximum );
		const int twoStagePhase = enemy->spawnArgs.GetInt( enemy == serverBoss.GetEntity() ? sabaothPhaseKey : baronPhaseKey );
		rows[count++] = { enemy, fraction, bosses[i].DamageTrail( fraction, gameLocal.time ), cubeHitsLeft, twoStagePhase, enemy->spawnArgs.GetInt( guardianPhaseKey ) };
		if ( count == 2 ) {
			break;
		}
	}
	const int oldCount = hud.State().GetInt( "boss_count" );
	bool changed = oldCount != count;
	for ( int i = count; i < oldCount; ++i ) {
		hud.SetStateInt( i ? "boss_cube_hits_2" : "boss_cube_hits_1", 0 );
		hud.SetStateInt( i ? "boss_baron_phase_2" : "boss_baron_phase_1", 0 );
		hud.SetStateInt( i ? "boss_guardian_phase_2" : "boss_guardian_phase_1", 0 );
	}
	if ( count == 0 ) {
		if ( oldCount ) hud.SetStateInt( "boss_count", 0 );
		return false;
	}
	if ( count == 2 && rows[1].actor->entityNumber < rows[0].actor->entityNumber ) {
		idSwap( rows[0], rows[1] );
	}
	for ( int i = 0; i < count; ++i ) {
		const float fraction = rows[i].fraction;
		const auto meter = [&]( const char *key, float value ) {
			if ( idMath::Fabs( hud.GetStateFloat( key, "-1" ) - value ) < 0.000001f ) return;
			hud.SetStateFloat( key, value ); changed = true;
		};
		const auto integer = [&]( const char *key, int value ) {
			if ( hud.GetStateInt( key, "-1" ) == value ) return;
			hud.SetStateInt( key, value ); changed = true;
		};
		meter( i ? "boss_trail_2" : "boss_trail_1", int( rows[i].trail * 1024 + 0.5f ) / 1024.0f );
		meter( i ? "boss_fraction_2" : "boss_fraction_1", fraction );
		const char *key = i ? "boss_name_2" : "boss_name_1";
		const char *label = rows[i].actor->spawnArgs.GetString( labelKey );
		if ( idStr::Cmp( hud.GetStateString( key ), label ) ) { hud.SetStateString( key, label ); changed = true; }
		int percent = int( fraction * 100.0f + 0.5f );
		if ( fraction > 0.0f && fraction < 1.0f ) percent = idMath::ClampInt( 1, 99, percent );
		const char *percentKey = i ? "boss_percent_2" : "boss_percent_1";
		if ( hud.GetStateInt( percentKey, "-1" ) != percent ) {
			hud.SetStateString( percentKey, va( "%d%%", percent ) ); changed = true;
		}
		integer( i ? "boss_cube_hits_2" : "boss_cube_hits_1", rows[i].cubeHitsLeft );
		integer( i ? "boss_baron_phase_2" : "boss_baron_phase_1", rows[i].twoStagePhase );
		integer( i ? "boss_guardian_phase_2" : "boss_guardian_phase_1", rows[i].guardianPhase );
	}
	if ( oldCount != count ) hud.SetStateInt( "boss_count", count );
	if ( changed ) hud.StateChanged( gameLocal.realClientTime );
	return true;
}
