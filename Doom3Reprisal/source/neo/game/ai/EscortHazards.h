#pragma once

// Only these three stationary jets are safe to duck under. In particular
// the moving pistons (trigger_hurt_1), the shaft and combat fire still hurt.
namespace Escort {
inline bool Underground() {
	const char *map=gameLocal.GetMapName();
	return !idStr::Icmp(map,"maps/game/mc_underground.map") || !idStr::Icmp(map,"maps/game/mc_underground");
}
inline bool FireJet(const idEntity &volume) {
	return (volume.name=="trigger_hurt_2" || volume.name=="trigger_hurt_7" || volume.name=="trigger_hurt_8") &&
		!idStr::Icmp(volume.spawnArgs.GetString("def_damage"),"damage_triggerhurt_50") && Underground();
}
}
