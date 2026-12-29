#ifndef GAME_CAMPAIGN_MUSIC_H
#define GAME_CAMPAIGN_MUSIC_H

class idAI;
class idPlayer;
class idCmdArgs;

namespace CampaignMusic {
	void Preview( const idCmdArgs &args );
	void LoadMap( const char *mapName );
	void PrepareSave();
	void Restore();
	void Clear();
	void HostileDied( const idAI &actor );
	void Update( idPlayer *player );
}

#endif
