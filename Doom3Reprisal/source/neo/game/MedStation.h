#ifndef GAME_MEDSTATION_H
#define GAME_MEDSTATION_H

static const char *const MED_ORIGINAL_GUI = "guis/controlpanels/healthstation.gui";
static const char *const MED_LEGACY_UPGRADE_GUI = "guis/controlpanels/healthstation_upgrades.gui";
static const char *const MED_SERUM_ONLY_GUI = "guis/controlpanels/healthstation_upgrades_uac.gui";
static const char *const MED_THREE_STEROID_GUI = "guis/controlpanels/healthstation_uac_equipment.gui";
static const char *const MED_COMBINED_ENDURANCE_GUI = "guis/controlpanels/healthstation_uac_serums.gui";
static const char *const MED_RECOVERY_GUI = "guis/controlpanels/healthstation_uac_recovery.gui";
static const char *const MED_UPGRADE_GUI = "guis/controlpanels/healthstation_uac_combat.gui";

static const char *const MED_REAPER_GUI = "guis/controlpanels/healthstation_uac_reaper.gui";
inline bool IsMedUpgradeGui( const char *path ) {
	return !idStr::IcmpPath( path, MED_UPGRADE_GUI ) || !idStr::IcmpPath( path, MED_REAPER_GUI );
}

#endif
