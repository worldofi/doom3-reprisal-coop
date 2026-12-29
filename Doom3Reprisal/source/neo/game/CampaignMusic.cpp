#include "sys/platform.h"
#include "Game_local.h"
#include "WorldSpawn.h"
#include "Player.h"
#include "ai/AI.h"
#include "Mover.h"
#include "CampaignBosses.h"
#include "CampaignMusic.h"
#include "sound/CombatTracks.h"

namespace {

bool CompetitiveMultiplayer() {
	return gameLocal.isMultiplayer && !gameLocal.mpGame.IsGametypeCoopBased();
}

enum Stage { OutsideCampaign, Arrival, Invasion, BeforeTrap, RecyclingTrap, AfterTrap };
enum Cue { Silence, Build, Drive, Riff, Finale, Exploration };

static idCVar musicVolume( "s_combatMusicVolume", "75", CVAR_SOUND | CVAR_ARCHIVE | CVAR_INTEGER,
	"Reprisal campaign combat music volume in percent (0 disables it)", 0, 100 );
static idCVar musicStartMode( "g_metalStartMode", "0", CVAR_GAME | CVAR_ARCHIVE | CVAR_INTEGER,
	"Campaign metal starts at Betruger's Recycling trap (0, Authentic) or the invasion portal (1, From Invasion)", 0, 1 );
const char *const cueNames[] = { "", "reprisal_score_build", "reprisal_score_drive", "reprisal_score_riff", "reprisal_score_finale", "reprisal_score_exploration" };

const int releaseChannel = SCHANNEL_ONE + 2;
const char *const endingName = "reprisal_score_ending";
const float scoreMixGainDb = 4.5f;
const float nearbyRadius = 1024.0f;

struct Score {
	Stage stage = OutsideCampaign;
	Cue current = Silence;
	Cue wanted = Silence;
	idSoundEmitter *emitter = NULL;
	int channel = SCHANNEL_ONE;
	int outgoing = 0;
	int outgoingEnd = 0;
	int nextScan = 0;
	int wantedSince = 0;
	float mixOffset = 0.0f;
	int volume = -1;
	int startMode = -1;
	int releaseMs = 0;
	Cue releaseCue = Silence;
	int localSong = 0;
	bool deathPending = false;
	bool easingOut = false;
	idList<idEntityPtr<idAI> > lastSeen;
	idList<idEntityPtr<idAI> > seen;
};

Score score;

bool IsFight( Cue cue ) {
	return cue >= Build && cue <= Finale;
}

bool HasDrumEnding( Cue cue ) {
	return cue == Riff || cue == Finale;
}

Stage StageForMap( const char *name ) {
	idStr path = name;
	path.BackSlashesToSlashes();
	path.StripFileExtension();
	const char prefix[] = "maps/game/";
	if ( path.Icmpn( prefix, sizeof(prefix) - 1 ) ) return OutsideCampaign;
	const char *map = path.c_str() + sizeof(prefix) - 1;
	if ( !idStr::Icmp( map, "mars_city1" ) ) return Arrival;
	if ( !idStr::Icmp( map, "mc_underground" ) ) return Invasion;
	if ( !idStr::Icmp( map, "recycling2" ) ) return RecyclingTrap;
	const char *const later[] = { "monorail", "delta1", "delta2a", "delta2b", "delta3", "delta4",
		"hell1", "delta5", "cpu", "cpuboss", "site3", "caverns1", "caverns2", "hellhole" };
	for ( const char *level : later ) if ( !idStr::Icmp( map, level ) ) return AfterTrap;
	const char *const early[] = { "mars_city2", "admin", "alphalabs1",
		"alphalabs2", "alphalabs3", "alphalabs4", "enpro", "commoutside", "comm1", "recycling1" };
	for ( const char *level : early ) if ( !idStr::Icmp( map, level ) ) return BeforeTrap;
	return OutsideCampaign;
}

bool ScoreUnlocked() {
	if (cvarSystem->GetCVarInteger("g_campaignStyle")==2) return false;
	const bool combat = musicStartMode.GetInteger() == 1;
	if ( score.stage == AfterTrap ) return true;
	if ( score.stage == BeforeTrap ) return combat;
	if ( score.stage == Invasion ) {
		// The floor-skull relay reveals this surface at the invasion flash.
		const idEntity *rift = combat ? gameLocal.FindEntity( "func_static_52881" ) : NULL;
		return rift && !rift->IsHidden();
	}
	if ( score.stage != RecyclingTrap ) return false;
	// Record the actual story event independently of the selected mode. Older
	// saves retain the shutter and exit state, even if a different score was playing.
	if ( !gameLocal.world->spawnArgs.GetBool( "reprisal_score_unlocked" ) ) {
		idEntity *shutter = gameLocal.FindEntity( "block_door" );
		const idEntity *exitDoor = gameLocal.FindEntity( "func_door_115" );
		if ( ( shutter && shutter->IsType( idDoor::Type ) && static_cast<idDoor *>( shutter )->IsOpen() ) ||
		     ( exitDoor && !exitDoor->spawnArgs.GetInt( "locked", "2" ) ) ) {
			gameLocal.world->spawnArgs.SetBool( "reprisal_score_unlocked", true );
			return true;
		}
		return combat;
	}
	return true;
}

// Ambient swarms and Lost Souls remain hostile to the player. They
// neither raise nor sustain the score, including in an older save.
bool CountsForScore( const idAI &actor ) {
	if ( actor.spawnArgs.GetBool("reprisal_boss_engaged") ) return true;
	const char *script=actor.spawnArgs.GetString("scriptobject");
	const char *type=actor.GetEntityDefName();
	static const char *const ignored[]={"monster_demon_trite","monster_demon_tick","monster_flying_lostsoul"};
	for ( const char *name : ignored )
		if ( !idStr::Icmp(type,name) || !idStr::Icmp(script,name) ) return false;
	return true;
}

Cue Encounter( const idPlayer &player, bool boss, bool &cleared ) {
	const idVec3 center = player.GetPhysics()->GetOrigin();
	const bool inFight = IsFight( score.current );
	bool detected[MAX_GENTITIES] = {};
	score.seen.SetNum( 0, false );
	for ( idEntity *e = gameLocal.activeEntities.Next(); e; e = e->activeNode.Next() ) {
		if ( !e->IsType( idAI::Type ) || e->IsHidden() || e->fl.isDormant ) continue;
		idAI *enemy = static_cast<idAI *>( e );
		if ( enemy->IsDead() || enemy->team == player.team || (enemy->GetPhysics()->GetOrigin() - center).LengthSqr() > Square( nearbyRadius ) ||
		     !gameLocal.InPlayerPVS( enemy ) || !CountsForScore(*enemy) ) continue;
		if ( !enemy->GetEnemy() && (enemy->cinematic || !player.CanSee( enemy, false )) ) continue;
		score.seen.Alloc() = enemy;
		detected[enemy->entityNumber] = true;
	}
	const int nearby = score.seen.Num();
	if ( inFight ) {
		// A participant rounding a corner can sustain the current passage. Only enemies
		// detected together above count toward a higher one.
		for ( int i = 0; i < score.lastSeen.Num(); ++i ) {
			idAI *actor = score.lastSeen[i].GetEntity();
			if ( actor && !detected[actor->entityNumber] && !actor->IsDead() && !actor->IsHidden() &&
			     actor->team != player.team && CountsForScore(*actor) && (actor->GetPhysics()->GetOrigin()-center).LengthSqr() <= Square( nearbyRadius ) ) {
				score.seen.Append( score.lastSeen[i] );
			}
		}
	}
	if ( boss || score.seen.Num() ) {
		score.lastSeen.Swap( score.seen );
		score.deathPending = false;
		Cue next = Silence;
		if ( boss || nearby >= 7 ) next = Riff;
		else if ( nearby >= 5 ) next = Drive;
		else if ( nearby >= 3 ) next = Build;
		if ( inFight && score.current > next ) return score.current;
		if ( IsFight( next ) ) return next;
		return Exploration;
	}
	cleared = score.deathPending;
	for ( int i = 0; i < score.lastSeen.Num(); ++i ) {
		const idAI *actor = score.lastSeen[i].GetEntity();
		if ( !actor || !CountsForScore(*actor) ) continue;
		if ( !actor->IsDead() ) { cleared = false; break; }
		cleared = true;
	}
	return Exploration;
}

float Gain() {
	return scoreMixGainDb + 20.0f * log10f( Max( 1, musicVolume.GetInteger() ) * 0.01f );
}

float ReleaseGain() {
	const idSoundShader *loop = declManager->FindSound( cueNames[score.releaseCue] );
	const idSoundShader *ending = declManager->FindSound( endingName );
	return Gain() + loop->GetParms()->volume - ending->GetParms()->volume;
}

void SetMusicLevel( float offset ) {
	const int volume = musicVolume.GetInteger();
	if ( score.volume == volume && score.mixOffset == offset ) return;
	score.volume = volume;
	score.mixOffset = offset;
	if ( score.releaseMs ) score.emitter->FadeSound( releaseChannel, ReleaseGain() + offset, 0.18f );
	else if ( score.current != Silence ) score.emitter->FadeSound( score.channel, Gain() + offset - (score.easingOut ? 12.f : 0.f), 0.18f );
}

void Remember() {
	// SoundWorld saves the playing channels. Keep their identity in the existing
	// world dictionary so older saves, which have no score, need no migration.
	gameLocal.world->spawnArgs.SetInt( "reprisal_score_emitter", score.emitter->Index() );
	gameLocal.world->spawnArgs.SetInt( "reprisal_score_cue", score.current );
	gameLocal.world->spawnArgs.SetInt( "reprisal_score_release", score.releaseCue );
	gameLocal.world->spawnArgs.SetInt( "reprisal_score_channel", score.channel );
	gameLocal.world->spawnArgs.SetInt( "reprisal_score_track", score.localSong );
}

void StopOutgoing() {
	if ( score.outgoing ) score.emitter->StopSound( score.outgoing );
	score.outgoing = 0;
}

void StopRelease() {
	if ( score.releaseMs ) score.emitter->StopSound( releaseChannel );
	score.releaseMs = 0;
	score.releaseCue = Silence;
}

void ChangeCue( Cue next, int fadeMs ) {
	// Only select on entry. Build, drive, riff and the victory tail share
	// the same recording even when another track has finished preparing.
	if ( IsFight(next) && !IsFight(score.current) ) score.localSong = CombatTracks::BeginFight();
	if ( !score.emitter ) score.emitter = gameSoundWorld->AllocSoundEmitter();
	score.easingOut=false;
	StopOutgoing();
	StopRelease();
	if ( score.current != Silence ) {
		score.outgoing = score.channel;
		score.outgoingEnd = Max( 0, score.emitter->PlaybackMilliseconds( score.channel ) ) + fadeMs;
		score.emitter->FadeSound( score.channel, -65.0f, fadeMs * 0.001f );
	}

	score.current = Silence;
	if ( !IsFight( next ) ) {
		score.lastSeen.SetNum( 0, false );
		score.deathPending = false;
	}
	if ( next != Silence ) {
		score.channel = score.channel == SCHANNEL_ONE ? SCHANNEL_ONE + 1 : SCHANNEL_ONE;
		const idSoundShader *sound = declManager->FindSound( cueNames[next] );
		if ( score.emitter->StartSound( sound, score.channel, 0, 0, false ) > 0 ) {
			score.current = next;
			score.emitter->FadeSound( score.channel, -25.0f, 0 );
			score.emitter->FadeSound( score.channel, Gain() + score.mixOffset, next == Exploration ? 0.85f : 0.10f );
		} else {
			score.wantedSince = gameLocal.time;
		}
	}
	score.volume = musicVolume.GetInteger();
	Remember();
}

void FinishEncounter() {
	const Cue previous = score.current;
	// Hand off at the kill. The first drum transient follows a short pickup,
	// so a long crossfade would mask the first of the two original runs.
	ChangeCue( Silence, 115 );
	const idSoundShader *tail = declManager->FindSound( endingName );
	score.releaseMs = score.emitter->StartSound( tail, releaseChannel, 0, 0, false );
	if ( score.releaseMs > 0 ) {
		score.releaseCue = previous;
		score.emitter->FadeSound( releaseChannel, ReleaseGain() + score.mixOffset, 0 );
	}
	Remember();
	score.wanted = Silence;
}

bool StoryAudio( const idPlayer &player ) {
	const idSoundEmitter *voice = player.GetSoundEmitter();
	if ( voice && (voice->PlaybackMilliseconds( SND_CHANNEL_PDA ) >= 0 ||
	               voice->PlaybackMilliseconds( SND_CHANNEL_RADIO ) >= 0) ) return true;
	if ( score.stage == RecyclingTrap ) {
		// The control-room transmission comes from map speakers rather than the player's radio.
		const char *const speakers[] = { "speaker_290", "speaker_291" };
		for ( const char *name : speakers ) {
			const idEntity *speaker = gameLocal.FindEntity( name );
			if ( speaker && speaker->GetSoundEmitter() && speaker->GetSoundEmitter()->CurrentlyPlaying() ) return true;
		}
	}
	return false;
}

}

void CampaignMusic::LoadMap( const char *mapName ) {
	score = Score();
	score.stage = StageForMap( mapName );
	if ( score.stage == OutsideCampaign || CompetitiveMultiplayer() ) return;
	declManager->FindSound( cueNames[Riff] );
	if ( score.stage == RecyclingTrap || score.stage == AfterTrap ||
	     ( musicStartMode.GetInteger() == 1 && (score.stage == Invasion || score.stage == BeforeTrap) ) ) {
		declManager->FindSound( cueNames[Build] );
		declManager->FindSound( cueNames[Drive] );
		declManager->FindSound( cueNames[Exploration] );
	}
	declManager->FindSound( endingName );
}

// Preview through the normal mixer in the isolated range. It never advances
// the campaign state or leaves a looping preview in a saved game.
void CampaignMusic::Preview( const idCmdArgs &args ) {
	idStr path=gameLocal.GetMapName();
	path.BackSlashesToSlashes();
	path.StripFileExtension();
	if ( !gameSoundWorld || !gameLocal.world || CompetitiveMultiplayer() ||
	     path.Icmp("maps/game/reprisal_module_range") ) {
		gameLocal.Printf("Open the Module Test Range to preview combat music.\n");
		return;
	}
	const char *arg=args.Argv(1);
	if ( !idStr::Icmp(arg,"off") ) { Clear(); return; }
	const bool next=!idStr::Icmp(arg,"next");
	const bool end=!idStr::Icmp(arg,"end");
	int cue=next ? Build : !idStr::Cmp(arg,"1") ? Build : !idStr::Cmp(arg,"2") ? Drive :
	        !idStr::Cmp(arg,"3") ? Riff : Silence;
	if ( !cue && !end ) { gameLocal.Printf("testCombatMusic 1 | 2 | 3 | end | next | off\n"); return; }
	if ( !musicVolume.GetInteger() || cvarSystem->GetCVarInteger("g_campaignStyle")==2 ) { Clear(); gameLocal.Printf("Raise Metal above 0 to preview music.\n"); return; }
	if ( !score.emitter ) score.emitter=gameSoundWorld->AllocSoundEmitter();
	score.emitter->StopSound(SCHANNEL_ANY);
	if ( !score.localSong || next ) score.localSong=CombatTracks::BeginFight();
	const char *name=end ? endingName : cueNames[cue];
	if ( score.emitter->StartSound(declManager->FindSound(name),SCHANNEL_ONE,0,0,false)>0 ) {
		score.emitter->FadeSound(SCHANNEL_ONE,Gain(),0);
		score.volume=musicVolume.GetInteger();
		gameLocal.Printf("Range music | %s | %s\n",name,score.localSong ? "local" : "original");
	}
}

void CampaignMusic::PrepareSave() {
	if ( score.stage==OutsideCampaign ) { if ( score.emitter ) Clear(); return; }
	if ( !gameLocal.world || !score.emitter ) return;
	Remember();
	idDict &saved = gameLocal.world->spawnArgs;
	idStr participants;
	if ( IsFight( score.current ) ) {
		for ( int i = 0; i < score.lastSeen.Num(); ++i ) {
			if ( score.lastSeen[i].IsValid() ) participants.Append( va("%d ", score.lastSeen[i].GetSpawnId()) );
		}
	}
	saved.Set( "reprisal_score_participants", participants );
	saved.SetBool( "reprisal_score_last_kill", score.deathPending );
	saved.SetBool( "reprisal_score_easing", score.easingOut );
}

void CampaignMusic::Restore() {
	if ( !gameLocal.world || !gameSoundWorld ) return;
	const idDict &saved = gameLocal.world->spawnArgs;
	const int index = saved.GetInt( "reprisal_score_emitter" );
	if ( index <= 0 ) return;
	score.emitter = gameSoundWorld->EmitterForIndex( index );
	if ( !score.emitter ) return;
	// Resume an eligible ending at its saved sample clock, including across version upgrades.
	score.channel = idMath::ClampInt( SCHANNEL_ONE, SCHANNEL_ONE + 1, saved.GetInt( "reprisal_score_channel" ) );
	score.emitter->StopSound( score.channel == SCHANNEL_ONE ? SCHANNEL_ONE + 1 : SCHANNEL_ONE );
	score.current = Cue( idMath::ClampInt( Silence, Exploration, saved.GetInt( "reprisal_score_cue" ) ) );
	const bool enabled = score.stage != OutsideCampaign && !CompetitiveMultiplayer() && musicVolume.GetInteger() > 0 && ScoreUnlocked();
	int left = 0;
	const Cue savedRelease = static_cast<Cue>( idMath::ClampInt( Silence, Exploration, saved.GetInt( "reprisal_score_release" ) ) );
	if ( enabled && (IsFight(score.current) || HasDrumEnding(savedRelease)) ) {
		score.localSong = CombatTracks::BeginFight(saved.GetInt("reprisal_score_track"));
		CombatTracks::RestoreChannels(score.emitter);
	}
	const int played = score.emitter->PlaybackMilliseconds( releaseChannel, NULL, &left );
	if ( enabled && score.current == Silence && HasDrumEnding( savedRelease ) && played >= 0 && left > 0 ) {
		score.releaseCue = savedRelease;
		score.releaseMs = played + left;
	} else {
		score.emitter->StopSound( releaseChannel );
	}
	if ( !enabled || score.current == Silence ||
	     score.emitter->PlaybackMilliseconds( score.channel ) < 0 ) {
		score.emitter->StopSound( score.channel );
		score.current = Silence;
	}
	if ( IsFight( score.current ) ) {
		score.deathPending = saved.GetBool( "reprisal_score_last_kill" );
		const char *cursor = saved.GetString( "reprisal_score_participants" );
		while ( *cursor && score.lastSeen.Num() < MAX_GENTITIES ) {
			char *end;
			const long spawnId = strtol( cursor, &end, 10 );
			if ( end == cursor ) break;
			cursor = end;
			idEntityPtr<idEntity> ref;
			if ( !ref.SetSpawnId( int(spawnId) ) ) continue;
			idEntity *entity = ref.GetEntity();
			if ( entity && entity->IsType( idAI::Type ) && CountsForScore(*static_cast<idAI*>(entity)) ) score.lastSeen.Alloc() = static_cast<idAI *>( entity );
		}
	}
	score.wanted = score.current;
	score.wantedSince = gameLocal.time;
	if ( saved.GetBool("reprisal_score_easing") && (score.current==Build || score.current==Drive) ) {
		score.wanted=Exploration;
		score.easingOut=true;
		score.wantedSince-=500;
	}
}

void CampaignMusic::Clear() {
	if ( score.emitter ) score.emitter->Free( true );
	score = Score();
}

void CampaignMusic::HostileDied( const idAI &actor ) {
	if ( !IsFight( score.current ) || !CountsForScore(actor) ) return;
	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( !player || actor.team == player->team ) return;
	if ( !actor.spawnArgs.GetBool( "reprisal_boss_engaged" ) &&
	     (actor.GetPhysics()->GetOrigin() - player->GetPhysics()->GetOrigin()).LengthSqr() > Square( nearbyRadius ) ) return;
	score.deathPending = true;
	score.nextScan = 0;
}

void CampaignMusic::Update( idPlayer *player ) {
	if ( score.stage==OutsideCampaign && score.emitter ) {
		if ( !musicVolume.GetInteger() ) Clear();
		else if ( score.volume!=musicVolume.GetInteger() ) {
			score.volume=musicVolume.GetInteger();
			score.emitter->FadeSound(SCHANNEL_ONE,Gain(),.18f);
		}
	}
	if ( score.stage == OutsideCampaign || CompetitiveMultiplayer() || !gameLocal.world ) return;
	if ( score.outgoing ) {
		const int position = score.emitter->PlaybackMilliseconds( score.outgoing );
		if ( position < 0 || position >= score.outgoingEnd ) StopOutgoing();
	}
	if ( score.releaseMs ) {
		const int position = score.emitter->PlaybackMilliseconds( releaseChannel );
		if ( position < 0 || position >= score.releaseMs ) StopRelease();
	}
	if ( !musicVolume.GetInteger() || cvarSystem->GetCVarInteger("g_campaignStyle")==2 ) {
		if ( score.current != Silence || score.releaseMs || score.outgoing ) {
			ChangeCue( Silence, 0 );
			StopOutgoing();
		}
		score.wanted = Silence;
		score.nextScan = 0;
		return;
	}
	if ( !player || player->health <= 0 || player->spectating || gameLocal.world->spawnArgs.GetBool( "remake_campaign_complete" ) ) {
		StopRelease();
		if ( score.current != Silence ) ChangeCue( Silence, 220 );
		score.wanted = Silence;
		score.nextScan = 0;
		return;
	}

	const int now = gameLocal.time;
	if ( score.startMode != musicStartMode.GetInteger() ) {
		score.startMode = musicStartMode.GetInteger();
		score.nextScan = 0;
	}
	if ( now >= score.nextScan ) {
		score.nextScan = now + 250;
		if ( !ScoreUnlocked() ) {
			if ( score.current != Silence || score.releaseMs ) ChangeCue( Silence, 240 );
			score.wanted = Silence;
			return;
		}
		const bool cutscene = player->IsHidden() || player->objectiveSystemOpen || player->GetInfluenceLevel() ||
			player->GetPrivateCameraView() || gameLocal.inCinematic || gameLocal.GetCamera();
		const bool voice = StoryAudio( *player );
		SetMusicLevel( cutscene ? -65.0f : (voice ? -16.0f : 0.0f) );
		if ( score.current != Silence && score.emitter->PlaybackMilliseconds( score.channel ) < 0 ) {
			score.current = score.wanted = Silence;
			Remember();
		}
		if ( cutscene ) {
			score.easingOut=false;
			score.wanted = score.current;
		} else {
			bool cleared = false;
			const bool boss = CampaignBosses::BattleEngaged( *player );
			const Cue next = Encounter( *player, boss, cleared );
			if ( next != score.wanted ) {
				score.wanted = next;
				score.wantedSince = now;
			}
			// A straight drop to -65 dB over half a second loses nearly
			// all audible energy in the first few frames. Keep the low
			// loop alive for the first 12 dB so an interrupted fade can
			// return on the same beat, then crossfade its quiet tail.
			const bool gentle=next==Exploration && (score.current==Build || score.current==Drive);
			if ( score.easingOut && !gentle ) {
				score.easingOut=false;
				if ( score.current==next && IsFight(next) )
					score.emitter->FadeSound(score.channel,Gain()+score.mixOffset,.24f);
			}
			if ( gentle && !score.easingOut && now-score.wantedSince>=500 ) {
				score.easingOut=true;
				score.emitter->FadeSound(score.channel,Gain()+score.mixOffset-12.f,1.35f);
			}
			if ( next != score.current ) {
				// Catch a short-lived wave on its first scan. Give a disappearing encounter
				// a moment to settle before handing off to the ending or exploration loop.
				const bool easing = IsFight( score.current ) && !IsFight( next );
				const bool ready = !easing || now - score.wantedSince >= (gentle ? 1850 : 950);
				if ( ready && (!score.releaseMs || IsFight( next )) ) {
					if ( cleared && HasDrumEnding( score.current ) && !IsFight( next ) ) FinishEncounter();
					else ChangeCue( next, gentle ? 1900 : easing ? 500 : 240 );
				}
			}
		}
	} else if ( score.volume != musicVolume.GetInteger() ) {
		SetMusicLevel( score.mixOffset );
	}
}
