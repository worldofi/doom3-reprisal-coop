// Reprisal campaign completion data. The slot order is part of the v1 format.
// No map entities, weapon bits, ammo, credits or progression flags go into it.
#ifndef FRAMEWORK_CAMPAIGN_PLUS_H
#define FRAMEWORK_CAMPAIGN_PLUS_H

namespace CampaignPlus {
static const char *const modules[] = {
	"remake_pistol_impact_owned", "reprisal_pistol_lamp_owned",
	"reprisal_smg_magazine_owned", "reprisal_smg_lamp_owned",
	"reprisal_shotgun_piercing_owned", "reprisal_plasma_ricochet_owned",
	"reprisal_rocket_guidance_owned", "reprisal_plasma_gauss_owned",
	"reprisal_spin_motor_owned", "reprisal_shield_coil_owned",
	"reprisal_bfg_dispersal_owned", "reprisal_twin_chain_owned",
	"reprisal_shotgun_optic_owned", "reprisal_grenade_suction_owned",
	"reprisal_doomstick_brake_owned", "reprisal_shotgun_dragon_owned",
	"reprisal_doomstick_hook_owned", "reprisal_bfg_epd_owned", "reprisal_rocket_feeder_owned",
	"reprisal_reaper_launcher_owned", "reprisal_cluster_owned"
};
static const int perks[] = { 1, 8, 16, 32, 64, 128, 256, 512 };
enum { size = 6 + sizeof(modules)/sizeof(*modules) + sizeof(perks)/sizeof(*perks) };

// v1 and v2 have fewer module flags before the perk tail. Copy backwards
// so a clear from an older release never grants a new module by accident.
inline bool Upgrade( char (&data)[size], int length ) {
	if ( length == size ) return data[3] == '3';
	const int missing=size-length;
	if ( !( (missing==1 && data[3]=='2') || (missing==2 && data[3]=='1') ) ) return false;
	const int last = size - int(sizeof(perks)/sizeof(*perks));
	for ( int i=size-1; i>=last; --i ) data[i]=data[i-missing];
	for ( int i=last-missing; i<last; ++i ) data[i]='0';
	data[3]='3';
	return true;
}

// Only encode known ownership flags. A profile can never inject spawn arguments.
template<class Dict> inline void Pack( const Dict &player, char (&data)[size] ) {
	data[0]='N'; data[1]='G'; data[2]='+'; data[3]='3';
	data[4] = char('0' + player.GetInt("medstation_level"));
	data[5] = char('0' + player.GetInt("medstation_suit"));
	int i=6;
	for ( const char *key : modules ) data[i++] = player.GetBool(key) ? '1' : '0';
	for ( int bit : perks ) data[i++] = (player.GetInt("medstation_steroids") & bit) ? '1' : '0';
}

template<class Dict> inline bool Unpack( const char (&data)[size], Dict &run ) {
	if ( data[0]!='N' || data[1]!='G' || data[2]!='+' || data[3]!='3' ) return false;
	for ( int k=4; k<size; ++k ) if ( data[k]<'0' || data[k]>(k<6 ? '4' : '1') ) return false;
	int i=6;
	for ( const char *key : modules ) if ( data[i++]=='1' ) run.SetBool(key,true);
	int flags=0;
	for ( int bit : perks ) if ( data[i++]=='1' ) flags |= bit;
	run.SetInt("medstation_steroids",flags);
	run.SetInt("medstation_level",data[4]-'0');
	run.SetInt("medstation_suit",data[5]-'0');
	run.SetInt("medstation_suit_version",1);
	run.SetInt("medstation_spent",0);
	run.SetBool("rp_ng_plus",true);
	run.SetBool("rp_ng_start",true);
	return true;
}

// Keep the original lanes and simultaneous actor caps. The first two skills
// borrow light waves, not the hazards or damage scaling of the higher skills.
inline int ReserveLimit( int tier, const int *counts, bool plus ) {
	if ( !plus ) return counts[tier];
	if ( tier == 0 ) return ( counts[2] + 1 ) / 2;
	if ( tier == 1 ) return counts[2];
	const int base = counts[tier];
	return base <= 0 ? 0 : base + (base > 5 ? 2 : 1);
}
}
#endif
