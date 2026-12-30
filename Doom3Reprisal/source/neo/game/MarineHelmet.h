#ifndef MARINE_HELMET_H
#define MARINE_HELMET_H

class idPlayer;
class idAnimatedEntity;
class idDict;
struct renderView_s;

namespace MarineHelmet {
	void InitPlayer( idPlayer &player, bool fromSave = false );
	void Store( const idPlayer &player, idDict &info );
	void BattleDamage( idPlayer &player, const char *damageName, bool hot, int damage, int absorbed );
	bool HudReady( const idPlayer &player );
	bool Busy( const idPlayer &player );
	void PlacePickup( bool restored = false );
	bool PickUp( idPlayer &player );
	void Update( idPlayer *player );
	void Track( idAnimatedEntity &entity );
	void Present( idPlayer &player, const renderView_s &view );
	float VisorShade( const idPlayer &player );
	void Dress( idPlayer &player );
	void Clear();
}
#endif
