/*
===========================================================================

Doom 3 GPL Source Code
Copyright (C) 1999-2011 id Software LLC, a ZeniMax Media company.

This file is part of the Doom 3 GPL Source Code ("Doom 3 Source Code").

Doom 3 Source Code is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Doom 3 Source Code is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Doom 3 Source Code.  If not, see <http://www.gnu.org/licenses/>.

In addition, the Doom 3 Source Code is also subject to certain additional terms. You should have received a copy of these additional terms immediately following the terms and conditions of the GNU General Public License which accompanied the Doom 3 Source Code.  If not, please request a copy in writing from id Software at the address below.

If you have questions concerning this license or the applicable additional terms, you may contact in writing id Software LLC, c/o ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.

===========================================================================
*/

#include <algorithm>
#include "sys/platform.h"
#include "CampaignBosses.h"
#include "idlib/containers/BinSearch.h"
#include "idlib/geometry/JointTransform.h"
#include "idlib/math/Quat.h"
#include "renderer/ModelManager.h"

#include "gamesys/SysCvar.h"
#include "WorldSpawn.h"
#include "ai/AI.h"
#include "Entity.h"
#include "Fx.h"
#include "Game_local.h"
#include "PinkyLegs.h"
#include "Player.h"
#include "Weapon.h"

#include "anim/Anim.h"
#include "anim/GuardPitch.h"
#include "../StationLife.h"
#include "GroundCastPose.inl"



static const char *channelNames[ ANIM_NumAnimChannels ] = {
	"all", "torso", "legs", "head", "eyelids"
};

/***********************************************************************

	idAnim

***********************************************************************/

/*
=====================
idAnim::idAnim
=====================
*/
idAnim::idAnim() {
	modelDef = NULL;
	numAnims = 0;
	memset( anims, 0, sizeof( anims ) );
	memset( &flags, 0, sizeof( flags ) );
}

/*
=====================
idAnim::idAnim
=====================
*/
idAnim::idAnim( const idDeclModelDef *modelDef, const idAnim *anim ) {
	int i;

	this->modelDef = modelDef;
	numAnims = anim->numAnims;
	name = anim->name;
	realname = anim->realname;
	flags = anim->flags;

	memset( anims, 0, sizeof( anims ) );
	for( i = 0; i < numAnims; i++ ) {
		anims[ i ] = anim->anims[ i ];
		anims[ i ]->IncreaseRefs();
	}

	frameLookup.SetNum( anim->frameLookup.Num() );
	memcpy( frameLookup.Ptr(), anim->frameLookup.Ptr(), frameLookup.MemoryUsed() );

	frameCommands.SetNum( anim->frameCommands.Num() );
	for( i = 0; i < frameCommands.Num(); i++ ) {
		frameCommands[ i ] = anim->frameCommands[ i ];
		if ( anim->frameCommands[ i ].string ) {
			frameCommands[ i ].string = new idStr( *anim->frameCommands[ i ].string );
		}
	}
}

/*
=====================
idAnim::~idAnim
=====================
*/
idAnim::~idAnim() {
	int i;

	for( i = 0; i < numAnims; i++ ) {
		anims[ i ]->DecreaseRefs();
	}

	for( i = 0; i < frameCommands.Num(); i++ ) {
		delete frameCommands[ i ].string;
	}
}

/*
=====================
idAnim::SetAnim
=====================
*/
void idAnim::SetAnim( const idDeclModelDef *modelDef, const char *sourcename, const char *animname, int num, const idMD5Anim *md5anims[ ANIM_MaxSyncedAnims ] ) {
	int i;

	this->modelDef = modelDef;

	for( i = 0; i < numAnims; i++ ) {
		anims[ i ]->DecreaseRefs();
		anims[ i ] = NULL;
	}

	assert( ( num > 0 ) && ( num <= ANIM_MaxSyncedAnims ) );
	numAnims	= num;
	realname	= sourcename;
	name		= animname;

	for( i = 0; i < num; i++ ) {
		anims[ i ] = md5anims[ i ];
		anims[ i ]->IncreaseRefs();
	}

	memset( &flags, 0, sizeof( flags ) );

	for( i = 0; i < frameCommands.Num(); i++ ) {
		delete frameCommands[ i ].string;
	}

	frameLookup.Clear();
	frameCommands.Clear();
}

/*
=====================
idAnim::Name
=====================
*/
const char *idAnim::Name( void ) const {
	return name;
}

/*
=====================
idAnim::FullName
=====================
*/
const char *idAnim::FullName( void ) const {
	return realname;
}

/*
=====================
idAnim::MD5Anim

index 0 will never be NULL.  Any anim >= NumAnims will return NULL.
=====================
*/
const idMD5Anim *idAnim::MD5Anim( int num ) const {
	if ( anims[0] == NULL ) {
		return NULL;
	}
	return anims[ num ];
}

/*
=====================
idAnim::ModelDef
=====================
*/
const idDeclModelDef *idAnim::ModelDef( void ) const {
	return modelDef;
}

/*
=====================
idAnim::Length
=====================
*/
int idAnim::Length( void ) const {
	if ( !anims[ 0 ] ) {
		return 0;
	}

	return anims[ 0 ]->Length();
}

/*
=====================
idAnim::NumFrames
=====================
*/
int	idAnim::NumFrames( void ) const {
	if ( !anims[ 0 ] ) {
		return 0;
	}

	return anims[ 0 ]->NumFrames();
}

/*
=====================
idAnim::NumAnims
=====================
*/
int	idAnim::NumAnims( void ) const {
	return numAnims;
}

/*
=====================
idAnim::TotalMovementDelta
=====================
*/
const idVec3 &idAnim::TotalMovementDelta( void ) const {
	if ( !anims[ 0 ] ) {
		return vec3_zero;
	}

	return anims[ 0 ]->TotalMovementDelta();
}

/*
=====================
idAnim::GetOrigin
=====================
*/
bool idAnim::GetOrigin( idVec3 &offset, int animNum, int currentTime, int cyclecount ) const {
	if ( !anims[ animNum ] ) {
		offset.Zero();
		return false;
	}

	anims[ animNum ]->GetOrigin( offset, currentTime, cyclecount );
	return true;
}

/*
=====================
idAnim::GetOriginRotation
=====================
*/
bool idAnim::GetOriginRotation( idQuat &rotation, int animNum, int currentTime, int cyclecount ) const {
	if ( !anims[ animNum ] ) {
		rotation.Set( 0.0f, 0.0f, 0.0f, 1.0f );
		return false;
	}

	anims[ animNum ]->GetOriginRotation( rotation, currentTime, cyclecount );
	return true;
}

/*
=====================
idAnim::GetBounds
=====================
*/
ID_INLINE bool idAnim::GetBounds( idBounds &bounds, int animNum, int currentTime, int cyclecount ) const {
	if ( !anims[ animNum ] ) {
		return false;
	}

	anims[ animNum ]->GetBounds( bounds, currentTime, cyclecount );
	return true;
}


/*
=====================
idAnim::AddFrameCommand

Returns NULL if no error.
=====================
*/
const char *idAnim::AddFrameCommand( const idDeclModelDef *modelDef, int framenum, idLexer &src, const idDict *def ) {
	int					i;
	int					index;
	idStr				text;
	idStr				funcname;
	frameCommand_t		fc;
	idToken				token;
	const jointInfo_t	*jointInfo;

	// make sure we're within bounds
	if ( ( framenum < 1 ) || ( framenum > anims[ 0 ]->NumFrames() ) ) {
		return va( "Frame %d out of range", framenum );
	}

	// frame numbers are 1 based in .def files, but 0 based internally
	framenum--;

	memset( &fc, 0, sizeof( fc ) );

	if( !src.ReadTokenOnLine( &token ) ) {
		return "Unexpected end of line";
	}
	if ( token == "call" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SCRIPTFUNCTION;
		fc.function = gameLocal.program.FindFunction( token );
		if ( !fc.function ) {
			return va( "Function '%s' not found", token.c_str() );
		}
	} else if ( token == "object_call" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SCRIPTFUNCTIONOBJECT;
		fc.string = new idStr( token );
	} else if ( token == "event" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_EVENTFUNCTION;
		const idEventDef *ev = idEventDef::FindEvent( token );
		if ( !ev ) {
			return va( "Event '%s' not found", token.c_str() );
		}
		if ( ev->GetNumArgs() != 0 ) {
			return va( "Event '%s' has arguments", token.c_str() );
		}
		fc.string = new idStr( token );
	} else if ( token == "sound" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SOUND;
		if ( !token.Cmpn( "snd_", 4 ) ) {
			fc.string = new idStr( token );
		} else {
			fc.soundShader = declManager->FindSound( token );
			if ( fc.soundShader->GetState() == DS_DEFAULTED ) {
				gameLocal.Warning( "Sound '%s' not found", token.c_str() );
			}
		}
	} else if ( token == "sound_voice" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SOUND_VOICE;
		if ( !token.Cmpn( "snd_", 4 ) ) {
			fc.string = new idStr( token );
		} else {
			fc.soundShader = declManager->FindSound( token );

			if ( fc.soundShader->GetState() == DS_DEFAULTED ) {
				gameLocal.Warning( "Sound '%s' not found", token.c_str() );
			}
		}
	} else if ( token == "sound_voice2" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SOUND_VOICE2;
		if ( !token.Cmpn( "snd_", 4 ) ) {
			fc.string = new idStr( token );
		} else {
			fc.soundShader = declManager->FindSound( token );

			if ( fc.soundShader->GetState() == DS_DEFAULTED ) {
				gameLocal.Warning( "Sound '%s' not found", token.c_str() );
			}
		}
	} else if ( token == "sound_body" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SOUND_BODY;
		if ( !token.Cmpn( "snd_", 4 ) ) {
			fc.string = new idStr( token );
		} else {
			fc.soundShader = declManager->FindSound( token );
			if ( fc.soundShader->GetState() == DS_DEFAULTED ) {
				gameLocal.Warning( "Sound '%s' not found", token.c_str() );
			}
		}
	} else if ( token == "sound_body2" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SOUND_BODY2;
		if ( !token.Cmpn( "snd_", 4 ) ) {
			fc.string = new idStr( token );
		} else {
			fc.soundShader = declManager->FindSound( token );
			if ( fc.soundShader->GetState() == DS_DEFAULTED ) {
				gameLocal.Warning( "Sound '%s' not found", token.c_str() );
			}
		}
	} else if ( token == "sound_body3" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SOUND_BODY3;
		if ( !token.Cmpn( "snd_", 4 ) ) {
			fc.string = new idStr( token );
		} else {
			fc.soundShader = declManager->FindSound( token );
			if ( fc.soundShader->GetState() == DS_DEFAULTED ) {
				gameLocal.Warning( "Sound '%s' not found", token.c_str() );
			}
		}
	} else if ( token == "sound_weapon" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SOUND_WEAPON;
		if ( !token.Cmpn( "snd_", 4 ) ) {
			fc.string = new idStr( token );
		} else {
			// A cached Reanimated pump clip may outlive the optional sound pack.
			const bool fallback = token=="remake_bfg_shotgun_fire" && !declManager->FindSound(token,false);
			fc.soundShader = declManager->FindSound( fallback ? "player_shotgun_fire" : token.c_str() );
			if ( fc.soundShader->GetState() == DS_DEFAULTED ) {
				gameLocal.Warning( "Sound '%s' not found", token.c_str() );
			}
		}
	} else if ( token == "sound_global" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SOUND_GLOBAL;
		if ( !token.Cmpn( "snd_", 4 ) ) {
			fc.string = new idStr( token );
		} else {
			fc.soundShader = declManager->FindSound( token );
			if ( fc.soundShader->GetState() == DS_DEFAULTED ) {
				gameLocal.Warning( "Sound '%s' not found", token.c_str() );
			}
		}
	} else if ( token == "sound_item" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SOUND_ITEM;
		if ( !token.Cmpn( "snd_", 4 ) ) {
			fc.string = new idStr( token );
		} else {
			fc.soundShader = declManager->FindSound( token );
			if ( fc.soundShader->GetState() == DS_DEFAULTED ) {
				gameLocal.Warning( "Sound '%s' not found", token.c_str() );
			}
		}
	} else if ( token == "sound_chatter" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SOUND_CHATTER;
		if ( !token.Cmpn( "snd_", 4 ) ) {
			fc.string = new idStr( token );
		} else {
			fc.soundShader = declManager->FindSound( token );
			if ( fc.soundShader->GetState() == DS_DEFAULTED ) {
				gameLocal.Warning( "Sound '%s' not found", token.c_str() );
			}
		}
	} else if ( token == "skin" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_SKIN;
		if ( token == "none" ) {
			fc.skin = NULL;
		} else {
			fc.skin = declManager->FindSkin( token );
			if ( !fc.skin ) {
				return va( "Skin '%s' not found", token.c_str() );
			}
		}
	} else if ( token == "fx" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_FX;
		if ( !declManager->FindType( DECL_FX, token.c_str() ) ) {
			return va( "fx '%s' not found", token.c_str() );
		}
		fc.string = new idStr( token );
	} else if ( token == "trigger" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_TRIGGER;
		fc.string = new idStr( token );
	} else if ( token == "triggerSmokeParticle" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_TRIGGER_SMOKE_PARTICLE;
		fc.string = new idStr( token );
	} else if ( token == "melee" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_MELEE;
		if ( !gameLocal.FindEntityDef( token.c_str(), false ) ) {
			return va( "Unknown entityDef '%s'", token.c_str() );
		}
		fc.string = new idStr( token );
	} else if ( token == "direct_damage" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_DIRECTDAMAGE;
		if ( !gameLocal.FindEntityDef( token.c_str(), false ) ) {
			return va( "Unknown entityDef '%s'", token.c_str() );
		}
		fc.string = new idStr( token );
	} else if ( token == "attack_begin" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_BEGINATTACK;
		if ( !gameLocal.FindEntityDef( token.c_str(), false ) ) {
			return va( "Unknown entityDef '%s'", token.c_str() );
		}
		fc.string = new idStr( token );
	} else if ( token == "attack_end" ) {
		fc.type = FC_ENDATTACK;
	} else if ( token == "muzzle_flash" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		if ( ( token != "" ) && !modelDef->FindJoint( token ) ) {
			return va( "Joint '%s' not found", token.c_str() );
		}
		fc.type = FC_MUZZLEFLASH;
		fc.string = new idStr( token );
	} else if ( token == "muzzle_flash" ) {
		fc.type = FC_MUZZLEFLASH;
		fc.string = new idStr( "" );
	} else if ( token == "create_missile" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		if ( !modelDef->FindJoint( token ) ) {
			return va( "Joint '%s' not found", token.c_str() );
		}
		fc.type = FC_CREATEMISSILE;
		fc.string = new idStr( token );
	} else if ( token == "launch_missile" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		if ( !modelDef->FindJoint( token ) ) {
			return va( "Joint '%s' not found", token.c_str() );
		}
		fc.type = FC_LAUNCHMISSILE;
		fc.string = new idStr( token );
	} else if ( token == "fire_missile_at_target" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		jointInfo = modelDef->FindJoint( token );
		if ( !jointInfo ) {
			return va( "Joint '%s' not found", token.c_str() );
		}
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_FIREMISSILEATTARGET;
		fc.string = new idStr( token );
		fc.index = jointInfo->num;
	} else if ( token == "footstep" ) {
		fc.type = FC_FOOTSTEP;
	} else if ( token == "leftfoot" ) {
		fc.type = FC_LEFTFOOT;
	} else if ( token == "rightfoot" ) {
		fc.type = FC_RIGHTFOOT;
	} else if ( token == "enableEyeFocus" ) {
		fc.type = FC_ENABLE_EYE_FOCUS;
	} else if ( token == "disableEyeFocus" ) {
		fc.type = FC_DISABLE_EYE_FOCUS;
	} else if ( token == "disableGravity" ) {
		fc.type = FC_DISABLE_GRAVITY;
	} else if ( token == "enableGravity" ) {
		fc.type = FC_ENABLE_GRAVITY;
	} else if ( token == "jump" ) {
		fc.type = FC_JUMP;
	} else if ( token == "enableClip" ) {
		fc.type = FC_ENABLE_CLIP;
	} else if ( token == "disableClip" ) {
		fc.type = FC_DISABLE_CLIP;
	} else if ( token == "enableWalkIK" ) {
		fc.type = FC_ENABLE_WALK_IK;
	} else if ( token == "disableWalkIK" ) {
		fc.type = FC_DISABLE_WALK_IK;
	} else if ( token == "enableLegIK" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_ENABLE_LEG_IK;
		fc.index = atoi( token );
	} else if ( token == "disableLegIK" ) {
		if( !src.ReadTokenOnLine( &token ) ) {
			return "Unexpected end of line";
		}
		fc.type = FC_DISABLE_LEG_IK;
		fc.index = atoi( token );
	} else if ( token == "recordDemo" ) {
		fc.type = FC_RECORDDEMO;
		if( src.ReadTokenOnLine( &token ) ) {
			fc.string = new idStr( token );
		}
	} else if ( token == "aviGame" ) {
		fc.type = FC_AVIGAME;
		if( src.ReadTokenOnLine( &token ) ) {
			fc.string = new idStr( token );
		}
	} else {
		return va( "Unknown command '%s'", token.c_str() );
	}

	// check if we've initialized the frame loopup table
	if ( !frameLookup.Num() ) {
		// we haven't, so allocate the table and initialize it
		frameLookup.SetGranularity( 1 );
		frameLookup.SetNum( anims[ 0 ]->NumFrames() );
		for( i = 0; i < frameLookup.Num(); i++ ) {
			frameLookup[ i ].num = 0;
			frameLookup[ i ].firstCommand = 0;
		}
	}

	// allocate space for a new command
	frameCommands.Alloc();

	// calculate the index of the new command
	index = frameLookup[ framenum ].firstCommand + frameLookup[ framenum ].num;

	// move all commands from our index onward up one to give us space for our new command
	for( i = frameCommands.Num() - 1; i > index; i-- ) {
		frameCommands[ i ] = frameCommands[ i - 1 ];
	}

	// fix the indices of any later frames to account for the inserted command
	for( i = framenum + 1; i < frameLookup.Num(); i++ ) {
		frameLookup[ i ].firstCommand++;
	}

	// store the new command
	frameCommands[ index ] = fc;

	// increase the number of commands on this frame
	frameLookup[ framenum ].num++;

	// return with no error
	return NULL;
}

/*
=====================
idAnim::CallFrameCommands
=====================
*/
void idAnim::CallFrameCommands( idEntity *ent, int from, int to ) const {
	int index;
	int end;
	int frame;
	int numframes;

	numframes = anims[ 0 ]->NumFrames();

	frame = from;
	while( frame != to ) {
		frame++;
		if ( frame >= numframes ) {
			frame = 0;
		}

		index = frameLookup[ frame ].firstCommand;
		end = index + frameLookup[ frame ].num;
		while( index < end ) {
			const frameCommand_t &command = frameCommands[ index++ ];
			const bool coopAI = gameLocal.gameType == GAME_COOP && ent->IsType( idAI::Type );
			if ( coopAI && gameLocal.isClient ) {
				switch ( command.type ) {
					case FC_SCRIPTFUNCTION: case FC_SCRIPTFUNCTIONOBJECT: case FC_EVENTFUNCTION:
					case FC_TRIGGER: case FC_MELEE: case FC_DIRECTDAMAGE:
					case FC_BEGINATTACK: case FC_ENDATTACK: case FC_CREATEMISSILE:
					case FC_LAUNCHMISSILE: case FC_FIREMISSILEATTARGET:
					case FC_DISABLE_GRAVITY: case FC_ENABLE_GRAVITY: case FC_JUMP:
					case FC_ENABLE_CLIP: case FC_DISABLE_CLIP: case FC_SOUND_WEAPON:
						continue;
					default: break;
				}
			}
			if ( ( command.type == FC_SOUND_WEAPON || command.type == FC_MUZZLEFLASH ) && ent->IsType( idAI::Type ) ) {
				const char *key = NULL;
				if ( command.type == FC_SOUND_WEAPON ) key = command.soundShader ? command.soundShader->GetName() : command.string->c_str();
				if ( static_cast<idAI *>( ent )->SuppressWeaponCue( key ) ) continue;
			}
			// Pinky's retail gait uses body-channel foot sounds and separate hand sounds.
			if ( (command.type == FC_SOUND_BODY || command.type == FC_SOUND_BODY2) && command.string &&
			     !idStr::Icmp(command.string->c_str(),"snd_footstep") ) pinkyLegs::Footstep( *ent );
			switch( command.type ) {
				case FC_SCRIPTFUNCTION: {
					gameLocal.CallFrameCommand( ent, command.function );
					break;
				}
				case FC_SCRIPTFUNCTIONOBJECT: {
					gameLocal.CallObjectFrameCommand( ent, command.string->c_str() );
					break;
				}
				case FC_EVENTFUNCTION: {
					const idEventDef *ev = idEventDef::FindEvent( command.string->c_str() );
					ent->ProcessEvent( ev );
					break;
				}
				case FC_SOUND: {
					if ( !command.soundShader ) {
						if ( !ent->StartSound( command.string->c_str(), SND_CHANNEL_ANY, 0, false, NULL ) ) {
							gameLocal.Warning( "Framecommand 'sound' on entity '%s', anim '%s', frame %d: Could not find sound '%s'",
								ent->name.c_str(), FullName(), frame + 1, command.string->c_str() );
						}
					} else {
						ent->StartSoundShader( command.soundShader, SND_CHANNEL_ANY, 0, false, NULL );
					}
					break;
				}
				case FC_SOUND_VOICE: {
					bool netSyncSound = false;
					if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isNPC(ent)) {
						if (gameLocal.isServer) {
						netSyncSound = true;
#ifdef _DEBUG
						gameLocal.Printf("[COOP DEBUG] FC_SOUND_VOICE...\n");
#endif
						} else {
							//don't play any sound because can lead to bug sometimes
							break;
						}
					}

					if ( !command.soundShader ) {
						if ( !ent->StartSound( command.string->c_str(), SND_CHANNEL_VOICE, 0, netSyncSound, NULL ) ) {
							gameLocal.Warning( "Framecommand 'sound_voice' on entity '%s', anim '%s', frame %d: Could not find sound '%s'",
								ent->name.c_str(), FullName(), frame + 1, command.string->c_str() );
						}
					} else {
						ent->StartSoundShader( command.soundShader, SND_CHANNEL_VOICE, 0, netSyncSound, NULL );
					}
					break;
				}
				case FC_SOUND_VOICE2: {
					bool netSyncSound = false;
					if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isNPC(ent)) {
						if (gameLocal.isServer) {
						netSyncSound = true;
#ifdef _DEBUG
						gameLocal.Printf("[COOP DEBUG] FC_SOUND_VOICE...\n");
#endif
						} else {
							//don't play any sound because can lead to bug sometimes
							break;
						}
					}

					if ( !command.soundShader ) {
						if ( !ent->StartSound( command.string->c_str(), SND_CHANNEL_VOICE2, 0, netSyncSound, NULL ) ) {
							gameLocal.Warning( "Framecommand 'sound_voice2' on entity '%s', anim '%s', frame %d: Could not find sound '%s'",
								ent->name.c_str(), FullName(), frame + 1, command.string->c_str() );
						}
					} else {
						ent->StartSoundShader( command.soundShader, SND_CHANNEL_VOICE2, 0, netSyncSound, NULL );
					}
					break;
				}
				case FC_SOUND_BODY: {
					if ( !command.soundShader ) {
						if ( !ent->StartSound( command.string->c_str(), SND_CHANNEL_BODY, 0, false, NULL ) ) {
							gameLocal.Warning( "Framecommand 'sound_body' on entity '%s', anim '%s', frame %d: Could not find sound '%s'",
								ent->name.c_str(), FullName(), frame + 1, command.string->c_str() );
						}
					} else {
						ent->StartSoundShader( command.soundShader, SND_CHANNEL_BODY, 0, false, NULL );
					}
					break;
				}
				case FC_SOUND_BODY2: {
					if ( !command.soundShader ) {
						if ( !ent->StartSound( command.string->c_str(), SND_CHANNEL_BODY2, 0, false, NULL ) ) {
							gameLocal.Warning( "Framecommand 'sound_body2' on entity '%s', anim '%s', frame %d: Could not find sound '%s'",
								ent->name.c_str(), FullName(), frame + 1, command.string->c_str() );
						}
					} else {
						ent->StartSoundShader( command.soundShader, SND_CHANNEL_BODY2, 0, false, NULL );
					}
					break;
				}
				case FC_SOUND_BODY3: {
					if ( !command.soundShader ) {
						if ( !ent->StartSound( command.string->c_str(), SND_CHANNEL_BODY3, 0, false, NULL ) ) {
							gameLocal.Warning( "Framecommand 'sound_body3' on entity '%s', anim '%s', frame %d: Could not find sound '%s'",
								ent->name.c_str(), FullName(), frame + 1, command.string->c_str() );
						}
					} else {
						ent->StartSoundShader( command.soundShader, SND_CHANNEL_BODY3, 0, false, NULL );
					}
					break;
									 }
				case FC_SOUND_WEAPON: {
					if ( coopAI ) {
						idAI *actor = static_cast<idAI *>( ent );
						if ( command.soundShader ) actor->PlayCombatCue( command.soundShader );
						else actor->PlayCombatCue( command.string->c_str() );
						break;
					}
					// View and world plasma animations each have a firing cue. The Gauss
					// discharge already played at launch. Keep other frame effects intact.
					if ( ent->spawnArgs.GetBool( "reprisal_gauss_mute_plasma" ) ) {
						const char *cue = command.soundShader ? command.soundShader->GetName() : ent->spawnArgs.GetString( command.string->c_str() );
						if ( !idStr::Icmp( cue, "plasma_fire" ) ) {
							ent->spawnArgs.Delete( "reprisal_gauss_mute_plasma" );
							break;
						}
					}
					if ( !command.soundShader ) {
						if ( !ent->StartSound( command.string->c_str(), SND_CHANNEL_WEAPON, 0, false, NULL ) ) {
							gameLocal.Warning( "Framecommand 'sound_weapon' on entity '%s', anim '%s', frame %d: Could not find sound '%s'",
								ent->name.c_str(), FullName(), frame + 1, command.string->c_str() );
						}
					} else {
						ent->StartSoundShader( command.soundShader, SND_CHANNEL_WEAPON, 0, false, NULL );
					}
					break;
				}
				case FC_SOUND_GLOBAL: {
					if ( !command.soundShader ) {
						if ( !ent->StartSound( command.string->c_str(), SND_CHANNEL_ANY, SSF_GLOBAL, false, NULL ) ) {
							gameLocal.Warning( "Framecommand 'sound_global' on entity '%s', anim '%s', frame %d: Could not find sound '%s'",
								ent->name.c_str(), FullName(), frame + 1, command.string->c_str() );
						}
					} else {
						ent->StartSoundShader( command.soundShader, SND_CHANNEL_ANY, SSF_GLOBAL, false, NULL );
					}
					break;
				}
				case FC_SOUND_ITEM: {
					if ( !command.soundShader ) {
						if ( !ent->StartSound( command.string->c_str(), SND_CHANNEL_ITEM, 0, false, NULL ) ) {
							gameLocal.Warning( "Framecommand 'sound_item' on entity '%s', anim '%s', frame %d: Could not find sound '%s'",
								ent->name.c_str(), FullName(), frame + 1, command.string->c_str() );
						}
					} else {
						ent->StartSoundShader( command.soundShader, SND_CHANNEL_ITEM, 0, false, NULL );
					}
					break;
				}
				case FC_SOUND_CHATTER: {
					if ( ent->CanPlayChatterSounds() ) {
						if ( !command.soundShader ) {
							if ( !ent->StartSound( command.string->c_str(), SND_CHANNEL_VOICE, 0, false, NULL ) ) {
								gameLocal.Warning( "Framecommand 'sound_chatter' on entity '%s', anim '%s', frame %d: Could not find sound '%s'",
									ent->name.c_str(), FullName(), frame + 1, command.string->c_str() );
							}
						} else {
							ent->StartSoundShader( command.soundShader, SND_CHANNEL_VOICE, 0, false, NULL );
						}
					}
					break;
				}
				case FC_FX: {
					idEntityFx::StartFx( command.string->c_str(), NULL, NULL, ent, true );
					break;
				}
				case FC_SKIN: {
					ent->SetSkin( command.skin );
					break;
				}
				case FC_TRIGGER: {
					//May would be better to avoid this in coop clientside
					idEntity *target;

					target = gameLocal.FindEntity( command.string->c_str() );
					if ( target ) {
						target->Signal( SIG_TRIGGER );
						target->ProcessEvent( &EV_Activate, ent );
						target->TriggerGuis();
					} else {
						gameLocal.Warning( "Framecommand 'trigger' on entity '%s', anim '%s', frame %d: Could not find entity '%s'",
							ent->name.c_str(), FullName(), frame + 1, command.string->c_str() );
					}
					break;
				}
				case FC_TRIGGER_SMOKE_PARTICLE: {
					ent->ProcessEvent( &AI_TriggerParticles, command.string->c_str() );
					break;
				}
				case FC_MELEE: {
					ent->ProcessEvent( &AI_AttackMelee, command.string->c_str() );
					break;
				}
				case FC_DIRECTDAMAGE: {
					ent->ProcessEvent( &AI_DirectDamage, command.string->c_str() );
					break;
				}
				case FC_BEGINATTACK: {
					ent->ProcessEvent( &AI_BeginAttack, command.string->c_str() );
					break;
				}
				case FC_ENDATTACK: {
					ent->ProcessEvent( &AI_EndAttack );
					break;
				}
				case FC_MUZZLEFLASH: {
					ent->ProcessEvent( &AI_MuzzleFlash, command.string->c_str() );
					break;
				}
				case FC_CREATEMISSILE: {
					ent->ProcessEvent( &AI_CreateMissile, command.string->c_str() );
					break;
				}
				case FC_LAUNCHMISSILE: {
					if (gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased()) { //COOP, to force triggerweaponeffects in clients
						//fake muzzleflash by force
						if (ent && ent->IsType(idAI::Type) && !g_clientsideDamage.GetBool()){
							idAI* tmpAI = static_cast<idAI*>(ent);
							tmpAI->TriggerWeaponEffects(vec3_zero);
						}
					}
					ent->ProcessEvent( &AI_AttackMissile, command.string->c_str() );
					break;
				}
				case FC_FIREMISSILEATTARGET: {
					ent->ProcessEvent( &AI_FireMissileAtTarget, modelDef->GetJointName( command.index ), command.string->c_str() );
					break;
				}
				case FC_FOOTSTEP : {
					ent->ProcessEvent( &EV_Footstep );
					break;
				}
				case FC_LEFTFOOT: {
					ent->ProcessEvent( &EV_FootstepLeft );
					break;
				}
				case FC_RIGHTFOOT: {
					ent->ProcessEvent( &EV_FootstepRight );
					break;
				}
				case FC_ENABLE_EYE_FOCUS: {
					ent->ProcessEvent( &AI_EnableEyeFocus );
					break;
				}
				case FC_DISABLE_EYE_FOCUS: {
					ent->ProcessEvent( &AI_DisableEyeFocus );
					break;
				}
				case FC_DISABLE_GRAVITY: {
					ent->ProcessEvent( &AI_DisableGravity );
					break;
				}
				case FC_ENABLE_GRAVITY: {
					ent->ProcessEvent( &AI_EnableGravity );
					break;
				}
				case FC_JUMP: {
					ent->ProcessEvent( &AI_JumpFrame );
					break;
				}
				case FC_ENABLE_CLIP: {
					ent->ProcessEvent( &AI_EnableClip );
					break;
				}
				case FC_DISABLE_CLIP: {
					ent->ProcessEvent( &AI_DisableClip );
					break;
				}
				case FC_ENABLE_WALK_IK: {
					ent->ProcessEvent( &EV_EnableWalkIK );
					break;
				}
				case FC_DISABLE_WALK_IK: {
					ent->ProcessEvent( &EV_DisableWalkIK );
					break;
				}
				case FC_ENABLE_LEG_IK: {
					ent->ProcessEvent( &EV_EnableLegIK, command.index );
					break;
				}
				case FC_DISABLE_LEG_IK: {
					ent->ProcessEvent( &EV_DisableLegIK, command.index );
					break;
				}
				case FC_RECORDDEMO: {
					if ( command.string ) {
						cmdSystem->BufferCommandText( CMD_EXEC_NOW, va( "recordDemo %s", command.string->c_str() ) );
					} else {
						cmdSystem->BufferCommandText( CMD_EXEC_NOW, "stoprecording" );
					}
					break;
				}
				case FC_AVIGAME: {
					if ( command.string ) {
						cmdSystem->BufferCommandText( CMD_EXEC_NOW, va( "aviGame %s", command.string->c_str() ) );
					} else {
						cmdSystem->BufferCommandText( CMD_EXEC_NOW, "aviGame" );
					}
					break;
				}
			}
		}
	}
}

/*
=====================
idAnim::FindFrameForFrameCommand
=====================
*/
// Frame numbers from an anim blend are one-based. Only look at future
// commands in this clip, never at the already fired or next loop's round.
bool idAnim::MissileAhead( int frame, int lead, const char *joint ) const {
	for ( int i=Max(0,frame); i<Min(frame+lead,frameLookup.Num()); ++i ) {
		const frameLookup_t &row=frameLookup[i];
		for ( int k=0;k<row.num;++k ) {
			const frameCommand_t &cmd=frameCommands[row.firstCommand+k];
			if ( cmd.type==FC_LAUNCHMISSILE && cmd.string && !cmd.string->Icmp(joint) ) return true;
		}
	}
	return false;
}

int	idAnim::FindFrameForFrameCommand( frameCommandType_t framecommand, const frameCommand_t **command ) const {
	int frame;
	int index;
	int numframes;
	int end;

	if ( !frameCommands.Num() ) {
		return -1;
	}

	numframes = anims[ 0 ]->NumFrames();
	for( frame = 0; frame < numframes; frame++ ) {
		end = frameLookup[ frame ].firstCommand + frameLookup[ frame ].num;
		for( index = frameLookup[ frame ].firstCommand; index < end; index++ ) {
			if ( frameCommands[ index ].type == framecommand ) {
				if ( command ) {
					*command = &frameCommands[ index ];
				}
				return frame;
			}
		}
	}

	if ( command ) {
		*command = NULL;
	}

	return -1;
}

/*
=====================
idAnim::HasFrameCommands
=====================
*/
bool idAnim::HasFrameCommands( void ) const {
	if ( !frameCommands.Num() ) {
		return false;
	}
	return true;
}

/*
=====================
idAnim::SetAnimFlags
=====================
*/
void idAnim::SetAnimFlags( const animFlags_t &animflags ) {
	flags = animflags;
}

/*
=====================
idAnim::GetAnimFlags
=====================
*/
const animFlags_t &idAnim::GetAnimFlags( void ) const {
	return flags;
}

/***********************************************************************

	idAnimBlend

***********************************************************************/

/*
=====================
idAnimBlend::idAnimBlend
=====================
*/
idAnimBlend::idAnimBlend( void ) {
	Reset( NULL );
}

static bool IsReanimatedClip( const idAnim *clip ) {
	const char prefix[] = "models/md5/remake_reanimated/";
	return clip && clip->MD5Anim( 0 ) && !idStr::Icmpn( clip->MD5Anim( 0 )->Name(), prefix, sizeof( prefix ) - 1 );
}

/*
=====================
idAnimBlend::Save

archives object for save game file
=====================
*/
void idAnimBlend::Save( idSaveGame *savefile ) const {
	int i;

	savefile->WriteInt( starttime );
	savefile->WriteInt( endtime );
	savefile->WriteInt( timeOffset );
	savefile->WriteFloat( rate );

	savefile->WriteInt( blendStartTime );
	savefile->WriteInt( blendDuration );
	savefile->WriteFloat( blendStartValue );
	savefile->WriteFloat( blendEndValue );

	for( i = 0; i < ANIM_MaxSyncedAnims; i++ ) {
		savefile->WriteFloat( animWeights[ i ] );
	}
	savefile->WriteShort( cycle );
	savefile->WriteShort( frame );
	// Save the stock equivalent alongside an add-on-only slot using the same short.
	// Regular animation indices stay byte-for-byte compatible with existing saves.
	int savedAnim = animNum;
	if ( IsReanimatedClip( Anim() ) && animNum < 256 ) {
		const idDict *table = gameLocal.FindEntityDefDict( "remake_reanimated_fallbacks", false );
		const int fallback = table ? table->GetInt( va( "%s/%s", modelDef->GetName(), AnimFullName() ) ) : 0;
		if ( fallback > 0 && fallback < 128 ) savedAnim = -( ( animNum << 7 ) | fallback );
	}
	savefile->WriteShort( savedAnim );
	savefile->WriteBool( allowMove );
	savefile->WriteBool( allowFrameCommands );
}

/*
=====================
idAnimBlend::Restore

unarchives object from save game file
=====================
*/
void idAnimBlend::Restore( idRestoreGame *savefile, const idDeclModelDef *modelDef, bool changedRig ) {
	int	i;

	this->modelDef = modelDef;

	savefile->ReadInt( starttime );
	savefile->ReadInt( endtime );
	savefile->ReadInt( timeOffset );
	savefile->ReadFloat( rate );

	savefile->ReadInt( blendStartTime );
	savefile->ReadInt( blendDuration );
	savefile->ReadFloat( blendStartValue );
	savefile->ReadFloat( blendEndValue );

	for( i = 0; i < ANIM_MaxSyncedAnims; i++ ) {
		savefile->ReadFloat( animWeights[ i ] );
	}
	savefile->ReadShort( cycle );
	savefile->ReadShort( frame );
	savefile->ReadShort( animNum );
	if ( animNum < 0 ) {
		const int slots = -int( animNum );
		const int preferred = slots >> 7;
		animNum = !changedRig && modelDef && modelDef->GetAnim( preferred ) ? preferred : ( slots & 127 );
	}
	if ( !modelDef ) {
		animNum = 0;
	} else if ( animNum && !modelDef->GetAnim( animNum ) ) {
		gameLocal.Warning( "Anim number %d out of range for model '%s' during restore", animNum, modelDef->GetName() );
		animNum = 0;
	}
	if ( changedRig && Anim() ) {
		if ( frame ) frame = idMath::ClampInt( 1, Anim()->NumFrames(), frame );
		else if ( cycle > 0 && rate > 0 && endtime > starttime ) {
			const float phase = idMath::ClampFloat( 0.0f, 1.0f, float( gameLocal.time - starttime ) / ( endtime - starttime ) );
			timeOffset = 0;
			starttime = gameLocal.time - idMath::Ftoi( phase * Anim()->Length() * cycle / rate );
			SetCycleCount( cycle );
		}
	}
	savefile->ReadBool( allowMove );
	savefile->ReadBool( allowFrameCommands );
}

/*
=====================
idAnimBlend::Reset
=====================
*/
void idAnimBlend::Reset( const idDeclModelDef *_modelDef ) {
	modelDef	= _modelDef;
	cycle		= 1;
	starttime	= 0;
	endtime		= 0;
	timeOffset	= 0;
	rate		= 1.0f;
	frame		= 0;
	allowMove	= true;
	allowFrameCommands = true;
	animNum		= 0;
	frameRateMultiplier = 1.0f;

	memset( animWeights, 0, sizeof( animWeights ) );

	blendStartValue = 0.0f;
	blendEndValue	= 0.0f;
	blendStartTime	= 0;
	blendDuration	= 0;
}

/*
=====================
idAnimBlend::FullName
=====================
*/
const char *idAnimBlend::AnimFullName( void ) const {
	const idAnim *anim = Anim();
	if ( !anim ) {
		return "";
	}

	return anim->FullName();
}

/*
=====================
idAnimBlend::AnimName
=====================
*/
const char *idAnimBlend::AnimName( void ) const {
	const idAnim *anim = Anim();
	if ( !anim ) {
		return "";
	}

	return anim->Name();
}

/*
=====================
idAnimBlend::NumFrames
=====================
*/
int idAnimBlend::NumFrames( void ) const {
	const idAnim *anim = Anim();
	if ( !anim ) {
		return 0;
	}

	return anim->NumFrames();
}

/*
=====================
idAnimBlend::Length
=====================
*/
int	idAnimBlend::Length( void ) const {
	const idAnim *anim = Anim();
	if ( !anim ) {
		return 0;
	}

	return anim->Length();
}

/*
=====================
idAnimBlend::GetWeight
=====================
*/
float idAnimBlend::GetWeight( int currentTime ) const {
	int		timeDelta;
	float	frac;
	float	w;

	timeDelta = currentTime - blendStartTime;
	if ( timeDelta <= 0 ) {
		w = blendStartValue;
	} else if ( timeDelta >= blendDuration ) {
		w = blendEndValue;
	} else {
		frac = ( float )timeDelta / ( float )blendDuration;
		w = blendStartValue + ( blendEndValue - blendStartValue ) * frac;
	}

	return w;
}

/*
=====================
idAnimBlend::GetFinalWeight
=====================
*/
float idAnimBlend::GetFinalWeight( void ) const {
	return blendEndValue;
}

/*
=====================
idAnimBlend::SetWeight
=====================
*/
void idAnimBlend::SetWeight( float newweight, int currentTime, int blendTime ) {
	blendStartValue = GetWeight( currentTime );
	blendEndValue = newweight;
	blendStartTime = currentTime - 1;
	blendDuration = blendTime;

	if ( !newweight ) {
		endtime = currentTime + blendTime;
	}
}

/*
=====================
idAnimBlend::NumSyncedAnims
=====================
*/
int idAnimBlend::NumSyncedAnims( void ) const {
	const idAnim *anim = Anim();
	if ( !anim ) {
		return 0;
	}

	return anim->NumAnims();
}

/*
=====================
idAnimBlend::SetSyncedAnimWeight
=====================
*/
bool idAnimBlend::SetSyncedAnimWeight( int num, float weight ) {
	const idAnim *anim = Anim();
	if ( !anim ) {
		return false;
	}

	if ( ( num < 0 ) || ( num > anim->NumAnims() ) ) {
		return false;
	}

	animWeights[ num ] = weight;
	return true;
}

/*
=====================
idAnimBlend::SetFrame
=====================
*/
void idAnimBlend::SetFrame( const idDeclModelDef *modelDef, int _animNum, int _frame, int currentTime, int blendTime ) {
	Reset( modelDef );
	if ( !modelDef ) {
		return;
	}

	const idAnim *_anim = modelDef->GetAnim( _animNum );
	if ( !_anim ) {
		return;
	}

	const idMD5Anim *md5anim = _anim->MD5Anim( 0 );
	if ( modelDef->Joints().Num() != md5anim->NumJoints() ) {
		gameLocal.Warning( "Model '%s' has different # of joints than anim '%s'", modelDef->GetModelName(), md5anim->Name() );
		return;
	}

	animNum				= _animNum;
	starttime			= currentTime;
	endtime				= -1;
	cycle				= -1;
	animWeights[ 0 ]	= 1.0f;
	frame				= _frame;

	// a frame of 0 means it's not a single frame blend, so we set it to frame + 1
	if ( frame <= 0 ) {
		frame = 1;
	} else if ( frame > _anim->NumFrames() ) {
		frame = _anim->NumFrames();
	}

	// set up blend
	blendEndValue		= 1.0f;
	blendStartTime		= currentTime - 1;
	blendDuration		= blendTime;
	blendStartValue		= 0.0f;
}

/*
=====================
idAnimBlend::CycleAnim
=====================
*/
void idAnimBlend::CycleAnim( const idDeclModelDef *modelDef, int _animNum, int currentTime, int blendTime ) {
	Reset( modelDef );
	if ( !modelDef ) {
		return;
	}

	const idAnim *_anim = modelDef->GetAnim( _animNum );
	if ( !_anim ) {
		return;
	}

	const idMD5Anim *md5anim = _anim->MD5Anim( 0 );
	if ( modelDef->Joints().Num() != md5anim->NumJoints() ) {
		gameLocal.Warning( "Model '%s' has different # of joints than anim '%s'", modelDef->GetModelName(), md5anim->Name() );
		return;
	}

	animNum				= _animNum;
	animWeights[ 0 ]	= 1.0f;
	endtime				= -1;
	cycle				= -1;

	if ( _anim->GetAnimFlags().random_cycle_start ) {
		// start the animation at a random time so that characters don't walk in sync
		starttime = currentTime - gameLocal.random.RandomFloat() * _anim->Length();
	} else {
		starttime = currentTime;
	}

	// set up blend
	blendEndValue		= 1.0f;
	blendStartTime		= currentTime - 1;
	blendDuration		= blendTime;
	blendStartValue		= 0.0f;
}

/*
=====================
idAnimBlend::PlayAnim
=====================
*/
void idAnimBlend::PlayAnim( const idDeclModelDef *modelDef, int _animNum, int currentTime, int blendTime ) {
	Reset( modelDef );
	if ( !modelDef ) {
		return;
	}

	const idAnim *_anim = modelDef->GetAnim( _animNum );
	if ( !_anim ) {
		return;
	}

	const idMD5Anim *md5anim = _anim->MD5Anim( 0 );
	if ( modelDef->Joints().Num() != md5anim->NumJoints() ) {
		gameLocal.Warning( "Model '%s' has different # of joints than anim '%s'", modelDef->GetModelName(), md5anim->Name() );
		return;
	}

	animNum				= _animNum;
	starttime			= currentTime;
	endtime				= starttime + _anim->Length();
	cycle				= 1;
	animWeights[ 0 ]	= 1.0f;

	// set up blend
	blendEndValue		= 1.0f;
	blendStartTime		= currentTime - 1;
	blendDuration		= blendTime;
	blendStartValue		= 0.0f;
}

/*
=====================
idAnimBlend::Clear
=====================
*/
void idAnimBlend::Clear( int currentTime, int clearTime ) {
	if ( !clearTime ) {
		Reset( modelDef );
	} else {
		SetWeight( 0.0f, currentTime, clearTime );
	}
}

/*
=====================
idAnimBlend::IsDone
=====================
*/
bool idAnimBlend::IsDone( int currentTime ) const {
	if ( !frame && ( endtime > 0 ) && ( currentTime >= endtime ) ) {
		return true;
	}

	if ( ( blendEndValue <= 0.0f ) && ( currentTime >= ( blendStartTime + blendDuration ) ) ) {
		return true;
	}

	return false;
}

/*
=====================
idAnimBlend::FrameHasChanged
=====================
*/
bool idAnimBlend::FrameHasChanged( int currentTime ) const {
	// if we don't have an anim, no change
	if ( !animNum ) {
		return false;
	}

	// if anim is done playing, no change
	if ( ( endtime > 0 ) && ( currentTime > endtime ) ) {
		return false;
	}

	// if our blend weight changes, we need to update
	if ( ( currentTime < ( blendStartTime + blendDuration ) && ( blendStartValue != blendEndValue ) ) ) {
		return true;
	}

	// if we're a single frame anim and this isn't the frame we started on, we don't need to update
	if ( ( frame || ( NumFrames() == 1 ) ) && ( currentTime != starttime ) ) {
		return false;
	}

	return true;
}

/*
=====================
idAnimBlend::GetCycleCount
=====================
*/
int idAnimBlend::GetCycleCount( void ) const {
	return cycle;
}

/*
=====================
idAnimBlend::SetCycleCount
=====================
*/
void idAnimBlend::SetCycleCount( int count ) {
	const idAnim *anim = Anim();

	if ( !anim ) {
		cycle = -1;
		endtime = 0;
	} else {
		cycle = count;
		if ( cycle < 0 ) {
			cycle = -1;
			endtime	= -1;
		} else if ( cycle == 0 ) {
			cycle = 1;

			// most of the time we're running at the original frame rate, so avoid the int-to-float-to-int conversion
			if ( rate == 1.0f ) {
				endtime	= starttime - timeOffset + anim->Length();
			} else if ( rate != 0.0f ) {
				endtime	= starttime - timeOffset + anim->Length() / rate;
			} else {
				endtime = -1;
			}
		} else {
			// most of the time we're running at the original frame rate, so avoid the int-to-float-to-int conversion
			if ( rate == 1.0f ) {
				endtime	= starttime - timeOffset + anim->Length() * cycle;
			} else if ( rate != 0.0f ) {
				endtime	= starttime - timeOffset + ( anim->Length() * cycle ) / rate;
			} else {
				endtime = -1;
			}
		}
	}
}

/*
=====================
idAnimBlend::SetPlaybackRate
=====================
*/
void idAnimBlend::SetPlaybackRate( int currentTime, float newRate ) {
	int animTime;

	if ( rate == newRate ) {
		return;
	}

	animTime = AnimTime( currentTime );
	if ( newRate == 1.0f ) {
		timeOffset = animTime - ( currentTime - starttime );
	} else {
		timeOffset = animTime - ( currentTime - starttime ) * newRate;
	}

	rate = newRate;

	// update the anim endtime
	SetCycleCount( cycle );
}

/*
=====================
idAnimBlend::GetPlaybackRate
=====================
*/
void idAnimBlend::SetPlaybackTiming( float newRate, int offset ) {
	if ( rate != newRate || timeOffset != offset ) {
		rate = newRate;
		timeOffset = offset;
		SetCycleCount( cycle );
	}
}

float idAnimBlend::GetPlaybackRate( void ) const {
	return rate;
}

/*
=====================
idAnimBlend::SetStartTime
=====================
*/
void idAnimBlend::SetStartTime( int _startTime ) {
	starttime = _startTime;

	// update the anim endtime
	SetCycleCount( cycle );
}

/*
=====================
idAnimBlend::GetStartTime
=====================
*/
int idAnimBlend::GetStartTime( void ) const {
	if ( !animNum ) {
		return 0;
	}

	return starttime;
}

/*
=====================
idAnimBlend::GetEndTime
=====================
*/
int idAnimBlend::GetEndTime( void ) const {
	if ( !animNum ) {
		return 0;
	}

	return endtime;
}

/*
=====================
idAnimBlend::PlayLength
=====================
*/
int idAnimBlend::PlayLength( void ) const {
	if ( !animNum ) {
		return 0;
	}

	if ( endtime < 0 ) {
		return -1;
	}

	return endtime - starttime + timeOffset;
}

/*
=====================
idAnimBlend::AllowMovement
=====================
*/
void idAnimBlend::AllowMovement( bool allow ) {
	allowMove = allow;
}

/*
=====================
idAnimBlend::AllowFrameCommands
=====================
*/
void idAnimBlend::AllowFrameCommands( bool allow ) {
	allowFrameCommands = allow;
}


/*
=====================
idAnimBlend::Anim
=====================
*/
const idAnim *idAnimBlend::Anim( void ) const {
	if ( !modelDef ) {
		return NULL;
	}

	const idAnim *anim = modelDef->GetAnim( animNum );
	return anim;
}

/*
=====================
idAnimBlend::AnimNum
=====================
*/
int idAnimBlend::AnimNum( void ) const {
	return animNum;
}

/*
=====================
idAnimBlend::AnimTime
=====================
*/
int idAnimBlend::AnimTime( int currentTime ) const {
	int time;
	int length;
	const idAnim *anim = Anim();

	if ( anim ) {
		if ( frame ) {
			return FRAME2MS( frame - 1 );
		}

		// most of the time we're running at the original frame rate, so avoid the int-to-float-to-int conversion
		if ( rate == 1.0f ) {
			time = currentTime - starttime + timeOffset;
		} else {
			time = static_cast<int>( ( currentTime - starttime ) * rate ) + timeOffset;
		}

		// given enough time, we can easily wrap time around in our frame calculations, so
		// keep cycling animations' time within the length of the anim.
		length = anim->Length();
		if ( ( cycle < 0 ) && ( length > 0 ) ) {
			time %= length;

			// time will wrap after 24 days (oh no!), resulting in negative results for the %.
			// adding the length gives us the proper result.
			if ( time < 0 ) {
				time += length;
			}
		}
		return time;
	} else {
		return 0;
	}
}

/*
=====================
idAnimBlend::GetFrameNumber
=====================
*/
int idAnimBlend::GetFrameNumber( int currentTime ) const {
	const idMD5Anim	*md5anim;
	frameBlend_t	frameinfo;
	int				animTime;

	const idAnim *anim = Anim();
	if ( !anim ) {
		return 1;
	}

	if ( frame ) {
		return frame;
	}

	md5anim = anim->MD5Anim( 0 );
	animTime = AnimTime( currentTime );
	md5anim->ConvertTimeToFrame(animTime, cycle, frameinfo, frameRateMultiplier);

	return frameinfo.frame1 + 1;
}

/*
=====================
idAnimBlend::CallFrameCommands
=====================
*/
void idAnimBlend::CallFrameCommands( idEntity *ent, int fromtime, int totime ) const {
	const idMD5Anim	*md5anim;
	frameBlend_t	frame1;
	frameBlend_t	frame2;
	int				fromFrameTime;
	int				toFrameTime;

	if ( !allowFrameCommands || !ent || frame || ( ( endtime > 0 ) && ( fromtime > endtime ) ) ) {
		return;
	}

	const idAnim *anim = Anim();
	if ( !anim || !anim->HasFrameCommands() ) {
		return;
	}

	if ( totime <= starttime ) {
		// don't play until next frame or we'll play commands twice.
		// this happens on the player sometimes.
		return;
	}

	fromFrameTime	= AnimTime( fromtime );
	toFrameTime		= AnimTime( totime );
	if ( toFrameTime < fromFrameTime ) {
		toFrameTime += anim->Length();
	}

	md5anim = anim->MD5Anim( 0 );
	md5anim->ConvertTimeToFrame( fromFrameTime, cycle, frame1, frameRateMultiplier);
	md5anim->ConvertTimeToFrame( toFrameTime, cycle, frame2, frameRateMultiplier);

	if ( fromFrameTime <= 0 ) {
		// make sure first frame is called
		anim->CallFrameCommands( ent, -1, frame2.frame1 );
	} else {
		anim->CallFrameCommands( ent, frame1.frame1, frame2.frame1 );
	}
}

/*
=====================
idAnimBlend::BlendAnim
=====================
*/
bool idAnimBlend::BlendAnim( int currentTime, int channel, int numJoints, idJointQuat *blendFrame, float &blendWeight, bool removeOriginOffset, bool overrideBlend, bool printInfo ) const {
	int				i;
	float			lerp;
	float			mixWeight;
	const idMD5Anim	*md5anim;
	idJointQuat		*ptr;
	frameBlend_t	frametime;
	idJointQuat		*jointFrame;
	idJointQuat		*mixFrame;
	int				numAnims;
	int				time;

	const idAnim *anim = Anim();
	if ( !anim ) {
		return false;
	}

	float weight = GetWeight( currentTime );
	if ( blendWeight > 0.0f ) {
		if ( ( endtime >= 0 ) && ( currentTime >= endtime ) ) {
			return false;
		}
		if ( !weight ) {
			return false;
		}
		if ( overrideBlend ) {
			blendWeight = 1.0f - weight;
		}
	}

	if ( ( channel == ANIMCHANNEL_ALL ) && !blendWeight ) {
		// we don't need a temporary buffer, so just store it directly in the blend frame
		jointFrame = blendFrame;
	} else {
		// allocate a temporary buffer to copy the joints from
		jointFrame = ( idJointQuat * )_alloca16( numJoints * sizeof( *jointFrame ) );
	}

	time = AnimTime( currentTime );

	numAnims = anim->NumAnims();
	if ( numAnims == 1 ) {
		md5anim = anim->MD5Anim( 0 );
		if ( frame ) {
			md5anim->GetSingleFrame( frame - 1, jointFrame, modelDef->GetChannelJoints( channel ), modelDef->NumJointsOnChannel( channel ) );
		} else {
			md5anim->ConvertTimeToFrame( time, cycle, frametime, frameRateMultiplier);
			md5anim->GetInterpolatedFrame( frametime, jointFrame, modelDef->GetChannelJoints( channel ), modelDef->NumJointsOnChannel( channel ) );
		}
	} else {
		//
		// need to mix the multipoint anim together first
		//
		// allocate a temporary buffer to copy the joints to
		mixFrame = ( idJointQuat * )_alloca16( numJoints * sizeof( *jointFrame ) );

		if ( !frame ) {
			anim->MD5Anim( 0 )->ConvertTimeToFrame( time, cycle, frametime, frameRateMultiplier);
		}

		ptr = jointFrame;
		mixWeight = 0.0f;
		for( i = 0; i < numAnims; i++ ) {
			if ( animWeights[ i ] > 0.0f ) {
				mixWeight += animWeights[ i ];
				lerp = animWeights[ i ] / mixWeight;
				md5anim = anim->MD5Anim( i );
				if ( frame ) {
					md5anim->GetSingleFrame( frame - 1, ptr, modelDef->GetChannelJoints( channel ), modelDef->NumJointsOnChannel( channel ) );
				} else {
					md5anim->GetInterpolatedFrame( frametime, ptr, modelDef->GetChannelJoints( channel ), modelDef->NumJointsOnChannel( channel ) );
				}

				// only blend after the first anim is mixed in
				if ( ptr != jointFrame ) {
					SIMDProcessor->BlendJoints( jointFrame, ptr, lerp, modelDef->GetChannelJoints( channel ), modelDef->NumJointsOnChannel( channel ) );
				}

				ptr = mixFrame;
			}
		}

		if ( !mixWeight ) {
			return false;
		}
	}

	if ( removeOriginOffset ) {
		if ( allowMove ) {
#ifdef VELOCITY_MOVE
			jointFrame[ 0 ].t.x = 0.0f;
#else
			jointFrame[ 0 ].t.Zero();
#endif
		}

		if ( anim->GetAnimFlags().anim_turn ) {
			jointFrame[ 0 ].q.Set( -0.70710677f, 0.0f, 0.0f, 0.70710677f );
		}
	}

	if ( !blendWeight ) {
		blendWeight = weight;
		if ( channel != ANIMCHANNEL_ALL ) {
			const int *index = modelDef->GetChannelJoints( channel );
			const int num = modelDef->NumJointsOnChannel( channel );
			for( i = 0; i < num; i++ ) {
				int j = index[i];
				blendFrame[j].t = jointFrame[j].t;
				blendFrame[j].q = jointFrame[j].q;
			}
		}
	} else {
		blendWeight += weight;
		lerp = weight / blendWeight;
		SIMDProcessor->BlendJoints( blendFrame, jointFrame, lerp, modelDef->GetChannelJoints( channel ), modelDef->NumJointsOnChannel( channel ) );
	}

	if ( printInfo ) {
		if ( frame ) {
			gameLocal.Printf( "  %s: '%s', %d, %.2f%%\n", channelNames[ channel ], anim->FullName(), frame, weight * 100.0f );
		} else {
			gameLocal.Printf( "  %s: '%s', %.3f, %.2f%%\n", channelNames[ channel ], anim->FullName(), ( float )frametime.frame1 + frametime.backlerp, weight * 100.0f );
		}
	}

	return true;
}

/*
=====================
idAnimBlend::BlendOrigin
=====================
*/
void idAnimBlend::BlendOrigin( int currentTime, idVec3 &blendPos, float &blendWeight, bool removeOriginOffset ) const {
	float	lerp;
	idVec3	animpos;
	idVec3	pos;
	int		time;
	int		num;
	int		i;

	if ( frame || ( ( endtime > 0 ) && ( currentTime > endtime ) ) ) {
		return;
	}

	const idAnim *anim = Anim();
	if ( !anim ) {
		return;
	}

	if ( allowMove && removeOriginOffset ) {
		return;
	}

	float weight = GetWeight( currentTime );
	if ( !weight ) {
		return;
	}

	time = AnimTime( currentTime );

	pos.Zero();
	num = anim->NumAnims();
	for( i = 0; i < num; i++ ) {
		anim->GetOrigin( animpos, i, time, cycle );
		pos += animpos * animWeights[ i ];
	}

	if ( !blendWeight ) {
		blendPos = pos;
		blendWeight = weight;
	} else {
		lerp = weight / ( blendWeight + weight );
		blendPos += lerp * ( pos - blendPos );
		blendWeight += weight;
	}
}

// Loop times are reduced modulo the clip length. On a backward cycle the
// earlier sample wraps, so adding a whole stride to the later sample would
// push the actor forward when this clip fades into the next animation.
static void UnwrapMovementTimes( int &from, int &to, int length, float rate ) {
	if ( rate < 0.0f && to > from ) {
		from += length;
	} else if ( rate >= 0.0f && to < from ) {
		to += length;
	}
}

/*
=====================
idAnimBlend::BlendDelta
=====================
*/
void idAnimBlend::BlendDelta( int fromtime, int totime, idVec3 &blendDelta, float &blendWeight ) const {
	idVec3	pos1;
	idVec3	pos2;
	idVec3	animpos;
	idVec3	delta;
	int		time1;
	int		time2;
	float	lerp;
	int		num;
	int		i;

	if ( frame || !allowMove || ( ( endtime > 0 ) && ( fromtime > endtime ) ) ) {
		return;
	}

	const idAnim *anim = Anim();
	if ( !anim ) {
		return;
	}

	float weight = GetWeight( totime );
	if ( !weight ) {
		return;
	}

	time1 = AnimTime( fromtime );
	time2 = AnimTime( totime );
	if ( cycle < 0 ) UnwrapMovementTimes( time1, time2, anim->Length(), rate );

	num = anim->NumAnims();

	pos1.Zero();
	pos2.Zero();
	for( i = 0; i < num; i++ ) {
		anim->GetOrigin( animpos, i, time1, cycle );
		pos1 += animpos * animWeights[ i ];

		anim->GetOrigin( animpos, i, time2, cycle );
		pos2 += animpos * animWeights[ i ];
	}

	delta = pos2 - pos1;
	if ( !blendWeight ) {
		blendDelta = delta;
		blendWeight = weight;
	} else {
		lerp = weight / ( blendWeight + weight );
		blendDelta += lerp * ( delta - blendDelta );
		blendWeight += weight;
	}
}

/*
=====================
idAnimBlend::BlendDeltaRotation
=====================
*/
void idAnimBlend::BlendDeltaRotation( int fromtime, int totime, idQuat &blendDelta, float &blendWeight ) const {
	idQuat	q1;
	idQuat	q2;
	idQuat	q3;
	int		time1;
	int		time2;
	float	lerp;
	float	mixWeight;
	int		num;
	int		i;

	if ( frame || !allowMove || ( ( endtime > 0 ) && ( fromtime > endtime ) ) ) {
		return;
	}

	const idAnim *anim = Anim();
	if ( !anim || !anim->GetAnimFlags().anim_turn ) {
		return;
	}

	float weight = GetWeight( totime );
	if ( !weight ) {
		return;
	}

	time1 = AnimTime( fromtime );
	time2 = AnimTime( totime );
	if ( cycle < 0 ) UnwrapMovementTimes( time1, time2, anim->Length(), rate );

	q1.Set( 0.0f, 0.0f, 0.0f, 1.0f );
	q2.Set( 0.0f, 0.0f, 0.0f, 1.0f );

	mixWeight = 0.0f;
	num = anim->NumAnims();
	for( i = 0; i < num; i++ ) {
		if ( animWeights[ i ] > 0.0f ) {
			mixWeight += animWeights[ i ];
			if ( animWeights[ i ] == mixWeight ) {
				anim->GetOriginRotation( q1, i, time1, cycle );
				anim->GetOriginRotation( q2, i, time2, cycle );
			} else {
				lerp = animWeights[ i ] / mixWeight;
				anim->GetOriginRotation( q3, i, time1, cycle );
				q1.Slerp( q1, q3, lerp );

				anim->GetOriginRotation( q3, i, time2, cycle );
				q2.Slerp( q1, q3, lerp );
			}
		}
	}

	q3 = q1.Inverse() * q2;
	if ( !blendWeight ) {
		blendDelta = q3;
		blendWeight = weight;
	} else {
		lerp = weight / ( blendWeight + weight );
		blendDelta.Slerp( blendDelta, q3, lerp );
		blendWeight += weight;
	}
}

/*
=====================
idAnimBlend::AddBounds
=====================
*/
bool idAnimBlend::AddBounds( int currentTime, idBounds &bounds, bool removeOriginOffset ) const {
	int			i;
	int			num;
	idBounds	b;
	int			time;
	idVec3		pos;
	bool		addorigin;

	if ( ( endtime > 0 ) && ( currentTime > endtime ) ) {
		return false;
	}

	const idAnim *anim = Anim();
	if ( !anim ) {
		return false;
	}

	float weight = GetWeight( currentTime );
	if ( !weight ) {
		return false;
	}

	time = AnimTime( currentTime );
	num = anim->NumAnims();

	addorigin = !allowMove || !removeOriginOffset;
	for( i = 0; i < num; i++ ) {
		if ( anim->GetBounds( b, i, time, cycle ) ) {
			if ( addorigin ) {
				anim->GetOrigin( pos, i, time, cycle );
				b.TranslateSelf( pos );
			}
			bounds.AddBounds( b );
		}
	}

	return true;
}

/***********************************************************************

	idDeclModelDef

***********************************************************************/

/*
=====================
idDeclModelDef::idDeclModelDef
=====================
*/
idDeclModelDef::idDeclModelDef() {
	modelHandle	= NULL;
	skin		= NULL;
	offset.Zero();
	for ( int i = 0; i < ANIM_NumAnimChannels; i++ ) {
		channelJoints[i].Clear();
	}
}

/*
=====================
idDeclModelDef::~idDeclModelDef
=====================
*/
idDeclModelDef::~idDeclModelDef() {
	FreeData();
}

/*
=================
idDeclModelDef::Size
=================
*/
size_t idDeclModelDef::Size( void ) const {
	return sizeof( idDeclModelDef );
}

/*
=====================
idDeclModelDef::CopyDecl
=====================
*/
void idDeclModelDef::CopyDecl( const idDeclModelDef *decl ) {
	int i;

	FreeData();

	offset = decl->offset;
	boundsPadding = decl->boundsPadding;
	modelHandle = decl->modelHandle;
	skin = decl->skin;

	anims.SetNum( decl->anims.Num() );
	for( i = 0; i < anims.Num(); i++ ) {
		anims[ i ] = new idAnim( this, decl->anims[ i ] );
	}

	joints.SetNum( decl->joints.Num() );
	memcpy( joints.Ptr(), decl->joints.Ptr(), decl->joints.Num() * sizeof( joints[0] ) );
	jointParents.SetNum( decl->jointParents.Num() );
	memcpy( jointParents.Ptr(), decl->jointParents.Ptr(), decl->jointParents.Num() * sizeof( jointParents[0] ) );
	for ( i = 0; i < ANIM_NumAnimChannels; i++ ) {
		channelJoints[i] = decl->channelJoints[i];
	}
}

/*
=====================
idDeclModelDef::FreeData
=====================
*/
void idDeclModelDef::FreeData( void ) {
	anims.DeleteContents( true );
	joints.Clear();
	jointParents.Clear();
	modelHandle	= NULL;
	skin = NULL;
	offset.Zero();
	boundsPadding = 0.0f;
	for ( int i = 0; i < ANIM_NumAnimChannels; i++ ) {
		channelJoints[i].Clear();
	}
}

/*
================
idDeclModelDef::DefaultDefinition
================
*/
const char *idDeclModelDef::DefaultDefinition( void ) const {
	return "{ }";
}

/*
====================
idDeclModelDef::FindJoint
====================
*/
const jointInfo_t *idDeclModelDef::FindJoint( const char *name ) const {
	int					i;
	const idMD5Joint	*joint;

	if ( !modelHandle ) {
		return NULL;
	}

	joint = modelHandle->GetJoints();
	for( i = 0; i < joints.Num(); i++, joint++ ) {
		if ( !joint->name.Icmp( name ) ) {
			return &joints[ i ];
		}
	}

	return NULL;
}

/*
=====================
idDeclModelDef::ModelHandle
=====================
*/
idRenderModel *idDeclModelDef::ModelHandle( void ) const {
	return ( idRenderModel * )modelHandle;
}

/*
=====================
idDeclModelDef::GetJointList
=====================
*/
void idDeclModelDef::GetJointList( const char *jointnames, idList<jointHandle_t> &jointList ) const {
	const char			*pos;
	idStr				jointname;
	const jointInfo_t	*joint;
	const jointInfo_t	*child;
	int					i;
	int					num;
	bool				getChildren;
	bool				subtract;

	if ( !modelHandle ) {
		return;
	}

	jointList.Clear();

	num = modelHandle->NumJoints();

	// scan through list of joints and add each to the joint list
	pos = jointnames;
	while( *pos ) {
		// skip over whitespace
		while( ( *pos != 0 ) && isspace( *pos ) ) {
			pos++;
		}

		if ( !*pos ) {
			// no more names
			break;
		}

		// copy joint name
		jointname = "";

		if ( *pos == '-' ) {
			subtract = true;
			pos++;
		} else {
			subtract = false;
		}

		if ( *pos == '*' ) {
			getChildren = true;
			pos++;
		} else {
			getChildren = false;
		}

		while( ( *pos != 0 ) && !isspace( *pos ) ) {
			jointname += *pos;
			pos++;
		}

		joint = FindJoint( jointname );
		if ( !joint ) {
			gameLocal.Warning( "Unknown joint '%s' in '%s' for model '%s'", jointname.c_str(), jointnames, GetName() );
			continue;
		}

		if ( !subtract ) {
			jointList.AddUnique( joint->num );
		} else {
			jointList.Remove( joint->num );
		}

		if ( getChildren ) {
			// include all joint's children
			child = joint + 1;
			for( i = joint->num + 1; i < num; i++, child++ ) {
				// all children of the joint should follow it in the list.
				// once we reach a joint without a parent or with a parent
				// who is earlier in the list than the specified joint, then
				// we've gone through all it's children.
				if ( child->parentNum < joint->num ) {
					break;
				}

				if ( !subtract ) {
					jointList.AddUnique( child->num );
				} else {
					jointList.Remove( child->num );
				}
			}
		}
	}
}

/*
=====================
idDeclModelDef::Touch
=====================
*/
void idDeclModelDef::Touch( void ) const {
	if ( modelHandle ) {
		renderModelManager->FindModel( modelHandle->Name() );
	}
}

/*
=====================
idDeclModelDef::GetDefaultSkin
=====================
*/
const idDeclSkin *idDeclModelDef::GetDefaultSkin( void ) const {
	return skin;
}

/*
=====================
idDeclModelDef::GetDefaultPose
=====================
*/
const idJointQuat *idDeclModelDef::GetDefaultPose( void ) const {
	return modelHandle->GetDefaultPose();
}

/*
=====================
idDeclModelDef::SetupJoints
=====================
*/
void idDeclModelDef::SetupJoints( int *numJoints, idJointMat **jointList, idBounds &frameBounds, bool removeOriginOffset ) const {
	int					num;
	const idJointQuat	*pose;
	idJointMat			*list;

	if ( !modelHandle || modelHandle->IsDefaultModel() ) {
		Mem_Free16( (*jointList) );
		(*jointList) = NULL;
		frameBounds.Clear();
		return;
	}

	// get the number of joints
	num = modelHandle->NumJoints();

	if ( !num ) {
		gameLocal.Error( "model '%s' has no joints", modelHandle->Name() );
	}

	// set up initial pose for model (with no pose, model is just a jumbled mess)
	list = (idJointMat *) Mem_Alloc16( num * sizeof( list[0] ) );
	pose = GetDefaultPose();

	// convert the joint quaternions to joint matrices
	SIMDProcessor->ConvertJointQuatsToJointMats( list, pose, joints.Num() );

	// check if we offset the model by the origin joint
	if ( removeOriginOffset ) {
#ifdef VELOCITY_MOVE
		list[ 0 ].SetTranslation( idVec3( offset.x, offset.y + pose[0].t.y, offset.z + pose[0].t.z ) );
#else
		list[ 0 ].SetTranslation( offset );
#endif
	} else {
		list[ 0 ].SetTranslation( pose[0].t + offset );
	}

	// transform the joint hierarchy
	SIMDProcessor->TransformJoints( list, jointParents.Ptr(), 1, joints.Num() - 1 );

	*numJoints = num;
	*jointList = list;

	// get the bounds of the default pose
	frameBounds = modelHandle->Bounds( NULL );
}

/*
=====================
idDeclModelDef::ParseAnim
=====================
*/
bool idDeclModelDef::ParseAnim( idLexer &src, int numDefaultAnims ) {
	int				i;
	int				len;
	idAnim			*anim;
	const idMD5Anim	*md5anims[ ANIM_MaxSyncedAnims ];
	const idMD5Anim	*md5anim;
	idStr			alias;
	idToken			realname;
	idToken			token;
	int				numAnims;
	animFlags_t		flags;

	numAnims = 0;
	memset( md5anims, 0, sizeof( md5anims ) );

	if( !src.ReadToken( &realname ) ) {
		src.Warning( "Unexpected end of file" );
		MakeDefault();
		return false;
	}
	alias = realname;

	for( i = 0; i < anims.Num(); i++ ) {
		if ( !strcmp( anims[ i ]->FullName(), realname ) ) {
			break;
		}
	}

	if ( ( i < anims.Num() ) && ( i >= numDefaultAnims ) ) {
		src.Warning( "Duplicate anim '%s'", realname.c_str() );
		MakeDefault();
		return false;
	}

	if ( i < numDefaultAnims ) {
		anim = anims[ i ];
	} else {
		// create the alias associated with this animation
		anim = new idAnim();
		anims.Append( anim );
	}

	// random anims end with a number.  find the numeric suffix of the animation.
	len = alias.Length();
	for( i = len - 1; i > 0; i-- ) {
		if ( !isdigit( alias[ i ] ) ) {
			break;
		}
	}

	// check for zero length name, or a purely numeric name
	if ( i <= 0 ) {
		src.Warning( "Invalid animation name '%s'", alias.c_str() );
		MakeDefault();
		return false;
	}

	// remove the numeric suffix
	alias.CapLength( i + 1 );

	// parse the anims from the string
	do {
		if( !src.ReadToken( &token ) ) {
			src.Warning( "Unexpected end of file" );
			MakeDefault();
			return false;
		}

		// lookup the animation
		md5anim = animationLib.GetAnim( token );
		if ( !md5anim ) {
			src.Warning( "Couldn't load anim '%s'", token.c_str() );
			MakeDefault();
			return false;
		}

		md5anim->CheckModelHierarchy( modelHandle );

		if ( numAnims > 0 ) {
			// make sure it's the same length as the other anims
			if ( md5anim->Length() != md5anims[ 0 ]->Length() ) {
				src.Warning( "Anim '%s' does not match length of anim '%s'", md5anim->Name(), md5anims[ 0 ]->Name() );
				MakeDefault();
				return false;
			}
		}

		if ( numAnims >= ANIM_MaxSyncedAnims ) {
			src.Warning( "Exceeded max synced anims (%d)", ANIM_MaxSyncedAnims );
			MakeDefault();
			return false;
		}

		// add it to our list
		md5anims[ numAnims ] = md5anim;
		numAnims++;
	} while ( src.CheckTokenString( "," ) );

	if ( !numAnims ) {
		src.Warning( "No animation specified" );
		MakeDefault();
		return false;
	}

	anim->SetAnim( this, realname, alias, numAnims, md5anims );
	memset( &flags, 0, sizeof( flags ) );

	// parse any frame commands or animflags
	if ( src.CheckTokenString( "{" ) ) {
		while( 1 ) {
			if( !src.ReadToken( &token ) ) {
				src.Warning( "Unexpected end of file" );
				MakeDefault();
				return false;
			}
			if ( token == "}" ) {
				break;
			}else if ( token == "prevent_idle_override" ) {
				flags.prevent_idle_override = true;
			} else if ( token == "random_cycle_start" ) {
				flags.random_cycle_start = true;
			} else if ( token == "ai_no_turn" ) {
				flags.ai_no_turn = true;
			} else if ( token == "anim_turn" ) {
				flags.anim_turn = true;
			} else if ( token == "frame" ) {
				// create a frame command
				int			framenum;
				const char	*err;

				// make sure we don't have any line breaks while reading the frame command so the error line # will be correct
				if ( !src.ReadTokenOnLine( &token ) ) {
					src.Warning( "Missing frame # after 'frame'" );
					MakeDefault();
					return false;
				}
				if ( token.type == TT_PUNCTUATION && token == "-" ) {
					src.Warning( "Invalid frame # after 'frame'" );
					MakeDefault();
					return false;
				} else if ( token.type != TT_NUMBER || token.subtype == TT_FLOAT ) {
					src.Error( "expected integer value, found '%s'", token.c_str() );
				}

				// get the frame number
				framenum = token.GetIntValue();

				// put the command on the specified frame of the animation
				err = anim->AddFrameCommand( this, framenum, src, NULL );
				if ( err ) {
					src.Warning( "%s", err );
					MakeDefault();
					return false;
				}
			} else {
				src.Warning( "Unknown command '%s'", token.c_str() );
				MakeDefault();
				return false;
			}
		}
	}

	// set the flags
	anim->SetAnimFlags( flags );
	return true;
}

/*
================
idDeclModelDef::Parse
================
*/
bool idDeclModelDef::Parse( const char *text, const int textLength ) {
	int					i;
	int					num;
	idStr				filename;
	idStr				extension;
	const idMD5Joint	*md5joint;
	const idMD5Joint	*md5joints;
	idLexer				src;
	idToken				token;
	idToken				token2;
	idStr				jointnames;
	int					channel;
	jointHandle_t		jointnum;
	idList<jointHandle_t> jointList;
	int					numDefaultAnims;

	src.LoadMemory( text, textLength, GetFileName(), GetLineNum() );
	src.SetFlags( DECL_LEXER_FLAGS );
	src.SkipUntilString( "{" );

	numDefaultAnims = 0;
	while( 1 ) {
		if ( !src.ReadToken( &token ) ) {
			break;
		}

		if ( !token.Icmp( "}" ) ) {
			break;
		}

		if ( token == "inherit" ) {
			if( !src.ReadToken( &token2 ) ) {
				src.Warning( "Unexpected end of file" );
				MakeDefault();
				return false;
			}

			const idDeclModelDef *copy = static_cast<const idDeclModelDef *>( declManager->FindType( DECL_MODELDEF, token2, false ) );
			if ( !copy ) {
				common->Warning( "Unknown model definition '%s'", token2.c_str() );
			} else if ( copy->GetState() == DS_DEFAULTED ) {
				common->Warning( "inherited model definition '%s' defaulted", token2.c_str() );
				MakeDefault();
				return false;
			} else {
				CopyDecl( copy );
				numDefaultAnims = anims.Num();
			}
		} else if ( token == "skin" ) {
			if( !src.ReadToken( &token2 ) ) {
				src.Warning( "Unexpected end of file" );
				MakeDefault();
				return false;
			}
			skin = declManager->FindSkin( token2 );
			if ( !skin ) {
				src.Warning( "Skin '%s' not found", token2.c_str() );
				MakeDefault();
				return false;
			}
		} else if ( token == "mesh" ) {
			if( !src.ReadToken( &token2 ) ) {
				src.Warning( "Unexpected end of file" );
				MakeDefault();
				return false;
			}
			filename = token2;
			filename.ExtractFileExtension( extension );
			if ( extension != MD5_MESH_EXT ) {
				src.Warning( "Invalid model for MD5 mesh" );
				MakeDefault();
				return false;
			}
			modelHandle = renderModelManager->FindModel( filename );
			if ( !modelHandle ) {
				src.Warning( "Model '%s' not found", filename.c_str() );
				MakeDefault();
				return false;
			}

			if ( modelHandle->IsDefaultModel() ) {
				src.Warning( "Model '%s' defaulted", filename.c_str() );
				MakeDefault();
				return false;
			}

			// get the number of joints
			num = modelHandle->NumJoints();
			if ( !num ) {
				src.Warning( "Model '%s' has no joints", filename.c_str() );
			}

			// set up the joint hierarchy
			joints.SetGranularity( 1 );
			joints.SetNum( num );
			jointParents.SetNum( num );
			channelJoints[0].SetNum( num );
			md5joints = modelHandle->GetJoints();
			md5joint = md5joints;
			for( i = 0; i < num; i++, md5joint++ ) {
				joints[i].channel = ANIMCHANNEL_ALL;
				joints[i].num = static_cast<jointHandle_t>( i );
				if ( md5joint->parent ) {
					joints[i].parentNum = static_cast<jointHandle_t>( md5joint->parent - md5joints );
				} else {
					joints[i].parentNum = INVALID_JOINT;
				}
				jointParents[i] = joints[i].parentNum;
				channelJoints[0][i] = i;
			}
		} else if ( token == "remove" ) {
			// removes any anims whos name matches
			if( !src.ReadToken( &token2 ) ) {
				src.Warning( "Unexpected end of file" );
				MakeDefault();
				return false;
			}
			num = 0;
			for( i = 0; i < anims.Num(); i++ ) {
				if ( ( token2 == anims[ i ]->Name() ) || ( token2 == anims[ i ]->FullName() ) ) {
					delete anims[ i ];
					anims.RemoveIndex( i );
					if ( i >= numDefaultAnims ) {
						src.Warning( "Anim '%s' was not inherited.  Anim should be removed from the model def.", token2.c_str() );
						MakeDefault();
						return false;
					}
					i--;
					numDefaultAnims--;
					num++;
					continue;
				}
			}
			if ( !num ) {
				src.Warning( "Couldn't find anim '%s' to remove", token2.c_str() );
				MakeDefault();
				return false;
			}
		} else if ( token == "anim" ) {
			if ( !modelHandle ) {
				src.Warning( "Must specify mesh before defining anims" );
				MakeDefault();
				return false;
			}
			if ( !ParseAnim( src, numDefaultAnims ) ) {
				MakeDefault();
				return false;
			}
		} else if ( token == "boundsPadding" ) {
			boundsPadding = Max( 0.0f, src.ParseFloat() );
		} else if ( token == "offset" ) {
			if ( !src.Parse1DMatrix( 3, offset.ToFloatPtr() ) ) {
				src.Warning( "Expected vector following 'offset'" );
				MakeDefault();
				return false;
			}
		} else if ( token == "channel" ) {
			if ( !modelHandle ) {
				src.Warning( "Must specify mesh before defining channels" );
				MakeDefault();
				return false;
			}

			// set the channel for a group of joints
			if( !src.ReadToken( &token2 ) ) {
				src.Warning( "Unexpected end of file" );
				MakeDefault();
				return false;
			}
			if ( !src.CheckTokenString( "(" ) ) {
				src.Warning( "Expected { after '%s'\n", token2.c_str() );
				MakeDefault();
				return false;
			}

			for( i = ANIMCHANNEL_ALL + 1; i < ANIM_NumAnimChannels; i++ ) {
				if ( !idStr::Icmp( channelNames[ i ], token2 ) ) {
					break;
				}
			}

			if ( i >= ANIM_NumAnimChannels ) {
				src.Warning( "Unknown channel '%s'", token2.c_str() );
				MakeDefault();
				return false;
			}

			channel = i;
			jointnames = "";

			while( !src.CheckTokenString( ")" ) ) {
				if( !src.ReadToken( &token2 ) ) {
					src.Warning( "Unexpected end of file" );
					MakeDefault();
					return false;
				}
				jointnames += token2;
				if ( ( token2 != "*" ) && ( token2 != "-" ) ) {
					jointnames += " ";
				}
			}

			GetJointList( jointnames, jointList );

			channelJoints[ channel ].SetNum( jointList.Num() );
			for( num = i = 0; i < jointList.Num(); i++ ) {
				jointnum = jointList[ i ];
				if ( joints[ jointnum ].channel != ANIMCHANNEL_ALL ) {
					src.Warning( "Joint '%s' assigned to multiple channels", modelHandle->GetJointName( jointnum ) );
					continue;
				}
				joints[ jointnum ].channel = channel;
				channelJoints[ channel ][ num++ ] = jointnum;
			}
			channelJoints[ channel ].SetNum( num );
		} else {
			src.Warning( "unknown token '%s'", token.c_str() );
			MakeDefault();
			return false;
		}
	}

	// Saves store numeric animation slots. A derived zombie may append its own
	// scripted clips after inheriting the five extra locomotion clips.
	const int crawlStart = numDefaultAnims - 5;
	if ( crawlStart >= 0 && numDefaultAnims < anims.Num() &&
	     !idStr::Icmp( anims[crawlStart]->FullName(), "range_fall_left" ) &&
	     !idStr::Icmp( anims[numDefaultAnims-1]->FullName(), "range_rest" ) ) {
		std::rotate( anims.Ptr()+crawlStart, anims.Ptr()+numDefaultAnims, anims.Ptr()+anims.Num() );
	}

	// shrink the anim list down to save space
	anims.SetGranularity( 1 );
	anims.SetNum( anims.Num() );

	return true;
}

/*
=====================
idDeclModelDef::HasAnim
=====================
*/
bool idDeclModelDef::HasAnim( const char *name ) const {
	int	i;

	// find any animations with same name
	for( i = 0; i < anims.Num(); i++ ) {
		if ( !strcmp( anims[ i ]->Name(), name ) ) {
			return true;
		}
	}

	return false;
}

/*
=====================
idDeclModelDef::NumAnims
=====================
*/
int idDeclModelDef::NumAnims( void ) const {
	return anims.Num() + 1;
}

/*
=====================
idDeclModelDef::GetSpecificAnim

Gets the exact anim for the name, without randomization.
=====================
*/
int idDeclModelDef::GetSpecificAnim( const char *name ) const {
	int	i;

	// find a specific animation
	for( i = 0; i < anims.Num(); i++ ) {
		if ( !strcmp( anims[ i ]->FullName(), name ) ) {
			return i + 1;
		}
	}

	// didn't find it
	return 0;
}

/*
=====================
idDeclModelDef::GetAnim
=====================
*/
const idAnim *idDeclModelDef::GetAnim( int index ) const {
	if ( ( index < 1 ) || ( index > anims.Num() ) ) {
		return NULL;
	}

	return anims[ index - 1 ];
}

/*
=====================
idDeclModelDef::GetAnim
=====================
*/
int idDeclModelDef::GetAnim( const char *name ) const {
	int				i;
	int				which;
	const int		MAX_ANIMS = 64;
	int				animList[ MAX_ANIMS ];
	int				numAnims;
	int				len;

	len = strlen( name );
	if ( len && idStr::CharIsNumeric( name[ len - 1 ] ) ) {
		// find a specific animation
		return GetSpecificAnim( name );
	}

	// find all animations with same name
	numAnims = 0;
	for( i = 0; i < anims.Num(); i++ ) {
		if ( !strcmp( anims[ i ]->Name(), name ) ) {
			animList[ numAnims++ ] = i;
			if ( numAnims >= MAX_ANIMS ) {
				break;
			}
		}
	}

	if ( !numAnims ) {
		return 0;
	}

	// get a random anim
	//FIXME: don't access gameLocal here?
	which = gameLocal.random.RandomInt( numAnims );
	return animList[ which ] + 1;
}

/*
=====================
idDeclModelDef::GetSkin
=====================
*/
const idDeclSkin *idDeclModelDef::GetSkin( void ) const {
	return skin;
}

/*
=====================
idDeclModelDef::GetModelName
=====================
*/
const char *idDeclModelDef::GetModelName( void ) const {
	if ( modelHandle ) {
		return modelHandle->Name();
	} else {
		return "";
	}
}

/*
=====================
idDeclModelDef::Joints
=====================
*/
const idList<jointInfo_t> &idDeclModelDef::Joints( void ) const {
	return joints;
}

/*
=====================
idDeclModelDef::JointParents
=====================
*/
const int * idDeclModelDef::JointParents( void ) const {
	return jointParents.Ptr();
}

/*
=====================
idDeclModelDef::NumJoints
=====================
*/
int idDeclModelDef::NumJoints( void ) const {
	return joints.Num();
}

/*
=====================
idDeclModelDef::GetJoint
=====================
*/
const jointInfo_t *idDeclModelDef::GetJoint( int jointHandle ) const {
	if ( ( jointHandle < 0 ) || ( jointHandle > joints.Num() ) ) {
		gameLocal.Error( "idDeclModelDef::GetJoint : joint handle out of range" );
	}
	return &joints[ jointHandle ];
}

/*
====================
idDeclModelDef::GetJointName
====================
*/
const char *idDeclModelDef::GetJointName( int jointHandle ) const {
	const idMD5Joint *joint;

	if ( !modelHandle ) {
		return NULL;
	}

	if ( ( jointHandle < 0 ) || ( jointHandle > joints.Num() ) ) {
		gameLocal.Error( "idDeclModelDef::GetJointName : joint handle out of range" );
	}

	joint = modelHandle->GetJoints();
	return joint[ jointHandle ].name.c_str();
}

/*
=====================
idDeclModelDef::NumJointsOnChannel
=====================
*/
int idDeclModelDef::NumJointsOnChannel( int channel ) const {
	if ( ( channel < 0 ) || ( channel >= ANIM_NumAnimChannels ) ) {
		gameLocal.Error( "idDeclModelDef::NumJointsOnChannel : channel out of range" );
		return 0; // unreachable, (Error() doesn't return) just to shut up compiler
	}
	return channelJoints[ channel ].Num();
}

/*
=====================
idDeclModelDef::GetChannelJoints
=====================
*/
const int * idDeclModelDef::GetChannelJoints( int channel ) const {
	if ( ( channel < 0 ) || ( channel >= ANIM_NumAnimChannels ) ) {
		gameLocal.Error( "idDeclModelDef::GetChannelJoints : channel out of range" );
		return NULL; // unreachable, (Error() doesn't return) just to shut up compiler
	}
	return channelJoints[ channel ].Ptr();
}

/*
=====================
idDeclModelDef::GetVisualOffset
=====================
*/
const idVec3 &idDeclModelDef::GetVisualOffset( void ) const {
	return offset;
}

/***********************************************************************

	idAnimator

***********************************************************************/

/*
=====================
idAnimator::idAnimator
=====================
*/
idAnimator::idAnimator() {
	int	i, j;

	modelDef				= NULL;
	entity					= NULL;
	numJoints				= 0;
	joints					= NULL;
	lastTransformTime		= -1;
	stoppedAnimatingUpdate	= false;
	removeOriginOffset		= false;
	forceUpdate				= false;

	frameBounds.Clear();

	AFPoseJoints.SetGranularity( 1 );
	AFPoseJointMods.SetGranularity( 1 );
	AFPoseJointFrame.SetGranularity( 1 );

	ClearAFPose();

	for( i = ANIMCHANNEL_ALL; i < ANIM_NumAnimChannels; i++ ) {
		for( j = 0; j < ANIM_MaxAnimsPerChannel; j++ ) {
			channels[ i ][ j ].Reset( NULL );
		}
	}
}

/*
=====================
idAnimator::~idAnimator
=====================
*/
idAnimator::~idAnimator() {
	FreeData();
}

/*
=====================
idAnimator::Allocated
=====================
*/
size_t idAnimator::Allocated( void ) const {
	size_t	size;

	size = jointMods.Allocated() + numJoints * sizeof( joints[0] ) + jointMods.Num() * sizeof( jointMods[ 0 ] ) + AFPoseJointMods.Allocated() + AFPoseJointFrame.Allocated() + AFPoseJoints.Allocated();

	return size;
}

/*
=====================
idAnimator::Save

archives object for save game file
=====================
*/
void idAnimator::Save( idSaveGame *savefile ) const {
	int i;
	int j;

	savefile->WriteModelDef( modelDef );
	savefile->WriteObject( entity );

	savefile->WriteInt( jointMods.Num() );
	for( i = 0; i < jointMods.Num(); i++ ) {
		savefile->WriteInt( jointMods[ i ]->jointnum );
		savefile->WriteMat3( jointMods[ i ]->mat );
		savefile->WriteVec3( jointMods[ i ]->pos );
		savefile->WriteInt( (int&)jointMods[ i ]->transform_pos );
		savefile->WriteInt( (int&)jointMods[ i ]->transform_axis );
	}

	savefile->WriteInt( numJoints );
	for ( i = 0; i < numJoints; i++ ) {
		float *data = joints[i].ToFloatPtr();
		for ( j = 0; j < 12; j++ ) {
			savefile->WriteFloat( data[j] );
		}
	}

	savefile->WriteInt( lastTransformTime );
	savefile->WriteBool( stoppedAnimatingUpdate );
	savefile->WriteBool( forceUpdate );
	savefile->WriteBounds( frameBounds );

	savefile->WriteFloat( AFPoseBlendWeight );

	savefile->WriteInt( AFPoseJoints.Num() );
	for ( i = 0; i < AFPoseJoints.Num(); i++ ) {
		savefile->WriteInt( AFPoseJoints[i] );
	}

	savefile->WriteInt( AFPoseJointMods.Num() );
	for ( i = 0; i < AFPoseJointMods.Num(); i++ ) {
		savefile->WriteInt( (int&)AFPoseJointMods[i].mod );
		savefile->WriteMat3( AFPoseJointMods[i].axis );
		savefile->WriteVec3( AFPoseJointMods[i].origin );
	}

	savefile->WriteInt( AFPoseJointFrame.Num() );
	for ( i = 0; i < AFPoseJointFrame.Num(); i++ ) {
		savefile->WriteFloat( AFPoseJointFrame[i].q.x );
		savefile->WriteFloat( AFPoseJointFrame[i].q.y );
		savefile->WriteFloat( AFPoseJointFrame[i].q.z );
		savefile->WriteFloat( AFPoseJointFrame[i].q.w );
		savefile->WriteVec3( AFPoseJointFrame[i].t );
	}

	savefile->WriteBounds( AFPoseBounds );
	savefile->WriteInt( AFPoseTime );

	savefile->WriteBool( removeOriginOffset );

	for( i = ANIMCHANNEL_ALL; i < ANIM_NumAnimChannels; i++ ) {
		for( j = 0; j < ANIM_MaxAnimsPerChannel; j++ ) {
			channels[ i ][ j ].Save( savefile );
		}
	}
}

bool idAnimator::UsesReanimatedView( void ) const {
	const idAnim *first = modelDef ? modelDef->GetAnim( 1 ) : NULL;
	return IsReanimatedClip( first );
}

/*
=====================
idAnimator::Restore

unarchives object from save game file
=====================
*/
void idAnimator::Restore( idRestoreGame *savefile ) {
	int i;
	int j;
	int num;

	savefile->ReadModelDef( modelDef );
	savefile->ReadObject( reinterpret_cast<idClass *&>( entity ) );

	const idDeclModelDef *savedModel = modelDef;
	modelDef = CampaignBosses::VisualModel( entity, savedModel );
	// Old escort saves reference the shared security mesh even when the
	// animation declaration already has its own name. Keep the same rig.
	if ( modelDef && entity && entity->spawnArgs.GetInt("rp_escort")==2 &&
	     !idStr::Icmp(modelDef->GetName(),"reprisal_escort_holmes") &&
	     entity->GetRenderEntity()->hModel && !idStr::Icmp(entity->GetRenderEntity()->hModel->Name(),
	     "models/md5/monsters/zombies/zsec_machinegun/zsecmachinegun.md5mesh") ) {
		entity->GetRenderEntity()->hModel = modelDef->ModelHandle();
	} else if ( modelDef != savedModel && entity->GetRenderEntity()->hModel == savedModel->ModelHandle() ) {
		entity->GetRenderEntity()->hModel = modelDef->ModelHandle();
	}

	savefile->ReadInt( num );
	jointMods.SetNum( num );
	for( i = 0; i < num; i++ ) {
		jointMods[ i ] = new jointMod_t;
		savefile->ReadInt( (int&)jointMods[ i ]->jointnum );
		savefile->ReadMat3( jointMods[ i ]->mat );
		savefile->ReadVec3( jointMods[ i ]->pos );
		savefile->ReadInt( (int&)jointMods[ i ]->transform_pos );
		savefile->ReadInt( (int&)jointMods[ i ]->transform_axis );
	}

	savefile->ReadInt( numJoints );
	joints = (idJointMat *) Mem_Alloc16( numJoints * sizeof( joints[0] ) );
	for ( i = 0; i < numJoints; i++ ) {
		float *data = joints[i].ToFloatPtr();
		for ( j = 0; j < 12; j++ ) {
			savefile->ReadFloat( data[j] );
		}
	}

	savefile->ReadInt( lastTransformTime );
	savefile->ReadBool( stoppedAnimatingUpdate );
	savefile->ReadBool( forceUpdate );
	savefile->ReadBounds( frameBounds );
	if ( modelDef != savedModel && !frameBounds.IsCleared() ) frameBounds.ExpandSelf( modelDef->BoundsPadding() );

	savefile->ReadFloat( AFPoseBlendWeight );

	savefile->ReadInt( num );
	AFPoseJoints.SetGranularity( 1 );
	AFPoseJoints.SetNum( num );
	for ( i = 0; i < AFPoseJoints.Num(); i++ ) {
		savefile->ReadInt( AFPoseJoints[i] );
	}

	savefile->ReadInt( num );
	AFPoseJointMods.SetGranularity( 1 );
	AFPoseJointMods.SetNum( num );
	for ( i = 0; i < AFPoseJointMods.Num(); i++ ) {
		savefile->ReadInt( (int&)AFPoseJointMods[i].mod );
		savefile->ReadMat3( AFPoseJointMods[i].axis );
		savefile->ReadVec3( AFPoseJointMods[i].origin );
	}

	savefile->ReadInt( num );
	AFPoseJointFrame.SetGranularity( 1 );
	AFPoseJointFrame.SetNum( num );
	for ( i = 0; i < AFPoseJointFrame.Num(); i++ ) {
		savefile->ReadFloat( AFPoseJointFrame[i].q.x );
		savefile->ReadFloat( AFPoseJointFrame[i].q.y );
		savefile->ReadFloat( AFPoseJointFrame[i].q.z );
		savefile->ReadFloat( AFPoseJointFrame[i].q.w );
		savefile->ReadVec3( AFPoseJointFrame[i].t );
	}

	savefile->ReadBounds( AFPoseBounds );
	savefile->ReadInt( AFPoseTime );

	savefile->ReadBool( removeOriginOffset );

	const bool changedRig = entity && entity->spawnArgs.GetBool( "remakeAnimatedView" ) != UsesReanimatedView();
	if ( modelDef && modelDef->ModelHandle() && !modelDef->ModelHandle()->IsDefaultModel() &&
		 modelDef->ModelHandle()->NumJoints() > 0 &&
		 ( changedRig || numJoints != modelDef->ModelHandle()->NumJoints() ) ) {
		// The save contains joint matrices and overrides indexed for the previous rig.
		ClearAllJoints();
		ClearAFPose();
		AFPoseJointMods.Clear();
		AFPoseJointFrame.Clear();
		Mem_Free16( joints );
		joints = NULL;
		modelDef->SetupJoints( &numJoints, &joints, frameBounds, removeOriginOffset );
		ForceUpdate();
	}
	for( i = ANIMCHANNEL_ALL; i < ANIM_NumAnimChannels; i++ ) {
		for( j = 0; j < ANIM_MaxAnimsPerChannel; j++ ) {
			channels[ i ][ j ].Restore( savefile, modelDef, changedRig );
		}
	}
}

/*
=====================
idAnimator::FreeData
=====================
*/
void idAnimator::FreeData( void ) {
	int	i, j;

	if ( entity ) {
		entity->BecomeInactive( TH_ANIMATE );
	}

	for( i = ANIMCHANNEL_ALL; i < ANIM_NumAnimChannels; i++ ) {
		for( j = 0; j < ANIM_MaxAnimsPerChannel; j++ ) {
			channels[ i ][ j ].Reset( NULL );
		}
	}

	jointMods.DeleteContents( true );

	Mem_Free16( joints );
	joints = NULL;
	numJoints = 0;

	modelDef = NULL;

	ForceUpdate();
}

/*
=====================
idAnimator::PushAnims
=====================
*/
void idAnimator::PushAnims( int channelNum, int currentTime, int blendTime ) {
	int			i;
	idAnimBlend *channel;

	channel = channels[ channelNum ];
	if ( !channel[ 0 ].GetWeight( currentTime ) || ( channel[ 0 ].starttime == currentTime ) ) {
		return;
	}

	for( i = ANIM_MaxAnimsPerChannel - 1; i > 0; i-- ) {
		channel[ i ] = channel[ i - 1 ];
	}

	channel[ 0 ].Reset( modelDef );
	channel[ 1 ].Clear( currentTime, blendTime );
	ForceUpdate();
}

/*
=====================
idAnimator::SetModel
=====================
*/
idRenderModel *idAnimator::SetModel( const char *modelname ) {
	int i, j;

	FreeData();

	// check if we're just clearing the model
	if ( !modelname || !*modelname ) {
		return NULL;
	}

	modelDef = static_cast<const idDeclModelDef *>( declManager->FindType( DECL_MODELDEF, modelname, false ) );
	modelDef = CampaignBosses::VisualModel( entity, modelDef );
	if ( !modelDef ) {
		return NULL;
	}

	idRenderModel *renderModel = modelDef->ModelHandle();
	if ( !renderModel ) {
		modelDef = NULL;
		return NULL;
	}

	// make sure model hasn't been purged
	modelDef->Touch();

	modelDef->SetupJoints( &numJoints, &joints, frameBounds, removeOriginOffset );
	modelDef->ModelHandle()->Reset();

	// set the modelDef on all channels
	for( i = ANIMCHANNEL_ALL; i < ANIM_NumAnimChannels; i++ ) {
		for( j = 0; j < ANIM_MaxAnimsPerChannel; j++ ) {
			channels[ i ][ j ].Reset( modelDef );
		}
	}

	return modelDef->ModelHandle();
}

/*
=====================
idAnimator::Size
=====================
*/
size_t idAnimator::Size( void ) const {
	return sizeof( *this ) + Allocated();
}

/*
=====================
idAnimator::SetEntity
=====================
*/
void idAnimator::SetEntity( idEntity *ent ) {
	entity = ent;
}

/*
=====================
idAnimator::GetEntity
=====================
*/
idEntity *idAnimator::GetEntity( void ) const {
	return entity;
}

/*
=====================
idAnimator::RemoveOriginOffset
=====================
*/
void idAnimator::RemoveOriginOffset( bool remove ) {
	removeOriginOffset = remove;
}

/*
=====================
idAnimator::RemoveOrigin
=====================
*/
bool idAnimator::RemoveOrigin( void ) const {
	return removeOriginOffset;
}

/*
=====================
idAnimator::GetJointList
=====================
*/
void idAnimator::GetJointList( const char *jointnames, idList<jointHandle_t> &jointList ) const {
	if ( modelDef ) {
		modelDef->GetJointList( jointnames, jointList );
	}
}

/*
=====================
idAnimator::NumAnims
=====================
*/
int	idAnimator::NumAnims( void ) const {
	if ( !modelDef ) {
		return 0;
	}

	return modelDef->NumAnims();
}

/*
=====================
idAnimator::GetAnim
=====================
*/
const idAnim *idAnimator::GetAnim( int index ) const {
	if ( !modelDef ) {
		return NULL;
	}

	return modelDef->GetAnim( index );
}

/*
=====================
idAnimator::GetAnim
=====================
*/
int idAnimator::GetAnim( const char *name ) const {
	if ( !modelDef ) {
		return 0;
	}

	return modelDef->GetAnim( name );
}

/*
=====================
idAnimator::HasAnim
=====================
*/
bool idAnimator::HasAnim( const char *name ) const {
	if ( !modelDef ) {
		return false;
	}

	return modelDef->HasAnim( name );
}

/*
=====================
idAnimator::NumJoints
=====================
*/
int	idAnimator::NumJoints( void ) const {
	return numJoints;
}

/*
=====================
idAnimator::ModelHandle
=====================
*/
idRenderModel *idAnimator::ModelHandle( void ) const {
	if ( !modelDef ) {
		return NULL;
	}

	return modelDef->ModelHandle();
}

/*
=====================
idAnimator::ModelDef
=====================
*/
const idDeclModelDef *idAnimator::ModelDef( void ) const {
	return modelDef;
}

/*
=====================
idAnimator::CurrentAnim
=====================
*/
idAnimBlend *idAnimator::CurrentAnim( int channelNum ) {
	if ( ( channelNum < 0 ) || ( channelNum >= ANIM_NumAnimChannels ) ) {
		gameLocal.Error( "idAnimator::CurrentAnim : channel out of range" );
	}

	return &channels[ channelNum ][ 0 ];
}

/*
=====================
idAnimator::Clear
=====================
*/
void idAnimator::Clear( int channelNum, int currentTime, int cleartime ) {
	int			i;
	idAnimBlend	*blend;

	if ( ( channelNum < 0 ) || ( channelNum >= ANIM_NumAnimChannels ) ) {
		gameLocal.Error( "idAnimator::Clear : channel out of range" );
	}

	blend = channels[ channelNum ];
	for( i = 0; i < ANIM_MaxAnimsPerChannel; i++, blend++ ) {
		blend->Clear( currentTime, cleartime );
	}
	ForceUpdate();
}

/*
=====================
idAnimator::SetFrame
=====================
*/
void idAnimator::SetFrame( int channelNum, int animNum, int frame, int currentTime, int blendTime ) {
	if ( ( channelNum < 0 ) || ( channelNum >= ANIM_NumAnimChannels ) ) {
		gameLocal.Error( "idAnimator::SetFrame : channel out of range" );
	}

	if ( !modelDef || !modelDef->GetAnim( animNum ) ) {
		return;
	}

	PushAnims( channelNum, currentTime, blendTime );
	channels[ channelNum ][ 0 ].SetFrame( modelDef, animNum, frame, currentTime, blendTime );
	if ( entity ) {
		entity->BecomeActive( TH_ANIMATE );
	}
}

/*
=====================
idAnimator::UpdateFrameRateMultiplier
=====================
*/
void idAnimator::UpdateFrameRateMultiplier(float new_framerate_multiplier) {
	int i, j;
	for (i = ANIMCHANNEL_ALL; i < ANIM_NumAnimChannels; i++) {
		for (j = 0; j < ANIM_MaxAnimsPerChannel; j++) {
			channels[i][j].frameRateMultiplier = new_framerate_multiplier;
		}
	}
}


/*
=====================
idAnimator::CycleAnim
=====================
*/
void idAnimator::CycleAnim( int channelNum, int animNum, int currentTime, int blendTime ) {
	if ( ( channelNum < 0 ) || ( channelNum >= ANIM_NumAnimChannels ) ) {
		gameLocal.Error( "idAnimator::CycleAnim : channel out of range" );
	}

	if ( !modelDef || !modelDef->GetAnim( animNum ) ) {
		return;
	}

	PushAnims( channelNum, currentTime, blendTime );
	channels[ channelNum ][ 0 ].CycleAnim( modelDef, animNum, currentTime, blendTime );
	if ( entity ) {
		entity->BecomeActive( TH_ANIMATE );
	}
}

/*
=====================
idAnimator::PlayAnim
=====================
*/
void idAnimator::PlayAnim( int channelNum, int animNum, int currentTime, int blendTime ) {
	if ( ( channelNum < 0 ) || ( channelNum >= ANIM_NumAnimChannels ) ) {
		gameLocal.Error( "idAnimator::PlayAnim : channel out of range" );
	}

	if ( !modelDef || !modelDef->GetAnim( animNum ) ) {
		return;
	}

	PushAnims( channelNum, currentTime, blendTime );
	channels[ channelNum ][ 0 ].PlayAnim( modelDef, animNum, currentTime, blendTime );
	if ( entity ) {
		entity->BecomeActive( TH_ANIMATE );
	}
}

/*
=====================
idAnimator::SyncAnimChannels
=====================
*/
void idAnimator::SyncAnimChannels( int channelNum, int fromChannelNum, int currentTime, int blendTime ) {
	if ( ( channelNum < 0 ) || ( channelNum >= ANIM_NumAnimChannels ) || ( fromChannelNum < 0 ) || ( fromChannelNum >= ANIM_NumAnimChannels ) ) {
		gameLocal.Error( "idAnimator::SyncToChannel : channel out of range" );
	}

	idAnimBlend &fromBlend = channels[ fromChannelNum ][ 0 ];
	idAnimBlend &toBlend = channels[ channelNum ][ 0 ];

	float weight = fromBlend.blendEndValue;
	if ( ( fromBlend.Anim() != toBlend.Anim() ) || ( fromBlend.GetStartTime() != toBlend.GetStartTime() ) || ( fromBlend.GetEndTime() != toBlend.GetEndTime() ) ) {
		PushAnims( channelNum, currentTime, blendTime );
		toBlend = fromBlend;
		toBlend.blendStartValue = 0.0f;
		toBlend.blendEndValue = 0.0f;
	}
	toBlend.SetWeight( weight, currentTime - 1, blendTime );

	// disable framecommands on the current channel so that commands aren't called twice
	toBlend.AllowFrameCommands( false );

	if ( entity ) {
		entity->BecomeActive( TH_ANIMATE );
	}
}

/*
=====================
idAnimator::GetAllowFrameCommands
=====================
*/
bool idAnimator::GetAllowFrameCommands(int channelNum) const {
	if ( ( channelNum < 0 ) || ( channelNum >= ANIM_NumAnimChannels ) ) {
		gameLocal.Error( "idAnimator::GetAllowFrameCommands : channel out of range" );
		return false;
	}

	return channels[ channelNum ][ 0 ].allowFrameCommands;
}

/*
=====================
idAnimator::SetAllowFrameCommands
=====================
*/
void idAnimator::SetAllowFrameCommands( int channelNum, bool allow) {
	if ( ( channelNum < 0 ) || ( channelNum >= ANIM_NumAnimChannels ) ) {
		gameLocal.Error( "idAnimator::GetAllowFrameCommands : channel out of range" );
		return;
	}

	channels[ channelNum ][ 0 ].allowFrameCommands = allow;
}

/*
=====================
idAnimator::SetJointPos
=====================
*/
void idAnimator::SetJointPos( jointHandle_t jointnum, jointModTransform_t transform_type, const idVec3 &pos ) {
	int i;
	jointMod_t *jointMod;

	if ( !modelDef || !modelDef->ModelHandle() || ( jointnum < 0 ) || ( jointnum >= numJoints ) ) {
		return;
	}

	jointMod = NULL;
	for( i = 0; i < jointMods.Num(); i++ ) {
		if ( jointMods[ i ]->jointnum == jointnum ) {
			jointMod = jointMods[ i ];
			break;
		} else if ( jointMods[ i ]->jointnum > jointnum ) {
			break;
		}
	}

	if ( !jointMod ) {
		jointMod = new jointMod_t;
		jointMod->jointnum = jointnum;
		jointMod->mat.Identity();
		jointMod->transform_axis = JOINTMOD_NONE;
		jointMods.Insert( jointMod, i );
	}

	jointMod->pos = pos;
	jointMod->transform_pos = transform_type;

	if ( entity ) {
		entity->BecomeActive( TH_ANIMATE );
	}
	ForceUpdate();
}

/*
=====================
idAnimator::SetJointAxis
=====================
*/
void idAnimator::SetJointAxis( jointHandle_t jointnum, jointModTransform_t transform_type, const idMat3 &mat ) {
	int i;
	jointMod_t *jointMod;

	if ( !modelDef || !modelDef->ModelHandle() || ( jointnum < 0 ) || ( jointnum >= numJoints ) ) {
		return;
	}

	jointMod = NULL;
	for( i = 0; i < jointMods.Num(); i++ ) {
		if ( jointMods[ i ]->jointnum == jointnum ) {
			jointMod = jointMods[ i ];
			break;
		} else if ( jointMods[ i ]->jointnum > jointnum ) {
			break;
		}
	}

	if ( !jointMod ) {
		jointMod = new jointMod_t;
		jointMod->jointnum = jointnum;
		jointMod->pos.Zero();
		jointMod->transform_pos = JOINTMOD_NONE;
		jointMods.Insert( jointMod, i );
	}

	jointMod->mat = mat;
	jointMod->transform_axis = transform_type;

	if ( entity ) {
		entity->BecomeActive( TH_ANIMATE );
	}
	ForceUpdate();
}

/*
=====================
idAnimator::ClearJoint
=====================
*/
void idAnimator::ClearJoint( jointHandle_t jointnum ) {
	int i;

	if ( !modelDef || !modelDef->ModelHandle() || ( jointnum < 0 ) || ( jointnum >= numJoints ) ) {
		return;
	}

	for( i = 0; i < jointMods.Num(); i++ ) {
		if ( jointMods[ i ]->jointnum == jointnum ) {
			delete jointMods[ i ];
			jointMods.RemoveIndex( i );
			ForceUpdate();
			break;
		} else if ( jointMods[ i ]->jointnum > jointnum ) {
			break;
		}
	}
}

/*
=====================
idAnimator::ClearAllJoints
=====================
*/
void idAnimator::ClearAllJoints( void ) {
	if ( jointMods.Num() ) {
		ForceUpdate();
	}
	jointMods.DeleteContents( true );
}

/*
=====================
idAnimator::ClearAllAnims
=====================
*/
void idAnimator::ClearAllAnims( int currentTime, int cleartime ) {
	int	i;

	for( i = 0; i < ANIM_NumAnimChannels; i++ ) {
		Clear( i, currentTime, cleartime );
	}

	ClearAFPose();
	ForceUpdate();
}

/*
====================
idAnimator::GetDelta
====================
*/
void idAnimator::GetDelta( int fromtime, int totime, idVec3 &delta ) const {
	int					i;
	const idAnimBlend	*blend;
	float				blendWeight;

	if ( !modelDef || !modelDef->ModelHandle() || ( fromtime == totime ) ) {
		delta.Zero();
		return;
	}

	delta.Zero();
	blendWeight = 0.0f;

	blend = channels[ ANIMCHANNEL_ALL ];
	for( i = 0; i < ANIM_MaxAnimsPerChannel; i++, blend++ ) {
		blend->BlendDelta( fromtime, totime, delta, blendWeight );
	}

	if ( modelDef->Joints()[ 0 ].channel ) {
		blend = channels[ modelDef->Joints()[ 0 ].channel ];
		for( i = 0; i < ANIM_MaxAnimsPerChannel; i++, blend++ ) {
			blend->BlendDelta( fromtime, totime, delta, blendWeight );
		}
	}
}

/*
====================
idAnimator::GetDeltaRotation
====================
*/
bool idAnimator::GetDeltaRotation( int fromtime, int totime, idMat3 &delta ) const {
	int					i;
	const idAnimBlend	*blend;
	float				blendWeight;
	idQuat				q;

	if ( !modelDef || !modelDef->ModelHandle() || ( fromtime == totime ) ) {
		delta.Identity();
		return false;
	}

	q.Set( 0.0f, 0.0f, 0.0f, 1.0f );
	blendWeight = 0.0f;

	blend = channels[ ANIMCHANNEL_ALL ];
	for( i = 0; i < ANIM_MaxAnimsPerChannel; i++, blend++ ) {
		blend->BlendDeltaRotation( fromtime, totime, q, blendWeight );
	}

	if ( modelDef->Joints()[ 0 ].channel ) {
		blend = channels[ modelDef->Joints()[ 0 ].channel ];
		for( i = 0; i < ANIM_MaxAnimsPerChannel; i++, blend++ ) {
			blend->BlendDeltaRotation( fromtime, totime, q, blendWeight );
		}
	}

	if ( blendWeight > 0.0f ) {
		delta = q.ToMat3();
		return true;
	} else {
		delta.Identity();
		return false;
	}
}

/*
====================
idAnimator::GetOrigin
====================
*/
void idAnimator::GetOrigin( int currentTime, idVec3 &pos ) const {
	int					i;
	const idAnimBlend	*blend;
	float				blendWeight;

	if ( !modelDef || !modelDef->ModelHandle() ) {
		pos.Zero();
		return;
	}

	pos.Zero();
	blendWeight = 0.0f;

	blend = channels[ ANIMCHANNEL_ALL ];
	for( i = 0; i < ANIM_MaxAnimsPerChannel; i++, blend++ ) {
		blend->BlendOrigin( currentTime, pos, blendWeight, removeOriginOffset );
	}

	if ( modelDef->Joints()[ 0 ].channel ) {
		blend = channels[ modelDef->Joints()[ 0 ].channel ];
		for( i = 0; i < ANIM_MaxAnimsPerChannel; i++, blend++ ) {
			blend->BlendOrigin( currentTime, pos, blendWeight, removeOriginOffset );
		}
	}

	pos += modelDef->GetVisualOffset();
}

/*
====================
idAnimator::GetBounds
====================
*/
bool idAnimator::GetBounds( int currentTime, idBounds &bounds ) {
	int					i, j;
	const idAnimBlend	*blend;
	int					count;

	if ( !modelDef || !modelDef->ModelHandle() ) {
		return false;
	}

	if ( AFPoseJoints.Num() ) {
		bounds = AFPoseBounds;
		count = 1;
	} else {
		bounds.Clear();
		count = 0;
	}

	blend = channels[ 0 ];
	for( i = ANIMCHANNEL_ALL; i < ANIM_NumAnimChannels; i++ ) {
		for( j = 0; j < ANIM_MaxAnimsPerChannel; j++, blend++ ) {
			if ( blend->AddBounds( currentTime, bounds, removeOriginOffset ) ) {
				count++;
			}
		}
	}

	if ( !count ) {
		if ( !frameBounds.IsCleared() ) {
			bounds = frameBounds;
			return true;
		} else {
			bounds.Zero();
			return false;
		}
	}

	bounds.TranslateSelf( modelDef->GetVisualOffset() );
	if ( modelDef->BoundsPadding() > 0.0f ) bounds.ExpandSelf( modelDef->BoundsPadding() );

	if ( g_debugBounds.GetBool() ) {
		if ( bounds[1][0] - bounds[0][0] > 2048 || bounds[1][1] - bounds[0][1] > 2048 ) {
			if ( entity ) {
				gameLocal.Warning( "big frameBounds on entity '%s' with model '%s': %f,%f", entity->name.c_str(), modelDef->ModelHandle()->Name(), bounds[1][0] - bounds[0][0], bounds[1][1] - bounds[0][1] );
			} else {
				gameLocal.Warning( "big frameBounds on model '%s': %f,%f", modelDef->ModelHandle()->Name(), bounds[1][0] - bounds[0][0], bounds[1][1] - bounds[0][1] );
			}
		}
	}

	frameBounds = bounds;

	return true;
}

/*
=====================
idAnimator::InitAFPose
=====================
*/
void idAnimator::InitAFPose( void ) {

	if ( !modelDef ) {
		return;
	}

	AFPoseJoints.SetNum( modelDef->Joints().Num(), false );
	AFPoseJoints.SetNum( 0, false );
	AFPoseJointMods.SetNum( modelDef->Joints().Num(), false );
	AFPoseJointFrame.SetNum( modelDef->Joints().Num(), false );
}

/*
=====================
idAnimator::SetAFPoseJointMod
=====================
*/
void idAnimator::SetAFPoseJointMod( const jointHandle_t jointNum, const AFJointModType_t mod, const idMat3 &axis, const idVec3 &origin ) {
	AFPoseJointMods[jointNum].mod = mod;
	AFPoseJointMods[jointNum].axis = axis;
	AFPoseJointMods[jointNum].origin = origin;

	int index = idBinSearch_GreaterEqual<int>( AFPoseJoints.Ptr(), AFPoseJoints.Num(), jointNum );
	if ( index >= AFPoseJoints.Num() || jointNum != AFPoseJoints[index] ) {
		AFPoseJoints.Insert( jointNum, index );
	}
}

/*
=====================
idAnimator::FinishAFPose
=====================
*/
void idAnimator::FinishAFPose( int animNum, const idBounds &bounds, const int time ) {
	int					i, j;
	int					numJoints;
	int					parentNum;
	int					jointMod;
	int					jointNum;
	const int *			jointParent;

	if ( !modelDef ) {
		return;
	}

	const idAnim *anim = modelDef->GetAnim( animNum );
	if ( !anim ) {
		return;
	}

	numJoints = modelDef->Joints().Num();
	if ( !numJoints ) {
		return;
	}

	idRenderModel		*md5 = modelDef->ModelHandle();
	const idMD5Anim		*md5anim = anim->MD5Anim( 0 );

	if ( numJoints != md5anim->NumJoints() ) {
		gameLocal.Warning( "Model '%s' has different # of joints than anim '%s'", md5->Name(), md5anim->Name() );
		return;
	}

	idJointQuat *jointFrame = ( idJointQuat * )_alloca16( numJoints * sizeof( *jointFrame ) );
	md5anim->GetSingleFrame( 0, jointFrame, modelDef->GetChannelJoints( ANIMCHANNEL_ALL ), modelDef->NumJointsOnChannel( ANIMCHANNEL_ALL ) );

	if ( removeOriginOffset ) {
#ifdef VELOCITY_MOVE
		jointFrame[ 0 ].t.x = 0.0f;
#else
		jointFrame[ 0 ].t.Zero();
#endif
	}

	idJointMat *joints = ( idJointMat * )_alloca16( numJoints * sizeof( *joints ) );

	// convert the joint quaternions to joint matrices
	SIMDProcessor->ConvertJointQuatsToJointMats( joints, jointFrame, numJoints );

	// first joint is always root of entire hierarchy
	if ( AFPoseJoints.Num() && AFPoseJoints[0] == 0 ) {
		switch( AFPoseJointMods[0].mod ) {
			case AF_JOINTMOD_AXIS: {
				joints[0].SetRotation( AFPoseJointMods[0].axis );
				break;
			}
			case AF_JOINTMOD_ORIGIN: {
				joints[0].SetTranslation( AFPoseJointMods[0].origin );
				break;
			}
			case AF_JOINTMOD_BOTH: {
				joints[0].SetRotation( AFPoseJointMods[0].axis );
				joints[0].SetTranslation( AFPoseJointMods[0].origin );
				break;
			}
		}
		j = 1;
	} else {
		j = 0;
	}

	// pointer to joint info
	jointParent = modelDef->JointParents();

	// transform the child joints
	for( i = 1; j < AFPoseJoints.Num(); j++, i++ ) {
		jointMod = AFPoseJoints[j];

		// transform any joints preceding the joint modifier
		SIMDProcessor->TransformJoints( joints, jointParent, i, jointMod - 1 );
		i = jointMod;

		parentNum = jointParent[i];

		switch( AFPoseJointMods[jointMod].mod ) {
			case AF_JOINTMOD_AXIS: {
				joints[i].SetRotation( AFPoseJointMods[jointMod].axis );
				joints[i].SetTranslation( joints[parentNum].ToVec3() + joints[i].ToVec3() * joints[parentNum].ToMat3() );
				break;
			}
			case AF_JOINTMOD_ORIGIN: {
				joints[i].SetRotation( joints[i].ToMat3() * joints[parentNum].ToMat3() );
				joints[i].SetTranslation( AFPoseJointMods[jointMod].origin );
				break;
			}
			case AF_JOINTMOD_BOTH: {
				joints[i].SetRotation( AFPoseJointMods[jointMod].axis );
				joints[i].SetTranslation( AFPoseJointMods[jointMod].origin );
				break;
			}
		}
	}

	// transform the rest of the hierarchy
	SIMDProcessor->TransformJoints( joints, jointParent, i, numJoints - 1 );

	// untransform hierarchy
	SIMDProcessor->UntransformJoints( joints, jointParent, 1, numJoints - 1 );

	// convert joint matrices back to joint quaternions
	SIMDProcessor->ConvertJointMatsToJointQuats( AFPoseJointFrame.Ptr(), joints, numJoints );

	// find all modified joints and their parents
	bool *blendJoints = (bool *) _alloca16( numJoints * sizeof( bool ) );
	memset( blendJoints, 0, numJoints * sizeof( bool ) );

	// mark all modified joints and their parents
	for( i = 0; i < AFPoseJoints.Num(); i++ ) {
		for( jointNum = AFPoseJoints[i]; jointNum != INVALID_JOINT; jointNum = jointParent[jointNum] ) {
			blendJoints[jointNum] = true;
		}
	}

	// lock all parents of modified joints
	AFPoseJoints.SetNum( 0, false );
	for ( i = 0; i < numJoints; i++ ) {
		if ( blendJoints[i] ) {
			AFPoseJoints.Append( i );
		}
	}

	AFPoseBounds = bounds;
	AFPoseTime = time;

	ForceUpdate();
}

/*
=====================
idAnimator::SetAFPoseBlendWeight
=====================
*/
void idAnimator::SetAFPoseBlendWeight( float blendWeight ) {
	AFPoseBlendWeight = blendWeight;
}

/*
=====================
idAnimator::BlendAFPose
=====================
*/
bool idAnimator::BlendAFPose( idJointQuat *blendFrame ) const {

	if ( !AFPoseJoints.Num() ) {
		return false;
	}

	SIMDProcessor->BlendJoints( blendFrame, AFPoseJointFrame.Ptr(), AFPoseBlendWeight, AFPoseJoints.Ptr(), AFPoseJoints.Num() );

	return true;
}

/*
=====================
idAnimator::ClearAFPose
=====================
*/
void idAnimator::ClearAFPose( void ) {
	if ( AFPoseJoints.Num() ) {
		ForceUpdate();
	}
	AFPoseBlendWeight = 1.0f;
	AFPoseJoints.SetNum( 0, false );
	AFPoseBounds.Clear();
	AFPoseTime = 0;
}

/*
=====================
idAnimator::ServiceAnims
=====================
*/
void idAnimator::ServiceAnims( int fromtime, int totime ) {
	int			i, j;
	idAnimBlend	*blend;

	if ( !modelDef ) {
		return;
	}

	if ( modelDef->ModelHandle() ) {

		blend = channels[ 0 ];
		for( i = 0; i < ANIM_NumAnimChannels; i++ ) {
			for( j = 0; j < ANIM_MaxAnimsPerChannel; j++, blend++ ) {
				blend->CallFrameCommands( entity, fromtime, totime );
			}
		}
	}

	if ( !IsAnimating( totime ) ) {
		stoppedAnimatingUpdate = true;
		if ( entity ) {
			entity->BecomeInactive( TH_ANIMATE );

			// present one more time with stopped animations so the renderer can properly recreate interactions
			entity->BecomeActive( TH_UPDATEVISUALS );
		}
	}
}

/*
=====================
idAnimator::IsAnimating
=====================
*/
bool idAnimator::IsAnimating( int currentTime ) const {
	int					i, j;
	const idAnimBlend	*blend;

	if ( !modelDef || !modelDef->ModelHandle() ) {
		return false;
	}

	// if animating with an articulated figure
	if ( AFPoseJoints.Num() && currentTime <= AFPoseTime ) {
		return true;
	}

	blend = channels[ 0 ];
	for( i = 0; i < ANIM_NumAnimChannels; i++ ) {
		for( j = 0; j < ANIM_MaxAnimsPerChannel; j++, blend++ ) {
			if ( !blend->IsDone( currentTime ) ) {
				return true;
			}
		}
	}

	return false;
}

/*
=====================
idAnimator::FrameHasChanged
=====================
*/
bool idAnimator::FrameHasChanged( int currentTime ) const {
	int					i, j;
	const idAnimBlend	*blend;

	if ( !modelDef || !modelDef->ModelHandle() ) {
		return false;
	}

	// if animating with an articulated figure
	if ( AFPoseJoints.Num() && currentTime <= AFPoseTime ) {
		return true;
	}

	blend = channels[ 0 ];
	for( i = 0; i < ANIM_NumAnimChannels; i++ ) {
		for( j = 0; j < ANIM_MaxAnimsPerChannel; j++, blend++ ) {
			if ( blend->FrameHasChanged( currentTime ) ) {
				return true;
			}
		}
	}

	if ( forceUpdate && IsAnimating( currentTime ) ) {
		return true;
	}

	return false;
}

/*
=====================
idAnimator::CreateFrame
=====================
*/
// Compose the authored recovery in local skeletal space before the last
// simulated ragdoll pose is blended in. No animation commands or root motion
// from a scripted map encounter are played here.
static float RiseEase( float x ) {
	x = idMath::ClampFloat(0.0f,1.0f,x);
	return x*x*(3.0f-2.0f*x);
}

static const idAnim *RiseClip( const idDeclModelDef *model, const char *name ) {
	return model ? model->GetAnim( model->GetSpecificAnim(name) ) : NULL;
}

static void RiseSample( const idAnim &take, float phase, idJointQuat *local ) {
	const idMD5Anim *clip = take.MD5Anim(0);
	frameBlend_t sample;
	clip->ConvertTimeToFrame( idMath::Ftoi(phase * (clip->Length()-1)), 1, sample );
	clip->GetInterpolatedFrame( sample, local, take.ModelDef()->GetChannelJoints(ANIMCHANNEL_ALL), clip->NumJoints() );
}

static void RiseMatrices( const idDeclModelDef &model, idJointQuat *local, idJointMat *world ) {
	const int n = model.Joints().Num();
	SIMDProcessor->ConvertJointQuatsToJointMats(world,local,n);
	SIMDProcessor->TransformJoints(world,model.JointParents(),1,n-1);
}

static void ShapeRise( const idEntity &actor, const idDeclModelDef &rig, int now, idJointQuat *pose ) {
	const int begin = actor.spawnArgs.GetInt("reprisal_rise_begin");
	const int end = actor.spawnArgs.GetInt("reprisal_trample_rise");
	if ( end <= begin || now >= end ) return;
	const float t = idAI::RisePhase(actor.spawnArgs,idMath::ClampFloat(0,1,float(now-begin)/(end-begin)));
	const int count = rig.Joints().Num();
	const int *all = rig.GetChannelJoints(ANIMCHANNEL_ALL);
	if ( count < 4 || count > 256 || rig.NumJointsOnChannel(ANIMCHANNEL_ALL) != count ) return;
	idJointQuat *goal = (idJointQuat *)_alloca16(count*sizeof(idJointQuat));
	const float weight = 1.0f - RiseEase((t-.79f)/.21f);
	const char *clipName = actor.spawnArgs.GetString("reprisal_rise_clip");
	if ( !idStr::Cmp(clipName,"rite_lift") ) return;
	if ( !idStr::Cmp(clipName,"crawl_idle") || !idStr::Cmp(clipName,"jump_end") ) {
		// Demons use their own four-point support. Avoid the travelling
		// approach frames of jump_end and never fire its landing events.
		const idAnim *take = RiseClip(&rig,clipName);
		if ( !take || take->MD5Anim(0)->NumJoints()!=count ) return;
		const bool imp = !idStr::Cmp(clipName,"crawl_idle");
		RiseSample(*take,imp ? .07f + t * .17f : .45f + .44f * t,goal);
		if ( imp ) {
			// A low four-point crouch takes the weight. Sample the push
			// through the knees from the second half of the landing take.
			const idAnim *landing=RiseClip(&rig,"jump_end");
			if ( landing && landing->MD5Anim(0)->NumJoints()==count ) {
				idJointQuat *stand=(idJointQuat*)_alloca16(count*sizeof(idJointQuat));
				const float lift=RiseEase((t-.40f)/.47f);
				RiseSample(*landing,.31f+.68f*lift,stand);
				SIMDProcessor->BlendJoints(goal,stand,lift,all,count);
			}
		}
		goal[0] = pose[0];
		const idMat3 root = goal[0].q.ToMat3();
		const float brace = RiseEase(t/.36f);
		const float push = imp ? RiseEase((t-.61f)/.37f) : RiseEase((t-.38f)/.55f);
		idVec3 pivot = goal[1].t * root;
		pivot.z -= (1.0f-brace)*(imp ? 10.0f : 15.0f) + 2.4f*idMath::Sin(t*idMath::PI);
		pivot.y += 3.2f*idMath::Sin(t*idMath::TWO_PI)*(1.0f-push);
		goal[1].t = pivot * root.Transpose();
		SIMDProcessor->BlendJoints(pose,goal,1.0f-push,all,count);
		return;
	}
	// The retail humanoid takes have different joint counts from the
	// maintenance and security rigs. Transfer rotations relative to the
	// upright sample, keeping the target's bone lengths and accessories.
	const idDeclModelDef *reference = static_cast<const idDeclModelDef *>(declManager->FindType(DECL_MODELDEF,"model_monster_zombie",false));
	const idAnim *take = RiseClip(reference,clipName);
	if ( !take ) return;
	const int n = reference->Joints().Num();
	if ( n < 4 || n > 160 || take->MD5Anim(0)->NumJoints()!=n || reference->NumJointsOnChannel(ANIMCHANNEL_ALL)!=n ) return;
	const bool prone = !idStr::Cmp(clipName,"crawl_n_getup");
	const float u = idMath::ClampFloat(0,1,(t-.066f)/.877f);
	// Start the leg drive earlier and spend more frames on the steep
	// part of the retail clip, where the pelvis leaves the floor.
	const float f = u + (prone ? .035f : .092f)*idMath::Sin(u*idMath::PI);
	// Start at the planted hands, skipping the forward crawl.
	const float phase = prone ? .486f + .514f*f : f;
	idJointMat *source = (idJointMat *)_alloca16(n*sizeof(idJointMat));
	idJointMat *standing = (idJointMat *)_alloca16(n*sizeof(idJointMat));
	idJointMat *target = (idJointMat *)_alloca16(count*sizeof(idJointMat));
	idJointQuat *sample = (idJointQuat *)_alloca16(n*sizeof(idJointQuat));
	RiseSample(*take,phase,sample);
	RiseMatrices(*reference,sample,source);
	RiseSample(*take,1.0f,sample);
	RiseMatrices(*reference,sample,standing);
	RiseMatrices(rig,pose,target);
	memcpy(goal,pose,count*sizeof(idJointQuat));
	const int *parents = rig.JointParents();
	const idMat3 root = target[0].ToMat3();
	const float height = idMath::ClampFloat(.82f,1.18f,target[1].ToVec3().z / Max(standing[1].ToVec3().z,1.0f));
	idVec3 hips = source[1].ToVec3() - standing[1].ToVec3();
	hips *= height;
	hips.z += target[1].ToVec3().z;
	const idVec3 anchor = actor.spawnArgs.GetVector("reprisal_rise_anchor");
	const float pin = 1.0f - RiseEase((t-.38f)/.49f);
	hips.x += pin * (anchor.x - (prone ? 5.0f : -30.0f)*height);
	hips.y += pin * (anchor.y + (prone ? 1.0f : 2.0f)*height);
	goal[1].t = hips * root.Transpose();
	float floor = 100.0f;
	for ( int i=1; i<count; ++i ) {
		const char *name = rig.GetJointName(i);
		const jointInfo_t *map = reference->FindJoint(name);
		if ( !map && !idStr::Icmp(name,"head") ) map=reference->FindJoint("headcontrol");
		const idJointMat &parent = target[parents[i]];
		const idMat3 parentAxis = parent.ToMat3();
		if ( map ) {
			const int j = map->num;
			const idMat3 axis = target[i].ToMat3() * standing[j].ToMat3().Transpose() * source[j].ToMat3();
			goal[i].q = (axis * parentAxis.Transpose()).ToQuat();
			target[i].SetRotation(axis);
		} else target[i].SetRotation( goal[i].q.ToMat3() * parentAxis );
		target[i].SetTranslation( parent.ToVec3() + goal[i].t * parentAxis );
		const float z = target[i].ToVec3().z;
		if ( !idStr::Icmp(name,"Lankle_r") || !idStr::Icmp(name,"Rankle_r") ) floor = Min(floor,z-4.1f);
		if ( !idStr::Icmp(name,"Lhand") || !idStr::Icmp(name,"Rhand") ||
		     !idStr::Icmp(name,"Lloleg") || !idStr::Icmp(name,"Rloleg") ) floor = Min(floor,z-1.6f);
	}
	if ( floor < 90.0f ) goal[1].t -= idVec3(0,0,idMath::ClampFloat(-8.0f,Min(5.0f,hips.z-4.0f),floor)) * root.Transpose();
	SIMDProcessor->BlendJoints(pose,goal,weight,all,count);
}

// Rotate around the shortest arc without rolling the limb around its own axis.
static idMat3 RiseSwing( idVec3 from, idVec3 to ) {
	if ( from.Normalize() < .001f || to.Normalize() < .001f ) return mat3_identity;
	const idVec3 v = to.Cross(from);
	idQuat q(v.x,v.y,v.z,1.0f+from*to);
	if ( q.w < .00001f ) {
		idVec3 axis, other;
		from.NormalVectors(axis,other);
		return idQuat(axis.x,axis.y,axis.z,0).ToMat3();
	}
	q.Normalize();
	return q.ToMat3();
}

// Resolve the target in model space. Keep the lengths of both bones even when
// the palm cannot quite reach its target. The pole steers the elbow outwards.
static void ReachHand( const idDeclModelDef &rig, idJointQuat *pose, const idJointMat *m,
                       bool right, const idVec3 &target, idVec3 pole, const idVec3 &fingers, float weight,
                       bool carry=false ) {
	if ( weight <= 0 ) return;
	const int *parents = rig.JointParents();
	auto index = [&](const char *name) { const jointInfo_t *j=rig.FindJoint(name); return j ? (int)j->num : -1; };
	const int arm = index(right ? "Ruparm" : "Luparm");
	const int elbow = index(right ? "Rloarm" : "Lloarm"), hand = index(right ? "Rhand" : "Lhand");
	// Some zombie rigs insert bicep and wrist twist bones. Keep their local
	// rotations and solve the elbow and palm relative to their actual parent.
	auto descends = [&](int child,int base) {
		while ( child > base && parents[child] < child ) child = parents[child];
		return child == base;
	};
	if ( arm < 1 || elbow < 1 || hand < 1 || !descends(elbow,arm) || !descends(hand,elbow) ) return;
	const idVec3 shoulder = m[arm].ToVec3();
	const idVec3 upper = m[elbow].ToVec3() - shoulder;
	const idVec3 lower = m[hand].ToVec3() - m[elbow].ToVec3();
	const float a=upper.Length(), b=lower.Length();
	if ( a < 1 || b < 1 ) return;
	idVec3 line = target - shoulder;
	float distance = line.Normalize();
	if ( distance < .001f ) return;
	distance = idMath::ClampFloat(idMath::Fabs(a-b)+.02f,a+b-.08f,distance);
	const float along = .5f*(distance + (a*a-b*b)/distance);
	pole -= line*(line*pole);
	if ( pole.Normalize() < .001f ) return;
	const idVec3 bend = line*along + pole*idMath::Sqrt(Max(.0f,a*a-along*along));
	const idMat3 upperSwing = RiseSwing(upper,bend);
	const idMat3 lowerSwing = RiseSwing(lower,line*distance-bend);
	const idMat3 humerus = m[arm].ToMat3() * upperSwing;
	const idMat3 forearm = m[elbow].ToMat3() * lowerSwing;
	idMat3 palm = m[hand].ToMat3();
	int finger = index(right ? "Rindex1" : "Lindex1");
	if ( finger < 1 ) finger = index(right ? "Rhand1" : "Lhand1");
	if ( finger < 1 ) finger = index(right ? "Rindex_base" : "Lindex_base");
	if ( carry ) {
		// Carry the wrist with the forearm through the overhand arc.
		// The grip points along the forearm until the short flick at release.
		palm *= lowerSwing;
		if ( finger > 0 ) {
			const idVec3 indexAxis=(m[finger].ToVec3()-m[hand].ToVec3())*lowerSwing;
			palm *= RiseSwing(indexAxis,(line*distance-bend)/b+fingers);
		}
	} else if ( finger > 0 ) palm *= RiseSwing(m[finger].ToVec3()-m[hand].ToVec3(),fingers);
	auto joint = [&](int id,const idMat3 &axis) {
		idQuat q;
		pose[id].q=q.Slerp(pose[id].q,axis.ToQuat(),weight);
	};
	joint(arm,humerus*m[parents[arm]].ToMat3().Transpose());
	joint(elbow,forearm*(m[parents[elbow]].ToMat3()*upperSwing).Transpose());
	joint(hand,palm*(m[parents[hand]].ToMat3()*lowerSwing).Transpose());
}

#include "GuardPitch.inl"

// The roll can send both shins through the floor if opposite hip rotations
// are interpolated freely. Fold each knee towards its own foot, preserving
// segment lengths. Keep the ankle's world orientation when planting the sole.
static void RiseStep( const idDict &args, const idDeclModelDef &rig, idJointQuat *pose, const idJointMat *m,
                      bool right, bool first, bool imp, bool maggot, float t ) {
	const int absent=right ? (16|(1<<19)) : (8|(1<<18));
	const char *key=right ? "reprisal_rise_foot_r":"reprisal_rise_foot_l";
	if ( !args.FindKey(key) || (args.GetInt("remake_sever_mask")&absent) ) return;
	auto bone=[&](const char *name) { const jointInfo_t *j=rig.FindJoint(name); return j ? (int)j->num : -1; };
	const int thigh=bone(right ? "Rupleg":"Lupleg"), knee=bone(right ? "Rloleg":"Lloleg");
	const int ankle=bone(maggot ? (right ? "Rankle":"Lankle") : (right ? "Rankle_r":"Lankle_r"));
	const int toe=bone(maggot ? (right ? "Rtoe":"Ltoe") : imp ? (right ? "Rtoe1_r":"Ltoe1_r") : (right ? "Rtoe_r":"Ltoe_r"));
	const int *parents=rig.JointParents();
	if ( thigh<1 || knee<=thigh || ankle<=knee || parents[knee]!=thigh || parents[ankle]!=knee ) return;
	const idVec3 start=args.GetVector(right ? "reprisal_rise_ankle_r":"reprisal_rise_ankle_l");
	const idVec3 stand=args.GetVector(key);
	const idVec3 hip=m[thigh].ToVec3();
	const idVec3 upper=m[knee].ToVec3()-hip;
	const idVec3 lower=m[ankle].ToVec3()-m[knee].ToVec3();
	const float a=upper.Length(),b=lower.Length();
	if ( a<1 || b<1 ) return;
	const float side=right ? -1.0f : 1.0f;
	const float release=RiseEase((t-(imp?.887f:.805f))/(imp?.10f:.183f));
	const float pull=RiseEase((t-(first?.012f:.094f))/(imp?.45f:.495f));
	const float arc=4*pull*(1-pull);
	idVec3 aim=start+(stand-start)*pull;
	if ( !imp && !maggot && !idStr::Cmpn(args.GetString("reprisal_rise_clip"),"getup",5) ) {
		// In the seated takes the boot must stay ahead of the pelvis until
		// it lifts. Pulling it under the hip early would reverse the knee.
		const float slide=RiseEase(t/.31f)*(1-RiseEase((t-(first?.47f:.51f))/.235f));
		const float gap=hip.x+14.0f-aim.x;
		aim.x+=idMath::ClampFloat(0,18,gap)*slide;
		aim.z+=1.3f*slide*(1-slide);
	}
	aim.y+=side*arc*(first ? 4.7f:2.4f);
	aim.z=Max(stand.z,aim.z)+arc*(first ? 3.6f:1.75f);
	idVec3 line=aim-hip;
	const float reach=line.Normalize();
	if ( reach<.001f ) return;
	const float d=idMath::ClampFloat(idMath::Fabs(a-b)+.02f,a+b-.08f,reach);
	const float along=.5f*(d+(a*a-b*b)/d);
	// A planted foot may be higher than the pelvis during the roll.
	// Unfold the knee forwards only when the hips clear the ankle.
	const float upright=RiseEase((hip.z-aim.z-3.0f)/20.0f);
	idVec3 pole(1,side*(imp?.63f:.38f),1.85f*(1-upright)+.12f);
	pole-=line*(line*pole);
	if ( pole.Normalize()<.001f ) return;
	const idVec3 bend=line*along+pole*idMath::Sqrt(Max(0.0f,a*a-along*along));
	const idMat3 top=m[thigh].ToMat3()*RiseSwing(upper,bend);
	const idMat3 shin=m[knee].ToMat3()*RiseSwing(lower,line*d-bend);
	idMat3 foot=m[ankle].ToMat3();
	if ( toe>ankle ) {
		const idVec3 tip=m[toe].ToVec3()-m[ankle].ToVec3();
		const idVec3 ahead(1,side*.18f,imp ? -.58f : -.31f);
		foot*=RiseSwing(tip,ahead);
	}
	const float w=RiseEase(t/.055f)*(1.0f-release);
	auto apply=[&](int joint,const idMat3 &local) {
		idQuat q;
		pose[joint].q=q.Slerp(pose[joint].q,local.ToQuat(),w);
	};
	apply(thigh,top*m[parents[thigh]].ToMat3().Transpose());
	apply(knee,shin*top.Transpose());
	apply(ankle,foot*shin.Transpose());
}

// Work on the actual blended skeleton, including the last pose from physics.
// Solve each arm analytically. Neither the wrists nor the elbows are translated.
static void PlantRiseHands( const idEntity &actor, const idDeclModelDef &rig, int now, idJointQuat *pose ) {
	const int begin = actor.spawnArgs.GetInt("reprisal_rise_begin");
	const int end = actor.spawnArgs.GetInt("reprisal_trample_rise");
	const int count = rig.Joints().Num();
	if ( end <= begin || count < 4 || count > 256 || now <= begin ) return;
	const float t=idAI::RisePhase(actor.spawnArgs,idMath::ClampFloat(0,1,float(now-begin)/(end-begin)));
	if ( t >= .988f ) return;
	const char *clip = actor.spawnArgs.GetString("reprisal_rise_clip");
	if ( !idStr::Cmp(clip,"rite_lift") ) {
		// Non-humanoid rigs have no shared foot or hand hierarchy.
		// Bring the weight underneath them before the torso settles.
		const float catchWeight=RiseEase((t-.58f)/.22f)*(1-RiseEase((t-.80f)/.18f));
		pose[1].t+=idVec3(0,0,-2.2f*catchWeight)*pose[0].q.ToMat3().Transpose();
		return;
	}
	const bool prone = !idStr::Cmp(clip,"crawl_n_getup");
	const bool human = prone || !idStr::Cmpn(clip,"getup",5);
	const bool front = prone || !human;
	const bool rightFirst=actor.spawnArgs.GetBool("reprisal_rise_right_first");
	const float leadSide=rightFirst ? -1.0f : 1.0f;
	const int *parents = rig.JointParents();
	auto index = [&](const char *name) { const jointInfo_t *j=rig.FindJoint(name); return j ? (int)j->num : -1; };
	idJointMat *m = (idJointMat *)_alloca16(count*sizeof(idJointMat));
	RiseMatrices(rig,pose,m);
	const int hip=index("Hips"), waist=index("Waist");
	const int l=index("Luparm"), r=index("Ruparm");
	const bool imp=!idStr::Cmp(clip,"crawl_idle");
	if ( imp && hip>0 && waist>0 && l>0 && r>0 ) {
		// Keep the hips at their landing point while the claws plant in
		// sequence. Shift weight to the leading arm, then drive the hips up.
		idVec3 anchor=actor.spawnArgs.GetVector("reprisal_rise_anchor");
		const float brace=RiseEase(t/.30f)*(1-RiseEase((t-.46f)/.28f));
		const float hold=1.0f-RiseEase((t-.26f)/.38f);
		anchor.z+=(10.5f-anchor.z)*RiseEase(t/.32f);
		const idVec3 shift=(anchor-m[hip].ToVec3())*hold;
		pose[1].t+=shift*m[parents[1]].ToMat3().Transpose();
		const float sway=leadSide*brace*idMath::Sin((t-.12f)*idMath::TWO_PI);
		const idMat3 flex=m[waist].ToMat3()*idAngles(7*brace,4*sway,-8*sway).ToMat3();
		pose[waist].q=(flex*m[parents[waist]].ToMat3().Transpose()).ToQuat();
		RiseMatrices(rig,pose,m);
	}
	if ( human && hip > 0 && waist > 0 && l > 0 && r > 0 ) {
		// During the roll, changing the root orientation used to swing the pelvis
		// above the ground. Keep its final physics position until the hands take weight.
		const idVec3 old = actor.spawnArgs.GetVector("reprisal_rise_anchor");
		const float support = 1.0f-RiseEase((t-.23f)/.24f);
		idVec3 seated = old;
		seated.z += (6.6f - old.z)*RiseEase(t/.27f);
		idVec3 shift = (seated - m[hip].ToVec3()) * support;
		const float plant = RiseEase(t/.20f) * (1.0f-RiseEase((t-.41f)/.23f));
		const idVec3 shoulders = .5f*(m[l].ToVec3()+m[r].ToVec3()) + shift;
		const float height = (front ? 12.0f : 17.5f) + (front ? 8.0f : 3.0f)*RiseEase((t-.23f)/.24f);
		const float lean = idMath::ClampFloat(0.0f,38.0f,(shoulders.z-height)*3.1f)*plant;
		const float rock=leadSide*plant*idMath::Sin((t-.08f)*idMath::TWO_PI);
		shift.y+=2.15f*rock;
		const idMat3 spine = m[waist].ToMat3() * idAngles(front ? lean : -lean,4*rock,-7*rock).ToMat3();
		pose[waist].q = (spine * m[parents[waist]].ToMat3().Transpose()).ToQuat();
		pose[1].t += shift * m[parents[1]].ToMat3().Transpose();
		RiseMatrices(rig,pose,m);
	}
	// The rite pulls one shoulder first. Keep the chin down through
	// the push and let it snap up only after the rear foot has planted.
	if ( actor.spawnArgs.GetBool("reprisal_possession_rise") && hip>0 && waist>0 ) {
		auto beat = [t](float a,float b,float c) {
			return RiseEase((t-a)/(b-a))*(1-RiseEase((t-b)/(c-b)));
		};
		const float catchHand=beat(.025f,.14f,.34f);
		const float heave=beat(.27f,.46f,.64f);
		const float jerk=beat(.70f,.79f,.955f);
		auto rollJoint = [&](int j, float pitch, float yaw, float roll) {
			if ( j<=0 || j>=count || parents[j]<0 ) return;
			pose[j].q=(m[j].ToMat3()*idAngles(pitch,yaw,roll).ToMat3()*m[parents[j]].ToMat3().Transpose()).ToQuat();
		};
		rollJoint(waist, -6*catchHand+4*heave-4*jerk,leadSide*(5*catchHand-4*heave),leadSide*(7*catchHand-3*jerk));
		int neck=index("Neck");
		if ( neck<1 ) neck=index("Head");
		rollJoint(neck, 14*beat(.12f,.58f,.78f)-10*jerk,leadSide*(5*heave-6*jerk),leadSide*(9*catchHand+4*heave));
		RiseMatrices(rig,pose,m);
	}
	// Ease the head and shoulders forward as the feet take the load.
	// The small follow-through has decayed before combat can resume.
	if ( hip>0 && waist>0 && actor.spawnArgs.FindKey("reprisal_rise_right_first") ) {
		const float load=RiseEase((t-.36f)/.22f)*(1-RiseEase((t-.58f)/.24f));
		const float settle=RiseEase((t-.76f)/.11f)*(1-RiseEase((t-.87f)/.115f));
		idVec3 shift(1.6f*load,leadSide*(1.9f*load-.75f*settle),-1.6f*settle);
		if ( !human && !imp ) {
			const idVec3 old=actor.spawnArgs.GetVector("reprisal_rise_anchor");
			shift+=(old-m[hip].ToVec3())*(1-RiseEase((t-.06f)/.50f));
		}
		pose[1].t+=shift*m[parents[1]].ToMat3().Transpose();
		const idMat3 bow=m[waist].ToMat3()*idAngles(7.5f*load-3.5f*settle,0,leadSide*3.1f*load).ToMat3();
		pose[waist].q=(bow*m[parents[waist]].ToMat3().Transpose()).ToQuat();
		RiseMatrices(rig,pose,m);
		for ( int i=0; i<2; ++i ) RiseStep(actor.spawnArgs,rig,pose,m,i!=0,(i!=0)==rightFirst,imp,!human && !imp,t);
	}
	for ( int i=0; i<2; ++i ) {
		const int absent = i ? (4 | (1 << 17)) : (2 | (1 << 16));
		if ( actor.spawnArgs.GetInt("remake_sever_mask") & absent ) continue;
		const char *key = i ? "reprisal_rise_right" : "reprisal_rise_left";
		if ( !actor.spawnArgs.FindKey(key) ) continue;
		const float lead = (i!=0)!=rightFirst ? (imp ? .087f : .068f) : 0.0f;
		const float grab = RiseEase((t-.022f-lead)/.18f);
		const float release = RiseEase((t-(imp ? .503f : front ? .435f : .52f)-lead)/.172f);
		const float w = grab * (1.0f-release);
		if ( w < .0001f ) continue;
		const float side = i ? -1.0f : 1.0f;
		ReachHand(rig,pose,m,i!=0,actor.spawnArgs.GetVector(key),idVec3(-.94f,side*.73f,.08f),
		          idVec3(front ? .97f : .25f,side*(front ? .18f : .96f),imp ? -.19f : -.38f),w);
	}
}


// Impaler. Physics owns the hull and the end of the pull. Solve only the
// visible skeleton: the shoulders lead, the pelvis follows and each boot
// catches independently. No root motion or frame commands from the sample.
static void ShapeReel( idEntity &actor, const idDeclModelDef &rig, int now, idJointQuat *pose ) {
	const idDict &args=actor.spawnArgs;
	const int last=args.GetInt("reprisal_reel_pose");
	const int begin=args.GetInt("reprisal_hook_landed");
	const int count=rig.Joints().Num();
	if ( actor.health<=0 || gameLocal.inCinematic || now<begin || now-last>=196 ||
	     count<5 || count>256 || rig.NumJointsOnChannel(ANIMCHANNEL_ALL)!=count ||
	     args.GetInt("reprisal_crawl_stage") || args.GetInt("reprisal_trample_down") ||
	     args.GetInt("reprisal_trample_rise") || args.FindKey("reprisal_kick_stagger_at") ) return;
	idVec3 pull=args.GetVector("reprisal_reel_axis")*actor.GetRenderEntity()->axis.Transpose();
	pull.z=0;
	if ( pull.Normalize()<.01f ) return;
	auto bone=[&](const char *name) { const jointInfo_t *j=rig.FindJoint(name); return j ? (int)j->num : -1; };
	const int waist=bone("waist"), chest=bone("chest"), lh=bone("Lupleg"), rh=bone("Rupleg");
	const bool maggot=!idStr::Icmp(args.GetString("scriptobject"),"monster_demon_maggot");
	const bool imp=!idStr::Icmp(args.GetString("scriptobject"),"monster_demon_imp");
	const int root=bone(maggot?"Torso":"Body");
	const int *parents=rig.JointParents();
	if ( root<1 || parents[root]!=0 || waist<1 || chest<1 || lh<1 || rh<1 ) return;
	const float age=Min(now,last+16)-begin;
	const float catchStep=RiseEase((now-last-16)/180.f);
	const float tension=RiseEase((age+9)/95.f);
	const float weight=tension*(1-catchStep);
	if ( weight<.001f ) return;
	const float snap=RiseEase(age/74.f)-RiseEase((age-74)/133.f);
	const float phase=(actor.entityNumber&1) ? 1.f : -1.f;
	const float twist=phase*(.66f*idMath::Sin(age*.018f)+.34f*idMath::Sin(age*.029f));
	const float catchDip=4*catchStep*(1-catchStep);
	const idVec3 up(0,0,1), left(0,1,0);
	const int *all=rig.GetChannelJoints(ANIMCHANNEL_ALL);
	idJointQuat *goal=(idJointQuat*)_alloca16(count*sizeof(idJointQuat));
	idJointMat *m=(idJointMat*)_alloca16(count*sizeof(idJointMat));
	const idAnim *idle=RiseClip(&rig,"idle");
	if ( !idle ) idle=RiseClip(&rig,"idle1");
	if ( idle && idle->MD5Anim(0) && idle->MD5Anim(0)->NumJoints()==count ) {
		RiseSample(*idle,.32f,goal);
		goal[0]=pose[0];
	} else memcpy(goal,pose,count*sizeof(*goal));
	RiseMatrices(rig,goal,m);
	const float hipZ=.5f*(m[lh].ToVec3().z+m[rh].ToVec3().z);
	const float drop=idMath::ClampFloat(1.f,12.f,hipZ-(imp?42.f:maggot?28.f:35.5f));
	const float lower=drop+1.6f*catchDip-.85f*twist-1.6f*snap;
	goal[root].t+=(-up*lower-pull*(3.7f+1.3f*snap)+left*(1.4f*twist))*m[0].ToMat3().Transpose();
	auto tip=[&](int joint,float pitch,float roll,float yaw) {
		if ( joint<1 ) return;
		const idMat3 delta=RiseSwing(up,up+pull*pitch+left*roll)*idAngles(0,yaw,0).ToMat3();
		goal[joint].q=(m[joint].ToMat3()*delta*m[parents[joint]].ToMat3().Transpose()).ToQuat();
	};
	const float lean=maggot?.36f:1.f;
	tip(waist,lean*(.34f+.16f*snap+.16f*catchDip),.09f*twist,phase*5.f);
	tip(chest,lean*(.19f+.08f*snap),-.04f*phase,twist*8.f);
	tip(bone("shoulders"),-.08f-.12f*snap,.08f*phase,-phase*6.f);
	int neck=bone("loneck");
	if ( neck<1 ) neck=bone("neck");
	if ( neck<1 ) neck=bone("loneckcontrol");
	tip(neck,-.44f-.33f*snap+.29f*catchDip,.12f*twist,-5*phase);
	RiseMatrices(rig,goal,m);
	const int absent=args.GetInt("remake_sever_mask");
	for ( int i=0;i<2;++i ) {
		const bool right=i!=0;
		const float side=right?-1.f:1.f;
		const float lead=phase*side;
		const float wave=idMath::Sin(age*.020f+side*1.14f);
		const int arm=bone(right?"Ruparm":"Luparm");
		const int elbow=bone(right?"Rloarm":"Lloarm"), palm=bone(right?"Rhand":"Lhand");
		if ( arm>0 && elbow>arm && palm>elbow && !(absent&(right?4:2)) ) {
			const idVec3 shoulder=m[arm].ToVec3();
			const float span=(m[elbow].ToVec3()-shoulder).Length()+(m[palm].ToVec3()-m[elbow].ToVec3()).Length();
			idVec3 hand=shoulder+span*(left*side*(.46f+.11f*wave+.19f*snap)
				-pull*(.42f+.18f*lead+.19f*snap-.41f*catchDip)
				-up*(.49f-.24f*lead+.10f*wave-.15f*snap));
			hand.z=Max(5.f,hand.z);
			ReachHand(rig,goal,m,right,hand,-pull+left*(side*.47f)+up*.12f,-up+.26f*pull,.92f);
		}
		if ( absent&(right?(16|(1<<19)):(8|(1<<18))) ) continue;
		const int thigh=right?rh:lh, knee=bone(right?"Rloleg":"Lloleg");
		const int ankle=bone(maggot?(right?"Rankle":"Lankle"):(right?"Rankle_r":"Lankle_r"));
		const int toe=bone(maggot?(right?"Rtoe":"Ltoe"):imp?(right?"Rtoe1_r":"Ltoe1_r"):(right?"Rtoe_r":"Ltoe_r"));
		if ( knee<=thigh || ankle<=knee || parents[knee]!=thigh || parents[ankle]!=knee ) continue;
		const idVec3 hip=m[thigh].ToVec3(), upper=m[knee].ToVec3()-hip, lowerLeg=m[ankle].ToVec3()-m[knee].ToVec3();
		const float a=upper.Length(), b=lowerLeg.Length(), span=a+b;
		if ( a<1 || b<1 ) continue;
		// Lower the trailing toe first. The other knee bends and swings
		// under the body to take the load as tension comes off the cable.
		const float plant=RiseEase((catchStep-(lead>0?.02f:.23f))/.58f);
		const float arc=4*plant*(1-plant);
		const float trail=(maggot?.52f:.64f)+lead*.085f+.032f*wave+.05f*snap;
		idVec3 target=hip-pull*(span*(trail*(1-plant)-.14f*plant))+
			left*(side*span*((maggot?.19f:.095f)+.036f*lead+.044f*wave)*(1-.68f*plant));
		target.z=(imp?8.f:maggot?8.f:6.f)+Max(0.f,lead)*3.1f+.8f*wave+4.4f*arc;
		idVec3 line=target-hip;
		const float reach=line.Normalize();
		if ( reach<.001f ) continue;
		const float d=idMath::ClampFloat(idMath::Fabs(a-b)+.02f,span-.1f,reach);
		const float along=.5f*(d+(a*a-b*b)/d);
		idVec3 pole(1,side*(maggot?1.9f:imp?.47f:.19f),.08f);
		pole-=line*(line*pole);
		if ( pole.Normalize()<.001f ) continue;
		const idVec3 bend=line*along+pole*idMath::Sqrt(Max(0.f,a*a-along*along));
		const idMat3 top=m[thigh].ToMat3()*RiseSwing(upper,bend);
		const idMat3 shin=m[knee].ToMat3()*RiseSwing(lowerLeg,line*d-bend);
		idMat3 foot=m[ankle].ToMat3();
		if ( toe>ankle ) {
			const idVec3 toes=m[toe].ToVec3()-m[ankle].ToVec3();
			const float fall=idMath::ClampFloat(.1f,.96f,(hip.z+d*line.z-.7f)/Max(.1f,toes.Length()));
			idVec3 toeDir(1,side*.26f,0);
			toeDir.Normalize();
			foot*=RiseSwing(toes,toeDir*idMath::Sqrt(1-fall*fall)-up*fall);
		}
		goal[thigh].q=(top*m[parents[thigh]].ToMat3().Transpose()).ToQuat();
		goal[knee].q=(shin*top.Transpose()).ToQuat();
		goal[ankle].q=(foot*shin.Transpose()).ToQuat();
	}
	SIMDProcessor->BlendJoints(pose,goal,weight,all,count);
}

// A continuous stagger over the actor's own idle. Do not move the hull or
// the planted feet. Rotate in model space so the different bind poses agree.
// Use the original aiming grip. Lower the pelvis in two beats, let the
// boots slide along the ground, then draw them under the hips to stand.
// Layer a short shoulder recoil and a magazine change over the stock
// kneeling pose. Never transform either leg or the root of the actor.
// Keep the gun rigid with the trigger hand. The other hand follows a
// socket measured from the unmodified stock pose. Head stays below the lip.
// The standard reload cups the bare drum. On the external marine rig
// carry the supporting hand around the fitted motor on the way back.
// Work in grip space so the hand follows a pitched or moving weapon.
static void ClearSpinMotor( const idDeclModelDef &rig, idJointQuat *pose, const idAnimBlend *clip, int now ) {
	if ( !clip || !clip->AnimNum() || idStr::Icmp(clip->AnimName(),"chaingun_reload") ) return;
	const float weight=clip->GetWeight(now);
	const int n=rig.Joints().Num();
	if ( weight<=0 || n<8 || n>256 ) return;
	const jointInfo_t *mount=rig.FindJoint("CHAINGUN_ATTACHER"), *grip=rig.FindJoint("Rhand");
	const jointInfo_t *palm=rig.FindJoint("Lhand"), *elbow=rig.FindJoint("Lloarm"), *upper=rig.FindJoint("Luparm");
	if ( !mount || !grip || !palm || !elbow || !upper ) return;
	idJointMat *m=(idJointMat *)_alloca16(n*sizeof(idJointMat));
	RiseMatrices(rig,pose,m);
	const idMat3 axis=m[mount->num].ToMat3();
	const idVec3 wrist=m[palm->num].ToVec3();
	const idVec3 p=(wrist-m[grip->num].ToVec3())*axis.Transpose();
	// Fade out on the front grip and when fully extended to the side.
	const float nearDrum=RiseEase((12.5f-p.z)/4.3f)*RiseEase((14.4f-p.x)/4.6f);
	if ( nearDrum<=0 ) return;
	const float lift=RiseEase((p.y+5.8f)/3.7f);
	const idVec3 arc=axis[0]*(4.35f-4.1f*lift)+axis[1]*(4.48f*lift-.50f);
	const idVec3 pole=m[elbow->num].ToVec3()-m[upper->num].ToVec3();
	ReachHand(rig,pose,m,false,wrist+arc*nearDrum,pole,vec3_origin,weight);
}

static void FieldRiflePose(const idEntity &actor,const idDeclModelDef &rig,int now,idJointQuat *pose) {
	const idDict &args=actor.spawnArgs;
	const int count=rig.Joints().Num();
	if ( count<20 || count>160 ) return;
	const int *parents=rig.JointParents();
	auto index=[&](const char *name) { const jointInfo_t *j=rig.FindJoint(name); return j ? int(j->num) : -1; };
	idJointMat *m=(idJointMat *)_alloca16(count*sizeof(idJointMat));
	RiseMatrices(rig,pose,m);
	auto twist=[&](const char *name,float pitch,float yaw,float roll) {
		const int i=index(name);
		if ( i<1 || parents[i]<0 ) return;
		pose[i].q=(m[i].ToMat3()*idAngles(pitch,yaw,roll).ToMat3()*m[parents[i]].ToMat3().Transpose()).ToQuat();
		RiseMatrices(rig,pose,m);
	};
	if ( args.FindKey("rp_sprint") ) {
		const float age=now-args.GetInt("rp_sprint"), left=args.GetInt("rp_until")-now;
		const float drive=RiseEase(age/157.f)*RiseEase(left/272.f);
		const float turn=args.GetFloat("rp_corner")*drive;
		const float plant=RiseEase((299-left)/155.f)*RiseEase(left/120.f);
		twist("Waist",drive*14+plant*8,turn*10,-turn*11);
		twist("loneckcontrol",-6*drive,turn*16,turn*4);
		return;
	}
	const float age=now-args.GetInt("rp_blind");
	const float lift=RiseEase((age-64)/408.f)*(1-RiseEase((age-993)/389.f));
	const float duck=RiseEase(age/214.f)*(1-RiseEase((age-1110)/337.f));
	if ( duck<=0 ) return;
	const int right=index("Rhand"),left=index("Lhand"),shoulder=index("Rshldr");
	if ( right<=0 || left<=0 || shoulder<=0 || parents[right]<0 || parents[shoulder]<0 ) return;
	const idVec3 grip=m[left].ToVec3()-m[right].ToVec3();
	const idMat3 fingers=m[right].ToMat3(),support=m[left].ToMat3();
	const float shot=now-args.GetInt("rp_kick","-400");
	const float kick=RiseEase(shot/28.f)*(1-RiseEase((shot-31.f)/101.f));
	const float side=args.GetFloat("rp_sweep");
	twist("Waist",6.f*duck,-12*duck,8*duck);
	twist("loneckcontrol",16*duck,9*duck,-12*duck);
	const float reach=lift*(1-lift);
	// A small clavicle shrug opens room for the elbow. Both long bones
	// retain their authored lengths, even at the top of the stroke.
	pose[shoulder].t+=idVec3(1,-.8f,3.8f)*lift*m[parents[shoulder]].ToMat3().Transpose();
	RiseMatrices(rig,pose,m);
	const idMat3 cant=idAngles((-3.5f-3*kick)*lift-32*reach,side*lift,7*lift).ToMat3();
	const idVec3 from=m[right].ToVec3();
	const idVec3 top(1.7f-1.6f*kick,-10.1f,63.f+.4f*kick);
	const idVec3 path=from+(top-from)*lift+idVec3(15,-13,4)*reach;
	ReachHand(rig,pose,m,true,path,idVec3(.95f,-.86f,-.38f),idVec3(1,0,0),1);
	RiseMatrices(rig,pose,m);
	pose[right].q=(fingers*cant*m[parents[right]].ToMat3().Transpose()).ToQuat();
	const idVec3 fore=m[right].ToVec3()+grip*cant;
	ReachHand(rig,pose,m,false,fore,idVec3(.75f,.91f,-.36f),idVec3(1,0,0),1);
	RiseMatrices(rig,pose,m);
	pose[left].q=(support*cant*m[parents[left]].ToMat3().Transpose()).ToQuat();
}

static void ShapeCoverRifle( const idEntity &actor, const idDeclModelDef &rig, int now, idJointQuat *pose ) {
	const idDict &args=actor.spawnArgs;
	if ( args.FindKey("rp_blind") || args.FindKey("rp_sprint") ) {
		FieldRiflePose(actor,rig,now,pose);
		return;
	}
	const float hit=now-args.GetInt("rp_brace","-1000");
	const float t=(now-args.GetInt("rp_reload","-2000"))*.001f;
	const float brace=RiseEase(hit/94.f)*(1.f-RiseEase((hit-149.f)/402.f));
	const float reload=RiseEase(t/.24f)*(1.f-RiseEase((t-1.17f)/.32f));
	const int count=rig.Joints().Num();
	if ( (reload<=0 && brace<=0) || count<12 || count>256 ) return;
	const int *parents=rig.JointParents();
	auto index=[&](const char *name) { const jointInfo_t *j=rig.FindJoint(name); return j ? int(j->num) : -1; };
	idJointMat *m=(idJointMat *)_alloca16(count*sizeof(idJointMat));
	RiseMatrices(rig,pose,m);
	auto twist=[&](const char *joint,const idAngles &a) {
		const int i=index(joint);
		if ( i<1 || parents[i]<0 ) return;
		pose[i].q=(m[i].ToMat3()*a.ToMat3()*m[parents[i]].ToMat3().Transpose()).ToQuat();
		RiseMatrices(rig,pose,m);
	};
	const float side=args.GetBool("rp_left")?1.f:-1.f;
	twist("Waist",idAngles(10*brace+5*reload,-5*brace*side+5*reload,-6*side*brace));
	twist("loneckcontrol",idAngles(11*brace+14*reload,-8*reload,6*side*brace));
	if ( reload<=0 ) return;
	// Tilt the gun towards the free hand. The wrist follows its socket
	// down to the belt, back to the mag well, then up into the foregrip.
	const float seat=RiseEase((t-.895f)/.083f)*(1.f-RiseEase((t-.978f)/.137f));
	twist("Rhand",idAngles(-18*reload-3*seat,12*reload,23*reload));
	const int gun=index("machinegun"), hip=index("Hips");
	if ( gun<1 || hip<1 ) return;
	const idVec3 well=m[gun].ToVec3()+idVec3(1,2,-1+seat*3);
	const idVec3 belt=m[hip].ToVec3()+idVec3(6,10,3);
	const float fetch=RiseEase((t-.26f)/.28f)*(1.f-RiseEase((t-.58f)/.36f));
	const float tap=RiseEase((t-1.f)/.103f)*(1.f-RiseEase((t-1.103f)/.15f));
	const idVec3 wrist=well+(belt-well)*fetch+idVec3(2*fetch,4*fetch+3*tap,4*tap);
	ReachHand(rig,pose,m,false,wrist,idVec3(.17f,1,-.82f),idVec3(.6f,-.5f,.5f),reload);
}

static void ShapeLastStand( idEntity &actor, const idDeclModelDef &rig, int now, idJointQuat *pose ) {
	const idDict &args=actor.spawnArgs;
	const int count=rig.Joints().Num();
	const float realAge=now-args.GetInt("reprisal_seat_start");
	const float age=Min(1200.f,realAge)+Max(0.f,realAge-1200.f-args.GetInt("reprisal_seat_wait"));
	const float down=RiseEase((age-60)/720.f), up=RiseEase((age-4170)/710.f);
	const float w=down*(1.f-up);
	if ( w<=0 || count<12 || count>256 ) return;
	const int *parents=rig.JointParents();
	auto index=[&](const char *name) { const jointInfo_t *j=rig.FindJoint(name); return j ? int(j->num) : -1; };
	// Machinegun and plasma guards have Body2 directly under origin.
	const int root=index("Body"), hip=index("Rupleg");
	const int body=root>0?root:index("Body2");
	if ( body<1 || hip<=body || parents[body]<0 ) return;
	idJointMat *m=(idJointMat *)_alloca16(count*sizeof(idJointMat));
	RiseMatrices(rig,pose,m);
	const float shift=args.GetFloat("reprisal_seat_back");
	const float sink=RiseEase((age-505)/220.f)*(1.f-RiseEase((age-725)/265.f));
	const float heave=RiseEase((age-3910)/385.f)*(1.f-RiseEase((age-4295)/510.f));
	const float breath=idMath::Sin(realAge*.0054f);
	const idVec3 move(-shift*w+heave*5,0,(10.f-m[hip].ToVec3().z)*w-1.6f*sink+.37f*w*breath);
	pose[body].t+=move*m[parents[body]].ToMat3().Transpose();
	const idVec3 aim=args.GetVector("reprisal_seat_aim");
	const float since=now-args.GetInt("reprisal_seat_shot","-1000");
	const float recoil=RiseEase(since/38.f)*(1.f-RiseEase((since-38)/210.f));
	const float fold=4.f*down*(1.f-down);
	auto bend=[&](const char *name,float pitch,float yaw,float roll) {
		const int j=index(name);
		if ( j<1 ) return;
		pose[j].q=(m[j].ToMat3()*idAngles(pitch,yaw,roll).ToMat3()*m[parents[j]].ToMat3().Transpose()).ToQuat();
	};
	bend("Waist",13*fold-6*w+21*heave,aim.y*w*.4f,2*w);
	bend("Chest",6*w-3*recoil+w*breath,aim.y*w*.6f,-w);
	// The shotgun rests at the hip. Raise the linked grip as a unit and
	// counter-rotate the neck so the eyes keep tracking the player.
	const float lift=index("shotgun")>0?19.f*w:0.f;
	bend("Shoulders",w*(aim.x+31*sink-7*recoil)+10*fold-lift,0,-recoil*3);
	bend("loneckcontrol",20*sink-aim.x*w*.44f-6*heave+lift,0,3*w);
	RiseMatrices(rig,pose,m);
	for ( int i=0;i<2;++i ) {
		const int thigh=index(i?"Rupleg":"Lupleg"), knee=index(i?"Rloleg":"Lloleg"), ankle=index(i?"Rankle_r":"Lankle_r");
		if ( thigh<1 || knee<=thigh || ankle<=knee || parents[knee]!=thigh || parents[ankle]!=knee ) continue;
		const idVec3 origin=m[thigh].ToVec3(), top=m[knee].ToVec3()-origin, shin=m[ankle].ToVec3()-m[knee].ToVec3();
		const float a=top.Length(), b=shin.Length(), side=i?-1.f:1.f;
		const float slide=RiseEase((age-(i?185.f:90.f))/645.f)*(1.f-RiseEase((age-(i?3890.f:4090.f))/530.f));
		const idVec3 standing=m[ankle].ToVec3()-move;
		idVec3 boot;
		boot.Lerp(standing,idVec3((i?23:33)-shift,side*(i?8.f:10.f),5),slide);
		idVec3 reach=boot-origin;
		const float length=reach.Normalize();
		if ( length<.1f || a<1 || b<1 ) continue;
		const float d=idMath::ClampFloat(idMath::Fabs(a-b)+.02f,a+b-.08f,length);
		const float along=.5f*(d+(a*a-b*b)/d);
		idVec3 out(1.f,side*(.35f+.5f*w),w*1.6f);
		out-=reach*(reach*out);
		if ( out.Normalize()<.01f ) continue;
		const idVec3 hinge=reach*along+out*idMath::Sqrt(Max(0.f,a*a-along*along));
		const idMat3 t=m[thigh].ToMat3()*RiseSwing(top,hinge);
		const idMat3 s=m[knee].ToMat3()*RiseSwing(shin,reach*d-hinge);
		const idMat3 foot=m[ankle].ToMat3()*idAngles(i?-18.f:-45.f,side*14.f,side*8.f).ToMat3();
		const float mix=RiseEase((age-60)/200.f)*(1.f-RiseEase((age-4640)/240.f));
		auto apply=[&](int j,const idMat3 &rot) {
			idQuat q;
			pose[j].q=q.Slerp(pose[j].q,rot.ToQuat(),mix);
		};
		apply(thigh,t*m[parents[thigh]].ToMat3().Transpose());
		apply(knee,s*t.Transpose());
		apply(ankle,foot*s.Transpose());
	}
}

// Add the victim half of the performance to the evaluated pose, before
// skinning and ragdoll sampling. All targets are in the actor's local frame.
// A short additive performance over the alert stance, with staggered foot plants.
static void ShapeWitness( const idEntity &actor, const idDeclModelDef &rig, int now, idJointQuat *pose ) {
	const int start=actor.spawnArgs.GetInt("reprisal_fear_start"), end=actor.spawnArgs.GetInt("reprisal_fear_end");
	if ( now<start || now>=end || actor.health<=0 ) return;
	const float t=now-start, duration=end-start;
	auto ramp=[&](float a,float b){ return RiseEase((t-a)/(b-a)); };
	auto bend=[&](const char *name,float pitch,float yaw,float roll){
		const auto *j=rig.FindJoint(name);
		if ( !j || j->num<=0 ) return;
		pose[j->num].q=(pose[j->num].q.ToMat3()*idAngles(pitch,yaw,roll).ToMat3()).ToQuat();
	};
	const int type=actor.spawnArgs.GetInt("reprisal_fear_kind");
	const float flinch=ramp(0,122)*(1-ramp(128,duration-80)), settle=ramp(100,253)*(1-ramp(duration-280,duration));
	if ( type!=3 ) {
		bend("chest",-13*flinch+8*settle,8*flinch-4*settle,7*flinch);
		bend("waist",-6*flinch,3*settle,-4*flinch);
		bend(rig.FindJoint("neck")?"neck":"loneck",9*flinch+11*settle,-12*flinch+7*settle,-9*flinch);
	} else {
		bend("chest",-7*settle,4*flinch,-5*settle);
		bend("neck",-11*settle+6*flinch,-6*settle,3*flinch);
	}
	if ( type==2 && actor.spawnArgs.FindKey("reprisal_fear_step") ) {
		const float a=ramp(85,358), b=ramp(355,620), c=ramp(620,duration);
		const float p=4*a*(1-a), q=4*b*(1-b);
		bend("Rupleg",16*(a-b)-9*p,0,2*p);
		bend("Lupleg",-14*(a-b)-8*q,0,-3*q);
		bend("Rloleg",18*p,0,0);
		bend("Lloleg",16*q,0,0);
		bend("waist",0,4*(p-q),3*(p-q)*(1-c));
	}
	if ( type==1 && rig.Joints().Num()<256 ) {
		idJointMat *m=(idJointMat *)_alloca16(rig.Joints().Num()*sizeof(idJointMat));
		RiseMatrices(rig,pose,m);
		const auto *j=rig.FindJoint("chest");
		if ( j ) ReachHand(rig,pose,m,false,m[j->num].ToVec3()+idVec3(12,9-3*settle,10+6*flinch),
			idVec3(-.55f,.6f,-.9f),idVec3(.75f,0,.7f),.88f*flinch+.34f*settle);
	}
}

static void ShapePairedFinish( const idEntity &actor, const idDeclModelDef &rig, int now, idJointQuat *pose ) {
	const idDict &args=actor.spawnArgs;
	const int count=rig.Joints().Num();
	const int kind=args.GetInt("reprisal_pair_move");
	const int when=args.GetInt("reprisal_pair_hit");
	const float t=now-args.GetInt("reprisal_pair_start");
	if ( count<5 || count>256 || t<0 || now>when+120 || actor.health<=0 ) return;
	const float tail=1.f-RiseEase((now-when-34.f)/86.f);
	auto ease=[&](float a,float b){ return RiseEase((t-a)/(b-a)); };
	auto index=[&](const char *name){ const jointInfo_t *bone=rig.FindJoint(name); return bone ? (int)bone->num : -1; };
	const int *links=rig.JointParents();
	idJointMat *m=(idJointMat *)_alloca16(count*sizeof(idJointMat));
	RiseMatrices(rig,pose,m);
	auto turn=[&](int i, float pitch,float yaw,float roll) {
		if ( i<1 || links[i]<0 ) return;
		pose[i].q=(m[i].ToMat3()*idAngles(pitch*tail,yaw*tail,roll*tail).ToMat3()*m[links[i]].ToMat3().Transpose()).ToQuat();
	};
	const int action=args.GetInt("rp_pair_action");
	if ( action==1 || action==2 ) {
		const float pct=t/Max(1,when-args.GetInt("reprisal_pair_start"));
		const float shove=RiseEase((pct-.29f)/.22f);
		const float fold=RiseEase((pct-.42f)/.50f);
		const float cut=RiseEase((pct-.88f)/.13f);
		if ( action==2 ) {
			turn(index("Waist"),5*shove+14*fold,-12*shove+8*cut,4*fold);
			turn(index("Chest"),4*fold-6*cut,-12*fold+14*cut,8*shove);
			turn(index("Head"),-9*shove+7*fold,22*shove-26*cut,-11*shove);
			turn(index("Luparm"),-31*fold,4*shove,11*fold);
			return;
		}
		const int root=index("Body")>0?index("Body"):index("Body2"),hip=index("Rupleg");
		if ( root>0 && links[root]>=0 && hip>root ) {
			const idVec3 move=idVec3(-8*fold,2*fold,(9.f-m[hip].ToVec3().z)*fold)*tail;
			pose[root].t+=move*m[links[root]].ToMat3().Transpose();
			for ( int i=0;i<2;++i ) {
				const int thigh=index(i?"Rupleg":"Lupleg"), knee=index(i?"Rloleg":"Lloleg");
				int foot=index(i?"Rankle_r":"Lankle_r");
				if ( foot<=knee ) foot=index(i?"Rankle":"Lankle");
				if ( thigh<1 || knee<=thigh || foot<=knee || links[knee]!=thigh || links[foot]!=knee || links[thigh]<0 ) continue;
				const idVec3 a=m[thigh].ToVec3(), b=m[knee].ToVec3(), c=m[foot].ToVec3();
				const float u=(a-b).Length(), v=(b-c).Length(), side=i?-1.f:1.f;
				idVec3 aim; aim.Lerp(c,idVec3(i?17:23,side*10,5),fold);
				idVec3 reach=aim-a-move;
				const float n=reach.Normalize();
				if ( n<1 || u<1 || v<1 ) continue;
				const float d=idMath::ClampFloat(idMath::Fabs(u-v)+.1f,u+v-.1f,n);
				const float along=.5f*(d+(u*u-v*v)/d);
				idVec3 dir(1,side*.6f,1.6f*fold);
				dir-=reach*(reach*dir);
				if ( dir.Normalize()<.01f ) continue;
				const idVec3 bend=reach*along+dir*idMath::Sqrt(Max(0.f,u*u-along*along));
				const idMat3 upper=m[thigh].ToMat3()*RiseSwing(b-a,bend);
				const idMat3 lower=m[knee].ToMat3()*RiseSwing(c-b,reach*d-bend);
				const float mix=shove*tail;
				idQuat q;
				pose[thigh].q=q.Slerp(pose[thigh].q,(upper*m[links[thigh]].ToMat3().Transpose()).ToQuat(),mix);
				pose[knee].q=q.Slerp(pose[knee].q,(lower*upper.Transpose()).ToQuat(),mix);
			}
		}
		turn(index("Waist"),-14*shove+41*fold,3*fold,7*fold);
		turn(index("Chest"),-9*shove+34*fold,4*shove,-4*fold);
		turn(index("Head"),-14*shove+7*fold+12*cut,6*fold,5*fold);
		turn(index("Luparm"),-28*shove+21*fold,8*shove,28*fold);
		turn(index("Ruparm"),-35*shove+21*fold,-4*shove,-22*fold);
		return;
	}
	if ( kind==idAI::GLORY_NECK ) {
		const float catchUp=ease(85,263), resist=ease(260,494), snap=ease(505,612);
		turn(index("waist"),-3*catchUp,6*resist-9*snap,2*resist);
		turn(index("chest"),-5*catchUp,8*resist-16*snap,5*snap);
		turn(index("neck"),-4*resist,11*resist-33*snap,6*resist-15*snap);
		turn(index("head"),-3*catchUp-7*snap,13*resist-48*snap,6*resist-22*snap);
		turn(index("luparm"),-24*catchUp+13*snap,4*catchUp,9*resist);
		turn(index("ruparm"),-17*catchUp+9*snap,-7*catchUp,-13*resist);
		return;
	}
	if ( kind==idAI::GLORY_RIP && args.GetBool("rp_reverse_wrist") ) {
		const float reach=ease(0,231), bind=ease(225,302), turnIn=ease(278,554), drive=ease(597,787);
		const float fight=ease(306,414)*(1-ease(462,593));
		turn(index("Chest"),-9*reach+6*bind+8*drive,17*reach-31*turnIn+11*drive,4*bind-9*turnIn);
		turn(index("Neck"),-7*bind+10*turnIn-15*drive,12*reach-18*turnIn,5*fight-19*drive);
		turn(index("Jaw"),8*reach+14*fight+11*drive,0,0);
		turn(index("Luparm"),-22*fight+9*drive,18*fight,-28*turnIn+14*drive);
		RiseMatrices(rig,pose,m);
		const int head=index("Head");
		if ( head>0 ) ReachHand(rig,pose,m,true,m[head].ToVec3()+
			idVec3(7+1.5f*turnIn-6*drive,-8+3*turnIn+4*drive,-8+6*turnIn+2*drive),
			idVec3(.2f,-1,-.73f),idVec3(-.22f-.69f*turnIn,.65f,.52f-.51f*drive),reach*tail);
		return;
	}
	if ( kind==idAI::GLORY_RIP ) {
		const float catchUp=ease(0,259), fight=ease(205,319)*(1-ease(322,421));
		const float free=ease(342,443), wind=ease(438,626), swing=ease(678,787);
		turn(index("Chest"),-9*catchUp+13*free+6*swing,18*catchUp-33*free+21*wind-11*swing,5*fight-9*free);
		turn(index("Neck"),-12*fight-19*free+15*wind-9*swing,13*fight-13*wind+18*swing,8*free-23*swing);
		turn(index("Jaw"),8*fight+25*free-15*swing,0,0);
		turn(index("Luparm"),-28*fight+15*free,22*fight,-28*free+19*wind);
		if ( t<=413 ) {
			RiseMatrices(rig,pose,m);
			const int head=index("Head");
			if ( head>0 ) ReachHand(rig,pose,m,true,m[head].ToVec3()+idVec3(10+8*free,-9-5*free,-5+2*fight),
				idVec3(.05f,-1,-.8f),idVec3(.14f,.41f,.84f),catchUp*tail);
		}
		return;
	}
	if ( kind==idAI::GLORY_CLASH ) {
		const float catchUp=ease(53,296), lift=ease(256,486), slam=ease(530,675);
		turn(index("Chest"),-11*catchUp-8*lift+7*slam,4*lift-6*slam,3*catchUp-3*slam);
		turn(index("Luparm"),10*lift-15*slam,3*lift,7*slam);
		turn(index("Ruparm1"),12*lift-19*slam,-2*lift,-9*slam);
		RiseMatrices(rig,pose,m);
		for ( int i=0;i<2;++i ) {
			const int neck=index(i?"Rneck":"Lneck"), skull=index(i?"Rhead":"Lhead");
			if ( neck<1 || links[neck]<0 || skull<1 ) continue;
			const float s=i?-1.f:1.f, hold=ease(132+23*i,301+23*i);
			const float load=ease(281+17*i,491), hit=ease(535+7*i,675);
			turn(neck,-19*hold+11*hit,s*(22*load-49*hit),s*(12*load-29*hit));
			turn(skull,-8*hold+6*load-12*hit,s*(7*load-22*hit),s*(9*load-32*hit));
			pose[neck].t+=idVec3(1.6f*load,s*(1.9f*load-4.3f*hit),s*(1.6f*load-1.6f*hit))*m[links[neck]].ToMat3().Transpose()*tail;
		}
		return;
	}
	if ( kind==idAI::GLORY_GUT ) {
		const float brace=ease(80,270), hit=ease(428,485), sink=ease(476,601), haul=ease(617,692);
		if ( action==4 || action==5 ) {
			const float s=action==4?1.f:-1.f;
			const float push=ease(146,356), load=ease(309,489), jolt=ease(652,696);
			const float shake=load*idMath::Sin(t*.104f);
			turn(index("Waist"),3*brace-5*jolt,s*7*push,-s*4*push);
			turn(index("Chest"),4*push-9*jolt,s*4*load,s*(6*push-11*jolt));
			turn(index("Head"),12*push-21*jolt,s*15*push,shake);
			turn(index(action==4?"Luparm_orbit":"Ruparm_orbit"),-26*push+5*load+shake,s*(-14*push+5*jolt),s*10*push);
			return;
		}
		const float recoil=hit-sink;
		turn(index("Waist"),3*brace-7*recoil+6*haul,3*brace-3*hit,1*brace-2*hit);
		turn(index("Spine_1"),-4*recoil+6*haul,-4*brace+3*hit,2*recoil);
		turn(index("Chest"),5*brace-9*recoil+4*sink,5*recoil-5*haul,5*brace-6*haul);
		turn(index("Head"),-9*brace-17*recoil+12*haul,7*hit,-9*hit+4*haul);
		turn(index("Luparm_orbit"),-18*hit+10*haul,7*hit,-13*sink);
		turn(index("Ruparm_orbit"),-21*hit+12*haul,-5*hit,10*sink);
		const int belly=index("Belly");
		if ( belly>0 && links[belly]>=0 ) pose[belly].t+=idVec3(-4*hit+2*sink+4*haul,1.3f*sink,.9f*hit)*m[links[belly]].ToMat3().Transpose()*tail;
		return;
	}
	if ( kind==idAI::GLORY_SNAP ) {
		const float rise=ease(90,381), seat=ease(381,485), fight=ease(511,696), snap=ease(710,815);
		const float drop=ease(742,815);
		// Share the torsion between the spine, low neck and skull, not the jaw.
		turn(index("waist"),-5*rise+7*seat,6*fight-10*snap,3*fight);
		turn(index("chest"),-7*rise+8*seat+4*drop,8*fight-19*snap,-4*fight+12*snap);
		turn(index("loneck"),-8*rise+7*seat,13*fight-35*snap,6*fight-18*snap);
		turn(index("neck"),-4*rise+5*seat-10*snap,10*fight-40*snap,4*fight-22*snap);
		turn(index("head"),-3*seat+4*fight-7*snap,7*fight-31*snap,6*fight-21*snap);
		turn(index("jaw"),13*rise+9*fight-19*snap,0,0);
		turn(index("luparm"),-42*seat+17*drop,8*seat,10*fight);
		turn(index("ruparm"),-33*seat+23*drop,-12*seat,-13*fight);
		turn(index("lloarm"),-22*fight,11*seat,0);
		turn(index("rloarm"),-30*fight,-14*seat,0);
		return;
	}
	if ( kind==idAI::GLORY_EYE ) {
		const float catchUp=ease(104,288), snap=ease(346,398), seat=ease(393,476), drag=ease(490,659);
		turn(index("Body"),-4*catchUp+5*drag,2*catchUp,-4*drag);
		turn(index("Head"),3*catchUp-11*snap+7*seat,6*snap-4*seat+2*drag,-5*snap-5*drag);
		turn(index("Jaw"),8*catchUp+21*snap+10*drag,0,0);
		turn(index("Ltentacle1"),-14*drag,22*snap,-8*drag);
		turn(index("Rtentacle1"),-19*snap,-14*drag,9*snap);
		return;
	}
	if ( kind==idAI::GLORY_KNEE ) {
		const int body=index("Body");
		if ( body<1 || links[body]<0 ) return;
		const float catchUp=ease(83,267), resist=ease(216,313)*(1-ease(314,406));
		const float fold=ease(283,559), snap=ease(473,558);
		turn(index("Waist1"),3*catchUp+11*fold,2*catchUp,-2*fold);
		turn(index("Chest"),-5*resist+22*fold,5*resist-3*fold,3*catchUp-5*fold);
		turn(index("Neck"),-7*catchUp+9*fold,0,0);
		turn(index("Head"),-9*catchUp+9*fold-12*snap,3*resist,-4*catchUp+3*snap);
		turn(index("Jaw"),8*catchUp+12*fold-18*snap,0,0);
		turn(index("Luparm"),-26*catchUp+21*fold,12*fold,-21*resist);
		turn(index("Ruparm"),-19*catchUp+25*fold,-17*fold,18*resist);
		const idVec3 drop=idVec3(1.7f*catchUp-2.7f*fold,1.1f*resist,-1.7f*catchUp-10.8f*fold)*tail;
		pose[body].t+=drop*m[links[body]].ToMat3().Transpose();
		// Lower the pelvis into the grab while keeping each foot in its own stance.
		for ( int i=0;i<2;++i ) {
			const int thigh=index(i?"Rupleg":"Lupleg"), knee=index(i?"Rloleg":"Lloleg"), ankle=index(i?"Rankle":"Lankle");
			if ( thigh<1 || links[thigh]<0 || knee<=thigh || ankle<=knee || links[knee]!=thigh || links[ankle]!=knee ) continue;
			const idVec3 hip=m[thigh].ToVec3(), upper=m[knee].ToVec3()-hip, lower=m[ankle].ToVec3()-m[knee].ToVec3();
			idVec3 aim=m[ankle].ToVec3()-hip-drop;
			const float a=upper.Length(),b=lower.Length(),reach=aim.Normalize();
			if ( a<1 || b<1 || reach<1 ) continue;
			const float length=idMath::ClampFloat(idMath::Fabs(a-b)+.02f,a+b-.02f,reach);
			const float mid=.5f*(length+(a*a-b*b)/length);
			idVec3 pole(1,i?-.38f:.38f,0);
			pole-=aim*(aim*pole); pole.Normalize();
			const idVec3 bend=aim*mid+pole*idMath::Sqrt(Max(0.f,a*a-mid*mid));
			const idMat3 top=m[thigh].ToMat3()*RiseSwing(upper,bend);
			const idMat3 shin=m[knee].ToMat3()*RiseSwing(lower,aim*length-bend);
			auto blend=[&](int joint,const idMat3 &rot) {
				idQuat q;
				pose[joint].q=q.Slerp(pose[joint].q,rot.ToQuat(),catchUp*tail);
			};
			blend(thigh,top*m[links[thigh]].ToMat3().Transpose());
			blend(knee,shin*top.Transpose());
			blend(ankle,m[ankle].ToMat3()*shin.Transpose());
		}
		return;
	}
	if ( kind==idAI::GLORY_REVENANT ) {
		const int tube=args.GetInt("reprisal_pair_tube","-1");
		const float s=tube==1?-1.f:1.f, brace=ease(66,269), turnIn=.33f*ease(210,315)-.07f*ease(315,364)+.74f*ease(364,518);
		turn(index("Chest"),4*brace+6*turnIn,s*(-8*brace+13*turnIn),s*(-6*brace+7*turnIn));
		turn(index("Head"),-9*brace-4*turnIn,-s*16*turnIn,9*s*brace);
		turn(index("Jaw"),25*turnIn,0,0);
		if ( tube>=0 ) {
			// Aim the actual barrel at the moving skull, with the pivot still on its shoulder.
			RiseMatrices(rig,pose,m);
			const int gun=index(tube?"r_gun":"l_gun"), head=index("Head");
			if ( head>0 && gun>0 && links[gun]>=0 ) {
				const idMat3 local=m[gun].ToMat3();
				idVec3 from=idVec3(0,-.06f,.9982f)*local;
				idVec3 to=m[head].ToVec3()-m[gun].ToVec3()+idVec3(2,0,1.4f);
				to.Normalize(); from.Normalize();
				idVec3 axis=from.Cross(to);
				if ( axis.Normalize()>.001f ) {
					const float angle=RAD2DEG(idMath::ACos(idMath::ClampFloat(-1,1,from*to)));
					pose[gun].q=(local*idRotation(vec3_origin,axis,angle*turnIn*tail).ToMat3()*m[links[gun]].ToMat3().Transpose()).ToQuat();
				}
			}
		}
		return;
	}
	if ( kind==idAI::GLORY_PINKY ) {
		if ( action==3 ) {
			const float grip=ease(186,336), load=ease(326,551), hit=ease(546,616);
			turn(index("Chest"),6*grip+4*load-9*hit,4*grip,-2*load);
			turn(index("Head"),-7*grip+10*load-24*hit,-3*load,4*hit);
			turn(index("Jaw"),16*grip+11*load-26*hit,2*load,6*hit);
			turn(index("Chin"),9*load-7*hit,-3*hit,2*hit);
			return;
		}
		const float lever=ease(217,404), wrench=ease(405,558), snap=ease(553,614);
		turn(index("Chest"),3*lever-6*wrench,4*lever,-3*wrench);
		turn(index("Head"),-5*lever-11*wrench-6*snap,-3*wrench,-5*lever);
		turn(index("Jaw"),11*lever+22*wrench+23*snap,2*wrench,6*snap);
		turn(index("Chin"),5*wrench+14*snap,-6*snap,3*snap);
		return;
	}
	if ( kind==idAI::GLORY_CHAIN ) {
		const float bite=ease(217,294), sweep=ease(291,612), jerk=idMath::Sin(t*.102f)*bite;
		turn(index("Waist"),11*bite+6*sweep+jerk,-12*bite+26*sweep,8*bite-17*sweep);
		turn(index("Chest"),-9*bite+jerk,9*bite-11*sweep,-4*bite);
		turn(index("Head"),-19*bite+5*sweep,7*sweep,9*bite);
		turn(index("Luparm"),-30*bite,9*bite,17*bite);
		turn(index("Ruparm"),-35*bite,-9*bite,-17*bite);
		return;
	}
	if ( kind==idAI::GLORY_MAGGOT ) {
		// Fingers settle first, the two necks resist with a slight offset.
		// Bring both skulls to contact, with no scaling of the jaw bones.
		const float catchUp=ease(90,330), draw=ease(274,435), snap=ease(434,562);
		turn(index("chest"),-20*catchUp+6*snap,3*draw-4*snap,2*catchUp-3*snap);
		RiseMatrices(rig,pose,m);
		for ( int i=0; i<2; ++i ) {
			const int neck=index(i?"Rneck":"Lneck"), skull=index(i?"Rhead":"Lhead");
			if ( neck<1 || skull<1 ) continue;
			const float s=i?-1.f:1.f, brace=ease(200+i*23,357+i*23);
			turn(neck, -23*brace+16*snap, s*(15*draw-42*snap),s*(6*brace-16*snap));
			turn(skull, -11*brace+4*draw-12*snap, s*(7*draw-20*snap),s*(8*brace-30*snap));
			pose[neck].t+=idVec3(1.7f*draw,s*(1.15f*draw-2.95f*snap),.9f*brace-.8f*snap)*m[links[neck]].ToMat3().Transpose()*tail;
		}
	} else if ( kind==idAI::GLORY_BACKFIRE ) {
		const float raise=ease(5,280), wind=ease(162,374), shove=ease(379,535);
		turn(index("chest"), -10*raise+6*shove, -14*wind+18*shove, 7*wind-5*shove);
		turn(index("neck"),-17*raise+13*wind-27*shove,-12*wind+10*shove,6*shove);
		RiseMatrices(rig,pose,m);
		const int head=index("head");
		if ( head<1 ) return;
		const idVec3 wrist=m[head].ToVec3()+idVec3(11.f+3.f*wind-6.5f*shove,-15.f+4.f*wind+10.f*shove,-7.f+8.f*wind-3.4f*shove);
		ReachHand(rig,pose,m,true,wrist,idVec3(.05f,-1,-.70f),idVec3(.15f,.45f,.85f),raise*tail);
	} else if ( kind==idAI::GLORY_IMPALER ) {
		const int style=args.GetInt("reprisal_pull_motion");
		if ( style==idAI::PULL_IMP ) {
			const float lunge=ease(4,193), block=ease(158,281), fold=ease(252,439);
			turn(index("waist"),-6*lunge+21*fold,10*lunge-16*block,-8*lunge+15*fold);
			turn(index("chest"),-7*lunge+24*fold,11*lunge-30*block+9*fold,9*block);
			turn(index("neck"),-6*lunge-11*block+38*fold,11*lunge-34*block,15*block);
			RiseMatrices(rig,pose,m);
			const int head=index("head");
			if ( head>0 ) ReachHand(rig,pose,m,true,m[head].ToVec3()+
				idVec3(10+11*lunge-19*block,-20+19*lunge-24*block,-5+10*lunge-20*fold),
				idVec3(.05f,-1,-.70f),idVec3(.15f,.45f,.85f),lunge*(1-.82f*fold)*tail);
			return;
		}
		if ( style==idAI::PULL_GUARD ) {
			const float duck=ease(0,177), rip=ease(175,290), hit=ease(297,379);
			turn(index("waist"),8*duck-12*hit,10*duck-23*rip,-9*rip);
			turn(index("chest"),11*duck-14*rip-16*hit,-9*duck+25*rip-31*hit,14*duck-23*rip);
			turn(index("loneck"),7*duck-15*hit,24*rip-35*hit,10*rip);
			RiseMatrices(rig,pose,m);
			const int chest=index("chest");
			if ( chest>0 ) ReachHand(rig,pose,m,false,m[chest].ToVec3()+idVec3(10,9-9*duck+10*rip,12-7*rip),
				idVec3(-.25f,1,-1),idVec3(.4f,-.5f,.2f),duck*(1-.88f*hit)*tail);
			return;
		}
		if ( style==idAI::PULL_TWINS ) {
			const float haul=ease(0,160), tug=ease(160,280), cut=ease(269,349);
			turn(index("chest"),-13*haul+11*cut,-11*haul+20*tug-19*cut,6*haul-12*tug);
			RiseMatrices(rig,pose,m);
			for ( int i=0;i<2;++i ) {
				const float f=i?-1.f:1.f, recoil=ease(246+43*i,337+19*i);
				turn(index(i?"Rneck":"Lneck"),-12*haul+20*recoil,f*(9*tug-28*recoil),f*(10*haul-21*recoil));
				turn(index(i?"Rhead":"Lhead"),9*haul-16*tug,-f*17*recoil,f*13*tug);
			}
			return;
		}
		// Follow the inertia of the last cable stroke into an upward check.
		const float pull=ease(0,177), lift=ease(185,323);
		turn(index("waist"), 9*pull-9*lift, 6*pull-9*lift, -4*pull);
		turn(index("chest"), 7*pull-13*lift, -9*pull+6*lift, 6*pull);
		int neck=index("neck");
		if ( neck<1 ) neck=index("loneck");
		turn(neck,-5*pull-18*lift,4*lift,-9*lift);
	}
}
static void ShapeGloryStagger( idEntity &actor, const idDeclModelDef &rig, int now, idJointQuat *pose ) {
	const idDict &args = actor.spawnArgs;
	const int count = rig.Joints().Num();
	// The last sample also seeds the ragdoll at the instant of death.
	if ( count < 5 || count > 256 ) return;
	const float age = now - args.GetInt("reprisal_daze_start");
	const float weight = RiseEase(age / 270.f) * RiseEase((args.GetInt("reprisal_daze_end") - now) / 210.f);
	if ( weight <= 0.f ) return;
	const int kind = args.GetInt("reprisal_daze_kind");
	const bool guard = kind == idAI::GLORY_ZSEC, imp = kind == idAI::GLORY_IMP;
	const float side = (actor.entityNumber & 1) ? 1.f : -1.f;
	const float phase = age * (imp ? .0068f : guard ? .0049f : .0041f);
	const float sway = side * (idMath::Sin(phase) + .25f*idMath::Sin(phase*1.6f));
	const float dip = idMath::Sin(phase*1.83f-.35f);
	const float sag = RiseEase((age-100.f)/210.f) * (1.f-RiseEase((age-310.f)/325.f));
	idJointMat *m = (idJointMat *)_alloca16(count*sizeof(idJointMat));
	RiseMatrices(rig,pose,m);
	const int *parents = rig.JointParents();
	auto bend = [&](const char *name, float pitch, float yaw, float roll) {
		const jointInfo_t *bone = rig.FindJoint(name);
		if ( !bone || bone->num < 1 ) return false;
		const int j = bone->num;
		const idMat3 delta = idAngles(weight*pitch, weight*yaw, weight*roll).ToMat3();
		pose[j].q = (m[j].ToMat3()*delta*m[parents[j]].ToMat3().Transpose()).ToQuat();
		return true;
	};
	if ( args.FindKey("reprisal_pin_actor") ) {
		// Rib cage catches the rim. The knees yield, then the chin snaps
		// forward. Small uneven shoulder pushes sell resistance on the hold.
		const float recoil=RiseEase((age-104)/98.f)*(1.f-RiseEase((age-225)/234.f));
		const float sag=RiseEase((age-165)/240.f);
		const float twist=side*idMath::Sin(age*.014f);
		bend("waist",-6*recoil+6*sag,2*twist,2*sway);
		bend("chest",-10*recoil-6*sag,6*sway-5*twist,3*dip);
		if ( !bend("loneck",-13*recoil+8*sag,9*twist,6*sway) ) bend("neck",-12*recoil+9*sag,8*twist,4*dip);
		bend("Luparm",-28-8*dip,15,28+11*twist);
		bend("Ruparm",-22+6*twist,-12,-29+9*dip);
		bend("Lloarm",-21-7*twist,-10,0);
		bend("Rloarm",-14+6*dip,9,0);
		bend("Lupleg",-10*sag,0,0); bend("Lloleg",14*sag,0,0);
		bend("Rupleg",-6*sag,0,0); bend("Rloleg",10*sag,0,0);
		return;
	}
	if ( kind==idAI::GLORY_EYE ) {
		bend("Head",-9+2*dip,2*sway,-3*sway);
		bend("Jaw",12+5*dip,0,0);
		bend("Ltentacle1",9*sway,5*dip,0);
		bend("Rtentacle1",-9*sway,-5*dip,0);
		return;
	}
	if ( kind==idAI::GLORY_GUT || kind==idAI::GLORY_SNAP ) {
		const bool knight=kind==idAI::GLORY_SNAP;
		bend("Waist",knight?5.f:2.f,1.7f*sway,1.8f*sway);
		bend("Chest",(knight?9.f:6.f)+2*dip,3*sway,2*sway);
		bend("Head",12+3*dip,4*sway,-3*sway);
		bend("Jaw",10+2*dip,0,0);
		return;
	}
	if ( kind==idAI::GLORY_REVENANT || kind==idAI::GLORY_PINKY ) {
		const bool pod=kind==idAI::GLORY_REVENANT;
		bend("Chest",pod?10+2*dip:3+1*dip,4*sway,4*sway);
		bend("Head",pod?14+3*dip:3*dip,3*sway,-4*sway);
		bend("Jaw",11+3*dip,0,0);
		return;
	}
	if ( kind == idAI::GLORY_MAGGOT ) {
		bend("waist",3.f+1.6f*dip,3.f*sway,4.f*sway);
		bend("chest",1.f+dip,-3.f*side,2.f*sway);
		bend("Lneck",-7.f+4.f*dip,4.f+4.f*sway,7.f);
		bend("Rneck",-5.f-4.f*dip,-6.f-4.f*sway,-8.f);
		bend("Luparm",7.f+dip,0,-6.f);
		bend("Ruparm1",9.f-dip,0,6.f);
		return;
	}
	// Follow the preparatory hand or shin contact with the torso only. No
	// root motion: a guard cannot slide through the wall or leave strike range.
	const int setup=args.GetInt("reprisal_setup_hit","-1");
	const float elapsed=now-setup;
	const float recoil=setup>0 ? RiseEase(elapsed/85.f)*(1.f-RiseEase((elapsed-95.f)/285.f)) : 0.f;
	const bool low=recoil>0 && args.GetBool("reprisal_setup_low");
	bend("waist", (imp?6.f:10.f)+3.f*dip+4.f*sag+(low?7.f:-6.f)*recoil, 4.f*sway+(low?-9.f:6.f)*recoil, (guard?4.f:7.f)*sway+4.f*recoil);
	bend("chest", (guard?12.f:8.f)+4.f*dip+(low?5.f:-8.f)*recoil, -6.f*side+5.f*dip+5.f*recoil, 2.f*side+3.f*sway);
	const float bow = (imp?20.f:24.f)+4.f*idMath::Sin(phase-.65f)+6.f*sag;
	if ( !bend("loneck",bow,-3.f*sway,3.f*side) && !bend("neck",bow,-3.f*sway,3.f*side) &&
	     !bend("loneckcontrol",bow,-3.f*sway,3.f*side) )
		bend("head",bow,-3.f*sway,3.f*side);
	// Keep the guard's two-handed grip. Loose arms lag the spine in opposite phases.
	bend("shoulders",guard?16.f:3.f, -5.f*sway, -3.f*dip);
	if ( !guard ) {
		bend("Luparm", 12.f+6.f*dip, -6.f, -8.f+3.f*sway);
		bend("Ruparm", 8.f-5.f*dip, 5.f, 7.f+3.f*sway);
	}
}

// We layer offsets onto the sampled animation, never the previous frame.
// Launch sockets, the trajectory of the feet and the actual contact clocks
// still come from the original clip and the AI movement controller.
static void ShapeDemonReaction(idEntity &actor,const idDeclModelDef &rig,int now,idJointQuat *pose) {
	const idDict &a=actor.spawnArgs;
	const int kind=a.GetInt("reprisal_trauma_pose");
	const int step=now-a.GetInt("reprisal_cast_slide","-2000"), rush=now-a.GetInt("reprisal_rush_ms","-4000");
	const int age=now-a.GetInt("reprisal_trauma_start","-2000");
	const bool sideStep=step>=0 && step<715 && !a.GetInt("remake_sever_mask");
	const bool lunging=rush>=0 && rush<2750 && !a.FindKey("reprisal_injury_limp") && !a.GetInt("remake_sever_mask");
	if ( !sideStep && !lunging && (!kind || age<0 || (kind>=3 && kind<=5 && age>865)) ) return;
	const int count=rig.Joints().Num();
	if ( count<2 || count>512 ) return;
	idJointMat *m=(idJointMat *)_alloca16(count*sizeof(idJointMat));
	RiseMatrices(rig,pose,m);
	const int *parents=rig.JointParents();
	auto tilt=[&](const char *name,float pitch,float yaw,float roll) {
		const jointInfo_t *j=rig.FindJoint(name);
		if ( !j || j->num<1 || parents[j->num]<0 ) return;
		const int i=j->num;
		pose[i].q=(m[i].ToMat3()*idAngles(pitch,yaw,roll).ToMat3()*m[parents[i]].ToMat3().Transpose()).ToQuat();
	};
	auto beat=[](float t,float start,float peak,float hold,float end) {
		return RiseEase((t-start)/(peak-start))*(1-RiseEase((t-hold)/(end-hold)));
	};
	const float snap=beat(age,0,85,129,372)-.37f*beat(age,163,318,369,596)+.11f*beat(age,422,583,597,819);
	const float recoil=beat(age,15,140,246,624);
	const float hold=RiseEase((age-163)/390.f);
	if ( kind==1 ) {
		const float roll=idMath::Sin(age*.008f), scan=idMath::Sin(age*.013f+.62f);
		tilt("Body2",-12*snap+3*hold*scan,11*recoil+6*hold*roll,17*snap+9*hold*roll);
		tilt("Head",-14*recoil+3*scan*hold,-21*snap-10*hold*scan,-9*recoil-4*hold*roll);
		tilt("Jaw",19*recoil+3*hold,0,0);
		tilt("Ltentacle2",0,15*recoil,-14*snap);
		tilt("Rtentacle2",0,-12*recoil,10*snap);
	} else if ( kind==2 ) {
		const idAnimBlend *clip=actor.GetAnimator()->CurrentAnim(ANIMCHANNEL_TORSO);
		const float wind=clip->AnimNum() && strstr(clip->AnimName(),"melee")?beat(now-clip->GetStartTime(),0,131,187,344):0;
		const float hit=beat(now-a.GetInt("reprisal_barge_hit","-1000"),-36,53,98,364);
		tilt("Chest",-9*snap+6*hold+7*wind-5*hit,-9*recoil-14*wind+19*hit,11*snap-8*wind+8*hit);
		tilt("Head",-14*snap+8*hold+7*wind,14*recoil+15*wind-12*hit,8*recoil+7*hold);
		tilt("Jaw",9*recoil+8*hold,0,8*hold);
		tilt("LShldr",0,-8*wind+16*hit,-5*hit);
	} else if ( kind==3 || kind==4 ) {
		const float s=kind==3?1.f:-1.f;
		tilt("Waist",5*recoil,-s*9*snap,s*7*recoil);
		tilt("Chest",-11*snap,s*19*recoil,s*13*snap);
		tilt("Head",15*recoil,-s*16*recoil,-s*7*snap);
		tilt(kind==3?"Rshldr":"Lshldr",9*snap,s*12*snap,-s*17*recoil);
	} else if ( kind==5 ) {
		tilt("Spine_1",-6*recoil,0,-5*snap);
		tilt("Head",13*recoil,9*snap,0);
		tilt("Belly",6*snap,0,0);
	} else if ( kind==6 ) {
		const float snarl=beat(age,76,250,425,854);
		tilt("Waist",-8*snap+6*hold,0,-5*snap);
		tilt("Chest",-14*snarl+8*hold,8*snap,6*recoil);
		tilt("Head",-16*snarl-6*hold,-12*snap,0);
		tilt("Jaw",22*snarl+5*hold,0,0);
		tilt("Lshldr",-8*snarl,16*snarl-4*hold,11*snarl);
		tilt("Rshldr",-8*snarl,-16*snarl+4*hold,-11*snarl);
	}
	if ( sideStep ) {
		const float s=a.GetInt("reprisal_cast_side");
		const float load=beat(step,0,78,130,295), plant=beat(step,287,469,492,706);
		const float arc=beat(step,0,145,285,510)-.63f*plant;
		const float first=beat(step,14,132,174,321), second=beat(step,250,374,418,563);
		tilt("Hips",0,-4*s*arc,6*s*(plant-load));
		tilt("Waist",5*(load+plant),6*s*arc,-12*s*arc);
		tilt("Chest",0,-4*s*arc,6*s*arc);
		for ( int i=0;i<2;++i ) {
			const float lift=(i==0)==(s>0)?first:second;
			tilt(i?"Rupleg":"Lupleg",-12*lift,0,-8*s*lift);
			tilt(i?"Rloleg":"Lloleg",22*lift,0,6*s*lift);
			tilt(i?"Rankle_r":"Lankle_r",-10*lift,0,2*s*lift);
		}
	}
	if ( lunging ) {
		const float b=beat(rush,0,288,2130,2750), swing=b*idMath::Sin(rush*.014f);
		tilt("Waist",8*b,0,3*swing);
		tilt("Chest",10*b,7*swing,2*swing);
		tilt("Head",-10*b,-5*swing,3*b);
		tilt("Luparm",-12*b-7*swing,0,3*b);
		tilt("Ruparm",-10*b+7*swing,0,-3*b);
	}
}

static void ShapeWounds( idEntity &actor, const idDeclModelDef &rig, int now, idJointQuat *pose ) {
	const idDict &args = actor.spawnArgs;
	const int count = rig.Joints().Num();
	if ( count < 4 || count > 256 || gameLocal.inCinematic || args.GetInt("reprisal_crawl_stage") ||
	     args.GetInt("reprisal_trample_down") || args.GetInt("reprisal_trample_rise") ) return;
	const int start = args.GetInt("reprisal_dragon_panic","-1");
	const int release = args.GetInt("reprisal_dragon_release");
	const float burn = start >= 0 ? RiseEase((now-start)/104.0f)*(release ? RiseEase((release-now)/150.0f) : 1.0f) : 0;
	const int age = now-args.GetInt("reprisal_injury_start","-1000");
	const int step = now-args.GetInt("reprisal_injury_step","-500");
	const int side = args.GetInt("reprisal_injury_limp");
	const float moving = side && step>=0 ? RiseEase((195-step)/115.0f) : 0;
	const int span = args.GetInt("reprisal_injury_span","320");
	const int slam=args.GetInt("reprisal_imp_contact_end")-now;
	const float grip=actor.health>0 ? args.GetFloat("reprisal_wound_weight") : 0.f;
	const int recoil=now-args.GetInt("reprisal_recoil_at","-900");
	const bool braceShot=actor.health>0 && recoil>=30 && recoil<559 && args.GetBool("reprisal_recoil_moving") &&
		args.GetInt("reprisal_recoil_end")>now;
	if ( !braceShot && burn <= 0 && slam<=0 && !moving && grip<=0 && (age<0 || age>span) ) return;
	auto index = [&](const char *name) { const jointInfo_t *j=rig.FindJoint(name); return j ? (int)j->num : -1; };
	const int reaction = burn > 0 ? args.GetInt("reprisal_dragon_pose") : idAI::BURN_BOTH;
	const bool hitHeavy=age>=0 && age<span && args.GetInt("rp_brace_at","-9000")==now-age && burn<=0;
	const bool heavy = reaction == idAI::BURN_CGUN || (hitHeavy && index("waist")<1 && index("spine_3")>0);
	const int waist=index(heavy ? "spine_1" : "waist"), chest=index(heavy ? "spine_3" : "chest");
	const int shoulders=index(heavy ? "spine_5" : "shoulders");
	int neck=index(heavy ? "neck_1" : "loneck");
	if ( neck < 1 ) neck = index("loneckcontrol");
	if ( neck < 1 && (span > 320 || slam>0) ) neck = index("neck");
	if ( waist < 1 || chest < 1 ) return;
	const int *parents = rig.JointParents();
	idJointMat *m = (idJointMat *)_alloca16(count*sizeof(idJointMat));
	RiseMatrices(rig,pose,m);
	auto tilt = [&](int id,float pitch,float yaw,float roll) {
		if ( id < 1 ) return;
		pose[id].q = (m[id].ToMat3() * idAngles(pitch,yaw,roll).ToMat3() * m[parents[id]].ToMat3().Transpose()).ToQuat();
	};
	const int missing = args.GetInt("remake_sever_mask");
	if ( hitHeavy ) {
		// Chest compression, delayed head/shoulder follow-through, counter
		// rotation and a slow settle. All bones stay relative to the live pose.
		const idVec3 d=args.GetVector("reprisal_injury_turn");
		const float force=idMath::ClampFloat(.72f,1.32f,args.GetInt("reprisal_injury_damage")/78.f);
		auto pulse=[&](float delay) {
			const float x=(age-delay)/(span-delay);
			return force*(RiseEase(x/.19f)-1.16f*RiseEase((x-.19f)/.42f)+.16f*RiseEase((x-.61f)/.39f));
		};
		const float hit=pulse(0), brace=pulse(44), lag=pulse(72);
		tilt(waist,4.7f*brace*d.x,-3.6f*brace*d.z,-5.f*brace*d.y);
		tilt(chest,9.3f*hit*d.x,-9.f*hit*d.z,-9.f*hit*d.y);
		if ( neck<1 ) neck=index("head");
		tilt(neck,7.f*lag*d.x-3.f*hit*d.x,-4.f*lag*d.z,-5.f*lag*d.y);
		for ( int i=0;i<2;++i ) {
			const float side=i?-1.f:1.f;
			if ( missing & (i?4:2) ) continue;
			const float load=brace*(.55f+side*d.z*.44f);
			tilt(index(i?"ruparm":"luparm"),5*load*d.x,-5*load*side,side*4*load);
		}
		return;
	}
	if ( slam > 0 && slam <= 128 ) {
		// The pelvis continues to slide while the shoulder line stops.
		const idVec3 n=args.GetVector("reprisal_imp_contact_normal")*actor.GetRenderEntity()->axis.Transpose();
		const float t=1.0f-slam/128.0f;
		const float hit=RiseEase(t/.42f)-.86f*RiseEase((t-.42f)/.58f);
		const float tuck=RiseEase((t-.35f)/.65f);
		if ( now-args.GetInt("reprisal_parried_at","-1000")<=128 ) {
			// Wrists rebound first, the chin follows the shoulders, then
			// tuck the legs under the hips for the hand-off to physics.
			const float spread=RiseEase(t/.33f)-.36f*tuck;
			tilt(waist,-9*hit+15*tuck,6*spread,-4*spread);
			tilt(chest,-19*hit-8*tuck,-8*spread,5*spread);
			tilt(neck,-15*hit+12*tuck,5*spread,0);
			for ( int i=0;i<2;++i ) {
				const float s=i ? -1.f : 1.f;
				tilt(index(i?"Ruparm":"Luparm"),-17*spread,19*s*spread,32*s*spread);
				tilt(index(i?"Rloarm":"Lloarm"),-15*tuck,7*s*hit,0);
				tilt(index(i?"Rupleg":"Lupleg"),-(i?15:24)*tuck,0,0);
				tilt(index(i?"Rloleg":"Lloleg"),28*tuck,0,0);
			}
			return;
		}
		tilt(waist,-9*n.x*hit,4*n.y*hit,9*n.y*hit);
		tilt(chest,-12*n.x*hit+10*tuck,10*n.y*hit,14*n.y*hit);
		tilt(neck,-8*n.x*hit+17*tuck,0,9*n.y*hit);
		tilt(index("Luparm"),-7*hit,8*hit,20*hit);
		tilt(index("Ruparm"),-7*hit,-8*hit,-20*hit);
		return;
	}
	if ( braceShot && burn<=0 ) {
		// Transfer the impulse from chest to hips. The chin trails the initial
		// hit, then the weight catches up before the legs recover their stance.
		const idVec3 hit=args.GetVector("reprisal_recoil_dir")*actor.GetRenderEntity()->axis.Transpose();
		const float t=float(recoil-30);
		const float mass=idMath::ClampFloat(.42f,1.f,args.GetInt("reprisal_injury_damage")/45.f);
		auto curve=[&](float delay,float peak,float settle,float reverse){
			const float s=t-delay;
			return mass*(RiseEase(s/peak)-(1.f+reverse)*RiseEase((s-peak)/(settle-peak))+
				reverse*RiseEase((s-settle)/(529.f-delay-settle)));
		};
		const float snap=curve(0,83,276,.24f);
		const float plant=curve(46,111,279,.19f);
		const float trail=curve(52,104,311,.18f);
		tilt(waist,7.0f*hit.x*plant,3.8f*hit.y*plant,-7.2f*hit.y*plant);
		tilt(chest,10.5f*hit.x*snap,10.f*hit.y*snap,-10.0f*hit.y*snap);
		tilt(shoulders,2.f*snap*hit.x,4.5f*hit.y*snap,-2.f*hit.y*snap);
		tilt(neck,hit.x*(8.f*trail-6.f*snap),-4.1f*hit.y*trail,5.f*hit.y*trail);
		return;
	}
	if ( burn <= 0 ) {
		const float power=idMath::ClampFloat(.23f,1.0f,args.GetInt("reprisal_injury_damage")/43.0f);
		const bool detailed=age>=0 && age<span && span>320;
		const float phase=age/(span>320 ? float(span) : 218+102*power);
		const float kick=RiseEase(phase/.24f)-1.21f*RiseEase((phase-.24f)/.41f)+.21f*RiseEase((phase-.65f)/.35f);
		const float cycle=args.GetFloat("reprisal_injury_cycle")+step*args.GetFloat("reprisal_injury_rate");
		const float load=moving*(.5f+.5f*side*idMath::Sin(cycle*idMath::TWO_PI));
		const int support=args.GetInt("reprisal_injury_hand");
		const int hold=args.GetInt("reprisal_injury_hold")-now;
		const float brace=moving*RiseEase((465-hold)/129.0f)*RiseEase(hold/138.0f);
		const float bank=side*load*8.0f-9.0f*support*brace;
		const idVec3 impulse=args.GetVector("reprisal_injury_turn");
		idVec3 hit=impulse*(power*kick);
		float catchWeight=0.0f;
		int palmSide=0;
		idVec3 wrist;
		float fold=0, head=0, lead=0;
		if ( detailed ) {
			// A fast local snap leads the spine. The chin lags the shoulder
			// and recovery rolls back through the chest before the hips.
			const float energy=idMath::Sqrt(power);
			const float snap=energy*(RiseEase(phase/.137f)-1.18f*RiseEase((phase-.14f)/.32f)+.18f*RiseEase((phase-.46f)/.39f));
			const float settle=energy*RiseEase((phase-.115f)/.21f)*(1-RiseEase((phase-.325f)/.64f));
			const int arm=args.GetInt("reprisal_hit_arm");
			const bool guard=args.GetBool("reprisal_hit_guard");
			head=args.GetBool("reprisal_hit_head") ? snap : -.29f*settle;
			lead=arm*snap;
			if ( args.GetBool("reprisal_hit_fold") ) fold=settle*Max(0.0f,-impulse.x);
			if ( arm && !guard && !(missing & (arm>0 ? (2|(1<<16)) : (4|(1<<17)))) ) {
				tilt(index(arm>0?"Luparm":"Ruparm"),15*snap,-arm*10*snap,arm*17*snap);
				tilt(index(arm>0?"Lloarm":"Rloarm"),-12*settle,arm*6*settle,0);
			}
			if ( shoulders>0 ) tilt(shoulders,3*snap*impulse.x,lead*(guard ? 5 : 10),-6*lead);
			if ( args.FindKey("reprisal_hit_plane") ) {
				const renderEntity_t &render=*actor.GetRenderEntity();
				const idMat3 local=render.axis.Transpose();
				const idVec3 normal=args.GetVector("reprisal_hit_plane")*local;
				wrist=(args.GetVector("reprisal_hit_anchor")-render.origin)*local;
				// Fade the contact if locomotion carries the actor past the wall.
				const float nearWall=RiseEase((36.0f-idMath::Fabs(wrist*normal))/6.0f)*RiseEase((48.0f-wrist.ToVec2().Length())/13.0f);
				const float contact=nearWall*RiseEase((phase-.12f)/.15f)*(1-RiseEase((phase-.48f)/.43f));
				hit += normal*(contact*(Max(0.0f,-hit*normal)*.74f+.27f*settle));
				head -= .55f*settle*contact;
				palmSide=args.GetInt("reprisal_hit_hand");
				if ( palmSide && !(missing & (palmSide>0 ? (2|(1<<16)) : (4|(1<<17)))) )
					catchWeight=contact*RiseEase((wrist.y*palmSide-6.0f)/8.0f)*RiseEase((-normal.y*palmSide-.27f)/.30f);
			}
		}
		const float breath=grip*(.86f+.14f*idMath::Sin((now-args.GetInt("reprisal_wound_at"))*.009f));
		const int wound=args.GetInt("reprisal_wound_side");
		tilt(waist,8*hit.x+5*load+11*fold+5*breath,-7*hit.z,bank-8*hit.y-3*wound*breath);
		tilt(chest,11*hit.x+2*load+13*fold+7*breath,-12*hit.z-4*hit.y+4*lead,-11*hit.y-3*hit.z);
		tilt(neck,7*hit.x-5*breath+15*head*impulse.x+4*fold,-5*hit.z-6*lead,3*hit.y-.42f*bank-15*head*impulse.y);
		if ( load > 0 ) {
			// A shorter step on the sore side. Counter-rotate below the knee
			// so the ankle stays under the actor instead of swinging forward.
			const bool demon=args.GetBool("reprisal_bad_leg");
			const float hitch=demon?load*1.72f:load;
			tilt(index(side>0 ? "Lupleg":"Rupleg"),-5*hitch,0,side*(hitch-load)*4);
			tilt(index(side>0 ? "Lloleg":"Rloleg"),10*hitch,0,0);
			if ( demon ) tilt(index(side>0 ? "Lankle":"Rankle"),-4*hitch,0,0);
		}
		if ( catchWeight > .001f ) {
			RiseMatrices(rig,pose,m);
			ReachHand(rig,pose,m,palmSide<0,wrist,idVec3(-.84f,.12f*palmSide,-1),idVec3(.36f,.12f*palmSide,1),catchWeight);
		} else if ( brace>0 && support && !(missing & (support<0 ? (4 | (1<<17)) : (2 | (1<<16)))) ) {
			const renderEntity_t &render=*actor.GetRenderEntity();
			const idVec3 palm=(args.GetVector("reprisal_injury_anchor")-render.origin)*render.axis.Transpose();
			if ( palm.y*support<6 || palm.LengthSqr()>Square(76.0f) ) return;
			RiseMatrices(rig,pose,m);
			ReachHand(rig,pose,m,support<0,palm,idVec3(-.84f,.12f*support,-1),idVec3(.36f,.12f*support,1),brace);
		} else if ( grip>0.f && wound ) {
			const bool guard=args.GetBool("reprisal_wound_guard");
			int arm=guard ? 1 : wound;
			const int lostLeft=2|(1<<16),lostRight=4|(1<<17);
			if ( !guard && (missing & (arm>0?lostLeft:lostRight)) ) arm=-arm;
			if ( missing & (arm>0?lostLeft:lostRight) ) return;
			RiseMatrices(rig,pose,m);
			const idVec3 rib=m[chest].ToVec3()+idVec3(8.7f+breath,2.7f*arm+2.f*wound,-3.3f-1.6f*breath);
			ReachHand(rig,pose,m,arm<0,rib,idVec3(-.65f,.7f*arm,-1),idVec3(.12f,-.89f*arm,.22f),.94f*grip);
		}
		return;
	}
	if ( burn > 0 && shoulders > 0 ) {
		// An immediate flinch, followed by alternating, unequally spaced
		// sweeps across the chest. Contact precedes the downward wipe.
		const float t = .001f*(now-start);
		const int left=index("Luparm"), right=index("Ruparm");
		if ( left < 1 || right < 1 ) return;
		const bool shield = reaction == idAI::BURN_SHIELD;
		const bool useRight = reaction == idAI::BURN_RIGHT || reaction == idAI::BURN_SAWYER;
		const bool both = reaction == idAI::BURN_BOTH;
		const bool freeLeft = !shield && !useRight && !(missing & (2 | (1<<16)));
		const bool freeRight = (both || useRight) && !(missing & (4 | (1<<17)));
		const float lead = freeLeft != freeRight ? (freeLeft ? 1.0f : -1.0f) : (actor.entityNumber & 1 ? -1.0f : 1.0f);
		const float sway = lead*idMath::Sin(7.7f*t);
		const float flinch = 1.0f-RiseEase((t-.072f)/.145f);
		const bool loaded = heavy || reaction == idAI::BURN_SAWYER;
		const float beat = t*(both ? 1.345f : loaded ? 1.48f : 1.78f)+.042f*idMath::Sin(9*t);
		const float shake = idMath::Sin(beat*idMath::TWO_PI);
		tilt(waist,burn*(4-19*flinch+5*idMath::Sin(11*t)),burn*7*sway,-9*burn*sway);
		tilt(chest,burn*((shield ? 9 : 3)-10*flinch),burn*lead*(shield ? 15 : 10)*shake,burn*3*sway);
		tilt(neck,burn*(9-19*flinch),burn*(-13*sway),burn*6*idMath::Cos(12*t));
		// Lower held equipment out of the wiping hand's arc. A shield carrier
		// has no free palm, so he rocks and shakes both arms apart instead.
		if ( shield ) {
			tilt(left,burn*(7-10*shake),burn*(14+6*sway),burn*(6+5*shake));
			tilt(right,burn*(14+8*shake),-burn*(18+5*sway),-burn*(6+5*shake));
			return;
		}
		if ( useRight ) tilt(left,burn*(8+3*shake),burn*(loaded ? 22 : 15),burn*8);
		else if ( !both ) tilt(right,burn*((heavy ? 12 : 17)-4*shake),-burn*17,-burn*9);
		RiseMatrices(rig,pose,m);
		const idVec3 clavicle = m[shoulders].ToVec3();
		idVec3 up = clavicle - m[chest].ToVec3();
		if ( up.Normalize()<1 ) return;
		idVec3 along = m[left].ToVec3()-m[right].ToVec3();
		if ( along.Normalize()<1 ) return;
		const idVec3 front = along.Cross(up);
		for ( int i=0; i<2; ++i ) {
			if ( i ? !freeRight : !freeLeft ) continue;
			const float side = i ? -1.0f : 1.0f;
			float p = beat+(side == lead ? .0f : .50f);
			p -= idMath::Floor(p);
			const float tap = RiseEase((p-.075f)/.205f)*(1-RiseEase((p-.43f)/.28f));
			const float wipe = RiseEase((p-.27f)/.32f)*(1-RiseEase((p-.67f)/.31f));
			const idVec3 out = clavicle + idVec3(11+3*sway,side*(17+3*idMath::Cos(15*t)),3+5*idMath::Sin(12*t+side)-9*wipe);
			const float depth = heavy || reaction == idAI::BURN_TENTACLE ? 13.0f : reaction == idAI::BURN_GUARD ? 12.0f : 10.4f;
			const idVec3 in = clavicle + front*depth + along*(side*(5-3*wipe)) - up*(5+9*wipe);
			ReachHand(rig,pose,m,i!=0,out+(in-out)*tap,idVec3(.2f,side*.86f,-1),
			            idVec3(.9f-1.1f*tap,-side*tap,.6f-wipe),burn);
		}
	}
}

bool idAnimator::SamplePresentationJoints( int time, idJointMat *output ) {
	idJointMat *simulationJoints = joints;
	const int simulationTime = lastTransformTime;
	const bool wasStopped = stoppedAnimatingUpdate;
	joints = output;
	const bool sampled = CreateFrame( time, true );
	joints = simulationJoints;
	lastTransformTime = simulationTime;
	stoppedAnimatingUpdate = wasStopped;
	return sampled;
}

bool idAnimator::CreateFrame( int currentTime, bool force ) {
	int					i, j;
	int					numJoints;
	int					parentNum;
	bool				hasAnim;
	bool				debugInfo;
	float				baseBlend;
	float				blendWeight;
	const idAnimBlend *	blend;
	const int *			jointParent;
	const jointMod_t *	jointMod;
	const idJointQuat *	defaultPose;

	static idCVar		r_showSkel( "r_showSkel", "0", CVAR_RENDERER | CVAR_INTEGER, "", 0, 2, idCmdSystem::ArgCompletion_Integer<0,2> );

	if ( gameLocal.inCinematic && gameLocal.skipCinematic ) {
		return false;
	}

	if ( !modelDef || !modelDef->ModelHandle() ) {
		return false;
	}

	if ( !force && !r_showSkel.GetInteger() ) {
		if ( lastTransformTime == currentTime ) {
			return false;
		}
		if ( lastTransformTime != -1 && !stoppedAnimatingUpdate && !IsAnimating( currentTime ) ) {
			return false;
		}
	}

	lastTransformTime = currentTime;
	stoppedAnimatingUpdate = false;

	if ( entity && ( ( g_debugAnim.GetInteger() == entity->entityNumber ) || ( g_debugAnim.GetInteger() == -2 ) ) ) {
		debugInfo = true;
		gameLocal.Printf( "---------------\n%d: entity '%s':\n", gameLocal.time, entity->GetName() );
		gameLocal.Printf( "model '%s':\n", modelDef->GetModelName() );
	} else {
		debugInfo = false;
	}

	// init the joint buffer
	if ( AFPoseJoints.Num() ) {
		// initialize with AF pose anim for the case where there are no other animations and no AF pose joint modifications
		defaultPose = AFPoseJointFrame.Ptr();
	} else {
		defaultPose = modelDef->GetDefaultPose();
	}

	if ( !defaultPose ) {
		//gameLocal.Warning( "idAnimator::CreateFrame: no defaultPose on '%s'", modelDef->Name() );
		return false;
	}

	numJoints = modelDef->Joints().Num();
	idJointQuat *jointFrame = ( idJointQuat * )_alloca16( numJoints * sizeof( jointFrame[0] ) );
	SIMDProcessor->Memcpy( jointFrame, defaultPose, numJoints * sizeof( jointFrame[0] ) );

	hasAnim = false;

	// blend the all channel
	baseBlend = 0.0f;
	blend = channels[ ANIMCHANNEL_ALL ];
	for( j = 0; j < ANIM_MaxAnimsPerChannel; j++, blend++ ) {
		if ( blend->BlendAnim( currentTime, ANIMCHANNEL_ALL, numJoints, jointFrame, baseBlend, removeOriginOffset, false, debugInfo ) ) {
			hasAnim = true;
			if ( baseBlend >= 1.0f ) {
				break;
			}
		}
	}

	// only blend other channels if there's enough space to blend into
	if ( baseBlend < 1.0f ) {
		for( i = ANIMCHANNEL_ALL + 1; i < ANIM_NumAnimChannels; i++ ) {
			if ( !modelDef->NumJointsOnChannel( i ) ) {
				continue;
			}
			if ( i == ANIMCHANNEL_EYELIDS ) {
				// eyelids blend over any previous anims, so skip it and blend it later
				continue;
			}
			blendWeight = baseBlend;
			blend = channels[ i ];
			const idPlayer *player = ( i == ANIMCHANNEL_TORSO && entity && entity->IsType(idPlayer::Type) ) ?
				static_cast<const idPlayer *>(entity) : NULL;
			for( j = 0; j < ANIM_MaxAnimsPerChannel; j++, blend++ ) {
				// Sample a visual substitute only. Preserve the live clip, its
				// frame commands, cross-fade weights and savegame timing.
				float pitch;
				const int ready = player ? player->ReaperSwitchPose( *blend, currentTime, pitch ) : 0;
				bool sampled;
				if ( ready ) {
					idAnimBlend pose( *blend );
					pose.animNum = ready;
					pose.animWeights[0] = Max( 0.f, pitch );
					pose.animWeights[1] = 1.f - idMath::Fabs( pitch );
					pose.animWeights[2] = Max( 0.f, -pitch );
					sampled = pose.BlendAnim( currentTime, i, numJoints, jointFrame, blendWeight, removeOriginOffset, false, debugInfo );
				} else {
					sampled = blend->BlendAnim( currentTime, i, numJoints, jointFrame, blendWeight, removeOriginOffset, false, debugInfo );
				}
				if ( sampled ) {
					hasAnim = true;
					if ( blendWeight >= 1.0f ) {
						// fully blended
						break;
					}
				}
			}

			if ( debugInfo && !AFPoseJoints.Num() && !blendWeight ) {
				gameLocal.Printf( "%d: %s using default pose in model '%s'\n", gameLocal.time, channelNames[ i ], modelDef->GetModelName() );
			}
		}
	}

	// blend in the eyelids
	if ( modelDef->NumJointsOnChannel( ANIMCHANNEL_EYELIDS ) ) {
		blend = channels[ ANIMCHANNEL_EYELIDS ];
		blendWeight = baseBlend;
		for( j = 0; j < ANIM_MaxAnimsPerChannel; j++, blend++ ) {
			if ( blend->BlendAnim( currentTime, ANIMCHANNEL_EYELIDS, numJoints, jointFrame, blendWeight, removeOriginOffset, true, debugInfo ) ) {
				hasAnim = true;
				if ( blendWeight >= 1.0f ) {
					// fully blended
					break;
				}
			}
		}
	}

	if ( AFPoseJoints.Num() && entity && entity->spawnArgs.FindKey("reprisal_rise_begin") ) {
		ShapeRise(*entity,*modelDef,currentTime,jointFrame);
	}
	// blend the articulated figure pose
	if ( BlendAFPose( jointFrame ) ) {
		if ( entity && entity->health<=0 && entity->spawnArgs.FindKey("reprisal_flex_at") ) {
			const int age=currentTime-entity->spawnArgs.GetInt("reprisal_flex_at");
			if ( age>=0 && age<385 ) {
				const float f=age/385.f;
				const float signal=idMath::Sin(f*idMath::PI)*(.6f+.4f*idMath::Sin(f*idMath::PI*4));
				const bool left=entity->spawnArgs.GetBool("reprisal_flex_left");
				for ( const char *name : { "index1","index2","index1a","index1b","index_base","index_mid","thumb1","thumb_base" } ) {
					const int joint=GetJointHandle(va("%c%s",left?'L':'R',name));
					if ( joint>0 && joint<numJoints ) jointFrame[joint].q=(idAngles(0,signal*(left?19.f:-19.f),6*signal).ToMat3()*jointFrame[joint].q.ToMat3()).ToQuat();
				}
			}
		}
		if ( entity && entity->spawnArgs.FindKey("reprisal_rise_begin") ) {
			PlantRiseHands(*entity,*modelDef,currentTime,jointFrame);
		}
		hasAnim = true;
	} else if ( hasAnim && entity && entity->IsType(idAI::Type) && entity->spawnArgs.FindKey("reprisal_seat_start") ) {
		ShapeLastStand(*entity,*modelDef,currentTime,jointFrame);
	} else if ( hasAnim && entity && entity->IsType(idAI::Type) && entity->spawnArgs.FindKey("reprisal_daze_kind") ) {
		ShapeGloryStagger(*entity,*modelDef,currentTime,jointFrame);
	} else if ( hasAnim && entity && entity->IsType(idAI::Type) && entity->spawnArgs.FindKey("reprisal_reel_pose") ) {
		ShapeReel(*entity,*modelDef,currentTime,jointFrame);
	} else if ( hasAnim && entity && entity->health>0 && entity->IsType(idAI::Type) &&
	            (entity->spawnArgs.FindKey("reprisal_frag_live") || entity->spawnArgs.FindKey("reprisal_frag_follow")) ) {
		guardPitch::Pose(entity->spawnArgs,*modelDef,currentTime,jointFrame);
	} else if ( hasAnim && entity && entity->IsType(idAI::Type) && (entity->spawnArgs.FindKey("reprisal_dragon_panic") ||
	            entity->spawnArgs.FindKey("reprisal_injury_start") || entity->spawnArgs.FindKey("reprisal_injury_limp") ||
	            entity->spawnArgs.FindKey("reprisal_imp_contact_end") || entity->spawnArgs.FindKey("reprisal_recoil_at")) ) {
		ShapeWounds(*entity,*modelDef,currentTime,jointFrame);
	} else if ( hasAnim && entity && entity->health>0 && entity->IsType(idAI::Type) && entity->spawnArgs.FindKey("rp_stage") ) {
		ShapeCoverRifle(*entity,*modelDef,currentTime,jointFrame);
	}

	if ( hasAnim && entity && entity->health>0 && entity->IsType(idAI::Type) &&
	     (entity->spawnArgs.FindKey("reprisal_trauma_pose") || entity->spawnArgs.FindKey("reprisal_cast_slide") ||
	      entity->spawnArgs.FindKey("reprisal_rush_ms")) && !entity->spawnArgs.FindKey("reprisal_daze_kind") &&
	     !entity->spawnArgs.FindKey("reprisal_pair_move") && !entity->spawnArgs.FindKey("reprisal_reel_pose") &&
	     !entity->spawnArgs.FindKey("reprisal_rise_begin") && !entity->spawnArgs.FindKey("reprisal_seat_start") ) {
		ShapeDemonReaction(*entity,*modelDef,currentTime,jointFrame);
	}

	if ( hasAnim && entity && entity->health<=0 && entity->spawnArgs.FindKey("reprisal_fracture_part") &&
	     g_goreExtras.GetBool() && g_bloodEffects.GetBool() && !entity->spawnArgs.FindKey("reprisal_rise_begin") ) {
		const idDict &a=entity->spawnArgs;
		const int i=a.GetInt("reprisal_fracture_part")-1;
		if ( i>=0 && i<4 && !((a.GetInt("remake_sever_mask")|a.GetInt("reprisal_hanging")) & ((2<<i)|(65536<<i))) ) {
			static const char *bones[]={"Lloarm","Rloarm","Lloleg","Rloleg"};
			const jointInfo_t *bone=modelDef->FindJoint(bones[i]);
			if ( bone && bone->num>0 ) {
				const float t=currentTime-a.GetInt("reprisal_fracture_ms"), side=(i&1)?-1.f:1.f;
				const float sign=a.GetFloat("rp_buckle_side","1");
				const float weight=a.GetFloat("reprisal_fracture_twist")*
					(1.13f*RiseEase(t/106.f)-.44f*RiseEase((t-95)/122.f)+.18f*RiseEase((t-212)/184.f));
				idJointQuat &q=jointFrame[bone->num];
				q.q=(idAngles((i<2?15:-10)*weight,side*sign*weight*23,side*weight*14).ToMat3()*q.q.ToMat3()).ToQuat();
			}
		}
	}

	// Add a unilateral recoil to the current clip, preserving opposite-side launch commands.
	if ( hasAnim && entity && entity->health>0 && entity->spawnArgs.FindKey("reprisal_rupture_ms") ) {
		const float t=currentTime-entity->spawnArgs.GetInt("reprisal_rupture_ms");
		const int slot=entity->spawnArgs.GetInt("reprisal_rupture_socket");
		if ( t>=0 && t<615 ) {
			const float s=(slot&1)?-1.f:1.f;
			const float snap=RiseEase(t/92)*(1-RiseEase((t-92)/314))-.23f*RiseEase((t-245)/132)*(1-RiseEase((t-390)/225));
			const jointInfo_t *joint=modelDef->FindJoint("Chest");
			if ( joint && joint->num>0 ) {
				idJointQuat &q=jointFrame[joint->num];
				q.q=(q.q.ToMat3()*idAngles(-13*snap,s*16*snap,-s*19*snap).ToMat3()).ToQuat();
			}
		}
	}
	if ( hasAnim && entity && entity->IsType(idAI::Type) && entity->spawnArgs.FindKey("reprisal_pair_move") ) {
		ShapePairedFinish(*entity,*modelDef,currentTime,jointFrame);
	} else if ( hasAnim && entity && entity->IsType(idAI::Type) && entity->spawnArgs.FindKey("reprisal_fear_start") ) {
		ShapeWitness(*entity,*modelDef,currentTime,jointFrame);
	}

	if ( hasAnim && entity && entity->entityNumber>=0 && entity->entityNumber<MAX_CLIENTS &&
	     !gameLocal.isMultiplayer && entity->spawnArgs.GetBool("reprisal_spin_motor_owned") ) {
		ClearSpinMotor(*modelDef,jointFrame,CurrentAnim(ANIMCHANNEL_TORSO),currentTime);
	}

	if ( !hasAnim && !jointMods.Num() ) {
		// no animations were updated
		return false;
	}

	// convert the joint quaternions to rotation matrices
	SIMDProcessor->ConvertJointQuatsToJointMats( joints, jointFrame, numJoints );

	// check if we need to modify the origin
	if ( jointMods.Num() && ( jointMods[0]->jointnum == 0 ) ) {
		jointMod = jointMods[0];

		switch( jointMod->transform_axis ) {
			case JOINTMOD_NONE:
				break;

			case JOINTMOD_LOCAL:
				joints[0].SetRotation( jointMod->mat * joints[0].ToMat3() );
				break;

			case JOINTMOD_WORLD:
				joints[0].SetRotation( joints[0].ToMat3() * jointMod->mat );
				break;

			case JOINTMOD_LOCAL_OVERRIDE:
			case JOINTMOD_WORLD_OVERRIDE:
				joints[0].SetRotation( jointMod->mat );
				break;
		}

		switch( jointMod->transform_pos ) {
			case JOINTMOD_NONE:
				break;

			case JOINTMOD_LOCAL:
				joints[0].SetTranslation( joints[0].ToVec3() + jointMod->pos );
				break;

			case JOINTMOD_LOCAL_OVERRIDE:
			case JOINTMOD_WORLD:
			case JOINTMOD_WORLD_OVERRIDE:
				joints[0].SetTranslation( jointMod->pos );
				break;
		}
		j = 1;
	} else {
		j = 0;
	}

	// add in the model offset
	joints[0].SetTranslation( joints[0].ToVec3() + modelDef->GetVisualOffset() );

	// pointer to joint info
	jointParent = modelDef->JointParents();

	// add in any joint modifications
	for( i = 1; j < jointMods.Num(); j++, i++ ) {
		jointMod = jointMods[j];

		// transform any joints preceding the joint modifier
		SIMDProcessor->TransformJoints( joints, jointParent, i, jointMod->jointnum - 1 );
		i = jointMod->jointnum;

		parentNum = jointParent[i];

		// modify the axis
		switch( jointMod->transform_axis ) {
			case JOINTMOD_NONE:
				joints[i].SetRotation( joints[i].ToMat3() * joints[ parentNum ].ToMat3() );
				break;

			case JOINTMOD_LOCAL:
				joints[i].SetRotation( jointMod->mat * ( joints[i].ToMat3() * joints[parentNum].ToMat3() ) );
				break;

			case JOINTMOD_LOCAL_OVERRIDE:
				joints[i].SetRotation( jointMod->mat * joints[parentNum].ToMat3() );
				break;

			case JOINTMOD_WORLD:
				joints[i].SetRotation( ( joints[i].ToMat3() * joints[parentNum].ToMat3() ) * jointMod->mat );
				break;

			case JOINTMOD_WORLD_OVERRIDE:
				joints[i].SetRotation( jointMod->mat );
				break;
		}

		// modify the position
		switch( jointMod->transform_pos ) {
			case JOINTMOD_NONE:
				joints[i].SetTranslation( joints[parentNum].ToVec3() + joints[i].ToVec3() * joints[parentNum].ToMat3() );
				break;

			case JOINTMOD_LOCAL:
				joints[i].SetTranslation( joints[parentNum].ToVec3() + ( joints[i].ToVec3() + jointMod->pos ) * joints[parentNum].ToMat3() );
				break;

			case JOINTMOD_LOCAL_OVERRIDE:
				joints[i].SetTranslation( joints[parentNum].ToVec3() + jointMod->pos * joints[parentNum].ToMat3() );
				break;

			case JOINTMOD_WORLD:
				joints[i].SetTranslation( joints[parentNum].ToVec3() + joints[i].ToVec3() * joints[parentNum].ToMat3() + jointMod->pos );
				break;

			case JOINTMOD_WORLD_OVERRIDE:
				joints[i].SetTranslation( jointMod->pos );
				break;
		}
	}

	// transform the rest of the hierarchy
	SIMDProcessor->TransformJoints( joints, jointParent, i, numJoints - 1 );
	if ( entity && entity->IsType(idWeapon::Type) ) {
		static_cast<idWeapon *>(entity)->GuardedShotgunPose(*modelDef,joints,currentTime,CurrentAnim(ANIMCHANNEL_ALL));
    } else if ( entity && entity->health>0 && entity->IsType(idPlayer::Type) && entity->GetAnimator()==this ) {
        static_cast<idPlayer*>(entity)->RestWorldHands(joints,jointParent,currentTime);
	} else if ( entity && entity->health>0 && entity->IsType(idAI::Type) ) {
        if(!gameLocal.inCinematic && entity->spawnArgs.FindKey("rp_pane_start") &&
           currentTime-entity->spawnArgs.GetInt("rp_pane_start")<4700 && !static_cast<idAI*>(entity)->GetEnemy()){
            GroundCast::Rig rig={*this,joints,jointParent};
            rig.Window(entity->spawnArgs,currentTime);
        }
        if(!gameLocal.inCinematic && entity->spawnArgs.FindKey("rp_react_time") &&
           currentTime<entity->spawnArgs.GetInt("rp_react_lock") && (!static_cast<idAI*>(entity)->GetEnemy() ||
            (entity->spawnArgs.GetInt("rp_escort") && !entity->spawnArgs.GetInt("reprisal_escort_target")))){
            GroundCast::Rig rig={*this,joints,jointParent};
            rig.Reply(entity->spawnArgs,currentTime);
        }
        if(entity->spawnArgs.GetInt("rp_escort") && entity->spawnArgs.GetBool("reprisal_ally") &&
           !entity->spawnArgs.GetInt("reprisal_test_desk") && !gameLocal.inCinematic) {
            GroundCast::Rig rig={*this,joints,jointParent};
            rig.EscortPose(entity->spawnArgs,currentTime,entity->health);
        }
        if(entity->spawnArgs.GetBool("rp_bench")) {
            GroundCast::Rig rig={*this,joints,jointParent};
            rig.Bench(entity->GetPhysics()->GetOrigin().z-152.f);
        } else if ( entity->spawnArgs.FindKey("reprisal_knight_slam") ) {
			GroundCast::Rig rig={*this,joints,jointParent};
			rig.Smash(currentTime-entity->spawnArgs.GetInt("reprisal_knight_slam"));
		} else if ( entity->spawnArgs.FindKey("reprisal_gravity_mark") ) {
			GroundCast::Rig rig={*this,joints,jointParent};
			rig.Lift(currentTime-entity->spawnArgs.GetInt("reprisal_vagary_cast"));
		}
	}

	return true;
}

/*
=====================
idAnimator::ForceUpdate
=====================
*/
void idAnimator::ForceUpdate( void ) {
	lastTransformTime = -1;
	forceUpdate = true;
}

/*
=====================
idAnimator::ClearForceUpdate
=====================
*/
void idAnimator::ClearForceUpdate( void ) {
	forceUpdate = false;
}

/*
=====================
idAnimator::GetJointTransform>	gamex86.dll!idAnimator::ForceUpdate()  Line 4268	C++

=====================
*/
bool idAnimator::GetJointTransform( jointHandle_t jointHandle, int currentTime, idVec3 &offset, idMat3 &axis ) {
	if ( !modelDef || ( jointHandle < 0 ) || ( jointHandle >= modelDef->NumJoints() ) ) {
		return false;
	}

	CreateFrame( currentTime, false );

	offset = joints[ jointHandle ].ToVec3();
	axis = joints[ jointHandle ].ToMat3();

	return true;
}

/*
=====================
idAnimator::GetJointLocalTransform
=====================
*/
bool idAnimator::GetJointLocalTransform( jointHandle_t jointHandle, int currentTime, idVec3 &offset, idMat3 &axis ) {
	if ( !modelDef ) {
		return false;
	}

	const idList<jointInfo_t> &modelJoints = modelDef->Joints();

	if ( ( jointHandle < 0 ) || ( jointHandle >= modelJoints.Num() ) ) {
		return false;
	}

	// FIXME: overkill
	CreateFrame( currentTime, false );

	if ( jointHandle == 0 ) {
		offset = joints[ jointHandle ].ToVec3();
		axis = joints[ jointHandle ].ToMat3();

		return true;
	}

	idJointMat m = joints[ jointHandle ];
	m /= joints[ modelJoints[ jointHandle ].parentNum ];
	offset = m.ToVec3();
	axis = m.ToMat3();

	return true;
}

/*
=====================
idAnimator::GetJointHandle
=====================
*/
jointHandle_t idAnimator::GetJointHandle( const char *name ) const {
	if ( !modelDef || !modelDef->ModelHandle() ) {
		return INVALID_JOINT;
	}

	return modelDef->ModelHandle()->GetJointHandle( name );
}

/*
=====================
idAnimator::GetJointName
=====================
*/
const char *idAnimator::GetJointName( jointHandle_t handle ) const {
	if ( !modelDef || !modelDef->ModelHandle() ) {
		return "";
	}

	return modelDef->ModelHandle()->GetJointName( handle );
}

/*
=====================
idAnimator::GetChannelForJoint
=====================
*/
int idAnimator::GetChannelForJoint( jointHandle_t joint ) const {
	if ( !modelDef ) {
		gameLocal.Error( "idAnimator::GetChannelForJoint: NULL model" );
	}

	if ( ( joint < 0 ) || ( joint >= numJoints ) ) {
		gameLocal.Error( "idAnimator::GetChannelForJoint: invalid joint num (%d)", joint );
	}

	return modelDef->GetJoint( joint )->channel;
}

/*
=====================
idAnimator::GetFirstChild
=====================
*/
jointHandle_t idAnimator::GetFirstChild( const char *name ) const {
	return GetFirstChild( GetJointHandle( name ) );
}

/*
=====================
idAnimator::GetFirstChild
=====================
*/
jointHandle_t idAnimator::GetFirstChild( jointHandle_t jointnum ) const {
	int					i;
	int					num;
	const jointInfo_t	*joint;

	if ( !modelDef ) {
		return INVALID_JOINT;
	}

	num = modelDef->NumJoints();
	if ( !num ) {
		return jointnum;
	}
	joint = modelDef->GetJoint( 0 );
	for( i = 0; i < num; i++, joint++ ) {
		if ( joint->parentNum == jointnum ) {
			return ( jointHandle_t )joint->num;
		}
	}
	return jointnum;
}

/*
=====================
idAnimator::GetJoints
=====================
*/
void idAnimator::GetJoints( int *numJoints, idJointMat **jointsPtr ) {
	*numJoints	= this->numJoints;
	*jointsPtr	= this->joints;
}

/*
=====================
idAnimator::GetAnimFlags
=====================
*/
const animFlags_t idAnimator::GetAnimFlags( int animNum ) const {
	animFlags_t result;

	const idAnim *anim = GetAnim( animNum );
	if ( anim ) {
		return anim->GetAnimFlags();
	}

	memset( &result, 0, sizeof( result ) );
	return result;
}

/*
=====================
idAnimator::NumFrames
=====================
*/
int	idAnimator::NumFrames( int animNum ) const {
	const idAnim *anim = GetAnim( animNum );
	if ( anim ) {
		return anim->NumFrames();
	} else {
		return 0;
	}
}

/*
=====================
idAnimator::NumSyncedAnims
=====================
*/
int	idAnimator::NumSyncedAnims( int animNum ) const {
	const idAnim *anim = GetAnim( animNum );
	if ( anim ) {
		return anim->NumAnims();
	} else {
		return 0;
	}
}

/*
=====================
idAnimator::AnimName
=====================
*/
const char *idAnimator::AnimName( int animNum ) const {
	const idAnim *anim = GetAnim( animNum );
	if ( anim ) {
		return anim->Name();
	} else {
		return "";
	}
}

/*
=====================
idAnimator::AnimFullName
=====================
*/
const char *idAnimator::AnimFullName( int animNum ) const {
	const idAnim *anim = GetAnim( animNum );
	if ( anim ) {
		return anim->FullName();
	} else {
		return "";
	}
}

/*
=====================
idAnimator::AnimLength
=====================
*/
int	idAnimator::AnimLength( int animNum ) const {
	const idAnim *anim = GetAnim( animNum );
	if ( anim ) {
		return anim->Length();
	} else {
		return 0;
	}
}

/*
=====================
idAnimator::TotalMovementDelta
=====================
*/
const idVec3 &idAnimator::TotalMovementDelta( int animNum ) const {
	const idAnim *anim = GetAnim( animNum );
	if ( anim ) {
		return anim->TotalMovementDelta();
	} else {
		return vec3_origin;
	}
}

/***********************************************************************

	Util functions

***********************************************************************/

/*
=====================
ANIM_GetModelDefFromEntityDef
=====================
*/
const idDeclModelDef *ANIM_GetModelDefFromEntityDef( const idDict *args ) {
	const idDeclModelDef *modelDef;

	idStr name = args->GetString( "model" );
	modelDef = static_cast<const idDeclModelDef *>( declManager->FindType( DECL_MODELDEF, name, false ) );
	if ( modelDef && modelDef->ModelHandle() ) {
		return modelDef;
	}

	return NULL;
}

/*
=====================
idGameEdit::ANIM_GetModelFromEntityDef
=====================
*/
idRenderModel *idGameEdit::ANIM_GetModelFromEntityDef( const idDict *args ) {
	idRenderModel *model;
	const idDeclModelDef *modelDef;

	model = NULL;

	idStr name = args->GetString( "model" );
	modelDef = static_cast<const idDeclModelDef *>( declManager->FindType( DECL_MODELDEF, name, false ) );
	if ( modelDef ) {
		model = modelDef->ModelHandle();
	}

	if ( !model ) {
		model = renderModelManager->FindModel( name );
	}

	if ( model && model->IsDefaultModel() ) {
		return NULL;
	}

	return model;
}

/*
=====================
idGameEdit::ANIM_GetModelFromEntityDef
=====================
*/
idRenderModel *idGameEdit::ANIM_GetModelFromEntityDef( const char *classname ) {
	const idDict *args;

	args = gameLocal.FindEntityDefDict( classname, false );
	if ( !args ) {
		return NULL;
	}

	return ANIM_GetModelFromEntityDef( args );
}

/*
=====================
idGameEdit::ANIM_GetModelOffsetFromEntityDef
=====================
*/
const idVec3 &idGameEdit::ANIM_GetModelOffsetFromEntityDef( const char *classname ) {
	const idDict *args;
	const idDeclModelDef *modelDef;

	args = gameLocal.FindEntityDefDict( classname, false );
	if ( !args ) {
		return vec3_origin;
	}

	modelDef = ANIM_GetModelDefFromEntityDef( args );
	if ( !modelDef ) {
		return vec3_origin;
	}

	return modelDef->GetVisualOffset();
}

/*
=====================
idGameEdit::ANIM_GetModelFromName
=====================
*/
idRenderModel *idGameEdit::ANIM_GetModelFromName( const char *modelName ) {
	const idDeclModelDef *modelDef;
	idRenderModel *model;

	model = NULL;
	modelDef = static_cast<const idDeclModelDef *>( declManager->FindType( DECL_MODELDEF, modelName, false ) );
	if ( modelDef ) {
		model = modelDef->ModelHandle();
	}
	if ( !model ) {
		model = renderModelManager->FindModel( modelName );
	}
	return model;
}

/*
=====================
idGameEdit::ANIM_GetAnimFromEntityDef
=====================
*/
const idMD5Anim *idGameEdit::ANIM_GetAnimFromEntityDef( const char *classname, const char *animname ) {
	const idDict *args;
	const idMD5Anim *md5anim;
	const idAnim *anim;
	int	animNum;
	const char	*modelname;
	const idDeclModelDef *modelDef;

	args = gameLocal.FindEntityDefDict( classname, false );
	if ( !args ) {
		return NULL;
	}

	md5anim = NULL;
	modelname = args->GetString( "model" );
	modelDef = static_cast<const idDeclModelDef *>( declManager->FindType( DECL_MODELDEF, modelname, false ) );
	if ( modelDef ) {
		animNum = modelDef->GetAnim( animname );
		if ( animNum ) {
			anim = modelDef->GetAnim( animNum );
			if ( anim ) {
				md5anim = anim->MD5Anim( 0 );
			}
		}
	}
	return md5anim;
}

/*
=====================
idGameEdit::ANIM_GetNumAnimsFromEntityDef
=====================
*/
int idGameEdit::ANIM_GetNumAnimsFromEntityDef( const idDict *args ) {
	const char *modelname;
	const idDeclModelDef *modelDef;

	modelname = args->GetString( "model" );
	modelDef = static_cast<const idDeclModelDef *>( declManager->FindType( DECL_MODELDEF, modelname, false ) );
	if ( modelDef ) {
		return modelDef->NumAnims();
	}
	return 0;
}

/*
=====================
idGameEdit::ANIM_GetAnimNameFromEntityDef
=====================
*/
const char *idGameEdit::ANIM_GetAnimNameFromEntityDef( const idDict *args, int animNum ) {
	const char *modelname;
	const idDeclModelDef *modelDef;

	modelname = args->GetString( "model" );
	modelDef = static_cast<const idDeclModelDef *>( declManager->FindType( DECL_MODELDEF, modelname, false ) );
	if ( modelDef ) {
		const idAnim* anim = modelDef->GetAnim( animNum );
		if ( anim ) {
			return anim->FullName();
		}
	}
	return "";
}

/*
=====================
idGameEdit::ANIM_GetAnim
=====================
*/
const idMD5Anim *idGameEdit::ANIM_GetAnim( const char *fileName ) {
	return animationLib.GetAnim( fileName );
}

/*
=====================
idGameEdit::ANIM_GetLength
=====================
*/
int	idGameEdit::ANIM_GetLength( const idMD5Anim *anim ) {
	if ( !anim ) {
		return 0;
	}
	return anim->Length();
}

/*
=====================
idGameEdit::ANIM_GetNumFrames
=====================
*/
int idGameEdit::ANIM_GetNumFrames( const idMD5Anim *anim ) {
	if ( !anim ) {
		return 0;
	}
	return anim->NumFrames();
}

/*
=====================
idGameEdit::ANIM_CreateAnimFrame
=====================
*/
void idGameEdit::ANIM_CreateAnimFrame( const idRenderModel *model, const idMD5Anim *anim, int numJoints, idJointMat *joints, int time, const idVec3 &offset, bool remove_origin_offset ) {
	int					i;
	frameBlend_t		frame;
	const idMD5Joint	*md5joints;
	int					*index;

	if ( !model || model->IsDefaultModel() || !anim ) {
		return;
	}

	if ( numJoints != model->NumJoints() ) {
		gameLocal.Error( "ANIM_CreateAnimFrame: different # of joints in renderEntity_t than in model (%s)", model->Name() );
	}

	if ( !model->NumJoints() ) {
		// FIXME: Print out a warning?
		return;
	}

	if ( !joints ) {
		gameLocal.Error( "ANIM_CreateAnimFrame: NULL joint frame pointer on model (%s)", model->Name() );
	}

	if ( numJoints != anim->NumJoints() ) {
		gameLocal.Warning( "Model '%s' has different # of joints than anim '%s'", model->Name(), anim->Name() );
		for( i = 0; i < numJoints; i++ ) {
			joints[i].SetRotation( mat3_identity );
			joints[i].SetTranslation( offset );
		}
		return;
	}

	// create index for all joints
	index = ( int * )_alloca16( numJoints * sizeof( int ) );
	for ( i = 0; i < numJoints; i++ ) {
		index[i] = i;
	}

	// create the frame
	anim->ConvertTimeToFrame( time, 1, frame);
	idJointQuat *jointFrame = ( idJointQuat * )_alloca16( numJoints * sizeof( *jointFrame ) );
	anim->GetInterpolatedFrame( frame, jointFrame, index, numJoints );

	// convert joint quaternions to joint matrices
	SIMDProcessor->ConvertJointQuatsToJointMats( joints, jointFrame, numJoints );

	// first joint is always root of entire hierarchy
	if ( remove_origin_offset ) {
		joints[0].SetTranslation( offset );
	} else {
		joints[0].SetTranslation( joints[0].ToVec3() + offset );
	}

	// transform the children
	md5joints = model->GetJoints();
	for( i = 1; i < numJoints; i++ ) {
		joints[i] *= joints[ md5joints[i].parent - md5joints ];
	}
}

/*
=====================
idGameEdit::ANIM_CreateMeshForAnim
=====================
*/
idRenderModel *idGameEdit::ANIM_CreateMeshForAnim( idRenderModel *model, const char *classname, const char *animname, int frame, bool remove_origin_offset ) {
	renderEntity_t			ent;
	const idDict			*args;
	const char				*temp;
	idRenderModel			*newmodel;
	const idMD5Anim			*md5anim;
	idStr					filename;
	idStr					extension;
	const idAnim			*anim;
	int						animNum;
	idVec3					offset;
	const idDeclModelDef	*modelDef;

	if ( !model || model->IsDefaultModel() ) {
		return NULL;
	}

	args = gameLocal.FindEntityDefDict( classname, false );
	if ( !args ) {
		return NULL;
	}

	memset( &ent, 0, sizeof( ent ) );

	ent.bounds.Clear();
	ent.suppressSurfaceInViewID = 0;

	modelDef = ANIM_GetModelDefFromEntityDef( args );
	if ( modelDef ) {
		animNum = modelDef->GetAnim( animname );
		if ( !animNum ) {
			return NULL;
		}
		anim = modelDef->GetAnim( animNum );
		if ( !anim ) {
			return NULL;
		}
		md5anim = anim->MD5Anim( 0 );
		ent.customSkin = modelDef->GetDefaultSkin();
		offset = modelDef->GetVisualOffset();
	} else {
		filename = animname;
		filename.ExtractFileExtension( extension );
		if ( !extension.Length() ) {
			animname = args->GetString( va( "anim %s", animname ) );
		}

		md5anim = animationLib.GetAnim( animname );
		offset.Zero();
	}

	if ( !md5anim ) {
		return NULL;
	}

	temp = args->GetString( "skin", "" );
	if ( temp[ 0 ] ) {
		ent.customSkin = declManager->FindSkin( temp );
	}

	ent.numJoints = model->NumJoints();
	ent.joints = ( idJointMat * )Mem_Alloc16( ent.numJoints * sizeof( *ent.joints ) );

	ANIM_CreateAnimFrame( model, md5anim, ent.numJoints, ent.joints, FRAME2MS( frame ), offset, remove_origin_offset );

	newmodel = model->InstantiateDynamicModel( &ent, NULL, NULL );

	Mem_Free16( ent.joints );
	ent.joints = NULL;

	return newmodel;
}
