#ifndef GAME_CAMPAIGN_BOSSES_H
#define GAME_CAMPAIGN_BOSSES_H

class idAI;
class idActor;
class idAnimBlend;
class idEntity;
class idDeclModelDef;
class idPlayer;
class idUserInterface;

namespace CampaignBosses {
	void Clear();
	void RestorePortalCast();
	const idDeclModelDef *VisualModel( const idEntity *entity, const idDeclModelDef *model );
	bool BattleEngaged( const idPlayer &player );
	void UpdateFinalArena( idPlayer *player );
	void StopFinalArena( const idAI &actor );
	void Configure( idAI &actor );
	bool AdvancePhase( idActor &boss );
	void ApplyBaronWalkRate( idAnimBlend &blend );
	bool IsSabaoth( const idAI &actor );
	bool IsFinalCyberdemon( const idAI &actor );
	bool FightingCyberdemon( const idPlayer &player );
	bool HasUnlimitedSprint( const idPlayer &player );
	int CyberCubeHitsTotal( const idActor &boss );
	int CyberCubeHitsLeft( const idActor &boss );
	bool CyberBackSalvoAvailable( const idActor &boss );
	int CyberPhaseMaxHealth( const idActor &boss );
	int CyberPhaseHealth( const idActor &boss );
	bool CyberCubeBlocked( const idActor &boss );
	void DrainCyberPhase( idActor &boss, int damage );
	int FinishCyberPhase( idActor &boss );
	int SelectRangedAnim( idActor &boss, int normalAnim );
	bool UpdateHud( idPlayer &player, idUserInterface &hud );
}

namespace SabaothArena {
	bool IsEncounter( const idEntity &entity );
	int SelectDischarge( idAI &boss, int normalAnim );
	bool UpdateDischarge( idAI &boss );
	void UpdateLauncher( idAI &boss, bool combat );
	void CancelDischarge( idAI &boss );
}

#endif
