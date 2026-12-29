#ifndef GAME_CAMPAIGN_HORDES_H
#define GAME_CAMPAIGN_HORDES_H

class idAI;
class idEntity;
class idVec3;
class idBounds;
class idPlayer;
class idMapFile;
class idCmdArgs;

namespace CampaignHordes {
	void LoadMap( idMapFile &map );
	bool IsCampaignMap();
	bool MarineRadioAllowed();
	void PlaceSupplies();
	void ConfigureAdministrationBreach();
	void ReleaseAdministrationImps( idEntity &relay, idEntity *activator );
	void WarnLadderVent( idEntity &terminal, idEntity *activator );
	void ConfigureUndergroundVent();
	void VentSkullArrived();
	bool ReservedActorAt( const idBounds &body );
	bool CanEmerge( const idAI &actor );
	bool FindAnotherPortal( const idAI &actor, idPlayer *player, idVec3 &point, float &yaw );
	void Clear();
	void Engaged( const idAI *actor, idPlayer *player );
	void RestoreEncounters( idPlayer *player );
	void BerserkPickup( const char *itemName, idPlayer *player );
	bool ArrivalPending( const idPlayer &player );
	bool EchoDemon( idPlayer &player, const idVec3 &source, int owner, bool occluded=false );
	void TestAtmosphere( idPlayer &p, idEntity &cue, int owner );
	void Update( idPlayer *player );
	void Status( const idCmdArgs &args );
}

#endif
