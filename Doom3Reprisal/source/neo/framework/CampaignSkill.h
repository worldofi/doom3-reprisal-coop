#ifndef FRAMEWORK_CAMPAIGN_SKILL_H
#define FRAMEWORK_CAMPAIGN_SKILL_H

#include <limits.h>

namespace CampaignSkill {
	// These IDs are part of campaign saves, the console and menu commands.
	enum Id { Recruit = 0, Marine = 1, Veteran = 2, Nightmare = 3, UltraNightmare = 4, UltraViolence = 5, Reaper = 6 };
	inline bool OneLife( int id ) { return id == UltraNightmare || id == Reaper; }
	inline int Tier( int id ) {
		switch ( id ) {
			case Veteran: return 2;
			case UltraViolence: return 3;
			case Nightmare: return 4;
			case UltraNightmare:
			case Reaper: return 5;
			default: return id == Marine ? 1 : 0;
		}
	}
	inline int Regular( int id ) {
		return id == UltraViolence ? id : id < Recruit ? Recruit : id > Nightmare ? Nightmare : id;
	}
	inline int PickupAmount( int id, int baseAmount ) {
		static const int percent[] = { 150, 100, 80, 65, 55, 50 };
		if ( baseAmount <= 0 ) return baseAmount;
		const long long rounded = ( static_cast<long long>( baseAmount ) * percent[Tier( id )] + 50 ) / 100;
		if ( rounded > INT_MAX ) return INT_MAX;
		return rounded > 0 ? static_cast<int>( rounded ) : 1;
	}
}

#endif
