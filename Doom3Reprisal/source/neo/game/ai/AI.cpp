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

#include "sys/platform.h"
#include <initializer_list>
#include "idlib/LangDict.h"
#include "idlib/geometry/JointTransform.h"
#include "idlib/math/Quat.h"
#include "idlib/geometry/JointTransform.h"
#include "framework/async/NetworkSystem.h"
#include "framework/DeclEntityDef.h"

#include "gamesys/SysCvar.h"
#include "Moveable.h"
#include "Light.h"
#include "Misc.h"
#include "Mover.h"
#include "SmokeParticles.h"

#include "ai/AI.h"
#include "anim/GuardPitch.h"
#include "ai/CyberStompPose.h"
#include "framework/DeclSkin.h"
#include "WorldSpawn.h"
#include "BrittleFracture.h"

static const char *moveCommandString[ NUM_MOVE_COMMANDS ] = {
	"MOVE_NONE",
	"MOVE_FACE_ENEMY",
	"MOVE_FACE_ENTITY",
	"MOVE_TO_ENEMY",
	"MOVE_TO_ENEMYHEIGHT",
	"MOVE_TO_ENTITY",
	"MOVE_OUT_OF_RANGE",
	"MOVE_TO_ATTACK_POSITION",
	"MOVE_TO_COVER",
	"MOVE_TO_POSITION",
	"MOVE_TO_POSITION_DIRECT",
	"MOVE_SLIDE_TO_POSITION",
	"MOVE_WANDER"
};

#include "../CampaignBosses.h"
#include "../CorpseGore.h"
#include "ai/Vagary.h"
#include "../Fx.h"
#include "../CampaignHordes.h"
#include "framework/CampaignSkill.h"
#include "../CampaignMusic.h"
#include "ReprisalBattle.inl"
#include "FieldDemons.inl"
#include "Pressure.inl"
#include "FieldManeuvers.inl"
#include "Responses.inl"

extern const idEventDef EV_AI_DeathVoice( "<reprisalDeathVoice>" );


// Older releases showed some of the map's hidden ambush actors before their trigger.
void idAI::RestoreLegacyAmbush() {
	if ( gameLocal.isMultiplayer ) return;
	// The hallway ambush and the rescued companion use different actors.
	// Restore the same helmet on either, after all saved attachment data
	// is available. Keep the existing binding, damage owner and pose.
	for (const char *name : {"marscity2_hallway_marine_1","reprisal_holmes"}) {
		idEntity *e=gameLocal.FindEntity(name);
		if(!e || !e->IsType(idAI::Type) || e->health<=0)continue;
		idAI *ai=static_cast<idAI*>(e);
		if(ai->spawnArgs.GetInt("rp_escort")!=2 && idStr::Icmp(ai->GetEntityDefName(),"marscity2_hallway_marine"))continue;
		idAFAttachment *face=ai->head.GetEntity();
		if(!face || idStr::Icmp(ai->spawnArgs.GetString("def_head"),"head_bloodybald"))continue;
		idAnimator *rig=face->GetAnimator();
		// The old face had extra facial joints between the neck and head.
		idList<idStr> links;
		for(int j=0;j<ai->copyJoints.Num();j++)links.Append(rig->GetJointName(ai->copyJoints[j].to));
		face->SetSkin(NULL);
		face->SetModel("head_marine_helmet");
		for(int j=ai->copyJoints.Num()-1;j>=0;j--) {
			ai->copyJoints[j].to=rig->GetJointHandle(links[j]);
			if(ai->copyJoints[j].to==INVALID_JOINT)ai->copyJoints.RemoveIndex(j);
		}
		ai->blink_anim=0;
		ai->leftEyeJoint=ai->rightEyeJoint=INVALID_JOINT;
		ai->spawnArgs.Set("def_head","head_marine_helmet");
		ai->spawnArgs.Set("copy_joint_world eyecontrol","");
		face->Present();
		face->SetCombatModel();
		face->LinkCombat();
	}
	const char *key = "remake_retail_human_stage";
	for ( idEntity *ent = gameLocal.spawnedEntities.Next(); ent; ent = ent->spawnNode.Next() ) {
		if ( !ent->IsType( idAI::Type ) || !ent->spawnArgs.FindKey( key ) ) continue;
		idAI *ai = static_cast<idAI *>( ent );
		const bool shownEarly = ai->spawnArgs.GetInt( key ) == 2;
		ai->spawnArgs.Delete( key );
		// Waiting actors are still hidden. Keep any fight or activation already in progress.
		if ( shownEarly && ai->spawnArgs.GetInt( "hide" ) > 0 && !ai->IsHidden() &&
		     ai->health > 0 && !ai->AI_ACTIVATED && !ai->GetEnemy() ) {
			ai->Hide();
		}
	}
}

/*
=====================
idMoveState::idMoveState
=====================
*/
idMoveState::idMoveState() {
	moveType			= MOVETYPE_ANIM;
	moveCommand			= MOVE_NONE;
	moveStatus			= MOVE_STATUS_DONE;
	moveDest.Zero();
	moveDir.Set( 1.0f, 0.0f, 0.0f );
	goalEntity			= NULL;
	goalEntityOrigin.Zero();
	toAreaNum			= 0;
	startTime			= 0;
	duration			= 0;
	speed				= 0.0f;
	range				= 0.0f;
	wanderYaw			= 0;
	nextWanderTime		= 0;
	blockTime			= 0;
	obstacle			= NULL;
	lastMoveOrigin		= vec3_origin;
	lastMoveTime		= 0;
	anim				= 0;
}

/*
=====================
idMoveState::Save
=====================
*/
void idMoveState::Save( idSaveGame *savefile ) const {
	savefile->WriteInt( (int)moveType );
	savefile->WriteInt( (int)moveCommand );
	savefile->WriteInt( (int)moveStatus );
	savefile->WriteVec3( moveDest );
	savefile->WriteVec3( moveDir );
	goalEntity.Save( savefile );
	savefile->WriteVec3( goalEntityOrigin );
	savefile->WriteInt( toAreaNum );
	savefile->WriteInt( startTime );
	savefile->WriteInt( duration );
	savefile->WriteFloat( speed );
	savefile->WriteFloat( range );
	savefile->WriteFloat( wanderYaw );
	savefile->WriteInt( nextWanderTime );
	savefile->WriteInt( blockTime );
	obstacle.Save( savefile );
	savefile->WriteVec3( lastMoveOrigin );
	savefile->WriteInt( lastMoveTime );
	savefile->WriteInt( anim );
}

/*
=====================
idMoveState::Restore
=====================
*/
void idMoveState::Restore( idRestoreGame *savefile ) {
	savefile->ReadInt( (int &)moveType );
	savefile->ReadInt( (int &)moveCommand );
	savefile->ReadInt( (int &)moveStatus );
	savefile->ReadVec3( moveDest );
	savefile->ReadVec3( moveDir );
	goalEntity.Restore( savefile );
	savefile->ReadVec3( goalEntityOrigin );
	savefile->ReadInt( toAreaNum );
	savefile->ReadInt( startTime );
	savefile->ReadInt( duration );
	savefile->ReadFloat( speed );
	savefile->ReadFloat( range );
	savefile->ReadFloat( wanderYaw );
	savefile->ReadInt( nextWanderTime );
	savefile->ReadInt( blockTime );
	obstacle.Restore( savefile );
	savefile->ReadVec3( lastMoveOrigin );
	savefile->ReadInt( lastMoveTime );
	savefile->ReadInt( anim );
}

/*
============
idAASFindCover::idAASFindCover
============
*/
idAASFindCover::idAASFindCover( const idVec3 &hideFromPos ) {
	int			numPVSAreas;
	idBounds	bounds( hideFromPos - idVec3( 16, 16, 0 ), hideFromPos + idVec3( 16, 16, 64 ) );

	// setup PVS
	numPVSAreas = gameLocal.pvs.GetPVSAreas( bounds, PVSAreas, idEntity::MAX_PVS_AREAS );
	hidePVS		= gameLocal.pvs.SetupCurrentPVS( PVSAreas, numPVSAreas );
}

/*
============
idAASFindCover::~idAASFindCover
============
*/
idAASFindCover::~idAASFindCover() {
	gameLocal.pvs.FreeCurrentPVS( hidePVS );
}

/*
============
idAASFindCover::TestArea
============
*/
bool idAASFindCover::TestArea( const idAAS *aas, int areaNum ) {
	idVec3	areaCenter;
	int		numPVSAreas;
	int		PVSAreas[ idEntity::MAX_PVS_AREAS ];

	areaCenter = aas->AreaCenter( areaNum );
	areaCenter[ 2 ] += 1.0f;

	numPVSAreas = gameLocal.pvs.GetPVSAreas( idBounds( areaCenter ).Expand( 16.0f ), PVSAreas, idEntity::MAX_PVS_AREAS );
	if ( !gameLocal.pvs.InCurrentPVS( hidePVS, PVSAreas, numPVSAreas ) ) {
		return true;
	}

	return false;
}

/*
============
idAASFindAreaOutOfRange::idAASFindAreaOutOfRange
============
*/
idAASFindAreaOutOfRange::idAASFindAreaOutOfRange( const idVec3 &targetPos, float maxDist ) {
	this->targetPos		= targetPos;
	this->maxDistSqr	= maxDist * maxDist;
}

/*
============
idAASFindAreaOutOfRange::TestArea
============
*/
bool idAASFindAreaOutOfRange::TestArea( const idAAS *aas, int areaNum ) {
	const idVec3 &areaCenter = aas->AreaCenter( areaNum );
	trace_t	trace;
	float dist;

	dist = ( targetPos.ToVec2() - areaCenter.ToVec2() ).LengthSqr();

	if ( ( maxDistSqr > 0.0f ) && ( dist < maxDistSqr ) ) {
		return false;
	}

	gameLocal.clip.TracePoint( trace, targetPos, areaCenter + idVec3( 0.0f, 0.0f, 1.0f ), MASK_OPAQUE, NULL );
	if ( trace.fraction < 1.0f ) {
		return false;
	}

	return true;
}

/*
============
idAASFindAttackPosition::idAASFindAttackPosition
============
*/
idAASFindAttackPosition::idAASFindAttackPosition( const idAI *self, const idMat3 &gravityAxis, idEntity *target, const idVec3 &targetPos, const idVec3 &fireOffset ) {
	int	numPVSAreas;

	this->target		= target;
	this->targetPos		= targetPos;
	this->fireOffset	= fireOffset;
	this->self			= self;
	this->gravityAxis	= gravityAxis;

	excludeBounds		= idBounds( idVec3( -64.0, -64.0f, -8.0f ), idVec3( 64.0, 64.0f, 64.0f ) );
	excludeBounds.TranslateSelf( self->GetPhysics()->GetOrigin() );

	// setup PVS
	idBounds bounds( targetPos - idVec3( 16, 16, 0 ), targetPos + idVec3( 16, 16, 64 ) );
	numPVSAreas = gameLocal.pvs.GetPVSAreas( bounds, PVSAreas, idEntity::MAX_PVS_AREAS );
	targetPVS	= gameLocal.pvs.SetupCurrentPVS( PVSAreas, numPVSAreas );
}

/*
============
idAASFindAttackPosition::~idAASFindAttackPosition
============
*/
idAASFindAttackPosition::~idAASFindAttackPosition() {
	gameLocal.pvs.FreeCurrentPVS( targetPVS );
}

/*
============
idAASFindAttackPosition::TestArea
============
*/
bool idAASFindAttackPosition::TestArea( const idAAS *aas, int areaNum ) {
	idVec3	dir;
	idVec3	local_dir;
	idVec3	fromPos;
	idMat3	axis;
	idVec3	areaCenter;
	int		numPVSAreas;
	int		PVSAreas[ idEntity::MAX_PVS_AREAS ];

	areaCenter = aas->AreaCenter( areaNum );
	areaCenter[ 2 ] += 1.0f;

	if ( excludeBounds.ContainsPoint( areaCenter ) ) {
		// too close to where we already are
		return false;
	}

	numPVSAreas = gameLocal.pvs.GetPVSAreas( idBounds( areaCenter ).Expand( 16.0f ), PVSAreas, idEntity::MAX_PVS_AREAS );
	if ( !gameLocal.pvs.InCurrentPVS( targetPVS, PVSAreas, numPVSAreas ) ) {
		return false;
	}

	// calculate the world transform of the launch position
	dir = targetPos - areaCenter;
	gravityAxis.ProjectVector( dir, local_dir );
	local_dir.z = 0.0f;
	local_dir.ToVec2().Normalize();
	axis = local_dir.ToMat3();
	fromPos = areaCenter + fireOffset * axis;

	return self->GetAimDir( fromPos, target, self, dir );
}

/*
=====================
idAI::idAI
=====================
*/
idAI::idAI() {
	aas					= NULL;
	travelFlags			= TFL_WALK|TFL_AIR;

	kickForce			= 2048.0f;
	ignore_obstacles	= false;
	blockedRadius		= 0.0f;
	blockedMoveTime		= 750;
	blockedAttackTime	= 750;
	turnRate			= 360.0f;
	turnVel				= 0.0f;
	anim_turn_yaw		= 0.0f;
	anim_turn_amount	= 0.0f;
	anim_turn_angles	= 0.0f;
	fly_offset			= 0;
	fly_seek_scale		= 1.0f;
	fly_roll_scale		= 0.0f;
	fly_roll_max		= 0.0f;
	fly_roll			= 0.0f;
	fly_pitch_scale		= 0.0f;
	fly_pitch_max		= 0.0f;
	fly_pitch			= 0.0f;
	allowMove			= false;
	allowHiddenMovement	= false;
	fly_speed			= 0.0f;
	fly_bob_strength	= 0.0f;
	fly_bob_vert		= 0.0f;
	fly_bob_horz		= 0.0f;
	lastHitCheckResult	= false;
	lastHitCheckTime	= 0;
	lastAttackTime		= 0;
	melee_range			= 0.0f;
	projectile_height_to_distance_ratio = 1.0f;
	projectileDef		= NULL;
	projectile			= NULL;
	projectileClipModel	= NULL;
	projectileRadius	= 0.0f;
	projectileVelocity	= vec3_origin;
	projectileGravity	= vec3_origin;
	projectileSpeed		= 0.0f;
	chat_snd			= NULL;
	chat_min			= 0;
	chat_max			= 0;
	chat_time			= 0;
	talk_state			= TALK_NEVER;
	talkTarget			= NULL;

	particles.Clear();
	restartParticles	= true;
	useBoneAxis			= false;

	wakeOnFlashlight	= false;
	memset( &worldMuzzleFlash, 0, sizeof ( worldMuzzleFlash ) );
	worldMuzzleFlashHandle = -1;

	enemy				= NULL;
	lastVisibleEnemyPos.Zero();
	lastVisibleEnemyEyeOffset.Zero();
	lastVisibleReachableEnemyPos.Zero();
	lastReachableEnemyPos.Zero();
	shrivel_rate		= 0.0f;
	shrivel_start		= 0;
	fl.neverDormant		= false;		// AI's can go dormant
	current_yaw			= 0.0f;
	ideal_yaw			= 0.0f;

	num_cinematics		= 0;
	current_cinematic	= 0;

	allowEyeFocus		= true;
	allowPain			= true;
	allowJointMod		= true;
	focusEntity			= NULL;
	focusTime			= 0;
	alignHeadTime		= 0;
	forceAlignHeadTime	= 0;

	currentFocusPos.Zero();
	eyeAng.Zero();
	lookAng.Zero();
	destLookAng.Zero();
	lookMin.Zero();
	lookMax.Zero();

	eyeMin.Zero();
	eyeMax.Zero();
	muzzleFlashEnd		= 0;
	flashTime			= 0;
	flashJointWorld		= INVALID_JOINT;

	focusJoint			= INVALID_JOINT;
	orientationJoint	= INVALID_JOINT;
	flyTiltJoint		= INVALID_JOINT;

	eyeVerticalOffset	= 0.0f;
	eyeHorizontalOffset = 0.0f;
	eyeFocusRate		= 0.0f;
	headFocusRate		= 0.0f;
	focusAlignTime		= 0;

	//Added by Stradex for Coop
	lastDamageDef			= 0;
	lastDamageDir			= vec3_zero;
	turnTowardPos			= vec3_zero;
	lastDamageLocation		= 0;
	//fl.networkSync		= true;
	fl.coopNetworkSync		= true;
	currentAttackDefNum = -1;

	currentNetAction = NETACTION_NONE;
	forceNetworkSync = true; //added by Stradex for Coop
	snapshotPriority = 2; //added by Stradex for coop. High priority for this
	thereWasEnemy = true;
	currentChannelOverride = 0;

	oldHealth = 0; // To check if an entity was resurrected to inform the client about it (used in conjunction with g_clientsideDamage)
	allowFastMonsters = true;
}

/*
=====================
idAI::~idAI
=====================
*/
idAI::~idAI() {
	Mem_Free16( motionJoints );
	Mem_Free16( motionHeadJoints );
	if ( spawnArgs.FindKey("reprisal_knight_slam") ) StopKnightSlam();
	if ( cannonSights[0] >= 0 || spawnArgs.FindKey( "reprisal_cannon_start" ) ) CancelCyberCannon();
	if ( spawnArgs.FindKey( "reprisal_stomp_start" ) ) CancelCyberStomp( false );
	else if ( spawnArgs.FindKey( "reprisal_stomp_ready" ) ) CyberStompPose::Clear( *this, false );
	ReleaseCorpseRite();
	delete projectileClipModel;
	DeconstructScriptObject();
	scriptObject.Free();
	if ( worldMuzzleFlashHandle != -1 ) {
		gameRenderWorld->FreeLightDef( worldMuzzleFlashHandle );
		worldMuzzleFlashHandle = -1;
	}
}

/*
=====================
idAI::Save
=====================
*/
void idAI::Save( idSaveGame *savefile ) const {
	int i;

	savefile->WriteInt( travelFlags );
	move.Save( savefile );
	savedMove.Save( savefile );
	savefile->WriteFloat( kickForce );
	savefile->WriteBool( ignore_obstacles );
	savefile->WriteFloat( blockedRadius );
	savefile->WriteInt( blockedMoveTime );
	savefile->WriteInt( blockedAttackTime );

	savefile->WriteFloat( ideal_yaw );
	savefile->WriteFloat( current_yaw );
	savefile->WriteFloat( turnRate );
	savefile->WriteFloat( turnVel );
	savefile->WriteFloat( anim_turn_yaw );
	savefile->WriteFloat( anim_turn_amount );
	savefile->WriteFloat( anim_turn_angles );

	savefile->WriteStaticObject( physicsObj );

	savefile->WriteFloat( fly_speed );
	savefile->WriteFloat( fly_bob_strength );
	savefile->WriteFloat( fly_bob_vert );
	savefile->WriteFloat( fly_bob_horz );
	savefile->WriteInt( fly_offset );
	savefile->WriteFloat( fly_seek_scale );
	savefile->WriteFloat( fly_roll_scale );
	savefile->WriteFloat( fly_roll_max );
	savefile->WriteFloat( fly_roll );
	savefile->WriteFloat( fly_pitch_scale );
	savefile->WriteFloat( fly_pitch_max );
	savefile->WriteFloat( fly_pitch );

	savefile->WriteBool( allowMove );
	savefile->WriteBool( allowHiddenMovement );
	savefile->WriteBool( disableGravity );
	savefile->WriteBool( af_push_moveables );

	savefile->WriteBool( lastHitCheckResult );
	savefile->WriteInt( lastHitCheckTime );
	savefile->WriteInt( lastAttackTime );
	savefile->WriteFloat( melee_range );
	savefile->WriteFloat( projectile_height_to_distance_ratio );

	savefile->WriteInt( missileLaunchOffset.Num() );
	for( i = 0; i < missileLaunchOffset.Num(); i++ ) {
		savefile->WriteVec3( missileLaunchOffset[ i ] );
	}

	idStr projectileName;
	spawnArgs.GetString( "def_projectile", "", projectileName );
	savefile->WriteString( projectileName );
	savefile->WriteFloat( projectileRadius );
	savefile->WriteFloat( projectileSpeed );
	savefile->WriteVec3( projectileVelocity );
	savefile->WriteVec3( projectileGravity );
	projectile.Save( savefile );
	savefile->WriteString( attack );

	savefile->WriteSoundShader( chat_snd );
	savefile->WriteInt( chat_min );
	savefile->WriteInt( chat_max );
	savefile->WriteInt( chat_time );
	savefile->WriteInt( talk_state );
	talkTarget.Save( savefile );

	savefile->WriteInt( num_cinematics );
	savefile->WriteInt( current_cinematic );

	savefile->WriteBool( allowJointMod );
	focusEntity.Save( savefile );
	savefile->WriteVec3( currentFocusPos );
	savefile->WriteInt( focusTime );
	savefile->WriteInt( alignHeadTime );
	savefile->WriteInt( forceAlignHeadTime );
	savefile->WriteAngles( eyeAng );
	savefile->WriteAngles( lookAng );
	savefile->WriteAngles( destLookAng );
	savefile->WriteAngles( lookMin );
	savefile->WriteAngles( lookMax );

	savefile->WriteInt( lookJoints.Num() );
	for( i = 0; i < lookJoints.Num(); i++ ) {
		savefile->WriteJoint( lookJoints[ i ] );
		savefile->WriteAngles( lookJointAngles[ i ] );
	}

	savefile->WriteFloat( shrivel_rate );
	savefile->WriteInt( shrivel_start );

	savefile->WriteInt( particles.Num() );
	for  ( i = 0; i < particles.Num(); i++ ) {
		savefile->WriteParticle( particles[i].particle );
		savefile->WriteInt( particles[i].time );
		savefile->WriteJoint( particles[i].joint );
	}
	savefile->WriteBool( restartParticles );
	savefile->WriteBool( useBoneAxis );

	enemy.Save( savefile );
	savefile->WriteVec3( lastVisibleEnemyPos );
	savefile->WriteVec3( lastVisibleEnemyEyeOffset );
	savefile->WriteVec3( lastVisibleReachableEnemyPos );
	savefile->WriteVec3( lastReachableEnemyPos );
	savefile->WriteBool( wakeOnFlashlight );

	savefile->WriteAngles( eyeMin );
	savefile->WriteAngles( eyeMax );

	savefile->WriteFloat( eyeVerticalOffset );
	savefile->WriteFloat( eyeHorizontalOffset );
	savefile->WriteFloat( eyeFocusRate );
	savefile->WriteFloat( headFocusRate );
	savefile->WriteInt( focusAlignTime );

	savefile->WriteJoint( flashJointWorld );
	savefile->WriteInt( muzzleFlashEnd );

	savefile->WriteJoint( focusJoint );
	savefile->WriteJoint( orientationJoint );
	savefile->WriteJoint( flyTiltJoint );

	savefile->WriteBool( GetPhysics() == static_cast<const idPhysics *>(&physicsObj) );
	savefile->WriteInt( combatReactUntil );
	savefile->WriteInt( combatBlendOutAt );
	savefile->WriteInt( nextLimbReaction );
	savefile->WriteInt( buckleSide );
	savefile->WriteBool( impThrowInterrupted );
	savefile->WriteInt( kickImpactUntil );
	savefile->WriteVec3( kickDirection );
	savefile->WriteInt( wallKneelAt );
}

static const int ESCORT_HEALTH = 100;
static int EscortArmor( int role ) {
	return role == 1 ? 50 : role == 2 ? 100 : 0;
}

/*
=====================
idAI::Restore
=====================
*/
void idAI::Restore( idRestoreGame *savefile ) {
	bootPushUntil = spawnArgs.GetInt( "reprisal_boot_end" );
	if ( !bootPushUntil && spawnArgs.GetInt( "reprisal_vagary_boot_end" ) ) {
		// Older saves can contain a short Vagary push partway through its animation.
		bootPushUntil = spawnArgs.GetInt( "reprisal_vagary_boot_end" );
		spawnArgs.SetInt( "reprisal_boot_end", bootPushUntil );
		spawnArgs.SetInt( "reprisal_boot_duration", spawnArgs.GetInt( "reprisal_vagary_boot_duration", "150" ) );
		spawnArgs.SetVector( "reprisal_boot_travel", spawnArgs.GetVector( "reprisal_vagary_boot_travel" ) );
		spawnArgs.Delete( "reprisal_vagary_boot_end" );
		spawnArgs.Delete( "reprisal_vagary_boot_duration" );
		spawnArgs.Delete( "reprisal_vagary_boot_travel" );
	}
	reservePortalUntil = spawnArgs.GetInt( "reprisal_reserve_emerge" );
	bool		restorePhysics;
	int			i;
	int			num;
	idBounds	bounds;

	savefile->ReadInt( travelFlags );
	move.Restore( savefile );
	savedMove.Restore( savefile );
	savefile->ReadFloat( kickForce );
	savefile->ReadBool( ignore_obstacles );
	savefile->ReadFloat( blockedRadius );
	savefile->ReadInt( blockedMoveTime );
	savefile->ReadInt( blockedAttackTime );

	savefile->ReadFloat( ideal_yaw );
	savefile->ReadFloat( current_yaw );
	savefile->ReadFloat( turnRate );
	savefile->ReadFloat( turnVel );
	savefile->ReadFloat( anim_turn_yaw );
	savefile->ReadFloat( anim_turn_amount );
	savefile->ReadFloat( anim_turn_angles );

	savefile->ReadStaticObject( physicsObj );

	savefile->ReadFloat( fly_speed );
	savefile->ReadFloat( fly_bob_strength );
	savefile->ReadFloat( fly_bob_vert );
	savefile->ReadFloat( fly_bob_horz );
	savefile->ReadInt( fly_offset );
	savefile->ReadFloat( fly_seek_scale );
	savefile->ReadFloat( fly_roll_scale );
	savefile->ReadFloat( fly_roll_max );
	savefile->ReadFloat( fly_roll );
	savefile->ReadFloat( fly_pitch_scale );
	savefile->ReadFloat( fly_pitch_max );
	savefile->ReadFloat( fly_pitch );

	savefile->ReadBool( allowMove );
	savefile->ReadBool( allowHiddenMovement );
	savefile->ReadBool( disableGravity );
	savefile->ReadBool( af_push_moveables );

	savefile->ReadBool( lastHitCheckResult );
	savefile->ReadInt( lastHitCheckTime );
	savefile->ReadInt( lastAttackTime );
	savefile->ReadFloat( melee_range );
	savefile->ReadFloat( projectile_height_to_distance_ratio );

	savefile->ReadInt( num );
	missileLaunchOffset.SetGranularity( 1 );
	missileLaunchOffset.SetNum( num );
	for( i = 0; i < num; i++ ) {
		savefile->ReadVec3( missileLaunchOffset[ i ] );
	}

	idStr projectileName;
	savefile->ReadString( projectileName );
	if ( projectileName.Length() ) {
		projectileDef = gameLocal.FindEntityDefDict( projectileName );
	} else {
		projectileDef = NULL;
	}
	savefile->ReadFloat( projectileRadius );
	savefile->ReadFloat( projectileSpeed );
	savefile->ReadVec3( projectileVelocity );
	savefile->ReadVec3( projectileGravity );
	// Older saves cache the old plasma speed for trajectory prediction.
	// Keep it in sync with newly spawned shots without touching bolts in flight.
	if ( projectileDef && !projectileName.Icmp("projectile_reprisal_zsec_plasma") ) {
		projectileVelocity = idProjectile::GetVelocity(projectileDef);
		projectileSpeed = projectileVelocity.Length();
	}
	projectile.Restore( savefile );
	savefile->ReadString( attack );

	savefile->ReadSoundShader( chat_snd );
	savefile->ReadInt( chat_min );
	savefile->ReadInt( chat_max );
	savefile->ReadInt( chat_time );
	savefile->ReadInt( i );
	talk_state = static_cast<talkState_t>( i );
	talkTarget.Restore( savefile );

	savefile->ReadInt( num_cinematics );
	savefile->ReadInt( current_cinematic );

	savefile->ReadBool( allowJointMod );
	focusEntity.Restore( savefile );
	savefile->ReadVec3( currentFocusPos );
	savefile->ReadInt( focusTime );
	savefile->ReadInt( alignHeadTime );
	savefile->ReadInt( forceAlignHeadTime );
	savefile->ReadAngles( eyeAng );
	savefile->ReadAngles( lookAng );
	savefile->ReadAngles( destLookAng );
	savefile->ReadAngles( lookMin );
	savefile->ReadAngles( lookMax );

	savefile->ReadInt( num );
	lookJoints.SetGranularity( 1 );
	lookJoints.SetNum( num );
	lookJointAngles.SetGranularity( 1 );
	lookJointAngles.SetNum( num );
	for( i = 0; i < num; i++ ) {
		savefile->ReadJoint( lookJoints[ i ] );
		savefile->ReadAngles( lookJointAngles[ i ] );
	}

	savefile->ReadFloat( shrivel_rate );
	savefile->ReadInt( shrivel_start );

	savefile->ReadInt( num );
	particles.SetNum( num );
	for  ( i = 0; i < particles.Num(); i++ ) {
		savefile->ReadParticle( particles[i].particle );
		savefile->ReadInt( particles[i].time );
		savefile->ReadJoint( particles[i].joint );
	}
	savefile->ReadBool( restartParticles );
	savefile->ReadBool( useBoneAxis );

	enemy.Restore( savefile );
	savefile->ReadVec3( lastVisibleEnemyPos );
	savefile->ReadVec3( lastVisibleEnemyEyeOffset );
	savefile->ReadVec3( lastVisibleReachableEnemyPos );
	savefile->ReadVec3( lastReachableEnemyPos );

	savefile->ReadBool( wakeOnFlashlight );

	savefile->ReadAngles( eyeMin );
	savefile->ReadAngles( eyeMax );

	savefile->ReadFloat( eyeVerticalOffset );
	savefile->ReadFloat( eyeHorizontalOffset );
	savefile->ReadFloat( eyeFocusRate );
	savefile->ReadFloat( headFocusRate );
	savefile->ReadInt( focusAlignTime );

	savefile->ReadJoint( flashJointWorld );
	savefile->ReadInt( muzzleFlashEnd );

	savefile->ReadJoint( focusJoint );
	savefile->ReadJoint( orientationJoint );
	savefile->ReadJoint( flyTiltJoint );

	savefile->ReadBool( restorePhysics );
	if ( savefile->GetInternalSavegameVersion() >= 3 ) {
		savefile->ReadInt( combatReactUntil );
		savefile->ReadInt( combatBlendOutAt );
		savefile->ReadInt( nextLimbReaction );
		savefile->ReadInt( buckleSide );
		savefile->ReadBool( impThrowInterrupted );
	}
	if ( savefile->GetInternalSavegameVersion() >= 4 ) {
		savefile->ReadInt( kickImpactUntil );
		savefile->ReadVec3( kickDirection );
		savefile->ReadInt( wallKneelAt );
	}

	// Set the AAS if the character has the correct gravity vector
	idVec3 gravity = spawnArgs.GetVector( "gravityDir", "0 0 -1" );
	gravity *= g_gravity.GetFloat();
	if ( gravity == gameLocal.GetGravity() ) {
		SetAAS();
	}

	SetCombatModel();
	corpseGore::PrecacheBodyMedia( this );
	LinkCombat();

	InitMuzzleFlash();

	CampaignBosses::Configure( *this );
	// An older save contains its own copy of the entity definition. Retune only
	// the former stock health pool, keeping injuries and authored map overrides.
	if ( !gameLocal.isMultiplayer ) {
		const idDict *definition = gameLocal.FindEntityDefDict( GetEntityDefName(), false );
		const int armor = EscortArmor( spawnArgs.GetInt( "rp_escort" ) );
		if ( armor && spawnArgs.GetBool( "reprisal_ally" ) ) {
			if ( health > 0 && !spawnArgs.GetInt("reprisal_test_desk") ) {
				fl.neverDormant = true;
				// Old saves do not have a player-side squad mask. Reconcile
				// after the player's own dictionary has been restored.
				spawnArgs.SetBool( "rp_confirm_escort", true );
			}
			// Pre-armor saves used 88 HP. Preserve the fraction still alive.
			// An explicit zero is spent armor and must survive repeated loads.
			if ( health > 0 && !spawnArgs.FindKey( "rp_escort_armor" ) ) {
				const int pool = Max( 1, spawnArgs.GetInt( "health", "88" ) );
				health = idMath::ClampInt( 1, ESCORT_HEALTH, ( health * ESCORT_HEALTH + pool / 2 ) / pool );
				spawnArgs.SetInt( "health", ESCORT_HEALTH );
				spawnArgs.SetInt( "rp_escort_armor", armor );
			}
		} else if ( definition ) {
			const int previous = definition->GetInt( "reprisal_previous_health" );
			const int last = definition->GetInt( "reprisal_last_health" );
			const int savedPool = spawnArgs.GetInt( "health" );
			const bool retailPool = previous > 0 && savedPool == previous && !spawnArgs.FindKey("reprisal_previous_health");
			const bool formerPool = last > 0 && savedPool == last && !spawnArgs.FindKey("reprisal_last_health");
			if ( retailPool || formerPool ) {
				const int maximum = definition->GetInt( "health" );
				if ( health > 0 ) health = Max( 1, int((static_cast<long long>(health)*maximum + savedPool/2) / savedPool) );
				spawnArgs.SetInt( "health", maximum );
				spawnArgs.SetInt( "reprisal_previous_health", previous );
				if ( last ) spawnArgs.SetInt( "reprisal_last_health", last );
			}
		}
	}
	InitRevenantLaunchers();
	InitCorpseResurrection();
	InitResidentWatch( true );

	// Link the script variables back to the scriptobject
	LinkScriptVariables();

	// Older saves can contain wound triangles attached to the spider skin or flying skull.
	if ( !gameLocal.isMultiplayer && UsesRetailDeath( this ) ) {
		if ( renderEntity.blood ) SetModelBlood( NULL );
		if ( health <= 0 && renderEntity.shaderParms[ SHADERPARM_TIME_OF_DEATH ] ) ApplyTriteBurnSkin();
	}

	// A save from an earlier version can contain a corpse midway through burning.
	if ( !IsHidden() && renderEntity.shaderParms[ SHADERPARM_TIME_OF_DEATH ] && KeepsCorpse() ) {
		Event_ClearBurn();
	}

	if ( restorePhysics ) {
		RestorePhysics( &physicsObj );
	}
	if ( spawnArgs.FindKey("reprisal_pinky_charge") || spawnArgs.FindKey("reprisal_charge_phase") ) RestoreRetiredPinkyCharge();
}

/*
=====================
idAI::Spawn
=====================
*/
void idAI::Spawn( void ) {
	if ( !gameLocal.isMultiplayer && !idStr::Icmp(GetEntityDefName(),"monster_demon_hellknight") ) {
		gameLocal.FindEntityDef("damage_reprisal_knight_slam");
		declManager->FindType(DECL_FX,"fx/reprisal_knight_slam");
		declManager->FindType(DECL_FX,"fx/reprisal_knight_charge");
		declManager->FindType(DECL_PARTICLE,"reprisal_knight_edge");
		declManager->FindMaterial("fx/reprisal/psi_front");
	}
	// An older locally generated monster definition can still contain the retired opt-in.
	spawnArgs.Delete( "reprisal_pinky_charge" );
	const int dropChance = spawnArgs.GetInt( "reprisal_cell_drop_one_in" );
	if ( dropChance > 1 && gameLocal.random.RandomInt( dropChance ) ) spawnArgs.Delete( "def_dropDeathItem9" );
	const char			*jointname;
	const idKeyValue	*kv;
	idStr				jointName;
	idAngles			jointScale;
	jointHandle_t		joint;
	idVec3				local_dir;
	bool				talks;
  int         spawner;  //Added for COOP. 

/*
  TODO: Take in account this spawn args
trigger_anim
target
ideas:
1. Spawn a duplicated version of this monster but without targets at all
2.
*/

	if ( !g_monsters.GetBool() ) {
		PostEventMS( &EV_Remove, 0 );
		return;
	}

	spawnArgs.GetInt(	"team",					"1",		team );
	spawnArgs.GetInt(	"rank",					"0",		rank );
	spawnArgs.GetInt(	"fly_offset",			"0",		fly_offset );
	spawnArgs.GetFloat( "fly_speed",			"100",		fly_speed );
	spawnArgs.GetFloat( "fly_bob_strength",		"50",		fly_bob_strength );
	spawnArgs.GetFloat( "fly_bob_vert",			"2",		fly_bob_horz );
	spawnArgs.GetFloat( "fly_bob_horz",			"2.7",		fly_bob_vert );
	spawnArgs.GetFloat( "fly_seek_scale",		"4",		fly_seek_scale );
	spawnArgs.GetFloat( "fly_roll_scale",		"90",		fly_roll_scale );
	spawnArgs.GetFloat( "fly_roll_max",			"60",		fly_roll_max );
	spawnArgs.GetFloat( "fly_pitch_scale",		"45",		fly_pitch_scale );
	spawnArgs.GetFloat( "fly_pitch_max",		"30",		fly_pitch_max );

	spawnArgs.GetFloat( "melee_range",			"64",		melee_range );
	spawnArgs.GetFloat( "projectile_height_to_distance_ratio",	"1", projectile_height_to_distance_ratio );

	spawnArgs.GetFloat( "turn_rate",			"360",		turnRate );

	spawnArgs.GetBool("allow_fast_monsters",	"1",		allowFastMonsters); //For coop

	spawnArgs.GetBool( "talks",					"0",		talks );
	if ( spawnArgs.GetString( "npc_name", NULL ) != NULL ) {
		if ( talks ) {
			talk_state = TALK_OK;
		} else {
			talk_state = TALK_BUSY;
		}
	} else {
		talk_state = TALK_NEVER;
	}

	spawnArgs.GetBool( "animate_z",				"0",		disableGravity );
	spawnArgs.GetBool( "af_push_moveables",		"0",		af_push_moveables );
	spawnArgs.GetFloat( "kick_force",			"4096",		kickForce );
	spawnArgs.GetBool( "ignore_obstacles",		"0",		ignore_obstacles );
	spawnArgs.GetFloat( "blockedRadius",		"-1",		blockedRadius );
	spawnArgs.GetInt( "blockedMoveTime",		"750",		blockedMoveTime );
	spawnArgs.GetInt( "blockedAttackTime",		"750",		blockedAttackTime );

	spawnArgs.GetInt(	"num_cinematics",		"0",		num_cinematics );
	spawnArgs.GetInt(	"spawner",		"0",		spawner );
	current_cinematic = 0;

	if (!gameLocal.mpGame.IsGametypeCoopBased() || !gameLocal.isRestartingMap) { //fix for coop
		LinkScriptVariables();
	}

	fl.takedamage		= !spawnArgs.GetBool( "noDamage" );
	enemy				= NULL;
	allowMove			= true;
	allowHiddenMovement = false;
	
	//FIXME: I only exist to avoid a crash when killing an AI with a model_death (ex: lost soul) in coop
	haveModelDeath = false;
	const char* modelDeath;
	if (spawnArgs.GetString( "model_death", "", &modelDeath )) {
		haveModelDeath = true;
	}
	//end FIXME

	animator.RemoveOriginOffset( true );

	// create combat collision hull for exact collision detection
	SetCombatModel();
	corpseGore::PrecacheBodyMedia( this );

	lookMin	= spawnArgs.GetAngles( "look_min", "-80 -75 0" );
	lookMax	= spawnArgs.GetAngles( "look_max", "80 75 0" );

	lookJoints.SetGranularity( 1 );
	lookJointAngles.SetGranularity( 1 );
	kv = spawnArgs.MatchPrefix( "look_joint", NULL );
	while( kv ) {
		jointName = kv->GetKey();
		jointName.StripLeadingOnce( "look_joint " );
		joint = animator.GetJointHandle( jointName );
		if ( joint == INVALID_JOINT ) {
			gameLocal.Warning( "Unknown look_joint '%s' on entity %s", jointName.c_str(), name.c_str() );
		} else {
			jointScale = spawnArgs.GetAngles( kv->GetKey(), "0 0 0" );
			jointScale.roll = 0.0f;

			// if no scale on any component, then don't bother adding it.  this may be done to
			// zero out rotation from an inherited entitydef.
			if ( jointScale != ang_zero ) {
				lookJoints.Append( joint );
				lookJointAngles.Append( jointScale );
			}
		}
		kv = spawnArgs.MatchPrefix( "look_joint", kv );
	}

	// calculate joint positions on attack frames so we can do proper "can hit" tests
	CalculateAttackOffsets();

	eyeMin				= spawnArgs.GetAngles( "eye_turn_min", "-10 -30 0" );
	eyeMax				= spawnArgs.GetAngles( "eye_turn_max", "10 30 0" );
	eyeVerticalOffset	= spawnArgs.GetFloat( "eye_verticle_offset", "5" );
	eyeHorizontalOffset = spawnArgs.GetFloat( "eye_horizontal_offset", "-8" );
	eyeFocusRate		= spawnArgs.GetFloat( "eye_focus_rate", "0.5" );
	headFocusRate		= spawnArgs.GetFloat( "head_focus_rate", "0.1" );
	focusAlignTime		= SEC2MS( spawnArgs.GetFloat( "focus_align_time", "1" ) );

	flashJointWorld = animator.GetJointHandle( spawnArgs.GetString( "muzzle_flash_joint", "flash" ) );

	if ( head.GetEntity() ) {
		idAnimator *headAnimator = head.GetEntity()->GetAnimator();

		jointname = spawnArgs.GetString( "bone_focus" );
		if ( *jointname ) {
			focusJoint = headAnimator->GetJointHandle( jointname );
			if ( focusJoint == INVALID_JOINT ) {
				gameLocal.Warning( "Joint '%s' not found on head on '%s'", jointname, name.c_str() );
			}
		}
	} else {
		jointname = spawnArgs.GetString( "bone_focus" );
		if ( *jointname ) {
			focusJoint = animator.GetJointHandle( jointname );
			if ( focusJoint == INVALID_JOINT ) {
				gameLocal.Warning( "Joint '%s' not found on '%s'", jointname, name.c_str() );
			}
		}
	}

	jointname = spawnArgs.GetString( "bone_orientation" );
	if ( *jointname ) {
		orientationJoint = animator.GetJointHandle( jointname );
		if ( orientationJoint == INVALID_JOINT ) {
			gameLocal.Warning( "Joint '%s' not found on '%s'", jointname, name.c_str() );
		}
	}

	jointname = spawnArgs.GetString( "bone_flytilt" );
	if ( *jointname ) {
		flyTiltJoint = animator.GetJointHandle( jointname );
		if ( flyTiltJoint == INVALID_JOINT ) {
			gameLocal.Warning( "Joint '%s' not found on '%s'", jointname, name.c_str() );
		}
	}

	InitMuzzleFlash();

	physicsObj.SetSelf( this );
	physicsObj.SetClipModel( new idClipModel( GetPhysics()->GetClipModel() ), 1.0f );
	physicsObj.SetMass( spawnArgs.GetFloat( "mass", "100" ) );

	if ( spawnArgs.GetBool( "big_monster" ) ) {
		physicsObj.SetContents( 0 );
		physicsObj.SetClipMask( MASK_MONSTERSOLID & ~CONTENTS_BODY );
	} else {
		if ( use_combat_bbox ) {
			physicsObj.SetContents( CONTENTS_BODY|CONTENTS_SOLID|CONTENTS_PLAYERCLIP ); //CONTENTS_PLAYERCLIP added for coop
		} else {
			physicsObj.SetContents( CONTENTS_BODY|CONTENTS_PLAYERCLIP );//CONTENTS_PLAYERCLIP added for coop
		}
		physicsObj.SetClipMask( MASK_MONSTERSOLID );
	}

	// move up to make sure the monster is at least an epsilon above the floor
	physicsObj.SetOrigin( GetPhysics()->GetOrigin() + idVec3( 0, 0, CM_CLIP_EPSILON ) );

	if ( num_cinematics ) {
		physicsObj.SetGravity( vec3_origin );
	} else {
		idVec3 gravity = spawnArgs.GetVector( "gravityDir", "0 0 -1" );
		gravity *= g_gravity.GetFloat();
		physicsObj.SetGravity( gravity );
	}

	SetPhysics( &physicsObj );

	physicsObj.GetGravityAxis().ProjectVector( viewAxis[ 0 ], local_dir );
	current_yaw		= local_dir.ToYaw();
	ideal_yaw		= idMath::AngleNormalize180( current_yaw );

	move.blockTime = 0;

	SetAAS();

	projectile		= NULL;
	projectileDef	= NULL;
	projectileClipModel	= NULL;
	idStr projectileName;
	if ( spawnArgs.GetString( "def_projectile", "", projectileName ) && projectileName.Length() ) {
		projectileDef = gameLocal.FindEntityDefDict( projectileName );
		CreateProjectile( vec3_origin, viewAxis[ 0 ] );
		projectileRadius	= projectile.GetEntity()->GetPhysics()->GetClipModel()->GetBounds().GetRadius();
		projectileVelocity	= idProjectile::GetVelocity( projectileDef );
		projectileGravity	= idProjectile::GetGravity( projectileDef );
		projectileSpeed		= projectileVelocity.Length();
		delete projectile.GetEntity();
		projectile = NULL;
	}

	particles.Clear();
	restartParticles = true;
	useBoneAxis = spawnArgs.GetBool( "useBoneAxis" );
	SpawnParticles( "smokeParticleSystem" );

	if ( num_cinematics || spawnArgs.GetBool( "hide" ) || spawnArgs.GetBool( "teleport" ) || spawnArgs.GetBool( "trigger_anim" ) || gameLocal.isClient ) {
		fl.takedamage = false;
		physicsObj.SetContents( 0 );
		physicsObj.GetClipModel()->Unlink();
		if (!gameLocal.mpGame.IsGametypeCoopBased() || !gameLocal.isRestartingMap) { //fix for coop
			Hide();
		}
	} else {
		// play a looping ambient sound if we have one
		StartSound( "snd_ambient", SND_CHANNEL_AMBIENT, 0, false, NULL );
	}

	if ( health <= 0 ) {
		gameLocal.Warning( "entity '%s' doesn't have health set", name.c_str() );
		health = 1;
	}

  if (g_use_oc_difficulty.GetBool() && team == 1) {
    float extraHealthFactor = 1.0f + 0.25f*(float)gameLocal.mpGame.NumCoopClientsDifficulty();
    if (extraHealthFactor > 2.0f) {
      extraHealthFactor = 2.0f;
    }
    health = (int)((float)health*extraHealthFactor);
  }

	oldHealth = health;

	// set up monster chatter
	SetChatSound();

	BecomeActive( TH_THINK );

	if ( af_push_moveables ) {
		af.SetupPose( this, gameLocal.time );
		af.GetPhysics()->EnableClip();
	}

	CampaignBosses::Configure( *this );
	if ( CampaignBosses::IsSabaoth( *this ) ) SabaothArena::UpdateLauncher( *this, false );
	InitRevenantLaunchers();
	InitCorpseResurrection();

	// init the move variables
	StopMove( MOVE_STATUS_DONE );
	InitResidentWatch( false );
}

/*
===================
idAI::InitMuzzleFlash
===================
*/
void idAI::InitMuzzleFlash( void ) {
	const char			*shader;
	idVec3				flashColor;

	spawnArgs.GetString( "mtr_flashShader", "muzzleflash", &shader );
	spawnArgs.GetVector( "flashColor", "0 0 0", flashColor );
	float flashRadius = spawnArgs.GetFloat( "flashRadius" );
	flashTime = SEC2MS( spawnArgs.GetFloat( "flashTime", "0.25" ) );

	memset( &worldMuzzleFlash, 0, sizeof ( worldMuzzleFlash ) );

	worldMuzzleFlash.pointLight = true;
	worldMuzzleFlash.shader = declManager->FindMaterial( shader, false );
	worldMuzzleFlash.shaderParms[ SHADERPARM_RED ] = flashColor[0];
	worldMuzzleFlash.shaderParms[ SHADERPARM_GREEN ] = flashColor[1];
	worldMuzzleFlash.shaderParms[ SHADERPARM_BLUE ] = flashColor[2];
	worldMuzzleFlash.shaderParms[ SHADERPARM_ALPHA ] = 1.0f;
	worldMuzzleFlash.shaderParms[ SHADERPARM_TIMESCALE ] = 1.0f;
	worldMuzzleFlash.lightRadius[0] = flashRadius;
	worldMuzzleFlash.lightRadius[1]	= flashRadius;
	worldMuzzleFlash.lightRadius[2]	= flashRadius;

	worldMuzzleFlashHandle = -1;
}

/*
===================
idAI::List_f
===================
*/
void idAI::List_f( const idCmdArgs &args ) {
	int		e;
	idAI	*check;
	int		count;
	const char *statename;

	count = 0;

	gameLocal.Printf( "%-4s  %-20s %s\n", " Num", "EntityDef", "Name" );
	gameLocal.Printf( "------------------------------------------------\n" );
	for( e = 0; e < MAX_GENTITIES; e++ ) {
		check = static_cast<idAI *>(gameLocal.entities[ e ]);
		if ( !check || !check->IsType( idAI::Type ) ) {
			continue;
		}

		if ( check->state ) {
			statename = check->state->Name();
		} else {
			statename = "NULL state";
		}

		gameLocal.Printf( "%4i: %-20s %-20s %s  move: %d\n", e, check->GetEntityDefName(), check->name.c_str(), statename, check->allowMove );
		count++;
	}

	gameLocal.Printf( "...%d monsters\n", count );
}

/*
================
idAI::DormantBegin

called when entity becomes dormant
================
*/
void idAI::DormantBegin( void ) {
	if ( spawnArgs.FindKey("reprisal_frag_live") ) ReleaseOrdnance(true);
	if ( spawnArgs.GetInt("reprisal_cover_role") ) EndZSecCover();
	EndCorpseResurrection( false );
	// since dormant happens on a timer, we wont get to update particles to
	// hidden through the think loop, but we need to hide them though.
	if ( particles.Num() ) {
		for ( int i = 0; i < particles.Num(); i++ ) {
			particles[i].time = 0;
		}
	}

	if ( enemyNode.InList() ) {
		// remove ourselves from the enemy's enemylist
		enemyNode.Remove();
	}
	idActor::DormantBegin();
}

/*
================
idAI::DormantEnd

called when entity wakes from being dormant
================
*/
void idAI::DormantEnd( void ) {
	if ( enemy.GetEntity() && !enemyNode.InList() ) {
		// let our enemy know we're back on the trail
		enemyNode.AddToEnd( enemy.GetEntity()->enemyList );
	}

	if ( particles.Num() ) {
		for ( int i = 0; i < particles.Num(); i++ ) {
			particles[i].time = gameLocal.time;
		}
	}

	idActor::DormantEnd();
}

/*
=====================
idAI::Think
=====================
*/
// An armed grenade is one persistent entity. Transfer it from the hand
// to the projectile simulation exactly once, including death during the pitch.
void idAI::ReleaseOrdnance( bool fumble ) {
	const bool flush=spawnArgs.GetBool("rp_flushing");
	spawnArgs.Delete("rp_flushing");
	const int serial=spawnArgs.GetInt("reprisal_frag_live");
	spawnArgs.Delete("reprisal_frag_live");
	const int age=gameLocal.time-spawnArgs.GetInt("reprisal_frag_start");
	spawnArgs.Delete("reprisal_frag_start");
	if ( fumble ) animator.ForceUpdate();
	idEntityPtr<idProjectile> ref;
	if ( !serial || !ref.SetSpawnId(serial) || !ref.GetEntity() ) return;
	idProjectile *grenade=ref.GetEntity();
	if ( IsHidden() || gameLocal.inCinematic || cinematic ) { grenade->PostEventMS(&EV_Remove,0); return; }
	idVec3 start=grenade->GetPhysics()->GetOrigin();
	const idVec3 shoulder=physicsObj.GetOrigin()+idVec3(0,0,49);
	trace_t tr;
	gameLocal.clip.TraceBounds(tr,shoulder,start,idBounds(vec3_origin).Expand(3),MASK_SOLID,this);
	if ( tr.fraction<1 ) { start=tr.endpos; fumble=true; }
	idVec3 v;
	if ( flush && !fumble ) {
		if ( !FlushArc(*this,start,spawnArgs.GetVector("reprisal_frag_mark"),v) ) {
			// A friend stepped into the arc during the wind-up. Keep the
			// grenade safe, while an interrupted throw still drops it live.
			grenade->PostEventMS(&EV_Remove,0);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Flush withheld %s\n",GetName());
			return;
		}
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Flush released %s from %s velocity %s\n",GetName(),start.ToString(1),v.ToString(1));
	} else if ( !fumble ) {
		const idVec3 target=spawnArgs.GetVector("reprisal_frag_mark");
		float t=idMath::ClampFloat(.63f,1.05f,(target-start).Length()/585.f);
		v=(target-start)/t+idVec3(0,0,400*t);
		// Abort a throw into the ceiling or a guard who has stepped in front.
		idVec3 last=start;
		for ( int i=1;i<=8;++i ) {
			const float s=t*i/8.f;
			idVec3 next=start+v*s-idVec3(0,0,400*s*s);
			gameLocal.clip.TraceBounds(tr,last,next,idBounds(vec3_origin).Expand(3),MASK_SHOT_BOUNDINGBOX,this);
			if ( tr.fraction<1 && gameLocal.entities[tr.c.entityNum]!=gameLocal.GetLocalPlayer() ) {
				if ( i<6 ) fumble=true;
				break;
			}
			last=next;
		}
	}
	if ( !fumble ) spawnArgs.SetInt("reprisal_frag_follow",gameLocal.time);
	if ( fumble ) v=renderEntity.axis[1]*36.f+idVec3(0,0,-24)+physicsObj.GetLinearVelocity()*.33f;
	grenade->spawnArgs.SetVector("velocity",v);
	v.Normalize();
	grenade->Launch(start,v,vec3_origin,Max(0.f,age*.001f));
	grenade->StartSoundShader(declManager->FindSound("player_handgrenade_throw"),SND_CHANNEL_BODY,0,false,NULL);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("ZSec grenade %s age=%d %s\n",fumble?"dropped":"thrown",age,GetName());
}

bool idAI::GuardOrdnance() {
	const int now=gameLocal.time;
	idPlayer *player=gameLocal.GetLocalPlayer();
	const bool fixture=spawnArgs.GetBool("reprisal_lab_frag");
	const bool flush=spawnArgs.GetBool("rp_flushing");
	if ( !spawnArgs.FindKey("reprisal_frag_live") ) {
		if ( !player || now<spawnArgs.GetInt("reprisal_frag_check") || gameLocal.isMultiplayer ) return false;
		spawnArgs.SetInt("reprisal_frag_check",now+340);
		if ( health<=0 || gameLocal.inCinematic || cinematic || num_cinematics || !physicsObj.OnGround() ||
		     !CanTakeLimbWound() || kickImpactUntil || AttackInterrupted() || spawnArgs.FindKey("reprisal_pair_peer") ||
		     spawnArgs.GetInt("reprisal_cover_role") || spawnArgs.GetInt("remake_sever_mask") ||
		     player->health<=0 || player->IsHidden() || (!fixture && !flush && (GetEnemy()!=player || !AI_ENEMY_VISIBLE ||
		     now<gameLocal.world->spawnArgs.GetInt("reprisal_frag_safe"))) ) return false;
		const idVec3 mark=flush?spawnArgs.GetVector("reprisal_frag_mark"):player->GetPhysics()->GetOrigin()+idVec3(0,0,9);
		idVec3 delta=mark-idVec3(0,0,9)-physicsObj.GetOrigin();
		if ( delta.LengthSqr()<Square(235.f) || delta.LengthSqr()>Square(674.f) || idMath::Fabs(delta.z)>98 ||
		     (!flush && !CanSee(player,false)) || animator.GetJointHandle("Lhand")==INVALID_JOINT ||
		     animator.GetJointHandle("Luparm")==INVALID_JOINT || animator.GetJointHandle("Lloarm")==INVALID_JOINT ||
		     animator.GetJointHandle("Chest")==INVALID_JOINT ) return false;
		if ( !flush ) {
			const idVec3 start=physicsObj.GetOrigin()+idVec3(0,0,56);
			trace_t arc;
			const idVec3 apex=(mark+start)*.5f+idVec3(0,0,Min(108.f,52.f+delta.Length()*.083f));
			gameLocal.clip.TraceBounds(arc,start,apex,idBounds(vec3_origin).Expand(4),MASK_SHOT_BOUNDINGBOX,this);
			if ( arc.fraction<1 ) return false;
		}
		idVec3 palm; idMat3 axis;
		if ( !GetJointWorldTransform(animator.GetJointHandle("Lhand"),now,palm,axis) ||
		     !StartCombatReaction("idle",guardPitch::durationMS) ) return false;
		Event_SetAngles(idAngles(0,delta.ToYaw(),0));
		StopMove(MOVE_STATUS_DONE);
		idDict args;
		args.Set("classname","projectile_grenade");
		args.SetFloat("fuse",flush?3.15f:3.35f); args.SetFloat("gravity",800);
		if ( flush ) {
			args.SetFloat("linear_friction",0.f);
			args.SetBool("rp_flush_round",true);
			if ( spawnArgs.GetInt("reprisal_test_desk") ) args.SetInt("reprisal_test_desk",spawnArgs.GetInt("reprisal_test_desk"));
		}
		args.SetFloat("bounce",flush?.115f:.21f); args.SetFloat("contact_friction",flush?.74f:.5f);
		args.SetBool("detonate_on_actor",false); args.SetBool("detonate_on_world",false);
		args.SetBool("reprisal_grenade_enemy_contact",true);
		idEntity *e=NULL;
		if ( !gameLocal.SpawnEntityDef(args,&e) || !e || !e->IsType(idProjectile::Type) ) return false;
		static_cast<idProjectile*>(e)->Create(this,palm,renderEntity.axis[0]);
		spawnArgs.Delete("reprisal_lab_wait");
		spawnArgs.SetInt("reprisal_frag_live",gameLocal.GetSpawnId(e));
		spawnArgs.SetInt("reprisal_frag_start",now);
		spawnArgs.SetInt("reprisal_frag_check",now+12200);
		spawnArgs.SetVector("reprisal_frag_mark",mark);
		if ( !fixture && !flush ) gameLocal.world->spawnArgs.SetInt("reprisal_frag_safe",now+6500);
		StartSoundShader(declManager->FindSound("player_grenade_use"),SND_CHANNEL_BODY,0,false,NULL);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("ZSec grenade primed %s\n",GetName());
	}
	const int age=now-spawnArgs.GetInt("reprisal_frag_start");
	idEntityPtr<idProjectile> ref;
	if ( !player || !ref.SetSpawnId(spawnArgs.GetInt("reprisal_frag_live")) || !ref.GetEntity() ||
	     kickImpactUntil || spawnArgs.GetInt("remake_sever_mask") || combatReactUntil!=now-age+guardPitch::durationMS ||
	     spawnArgs.FindKey("reprisal_hook_tug") || GetPhysics()!=&physicsObj ) {
		ReleaseOrdnance(true); return false;
	}
	// Resolve this tick's hand in the same world pose that will be rendered.
	// Clear legacy look overrides too, including a save made partway through a toss.
	physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false); RunPhysics();
	if ( health<=0 || IsHidden() || GetPhysics()!=&physicsObj ) {
		ReleaseOrdnance(true);
		return true;
	}
	walkIK.ClearJointMods();
	for (int i=0;i<lookJoints.Num();++i) animator.ClearJoint(lookJoints[i]);
	animator.ClearJoint(animator.GetJointHandle("Lloarm"));
	animator.ForceUpdate();
	idVec3 palm, knuckle; idMat3 axis;
	if ( !GetJointWorldTransform(animator.GetJointHandle("Lhand"),now,palm,axis) ) {
		ReleaseOrdnance(true);
		return true;
	}
	// The Lhand origin is at the wrist. Seat the existing projectile inside
	// the grip, short of the index knuckle, and launch from this exact point.
	if ( GetJointWorldTransform(animator.GetJointHandle("Lindex1"),now,knuckle,axis) )
		palm+=(knuckle-palm)*.75f;
	else palm+=renderEntity.axis[0]*2;
	if ( idProjectile *frag=ref.GetEntity() ) {
		frag->SetOrigin(palm);
		frag->UpdateVisuals();
	}
	if ( age>=guardPitch::releaseMS ) ReleaseOrdnance(false);
	return true;
}

// The stock 24hole track carries the stride on Body2 rather than on
// origin. Move the collision hull with the body from the lip of the vent.
void idAI::EmergeFromDuct() {
	const int clip=animator.GetAnim("24hole");
	if ( !clip || animator.GetJointHandle("Body2")==INVALID_JOINT || move.moveType!=MOVETYPE_ANIM ) return;
	const int ms=animator.AnimLength(clip);
	if ( ms<300 || ms>2100 || !StartCombatReaction("24hole",ms+160) ) return;
	animator.Clear(ANIMCHANNEL_ALL,gameLocal.time,0);
	animator.PlayAnim(ANIMCHANNEL_ALL,clip,gameLocal.time,0);
	animator.CurrentAnim(ANIMCHANNEL_ALL)->AllowFrameCommands(false);
	spawnArgs.SetInt("reprisal_duct_end",combatReactUntil);
	spawnArgs.SetVector("reprisal_duct_from",physicsObj.GetOrigin());
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Vent crawl %s %d ms\n",GetName(),ms);
}

bool idAI::AdvanceFromDuct() {
	const jointHandle_t body=animator.GetJointHandle("Body2");
	if ( body!=INVALID_JOINT ) animator.ClearJoint(body);
	idVec3 offset; idMat3 axis;
	if ( body==INVALID_JOINT || health<=0 || kickImpactUntil || gameLocal.inCinematic ||
	     gameLocal.time>=combatReactUntil-160 || combatReactUntil!=spawnArgs.GetInt("reprisal_duct_end") ||
	     !animator.GetJointTransform(body,gameLocal.time,offset,axis) ) {
		spawnArgs.Delete("reprisal_duct_end");
		spawnArgs.Delete("reprisal_duct_from");
		return false;
	}
	const idVec3 from=spawnArgs.GetVector("reprisal_duct_from");
	const float along=idMath::ClampFloat(0,1,(offset.x+77.f)/76.f);
	idVec3 delta=from+viewAxis[0]*(56*along)-physicsObj.GetOrigin();
	delta.z=0;
	delta.Truncate(5);
	animator.SetJointPos(body,JOINTMOD_WORLD,idVec3(-offset.x,0,0));
	physicsObj.SetDelta(delta); physicsObj.ForceDeltaMove(false);
	RunPhysics();
	AI_ONGROUND=physicsObj.OnGround();
	return true;
}

// Existing campaign residents keep their floor position if the entire
// drop corridor or the space occupied by the claws is obstructed.
void idAI::LeaveCeiling( bool leap ) {
	spawnArgs.Delete("reprisal_perch");
	if ( !spawnArgs.FindKey("reprisal_ceiling") ) return;
	spawnArgs.Delete("reprisal_ceiling");
	animator.Clear(ANIMCHANNEL_ALL,gameLocal.time,115);
	physicsObj.ForceDeltaMove(false);
	physicsObj.UseFlyMove(false);
	idPlayer *p=gameLocal.GetLocalPlayer();
	idVec3 toward=vec3_origin;
	if ( leap && p && p->health>0 ) {
		toward=p->GetPhysics()->GetOrigin()-physicsObj.GetOrigin(); toward.z=0;
		Event_SetAngles(idAngles(0,toward.ToYaw(),0));
		toward.Truncate(93);
		// The leap already has an entrance pose and sound. A second sight
		// animation after landing delayed the first attack.
		if ( residentWatch != WATCH_NONE && !idStr::Icmp( spawnArgs.GetString( "on_activate" ), "sight" ) )
			spawnArgs.Set( "on_activate", "" );
		SetEnemy(p); ActivateSpawn(p);
		StartCombatReaction("jump_loop",400);
		StartSound("snd_sight",SND_CHANNEL_VOICE,0,false,NULL);
	}
	physicsObj.SetLinearVelocity(toward*2.35f-idVec3(0,0,85));
	BecomeActive(TH_THINK|TH_PHYSICS);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ambush release %s leap=%d\n",GetName(),leap);
}

bool idAI::CeilingWatch() {
	const int now=gameLocal.time;
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( health<=0 || IsHidden() || gameLocal.isMultiplayer || cinematic || num_cinematics || !p ||
	     move.moveType!=MOVETYPE_ANIM || GetPhysics()!=&physicsObj || AttackInterrupted() ||
	     spawnArgs.FindKey("reprisal_hook_tug") || kickImpactUntil ) {
		LeaveCeiling(false); return false;
	}
	if ( !spawnArgs.FindKey("reprisal_ceiling") ) {
		const bool lab=spawnArgs.GetBool("reprisal_lab_perch");
		const int anim=animator.GetAnim("ceilinghang");
		const idVec3 foot=physicsObj.GetOrigin();
		if ( !anim || (!lab && (foot-p->GetPhysics()->GetOrigin()).LengthSqr()<Square(310.f)) ||
		     (!lab && gameLocal.world->spawnArgs.GetInt("reprisal_perches")>=1) ) {
			LeaveCeiling(false); return false;
		}
		const idVec3 up(0,0,1);
		trace_t roof;
		gameLocal.clip.TracePoint(roof,foot+up*70,foot+up*(lab?520:244),MASK_SOLID,this);
		const float height=roof.endpos.z-foot.z;
		if ( roof.fraction>=1 || roof.c.normal.z>-.94f || height<119 || roof.c.entityNum!=ENTITYNUM_WORLD ||
		     (roof.c.material && (roof.c.material->GetSurfaceFlags()&SURF_NOIMPACT)) ) {
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ambush skip %s roof=%.1f\n",GetName(),height);
			LeaveCeiling(false); return false;
		}
		const idVec3 perch=roof.endpos-up*90.f;
		trace_t space;
		gameLocal.clip.TraceBounds(space,foot+up*2,perch,physicsObj.GetBounds(),MASK_MONSTERSOLID,this);
		if ( space.fraction<1 ) {
			LeaveCeiling(false); return false;
		}
		const idBounds spread(idVec3(-31,-31,47),idVec3(31,31,86));
		gameLocal.clip.TraceBounds(space,perch,perch+up,spread,MASK_MONSTERSOLID,this);
		if ( space.fraction<1 ) { LeaveCeiling(false); return false; }
		if ( !lab ) gameLocal.world->spawnArgs.SetInt("reprisal_perches",1);
		spawnArgs.SetInt("reprisal_ceiling",now);
		spawnArgs.SetInt("reprisal_perch_hp",health);
		StopMove(MOVE_STATUS_DONE);
		walkIK.ClearJointMods();
		physicsObj.SetLinearVelocity(vec3_origin);
		SetOrigin(perch);
		animator.CycleAnim(ANIMCHANNEL_ALL,anim,now,0);
		animator.CurrentAnim(ANIMCHANNEL_ALL)->AllowFrameCommands(false);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ambush perch %s z=%.1f\n",GetName(),perch.z);
	}
	const idVec3 here=physicsObj.GetOrigin();
	const idVec3 delta=p->GetPhysics()->GetOrigin()-here;
	if ( !gameLocal.inCinematic && (health<spawnArgs.GetInt("reprisal_perch_hp") ||
	     (delta.ToVec2().LengthSqr()<Square(192.f) && idMath::Fabs(delta.z)<360 && p->health>0 && !p->IsHidden())) ) {
		trace_t tr;
		gameLocal.clip.TracePoint(tr,here+idVec3(0,0,54),p->GetEyePosition(),MASK_SOLID,this);
		if ( tr.fraction>=1 || health<spawnArgs.GetInt("reprisal_perch_hp") ) {
			LeaveCeiling(tr.fraction>=1); return false;
		}
	}
	UpdateAnimation(); UpdateVisuals(); Present(); LinkCombat();
	return true;
}

// The prop owns a short-lived, shadowless projected light. Its orientation
// is inherited by binding so the spot rotates even during free flight.
void idAI::SpillLamp() {
	if ( gameLocal.isMultiplayer || !gameLocal.world || gameLocal.inCinematic || cinematic || IsHidden() ||
	     spawnArgs.GetBool("reprisal_resurrected") || spawnArgs.FindKey("reprisal_lamp_spent") ) return;
	const bool lab=spawnArgs.GetBool("reprisal_lab_lamp");
	if ( !lab && (idStr::Icmpn(GetEntityDefName(),"monster_zsec_",13) || spawnArgs.GetInt("reprisal_test_desk") ||
	     (!spawnArgs.GetBool("reprisal_grenadier") && entityNumber%3!=1) ||
	     gameLocal.time<gameLocal.world->spawnArgs.GetInt("reprisal_lamp_after")) ) return;
	const idVec3 at=GetPhysics()->GetAbsBounds().GetCenter()+idVec3(0,0,12);
	idDict args;
	args.Set("model","models/items/flashlight/flashlight2_world.lwo");
	args.SetBool("reprisal_fallen_light",true);
	args.SetBool("nodrop",true);
	args.SetBool("noshadows",true);
	args.SetFloat("mass",1.3f); args.SetFloat("bouncyness",.28f); args.SetFloat("friction",.48f);
	args.SetVector("origin",at); args.SetFloat("angle",renderEntity.axis[0].ToYaw()+90);
	const int owner=spawnArgs.GetInt("reprisal_test_desk");
	if ( owner ) args.SetInt("reprisal_test_desk",owner);
	idEntity *lamp=gameLocal.SpawnEntityType(idMoveable::Type,&args);
	if ( !lamp ) return;
	spawnArgs.SetBool("reprisal_lamp_spent",true);
	if ( !lab ) gameLocal.world->spawnArgs.SetInt("reprisal_lamp_after",gameLocal.time+8100);
	lamp->GetPhysics()->SetContents(CONTENTS_RENDERMODEL);
	lamp->GetPhysics()->SetClipMask(MASK_SOLID);
	lamp->GetPhysics()->SetLinearVelocity(renderEntity.axis[1]*68+idVec3(0,0,71));
	lamp->GetPhysics()->SetAngularVelocity(idVec3(3,8,7));
	lamp->PostEventMS(&EV_Remove,21000);
	args.Clear();
	args.SetVector("origin",at+renderEntity.axis[0]*8.5f+idVec3(0,0,1));
	args.SetVector("light_target",idVec3(325,0,0));
	args.SetVector("light_right",idVec3(0,-118,0));
	args.SetVector("light_up",idVec3(0,0,118));
	args.SetVector("_color",idVec3(.72f,.81f,.94f));
	args.Set("texture","lights/flashlight5"); args.SetBool("noshadows",true);
	args.SetFloat("angle",renderEntity.axis[0].ToYaw());
	if ( owner ) args.SetInt("reprisal_test_desk",owner);
	idEntity *beam=gameLocal.SpawnEntityType(idLight::Type,&args);
	if ( beam ) {
		beam->Bind(lamp,true); beam->UpdateVisuals();
		beam->PostEventMS(&EV_Remove,15500);
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Dropped lamp %s\n",GetName());
}

// Turn the root motion in the stock evade into a physical move. Sample
// the whole corridor, including support at the midpoint and landing.
bool idAI::DiveFromFrag( const idVec3 &threat ) {
	return TryEvasion(threat,false);
}

bool idAI::TryEvasion( const idVec3 &threat, bool crossfire ) {
	const int now=gameLocal.time;
	const bool demon=!idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_imp") ||
		!idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_maggot") ||
		!idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_pinky");
	if ( demon && (crossfire || enemy.GetEntity()!=gameLocal.GetLocalPlayer() || !state ||
	     !strstr(state->Name(),"state_Combat") || attack.Length() || projectile.GetEntity() ||
	     spawnArgs.GetBool("reprisal_bad_leg") || spawnArgs.FindKey("reprisal_cast_slide") ||
	     !AI_ONGROUND || spawnArgs.GetBool("boss") || !allowMove) ) return false;
	if ( (!demon && idStr::Icmpn(GetEntityDefName(),"monster_zsec_",13)) || cinematic || !CanTakeLimbWound() ||
	     AttackInterrupted() || ZSecDodgeAnim() || !physicsObj.OnGround() || kickImpactUntil ||
	     spawnArgs.GetInt("remake_sever_mask") || spawnArgs.FindKey("reprisal_frag_live") ||
	     now<spawnArgs.GetInt("reprisal_dive_next") || spawnArgs.FindKey("reprisal_pair_peer") ||
	     spawnArgs.GetInt("reprisal_cover_role") || spawnArgs.GetBool("reprisal_ally") ||
	     spawnArgs.GetBool("reprisal_range_disarmed") || spawnArgs.FindKey("reprisal_daze_kind") ||
	     spawnArgs.FindKey("reprisal_seat_start") || spawnArgs.FindKey("reprisal_hook_tug") ) return false;
	const idVec3 base=physicsObj.GetOrigin(), away=base-threat;
	if ( away.LengthSqr()>Square(crossfire?420.f:208.f) || idMath::Fabs(away.z)>87.f ) return false;
	trace_t tr;
	gameLocal.clip.TracePoint(tr,base+idVec3(0,0,39),threat,MASK_SOLID,this);
	if ( tr.fraction<.97f ) return false;
	for ( int i=0;i<2;++i ) {
		const bool left=(away*viewAxis[1]>=0)!=bool(i);
		const char *name=left?"evade_left":"evade_right";
		const int clip=animator.GetAnim(name);
		if ( !clip ) continue;
		idVec3 move=animator.TotalMovementDelta(clip)*viewAxis; move.z=0;
		const int ms=animator.AnimLength(clip);
		if ( move.LengthSqr()<Square(demon?20.f:32.f) || move.LengthSqr()>Square(demon?185.f:154.f) || ms<340 || ms>2350 ||
		     (move+away).LengthSqr()<away.LengthSqr()+Square(35.f) ) continue;
		idVec3 up(0,0,1);
		gameLocal.clip.TraceBounds(tr,base+up,base+up+move,physicsObj.GetBounds(),MASK_MONSTERSOLID,this);
		if ( tr.fraction<1 ) continue;
		bool valid=true;
		for ( int j=1;j<=3;++j ) {
			const idVec3 q=base+move*(j/3.f);
			gameLocal.clip.TracePoint(tr,q+up*7,q-up*12,MASK_MONSTERSOLID,this);
			if ( tr.fraction==1 || tr.c.normal.z<.87f || tr.c.entityNum!=ENTITYNUM_WORLD ) { valid=false; break; }
		}
		if ( valid && crossfire ) {
			// Widen the angle to the face of the shield, never bypass its block.
			idPlayer *p=gameLocal.GetLocalPlayer();
			if ( !p ) return false;
			const idVec3 across=p->viewAngles.ToMat3()[1];
			if ( idMath::Fabs((away+move)*across) < idMath::Fabs(away*across)+42.f ) continue;
			gameLocal.clip.TracePoint(tr,base+move+up*49,p->GetEyePosition(),MASK_SHOT_BOUNDINGBOX,this);
			if ( tr.fraction<1 && tr.c.entityNum!=p->entityNumber ) continue;
		}
		if ( !valid || !StartCombatReaction(name,ms+52) ) continue;
		StopMove(MOVE_STATUS_DONE);
		walkIK.ClearJointMods();
		spawnArgs.SetInt("reprisal_dive_next",now+4200);
		spawnArgs.SetInt("reprisal_dive_until",combatReactUntil);
		spawnArgs.Delete("reprisal_impact_dummy");
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("%s %s %s %.1f units\n",crossfire?"Shield flank":"Frag dive",GetName(),name,move.Length());
		return true;
	}
	return false;
}

bool idAI::RecoilStep() {
	const int now=gameLocal.time;
	const bool dive=spawnArgs.FindKey("reprisal_dive_until");
	if ( dive && (combatReactUntil!=spawnArgs.GetInt("reprisal_dive_until") || now>=combatReactUntil) )
		spawnArgs.Delete("reprisal_dive_until");
	else if ( dive && health>0 && !kickImpactUntil && !gameLocal.inCinematic ) {
		idVec3 step;
		animator.GetDelta(now-gameLocal.msec,now,step);
		step.z=0;
		step.Truncate(12);
		physicsObj.SetDelta(step*viewAxis); physicsObj.ForceDeltaMove(false);
		RunPhysics(); AI_ONGROUND=physicsObj.OnGround(); return true;
	}
	if ( !spawnArgs.FindKey("reprisal_recoil_at") ) return false;
	const int age=now-spawnArgs.GetInt("reprisal_recoil_at");
	if ( age<30 ) return false; // collect the opening pellet cluster
	if ( age>565 || !CanTakeLimbWound() || kickImpactUntil || !physicsObj.OnGround() ||
	     spawnArgs.FindKey("reprisal_daze_kind") || spawnArgs.FindKey("reprisal_frag_live") ||
	     spawnArgs.FindKey("reprisal_seat_start") || spawnArgs.FindKey("reprisal_hook_tug") ||
	     spawnArgs.GetInt("reprisal_trample_down") || gameLocal.inCinematic ) {
		spawnArgs.Delete("reprisal_recoil_at"); return false;
	}
	const idVec3 dir=spawnArgs.GetVector("reprisal_recoil_dir");
	if ( !spawnArgs.GetBool("reprisal_recoil_moving") ) {
		const float lean=dir*viewAxis[1];
		const char *pose=idMath::Fabs(lean)>.46f ? (lean>0 ? "pain_right_arm" : "pain_left_arm") : "pain_chest";
		bool supported=true;
		trace_t tr;
		for ( int i=1;i<=2;++i ) {
			const idVec3 at=physicsObj.GetOrigin()+dir*(i*9.f);
			gameLocal.clip.TracePoint(tr,at+idVec3(0,0,5),at-idVec3(0,0,9),MASK_MONSTERSOLID,this);
			if ( tr.fraction>=1 || tr.c.normal.z<.83f ) supported=false;
		}
		if ( !supported || AttackInterrupted() || !StartCombatReaction(pose,545) ) {
			spawnArgs.Delete("reprisal_recoil_at"); return false;
		}
		spawnArgs.SetBool("reprisal_recoil_moving",true);
		spawnArgs.SetInt("reprisal_recoil_end",combatReactUntil);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Pellet brace %s %s\n",GetName(),pose);
	}
	if ( combatReactUntil!=spawnArgs.GetInt("reprisal_recoil_end") ) { spawnArgs.Delete("reprisal_recoil_at"); return false; }
	auto ease=[](float f){ f=idMath::ClampFloat(0,1,f);return f*f*(3-2*f); };
	auto stride=[&](int t){ return 6*ease((t-30)/90.f)+10*ease((t-94)/211.f)-2*ease((t-350)/190.f); };
	const float weight=idMath::ClampFloat(.55f,1,spawnArgs.GetInt("reprisal_injury_damage")/42.f);
	physicsObj.SetDelta(dir*((stride(age)-stride(age-gameLocal.msec))*weight));
	physicsObj.ForceDeltaMove(false); RunPhysics(); return true;
}

// The existing dropped weapon owns the muzzle origin. There is no last
// aim correction or invisible shot after the gun is picked up or destroyed.
void idAI::DyingBurst() {
	const int now=gameLocal.time;
	const int age=now-spawnArgs.GetInt("reprisal_fall_volley"), n=spawnArgs.GetInt("reprisal_fall_round");
	idEntityPtr<idEntity> drop;
	drop.SetSpawnId(spawnArgs.GetInt("reprisal_fall_gun"));
	idEntity *gun=drop.GetEntity();
	if ( age>385 || n>=3 || health>0 || !af.IsActive() || IsHidden() || gameLocal.inCinematic ||
	     spawnArgs.GetInt("remake_sever_mask") || !gun || gun->IsHidden() || !gameLocal.GetLocalPlayer() ||
	     gameLocal.GetLocalPlayer()->health<=0 || gameLocal.GetLocalPlayer()->objectiveSystemOpen ) {
		spawnArgs.Delete("reprisal_fall_volley");return;
	}
	if ( age<65+n*105 ) return;
	spawnArgs.SetInt("reprisal_fall_round",n+1);
	const idVec3 org=gun->GetPhysics()->GetOrigin();
	const float side=(entityNumber&1)?1.f:-1.f;
	idVec3 f=spawnArgs.GetVector("reprisal_fall_dir")*idAngles(-4.f-8*n,side*(3+6*n),0).ToMat3();
	trace_t tr;
	gameLocal.clip.TracePoint(tr,org,org+f*16,MASK_SHOT_BOUNDINGBOX,gun);
	if ( tr.fraction<1 ) return;
	idDict a;
	a.Set("classname","projectile_bullet_zsec_machinegun");
	if ( spawnArgs.GetInt("reprisal_test_desk") ) a.SetInt("reprisal_test_desk",spawnArgs.GetInt("reprisal_test_desk"));
	idEntity *e=NULL;
	if ( !gameLocal.SpawnEntityDef(a,&e) || !e || !e->IsType(idProjectile::Type) ) return;
	idProjectile *shot=static_cast<idProjectile*>(e);
	shot->Create(this,tr.endpos,f); shot->Launch(tr.endpos,f,vec3_origin,0,1,.65f);
	gun->StartSoundShader(declManager->FindSound("monster_machinegun_fire"),SND_CHANNEL_WEAPON,0,false,NULL);
	gun->GetPhysics()->SetAngularVelocity(gun->GetPhysics()->GetAngularVelocity()+f.Cross(idVec3(0,0,1))*.67f);
	TriggerWeaponEffects(tr.endpos);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Falling SMG %s round %d\n",GetName(),n+1);
}


#include "SquadNoise.h"
#include "Escort.inl"
#include "Passage.inl"
#include "AirlockExit.inl"
#include "EscortTransit.inl"

// Survivors use the security skeleton but never inherit the hostile patrol
// controller. Keep target handles, shot timing and poses across save/load.
idAI *idAI::SpawnSurvivor( const idVec3 &spot, float yaw, int owner, int rescue ) {
	idPlayer *p=gameLocal.GetLocalPlayer();
	if ( !p || gameLocal.isMultiplayer ) return NULL;
	idDict a;
	a.Set("classname",rescue==1?"monster_zsec_pistol":"monster_zsec_machinegun");
	if(rescue) {
		a.SetBool("talks",rescue==1);
		a.SetInt("rp_escort",rescue); a.Set("npc_name",rescue==1?"M. Ryan":"S. Holmes");
		a.Set("name",rescue==1?"reprisal_ryan":"reprisal_holmes");
		a.SetInt("reprisal_cover_time",gameLocal.time+552);
	}
	a.SetVector("origin",spot);
	a.SetFloat("angle",yaw);
	a.Set("skin","skins/reprisal/security");
	a.Set("def_head",rescue==2?"head_marine_helmet":"head_security_helmet");
	if(rescue==2)a.Set("copy_joint_world eyecontrol","");
	const int armor = EscortArmor( rescue );
	a.SetInt("health",armor ? ESCORT_HEALTH : 88);
	if ( armor ) a.SetInt( "rp_escort_armor", armor );
	a.SetInt("team",p->team);
	a.SetBool("reprisal_ally",true);
	a.SetBool("neverDormant",false);
	if ( owner ) a.SetInt("reprisal_test_desk",owner);
	idEntity *e=NULL;
	if ( !gameLocal.SpawnEntityDef(a,&e) || !e || !e->IsType(idAI::Type) ) return NULL;
	idAI *ally=static_cast<idAI*>(e);
	ally->spawnArgs.Delete("def_dropDeathItem9");
	if(rescue) {
		ally->spawnArgs.Delete("def_dropDeathItem");
		ally->spawnArgs.Delete("def_dropDeathItem1");
	}
	if ( armor && !owner ) {
		p->spawnArgs.SetInt( "rp_squad", p->spawnArgs.GetInt("rp_squad") | rescue );
		ally->fl.neverDormant = true;
	}
	ally->ClearEnemy();
	ally->Show();
	// A newly rescued guard can be traced before the head's first Think.
	// Only link a hit surface once the renderer has a model for it.
	if(rescue && !owner && ally->head.GetEntity()) {
		idAFAttachment *face=ally->head.GetEntity();
		face->UpdateVisuals();face->Present();
		if(face->GetModelDefHandle()>=0)face->LinkCombat();
		else face->UnlinkCombat();
	}
	ally->BecomeActive(TH_THINK|TH_PHYSICS);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Survivor %s at %s\n",ally->GetName(),spot.ToString());
	return ally;
}

void idAI::CoverSurvivor() {
	const int now=gameLocal.time;
	// This path returns before the normal MOVETYPE_ANIM update. Clear last
	// frame's foot and pelvis overrides before sampling the skeleton again.
	// Otherwise each IK pass starts from the previous correction and the
	// marine can drift up between the shelves in EnPro.
	walkIK.ClearJointMods();
	const idVec3 org=physicsObj.GetOrigin();
	idPlayer *p=gameLocal.GetLocalPlayer();
	const int escort=spawnArgs.GetInt("rp_escort");
	const bool waitForPlayer=escort && p && p->spawnArgs.GetBool("rp_crane_wait") &&
		!spawnArgs.GetInt("reprisal_test_desk");
	if ( escort && p && !spawnArgs.GetInt("reprisal_test_desk") ) {
		if ( spawnArgs.GetBool("rp_confirm_escort") ) {
			p->spawnArgs.SetInt("rp_squad",p->spawnArgs.GetInt("rp_squad")|escort);
			spawnArgs.Delete("rp_confirm_escort");
		}
		// Finish the saved stairs without following the player off the
		// platform. No new waypoints are recorded while on the wire.
		if ( waitForPlayer && spawnArgs.FindKey("rp_nav_kind") ) {
			spawnArgs.Delete("rp_nav_kind");spawnArgs.Delete("rp_next_step");
			spawnArgs.Delete("rp_path_at");
		}
		if ( spawnArgs.FindKey("rp_stage_wait") && !ReturnToSquad(*p) ) return;
		if(spawnArgs.FindKey("rp_bleed_until")) {
			idDict &s=spawnArgs;
			if(gameLocal.inCinematic || p->objectiveSystemOpen) {
				s.SetInt("rp_bleed_until",s.GetInt("rp_bleed_until")+gameLocal.msec);return;
			}
			if(now>=s.GetInt("rp_bleed_until")) {
				if(g_debugDamage.GetBool())gameLocal.Printf("Field expired %s\n",GetName());
				health=0;Killed(gameLocal.world,gameLocal.world,1,vec3_origin,INVALID_JOINT);return;
			}
			if(!s.FindKey("rp_down_start")) {
				s.SetInt("rp_down_start",now);
				s.Delete("rp_seated");s.Delete("rp_sip_at");s.Delete("rp_mag_release");
				s.Delete("rp_passage");s.Delete("rp_approach");s.Delete("rp_lift");s.Delete("rp_lift_seated");
				ClearEnemy();Escort::LampOff(*this);
				animator.Clear(ANIMCHANNEL_TORSO,now,140);
			}
			if(s.FindKey("rp_help_call") && !Escort::StoryVoice(*p,now) && now>=p->spawnArgs.GetInt("rp_voice_after")) {
				Escort::Speak(*this,*p,escort==1?"enpro_help_me":"voc_i_need_health");
				s.Delete("rp_help_call");
			}
			Escort::ClearWay(*this,*p);
			if(EscortShape(true,true))s.SetBool("rp_low_field",true);
			Escort::MarinePose(*this,"rp_duck",1.f,NULL,false,escort==1);
			physicsObj.SetDelta(vec3_origin);physicsObj.ForceDeltaMove(false);RunPhysics();
			UpdateMuzzleFlash();UpdateAnimation();UpdateVisuals();Present();UpdateDamageEffects();LinkCombat();
			Escort::GearFrame(*this,head.GetEntity());
			return;
		}
		if(spawnArgs.FindKey("rp_low_field") && !spawnArgs.GetBool("rp_squad_brace") && EscortShape(false,false))spawnArgs.Delete("rp_low_field");
		Escort::ClearWay(*this,*p);
		Escort::Lamp(*this,*p);
		Escort::TouchDoors(*this);
		idEntity *lift=Escort::PlayerLift(*p);
		const bool posted=spawnArgs.GetInt("rp_order")!=0;
		if ( ClearAirlockLadder(*p) || ((!posted || spawnArgs.GetBool("rp_gap_air") || spawnArgs.FindKey("rp_vault_lane") ||
			       spawnArgs.FindKey("rp_vault_shape") || spawnArgs.FindKey("rp_gap_land")) && CrossBrokenSteps(*p)) || (((lift && !posted) || spawnArgs.FindKey("rp_lift")) && EscortElevator(*p,lift)) ||
		     (spawnArgs.FindKey("rp_passage") && FollowPassage(*p)) ) {
			if(IsHidden()){Escort::GearOff(*this);return;}
			if(spawnArgs.FindKey("rp_take_seat"))Escort::ReleaseSeat(*this);
			spawnArgs.Delete("rp_resting");spawnArgs.Delete("rp_idle_action");spawnArgs.Delete("rp_wall_side");
			UpdateMuzzleFlash(); UpdateAnimation(); UpdateVisuals(); Present(); UpdateDamageEffects(); LinkCombat();
			Escort::GearFrame(*this,head.GetEntity());
			return;
		}
	}
	if(escort && p && !gameLocal.inCinematic && !IsHidden())Escort::Reload(*this,*p);
	const bool close=p && !gameLocal.inCinematic && !p->objectiveSystemOpen && p->health>0 &&
	                 (p->GetPhysics()->GetOrigin()-org).LengthSqr()<Square(748.f) && gameLocal.InPlayerPVS(this);
	bool newContact=false;
	idEntityPtr<idEntity> picked;
	picked.SetSpawnId(spawnArgs.GetInt("reprisal_escort_target"));
	if ( close && now>=spawnArgs.GetInt("reprisal_look") ) {
		spawnArgs.SetInt("reprisal_look",now+216);
		// Split the visible approaches without adding a second entity scan.
		// The rifleman takes over rear security if Ryan falls or lags behind.
		const bool patrol=escort && !spawnArgs.GetInt("reprisal_test_desk");
		const idAI *mate=patrol && p->spawnArgs.GetInt("rp_squad")==3?Escort::Companion(3-escort):NULL;
		const bool pair=mate && mate->health>0 && !mate->IsHidden() && !mate->spawnArgs.FindKey("rp_passage") &&
			(mate->GetPhysics()->GetOrigin()-p->GetPhysics()->GetOrigin()).LengthSqr()<Square(360.f);
		const bool rear=patrol && (escort==1 || !pair);
		if(rear!=spawnArgs.GetBool("rp_rear"))spawnArgs.SetBool("rp_rear",rear);
		const idVec3 forward=idAngles(0,p->viewAngles.yaw,0).ToForward();
		idAI *best=NULL;
		float dist=Square(610.f);
		for ( idEntity *e=gameLocal.activeEntities.Next();e;e=e->activeNode.Next() ) {
			if ( e==this || !e->IsType(idAI::Type) || e->health<=0 || e->IsHidden() || e->fl.isDormant ||
			     e->cinematic || (escort ? (e->spawnArgs.GetBool("reprisal_ally") ||
			     (!e->spawnArgs.GetBool("rp_rescue_attacker") && !static_cast<idAI*>(e)->GetEnemy())) :
			     (!e->spawnArgs.GetInt("reprisal_test_desk") && idStr::Icmpn(e->GetName(),"reprisal_post_",14))) ) continue;
			idAI *foe=static_cast<idAI*>(e);
			const idVec3 at=foe->GetPhysics()->GetOrigin();
			float r=(at-org).LengthSqr();
			if(r>Square(610.f))continue;
			if(escort && spawnArgs.GetInt("rp_order")==2 && r>Square(110.f) &&
			   (at-org)*spawnArgs.GetVector("rp_sector")<0)continue;
			if(escort) {
				// Favour the current mark, especially an immediate threat to the player.
				if(foe==picked.GetEntity())r*=.76f;
				if(now<spawnArgs.GetInt("rp_cover_mate") && gameLocal.GetSpawnId(foe)==spawnArgs.GetInt("rp_cover_target"))r*=.11f;
				if(foe->GetEnemy()==p)r*=now<spawnArgs.GetInt("rp_protect")?.23f:.76f;
				if(mate && mate->spawnArgs.FindKey("rp_bleed_until") &&
				   (foe->GetEnemy()==mate || (at-mate->GetPhysics()->GetOrigin()).LengthSqr()<Square(152.f)))r*=.12f;
				const idVec3 relative=at-p->GetPhysics()->GetOrigin();
				const float depth=relative*forward;
				if(patrol && (rear?depth< -38.f:depth>38.f))r*=pair?.32f:.67f;
				if(relative.LengthSqr()<Square(126.f))r*=.44f;
				if(foe->spawnArgs.GetBool("rp_rescue_attacker"))r*=.2f;
			}
			if ( r>=dist || foe->team==team || foe->num_cinematics || !foe->fl.takedamage ||
			     (escort && (foe->spawnArgs.GetBool("boss") || foe->spawnArgs.FindKey("reprisal_boss_label") ||
			     foe->spawnArgs.GetBool("reprisal_portal_baron"))) || !CanSee(foe,false) ) continue;
			best=foe; dist=r;
		}
		if ( best && picked.GetEntity()!=best ) {
			newContact=escort!=0;
			if(!escort || !best->GetEnemy())best->SetEnemy(this);
			spawnArgs.SetInt("reprisal_cover_time",now+(escort==1 && best->spawnArgs.GetBool("rp_rescue_attacker")?512:325));
			spawnArgs.SetInt("reprisal_burst_index",0);
		}
		picked=best;
		spawnArgs.SetInt("reprisal_escort_target",best?gameLocal.GetSpawnId(best):0);
	}
	idEntity *foe=close?picked.GetEntity():NULL;
	if ( foe && (foe->health<=0 || foe->IsHidden() || foe->fl.isDormant) ) foe=NULL;
	bool running=false;
	escortStride_t stride=ESCORT_FORWARD;
	bool onWatch=false;
	const bool stepping=escort && p && !waitForPlayer && EscortMove(*p,foe,running,stride,onWatch);
	const int duty=spawnArgs.GetInt("rp_duty");
	const bool tucked=escort && !stepping && !spawnArgs.FindKey("rp_passage") &&
	                  (now<spawnArgs.GetInt("rp_tuck") || now<spawnArgs.GetInt("rp_study") || (now<spawnArgs.GetInt("rp_pinned") &&
	                   now>=spawnArgs.GetInt("rp_protect") && duty!=Escort::Peek && duty!=Escort::Dodge));
	if(escort && !spawnArgs.GetInt("reprisal_test_desk")) {
		if(tucked!=spawnArgs.GetBool("rp_squad_brace"))spawnArgs.SetBool("rp_squad_brace",tucked);
		if(tucked && EscortShape(true,true))spawnArgs.SetBool("rp_low_field",true);
		else if(!tucked && spawnArgs.GetBool("rp_low_field") && EscortShape(false,false))spawnArgs.Delete("rp_low_field");
		if(health<=31 && duty!=Escort::Dodge && duty!=Escort::Evade)running=false;
	}
	if(escort && p && !spawnArgs.GetInt("reprisal_test_desk"))
		Escort::LifeTick(*this,*p,stepping,foe!=NULL,static_cast<Escort::Assignment>(duty));
	const bool movingAim=stride!=ESCORT_FORWARD;
	const bool reverse=stepping && stride==ESCORT_BACK;
	const bool turning=escort && spawnArgs.GetInt("rp_nav_kind") && spawnArgs.FindKey("rp_next_step") &&
	                  now<spawnArgs.GetInt("rp_path_at")+40;
	if(stepping || turning || tucked || (escort && (duty==Escort::HideSpot || spawnArgs.GetBool("rp_safe") || Escort::Reloading(*this) ||
	   spawnArgs.GetInt("rp_mag","1")<=0 || now<spawnArgs.GetInt("rp_kneel"))))foe=NULL;
	if(newContact && foe && p) {
		const idVec3 threat=foe->GetPhysics()->GetOrigin();
		const bool nearThreat=(threat-p->GetPhysics()->GetOrigin()).LengthSqr()<Square(125.f) ||
		                      (threat-org).LengthSqr()<Square(155.f);
		Escort::Callout(*this,*p,Escort::Contact,nearThreat);
	}
	if(foe && escort)spawnArgs.SetInt("rp_just_fought",now+4600);
	if(escort && running!=spawnArgs.GetBool("rp_is_running"))spawnArgs.SetBool("rp_is_running",running);
	const bool marine=escort && animator.ModelDef() &&
		!idStr::Icmp(animator.ModelDef()->GetName(),escort==1?"reprisal_escort_ryan":"reprisal_escort_holmes");
	idAnimBlend *legs=animator.CurrentAnim(ANIMCHANNEL_LEGS);
	float runSpeed=195.f;
	if(marine && stepping && running && p) {
		// Match a sprint at formation distance, with a bounded catch-up
		// margin. Brake on the approach to a corner or a stationary player.
		idVec3 delta=p->GetPhysics()->GetOrigin()-org;delta.z=0;
		const float gap=delta.Normalize();
		const float forward=idMath::ClampFloat(0.f,285.f,p->GetPhysics()->GetLinearVelocity()*delta);
		const float room=(spawnArgs.GetVector("rp_next_step")-org).ToVec2().Length();
		const float target=Max(195.f,forward)+idMath::ClampFloat(0.f,53.f,(gap-98.f)*.64f);
		runSpeed=Min(target,Min(322.f,175.f+Max(0.f,room-14.f)*2.5f));
		if(now<spawnArgs.GetInt("rp_java_until") && gap>150.f)runSpeed=Min(330.f,runSpeed*1.12f);
	}
	if(marine) {
		const bool kneel=!stepping && (tucked || now<spawnArgs.GetInt("rp_kneel"));
		const char *motion=kneel?"rp_duck":!stepping?"rp_stand":reverse?"rp_back":stride==ESCORT_LEFT?"rp_left":
			stride==ESCORT_RIGHT?"rp_right":running?"rp_run":"rp_walk";
		float rate=!stepping?1.f:reverse?.74f:movingAim?1.f:running?.89f:.79f;
		if(stepping && running && !movingAim) {
			const idAnim *seq=animator.GetAnim(animator.GetAnim(motion));
			if(seq && seq->TotalMovementDelta().x>1.f)
				rate=idMath::ClampFloat(.82f,1.52f,runSpeed*seq->Length()/(1000.f*seq->TotalMovementDelta().x));
		}
		const bool aim=foe || movingAim || onWatch;
		if(stepping && health<=31 && !running)rate*=.77f;
		if(stepping!=spawnArgs.GetBool("rp_walking"))spawnArgs.SetBool("rp_walking",stepping);
		if(Escort::MarinePose(*this,motion,rate,aim && !onWatch?picked.GetEntity():NULL,aim,escort==1)) {
			// A lowered gun must not lock the shooter's feet facing the
			// player while the threat is behind him. Turn without firing.
			if(foe && !stepping) {
				const float yaw=viewAxis[0].ToYaw();
				const float toTarget=(foe->GetPhysics()->GetOrigin()-org).ToYaw();
				const float turn=idMath::AngleNormalize180(toTarget-yaw);
				const float limit=gameLocal.msec*.32f;
				Event_SetAngles(idAngles(0,yaw+idMath::ClampFloat(-limit,limit,turn),0));
			}
			foe=NULL;
		}
		const int mode=foe?2:movingAim?5:stepping?(running?4:3):1;
		if(mode!=spawnArgs.GetInt("reprisal_aim_mode")) {
			spawnArgs.SetInt("reprisal_aim_mode",mode);
			if(foe)spawnArgs.SetInt("reprisal_cover_time",Max(now+145,spawnArgs.GetInt("reprisal_cover_time")));
		}
	} else {
		const char *cycle=!stepping?"stand":stride==ESCORT_LEFT?"step_left":stride==ESCORT_RIGHT?"step_right":running?"run":"walk";
		const int mode=foe?2:movingAim?5:stepping?(running?4:3):1;

		const bool plant=!legs->AnimNum() || legs->IsDone(now) || idStr::Icmp(legs->AnimName(),cycle) ||
		                 reverse!=(legs->GetPlaybackRate()<0.f) ||
		                 animator.CurrentAnim(ANIMCHANNEL_ALL)->GetFinalWeight()>0.f;
		const int blend=escort?(running?118:145):0;
		if(plant) {
			// Select one clip per transition, never roll a new run variant per frame.
			int stance=running && escort==1 ? animator.GetAnim("run1") : 0;
			if(!stance)stance=animator.GetAnim(cycle);
			if(stance) {
				animator.Clear(ANIMCHANNEL_ALL,now,0);
				animator.CycleAnim(ANIMCHANNEL_LEGS,stance,now,blend);
				// Only the locomotion clips contain footsteps. Let the legs emit
				// them once, never the synchronised torso or a combat frame.
				legs=animator.CurrentAnim(ANIMCHANNEL_LEGS);
				legs->AllowFrameCommands(stepping && !reverse);
				if(movingAim && stepping)legs->SetPlaybackRate(now,reverse?-1.f:1.35f);
			}
		}
		const int previous=spawnArgs.GetInt("reprisal_aim_mode");
		if(plant || mode!=previous || animator.CurrentAnim(ANIMCHANNEL_TORSO)->IsDone(now)) {
			if(stepping && !movingAim) {
				animator.SyncAnimChannels(ANIMCHANNEL_TORSO,ANIMCHANNEL_LEGS,now,blend);
			} else {
				const int anim=animator.GetAnim((foe || movingAim)?"range_attack_aim":"idle");
				if(anim) {
					animator.CycleAnim(ANIMCHANNEL_TORSO,anim,now,escort?(foe?122:158):(plant?0:142));
					animator.CurrentAnim(ANIMCHANNEL_TORSO)->AllowFrameCommands(false);
				}
				if(escort && foe && previous!=mode)
					spawnArgs.SetInt("reprisal_cover_time",Max(now+145,spawnArgs.GetInt("reprisal_cover_time")));
			}
			spawnArgs.SetInt("reprisal_aim_mode",mode);
		}
	}
	if ( foe ) {
		const idVec3 chest=foe->GetPhysics()->GetAbsBounds().GetCenter()+idVec3(0,0,6);
		const float yaw=viewAxis[0].ToYaw();
		const float turn=idMath::AngleNormalize180((chest-org).ToYaw()-yaw);
		Event_SetAngles(idAngles(0,yaw+idMath::ClampFloat(-5.f,5.f,turn),0));
		if ( idMath::Fabs(turn)<11 && now>=spawnArgs.GetInt("reprisal_cover_time") ) {
			idVec3 muzzle; idMat3 axis;
			GetMuzzle("barrel",muzzle,axis);
			trace_t tr;
			spawnArgs.SetInt("reprisal_cover_time",now+117);
			const bool blocked=gameLocal.clip.TracePoint(tr,GetEyePosition(),muzzle,MASK_SHOT_BOUNDINGBOX,this) ||
				(gameLocal.clip.TracePoint(tr,muzzle,chest,MASK_SHOT_BOUNDINGBOX,this) && tr.c.entityNum!=foe->entityNumber);
			if(blocked) {
				if(escort)spawnArgs.SetInt("rp_lane_blocked",now+210);
			} else {
				const int n=spawnArgs.GetInt("reprisal_burst_index");
				idVec3 dir=chest-muzzle+idVec3(0,n*4.f-4.f,n*2.f);
				dir.Normalize();
				idDict a;
				if(escort && p) {
					if(Escort::PlayerInLane(muzzle,muzzle+dir*(chest-muzzle).Length(),*p,27.f)) {
						spawnArgs.SetInt("rp_lane_blocked",now+210);
						spawnArgs.SetInt("reprisal_cover_time",now+180);
						goto escortPhysics;
					}
				}
				a.Set("classname",escort==1?"projectile_bullet_zsec_pistol":"projectile_bullet_zsec_machinegun");
				a.SetBool("reprisal_ally_round",true);
				// Keep the security muzzle/flight effects. Only the rescued
				// pair uses player damage, never a hostile soldier.
				if(escort==1 || escort==2)
					a.Set("def_damage",escort==1?"damage_bullet_pistol":"damage_bullet_machinegun");
				idEntity *e=NULL;
				if ( gameLocal.SpawnEntityDef(a,&e) && e && e->IsType(idProjectile::Type) ) {
					idProjectile *bullet=static_cast<idProjectile*>(e);
					bullet->Create(this,muzzle,dir);
					bullet->Launch(muzzle,dir,vec3_origin,0,1,escort?1.f:.9f);
					if(escort)spawnArgs.SetInt("rp_mag",Max(0,spawnArgs.GetInt("rp_mag",escort==1?"12":"60")-1));
					StartSoundShader(declManager->FindSound(escort==1?"monster_pistol_fire":"monster_machinegun_fire"),SND_CHANNEL_WEAPON,0,false,NULL);
					TriggerWeaponEffects(muzzle);
					const int anim=animator.GetAnim(marine?"rp_fire":"range_attack_loop");
					if ( anim ) {
						animator.PlayAnim(ANIMCHANNEL_TORSO,anim,now,marine?(escort==1?39:28):52);
						idAnimBlend *shot=animator.CurrentAnim(ANIMCHANNEL_TORSO);
						shot->AllowFrameCommands(false);
						if(marine)Escort::Pitch(*shot,spawnArgs.GetInt("rp_sight_pitch")*.001f);
					}
					if(escort && p && n==0 && now>=spawnArgs.GetInt("rp_burst_quiet"))
						Escort::Callout(*this,*p,Escort::OpenFire);
					if ( g_debugDamage.GetBool() ) gameLocal.Printf("Survivor volley %d vs %s\n",n+1,foe->GetName());
					spawnArgs.SetInt("reprisal_burst_index",(n+1)%3);
					if(escort==1) spawnArgs.SetInt("reprisal_cover_time",now+520);
					else if ( n==2 ) spawnArgs.SetInt("reprisal_cover_time",now+1110);
				}
			}
		}
	}
escortPhysics:
	idVec3 step=vec3_origin;
	if(stepping && physicsObj.OnGround()) {
		if(reverse && !marine) {
			// Reverse walk uses the same cadence as the security backstep.
			// Do not dispatch attack events or traverse a cycle boundary backwards.
			const idAnim *walk=animator.GetAnim(legs->AnimNum());
			const float speed=walk && walk->Length()>0 ? 1000.f*walk->TotalMovementDelta().Length()/walk->Length() : 65.f;
			step=spawnArgs.GetVector("rp_next_step")-org;
			step.z=0;step.Normalize();step*=speed*MS2SEC(gameLocal.msec);
			const int frame=legs->GetFrameNumber(now);
			if((frame==1 || frame==14) && legs->GetFrameNumber(gameLocal.previousTime)!=frame)
				StartSoundShader(declManager->FindSound("monster_zombie_security_footstep"),SND_CHANNEL_BODY,0,false,NULL);
		} else {
			GetMoveDelta(viewAxis,viewAxis,step);
			step.z=0;
			if(marine && health<=31 && !running) {
				const float phase=legs->AnimTime(now)*6.2831853f/Max(1,legs->Length());
				step*=.84f+.16f*idMath::Sin(phase)*spawnArgs.GetInt("rp_bad_leg","1");
			}
			if(marine && movingAim) {
				// Keep the authored stride length on short diagonal cover steps.
				idVec3 dir=spawnArgs.GetVector("rp_next_step")-org;
				dir.z=0;
				dir.Normalize();
				step=dir*Max(0.f,step*dir);
			}
		}
		// Follow authored root motion. Stop short of the waypoint rather than
		// carrying the final stride past a corner or the player's shoulder.
		const float remaining=(spawnArgs.GetVector("rp_next_step")-org).ToVec2().Length();
		step.Truncate(Min(remaining,gameLocal.msec*(running?(marine?runSpeed*.00112f:.205f):.136f)));
	}
	physicsObj.SetDelta(step);
	physicsObj.ForceDeltaMove(false);
	RunPhysics();
	// Announce a sidestep once per path, only once the guard actually moves.
	if(stepping && movingAim && !onWatch && p && (physicsObj.GetOrigin()-org).ToVec2().LengthSqr()>.01f &&
	   spawnArgs.GetInt("rp_call_step")!=spawnArgs.GetInt("rp_path_at")) {
		spawnArgs.SetInt("rp_call_step",spawnArgs.GetInt("rp_path_at"));
		Escort::Callout(*this,*p,reverse?Escort::Retreat:stride==ESCORT_LEFT?Escort::ShiftLeft:Escort::ShiftRight);
	}
	UpdateMuzzleFlash(); UpdateAnimation(); UpdateVisuals(); Present(); UpdateDamageEffects(); LinkCombat();
	if(escort && !spawnArgs.GetInt("reprisal_test_desk"))Escort::GearFrame(*this,head.GetEntity());
	if ( g_debugDamage.GetBool() && (gameLocal.framenum % 60)==0 ) {
		idVec3 feet[2]; idMat3 axis;
		const jointHandle_t l=animator.GetJointHandle(spawnArgs.GetString("ik_foot1"));
		const jointHandle_t r=animator.GetJointHandle(spawnArgs.GetString("ik_foot2"));
		if ( l!=INVALID_JOINT && r!=INVALID_JOINT && GetJointWorldTransform(l,now,feet[0],axis) &&
		     GetJointWorldTransform(r,now,feet[1],axis) )
			gameLocal.Printf("Survivor pose %s legs=%s torso=%s ground=%d footZ=%.2f/%.2f span=%.2f\n",
				GetName(),animator.CurrentAnim(ANIMCHANNEL_LEGS)->AnimName(),animator.CurrentAnim(ANIMCHANNEL_TORSO)->AnimName(),
				int(physicsObj.HasGroundContacts()),feet[0].z-org.z,feet[1].z-org.z,(feet[0]-feet[1]).Length());
	}
}

void idAI::Think( void ) {
	// Unvisited sleeping map actors make up most of a large level. Keep the
	// normal portal/PVS wake test on every tick, but skip combat FX polling
	// until the actor has actually been awake, activated or injured.
	if ( fl.isDormant && !fl.hasAwakened && !fl.neverDormant && !cinematic &&
	     !reservePortalUntil && !combatReactUntil && !kickImpactUntil && health > 0 &&
	     !GetEnemy() && !AI_ACTIVATED && !AI_PAIN && !AI_DAMAGE &&
	     !spawnArgs.FindKey( "reprisal_perch" ) && CheckDormant() ) return;

	if ( (spawnArgs.FindKey("rp_bank") || (hasLaunchers && spawnArgs.FindKey("rp_salvo"))) &&
	     (!ManeuverReady(gameLocal.GetLocalPlayer()) || AI_PAIN || gameLocal.time-spawnArgs.GetInt("rp_cut",spawnArgs.GetString("rp_salvo"))>2300) )
		FinishManeuver(false);
	if ( spawnArgs.FindKey("reprisal_fall_volley") ) DyingBurst();
	if ( spawnArgs.FindKey("reprisal_frag_follow") ) {
		const int age=gameLocal.time-spawnArgs.GetInt("reprisal_frag_follow");
		if ( age>=guardPitch::recoverMS || gameLocal.time>=combatReactUntil || kickImpactUntil ||
		     health<=0 || IsHidden() || gameLocal.inCinematic || cinematic || GetPhysics()!=&physicsObj ||
		     spawnArgs.FindKey("reprisal_hook_tug") || spawnArgs.FindKey("reprisal_daze_kind") ||
		     spawnArgs.GetInt("reprisal_trample_down") || spawnArgs.GetInt("remake_sever_mask") )
			spawnArgs.Delete("reprisal_frag_follow");
		animator.ForceUpdate();
	}
	if ( spawnArgs.FindKey("reprisal_frag_live") && (health<=0 || IsHidden() || gameLocal.inCinematic || cinematic ||
	     move.moveType!=MOVETYPE_ANIM || GetPhysics()!=&physicsObj || spawnArgs.FindKey("reprisal_daze_kind") ||
	     spawnArgs.GetInt("reprisal_trample_down") || gameLocal.time-spawnArgs.GetInt("reprisal_frag_start")>=1250) )
		ReleaseOrdnance(true);
	if ( spawnArgs.FindKey("reprisal_perch") && CeilingWatch() ) return;
	if ( spawnArgs.FindKey("reprisal_injury_start") && gameLocal.time-spawnArgs.GetInt("reprisal_injury_start")>spawnArgs.GetInt("reprisal_injury_span","320") )
		spawnArgs.Delete("reprisal_injury_start");
	if ( spawnArgs.FindKey("reprisal_dragon_until") ) UpdateDragonBurn();
	if ( spawnArgs.FindKey("reprisal_dragon_until") || spawnArgs.FindKey("reprisal_dragon_panic") ) UpdateBurnReaction();
	// Frame commands stop when an attack is interrupted. Retire a left-hand
	// charge if the actor changes animation before its release frame.
	idProjectile *held = projectile.GetEntity();
	if ( held && held->GetBindMaster() == this && !idStr::Icmp( spawnArgs.GetString( "scriptobject" ), "monster_demon_imp" ) &&
	     held->GetBindJoint() == animator.GetJointHandle( "LMissile" ) &&
	     ( AttackInterrupted() || health <= 0 || IsHidden() || cinematic || gameLocal.inCinematic ||
	       idStr::Icmp( animator.CurrentAnim( ANIMCHANNEL_TORSO )->AnimName(), "range_follow_left" ) ) ) {
		RemoveProjectile();
	}
	if ( reservePortalUntil ) {
		// Keep AI, root motion and gravity on the same side of the arrival cue.
		if ( gameLocal.time < reservePortalUntil ) return;
		if ( spawnArgs.GetBool("reprisal_impact_pending") ) {
			spawnArgs.Delete("reprisal_impact_pending");
			BeginReservePortal( false );
			return;
		}
		idPlayer *player = gameLocal.GetLocalPlayer();
		const bool rush = spawnArgs.GetBool( "reprisal_reserve_rush" );
		if ( !CampaignHordes::CanEmerge( *this ) ) {
			const int relocate = spawnArgs.GetInt( "reprisal_reserve_relocate" );
			if ( !relocate || gameLocal.time >= relocate ) {
				idVec3 point;
				float yaw;
				if ( relocate && CampaignHordes::FindAnotherPortal( *this, player, point, yaw ) ) {
					SetOrigin( point + idVec3( 0, 0, CM_CLIP_EPSILON ) );
					Event_SetAngles( idAngles( 0, yaw, 0 ) );
					ideal_yaw = current_yaw;
					spawnArgs.Delete( "reprisal_reserve_relocate" );
					BeginReservePortal( rush );
					return;
				}
				spawnArgs.SetInt( "reprisal_reserve_relocate", gameLocal.time + 1000 );
			}
			reservePortalUntil = gameLocal.time + 250;
			spawnArgs.SetInt( "reprisal_reserve_emerge", reservePortalUntil );
			return;
		}
		reservePortalUntil = 0;
		spawnArgs.Delete( "reprisal_reserve_emerge" );
		spawnArgs.Delete( "reprisal_reserve_relocate" );
		Show();
		ActivateSpawn( player, rush );
	}
	if ( hasLaunchers ) {
		for ( int i = 0; i < 2; ++i )
			if ( podWarning[i] > 0 && (podWarning[i] <= gameLocal.time || health <= 0) ) SetLauncherWarning( i, 0 );
	}
	if ( spawnArgs.FindKey("reprisal_vent_next") ) VentMechanisms();
	// A covered reload has its own tucked shoulders and magazine hand.
	// Release the joints before a new pain, disarm, death or stagger pose.
	if ( spawnArgs.FindKey("reprisal_mag_until") ) {
		const int end=spawnArgs.GetInt("reprisal_mag_until");
		const int ms=gameLocal.time+1140-end;
		const jointHandle_t l=animator.GetJointHandle("Lloarm"), shoulders=animator.GetJointHandle("Shoulders");
		if ( combatReactUntil!=end || health<=0 || gameLocal.inCinematic || ms>=1100 || kickImpactUntil ) {
			if ( l!=INVALID_JOINT ) animator.ClearJoint(l);
			if ( shoulders!=INVALID_JOINT ) animator.ClearJoint(shoulders);
			spawnArgs.Delete("reprisal_mag_until");
		} else {
			auto ramp=[](int t) { const float x=idMath::ClampFloat(0,1,t/220.f); return x*x*(3-2*x); };
			const float low=ramp(ms)*ramp(1060-ms), reach=ramp(ms-128)*ramp(751-ms);
			const float seat=ramp(ms-585)*ramp(887-ms);
			if ( shoulders!=INVALID_JOINT ) animator.SetJointAxis(shoulders,JOINTMOD_WORLD,idAngles(13.f*low,-9.f*low,5.f*low).ToMat3());
			if ( l!=INVALID_JOINT ) animator.SetJointAxis(l,JOINTMOD_WORLD,idAngles(19*reach-5*seat,-14*reach,9*reach).ToMat3());
		}
	}
	if(spawnArgs.FindKey("rp_action_end") && (health<=0 || gameLocal.inCinematic || kickImpactUntil || combatReactUntil!=spawnArgs.GetInt("rp_action_end") || gameLocal.time>=combatReactUntil || IsHidden())) ReleaseResponse(gameLocal.GetLocalPlayer());
	if ( combatReactUntil ) UpdateCombatReaction();
	if (spawnArgs.FindKey("rp_balance") && (health<=0 || IsHidden() || gameLocal.inCinematic ||
		kickImpactUntil || combatReactUntil!=spawnArgs.GetInt("rp_balance_end") || af.IsActive()))
		PoseImpactReaction(gameLocal.time,true);
	if(spawnArgs.FindKey("rp_power_move")) PressurePose(false);
	if ( spawnArgs.FindKey("reprisal_second_crush") && gameLocal.time>=spawnArgs.GetInt("reprisal_second_crush") ) {
		spawnArgs.Delete("reprisal_second_crush");
		if ( health<=0 && !IsHidden() ) corpseGore::FinishSecondHead(*this);
	}
	if ( spawnArgs.FindKey("reprisal_pair_move") ) {
		if ( gameLocal.time > spawnArgs.GetInt("reprisal_pair_hit")+140 || health <= 0 ) {
			spawnArgs.Delete("reprisal_pull_motion");
			spawnArgs.Delete("reprisal_pair_move");
			spawnArgs.Delete("rp_pair_action");
			spawnArgs.Delete("reprisal_pair_tube");
			spawnArgs.Delete("reprisal_pair_start");
			spawnArgs.Delete("reprisal_pair_hit");
		}
		animator.ForceUpdate();
	}
	if ( spawnArgs.FindKey("reprisal_daze_kind") ) UpdateGloryStagger();
	const bool seated = spawnArgs.FindKey("reprisal_seat_start") && UpdateLastStand();
	if ( spawnArgs.FindKey("reprisal_slide_start") ) UpdateWallSlide();
	if ( spawnArgs.FindKey("reprisal_reel_pose") ) {
		if ( gameLocal.time-spawnArgs.GetInt("reprisal_reel_pose")>=196 || !CanTakeLimbWound() ||
		     kickImpactUntil || spawnArgs.GetInt("reprisal_crawl_stage") || spawnArgs.GetInt("reprisal_trample_down") ) {
			spawnArgs.Delete("reprisal_reel_pose");
			spawnArgs.Delete("reprisal_reel_axis");
		}
		animator.ForceUpdate();
	}
	if ( spawnArgs.FindKey("rp_demo_at") && gameLocal.time>=spawnArgs.GetInt("rp_demo_at") ) FieldDemo();
	if ( spawnArgs.FindKey("rp_leak") ) FuelLeak();
	if ( spawnArgs.FindKey("reprisal_anatomy_demo") && gameLocal.time>=spawnArgs.GetInt("reprisal_anatomy_at") ) {
		const bool jaw=spawnArgs.GetInt("reprisal_anatomy_demo")==16;
		spawnArgs.Delete("reprisal_anatomy_demo");
		if ( health>0 && spawnArgs.GetInt("reprisal_test_desk") && spawnArgs.GetBool("reprisal_response_trial") &&
		     spawnArgs.GetBool("reprisal_lab_wait") && !IsHidden() && !idStr::Icmp(GetEntityDefName(),"monster_zombie_maint") ) {
			idVec3 point;
			idMat3 jointAxis;
			const jointHandle_t id=animator.GetJointHandle(jaw?"Jaw":"Luparm");
			if ( id>=0 && GetJointWorldTransform(id,gameLocal.time,point,jointAxis) ) {
				point.z-=jaw?1.4f:4.2f;
				corpseGore::CranialContact(*this,jaw?1:2,point,-renderEntity.axis[0],17);
				if ( !jaw && !spawnArgs.GetBool("reprisal_anatomy_repeat") ) {
					spawnArgs.SetBool("reprisal_anatomy_repeat",true);
					spawnArgs.SetInt("reprisal_anatomy_demo",17);
					spawnArgs.SetInt("reprisal_anatomy_at",gameLocal.time+570);
				}
			}
		}
	}
	if ( spawnArgs.FindKey("reprisal_feud_target") ) CheckFeud();
	if ( spawnArgs.FindKey("reprisal_drive_phase") && (health<=0 || IsHidden() || gameLocal.inCinematic ||
	     num_cinematics || cinematic || AttackInterrupted() || move.moveType!=MOVETYPE_ANIM || kickImpactUntil ||
	     spawnArgs.FindKey("reprisal_daze_kind") || !(thinkFlags&TH_THINK)) ) StopRush();
	if ( spawnArgs.GetInt("reprisal_cover_role") && (IsHidden() || num_cinematics || gameLocal.inCinematic ||
	     move.moveType != MOVETYPE_ANIM || AttackInterrupted()) ) EndZSecCover();
	const bool cyber = CampaignBosses::IsFinalCyberdemon( *this );
	if ( move.moveType == MOVETYPE_SLIDE && ( IsHidden() || num_cinematics || gameLocal.inCinematic || gameLocal.GetCamera() ) ) {
		SabaothArena::CancelDischarge( *this );
	}
	if ( cyber && spawnArgs.FindKey( "reprisal_stomp_start" ) &&
	     ( IsHidden() || num_cinematics || gameLocal.inCinematic || gameLocal.GetCamera() || move.moveType != MOVETYPE_ANIM ) ) CancelCyberStomp();
	if ( cyber && spawnArgs.FindKey( "reprisal_cannon_start" ) &&
	     ( IsHidden() || num_cinematics || gameLocal.inCinematic || gameLocal.GetCamera() || move.moveType != MOVETYPE_ANIM ) ) CancelCyberCannon();
	// if we are completely closed off from the player, don't do anything at all
	const bool guardian = name == "guardian" && spawnArgs.GetBool( "reprisal_guardian_pillars" );
	if ( guardian && spawnArgs.FindKey( "reprisal_guardian_action" ) &&
	     ( IsHidden() || num_cinematics || gameLocal.inCinematic || gameLocal.GetCamera() || move.moveType != MOVETYPE_ANIM ) ) EndGuardianCharge( NULL, false );
	if ( spawnArgs.FindKey("reprisal_knight_slam") && (IsHidden() || health<=0 || AI_DEAD || cinematic || num_cinematics ||
	     gameLocal.inCinematic || gameLocal.GetCamera() || move.moveType!=MOVETYPE_ANIM || AttackInterrupted() ||
	     kickImpactUntil || bootPushUntil || spawnArgs.FindKey("reprisal_daze_kind") || spawnArgs.FindKey("reprisal_pair_move") ||
	     spawnArgs.GetInt("remake_sever_mask") || !(thinkFlags & TH_THINK)) ) StopKnightSlam();
	if ( !(gameLocal.isServer && gameLocal.gameType==GAME_COOP && health<=0 && af.IsActive() && !af.GetPhysics()->IsAtRest()) && CheckDormant() ) {
		if ( spawnArgs.FindKey("reprisal_drive_phase") ) StopRush();
		if ( spawnArgs.FindKey("reprisal_knight_slam") ) StopKnightSlam();
		if ( move.moveType == MOVETYPE_SLIDE ) SabaothArena::CancelDischarge( *this );
		if ( guardian && spawnArgs.FindKey( "reprisal_guardian_action" ) ) EndGuardianCharge( NULL, false );
		if ( cyber && spawnArgs.FindKey( "reprisal_stomp_start" ) ) CancelCyberStomp();
		if ( cyber && spawnArgs.FindKey( "reprisal_cannon_start" ) ) CancelCyberCannon();
		return;
	}

	if ( health>0 && spawnArgs.FindKey("reprisal_demo_socket") && spawnArgs.GetBool("reprisal_response_trial") ) {
		const int socket=spawnArgs.GetInt("reprisal_demo_socket");
		const int until=spawnArgs.GetInt("reprisal_socket_at")-gameLocal.time;
		if ( socket==5 && until<375 && until>0 && !spawnArgs.GetBool("reprisal_socket_primed") ) {
			spawnArgs.SetBool("reprisal_socket_primed",true);
			StartCombatReaction("range_attack_loop",410);
			PlayCombatCue( "snd_attackmissile" );
		}
		if ( until<=0 ) {
			const bool ready=DemoWeakSpot(socket);
			if ( ready || gameLocal.time>=spawnArgs.GetInt("reprisal_socket_end") ) {
				spawnArgs.Delete("reprisal_demo_socket");
				if ( !ready ) {
					idEntity *panel=gameLocal.FindEntity("range_trauma_console");
					if ( panel && panel->GetRenderEntity()->gui[0] ) {
						idUserInterface *gui=panel->GetRenderEntity()->gui[0];
						gui->SetStateString("range_status",common->GetLanguageDict()->GetString("#str_91419"));
						gui->StateChanged(gameLocal.time);
						panel->UpdateVisuals();
					}
				}
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Demon lab result %d success %d\n",socket,int(ready));
			} else spawnArgs.SetInt("reprisal_socket_at",gameLocal.time+356);
		}
	}
	if ( health>0 && spawnArgs.GetBool("reprisal_ally") && !af.IsActive() ) {
		CoverSurvivor();
		return;
	}
	if ( thinkFlags & TH_THINK ) {

		//Coop: Check if enemy was resurrected


		// clear out the enemy when he dies or is hidden
		idActor *enemyEnt = enemy.GetEntity();
		if ( residentWatch==WATCH_ROOM && spawnArgs.FindKey("rp_feign_pending") && gameLocal.time>250 && !gameLocal.inCinematic ) {
			spawnArgs.Delete("rp_feign_pending");
			if ( spawnArgs.GetBool("rp_feign_restore_dormancy") ) {
				fl.neverDormant=false;
				spawnArgs.Delete("rp_feign_restore_dormancy");
			}
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Feign candidate %s\n",GetName());
			idPlayer *p=gameLocal.GetLocalPlayer();
			if ( health>0 && !enemyEnt && !IsHidden() && !cinematic && !GetBindMaster() && p &&
			     (p->GetPhysics()->GetOrigin()-physicsObj.GetOrigin()).LengthSqr()>Square(216.f) &&
			     !p->CanSee(this,true) && cvarSystem->GetCVarBool("g_horrorFX") &&
			     BeginImpactFall(-viewAxis[0]*79.f+idVec3(0,0,-12)) ) {
				spawnArgs.SetInt("rp_feign_hp",health);
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Feign staged %s\n",GetName());
			}
		}
		if ( health > 0 && ( residentWatch == WATCH_LIFT || residentWatch == WATCH_ESCORT ) ) {
			// The first sentry is removed by the map, without a death event.
			// Release the stale move order and let the script reacquire a target.
			if ( ( !enemyEnt && enemy.GetSpawnId() != 0 ) ||
			     ( enemyEnt && enemyEnt->IsType( idAI::Type ) &&
			       !idStr::Icmp( enemyEnt->GetEntityDefName(), "char_sentry" ) &&
			       ( enemyEnt->IsHidden() || !static_cast<idAI *>( enemyEnt )->AI_ACTIVATED ) ) ) {
				EnemyDead();
				nextResidentCheck = 0;
			}
		}
		if ( enemyEnt ) {
			thereWasEnemy = true;
			if ( enemyEnt->health <= 0 ) {
				EnemyDead();
			}
		} else if (gameLocal.mpGame.IsGametypeCoopBased() && thereWasEnemy) { //COOP: probably a player disconnected from server
			ClearEnemy();
		}

		current_yaw += deltaViewAngles.yaw;
		ideal_yaw = idMath::AngleNormalize180( ideal_yaw + deltaViewAngles.yaw );
		deltaViewAngles.Zero();
		viewAxis = idAngles( 0, current_yaw, 0 ).ToMat3();

		if ( CampaignBosses::IsSabaoth( *this ) ) {
			const bool combat = move.moveType == MOVETYPE_SLIDE && !num_cinematics && !gameLocal.inCinematic && !gameLocal.GetCamera();
			SabaothArena::UpdateLauncher( *this, combat );
		}
		if ( num_cinematics ) {
			if ( !IsHidden() && torsoAnim.AnimDone( 0 ) ) {
				PlayCinematic();
			}
			RunPhysics();
		} else if ( !allowHiddenMovement && IsHidden() ) {
			// hidden monsters
			UpdateAIScript();
		} else {
			// clear the ik before we do anything else so the skeleton doesn't get updated twice
			walkIK.ClearJointMods();

			switch( move.moveType ) {
			case MOVETYPE_DEAD :
				// dead monsters
				UpdateAIScript();
				DeadMove();
				break;

			case MOVETYPE_FLY :
				// flying monsters
				if ( spawnArgs.GetBool("reprisal_wing_drill") ) {
					spawnArgs.Delete("reprisal_wing_drill");
					const int before=health;
					health=Max(1,before/5);
					TryGloryStagger(before);
					if ( GloryTarget()==GLORY_EYE ) BraceForGlory(1800000);
				}
				if ( spawnArgs.GetInt("reprisal_daze_kind")==GLORY_EYE ) {
					// Descend with normal collision. Hold position during the grip.
					const idPlayer *marine=gameLocal.GetLocalPlayer();
					const float dz=marine ? marine->GetPhysics()->GetOrigin().z+24-physicsObj.GetOrigin().z : 0;
					const float speed=spawnArgs.FindKey("reprisal_pair_move") ? 0.f : idMath::ClampFloat(-112,68,dz*5.7f);
					physicsObj.UseFlyMove(true);
					physicsObj.UseVelocityMove(false);
					physicsObj.SetLinearVelocity(idVec3(0,0,speed));
					physicsObj.SetDelta(vec3_origin);
					physicsObj.ForceDeltaMove(false);
					RunPhysics();
					break;
				}
				UpdateEnemyPosition();
				UpdateAIScript();
				FlyMove();
				PlayChatter();
				CheckBlink();
				break;

			case MOVETYPE_STATIC :
				// static monsters
				UpdateEnemyPosition();
				UpdateAIScript();
				StaticMove();
				PlayChatter();
				CheckBlink();
				break;

			case MOVETYPE_ANIM : {
				// Full-body reactions own the pose and script once they begin.
				const bool inBarricadeDrill=spawnArgs.FindKey("reprisal_guard")!=NULL;
				if ( inBarricadeDrill && (kickImpactUntil || AttackInterrupted() || seated ||
				     spawnArgs.FindKey("reprisal_recoil_at") || spawnArgs.FindKey("reprisal_dive_until") ||
				     spawnArgs.FindKey("reprisal_daze_kind") || spawnArgs.FindKey("reprisal_hook_tug") ||
				     spawnArgs.GetBool("reprisal_range_disarmed") || spawnArgs.GetInt("reprisal_crawl_stage") ||
				     spawnArgs.GetInt("reprisal_pair_move")==GLORY_IMPALER) ) ReleaseRifleCover(false);
				if ( (spawnArgs.FindKey("reprisal_recoil_at") || spawnArgs.FindKey("reprisal_dive_until")) && RecoilStep() ) break;
				if ( spawnArgs.FindKey("reprisal_duct_end") && AdvanceFromDuct() ) break;
				if ( spawnArgs.FindKey("reprisal_trial_leap") && RangeLeapStep() ) break;
				if ( spawnArgs.FindKey("reprisal_daze_kind") || (health>0 &&
				     spawnArgs.GetInt("reprisal_pair_move")==GLORY_IMPALER) ) {
					idVec3 pinSlide=vec3_origin;
					if ( bootPushUntil && spawnArgs.FindKey("reprisal_pin_actor") ) AddBootMotion(pinSlide);
					physicsObj.SetDelta(pinSlide);
					physicsObj.ForceDeltaMove(false);
					RunPhysics();
					break;
				}
				if ( spawnArgs.FindKey("reprisal_hook_tug") && ReelToMarine() ) break;
				if ( seated ) {
					physicsObj.SetDelta(vec3_origin);
					physicsObj.ForceDeltaMove(false);
					RunPhysics();
					break;
				}
				if ( health > 0 && spawnArgs.GetBool( "reprisal_range_disarmed" ) && !spawnArgs.FindKey("reprisal_dragon_walk") ) {
					UpdateDisarmedGuard();
					break;
				}
				if ( health > 0 && spawnArgs.GetInt( "reprisal_crawl_stage" ) ) {
					UpdateCrawl();
					break;
				}
				if ( spawnArgs.GetInt("reprisal_trample_down") || spawnArgs.GetInt("reprisal_trample_rise") ) {
					UpdateTrampledActor();
					break;
				}
				// Keep the imp's feet under physics while its shoulders hit the
				// wall. The flinch hands off its actual pose to the falling body.
				if ( spawnArgs.FindKey("reprisal_imp_contact_end") ) {
					const int due = spawnArgs.GetInt("reprisal_imp_contact_end");
					if ( !CanTakeLimbWound() || cinematic || !combatReactUntil ) {
						spawnArgs.Delete("reprisal_imp_contact_end");
					} else {
						physicsObj.SetDelta(vec3_origin);
						physicsObj.ForceDeltaMove(false);
						RunPhysics();
						if ( gameLocal.time >= due ) {
							spawnArgs.Delete("reprisal_imp_contact_end");
							const idVec3 normal = spawnArgs.GetVector("reprisal_imp_contact_normal");
							const float bounce = spawnArgs.GetFloat("reprisal_imp_contact_speed");
							if ( BeginImpactFall(normal*bounce + physicsObj.GetGravityNormal()*135.0f) )
								spawnArgs.SetVector("reprisal_imp_rise_away",normal);
						}
						break;
					}
				}
				if (spawnArgs.FindKey("rp_balance")) {
					physicsObj.SetDelta(vec3_origin);
					physicsObj.ForceDeltaMove(false);
					RunPhysics();
					AI_ONGROUND=physicsObj.OnGround();
					break;
				}
				if (spawnArgs.FindKey("rp_action_end") && AdvanceResponse(gameLocal.GetLocalPlayer())) break;
				if ( spawnArgs.FindKey("reprisal_fear_start") && WitnessStep() ) break;
				if ( spawnArgs.FindKey("reprisal_imp_roar") ) {
					if ( combatReactUntil && !gameLocal.inCinematic && !cinematic && !kickImpactUntil ) {
						physicsObj.SetDelta(vec3_origin);
						physicsObj.ForceDeltaMove(false);
						RunPhysics();
						break;
					}
					spawnArgs.Delete("reprisal_imp_roar");
				}
				// The range holds its starting formation only until contact. During
				// the flight no path correction or AI root motion can steer a launch.
				if ( (kickImpactUntil && spawnArgs.GetInt("reprisal_impact_depth","-1") >= 0) ||
				     spawnArgs.GetBool("reprisal_impact_dummy") ) {
					if ( !kickImpactUntil && spawnArgs.GetBool("reprisal_impact_dummy") ) {
						if ( physicsObj.OnGround() && spawnArgs.GetBool("reprisal_trial_wound") ) {
							spawnArgs.Delete("reprisal_trial_wound");
							animator.Clear(ANIMCHANNEL_ALL,gameLocal.time,105);
							spawnArgs.Delete("reprisal_impact_dummy");
							const int full=health;
							health=Max(1,full*38/100);
							SetEnemy(gameLocal.GetLocalPlayer());
							RecordWound(idVec3(1,0,0),full-health,INVALID_JOINT,0,
								physicsObj.GetOrigin()+idVec3(0,-6,39));
						} else if ( health < spawnArgs.GetInt("health") || spawnArgs.FindKey("reprisal_hook_landed") ) {
							spawnArgs.Delete("reprisal_impact_dummy");
						} else if ( physicsObj.OnGround() && spawnArgs.GetBool("reprisal_finisher_lane") && !spawnArgs.GetBool("reprisal_range_tether") && !spawnArgs.GetBool("reprisal_fear_witness") ) {
							// Stage once, after the actor has settled. Use the actual reaction
							// states so injury, death, save/restore and interruption all work.
							spawnArgs.Delete("reprisal_impact_dummy");
							const int full = health;
							health = Max(1,full / 5);
							Event_SetAngles( idAngles(0,spawnArgs.GetFloat("angle","180"),0) );
							if ( spawnArgs.GetBool("reprisal_range_crawler") ) {
								// Start with an existing injury. Replaying a drill must not
								// create an extra limb or simulate an incoming attack.
								spawnArgs.SetInt( "remake_sever_mask", 8 ); // left leg
								corpseGore::ApplyAppearance( this );
								BeginCrawl( true );
							} else {
								if ( spawnArgs.GetBool("reprisal_range_seated") ) {
									SetEnemy( gameLocal.GetLocalPlayer() );
									TryLastStand();
								}
								if ( !spawnArgs.FindKey("reprisal_seat_start") ) {
									TryGloryStagger( full );
									if ( GloryTarget() != GLORY_NONE ) BraceForGlory( 1800000 );
								}
							}
						} else if ( !spawnArgs.GetBool("reprisal_impact_idle") ) {
							animator.CycleAnim( ANIMCHANNEL_ALL, animator.GetAnim("idle"), gameLocal.time, 80 );
							spawnArgs.SetBool("reprisal_impact_idle",true);
						}
					}
					physicsObj.SetDelta( vec3_origin );
					physicsObj.ForceDeltaMove( false );
					RunPhysics();
					if ( kickImpactUntil ) CheckKickImpact();
					break;
				}
				if ( spawnArgs.FindKey("reprisal_dragon_walk") ) {
					// Keep the stride of the walk cycle, including on slopes. Let monster
					// physics resolve the stagger against railings and neighbouring actors.
					idVec3 step;
					GetMoveDelta( viewAxis, viewAxis, step );
					const float age = .001f*(gameLocal.time-spawnArgs.GetInt("reprisal_dragon_panic"));
					const float side = (entityNumber & 1) ? 1.0f : -1.0f;
					step *= .56f;
					step.Truncate( 30.0f * MS2SEC(gameLocal.msec) );
					step += viewAxis[1] * physicsObj.GetGravityAxis() *
						(side * 18.0f * idMath::Cos(7.7f * age) * MS2SEC(gameLocal.msec));
					physicsObj.SetDelta( physicsObj.OnGround() ? step : vec3_zero );
					physicsObj.ForceDeltaMove( false );
					RunPhysics();
					AI_ONGROUND = physicsObj.OnGround();
					break;
				}
				UpdateEnemyPosition();
				if ( spawnArgs.FindKey("rp_hold_trial") && spawnArgs.FindKey("rp_demo_at") &&
				     !AI_PAIN && health>0 && spawnArgs.GetInt("reprisal_test_desk") ) {
					if ( !spawnArgs.GetBool("rp_idle") ) {
						animator.CycleAnim(ANIMCHANNEL_ALL,animator.GetAnim("idle"),gameLocal.time,70);
						spawnArgs.SetBool("rp_idle",true);
					}
					physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false); RunPhysics();
					break;
				}
				if (!gameLocal.isMultiplayer && enemy.GetEntity() && TryResponse(gameLocal.GetLocalPlayer())) break;
				if ( !gameLocal.isMultiplayer && !idStr::Icmp(GetEntityDefName(),"monster_demon_imp") &&
				     spawnArgs.GetInt("reprisal_field_step")<5 && (WallLeap(gameLocal.GetLocalPlayer()) || SidestepAim(gameLocal.GetLocalPlayer())) ) { CheckBlink(); break; }
				if(spawnArgs.FindKey("rp_brawler") || (hasLaunchers && BothLaunchersGone())) {
					PressureMove();
					if(spawnArgs.FindKey("rp_power_move")) {
						physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false); RunPhysics();
						break;
					}
				}
				if ( hasLaunchers && RocketSalvo(gameLocal.GetLocalPlayer()) ) { CheckBlink(); break; }
				if ( spawnArgs.FindKey("reprisal_frag_follow") ) {
					physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false); RunPhysics();
					break;
				}
				if ( spawnArgs.FindKey("reprisal_frag_live") ) {
					if ( GuardOrdnance() ) break;
				} else {
					if ( inBarricadeDrill && spawnArgs.FindKey("reprisal_guard") && UpdateRifleCover() ) { CheckBlink(); break; }
					if ( !gameLocal.isMultiplayer && enemy.GetEntity() &&
					     (IsCampaignSMGGuard() || spawnArgs.GetBool("reprisal_plasma_rifle") || spawnArgs.GetBool("reprisal_grenadier")) &&
					     spawnArgs.GetInt("reprisal_field_step")<5 && TryFlush(gameLocal.GetLocalPlayer()) ) break;
					if ( spawnArgs.GetBool("reprisal_grenadier") && spawnArgs.GetInt("reprisal_field_step")<5 && GuardOrdnance() ) break;
				}
				if ( spawnArgs.FindKey("reprisal_trial_start") && DemoCrossfire() ) break;
				if ( spawnArgs.GetBool("reprisal_lab_wait") && health>=spawnArgs.GetInt("health") ) {
					if ( !spawnArgs.GetBool("reprisal_impact_idle") ) {
						animator.CycleAnim(ANIMCHANNEL_ALL,animator.GetAnim("idle"),gameLocal.time,70);
						spawnArgs.SetBool("reprisal_impact_idle",true);
					}
					physicsObj.SetDelta(vec3_origin); physicsObj.ForceDeltaMove(false); RunPhysics(); break;
				}
				if ( cyber && ( UpdateCyberCannon() || UpdateCyberStomp() ) ) break;
				if ( guardian && UpdateGuardianCharge() ) break;
				if ( !gameLocal.isMultiplayer && !idStr::Icmp(GetEntityDefName(),"monster_demon_pinky") && BattleRush(true) ) break;
				if ( !idStr::Icmp(GetEntityDefName(),"monster_demon_hellknight") && (BattleRush(false) || UpdateKnightSlam()) ) break;
				if ( spawnArgs.FindKey( "reprisal_pair_peer" ) && UpdateShieldPair() ) {
					PlayChatter();
					CheckBlink();
					break;
				}
				if ( !gameLocal.isMultiplayer && FieldTactics() ) break;
				bool keepRange = false;
				if ( !UpdateZSecCover() ) {
					UpdateAIScript();
					// The ranged script can start the cannon on this tick, before AnimMove.
					if ( cyber && spawnArgs.FindKey( "reprisal_cannon_start" ) && UpdateCyberCannon() ) break;
					if ( BothLaunchersGone() ) PursueDisarmed(gameLocal.GetLocalPlayer());
					keepRange = UpdateZSecRifleSpacing();
					if ( !keepRange || AI_ENEMY_VISIBLE ) UpdateCombatTactics();
				}
				AnimMove( keepRange );
				PlayChatter();
				CheckBlink();
				break;
			}

			case MOVETYPE_SLIDE :
				// velocity based movement
				UpdateEnemyPosition();
				UpdateAIScript();
				if ( SabaothArena::UpdateDischarge( *this ) ) {
					physicsObj.SetLinearVelocity( vec3_zero );
					RunPhysics();
				} else {
					SlideMove();
				}
				PlayChatter();
				CheckBlink();
				break;
			}
		}

		// clear pain flag so that we recieve any damage between now and the next time we run the script
		AI_PAIN = false;
		AI_SPECIAL_DAMAGE = 0;
		AI_PUSHED = false;
	} else if ( thinkFlags & TH_PHYSICS ) {
		if ( kickImpactUntil && health <= 0 ) RunLaunchedRagdoll();
		else RunPhysics();
	}

	if ( !AI_DEAD && af_push_moveables && !af.IsActive() ) {
		PushWithAF();
	}

	if ( !AI_DEAD && fl.hidden && allowHiddenMovement ) {
		// UpdateAnimation won't call frame commands when hidden, so call them here when we allow hidden movement
		animator.ServiceAnims( gameLocal.previousTime, gameLocal.time );
	}
/*	this still draws in retail builds.. not sure why.. don't care at this point.
	if ( !aas && developer.GetBool() && !fl.hidden && !num_cinematics ) {
		gameRenderWorld->DrawText( "No AAS", physicsObj.GetAbsBounds().GetCenter(), 0.1f, colorWhite, gameLocal.GetLocalPlayer()->viewAngles.ToMat3(), 1, gameLocal.msec );
	}
*/

	UpdateMuzzleFlash();
	UpdateAnimation();
	if ( health > 0 && spawnArgs.FindKey("reprisal_palm_until") ) UpdateWoundedHands();
	if ( health > 0 && spawnArgs.FindKey("reprisal_wound_side") ) UpdateWoundGuard();
	UpdateParticles();
	Present();
	UpdateDamageEffects();
	LinkCombat();

	// Physics may have stopped before the death animation completed, or the
	// actor may have been restored from an older save with its head still bound.
	if ( !gameLocal.isMultiplayer && health <= 0 && ( thinkFlags & (TH_PHYSICS | TH_THINK | TH_ANIMATE) ) == TH_PHYSICS &&
	     CorpseHead() && af.IsActive() && af.GetPhysics()->IsAtRest() ) {
		BecomeInactive( TH_PHYSICS );
	}
}

/***********************************************************************

	AI script state management

***********************************************************************/

/*
=====================
idAI::LinkScriptVariables
=====================
*/
void idAI::LinkScriptVariables( void ) {
	AI_TALK.LinkTo(				scriptObject, "AI_TALK" );
	AI_DAMAGE.LinkTo(			scriptObject, "AI_DAMAGE" );
	AI_PAIN.LinkTo(				scriptObject, "AI_PAIN" );
	AI_SPECIAL_DAMAGE.LinkTo(	scriptObject, "AI_SPECIAL_DAMAGE" );
	AI_DEAD.LinkTo(				scriptObject, "AI_DEAD" );
	AI_ENEMY_VISIBLE.LinkTo(	scriptObject, "AI_ENEMY_VISIBLE" );
	AI_ENEMY_IN_FOV.LinkTo(		scriptObject, "AI_ENEMY_IN_FOV" );
	AI_ENEMY_DEAD.LinkTo(		scriptObject, "AI_ENEMY_DEAD" );
	AI_MOVE_DONE.LinkTo(		scriptObject, "AI_MOVE_DONE" );
	AI_ONGROUND.LinkTo(			scriptObject, "AI_ONGROUND" );
	AI_ACTIVATED.LinkTo(		scriptObject, "AI_ACTIVATED" );
	AI_FORWARD.LinkTo(			scriptObject, "AI_FORWARD" );
	AI_JUMP.LinkTo(				scriptObject, "AI_JUMP" );
	AI_BLOCKED.LinkTo(			scriptObject, "AI_BLOCKED" );
	AI_DEST_UNREACHABLE.LinkTo( scriptObject, "AI_DEST_UNREACHABLE" );
	AI_HIT_ENEMY.LinkTo(		scriptObject, "AI_HIT_ENEMY" );
	AI_OBSTACLE_IN_PATH.LinkTo(	scriptObject, "AI_OBSTACLE_IN_PATH" );
	AI_PUSHED.LinkTo(			scriptObject, "AI_PUSHED" );
}

/*
=====================
idAI::UpdateAIScript
=====================
*/
void idAI::UpdateAIScript( void ) {
	if ( ritePalm != INVALID_JOINT && UpdateCorpseResurrection() ) {
		AI_HIT_ENEMY = false;
		return;
	}
	// spawnSeeker can request state_Inactive one tick after the fatal hit,
	// before the core's death script signals the Guardian. Re-enter that script
	// even on a saved, already hidden core. Phase refills never set AI_DEAD.
	if ( health <= 0 && name == "guardian_spawn" && DeathConfirmed() &&
	     !idStr::Cmp( scriptObject.GetTypeName(), "monster_boss_guardian_spawner" ) &&
	     idealState == scriptObject.GetFunction( "state_Inactive" ) ) {
		SetState( "state_Killed" );
	}
	UpdateScript();

	// clear the hit enemy flag so we catch the next time we hit someone
	AI_HIT_ENEMY = false;

	if ( allowHiddenMovement || !IsHidden() ) {
		// Keep combat_chase alive while holding an angle, but don't let its
		// repeated movement request restart Legs_Run just before the burst.
		if ( AI_FORWARD && AI_ENEMY_VISIBLE && spawnArgs.GetBool("reprisal_holding_lane") &&
		     IsCampaignSMGGuard() && !ZSecDodgeAnim() && !spawnArgs.GetInt("reprisal_cover_role") &&
		     !spawnArgs.FindKey("reprisal_retreat_until") && gameLocal.time>=spawnArgs.GetInt("reprisal_smg_seek_until") &&
		     (move.moveCommand==MOVE_FACE_ENEMY || move.moveCommand==MOVE_TO_ENEMY) ) AI_FORWARD=false;
		UpdateAnimState();
	}
}

/***********************************************************************

	navigation

***********************************************************************/

/*
============
idAI::KickObstacles
============
*/
void idAI::KickObstacles( const idVec3 &dir, float force, idEntity *alwaysKick ) {
	int i, numListedClipModels;
	idBounds clipBounds;
	idEntity *obEnt;
	idClipModel *clipModel;
	idClipModel *clipModelList[ MAX_GENTITIES ];
	int clipmask;
	idVec3 org;
	idVec3 forceVec;
	idVec3 delta;
	idVec2 perpendicular;

	org = physicsObj.GetOrigin();

	// find all possible obstacles
	clipBounds = physicsObj.GetAbsBounds();
	clipBounds.TranslateSelf( dir * 32.0f );
	clipBounds.ExpandSelf( 8.0f );
	clipBounds.AddPoint( org );
	clipmask = physicsObj.GetClipMask();
	numListedClipModels = gameLocal.clip.ClipModelsTouchingBounds( clipBounds, clipmask, clipModelList, MAX_GENTITIES );
	for ( i = 0; i < numListedClipModels; i++ ) {
		clipModel = clipModelList[i];
		obEnt = clipModel->GetEntity();
		if ( obEnt == alwaysKick ) {
			// we'll kick this one outside the loop
			continue;
		}

		if ( !clipModel->IsTraceModel() ) {
			continue;
		}

		if ( obEnt->IsType( idMoveable::Type ) && obEnt->GetPhysics()->IsPushable() ) {
			delta = obEnt->GetPhysics()->GetOrigin() - org;
			delta.NormalizeFast();
			perpendicular.x = -delta.y;
			perpendicular.y = delta.x;
			delta.z += 0.5f;
			delta.ToVec2() += perpendicular * gameLocal.random.CRandomFloat() * 0.5f;
			forceVec = delta * force * obEnt->GetPhysics()->GetMass();
			obEnt->ApplyImpulse( this, 0, obEnt->GetPhysics()->GetOrigin(), forceVec );
		}
	}

	if ( alwaysKick ) {
		delta = alwaysKick->GetPhysics()->GetOrigin() - org;
		delta.NormalizeFast();
		perpendicular.x = -delta.y;
		perpendicular.y = delta.x;
		delta.z += 0.5f;
		delta.ToVec2() += perpendicular * gameLocal.random.CRandomFloat() * 0.5f;
		forceVec = delta * force * alwaysKick->GetPhysics()->GetMass();
		alwaysKick->ApplyImpulse( this, 0, alwaysKick->GetPhysics()->GetOrigin(), forceVec );
	}
}

/*
============
ValidForBounds
============
*/
bool ValidForBounds( const idAASSettings *settings, const idBounds &bounds ) {
	int i;

	for ( i = 0; i < 3; i++ ) {
		if ( bounds[0][i] < settings->boundingBoxes[0][0][i] ) {
			return false;
		}
		if ( bounds[1][i] > settings->boundingBoxes[0][1][i] ) {
			return false;
		}
	}
	return true;
}

/*
=====================
idAI::SetAAS
=====================
*/
void idAI::SetAAS( void ) {
	idStr use_aas;

	spawnArgs.GetString( "use_aas", NULL, use_aas );
	aas = gameLocal.GetAAS( use_aas );
	if ( aas ) {
		const idAASSettings *settings = aas->GetSettings();
		if ( settings ) {
			if ( !ValidForBounds( settings, physicsObj.GetBounds() ) ) {
				gameLocal.Error( "%s cannot use use_aas %s\n", name.c_str(), use_aas.c_str() );
			}
			float height = settings->maxStepHeight;
			physicsObj.SetMaxStepHeight( height );
			return;
		} else {
			aas = NULL;
		}
	}
	gameLocal.Printf( "WARNING: %s has no AAS file\n", name.c_str() );
}

/*
=====================
idAI::DrawRoute
=====================
*/
void idAI::DrawRoute( void ) const {
	if ( aas && move.toAreaNum && move.moveCommand != MOVE_NONE && move.moveCommand != MOVE_WANDER && move.moveCommand != MOVE_FACE_ENEMY && move.moveCommand != MOVE_FACE_ENTITY && move.moveCommand != MOVE_TO_POSITION_DIRECT ) {
		if ( move.moveType == MOVETYPE_FLY ) {
			aas->ShowFlyPath( physicsObj.GetOrigin(), move.toAreaNum, move.moveDest );
		} else {
			aas->ShowWalkPath( physicsObj.GetOrigin(), move.toAreaNum, move.moveDest );
		}
	}
}

/*
=====================
idAI::ReachedPos
=====================
*/
bool idAI::ReachedPos( const idVec3 &pos, const moveCommand_t moveCommand ) const {
	if ( move.moveType == MOVETYPE_SLIDE ) {
		idBounds bnds( idVec3( -4, -4.0f, -8.0f ), idVec3( 4.0f, 4.0f, 64.0f ) );
		bnds.TranslateSelf( physicsObj.GetOrigin() );
		if ( bnds.ContainsPoint( pos ) ) {
			return true;
		}
	} else {
		if ( ( moveCommand == MOVE_TO_ENEMY ) || ( moveCommand == MOVE_TO_ENTITY ) ) {
			if ( physicsObj.GetAbsBounds().IntersectsBounds( idBounds( pos ).Expand( 8.0f ) ) ) {
				return true;
			}
		} else {
			idBounds bnds( idVec3( -16.0, -16.0f, -8.0f ), idVec3( 16.0, 16.0f, 64.0f ) );
			bnds.TranslateSelf( physicsObj.GetOrigin() );
			if ( bnds.ContainsPoint( pos ) ) {
				return true;
			}
		}
	}
	return false;
}

/*
=====================
idAI::PointReachableAreaNum
=====================
*/
int idAI::PointReachableAreaNum( const idVec3 &pos, const float boundsScale ) const {
	int areaNum;
	idVec3 size;
	idBounds bounds;

	if ( !aas ) {
		return 0;
	}

	size = aas->GetSettings()->boundingBoxes[0][1] * boundsScale;
	bounds[0] = -size;
	size.z = 32.0f;
	bounds[1] = size;

	if ( move.moveType == MOVETYPE_FLY ) {
		areaNum = aas->PointReachableAreaNum( pos, bounds, AREA_REACHABLE_WALK | AREA_REACHABLE_FLY );
	} else {
		areaNum = aas->PointReachableAreaNum( pos, bounds, AREA_REACHABLE_WALK );
	}

	return areaNum;
}

/*
=====================
idAI::PathToGoal
=====================
*/
bool idAI::PathToGoal( aasPath_t &path, int areaNum, const idVec3 &origin, int goalAreaNum, const idVec3 &goalOrigin ) const {
	idVec3 org;
	idVec3 goal;

	if ( !aas ) {
		return false;
	}

	org = origin;
	aas->PushPointIntoAreaNum( areaNum, org );
	if ( !areaNum ) {
		return false;
	}

	goal = goalOrigin;
	aas->PushPointIntoAreaNum( goalAreaNum, goal );
	if ( !goalAreaNum ) {
		return false;
	}

	if ( move.moveType == MOVETYPE_FLY ) {
		return aas->FlyPathToGoal( path, areaNum, org, goalAreaNum, goal, travelFlags );
	} else {
		return aas->WalkPathToGoal( path, areaNum, org, goalAreaNum, goal, travelFlags );
	}
}

/*
=====================
idAI::TravelDistance

Returns the approximate travel distance from one position to the goal, or if no AAS, the straight line distance.

This is feakin' slow, so it's not good to do it too many times per frame.  It also is slower the further you
are from the goal, so try to break the goals up into shorter distances.
=====================
*/
float idAI::TravelDistance( const idVec3 &start, const idVec3 &end ) const {
	int			fromArea;
	int			toArea;
	float		dist;
	idVec2		delta;

	if ( !aas ) {
		// no aas, so just take the straight line distance
		delta = end.ToVec2() - start.ToVec2();
		dist = delta.LengthFast();

		if ( ai_debugMove.GetBool() ) {
			gameRenderWorld->DebugLine( colorBlue, start, end, gameLocal.msec, false );
			gameRenderWorld->DrawText( va( "%d", ( int )dist ), ( start + end ) * 0.5f, 0.1f, colorWhite, gameLocal.GetLocalPlayer()->viewAngles.ToMat3() );
		}

		return dist;
	}

	fromArea = PointReachableAreaNum( start );
	toArea = PointReachableAreaNum( end );

	if ( !fromArea || !toArea ) {
		// can't seem to get there
		return -1;
	}

	if ( fromArea == toArea ) {
		// same area, so just take the straight line distance
		delta = end.ToVec2() - start.ToVec2();
		dist = delta.LengthFast();

		if ( ai_debugMove.GetBool() ) {
			gameRenderWorld->DebugLine( colorBlue, start, end, gameLocal.msec, false );
			gameRenderWorld->DrawText( va( "%d", ( int )dist ), ( start + end ) * 0.5f, 0.1f, colorWhite, gameLocal.GetLocalPlayer()->viewAngles.ToMat3() );
		}

		return dist;
	}

	idReachability *reach;
	int travelTime;
	if ( !aas->RouteToGoalArea( fromArea, start, toArea, travelFlags, travelTime, &reach ) ) {
		return -1;
	}

	if ( ai_debugMove.GetBool() ) {
		if ( move.moveType == MOVETYPE_FLY ) {
			aas->ShowFlyPath( start, toArea, end );
		} else {
			aas->ShowWalkPath( start, toArea, end );
		}
	}

	return travelTime;
}

/*
=====================
idAI::StopMove
=====================
*/
void idAI::StopMove( moveStatus_t status ) {
	AI_MOVE_DONE		= true;
	AI_FORWARD			= false;
	move.moveCommand	= MOVE_NONE;
	move.moveStatus		= status;
	move.toAreaNum		= 0;
	move.goalEntity		= NULL;
	move.moveDest		= physicsObj.GetOrigin();
	AI_DEST_UNREACHABLE	= false;
	AI_OBSTACLE_IN_PATH = false;
	AI_BLOCKED			= false;
	move.startTime		= gameLocal.time;
	move.duration		= 0;
	move.range			= 0.0f;
	move.speed			= 0.0f;
	move.anim			= 0;
	move.moveDir.Zero();
	move.lastMoveOrigin.Zero();
	move.lastMoveTime	= gameLocal.time;
}

/*
=====================
idAI::FaceEnemy

Continually face the enemy's last known position.  MoveDone is always true in this case.
=====================
*/
bool idAI::FaceEnemy( void ) {
	idActor *enemyEnt = enemy.GetEntity();
	if ( !enemyEnt ) {
		StopMove( MOVE_STATUS_DEST_NOT_FOUND );
		return false;
	}

	TurnToward( lastVisibleEnemyPos );
	move.goalEntity		= enemyEnt;
	move.moveDest		= physicsObj.GetOrigin();
	move.moveCommand	= MOVE_FACE_ENEMY;
	move.moveStatus		= MOVE_STATUS_WAITING;
	move.startTime		= gameLocal.time;
	move.speed			= 0.0f;
	AI_MOVE_DONE		= true;
	AI_FORWARD			= false;
	AI_DEST_UNREACHABLE = false;

	return true;
}

/*
=====================
idAI::FaceEntity

Continually face the entity position.  MoveDone is always true in this case.
=====================
*/
bool idAI::FaceEntity( idEntity *ent ) {
	if ( !ent ) {
		StopMove( MOVE_STATUS_DEST_NOT_FOUND );
		return false;
	}

	idVec3 entityOrg = ent->GetPhysics()->GetOrigin();
	TurnToward( entityOrg );
	move.goalEntity		= ent;
	move.moveDest		= physicsObj.GetOrigin();
	move.moveCommand	= MOVE_FACE_ENTITY;
	move.moveStatus		= MOVE_STATUS_WAITING;
	move.startTime		= gameLocal.time;
	move.speed			= 0.0f;
	AI_MOVE_DONE		= true;
	AI_FORWARD			= false;
	AI_DEST_UNREACHABLE = false;

	return true;
}

/*
=====================
idAI::DirectMoveToPosition
=====================
*/
bool idAI::DirectMoveToPosition( const idVec3 &pos ) {
	if ( ReachedPos( pos, move.moveCommand ) ) {
		StopMove( MOVE_STATUS_DONE );
		return true;
	}

	move.moveDest		= pos;
	move.goalEntity		= NULL;
	move.moveCommand	= MOVE_TO_POSITION_DIRECT;
	move.moveStatus		= MOVE_STATUS_MOVING;
	move.startTime		= gameLocal.time;
	move.speed			= fly_speed;
	AI_MOVE_DONE		= false;
	AI_DEST_UNREACHABLE = false;
	AI_FORWARD			= true;

	if ( move.moveType == MOVETYPE_FLY ) {
		idVec3 dir = pos - physicsObj.GetOrigin();
		dir.Normalize();
		dir *= fly_speed;
		physicsObj.SetLinearVelocity( dir );
	}

	return true;
}

/*
=====================
idAI::MoveToEnemyHeight
=====================
*/
bool idAI::MoveToEnemyHeight( void ) {
	idActor	*enemyEnt = enemy.GetEntity();

	if ( !enemyEnt || ( move.moveType != MOVETYPE_FLY ) ) {
		StopMove( MOVE_STATUS_DEST_NOT_FOUND );
		return false;
	}

	move.moveDest.z		= lastVisibleEnemyPos.z + enemyEnt->EyeOffset().z + fly_offset;
	move.goalEntity		= enemyEnt;
	move.moveCommand	= MOVE_TO_ENEMYHEIGHT;
	move.moveStatus		= MOVE_STATUS_MOVING;
	move.startTime		= gameLocal.time;
	move.speed			= 0.0f;
	AI_MOVE_DONE		= false;
	AI_DEST_UNREACHABLE = false;
	AI_FORWARD			= false;

	return true;
}

/*
=====================
idAI::MoveToEnemy
=====================
*/
bool idAI::MoveToEnemy( void ) {
	int			areaNum;
	aasPath_t	path;
	idActor		*enemyEnt = enemy.GetEntity();

	if ( !enemyEnt ) {
		StopMove( MOVE_STATUS_DEST_NOT_FOUND );
		return false;
	}

	if ( ReachedPos( lastVisibleReachableEnemyPos, MOVE_TO_ENEMY ) ) {
		if ( !ReachedPos( lastVisibleEnemyPos, MOVE_TO_ENEMY ) || !AI_ENEMY_VISIBLE ) {
			StopMove( MOVE_STATUS_DEST_UNREACHABLE );
			AI_DEST_UNREACHABLE = true;
			return false;
		}
		StopMove( MOVE_STATUS_DONE );
		return true;
	}

	idVec3 pos = lastVisibleReachableEnemyPos;

	move.toAreaNum = 0;
	if ( aas ) {
		move.toAreaNum = PointReachableAreaNum( pos );
		aas->PushPointIntoAreaNum( move.toAreaNum, pos );

		areaNum	= PointReachableAreaNum( physicsObj.GetOrigin() );
		if ( !PathToGoal( path, areaNum, physicsObj.GetOrigin(), move.toAreaNum, pos ) ) {
			AI_DEST_UNREACHABLE = true;
			return false;
		}
	}

	if ( !move.toAreaNum ) {
		// if only trying to update the enemy position
		if ( move.moveCommand == MOVE_TO_ENEMY ) {
			if ( !aas ) {
				// keep the move destination up to date for wandering
				move.moveDest = pos;
			}
			return false;
		}

		if ( !NewWanderDir( pos ) ) {
			StopMove( MOVE_STATUS_DEST_UNREACHABLE );
			AI_DEST_UNREACHABLE = true;
			return false;
		}
	}

	if ( move.moveCommand != MOVE_TO_ENEMY ) {
		move.moveCommand	= MOVE_TO_ENEMY;
		move.startTime		= gameLocal.time;
	}

	move.moveDest		= pos;
	move.goalEntity		= enemyEnt;
	move.speed			= fly_speed;
	move.moveStatus		= MOVE_STATUS_MOVING;
	AI_MOVE_DONE		= false;
	AI_DEST_UNREACHABLE = false;
	AI_FORWARD			= true;

	return true;
}

/*
=====================
idAI::MoveToEntity
=====================
*/
bool idAI::MoveToEntity( idEntity *ent ) {
	int			areaNum;
	aasPath_t	path;
	idVec3		pos;

	if ( !ent ) {
		StopMove( MOVE_STATUS_DEST_NOT_FOUND );
		return false;
	}

	pos = ent->GetPhysics()->GetOrigin();
	if ( ( move.moveType != MOVETYPE_FLY ) && ( ( move.moveCommand != MOVE_TO_ENTITY ) || ( move.goalEntityOrigin != pos ) ) ) {
		ent->GetFloorPos( 64.0f, pos );
	}

	if ( ReachedPos( pos, MOVE_TO_ENTITY ) ) {
		StopMove( MOVE_STATUS_DONE );
		return true;
	}

	move.toAreaNum = 0;
	if ( aas ) {
		move.toAreaNum = PointReachableAreaNum( pos );
		aas->PushPointIntoAreaNum( move.toAreaNum, pos );

		areaNum	= PointReachableAreaNum( physicsObj.GetOrigin() );
		if ( !PathToGoal( path, areaNum, physicsObj.GetOrigin(), move.toAreaNum, pos ) ) {
			AI_DEST_UNREACHABLE = true;
			return false;
		}
	}

	if ( !move.toAreaNum ) {
		// if only trying to update the entity position
		if ( move.moveCommand == MOVE_TO_ENTITY ) {
			if ( !aas ) {
				// keep the move destination up to date for wandering
				move.moveDest = pos;
			}
			return false;
		}

		if ( !NewWanderDir( pos ) ) {
			StopMove( MOVE_STATUS_DEST_UNREACHABLE );
			AI_DEST_UNREACHABLE = true;
			return false;
		}
	}

	if ( ( move.moveCommand != MOVE_TO_ENTITY ) || ( move.goalEntity.GetEntity() != ent ) ) {
		move.startTime		= gameLocal.time;
		move.goalEntity		= ent;
		move.moveCommand	= MOVE_TO_ENTITY;
	}

	move.moveDest			= pos;
	move.goalEntityOrigin	= ent->GetPhysics()->GetOrigin();
	move.moveStatus			= MOVE_STATUS_MOVING;
	move.speed				= fly_speed;
	AI_MOVE_DONE			= false;
	AI_DEST_UNREACHABLE		= false;
	AI_FORWARD				= true;

	return true;
}

/*
=====================
idAI::MoveOutOfRange
=====================
*/
bool idAI::MoveOutOfRange( idEntity *ent, float range ) {
	int				areaNum;
	aasObstacle_t	obstacle;
	aasGoal_t		goal;
	idBounds		bounds;
	idVec3			pos;

	if ( !aas || !ent ) {
		StopMove( MOVE_STATUS_DEST_UNREACHABLE );
		AI_DEST_UNREACHABLE = true;
		return false;
	}

	const idVec3 &org = physicsObj.GetOrigin();
	areaNum	= PointReachableAreaNum( org );

	// consider the entity the monster is getting close to as an obstacle
	obstacle.absBounds = ent->GetPhysics()->GetAbsBounds();

	if ( ent == enemy.GetEntity() ) {
		pos = lastVisibleEnemyPos;
	} else {
		pos = ent->GetPhysics()->GetOrigin();
	}

	idAASFindAreaOutOfRange findGoal( pos, range );
	if ( !aas->FindNearestGoal( goal, areaNum, org, pos, travelFlags, &obstacle, 1, findGoal ) ) {
		StopMove( MOVE_STATUS_DEST_UNREACHABLE );
		AI_DEST_UNREACHABLE = true;
		return false;
	}

	if ( ReachedPos( goal.origin, move.moveCommand ) ) {
		StopMove( MOVE_STATUS_DONE );
		return true;
	}

	move.moveDest		= goal.origin;
	move.toAreaNum		= goal.areaNum;
	move.goalEntity		= ent;
	move.moveCommand	= MOVE_OUT_OF_RANGE;
	move.moveStatus		= MOVE_STATUS_MOVING;
	move.range			= range;
	move.speed			= fly_speed;
	move.startTime		= gameLocal.time;
	AI_MOVE_DONE		= false;
	AI_DEST_UNREACHABLE = false;
	AI_FORWARD			= true;

	return true;
}

/*
=====================
idAI::MoveToAttackPosition
=====================
*/
bool idAI::MoveToAttackPosition( idEntity *ent, int attack_anim ) {
	int				areaNum;
	aasObstacle_t	obstacle;
	aasGoal_t		goal;
	idBounds		bounds;
	idVec3			pos;

	if ( !aas || !ent ) {
		StopMove( MOVE_STATUS_DEST_UNREACHABLE );
		AI_DEST_UNREACHABLE = true;
		return false;
	}

	const idVec3 &org = physicsObj.GetOrigin();
	areaNum	= PointReachableAreaNum( org );

	// consider the entity the monster is getting close to as an obstacle
	obstacle.absBounds = ent->GetPhysics()->GetAbsBounds();

	if ( ent == enemy.GetEntity() ) {
		pos = lastVisibleEnemyPos;
	} else {
		pos = ent->GetPhysics()->GetOrigin();
	}

	idAASFindAttackPosition findGoal( this, physicsObj.GetGravityAxis(), ent, pos, missileLaunchOffset[ attack_anim ] );
	if ( !aas->FindNearestGoal( goal, areaNum, org, pos, travelFlags, &obstacle, 1, findGoal ) ) {
		StopMove( MOVE_STATUS_DEST_UNREACHABLE );
		AI_DEST_UNREACHABLE = true;
		return false;
	}

	move.moveDest		= goal.origin;
	move.toAreaNum		= goal.areaNum;
	move.goalEntity		= ent;
	move.moveCommand	= MOVE_TO_ATTACK_POSITION;
	move.moveStatus		= MOVE_STATUS_MOVING;
	move.speed			= fly_speed;
	move.startTime		= gameLocal.time;
	move.anim			= attack_anim;
	AI_MOVE_DONE		= false;
	AI_DEST_UNREACHABLE = false;
	AI_FORWARD			= true;

	return true;
}

/*
=====================
idAI::MoveToPosition
=====================
*/
bool idAI::MoveToPosition( const idVec3 &pos ) {
	idVec3		org;
	int			areaNum;
	aasPath_t	path;

	if ( ReachedPos( pos, move.moveCommand ) ) {
		StopMove( MOVE_STATUS_DONE );
		return true;
	}

	org = pos;
	move.toAreaNum = 0;
	if ( aas ) {
		move.toAreaNum = PointReachableAreaNum( org );
		aas->PushPointIntoAreaNum( move.toAreaNum, org );

		areaNum	= PointReachableAreaNum( physicsObj.GetOrigin() );
		if ( !PathToGoal( path, areaNum, physicsObj.GetOrigin(), move.toAreaNum, org ) ) {
			StopMove( MOVE_STATUS_DEST_UNREACHABLE );
			AI_DEST_UNREACHABLE = true;
			return false;
		}
	}

	if ( !move.toAreaNum && !NewWanderDir( org ) ) {
		StopMove( MOVE_STATUS_DEST_UNREACHABLE );
		AI_DEST_UNREACHABLE = true;
		return false;
	}

	move.moveDest		= org;
	move.goalEntity		= NULL;
	move.moveCommand	= MOVE_TO_POSITION;
	move.moveStatus		= MOVE_STATUS_MOVING;
	move.startTime		= gameLocal.time;
	move.speed			= fly_speed;
	AI_MOVE_DONE		= false;
	AI_DEST_UNREACHABLE = false;
	AI_FORWARD			= true;

	return true;
}

/*
=====================
idAI::MoveToCover
=====================
*/
bool idAI::MoveToCover( idEntity *entity, const idVec3 &hideFromPos ) {
	int				areaNum;
	aasObstacle_t	obstacle;
	aasGoal_t		hideGoal;
	idBounds		bounds;

	if ( !aas || !entity ) {
		StopMove( MOVE_STATUS_DEST_UNREACHABLE );
		AI_DEST_UNREACHABLE = true;
		return false;
	}

	const idVec3 &org = physicsObj.GetOrigin();
	areaNum	= PointReachableAreaNum( org );

	// consider the entity the monster tries to hide from as an obstacle
	obstacle.absBounds = entity->GetPhysics()->GetAbsBounds();

	idAASFindCover findCover( hideFromPos );
	if ( !aas->FindNearestGoal( hideGoal, areaNum, org, hideFromPos, travelFlags, &obstacle, 1, findCover ) ) {
		StopMove( MOVE_STATUS_DEST_UNREACHABLE );
		AI_DEST_UNREACHABLE = true;
		return false;
	}

	if ( ReachedPos( hideGoal.origin, move.moveCommand ) ) {
		StopMove( MOVE_STATUS_DONE );
		return true;
	}

	move.moveDest		= hideGoal.origin;
	move.toAreaNum		= hideGoal.areaNum;
	move.goalEntity		= entity;
	move.moveCommand	= MOVE_TO_COVER;
	move.moveStatus		= MOVE_STATUS_MOVING;
	move.startTime		= gameLocal.time;
	move.speed			= fly_speed;
	AI_MOVE_DONE		= false;
	AI_DEST_UNREACHABLE = false;
	AI_FORWARD			= true;

	return true;
}

/*
=====================
idAI::SlideToPosition
=====================
*/
bool idAI::SlideToPosition( const idVec3 &pos, float time ) {
	StopMove( MOVE_STATUS_DONE );

	move.moveDest		= pos;
	move.goalEntity		= NULL;
	move.moveCommand	= MOVE_SLIDE_TO_POSITION;
	move.moveStatus		= MOVE_STATUS_MOVING;
	move.startTime		= gameLocal.time;
	move.duration		= idPhysics::SnapTimeToPhysicsFrame( SEC2MS( time ) );
	AI_MOVE_DONE		= false;
	AI_DEST_UNREACHABLE = false;
	AI_FORWARD			= false;

	if ( move.duration > 0 ) {
		move.moveDir = ( pos - physicsObj.GetOrigin() ) / MS2SEC( move.duration );
		if ( move.moveType != MOVETYPE_FLY ) {
			move.moveDir.z = 0.0f;
		}
		move.speed = move.moveDir.LengthFast();
	}

	return true;
}

/*
=====================
idAI::WanderAround
=====================
*/
bool idAI::WanderAround( void ) {
	StopMove( MOVE_STATUS_DONE );

	move.moveDest = physicsObj.GetOrigin() + viewAxis[ 0 ] * physicsObj.GetGravityAxis() * 256.0f;
	if ( !NewWanderDir( move.moveDest ) ) {
		StopMove( MOVE_STATUS_DEST_UNREACHABLE );
		AI_DEST_UNREACHABLE = true;
		return false;
	}

	move.moveCommand	= MOVE_WANDER;
	move.moveStatus		= MOVE_STATUS_MOVING;
	move.startTime		= gameLocal.time;
	move.speed			= fly_speed;
	AI_MOVE_DONE		= false;
	AI_FORWARD			= true;

	return true;
}

/*
=====================
idAI::MoveDone
=====================
*/
bool idAI::MoveDone( void ) const {
	return ( move.moveCommand == MOVE_NONE );
}

/*
================
idAI::StepDirection
================
*/
bool idAI::StepDirection( float dir ) {
	predictedPath_t path;
	idVec3 org;

	move.wanderYaw = dir;
	move.moveDir = idAngles( 0, move.wanderYaw, 0 ).ToForward();

	org = physicsObj.GetOrigin();

	idAI::PredictPath( this, aas, org, move.moveDir * 48.0f, 1000, 1000, ( move.moveType == MOVETYPE_FLY ) ? SE_BLOCKED : ( SE_ENTER_OBSTACLE | SE_BLOCKED | SE_ENTER_LEDGE_AREA ), path );

	if ( path.blockingEntity && ( ( move.moveCommand == MOVE_TO_ENEMY ) || ( move.moveCommand == MOVE_TO_ENTITY ) ) && ( path.blockingEntity == move.goalEntity.GetEntity() ) ) {
		// don't report being blocked if we ran into our goal entity
		return true;
	}

	if ( ( move.moveType == MOVETYPE_FLY ) && ( path.endEvent == SE_BLOCKED ) ) {
		float z;

		move.moveDir = path.endVelocity * 1.0f / 48.0f;

		// trace down to the floor and see if we can go forward
		idAI::PredictPath( this, aas, org, idVec3( 0.0f, 0.0f, -1024.0f ), 1000, 1000, SE_BLOCKED, path );

		idVec3 floorPos = path.endPos;
		idAI::PredictPath( this, aas, floorPos, move.moveDir * 48.0f, 1000, 1000, SE_BLOCKED, path );
		if ( !path.endEvent ) {
			move.moveDir.z = -1.0f;
			return true;
		}

		// trace up to see if we can go over something and go forward
		idAI::PredictPath( this, aas, org, idVec3( 0.0f, 0.0f, 256.0f ), 1000, 1000, SE_BLOCKED, path );

		idVec3 ceilingPos = path.endPos;

		for( z = org.z; z <= ceilingPos.z + 64.0f; z += 64.0f ) {
			idVec3 start;
			if ( z <= ceilingPos.z ) {
				start.x = org.x;
				start.y = org.y;
				start.z = z;
			} else {
				start = ceilingPos;
			}
			idAI::PredictPath( this, aas, start, move.moveDir * 48.0f, 1000, 1000, SE_BLOCKED, path );
			if ( !path.endEvent ) {
				move.moveDir.z = 1.0f;
				return true;
			}
		}
		return false;
	}

	return ( path.endEvent == 0 );
}

/*
================
idAI::NewWanderDir
================
*/
bool idAI::NewWanderDir( const idVec3 &dest ) {
	float	deltax, deltay;
	float	d[ 3 ];
	float	tdir, olddir, turnaround;

	move.nextWanderTime = gameLocal.time + ( gameLocal.random.RandomFloat() * 500 + 500 );

	olddir = idMath::AngleNormalize360( ( int )( current_yaw / 45 ) * 45 );
	turnaround = idMath::AngleNormalize360( olddir - 180 );

	idVec3 org = physicsObj.GetOrigin();
	deltax = dest.x - org.x;
	deltay = dest.y - org.y;
	if ( deltax > 10 ) {
		d[ 1 ]= 0;
	} else if ( deltax < -10 ) {
		d[ 1 ] = 180;
	} else {
		d[ 1 ] = DI_NODIR;
	}

	if ( deltay < -10 ) {
		d[ 2 ] = 270;
	} else if ( deltay > 10 ) {
		d[ 2 ] = 90;
	} else {
		d[ 2 ] = DI_NODIR;
	}

	// try direct route
	if ( d[ 1 ] != DI_NODIR && d[ 2 ] != DI_NODIR ) {
		if ( d[ 1 ] == 0 ) {
			tdir = d[ 2 ] == 90 ? 45 : 315;
		} else {
			tdir = d[ 2 ] == 90 ? 135 : 215;
		}

		if ( tdir != turnaround && StepDirection( tdir ) ) {
			return true;
		}
	}

	// try other directions
	if ( ( gameLocal.random.RandomInt() & 1 ) || idMath::Fabs( deltay ) > idMath::Fabs( deltax ) ) {
		tdir = d[ 1 ];
		d[ 1 ] = d[ 2 ];
		d[ 2 ] = tdir;
	}

	if ( d[ 1 ] != DI_NODIR && d[ 1 ] != turnaround && StepDirection( d[1] ) ) {
		return true;
	}

	if ( d[ 2 ] != DI_NODIR && d[ 2 ] != turnaround	&& StepDirection( d[ 2 ] ) ) {
		return true;
	}

	// there is no direct path to the player, so pick another direction
	if ( olddir != DI_NODIR && StepDirection( olddir ) ) {
		return true;
	}

	 // randomly determine direction of search
	if ( gameLocal.random.RandomInt() & 1 ) {
		for( tdir = 0; tdir <= 315; tdir += 45 ) {
			if ( tdir != turnaround && StepDirection( tdir ) ) {
				return true;
			}
		}
	} else {
		for ( tdir = 315; tdir >= 0; tdir -= 45 ) {
			if ( tdir != turnaround && StepDirection( tdir ) ) {
				return true;
			}
		}
	}

	if ( turnaround != DI_NODIR && StepDirection( turnaround ) ) {
		return true;
	}

	// can't move
	StopMove( MOVE_STATUS_DEST_UNREACHABLE );
	return false;
}

/*
=====================
idAI::GetMovePos
=====================
*/
bool idAI::GetMovePos( idVec3 &seekPos ) {
	int			areaNum;
	aasPath_t	path;
	bool		result;
	idVec3		org;

	org = physicsObj.GetOrigin();
	seekPos = org;

	switch( move.moveCommand ) {
	case MOVE_NONE :
		seekPos = move.moveDest;
		return false;
		break;

	case MOVE_FACE_ENEMY :
	case MOVE_FACE_ENTITY :
		seekPos = move.moveDest;
		return false;
		break;

	case MOVE_TO_POSITION_DIRECT :
		seekPos = move.moveDest;
		if ( ReachedPos( move.moveDest, move.moveCommand ) ) {
			StopMove( MOVE_STATUS_DONE );
		}
		return false;
		break;

	case MOVE_SLIDE_TO_POSITION :
		seekPos = org;
		return false;
		break;
	}

	if ( move.moveCommand == MOVE_TO_ENTITY ) {
		MoveToEntity( move.goalEntity.GetEntity() );
	}

	move.moveStatus = MOVE_STATUS_MOVING;
	result = false;
	if ( gameLocal.time > move.blockTime ) {
		if ( move.moveCommand == MOVE_WANDER ) {
			move.moveDest = org + viewAxis[ 0 ] * physicsObj.GetGravityAxis() * 256.0f;
		} else {
			if ( ReachedPos( move.moveDest, move.moveCommand ) ) {
				StopMove( MOVE_STATUS_DONE );
				seekPos	= org;
				return false;
			}
		}

		if ( aas && move.toAreaNum ) {
			const bool reuse=routeFrame==gameLocal.framenum && move.moveCommand==MOVE_TO_ENEMY &&
				move.moveType==MOVETYPE_ANIM && routeGoalArea==move.toAreaNum &&
				org==routeStart && routeEnd==move.moveDest;
			areaNum = reuse ? routeArea : PointReachableAreaNum(org);
			if ( reuse || PathToGoal( path, areaNum, org, move.toAreaNum, move.moveDest ) ) {
				seekPos = reuse ? routeSeek : path.moveGoal;
				result = true;
				move.nextWanderTime = 0;
			} else {
				AI_DEST_UNREACHABLE = true;
			}
		}
	}

	if ( !result ) {
		// wander around
		if ( ( gameLocal.time > move.nextWanderTime ) || !StepDirection( move.wanderYaw ) ) {
			result = NewWanderDir( move.moveDest );
			if ( !result ) {
				StopMove( MOVE_STATUS_DEST_UNREACHABLE );
				AI_DEST_UNREACHABLE = true;
				seekPos	= org;
				return false;
			}
		} else {
			result = true;
		}

		seekPos = org + move.moveDir * 2048.0f;
		if ( ai_debugMove.GetBool() ) {
			gameRenderWorld->DebugLine( colorYellow, org, seekPos, gameLocal.msec, true );
		}
	} else {
		AI_DEST_UNREACHABLE = false;
	}

	if ( result && ( ai_debugMove.GetBool() ) ) {
		gameRenderWorld->DebugLine( colorCyan, physicsObj.GetOrigin(), seekPos );
	}

	return result;
}

/*
=====================
idAI::EntityCanSeePos
=====================
*/
bool idAI::EntityCanSeePos( idActor *actor, const idVec3 &actorOrigin, const idVec3 &pos ) {
	idVec3 eye, point;
	trace_t results;
	pvsHandle_t handle;

	handle = gameLocal.pvs.SetupCurrentPVS( actor->GetPVSAreas(), actor->GetNumPVSAreas() );

	if ( !gameLocal.pvs.InCurrentPVS( handle, GetPVSAreas(), GetNumPVSAreas() ) ) {
		gameLocal.pvs.FreeCurrentPVS( handle );
		return false;
	}

	gameLocal.pvs.FreeCurrentPVS( handle );

	eye = actorOrigin + actor->EyeOffset();

	point = pos;
	point[2] += 1.0f;

	physicsObj.DisableClip();

	gameLocal.clip.TracePoint( results, eye, point, MASK_SOLID, actor );
	if ( results.fraction >= 1.0f || ( gameLocal.GetTraceEntity( results ) == this ) ) {
		physicsObj.EnableClip();
		return true;
	}

	const idBounds &bounds = physicsObj.GetBounds();
	point[2] += bounds[1][2] - bounds[0][2];

	gameLocal.clip.TracePoint( results, eye, point, MASK_SOLID, actor );
	physicsObj.EnableClip();
	if ( results.fraction >= 1.0f || ( gameLocal.GetTraceEntity( results ) == this ) ) {
		return true;
	}
	return false;
}

/*
=====================
idAI::BlockedFailSafe
=====================
*/
void idAI::BlockedFailSafe( void ) {
	if ( !ai_blockedFailSafe.GetBool() || blockedRadius < 0.0f ) {
		return;
	}
	if ( !physicsObj.OnGround() || enemy.GetEntity() == NULL ||
			( physicsObj.GetOrigin() - move.lastMoveOrigin ).LengthSqr() > Square( blockedRadius ) ) {
		move.lastMoveOrigin = physicsObj.GetOrigin();
		move.lastMoveTime = gameLocal.time;
	}
	if ( move.lastMoveTime < gameLocal.time - blockedMoveTime ) {
		if ( lastAttackTime < gameLocal.time - blockedAttackTime ) {
			AI_BLOCKED = true;
			move.lastMoveTime = gameLocal.time;
		}
	}
}

/***********************************************************************

	turning

***********************************************************************/

/*
=====================
idAI::Turn
=====================
*/
void idAI::Turn( void ) {
	float diff;
	float diff2;
	float turnAmount;
	animFlags_t animflags;

	if ( !turnRate ) {
		return;
	}

	// check if the animator has marker this anim as non-turning
	if ( !legsAnim.Disabled() && !legsAnim.AnimDone( 0 ) ) {
		animflags = legsAnim.GetAnimFlags();
	} else {
		animflags = torsoAnim.GetAnimFlags();
	}
	if ( animflags.ai_no_turn ) {
		return;
	}

	if ( anim_turn_angles && animflags.anim_turn ) {
		idMat3 rotateAxis;

		// set the blend between no turn and full turn
		float frac = anim_turn_amount / anim_turn_angles;
		animator.CurrentAnim( ANIMCHANNEL_LEGS )->SetSyncedAnimWeight( 0, 1.0f - frac );
		animator.CurrentAnim( ANIMCHANNEL_LEGS )->SetSyncedAnimWeight( 1, frac );
		animator.CurrentAnim( ANIMCHANNEL_TORSO )->SetSyncedAnimWeight( 0, 1.0f - frac );
		animator.CurrentAnim( ANIMCHANNEL_TORSO )->SetSyncedAnimWeight( 1, frac );

		// get the total rotation from the start of the anim
		animator.GetDeltaRotation( 0, gameLocal.time, rotateAxis );
		current_yaw = idMath::AngleNormalize180( anim_turn_yaw + rotateAxis[ 0 ].ToYaw() );
	} else {
		diff = idMath::AngleNormalize180( ideal_yaw - current_yaw );
		turnVel += AI_TURN_SCALE * diff * MS2SEC( gameLocal.msec );
		if ( turnVel > turnRate ) {
			turnVel = turnRate;
		} else if ( turnVel < -turnRate ) {
			turnVel = -turnRate;
		}
		turnAmount = turnVel * MS2SEC( gameLocal.msec );
		if ( ( diff >= 0.0f ) && ( turnAmount >= diff ) ) {
			turnVel = diff / MS2SEC( gameLocal.msec );
			turnAmount = diff;
		} else if ( ( diff <= 0.0f ) && ( turnAmount <= diff ) ) {
			turnVel = diff / MS2SEC( gameLocal.msec );
			turnAmount = diff;
		}
		current_yaw += turnAmount;
		current_yaw = idMath::AngleNormalize180( current_yaw );
		diff2 = idMath::AngleNormalize180( ideal_yaw - current_yaw );
		if ( idMath::Fabs( diff2 ) < 0.1f ) {
			current_yaw = ideal_yaw;
		}
	}

	viewAxis = idAngles( 0, current_yaw, 0 ).ToMat3();

	if ( ai_debugMove.GetBool() ) {
		const idVec3 &org = physicsObj.GetOrigin();
		gameRenderWorld->DebugLine( colorRed, org, org + idAngles( 0, ideal_yaw, 0 ).ToForward() * 64, gameLocal.msec );
		gameRenderWorld->DebugLine( colorGreen, org, org + idAngles( 0, current_yaw, 0 ).ToForward() * 48, gameLocal.msec );
		gameRenderWorld->DebugLine( colorYellow, org, org + idAngles( 0, current_yaw + turnVel, 0 ).ToForward() * 32, gameLocal.msec );
	}
}

/*
=====================
idAI::FacingIdeal
=====================
*/
bool idAI::FacingIdeal( void ) {
	float diff;

	if ( !turnRate ) {
		return true;
	}

	diff = idMath::AngleNormalize180( current_yaw - ideal_yaw );
	if ( idMath::Fabs( diff ) < 0.01f ) {
		// force it to be exact
		current_yaw = ideal_yaw;
		return true;
	}

	return false;
}

/*
=====================
idAI::TurnToward
=====================
*/
bool idAI::TurnToward( float yaw ) {
	ideal_yaw = idMath::AngleNormalize180( yaw );
	bool result = FacingIdeal();
	return result;
}

/*
=====================
idAI::TurnToward
=====================
*/
bool idAI::TurnToward( const idVec3 &pos ) {
	idVec3 dir;
	idVec3 local_dir;
	float lengthSqr;

	dir = pos - physicsObj.GetOrigin();
	physicsObj.GetGravityAxis().ProjectVector( dir, local_dir );
	local_dir.z = 0.0f;
	lengthSqr = local_dir.LengthSqr();
	if ( lengthSqr > Square( 2.0f ) || ( lengthSqr > Square( 0.1f ) && enemy.GetEntity() == NULL ) ) {
		ideal_yaw = idMath::AngleNormalize180( local_dir.ToYaw() );
	}

	bool result = FacingIdeal();
	return result;
}

/***********************************************************************

	Movement

***********************************************************************/

/*
================
idAI::ApplyImpulse
================
*/
void idAI::ApplyImpulse( idEntity *ent, int id, const idVec3 &point, const idVec3 &impulse ) {
	// FIXME: Jim take a look at this and see if this is a reasonable thing to do
	// instead of a spawnArg flag.. Sabaoth is the only slide monster ( and should be the only one for D3 )
	// and we don't want him taking physics impulses as it can knock him off the path
	if ( move.moveType != MOVETYPE_STATIC && move.moveType != MOVETYPE_SLIDE ) {
		if ( gameLocal.gameType == GAME_COOP && gameLocal.isClient ) return;
		if(gameLocal.gameType==GAME_COOP && gameLocal.isServer && health<=0 && af.IsActive() && impulse.LengthSqr()>0){
			af.GetPhysics()->Activate();
			BecomeActive(TH_PHYSICS);
		}
		idVec3 applied = impulse;
		if ( gameLocal.gameType == GAME_COOP && health > 0 && GetPhysics() == &physicsObj &&
			physicsObj.OnGround() && ent && !idStr::Icmpn( ent->GetEntityDefName(), "projectile_bullet", 17 ) ) {
			const idVec3 &down = physicsObj.GetGravityNormal();
			applied -= down * Min( 0.0f, applied * down );
		}
		idActor::ApplyImpulse( ent, id, point, applied );
	}
}

/*
=====================
idAI::GetMoveDelta
=====================
*/
void idAI::GetMoveDelta( const idMat3 &oldaxis, const idMat3 &axis, idVec3 &delta ) {
	idVec3 oldModelOrigin;
	idVec3 modelOrigin;

	animator.GetDelta( gameLocal.time - gameLocal.msec, gameLocal.time, delta );
	delta = axis * delta;

	if ( modelOffset != vec3_zero ) {
		// the pivot of the monster's model is around its origin, and not around the bounding
		// box's origin, so we have to compensate for this when the model is offset so that
		// the monster still appears to rotate around it's origin.
		oldModelOrigin = modelOffset * oldaxis;
		modelOrigin = modelOffset * axis;
		delta += oldModelOrigin - modelOrigin;
	}

	delta *= physicsObj.GetGravityAxis();
}

/*
=====================
idAI::CheckObstacleAvoidance
=====================
*/
bool idAI::InCrowd( idActor *target ) const {
	// Only store the frame's count category. Never keep AI pointers across
	// frames or walk unrelated entities such as gore, lights and projectiles.
	static int checked=-1;
	static bool busy=false;
	if ( gameLocal.isMultiplayer || !target || !target->IsType(idPlayer::Type) ||
	     !aas || move.moveType!=MOVETYPE_ANIM || cinematic || num_cinematics || gameLocal.inCinematic ||
	     spawnArgs.GetBool("boss") || spawnArgs.FindKey("reprisal_boss_label") ||
	     spawnArgs.FindKey("reprisal_pair_peer") || spawnArgs.GetInt("reprisal_cover_role") ) return false;
	if ( checked==gameLocal.framenum ) return busy;
	checked=gameLocal.framenum;
	int active=0;
	for ( idActor *a=target->enemyList.Next();a && active<8;a=a->enemyNode.Next() ) {
		if ( a->health>0 && !a->fl.isDormant && !a->IsHidden() ) ++active;
	}
	busy=active>=8;
	return busy;
}

void idAI::CheckObstacleAvoidance( const idVec3 &goalPos, idVec3 &newPos ) {
	idEntity		*obstacle;
	obstaclePath_t	path;
	idVec3			dir;
	float			dist;
	bool			foundPath;

	if ( ignore_obstacles ) {
		newPos = goalPos;
		move.obstacle = NULL;
		return;
	}

	const idVec3 &origin = physicsObj.GetOrigin();

	// In a crowd, distant pursuers can keep a successful steering point
	// for a few ticks. The physics sweep, LOS and attack checks still run
	// every tick. A blocked move, changed target or sharp turn replans now.
	const bool crowd=move.moveCommand==MOVE_TO_ENEMY && !ai_showObstacleAvoidance.GetBool() &&
		(goalPos-origin).LengthSqr()>Square(108.f) && InCrowd(enemy.GetEntity());
	const int frame=gameLocal.framenum;
	if ( crowd && steerFrame>=0 && frame>steerFrame && frame-steerFrame<4 &&
	     ((frame+entityNumber)&3)!=0 && steerTarget==gameLocal.GetSpawnId(enemy.GetEntity()) &&
	     (steerEnd-goalPos).LengthSqr()<Square(12.f) && (steerStart-origin).LengthSqr()<Square(12.f) &&
	     (steerSeek-origin).LengthSqr()>Square(34.f) && !physicsObj.GetSlideMoveEntity() ) {
		newPos=steerSeek==steerEnd ? goalPos : steerSeek;
		move.obstacle=NULL;
		AI_OBSTACLE_IN_PATH=false;
		return;
	}
	steerFrame=-10;
	obstacle = NULL;
	AI_OBSTACLE_IN_PATH = false;
	foundPath = FindPathAroundObstacles( &physicsObj, aas, enemy.GetEntity(), origin, goalPos, path );
	if ( ai_showObstacleAvoidance.GetBool() ) {
		gameRenderWorld->DebugLine( colorBlue, goalPos + idVec3( 1.0f, 1.0f, 0.0f ), goalPos + idVec3( 1.0f, 1.0f, 64.0f ), gameLocal.msec );
		gameRenderWorld->DebugLine( foundPath ? colorYellow : colorRed, path.seekPos, path.seekPos + idVec3( 0.0f, 0.0f, 64.0f ), gameLocal.msec );
	}

	if ( !foundPath ) {
		// couldn't get around obstacles
		if ( path.firstObstacle ) {
			AI_OBSTACLE_IN_PATH = true;
			if ( physicsObj.GetAbsBounds().Expand( 2.0f ).IntersectsBounds( path.firstObstacle->GetPhysics()->GetAbsBounds() ) ) {
				obstacle = path.firstObstacle;
			}
		} else if ( path.startPosObstacle ) {
			AI_OBSTACLE_IN_PATH = true;
			if ( physicsObj.GetAbsBounds().Expand( 2.0f ).IntersectsBounds( path.startPosObstacle->GetPhysics()->GetAbsBounds() ) ) {
				obstacle = path.startPosObstacle;
			}
		} else {
			// Blocked by wall
			move.moveStatus = MOVE_STATUS_BLOCKED_BY_WALL;
		}
#if 0
	} else if ( path.startPosObstacle ) {
		// check if we're past where the our origin was pushed out of the obstacle
		dir = goalPos - origin;
		dir.Normalize();
		dist = ( path.seekPos - origin ) * dir;
		if ( dist < 1.0f ) {
			AI_OBSTACLE_IN_PATH = true;
			obstacle = path.startPosObstacle;
		}
#endif
	} else if ( path.seekPosObstacle ) {
		// if the AI is very close to the path.seekPos already and path.seekPosObstacle != NULL
		// then we want to push the path.seekPosObstacle entity out of the way
		AI_OBSTACLE_IN_PATH = true;

		// check if we're past where the goalPos was pushed out of the obstacle
		dir = goalPos - origin;
		dir.Normalize();
		dist = ( path.seekPos - origin ) * dir;
		if ( dist < 1.0f ) {
			obstacle = path.seekPosObstacle;
		}
	}

	// if we had an obstacle, set our move status based on the type, and kick it out of the way if it's a moveable
	if ( obstacle ) {
		if ( obstacle->IsType( idActor::Type ) ) {
			// monsters aren't kickable
			if ( obstacle == enemy.GetEntity() ) {
				move.moveStatus = MOVE_STATUS_BLOCKED_BY_ENEMY;
			} else {
				move.moveStatus = MOVE_STATUS_BLOCKED_BY_MONSTER;
			}
		} else {
			// try kicking the object out of the way
			move.moveStatus = MOVE_STATUS_BLOCKED_BY_OBJECT;
		}
		newPos = obstacle->GetPhysics()->GetOrigin();
		//newPos = path.seekPos;
		move.obstacle = obstacle;
	} else {
		newPos = path.seekPos;
		move.obstacle = NULL;
		if ( crowd && foundPath && !AI_OBSTACLE_IN_PATH && !path.startPosObstacle ) {
			steerStart=origin; steerEnd=goalPos; steerSeek=newPos;
			steerFrame=frame; steerTarget=gameLocal.GetSpawnId(enemy.GetEntity());
		}
	}
}

/*
=====================
idAI::DeadMove
=====================
*/
void idAI::DeadMove( void ) {
	idVec3				delta;

	GetMoveDelta( viewAxis, viewAxis, delta );
	physicsObj.SetDelta( delta );

	if ( kickImpactUntil ) RunLaunchedRagdoll();
	else RunPhysics();

	AI_ONGROUND = physicsObj.OnGround();
}


/*
=====================
idAI::AnimMove
=====================
*/
void idAI::AnimMove( bool keepRange ) {
	idVec3				goalPos;
	idVec3				delta;
	idVec3				goalDelta;
	float				goalDist;
	idVec3				newDest;

	idVec3 oldorigin = physicsObj.GetOrigin();
	idMat3 oldaxis = viewAxis;
	const bool backstep = keepRange && enemy.GetEntity() &&
		( spawnArgs.GetInt("reprisal_field_step")==7 || OwnsZSecRetreat() );
	// If a round clipped the edge of cover, sidestep along the navigation
	// path while keeping the muzzle on the last visible target.
	const bool sidestep = move.moveCommand==MOVE_TO_ATTACK_POSITION && AI_ENEMY_VISIBLE &&
		gameLocal.time<spawnArgs.GetInt("reprisal_smg_seek_until") && IsCampaignSMGGuard();
	idVec3 retreatDir = vec3_origin;

	AI_BLOCKED = false;

	if ( move.moveCommand < NUM_NONMOVING_COMMANDS ){
		move.lastMoveOrigin.Zero();
		move.lastMoveTime = gameLocal.time;
	}

	move.obstacle = NULL;
	if ( ( move.moveCommand == MOVE_FACE_ENEMY ) && enemy.GetEntity() ) {
		turnTowardPos = lastVisibleEnemyPos; //added for COOP
		TurnToward( lastVisibleEnemyPos );
		goalPos = oldorigin;
	} else if ( ( move.moveCommand == MOVE_FACE_ENTITY ) && move.goalEntity.GetEntity() ) {
		turnTowardPos = move.goalEntity.GetEntity()->GetPhysics()->GetOrigin(); //added for COOP
		TurnToward( move.goalEntity.GetEntity()->GetPhysics()->GetOrigin() );
		goalPos = oldorigin;
	} else if ( GetMovePos( goalPos ) ) {
		if ( move.moveCommand != MOVE_WANDER ) {
			CheckObstacleAvoidance( goalPos, newDest );
			if ( backstep || sidestep ) {
				const idVec3 gravity = physicsObj.GetGravityNormal();
				retreatDir = newDest - oldorigin;
				retreatDir -= gravity * ( retreatDir * gravity );
				retreatDir.Normalize();
				TurnToward( lastVisibleEnemyPos );
			} else {
				TurnToward( newDest );
			}
		} else {
			turnTowardPos = goalPos; //added for COOP
			TurnToward( goalPos );
		}
	}

	Turn();

	if ( backstep ) {
		// Keep the torso on target and drive the legs from the rifleman's walking stride.
		const int walk = animator.GetAnim( "walk" );
		idAnimBlend *legs = animator.CurrentAnim( ANIMCHANNEL_LEGS );
		if ( walk && ( legs->AnimNum() != walk || legs->GetPlaybackRate() >= 0.0f ) ) {
			animator.CycleAnim( ANIMCHANNEL_LEGS, walk, gameLocal.time, 90 );
			legs = animator.CurrentAnim( ANIMCHANNEL_LEGS );
			legs->SetPlaybackRate( gameLocal.time, -1.0f );
			legs->AllowFrameCommands( false );
			spawnArgs.SetBool( "reprisal_backstepping", true );
		}
		const idAnim *stride = animator.GetAnim( walk );
		const float speed = stride && stride->Length() > 0 ? 1000.0f * stride->TotalMovementDelta().Length() / stride->Length() : 65.0f;
		const idVec3 away = oldorigin - lastVisibleEnemyPos;
		delta = retreatDir * ( (retreatDir * away > 0.0f) ? speed * MS2SEC( gameLocal.msec ) : 0.0f );
		// The stock walk plants its feet at frames 1 and 14. Reverse playback
		// cannot use forward-only frame command dispatch.
		const int frame = legs->GetFrameNumber( gameLocal.time );
		const int previous = legs->GetFrameNumber( gameLocal.previousTime );
		if ( walk && frame != previous && (frame == 1 || frame == 14) ) {
			StartSoundShader( declManager->FindSound( "monster_zombie_security_footstep" ), SND_CHANNEL_BODY, 0, false, NULL );
		}
	} else if ( move.moveCommand == MOVE_SLIDE_TO_POSITION ) {
		if ( gameLocal.time < move.startTime + move.duration ) {
			goalPos = move.moveDest - move.moveDir * MS2SEC( move.startTime + move.duration - gameLocal.time );
			delta = goalPos - oldorigin;
			delta.z = 0.0f;
		} else {
			delta = move.moveDest - oldorigin;
			delta.z = 0.0f;
			StopMove( MOVE_STATUS_DONE );
		}
	} else if ( allowMove ) {
		GetMoveDelta( oldaxis, viewAxis, delta );
		if ( sidestep && retreatDir.LengthSqr()>.5f ) delta=retreatDir*delta.Length();
	} else {
		delta.Zero();
	}

	if ( move.moveCommand == MOVE_TO_POSITION ) {
		goalDelta = move.moveDest - oldorigin;
		goalDist = goalDelta.LengthFast();
		if ( goalDist < delta.LengthFast() ) {
			delta = goalDelta;
		}
	}

	if ( !backstep && spawnArgs.GetBool( "reprisal_backstepping" ) ) {
		idAnimBlend *legs = animator.CurrentAnim( ANIMCHANNEL_LEGS );
		if ( legs->GetPlaybackRate() < 0.0f ) {
			legs->SetPlaybackRate( gameLocal.time, 1.0f );
			legs->AllowFrameCommands( true );
			animator.Clear( ANIMCHANNEL_LEGS, gameLocal.time, 90 );
		}
		spawnArgs.Delete( "reprisal_backstepping" );
	}

	// A running blend or an evasive step still has root motion after the actor
	// plants its feet. Preserve lateral motion and external impacts while holding a lane.
	if ( keepRange ) {
		const idVec3 gravity = physicsObj.GetGravityNormal();
		idVec3 toward = lastVisibleEnemyPos - oldorigin;
		toward -= gravity * (toward * gravity);
		if ( toward.Normalize() > 0.0f ) delta -= toward * Max(0.0f, delta * toward);
	}

	CombatStride(delta);
	if ( spawnArgs.FindKey( "reprisal_pinky_oil_damaged" ) ) UpdatePinkyGait( oldaxis, delta );
	if ( spawnArgs.FindKey("reprisal_injury_limp") ) UpdateLimp(delta);
	if ( combatReactUntil && spawnArgs.FindKey( "reprisal_kick_stagger_at" ) ) delta.Zero();
	if ( bootPushUntil ) AddBootMotion( delta );
	physicsObj.SetDelta( delta );
	physicsObj.ForceDeltaMove( disableGravity );

	if ( RunPhysics() && kickImpactUntil ) CheckKickImpact();
	if ( GetPhysics() != &physicsObj ) return;
	if ( AI_ENEMY_VISIBLE && IsCampaignSMGGuard() ) PlantRifleFeet(keepRange,backstep);
	if ( physicsObj.OnGround() && delta.LengthSqr() > 0.001f ) {
		WalkThroughBlood( oldorigin, viewAxis[0] * physicsObj.GetGravityAxis(), 32.0f, physicsObj.GetGroundEntity() );
	}

	if ( ai_debugMove.GetBool() ) {
		gameRenderWorld->DebugLine( colorCyan, oldorigin, physicsObj.GetOrigin(), 5000 );
	}

	if ( !af_push_moveables && attack.Length() && TestMelee() ) {
		DirectDamage( attack, enemy.GetEntity(), true );
	} else {
		idEntity *blockEnt = physicsObj.GetSlideMoveEntity();
		if ( blockEnt && blockEnt->IsType( idMoveable::Type ) && blockEnt->GetPhysics()->IsPushable() ) {
			KickObstacles( viewAxis[ 0 ], kickForce, blockEnt );
		}
	}

	BlockedFailSafe();

	AI_ONGROUND = physicsObj.OnGround();

	idVec3 org = physicsObj.GetOrigin();
	if ( oldorigin != org ) {
		TouchTriggers();
	}

	if ( ai_debugMove.GetBool() ) {
		gameRenderWorld->DebugBounds( colorMagenta, physicsObj.GetBounds(), org, gameLocal.msec );
		gameRenderWorld->DebugBounds( colorMagenta, physicsObj.GetBounds(), move.moveDest, gameLocal.msec );
		gameRenderWorld->DebugLine( colorYellow, org + EyeOffset(), org + EyeOffset() + viewAxis[ 0 ] * physicsObj.GetGravityAxis() * 16.0f, gameLocal.msec, true );
		DrawRoute();
	}
}

/*
=====================
Seek
=====================
*/
idVec3 Seek( idVec3 &vel, const idVec3 &org, const idVec3 &goal, float prediction ) {
	idVec3 predictedPos;
	idVec3 goalDelta;
	idVec3 seekVel;

	// predict our position
	predictedPos = org + vel * prediction;
	goalDelta = goal - predictedPos;
	seekVel = goalDelta * MS2SEC( gameLocal.msec );

	return seekVel;
}

/*
=====================
idAI::SlideMove
=====================
*/
void idAI::SlideMove( void ) {
	idVec3				goalPos;
	idVec3				delta;
	idVec3				goalDelta;
	float				goalDist;
	idVec3				newDest;

	idVec3 oldorigin = physicsObj.GetOrigin();

	AI_BLOCKED = false;

	if ( move.moveCommand < NUM_NONMOVING_COMMANDS ){
		move.lastMoveOrigin.Zero();
		move.lastMoveTime = gameLocal.time;
	}

	move.obstacle = NULL;
	if ( ( move.moveCommand == MOVE_FACE_ENEMY ) && enemy.GetEntity() ) {
		turnTowardPos = lastVisibleEnemyPos; //added for COOP
		TurnToward( lastVisibleEnemyPos );
		goalPos = move.moveDest;
	} else if ( ( move.moveCommand == MOVE_FACE_ENTITY ) && move.goalEntity.GetEntity() ) {
		turnTowardPos = move.goalEntity.GetEntity()->GetPhysics()->GetOrigin(); //added for COOP
		TurnToward( move.goalEntity.GetEntity()->GetPhysics()->GetOrigin() );
		goalPos = move.moveDest;
	} else if ( GetMovePos( goalPos ) ) {
		CheckObstacleAvoidance( goalPos, newDest );
		turnTowardPos = newDest; //added for COOP
		TurnToward( newDest );
		goalPos = newDest;
	}

	if ( move.moveCommand == MOVE_SLIDE_TO_POSITION ) {
		if ( gameLocal.time < move.startTime + move.duration ) {
			goalPos = move.moveDest - move.moveDir * MS2SEC( move.startTime + move.duration - gameLocal.time );
		} else {
			goalPos = move.moveDest;
			StopMove( MOVE_STATUS_DONE );
		}
	}

	if ( move.moveCommand == MOVE_TO_POSITION ) {
		goalDelta = move.moveDest - oldorigin;
		goalDist = goalDelta.LengthFast();
		if ( goalDist < delta.LengthFast() ) {
			delta = goalDelta;
		}
	}

	idVec3 vel = physicsObj.GetLinearVelocity();
	float z = vel.z;
	idVec3  predictedPos = oldorigin + vel * AI_SEEK_PREDICTION;

	// seek the goal position
	goalDelta = goalPos - predictedPos;
	vel -= vel * AI_FLY_DAMPENING * MS2SEC( gameLocal.msec );
	vel += goalDelta * MS2SEC( gameLocal.msec );

	// cap our speed
	vel.Truncate( fly_speed );
	vel.z = z;
	physicsObj.SetLinearVelocity( vel );
	physicsObj.UseVelocityMove( true );
	RunPhysics();
	if ( physicsObj.OnGround() && move.moveCommand >= NUM_NONMOVING_COMMANDS ) {
		WalkThroughBlood( oldorigin, viewAxis[0] * physicsObj.GetGravityAxis(), 32.0f, physicsObj.GetGroundEntity() );
	}

	if ( ( move.moveCommand == MOVE_FACE_ENEMY ) && enemy.GetEntity() ) {
		turnTowardPos = lastVisibleEnemyPos; //added for COOP
		TurnToward( lastVisibleEnemyPos );
	} else if ( ( move.moveCommand == MOVE_FACE_ENTITY ) && move.goalEntity.GetEntity() ) {
		turnTowardPos = move.goalEntity.GetEntity()->GetPhysics()->GetOrigin(); //added for COOP
		TurnToward( move.goalEntity.GetEntity()->GetPhysics()->GetOrigin() );
	} else if ( move.moveCommand != MOVE_NONE ) {
		if ( vel.ToVec2().LengthSqr() > 0.1f ) {
			//FIXME: sync this to clients
			TurnToward( vel.ToYaw() );
		}
	}
	Turn();

	if ( ai_debugMove.GetBool() ) {
		gameRenderWorld->DebugLine( colorCyan, oldorigin, physicsObj.GetOrigin(), 5000 );
	}

	if ( !af_push_moveables && attack.Length() && TestMelee() ) {
		DirectDamage( attack, enemy.GetEntity(), true );
	} else {
		idEntity *blockEnt = physicsObj.GetSlideMoveEntity();
		if ( blockEnt && blockEnt->IsType( idMoveable::Type ) && blockEnt->GetPhysics()->IsPushable() ) {
			KickObstacles( viewAxis[ 0 ], kickForce, blockEnt );
		}
	}

	BlockedFailSafe();

	AI_ONGROUND = physicsObj.OnGround();

	idVec3 org = physicsObj.GetOrigin();
	if ( oldorigin != org ) {
		TouchTriggers();
	}

	if ( ai_debugMove.GetBool() ) {
		gameRenderWorld->DebugBounds( colorMagenta, physicsObj.GetBounds(), org, gameLocal.msec );
		gameRenderWorld->DebugBounds( colorMagenta, physicsObj.GetBounds(), move.moveDest, gameLocal.msec );
		gameRenderWorld->DebugLine( colorYellow, org + EyeOffset(), org + EyeOffset() + viewAxis[ 0 ] * physicsObj.GetGravityAxis() * 16.0f, gameLocal.msec, true );
		DrawRoute();
	}
}

/*
=====================
idAI::AdjustFlyingAngles
=====================
*/
void idAI::AdjustFlyingAngles( void ) {
	idVec3	vel;
	float	speed;
	float	roll;
	float	pitch;

	vel = physicsObj.GetLinearVelocity();

	speed = vel.Length();
	if ( speed < 5.0f ) {
		roll = 0.0f;
		pitch = 0.0f;
	} else {
		roll = vel * viewAxis[ 1 ] * -fly_roll_scale / fly_speed;
		if ( roll > fly_roll_max ) {
			roll = fly_roll_max;
		} else if ( roll < -fly_roll_max ) {
			roll = -fly_roll_max;
		}

		pitch = vel * viewAxis[ 2 ] * -fly_pitch_scale / fly_speed;
		if ( pitch > fly_pitch_max ) {
			pitch = fly_pitch_max;
		} else if ( pitch < -fly_pitch_max ) {
			pitch = -fly_pitch_max;
		}
	}

	fly_roll = fly_roll * 0.95f + roll * 0.05f;
	fly_pitch = fly_pitch * 0.95f + pitch * 0.05f;

	if ( flyTiltJoint != INVALID_JOINT ) {
		animator.SetJointAxis( flyTiltJoint, JOINTMOD_WORLD, idAngles( fly_pitch, 0.0f, fly_roll ).ToMat3() );
	} else {
		viewAxis = idAngles( fly_pitch, current_yaw, fly_roll ).ToMat3();
	}
}

/*
=====================
idAI::AddFlyBob
=====================
*/
void idAI::AddFlyBob( idVec3 &vel ) {
	idVec3	fly_bob_add;
	float	t;

	if ( fly_bob_strength ) {
		t = MS2SEC( gameLocal.time + entityNumber * 497 );
		fly_bob_add = ( viewAxis[ 1 ] * idMath::Sin16( t * fly_bob_horz ) + viewAxis[ 2 ] * idMath::Sin16( t * fly_bob_vert ) ) * fly_bob_strength;
		vel += fly_bob_add * MS2SEC( gameLocal.msec );
		if ( ai_debugMove.GetBool() ) {
			const idVec3 &origin = physicsObj.GetOrigin();
			gameRenderWorld->DebugArrow( colorOrange, origin, origin + fly_bob_add, 0 );
		}
	}
}

/*
=====================
idAI::AdjustFlyHeight
=====================
*/
void idAI::AdjustFlyHeight( idVec3 &vel, const idVec3 &goalPos ) {
	const idVec3	&origin = physicsObj.GetOrigin();
	predictedPath_t path;
	idVec3			end;
	idVec3			dest;
	trace_t			trace;
	idActor			*enemyEnt;
	bool			goLower;

	// make sure we're not flying too high to get through doors
	goLower = false;
	if ( origin.z > goalPos.z ) {
		dest = goalPos;
		dest.z = origin.z + 128.0f;
		idAI::PredictPath( this, aas, goalPos, dest - origin, 1000, 1000, SE_BLOCKED, path );
		if ( path.endPos.z < origin.z ) {
			idVec3 addVel = Seek( vel, origin, path.endPos, AI_SEEK_PREDICTION );
			vel.z += addVel.z;
			goLower = true;
		}

		if ( ai_debugMove.GetBool() ) {
			gameRenderWorld->DebugBounds( goLower ? colorRed : colorGreen, physicsObj.GetBounds(), path.endPos, gameLocal.msec );
		}
	}

	if ( !goLower ) {
		// make sure we don't fly too low
		end = origin;

		enemyEnt = enemy.GetEntity();
		if ( enemyEnt ) {
			end.z = lastVisibleEnemyPos.z + lastVisibleEnemyEyeOffset.z + fly_offset;
		} else {
			// just use the default eye height for the player
			end.z = goalPos.z + DEFAULT_FLY_OFFSET + fly_offset;
		}

		gameLocal.clip.Translation( trace, origin, end, physicsObj.GetClipModel(), mat3_identity, MASK_MONSTERSOLID, this );
		vel += Seek( vel, origin, trace.endpos, AI_SEEK_PREDICTION );
	}
}

/*
=====================
idAI::FlySeekGoal
=====================
*/
void idAI::FlySeekGoal( idVec3 &vel, idVec3 &goalPos ) {
	idVec3 seekVel;

	// seek the goal position
	seekVel = Seek( vel, physicsObj.GetOrigin(), goalPos, AI_SEEK_PREDICTION );
	seekVel *= fly_seek_scale;
	vel += seekVel;
}

/*
=====================
idAI::AdjustFlySpeed
=====================
*/
void idAI::AdjustFlySpeed( idVec3 &vel ) {
	float speed;

	// apply dampening
	vel -= vel * AI_FLY_DAMPENING * MS2SEC( gameLocal.msec );

	// gradually speed up/slow down to desired speed
	speed = vel.Normalize();
	speed += ( move.speed - speed ) * MS2SEC( gameLocal.msec );
	if ( speed < 0.0f ) {
		speed = 0.0f;
	} else if ( move.speed && ( speed > move.speed ) ) {
		speed = move.speed;
	}

	vel *= speed;
}

/*
=====================
idAI::FlyTurn
=====================
*/
void idAI::FlyTurn( void ) {
	if ( move.moveCommand == MOVE_FACE_ENEMY ) {
		turnTowardPos = lastVisibleEnemyPos; //added for COOP
		TurnToward( lastVisibleEnemyPos );
	} else if ( ( move.moveCommand == MOVE_FACE_ENTITY ) && move.goalEntity.GetEntity() ) {
		turnTowardPos = move.goalEntity.GetEntity()->GetPhysics()->GetOrigin(); //added for COOP
		TurnToward( move.goalEntity.GetEntity()->GetPhysics()->GetOrigin() );
	} else if ( move.speed > 0.0f ) {
		const idVec3 &vel = physicsObj.GetLinearVelocity();
		if ( vel.ToVec2().LengthSqr() > 0.1f ) {
			TurnToward( vel.ToYaw() );
		}
	}
	Turn();
}

/*
=====================
idAI::FlyMove
=====================
*/
void idAI::FlyMove( void ) {
	idVec3	goalPos;
	idVec3	oldorigin;
	idVec3	newDest;

	AI_BLOCKED = false;
	if ( ( move.moveCommand != MOVE_NONE ) && ReachedPos( move.moveDest, move.moveCommand ) ) {
		StopMove( MOVE_STATUS_DONE );
	}

	if ( ai_debugMove.GetBool() ) {
		gameLocal.Printf( "%d: %s: %s, vel = %.2f, sp = %.2f, maxsp = %.2f\n", gameLocal.time, name.c_str(), moveCommandString[ move.moveCommand ], physicsObj.GetLinearVelocity().Length(), move.speed, fly_speed );
	}

	if ( move.moveCommand != MOVE_TO_POSITION_DIRECT ) {
		idVec3 vel = physicsObj.GetLinearVelocity();

		if ( GetMovePos( goalPos ) ) {
			CheckObstacleAvoidance( goalPos, newDest );
			goalPos = newDest;
		}

		if ( move.speed	) {
			FlySeekGoal( vel, goalPos );
		}

		// add in bobbing
		AddFlyBob( vel );

		if ( enemy.GetEntity() && ( move.moveCommand != MOVE_TO_POSITION ) ) {
			AdjustFlyHeight( vel, goalPos );
		}

		AdjustFlySpeed( vel );
		if ( spawnArgs.GetInt("reprisal_sensory_loss")==1 ) StumbleFlight(vel);

		physicsObj.SetLinearVelocity( vel );
	}

	// turn
	FlyTurn();

	// run the physics for this frame
	oldorigin = physicsObj.GetOrigin();
	physicsObj.UseFlyMove( true );
	physicsObj.UseVelocityMove( false );
	physicsObj.SetDelta( vec3_zero );
	physicsObj.ForceDeltaMove( disableGravity );
	RunPhysics();

	monsterMoveResult_t	moveResult = physicsObj.GetMoveResult();
	if ( !af_push_moveables && attack.Length() && TestMelee() ) {
		DirectDamage( attack, enemy.GetEntity(), true );
	} else {
		idEntity *blockEnt = physicsObj.GetSlideMoveEntity();
		if ( blockEnt && blockEnt->IsType( idMoveable::Type ) && blockEnt->GetPhysics()->IsPushable() ) {
			KickObstacles( viewAxis[ 0 ], kickForce, blockEnt );
		} else if ( moveResult == MM_BLOCKED ) {
			move.blockTime = gameLocal.time + 500;
			AI_BLOCKED = true;
		}
	}

	idVec3 org = physicsObj.GetOrigin();
	if ( oldorigin != org ) {
		TouchTriggers();
	}

	if ( ai_debugMove.GetBool() ) {
		gameRenderWorld->DebugLine( colorCyan, oldorigin, physicsObj.GetOrigin(), 4000 );
		gameRenderWorld->DebugBounds( colorOrange, physicsObj.GetBounds(), org, gameLocal.msec );
		gameRenderWorld->DebugBounds( colorMagenta, physicsObj.GetBounds(), move.moveDest, gameLocal.msec );
		gameRenderWorld->DebugLine( colorRed, org, org + physicsObj.GetLinearVelocity(), gameLocal.msec, true );
		gameRenderWorld->DebugLine( colorBlue, org, goalPos, gameLocal.msec, true );
		gameRenderWorld->DebugLine( colorYellow, org + EyeOffset(), org + EyeOffset() + viewAxis[ 0 ] * physicsObj.GetGravityAxis() * 16.0f, gameLocal.msec, true );
		DrawRoute();
	}
}

/*
=====================
idAI::StaticMove
=====================
*/
void idAI::StaticMove( void ) {
	idActor	*enemyEnt = enemy.GetEntity();

	if ( AI_DEAD ) {
		return;
	}

	if ( ( move.moveCommand == MOVE_FACE_ENEMY ) && enemyEnt ) {
		TurnToward( lastVisibleEnemyPos );
	} else if ( ( move.moveCommand == MOVE_FACE_ENTITY ) && move.goalEntity.GetEntity() ) {
		TurnToward( move.goalEntity.GetEntity()->GetPhysics()->GetOrigin() );
	} else if ( move.moveCommand != MOVE_NONE ) {
		TurnToward( move.moveDest );
	}
	Turn();

	physicsObj.ForceDeltaMove( true ); // disable gravity
	RunPhysics();

	AI_ONGROUND = false;

	if ( !af_push_moveables && attack.Length() && TestMelee() ) {
		DirectDamage( attack, enemyEnt, true );
	}

	if ( ai_debugMove.GetBool() ) {
		const idVec3 &org = physicsObj.GetOrigin();
		gameRenderWorld->DebugBounds( colorMagenta, physicsObj.GetBounds(), org, gameLocal.msec );
		gameRenderWorld->DebugLine( colorBlue, org, move.moveDest, gameLocal.msec, true );
		gameRenderWorld->DebugLine( colorYellow, org + EyeOffset(), org + EyeOffset() + viewAxis[ 0 ] * physicsObj.GetGravityAxis() * 16.0f, gameLocal.msec, true );
	}
}

/***********************************************************************

	Damage

***********************************************************************/

/*
=====================
idAI::ReactionTo
=====================
*/
int idAI::ReactionTo( const idEntity *ent ) {
	if ( spawnArgs.GetBool("reprisal_ally") && ent->IsType(idPlayer::Type) ) return ATTACK_IGNORE;

	if (!ent) {
		return ATTACK_IGNORE; //bugged?, to avoid crash
	}

	if ( ent->fl.hidden ) {
		// ignore hidden entities
		return ATTACK_IGNORE;
	}

	if ( !ent->IsType( idActor::Type ) ) {
		return ATTACK_IGNORE;
	}

	const idActor *actor = static_cast<const idActor *>( ent );
	if ( actor->IsType( idPlayer::Type ) && static_cast<const idPlayer *>(actor)->noclip ) {
		// ignore players in noclip mode
		return ATTACK_IGNORE;
	}

	// actors on different teams will always fight each other
	if ( actor->team != team ) {
		if ( actor->fl.notarget ) {
			// don't attack on sight when attacker is notargeted
			return ATTACK_ON_DAMAGE | ATTACK_ON_ACTIVATE;
		}
		return ATTACK_ON_SIGHT | ATTACK_ON_DAMAGE | ATTACK_ON_ACTIVATE;
	}

	// monsters will fight when attacked by lower ranked monsters.  rank 0 never fights back.
	if ( rank && ( actor->rank < rank ) ) {
		return ATTACK_ON_DAMAGE;
	}

	// don't fight back
	return ATTACK_IGNORE;
}


/*
=====================
idAI::Pain
=====================
*/
bool idAI::Pain( idEntity *inflictor, idEntity *attacker, int damage, const idVec3 &dir, int location ) {
	idActor	*actor;

	AI_PAIN = idActor::Pain( inflictor, attacker, damage, dir, location );
	if ( location>=0 && attacker && attacker->IsType(idPlayer::Type) ) BreakKnightGuard(location,damage);
	if ( attacker && attacker->IsType(idPlayer::Type) && inflictor && inflictor->IsType(idProjectile::Type) )
		TryImpactReaction(location,damage,dir);
	AI_DAMAGE = true;

	// force a blink
	blink_time = 0;

	// ignore damage from self
	if ( attacker != this ) {
		if ( inflictor ) {
			AI_SPECIAL_DAMAGE = inflictor->spawnArgs.GetInt( "special_damage" );
		} else {
			AI_SPECIAL_DAMAGE = 0;
		}

		if ( enemy.GetEntity() != attacker && attacker->IsType( idActor::Type ) && !gameLocal.isClient ) {
			actor = ( idActor * )attacker;
			if ( damage>0 && actor->IsType(idAI::Type) && FriendlyStrike(*static_cast<idAI*>(actor)) ) return AI_PAIN!=0;
			if ( ReactionTo( actor ) & ATTACK_ON_DAMAGE ) {
				gameLocal.AlertAI( actor );
				SetEnemy( actor );
			}
		}
	}

	//Added by Stradex for Coop
	lastDamageDir = dir;
	lastDamageLocation = location;

	return ( AI_PAIN != 0 );
}


/*
=====================
idAI::SpawnParticles
=====================
*/
void idAI::SpawnParticles( const char *keyName ) {
	const idKeyValue *kv = spawnArgs.MatchPrefix( keyName, NULL );
	while ( kv ) {
		particleEmitter_t pe;

		idStr particleName = kv->GetValue();

		if ( particleName.Length() ) {

			idStr jointName = kv->GetValue();
			int dash = jointName.Find('-');
			if ( dash > 0 ) {
				particleName = particleName.Left( dash );
				jointName = jointName.Right( jointName.Length() - dash - 1 );
			}

			SpawnParticlesOnJoint( pe, particleName, jointName );
			particles.Append( pe );
		}

		kv = spawnArgs.MatchPrefix( keyName, kv );
	}
}

/*
=====================
idAI::SpawnParticlesOnJoint
=====================
*/
const idDeclParticle *idAI::SpawnParticlesOnJoint( particleEmitter_t &pe, const char *particleName, const char *jointName ) {
	idVec3 origin;
	idMat3 axis;

	if ( *particleName == '\0' ) {
		memset( &pe, 0, sizeof( pe ) );
		return pe.particle;
	}

	pe.joint = animator.GetJointHandle( jointName );
	if ( pe.joint == INVALID_JOINT ) {
		gameLocal.Warning( "Unknown particleJoint '%s' on '%s'", jointName, name.c_str() );
		pe.time = 0;
		pe.particle = NULL;
	} else {
		animator.GetJointTransform( pe.joint, gameLocal.time, origin, axis );
		origin = renderEntity.origin + origin * renderEntity.axis;

		BecomeActive( TH_UPDATEPARTICLES );
		if ( !gameLocal.time ) {
			// particles with time of 0 don't show, so set the time differently on the first frame
			pe.time = 1;
		} else {
			pe.time = gameLocal.time;
		}
		pe.particle = static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE, particleName ) );
		gameLocal.smokeParticles->EmitSmoke( pe.particle, pe.time, gameLocal.random.CRandomFloat(), origin, axis );
	}

	return pe.particle;
}

/*
=====================
idAI::Killed
=====================
*/
void idAI::Killed( idEntity *inflictor, idEntity *attacker, int damage, const idVec3 &dir, int location ) {
	if(!AI_DEAD && !gameLocal.isMultiplayer && spawnArgs.GetBool("reprisal_ally") && spawnArgs.GetInt("rp_escort"))Escort::Fallen(*this);
	if(!gameLocal.isMultiplayer && inflictor && !spawnArgs.FindKey("rp_terminal")) {
		const char *kind=inflictor->GetEntityDefName();
		if(idStr::FindText(kind,"plasma",false)>=0 || idStr::FindText(kind,"bfg",false)>=0)spawnArgs.SetInt("rp_terminal",2);
		else if(idStr::FindText(kind,"shotgun",false)>=0)spawnArgs.SetInt("rp_terminal",1);
	}
	const bool airborneImp=!AI_DEAD && !gameLocal.isMultiplayer && !cinematic && !num_cinematics &&
		!gameLocal.inCinematic && !idStr::Icmp(GetEntityDefName(),"monster_demon_imp") &&
		GetPhysics()==&physicsObj && !physicsObj.OnGround() && !GetBindMaster() &&
		attacker && attacker->IsType(idPlayer::Type) &&
		(!attack.Icmp("melee_impLeapAttack") || spawnArgs.GetInt("rp_bank")==4 || spawnArgs.FindKey("rp_turn_ms"));
	const float rollSide=spawnArgs.GetInt("rp_balance") ? float(spawnArgs.GetInt("rp_balance")) :
		(dir*viewAxis[1]<0 ? -1.f : 1.f);
    const bool skid=!AI_DEAD && spawnArgs.GetInt("reprisal_drive_phase")==DRIVE && spawnArgs.GetBool("reprisal_drive_pinky");
    const idVec3 skidDir=skid?spawnArgs.GetVector("reprisal_drive_dir"):vec3_origin;
    const int skidAge=skid?gameLocal.time-spawnArgs.GetInt("reprisal_drive_start"):0;
    if(spawnArgs.FindKey("rp_power_move")) PressurePose(true);
	if ( !AI_DEAD ) {
		if ( spawnArgs.FindKey("reprisal_drive_phase") ) StopRush();
		if ( spawnArgs.FindKey("reprisal_knight_slam") ) StopKnightSlam();
		if ( spawnArgs.FindKey("reprisal_frag_live") ) ReleaseOrdnance(true);
		if ( spawnArgs.FindKey("reprisal_perch") ) LeaveCeiling(false);
		SpillLamp();
	}
	const bool staggered = spawnArgs.FindKey("reprisal_daze_kind") || spawnArgs.FindKey("reprisal_seat_start") || spawnArgs.FindKey("reprisal_pair_move");
	if ( !AI_DEAD && attacker && attacker->IsType(idPlayer::Type) ) {
		const bool execution=attacker->spawnArgs.GetInt("reprisal_stomp_target")==gameLocal.GetSpawnId(this);
		if ( execution || (damage>=80 && health<=-25) ) WitnessDeath(*static_cast<idPlayer*>(attacker),execution);
	}
	spawnArgs.Delete("reprisal_fear_start");
	if ( move.moveType == MOVETYPE_SLIDE ) SabaothArena::CancelDischarge( *this );
	if ( spawnArgs.GetInt("reprisal_cover_role") ) EndZSecCover();
	idAngles ang;
	const char *modelDeath;

	EndCorpseResurrection( false, "ARCH-VILE DOWN  /  PRESS TO RESTART" );
	kickImpactUntil = wallKneelAt = 0;
	spawnArgs.Delete( "reprisal_kick_stagger_at" );
	spawnArgs.Delete( "reprisal_imp_contact_end" );
	spawnArgs.Delete( "reprisal_imp_roar" );
	// Release the temporary pose before the corpse takes over the skeleton.
	if (spawnArgs.FindKey("rp_balance")) PoseImpactReaction(gameLocal.time,true);
	if ( combatReactUntil ) {
		// The lowered neck has to survive until the AF samples the visible pose.
		if ( !staggered ) animator.Clear( ANIMCHANNEL_ALL, gameLocal.time, 0 );
		if ( buckleSide ) animator.ClearJoint( animator.GetJointHandle( "Body" ) );
		combatReactUntil = combatBlendOutAt = buckleSide = 0;
	}

	if ( !AI_DEAD && attacker && attacker->IsType( idPlayer::Type ) ) {
		CampaignHordes::Engaged( this, static_cast<idPlayer *>( attacker ) );
	}

	// make sure the monster is activated
	EndAttack();

	if ( g_debugDamage.GetBool() ) {
		gameLocal.Printf( "Damage: joint: '%s', zone '%s'\n", animator.GetJointName( ( jointHandle_t )location ),
			GetDamageGroup( location ) );
	}

	if ( inflictor ) {
		AI_SPECIAL_DAMAGE = inflictor->spawnArgs.GetInt( "special_damage" );
	} else {
		AI_SPECIAL_DAMAGE = 0;
	}

	if ( AI_DEAD ) {
		AI_PAIN = true;
		AI_DAMAGE = true;
		return;
	}

	spawnArgs.Delete( "reprisal_gauss_dispersed" );
	if ( spawnArgs.GetInt("reprisal_trample_down") && af.IsActive() ) {
		// The live fall kept the equipment attached. The normal death path below
		// keeps this AF running, so perform its one-time inventory drops here.
		idMoveableItem::DropItems( this, "death", NULL );
		idAFEntity_Base::DropAFs( this, "death", NULL );
	}
	spawnArgs.Delete( "reprisal_trample_down" );
	spawnArgs.Delete( "reprisal_trample_rise" );
	spawnArgs.Delete( "reprisal_possession_rise" );
	spawnArgs.Delete( "reprisal_rise_begin" );
	spawnArgs.Delete( "reprisal_rise_anchor" );
	spawnArgs.Delete( "reprisal_rise_clip" );
	spawnArgs.Delete( "reprisal_rise_left" );
	spawnArgs.Delete( "reprisal_rise_right" );
	CampaignMusic::HostileDied( *this );
	CampaignBosses::StopFinalArena( *this );
	const bool retailDeath = !gameLocal.isMultiplayer && UsesRetailDeath( this );
	if ( retailDeath ) {
		if ( !IsHidden() && gameLocal.world && ( !idStr::Icmp( GetEntityDefName(), "monster_demon_trite" ) ||
		     !idStr::Icmp( spawnArgs.GetString( "model" ), "monster_demon_trite" ) ) ) {
			if ( !spawnArgs.GetBool( "reprisal_thermal_death" ) ) gameLocal.world->StainTriteDeath( *this, dir );
		}
		if ( renderEntity.blood ) SetModelBlood( NULL );
		if ( modelDefHandle >= 0 ) gameRenderWorld->RemoveDecals( modelDefHandle );
	}

	// The first scripted summon still comes from its map slot. Its actual death leaves
	// a shootable corpse for the Arch-vile's interruptible channel.
	if ( !gameLocal.isMultiplayer && !retailDeath ) {
		int *pooled = reinterpret_cast<int *>(scriptObject.GetVariable("resurrect", ev_boolean));
		if ( pooled ) *pooled = 0;
	}

	// Breathing and armor loops can use body, voice or the default channel.
	StopSound( SND_CHANNEL_ANY, false );
	if ( head.GetEntity() ) {
		head.GetEntity()->StopSound( SND_CHANNEL_ANY, false );
		head.GetEntity()->GetAnimator()->ClearAllAnims( gameLocal.time, 100 );
	}

	disableGravity = false;
	move.moveType = MOVETYPE_DEAD;
	af_push_moveables = false;

	physicsObj.UseFlyMove( false );
	physicsObj.ForceDeltaMove( false );

	// end our looping ambient sound
	StopSound( SND_CHANNEL_AMBIENT, false );

	if ( attacker && attacker->IsType( idActor::Type ) ) {
		gameLocal.AlertAI( ( idActor * )attacker );
	}

	// activate targets
	ActivateTargets( attacker );

	RemoveAttachments();
	RemoveProjectile();
	StopMove( MOVE_STATUS_DONE );

	ClearEnemy();
	AI_DEAD	= true;
	if ( (!gameLocal.isMultiplayer || (gameLocal.isServer && gameLocal.gameType==GAME_COOP && KeepsCorpse() &&
	     !spawnArgs.GetBool("boss"))) && gameLocal.world && !retailDeath && !cinematic && !num_cinematics )
		gameLocal.world->RememberRemains(*this);

	// make monster nonsolid
	physicsObj.SetContents( 0 );
	physicsObj.GetClipModel()->Unlink();

	Unbind();

	// Only a lethal, direct player shot on a standing light enemy can
	// initiate an ordinary slide. Do not steal a launch or a scripted death.
	trace_t backdrop;
	bool slide=false, buckshot=false;
	if ( !gameLocal.isMultiplayer && !retailDeath && attacker && attacker->IsType(idPlayer::Type) &&
	     inflictor && inflictor->IsType(idProjectile::Type) && !gameLocal.inCinematic && !cinematic &&
	     !num_cinematics && !af.IsActive() && physicsObj.OnGround() && !spawnArgs.GetBool("boss") &&
	     !spawnArgs.GetBool("big_monster") && !spawnArgs.FindKey("reprisal_seat_start") &&
	     !spawnArgs.GetInt("reprisal_crawl_stage") && !spawnArgs.GetInt("remake_sever_mask") &&
	     (physicsObj.GetOrigin()-attacker->GetPhysics()->GetOrigin()).LengthSqr()<Square(1100.f) ) {
		const char *script=spawnArgs.GetString("scriptobject");
		const bool light=!idStr::Icmp(script,"monster_zombie") || !idStr::Icmp(script,"monster_demon_imp") ||
			!idStr::Icmpn(GetEntityDefName(),"monster_zsec_",13);
		const char *shotName=inflictor->GetEntityDefName();
		buckshot=!idStr::Icmpn(shotName,"projectile_bullet_shotgun",25);
		if ( !spawnArgs.GetBool("reprisal_ally") && IsCampaignSMGGuard() && !staggered && !spawnArgs.GetBool("reprisal_bench_target") &&
		     !spawnArgs.FindKey("reprisal_frag_start") && !spawnArgs.GetBool("reprisal_range_disarmed") &&
		     !idStr::Icmpn(shotName,"projectile_bullet",17) &&
		     (spawnArgs.GetBool("reprisal_retort") || ((entityNumber*37+gameLocal.time/70)%5==0 &&
		      idStr::Icmp(GetDamageGroup(location),"head") && (attacker->GetPhysics()->GetOrigin()-physicsObj.GetOrigin())*viewAxis[0]>80)) ) {
			spawnArgs.SetInt("reprisal_fall_volley",gameLocal.time);
			spawnArgs.SetVector("reprisal_fall_dir",viewAxis[0]);
			spawnArgs.SetInt("reprisal_fall_round",0);
		}
		if ( light && (!idStr::Icmpn(shotName,"projectile_bullet",17) || !idStr::Icmp(shotName,"projectile_chaingunbullet")) ) {
			slide=FindBackdrop(dir,backdrop,false,buckshot)==BACK_WALL;
			if ( slide ) {
				const idVec3 n=backdrop.c.normal;
				// Don't pull a passing actor sideways onto a distant surface.
				if ( !buckshot && viewAxis[0]*n<.25f && (backdrop.endpos-physicsObj.GetOrigin()).ToVec2().LengthSqr()>Square(29.f) ) slide=false;
				if ( slide ) spawnArgs.SetFloat("reprisal_slide_skew",dir*idVec3(-n.y,n.x,0));
			}
		}
	}
	if ( StartRagdoll() ) {
		if ( gameLocal.world && !retailDeath ) gameLocal.world->FollowBody(*this,true,attacker);
		if ( !gameLocal.isMultiplayer && !retailDeath && inflictor && inflictor->IsType( idProjectile::Type ) ) {
			const idProjectile &shot = *static_cast<const idProjectile *>( inflictor );
			shot.TipKilledRagdoll( *GetAFPhysics(), dir );
			if (airborneImp) {
				// Pass the roll to the articulated body once. No animation
				// or forced motion after death, including near a wall.
				idPhysics_AF &rag=*GetAFPhysics();
				const idVec3 center=rag.GetAbsBounds().GetCenter();
				const idVec3 spin=viewAxis[0]*(rollSide*6.4f);
				for(int j=0;j<rag.GetNumClipModels();++j) {
					idVec3 tangent=spin.Cross(rag.GetOrigin(j)-center);
					tangent.Truncate(165.f);
					rag.SetLinearVelocity(rag.GetLinearVelocity(j)+tangent,j);
					rag.SetAngularVelocity(rag.GetAngularVelocity(j)+spin,j);
				}
				if(g_debugDamage.GetBool()) gameLocal.Printf("Airborne ragdoll %s roll %.1f\n",GetName(),rollSide);
			}
			corpseGore::TipThermalLimb( *this, shot, dir, location );
			if ( slide ) {
				if ( buckshot ) spawnArgs.SetBool("reprisal_slide_pellet",true);
				BackdropFall(BACK_WALL,backdrop,false);
				if ( !spawnArgs.FindKey("reprisal_slide_start") ) spawnArgs.Delete("reprisal_slide_pellet");
				spawnArgs.Delete("reprisal_slide_skew");
			}
		}
		if(skid && !retailDeath && skidDir.LengthSqr()>.8f) {
            // A single initial impulse shared by all AF links. Never force a
            // translation through a wall or overwrite later contact friction.
            idPhysics_AF &rag=*GetAFPhysics();
            const float speed=176.f+149.f*RushEase(skidAge/226.f);
            const float mid=rag.GetAbsBounds().GetCenter().z;
            for(int j=0;j<rag.GetNumClipModels();++j) {
                const float arm=idMath::ClampFloat(-1,1,(rag.GetOrigin(j).z-mid)/28.f);
                rag.SetLinearVelocity(skidDir*(speed+arm*37.f)+idVec3(0,0,-29.f-17.f*arm)+rag.GetLinearVelocity(j)*.09f,j);
            }
            if(gameLocal.world) gameLocal.world->FollowBody(*this,true,attacker);
            if(g_debugDamage.GetBool()) gameLocal.Printf("Pinky skid %.0f units/s\n",speed);
        }
        // Death is registered before the final projectile/axe wound is
		// resolved. Defer the voice one tick so it cannot start headless.
		if ( !gameLocal.isMultiplayer && !retailDeath && g_bloodEffects.GetBool() )
			PostEventMS(&EV_AI_DeathVoice,16);
		else StartSound( "snd_death", SND_CHANNEL_VOICE, 0, false, NULL );
	}

	if ( staggered ) {
		spawnArgs.Delete("reprisal_pin_actor");
		spawnArgs.Delete("reprisal_daze_kind");
		spawnArgs.Delete("reprisal_setup_hit");
		spawnArgs.Delete("reprisal_setup_low");
		spawnArgs.Delete("reprisal_daze_start");
		spawnArgs.Delete("reprisal_daze_end");
		animator.Clear(ANIMCHANNEL_ALL,gameLocal.time,0);
	}
	if ( spawnArgs.GetInt( "reprisal_crawl_stage" ) ) {
		spawnArgs.Delete( "reprisal_crawl_stage" );
		spawnArgs.Delete( "reprisal_crawl_grounded" );
		spawnArgs.Delete( "reprisal_crawl_contact" );
	}

	if ( spawnArgs.GetString( "model_death", "", &modelDeath ) ) {
		// lost soul is only case that does not use a ragdoll and has a model_death so get the death sound in here
		StartSound( "snd_death", SND_CHANNEL_VOICE, 0, false, NULL ); //now in coop this is handled clientside
		renderEntity.shaderParms[ SHADERPARM_TIMEOFFSET ] = -MS2SEC( gameLocal.time );
		SetModel( modelDeath );
		physicsObj.SetLinearVelocity( vec3_zero );
		physicsObj.PutToRest();
		physicsObj.DisableImpact();
	}

	restartParticles = false;

	state = GetScriptFunction( "state_Killed" );
	SetState( state );
	SetWaitState( "" );

	const idKeyValue *kv = spawnArgs.MatchPrefix( "def_drops", NULL );
	while( kv ) {
		idDict args;

		args.Set( "classname", kv->GetValue() );
		args.Set( "origin", physicsObj.GetOrigin().ToString() );
		gameLocal.SpawnEntityDef( args );
		kv = spawnArgs.MatchPrefix( "def_drops", kv );
	}

	// Count a hostile monster's first death, including player-owned splash and Soul Cube kills.
	if ( (!gameLocal.isMultiplayer || (gameLocal.isServer && gameLocal.gameType==GAME_COOP)) && attacker && attacker->IsType( idPlayer::Type ) &&
			!idStr::Icmpn( GetEntityDefName(), "monster_", 8 ) ) {
		idPlayer *killer = static_cast<idPlayer *>( attacker );
		if ( team != killer->team && !spawnArgs.GetBool("reprisal_resurrected") ) {
			killer->CreditMedStationKill();
		}
	}

	if ( ( attacker && attacker->IsType( idPlayer::Type ) ) && ( inflictor && !inflictor->IsType( idSoulCubeMissile::Type ) ) ) {
		static_cast< idPlayer* >( attacker )->AddAIKill();
	}
}

/***********************************************************************

	Targeting/Combat

***********************************************************************/

/*
=====================
idAI::PlayCinematic
=====================
*/
void idAI::PlayCinematic( void ) {
	const char *animname;

	if ( current_cinematic >= num_cinematics ) {
		if ( g_debugCinematic.GetBool() ) {
			gameLocal.Printf( "%d: '%s' stop\n", gameLocal.framenum, GetName() );
		}
		if ( !spawnArgs.GetBool( "cinematic_no_hide" ) ) {
			Hide();
		}
		current_cinematic = 0;

		if (!gameLocal.mpGame.IsGametypeCoopBased() || gameLocal.isServer) {
			if (gameLocal.mpGame.IsGametypeCoopBased()) {
				ActivateTargets(gameLocal.GetCoopPlayer());
			}
			else {
				ActivateTargets(gameLocal.GetLocalPlayer());
			}
		}

		fl.neverDormant = false;
		return;
	}

	Show();
	current_cinematic++;

	allowJointMod = false;
	allowEyeFocus = false;

	spawnArgs.GetString( va( "anim%d", current_cinematic ), NULL, &animname );
	if ( !animname ) {
		gameLocal.Warning( "missing 'anim%d' key on %s", current_cinematic, name.c_str() );
		return;
	}

	if ( g_debugCinematic.GetBool() ) {
		gameLocal.Printf( "%d: '%s' start '%s'\n", gameLocal.framenum, GetName(), animname );
	}

	headAnim.animBlendFrames = 0;
	headAnim.lastAnimBlendFrames = 0;
	headAnim.BecomeIdle();

	legsAnim.animBlendFrames = 0;
	legsAnim.lastAnimBlendFrames = 0;
	legsAnim.BecomeIdle();

	torsoAnim.animBlendFrames = 0;
	torsoAnim.lastAnimBlendFrames = 0;
	ProcessEvent( &AI_PlayAnim, ANIMCHANNEL_TORSO, animname );

	// make sure our model gets updated
	animator.ForceUpdate();

	// update the anim bounds
	UpdateAnimation();
	UpdateVisuals();
	Present();

	if ( head.GetEntity() ) {
		// since the body anim was updated, we need to run physics to update the position of the head
		RunPhysics();

		// make sure our model gets updated
		head.GetEntity()->GetAnimator()->ForceUpdate();

		// update the anim bounds
		head.GetEntity()->UpdateAnimation();
		head.GetEntity()->UpdateVisuals();
		head.GetEntity()->Present();
	}

	fl.neverDormant = true;
}

void idAI::Event_DeathVoice() {
	if ( health<=0 && !IsHidden() && !corpseGore::HeadMissing(this) )
		StartSound("snd_death",SND_CHANNEL_VOICE,0,false,NULL);
	else if ( g_debugDamage.GetBool() ) gameLocal.Printf("No death voice %s\n",GetName());
}

/*
=====================
idAI::Activate

Notifies the script that a monster has been activated by a trigger or flashlight
=====================
*/
void idAI::Activate( idEntity *activator ) {
	idPlayer *player;
	if ( !gameLocal.isMultiplayer && gameLocal.world ) {
		if ( spawnArgs.FindKey("rp_wait_for_gate") ) spawnArgs.Delete("rp_wait_for_gate");
		if ( spawnArgs.GetBool("rp_disposal_call") && !gameLocal.world->spawnArgs.FindKey("rp_disposal_at") )
			gameLocal.world->spawnArgs.SetInt("rp_disposal_at",gameLocal.time+260);
		if ( spawnArgs.FindKey("rp_disposal_role") && !spawnArgs.GetBool("rp_disposal_seen") ) {
			// Suppress the old lift trigger and its delayed second signal.
			if ( !spawnArgs.GetBool("rp_disposal_release") || !IsHidden() ) return;
			Event_SetAngles(idAngles(0,spawnArgs.GetFloat("angle","270"),0));
		}
	}
	// Keep the table scene asleep if a roaming actor bumps the sleeper
	// or a light crosses the infirmary wall before the entrance opens.
	if ( !gameLocal.isMultiplayer && name=="marscity2_zombie_morgue_1" && !AI_ACTIVATED ) {
		idEntity *door=gameLocal.FindEntity("mal_func_door_89");
		if ( door && !door->spawnArgs.GetBool("reprisal_morgue_entered") &&
		     gameLocal.FindEntity("trigger_relay_147") ) return;
	}
	if ( spawnArgs.GetBool( "reprisal_vent_wait" ) ) {
		spawnArgs.SetBool( "reprisal_vent_requested", true );
		return;
	}

	if ( AI_DEAD ) {
		return;
	}

	// Scripted reveals can run without switching to a camera first.
	if ( IsHidden() && !gameLocal.isMultiplayer && !spawnArgs.GetBool("reprisal_ally") )
		ClearEscortStage(this);
	// make sure he's not dormant
	dormantStart = 0;

	if ( num_cinematics ) {
		PlayCinematic();
	} else {
		AI_ACTIVATED = true;
		if ( !activator || !activator->IsType( idPlayer::Type ) ) {
			if (gameLocal.mpGame.IsGametypeCoopBased()) {
				player = GetClosestPlayer();
			} else {
				player = gameLocal.GetLocalPlayer();
			}
		} else {
			player = static_cast<idPlayer *>( activator );
		}

		if ( ReactionTo( player ) & ATTACK_ON_ACTIVATE ) {
			SetEnemy( player );
		}

		// update the script in cinematics so that entities don't start anims or show themselves a frame late.
		if ( cinematic ) {
			UpdateAIScript();

			// make sure our model gets updated
			animator.ForceUpdate();

			// update the anim bounds
			UpdateAnimation();
			UpdateVisuals();
			Present();

			if ( head.GetEntity() ) {
				// since the body anim was updated, we need to run physics to update the position of the head
				RunPhysics();

				// make sure our model gets updated
				head.GetEntity()->GetAnimator()->ForceUpdate();

				// update the anim bounds
				head.GetEntity()->UpdateAnimation();
				head.GetEntity()->UpdateVisuals();
				head.GetEntity()->Present();
			}
		}
	}
}

static const char *const podIntegrityKeys[] = { "remake_launcher_left_hp", "remake_launcher_right_hp" };
static const char *const podWarningKeys[] = { "remake_launcher_left_warning", "remake_launcher_right_warning" };
static const int launcherHealth = 42;

void idAI::InitRevenantLaunchers() {
	if ( gameLocal.isMultiplayer || idStr::Icmp( spawnArgs.GetString("scriptobject"), "monster_demon_revenant" ) ) return;
	podJoint[0] = animator.GetJointHandle( "l_gun" );
	podJoint[1] = animator.GetJointHandle( "r_gun" );
	hasLaunchers = podJoint[0] != INVALID_JOINT && podJoint[1] != INVALID_JOINT;
	if ( !hasLaunchers ) return;
	int mask = 0;
	for ( int i = 0; i < 2; ++i ) {
		podMuzzle[i] = animator.GetJointHandle( i ? "Rmissile" : "Lmissile" );
		podHP[i] = spawnArgs.FindKey( podIntegrityKeys[i] ) ? idMath::ClampInt( 0, launcherHealth, spawnArgs.GetInt(podIntegrityKeys[i]) ) : launcherHealth;
		if ( !podHP[i] ) mask |= 1 << i;
		podWarning[i] = spawnArgs.GetInt( podWarningKeys[i] );
		renderEntity.shaderParms[9+i] = podHP[i] && podWarning[i] > gameLocal.time ? 1.0f : 0.0f;
	}
	renderEntity.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] = mask | spawnArgs.GetInt( "remake_sever_mask" );
	if ( mask == 3 ) animPrefix = "disarmed";
	UpdateVisuals();
}

int idAI::LauncherSide( const char *jointname ) const {
	if ( !hasLaunchers || !jointname ) return -1;
	if ( !idStr::Icmp( jointname, "Lmissile" ) ) return 0;
	return !idStr::Icmp( jointname, "Rmissile" ) ? 1 : -1;
}

void idAI::SetLauncherWarning( int side, int deadline ) {
	podWarning[side] = deadline;
	if ( deadline ) spawnArgs.SetInt( podWarningKeys[side], deadline );
	else spawnArgs.Delete( podWarningKeys[side] );
	renderEntity.shaderParms[9+side] = deadline > gameLocal.time ? 1.0f : 0.0f;
	UpdateVisuals();
}

#include "Mechanisms.inl"

// Combat responses. All deadlines use simulation time and are stored with
// the actor. This layer never supplies damage in place of a weapon event.
namespace {
enum weakDrill { WEAK_EYE=1, WEAK_JAW, WEAK_ARM_R, WEAK_ARM_L, WEAK_BARREL, WEAK_PODS };
bool DemonPoint(idAI &a, bool eye, idVec3 &p) {
	idMat3 axis;
	const jointHandle_t j=a.GetAnimator()->GetJointHandle(eye?"Head":"Chin");
	if ( j==INVALID_JOINT || !a.GetJointWorldTransform(j,gameLocal.time,p,axis) ) return false;
	p+=eye?idVec3(-7.625f,37.161f,-6.574f)*axis:a.GetRenderEntity()->axis[0]*2.f+idVec3(0,0,6);
	return true;
}
}

void idAI::DemonImpact(const trace_t &impact,const idVec3 &dir,int lost) {
	if ( gameLocal.isMultiplayer || lost<=0 || health<=0 || gameLocal.inCinematic || cinematic || num_cinematics ||
	     spawnArgs.FindKey("reprisal_daze_kind") || spawnArgs.FindKey("reprisal_sensory_loss") ) return;
	const char *script=spawnArgs.GetString("scriptobject");
	const bool eye=!idStr::Icmp(script,"monster_flying_cacodemon");
	if ( !eye && idStr::Icmp(script,"monster_demon_pinky") ) return;
	idVec3 p;
	if ( !DemonPoint(*this,eye,p) || dir*viewAxis[0]>(eye?-.26f:.16f) ) return;
	const idVec3 off=p-impact.c.point;
	const float depth=off*dir;
	const bool material=eye && impact.c.material && idStr::FindText(impact.c.material->GetName(),"cacoeye",false)>=0;
	const jointHandle_t jaw=animator.GetJointHandle("Jaw");
	const jointHandle_t joint=CLIPMODEL_ID_TO_JOINT_HANDLE(impact.c.id);
	if ( !material && (eye || joint==INVALID_JOINT || (joint!=jaw && joint!=animator.GetJointHandle("Chin"))) &&
	     (depth< -16 || depth>26 || (off-dir*depth).LengthSqr()>Square(eye?9.f:11.f)) ) return;
	const int total=lost+spawnArgs.GetInt("reprisal_face_loss");
	spawnArgs.SetInt("reprisal_face_loss",total);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Weak point %s %d\n",GetName(),total);
	if ( total>=(eye?24:38) ) DemonResponse(eye?WEAK_EYE:WEAK_JAW,p,dir);
}

void idAI::DemonResponse(int kind,const idVec3 &where,const idVec3 &dir) {
	if ( health<=0 || gameLocal.isMultiplayer || IsHidden() || gameLocal.inCinematic || num_cinematics ) return;
	const int now=gameLocal.time;
	if ( kind==WEAK_EYE || kind==WEAK_JAW ) {
		if ( spawnArgs.FindKey("reprisal_sensory_loss") ) return;
		spawnArgs.SetInt("reprisal_sensory_loss",kind);
		corpseGore::FinisherTrauma(*this,kind==WEAK_EYE?GLORY_EYE:GLORY_PINKY,where,dir);
		if ( gameLocal.world && g_bloodEffects.GetBool() ) {
			gameLocal.world->SprayBlood(this,where,-dir,idWorldspawn::HEAVY_SPRAY);
			gameLocal.world->QueueGoreCue(where,idWorldspawn::GORE_SHATTER);
		}
		if ( kind==WEAK_EYE ) {
			RemoveProjectile();
			physicsObj.SetLinearVelocity(physicsObj.GetLinearVelocity()*.33f+dir*56.f+idVec3(0,0,24));
		}
	} else if ( kind==WEAK_ARM_R || kind==WEAK_ARM_L ) {
		spawnArgs.SetInt("reprisal_imp_hand",kind==WEAK_ARM_R?-1:1);
		spawnArgs.Delete("reprisal_imp_followup");
		RemoveProjectile();
		impThrowInterrupted=false;
	}
	if ( kind==WEAK_PODS ) spawnArgs.SetBool("reprisal_revenant_rage",true);
	spawnArgs.SetInt("reprisal_trauma_pose",kind);
	spawnArgs.SetInt("reprisal_trauma_start",now);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Demon response %s type %d\n",GetName(),kind);
	if ( spawnArgs.FindKey("reprisal_daze_kind") || AttackInterrupted() || kickImpactUntil ) return;
	PlayCombatCue( "snd_pain", true );
	if ( kind==WEAK_PODS ) {
		StartCombatReaction("sight",585);
	} else if ( kind!=WEAK_EYE ) {
		StartCombatReaction(kind==WEAK_ARM_L?"pain_left_arm":kind==WEAK_ARM_R?"pain_right_arm":
		                    kind==WEAK_BARREL?"pain_chest":"pain_head",kind==WEAK_BARREL?682:525);
	}
}

// A range demonstration uses the normal cut, socket and weapon controllers.
// Delay until the actor has a valid animated pose and is visible in the lane.
bool idAI::DemoWeakSpot(int mode) {
	if ( !spawnArgs.GetInt("reprisal_test_desk") || !spawnArgs.GetBool("reprisal_response_trial") ||
	     health<=0 || IsHidden() || !gameLocal.FindEntity("range_trauma_console") ) return false;
	const idVec3 dir=-viewAxis[0];
	if ( mode<=WEAK_JAW ) {
		idVec3 p;
		if ( !DemonPoint(*this,mode==WEAK_EYE,p) ) return false;
		trace_t hit={}; hit.c.id=0; hit.c.point=p;
		DemonImpact(hit,dir,52);
		return spawnArgs.GetInt("reprisal_sensory_loss")==mode;
	}
	if ( mode==WEAK_ARM_L || mode==WEAK_ARM_R || mode==WEAK_BARREL ) {
		const int bit=mode==WEAK_ARM_L?2:mode==WEAK_ARM_R?4:1<<16;
		corpseGore::WoundLivingLimb(*this,bit,160,dir,"damage_shotgun");
		return (spawnArgs.GetInt("remake_sever_mask")&bit)!=0;
	}
	if ( mode==WEAK_PODS && hasLaunchers ) {
		const int side=AvailablePod();
		if ( side<0 ) return true;
		trace_t hit={}; idMat3 axis;
		hit.c.id=JOINT_HANDLE_TO_CLIPMODEL_ID(podJoint[side]);
		if ( !GetJointWorldTransform(podJoint[side],gameLocal.time,hit.c.point,axis) ) return false;
		HitLauncher(gameLocal.GetLocalPlayer(),hit,dir,"damage_bullet_pistol",200.f);
		return BothLaunchersGone();
	}
	return false;
}

void idAI::StumbleFlight(idVec3 &vel) {
	if ( health<=0 || gameLocal.inCinematic || num_cinematics || spawnArgs.FindKey("reprisal_daze_kind") ) return;
	const float t=(gameLocal.time-spawnArgs.GetInt("reprisal_trauma_start"))*.001f;
	const float sway=idMath::Sin(3.35f*t)+.48f*idMath::Sin(6.26f*t);
	const idVec3 wobble=viewAxis[1]*(sway*100.f)+idVec3(0,0,54.f*idMath::Cos(4.65f*t));
	// Seek still supplies navigation and obstacle avoidance. Sweep the
	// same collision hull ahead of the additional lateral impulse.
	const idVec3 from=physicsObj.GetOrigin();
	trace_t tr;
	gameLocal.clip.TraceBounds(tr,from,from+wobble*.22f,physicsObj.GetBounds(),MASK_MONSTERSOLID,this);
	vel+=wobble*(MS2SEC(gameLocal.msec)*4.8f*tr.fraction);
	vel.Truncate(162.f);
}

// Called on staggered frames after the normal visibility and FOV checks.
// No new traces or target selection. Never speed up an attack animation.
void idAI::UpdateInitiative() {
	idPlayer *p=gameLocal.GetLocalPlayer();
	const int now=gameLocal.time;
	if ( !p || enemy.GetEntity()!=p || health<=0 || p->health<=0 || p->fl.notarget ||
	     p->objectiveSystemOpen || p->GetInfluenceLevel() || gameLocal.inCinematic || cinematic ||
	     team==p->team || IsHidden() || GetBindMaster() || AI_PAIN || kickImpactUntil ||
	     !state || state!=idealState || !strstr(state->Name(),"state_Combat") || AttackInterrupted() ||
	     spawnArgs.GetBool("boss") || !idStr::Icmpn(GetEntityDefName(),"monster_boss_",13) ||
	     spawnArgs.FindKey("reprisal_boss_label") || spawnArgs.GetBool("reprisal_boss_engaged") ||
	     spawnArgs.GetBool("reprisal_ally") || spawnArgs.GetBool("reprisal_lab_wait") ||
	     spawnArgs.GetBool("reprisal_impact_dummy") || spawnArgs.GetBool("reprisal_bench_target") ||
	     spawnArgs.FindKey("reprisal_pair_peer") || spawnArgs.GetInt("reprisal_cover_role") ||
	     spawnArgs.GetInt("reprisal_crawl_stage") || spawnArgs.FindKey("reprisal_daze_kind") ||
	     spawnArgs.GetBool("reprisal_range_disarmed") || spawnArgs.FindKey("reprisal_seat_start") ) {
		if ( spawnArgs.FindKey("reprisal_pressure_from") ) spawnArgs.Delete("reprisal_pressure_from");
		return;
	}
	const int tier=CampaignSkill::Tier(g_skill.GetInteger());
	const int since=spawnArgs.GetInt("reprisal_pressure_from","-1");
	if ( since<0 ) {
		spawnArgs.SetInt("reprisal_pressure_from",now);
		return;
	}
	// Respect the first sighting, the close-range dodge window and the
	// attack script's own recovery. Only one extra opening per group.
	if ( now-since<420-25*tier || now<p->spawnArgs.GetInt("reprisal_initiative_next") ||
	     now<spawnArgs.GetInt("reprisal_initiative_until") || now-lastAttackTime<380 ||
	     (p->GetPhysics()->GetOrigin()-physicsObj.GetOrigin()).LengthSqr()<Square(112.f) ) return;
	float *gate=reinterpret_cast<float*>(scriptObject.GetVariable("nextAttack",ev_float));
	if ( !gate ) return;
	const float wait=*gate-MS2SEC(now);
	if ( wait<.72f || wait>4.5f ) return;
	const float lead=Min(.19f+.025f*tier,wait*(.08f+.014f*tier));
	*gate-=lead;
	spawnArgs.SetInt("reprisal_initiative_until",now+SEC2MS(wait)+1);
	p->spawnArgs.SetInt("reprisal_initiative_next",now+420-30*tier);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Combat initiative %s %d ms at %d\n",GetName(),int(SEC2MS(lead)),now);
}

#include "CloseQuarters.inl"
#include "FieldTactics.inl"

void idAI::UpdateCombatTactics() {
	idPlayer *p=gameLocal.GetLocalPlayer();
	const int now=gameLocal.time;
	if ( !p || health<=0 || gameLocal.isMultiplayer || gameLocal.inCinematic || cinematic || num_cinematics ||
	     !AI_ENEMY_VISIBLE || enemy.GetEntity()!=p || p->health<=0 || p->fl.notarget || p->objectiveSystemOpen ||
	     p->GetInfluenceLevel() || IsHidden() || AttackInterrupted() || kickImpactUntil ||
	     spawnArgs.FindKey("reprisal_pair_peer") || spawnArgs.GetInt("reprisal_cover_role") ||
	     spawnArgs.GetInt("reprisal_crawl_stage") || spawnArgs.FindKey("reprisal_daze_kind") ||
	     spawnArgs.FindKey("reprisal_seat_start") || spawnArgs.GetBool("reprisal_impact_dummy") ||
	     spawnArgs.GetBool("reprisal_range_disarmed") || spawnArgs.GetBool("reprisal_ally") ||
	     spawnArgs.GetBool("reprisal_bench_target") || GetBindMaster() || !state ||
	     !strstr(state->Name(),"state_Combat") || state!=idealState || !physicsObj.OnGround() ) return;
	const char *script=spawnArgs.GetString("scriptobject");
	const bool imp=!idStr::Icmp(script,"monster_demon_imp");
	const bool z=!idStr::Icmp(script,"monster_zombie");
	const bool gun=!idStr::Icmpn(GetEntityDefName(),"monster_zsec_",13);
	const bool ram=spawnArgs.GetInt("reprisal_sensory_loss")==WEAK_JAW;
	const bool rage=spawnArgs.GetBool("reprisal_revenant_rage");
	if ( !imp && !z && !gun && !ram && !rage ) return;
	const idVec3 from=physicsObj.GetOrigin(),to=p->GetPhysics()->GetOrigin()-from;
	const float r=to.LengthSqr();
	if ( imp && !spawnArgs.GetBool("reprisal_bad_leg") && r>Square(158.f) && r<Square(610.f) &&
	     now>=spawnArgs.GetInt("reprisal_cast_ready") && !spawnArgs.GetInt("remake_sever_mask") ) {
		const idAnimBlend *attack=animator.CurrentAnim(ANIMCHANNEL_TORSO);
		const int age=now-attack->GetStartTime();
		if ( attack->AnimNum() && age>=0 && age<162 && !idStr::Icmp(attack->AnimName(),"range_attack") && idMath::Fabs(to.z)<86.f ) {
			spawnArgs.SetInt("reprisal_cast_ready",now+4200);
			const int hand=((entityNumber+now/181)&1)?1:-1;
			for ( int i=0;i<2;++i ) {
				const idVec3 shift=viewAxis[1]*((i?-hand:hand)*51.f);
				trace_t tr;
				gameLocal.clip.TraceBounds(tr,from+idVec3(0,0,1),from+shift+idVec3(0,0,1),physicsObj.GetBounds(),MASK_MONSTERSOLID,this);
				if ( tr.fraction<1 ) continue;
				bool safe=true;
				for ( int k=1;k<=3;++k ) {
					const idVec3 pad=from+shift*(k/3.f);
					gameLocal.clip.TracePoint(tr,pad+idVec3(0,0,6),pad-idVec3(0,0,10),MASK_MONSTERSOLID,this);
					if ( tr.fraction>=1 || tr.c.normal.z<.85f || tr.c.entityNum!=ENTITYNUM_WORLD ) safe=false;
				}
				if ( !safe ) continue;
				gameLocal.clip.TracePoint(tr,GetEyePosition()+shift,p->GetEyePosition(),MASK_SHOT_BOUNDINGBOX,this);
				if ( tr.fraction<1 && tr.c.entityNum!=p->entityNumber ) continue;
				spawnArgs.SetInt("reprisal_cast_slide",now);
				spawnArgs.SetInt("reprisal_cast_side",i?-hand:hand);
				spawnArgs.SetVector("reprisal_cast_delta",shift);
				if ( g_debugDamage.GetBool() ) gameLocal.Printf("Casting sidestep %s\n",GetName());
				break;
			}
		}
	}
	if ( rage ) {
		idAnimBlend *swipe=animator.CurrentAnim(ANIMCHANNEL_TORSO);
		if ( swipe->AnimNum() && swipe->GetPlaybackRate()==1.f && strstr(swipe->AnimName(),"melee_attack") )
			swipe->SetPlaybackRate(now,1.20f);
	}
	if ( now<spawnArgs.GetInt("reprisal_tactic_next") ) return;
	spawnArgs.SetInt("reprisal_tactic_next",now+164);
	if ( r>Square(760.f) || idMath::Fabs(to.z)>126.f ) return;
	const bool reload=p->ExposedReload() && r<Square(510.f) && now>=spawnArgs.GetInt("reprisal_reload_again");
	if ( reload ) {
		spawnArgs.SetInt("reprisal_reload_again",now+3510);
		spawnArgs.SetInt("reprisal_open_until",now+960);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Visible reload %s\n",GetName());
	}
	if ( z && !spawnArgs.GetInt("remake_sever_mask") && r>Square(98.f) && r<Square(415.f) &&
	     !spawnArgs.GetBool("reprisal_rush_checked") ) {
		spawnArgs.SetBool("reprisal_rush_checked",true);
		// Fold the serial and slot together: enemies spawned in succession
		// shouldn't all cross the threshold together.
		const unsigned int mix=unsigned(gameLocal.GetSpawnId(this))*2654435761u;
		if ( reload || spawnArgs.GetBool("reprisal_lab_rush") || (mix>>24)<87 ) {
			spawnArgs.SetInt("reprisal_rush_ms",now);
			StartSound("snd_sight",SND_CHANNEL_VOICE,0,false,NULL);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Zombie rush %s\n",GetName());
		}
	}
	// The nearer partner closes the distance. The rear partner still
	// needs the stock attack checks, a clear ballistic lane and a wind-up.
	bool cover=false;
	if ( imp && r>Square(203.f) && now>=spawnArgs.GetInt("reprisal_pair_check") ) {
		spawnArgs.SetInt("reprisal_pair_check",now+760+entityNumber%101);
		// Enemy membership already tracks actors targeting this player.
		// Avoid scanning projectiles and props, and stop on the first
		// obstruction: the firing lane is the same for every candidate.
		for ( idActor *e=p->enemyList.Next();e;e=e->enemyNode.Next() ) {
			if ( e==this || !e->IsType(idAI::Type) || e->health<=0 || e->IsHidden() || e->fl.isDormant ) continue;
			idAI *other=static_cast<idAI*>(e);
			if ( other->GetEnemy()!=p || other->team!=team || !other->AI_ENEMY_VISIBLE || !other->CanTakeLimbWound() ||
			     other->AttackInterrupted() || other->spawnArgs.GetInt("reprisal_crawl_stage") ||
			     other->spawnArgs.GetBool("reprisal_impact_dummy") || other->spawnArgs.FindKey("reprisal_daze_kind") ) continue;
			const char *kind=other->spawnArgs.GetString("scriptobject");
			if ( idStr::Icmp(kind,"monster_zombie") && idStr::Icmp(kind,"monster_demon_pinky") &&
			     idStr::Icmp(kind,"monster_demon_imp") && !other->BothLaunchersGone() ) continue;
			const idVec3 gap=other->GetPhysics()->GetOrigin()-p->GetPhysics()->GetOrigin();
			if ( gap.LengthSqr()>=r*.6f || gap.LengthSqr()>Square(340.f) || gap.LengthSqr()<Square(78.f) ) continue;
			trace_t lane;
			gameLocal.clip.TracePoint(lane,GetEyePosition(),p->GetEyePosition(),MASK_SHOT_BOUNDINGBOX,this);
			if ( lane.fraction<1 && lane.c.entityNum!=p->entityNumber ) break;
			other->spawnArgs.SetInt("reprisal_close_until",now+1100);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Covering melee %s for %s\n",GetName(),other->GetName());
			cover=true;
			break;
		}
	}
	if ( (reload || cover) && (imp || gun) && now-lastAttackTime>840 && now>spawnArgs.GetInt("reprisal_accel_ready") ) {
		float *gate=reinterpret_cast<float*>(scriptObject.GetVariable("nextAttack",ev_float));
		if ( gate && *gate>MS2SEC(now) ) *gate=MS2SEC(now);
		spawnArgs.SetInt("reprisal_accel_ready",now+2250);
		if ( cover && g_debugDamage.GetBool() ) gameLocal.Printf("Coordinated throw %s\n",GetName());
	}
	if ( !gun && (rage || ram || reload || now<spawnArgs.GetInt("reprisal_close_until")) &&
	     r>Square(82.f) && move.moveCommand==MOVE_FACE_ENEMY && !AI_PAIN && allowMove && !attack.Length() &&
	     !projectile.GetEntity() && !spawnArgs.GetBool("reprisal_bad_leg") ) MoveToEnemy();
}

void idAI::CombatStride(idVec3 &delta) {
	const int now=gameLocal.time;
	if ( health<=0 || gameLocal.inCinematic || num_cinematics || cinematic || move.moveType!=MOVETYPE_ANIM ) return;
	const int t=now-spawnArgs.GetInt("reprisal_cast_slide","-800");
	if ( t>=0 && t<=625 && !AttackInterrupted() && physicsObj.OnGround() && !kickImpactUntil &&
	     !idStr::Icmp(animator.CurrentAnim(ANIMCHANNEL_TORSO)->AnimName(),"range_attack") ) {
		auto ease=[](int ms){const float f=idMath::ClampFloat(0,1,(ms-45)/502.f);return f*f*(3-2*f);};
		delta+=spawnArgs.GetVector("reprisal_cast_delta")*(ease(t)-ease(t-gameLocal.msec));
	}
	if ( t>725 && spawnArgs.FindKey("reprisal_cast_slide") ) {
		spawnArgs.Delete("reprisal_cast_slide");
		spawnArgs.Delete("reprisal_cast_side");
		spawnArgs.Delete("reprisal_cast_delta");
	}
	if ( spawnArgs.FindKey("reprisal_rush_ms") && now-spawnArgs.GetInt("reprisal_rush_ms")>=2750 ) spawnArgs.Delete("reprisal_rush_ms");
	if ( spawnArgs.FindKey("reprisal_open_until") && now>=spawnArgs.GetInt("reprisal_open_until") ) spawnArgs.Delete("reprisal_open_until");
	if ( spawnArgs.FindKey("reprisal_close_until") && now>=spawnArgs.GetInt("reprisal_close_until") ) spawnArgs.Delete("reprisal_close_until");
	if ( !spawnArgs.FindKey("reprisal_rush_ms") && !spawnArgs.FindKey("reprisal_open_until") &&
	     !spawnArgs.FindKey("reprisal_close_until") && !spawnArgs.FindKey("reprisal_sensory_loss") &&
	     !spawnArgs.FindKey("rp_brawler") && !spawnArgs.FindKey("reprisal_revenant_rage") && !spawnArgs.FindKey("reprisal_stride") &&
	     !spawnArgs.FindKey("reprisal_pressure_from") && now>=quarters.rage ) return;
	idAnimBlend *legs=animator.CurrentAnim(ANIMCHANNEL_LEGS);
	if ( !legs->AnimNum() ) legs=animator.CurrentAnim(ANIMCHANNEL_ALL);
	const char *name=legs->AnimName();
	const bool moving=legs->AnimNum() && (strstr(name,"walk") || strstr(name,"run"));
	const int elapsed=now-spawnArgs.GetInt("reprisal_rush_ms","-5000");
	float rate=1.f;
	if ( moving && !AttackInterrupted() && !kickImpactUntil && AI_ENEMY_VISIBLE && !AI_PAIN && physicsObj.OnGround() &&
	     !spawnArgs.FindKey("reprisal_backstepping") && !spawnArgs.GetBool("reprisal_range_disarmed") && !spawnArgs.GetInt("reprisal_crawl_stage") ) {
		if ( now<quarters.rage && !spawnArgs.GetBool("reprisal_bad_leg") && !spawnArgs.FindKey("reprisal_injury_limp") )
			rate=1.f+.29f*idMath::ClampFloat(0,1,Min((quarters.rage-now)/495.f,1.f-(quarters.rage-now-2600.f)/360.f));
		else if(spawnArgs.GetBool("rp_brawler")) rate=1.36f;
		else if ( spawnArgs.GetBool("reprisal_revenant_rage") ) rate=1.44f;
		else if ( spawnArgs.GetInt("reprisal_sensory_loss")==WEAK_JAW ) rate=1.28f;
		else if ( elapsed>=0 && elapsed<2750 && !spawnArgs.FindKey("reprisal_injury_limp") )
			rate=1.f+1.18f*Min(1.f,Min(elapsed/259.f,(2750-elapsed)/406.f));
		else if ( now<spawnArgs.GetInt("reprisal_open_until") || now<spawnArgs.GetInt("reprisal_close_until") ) rate=1.25f;
		else if ( move.moveCommand==MOVE_TO_ENEMY && AI_ENEMY_IN_FOV && allowMove && !attack.Length() &&
		          !projectile.GetEntity() && !spawnArgs.GetBool("reprisal_bad_leg") &&
		          !spawnArgs.FindKey("reprisal_injury_limp") && !strstr(name,"attack") &&
		          spawnArgs.FindKey("reprisal_pressure_from") && now-spawnArgs.GetInt("reprisal_pressure_from")>350 &&
		          (lastVisibleEnemyPos-physicsObj.GetOrigin()).LengthSqr()>Square(108.f) )
			rate=1.045f+.011f*CampaignSkill::Tier(g_skill.GetInteger());
	}
	const bool owned=legs->AnimNum() && spawnArgs.GetInt("reprisal_stride")==legs->AnimNum();
	if ( (owned || (rate>1 && legs->GetPlaybackRate()==1.f)) && legs->GetPlaybackRate()>0 &&
	     idMath::Fabs(legs->GetPlaybackRate()-rate)>.009f ) {
		legs->SetPlaybackRate(now,rate);
		if ( rate==1 ) spawnArgs.Delete("reprisal_stride");
		else spawnArgs.SetInt("reprisal_stride",legs->AnimNum());
	}
}



bool idAI::HitLauncher( idPlayer *shooter, const trace_t &hit, const idVec3 &dir, const char *damageName, float scale ) {
	if ( !hasLaunchers || health <= 0 || !fl.takedamage || !*damageName || gameLocal.inCinematic || num_cinematics ) return false;
	jointHandle_t joint = CLIPMODEL_ID_TO_JOINT_HANDLE( hit.c.id );
	if ( hit.c.id >= 0 && modelDefHandle >= 0 ) {
		modelTrace_t surface;
		if ( gameRenderWorld->ModelTrace( surface, modelDefHandle, hit.c.point-dir*12.0f, hit.c.point+dir*16.0f, 0 ) )
			joint = static_cast<jointHandle_t>(surface.jointNumber);
	}
	int side = -1;
	for ( int i = 0; i < 2; ++i ) if ( joint == podJoint[i] || joint == podMuzzle[i] ) side = i;
	if ( side < 0 || !podHP[side] ) return false;
	const idDict *damage = gameLocal.FindEntityDefDict( damageName, false );
	const int points = damage ? int( damage->GetInt("damage") * scale ) : 0;
	if ( points <= 0 ) return false;
	const bool interrupted = podWarning[side] > gameLocal.time;
	// A live round cooks off in this tube only. Commit the missing bit before
	// any damage callbacks, so the next pellet cannot detonate it again.
	podHP[side] = interrupted ? 0 : Max( 0, podHP[side] - points );
	spawnArgs.SetInt( podIntegrityKeys[side], podHP[side] );
	if ( interrupted ) SetLauncherWarning( side, -1 );
	if ( !GetEnemy() ) SetEnemy( shooter );
	const char *impactKey = side ? "remake_right_pod_impact" : "remake_left_pod_impact";
	if ( !interrupted && (!podHP[side] || gameLocal.time - spawnArgs.GetInt(impactKey, "-100") >= 60) ) {
		spawnArgs.SetInt( impactKey, gameLocal.time );
		const idMat3 axis = dir.ToMat3();
		idEntityFx::StartFx( "fx/remake_launcher_hit", &hit.c.point, &axis, NULL, false );
		StartSoundShader( declManager->FindSound( podHP[side] ? "remake_launcher_hit" : "remake_launcher_break" ), SND_CHANNEL_ITEM, 0, false, NULL );
	}
	if ( g_debugDamage.GetBool() )
		gameLocal.Printf( "Revenant %s %s launcher hp %d%s\n", GetName(), side ? "right" : "left", podHP[side], interrupted ? " interrupted" : "" );
	if ( !podHP[side] ) {
		// Reserve the last broken shell for one improvised club swing.
        if (BothLaunchersGone() && health>0 && !cinematic && !num_cinematics) spawnArgs.SetInt("rp_scrap",side+1);
        else corpseGore::DropLauncher( this, 1 << side, dir );
		renderEntity.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] = (!podHP[0] ? 1 : 0) | (!podHP[1] ? 2 : 0);
		UpdateVisuals();
		Present();
		BreakMechanism( side, hit.c.point, shooter, interrupted );
		if ( health > 0 && BothLaunchersGone() && !spawnArgs.FindKey("reprisal_daze_kind") ) {
			animPrefix = "disarmed";
			allowMove = true;
			allowPain = true;
			SetWaitState( "" );
			SetAnimState( ANIMCHANNEL_TORSO, "Torso_Idle", 2 );
			SetAnimState( ANIMCHANNEL_LEGS, "Legs_Idle", 2 );
			SetState( "state_Combat" );
			MoveToEnemy();
			DemonResponse(WEAK_PODS,hit.c.point,dir);
		}
	}
	return true;
}

// Commit the actor and reserve its hull before emitting a positional warning.
void idAI::BeginReservePortal( bool rush ) {
	Hide();
	physicsObj.SetContents( CONTENTS_MONSTERCLIP | CONTENTS_PLAYERCLIP );
	physicsObj.GetClipModel()->Link( gameLocal.clip );
	reservePortalUntil = gameLocal.time + 1600;
	spawnArgs.SetInt( "reprisal_reserve_emerge", reservePortalUntil );
	if ( rush ) spawnArgs.SetBool( "reprisal_reserve_rush", true );
	BecomeActive( TH_THINK );
	// In the lab, give the player time to turn away from the touchscreen.
	if ( spawnArgs.GetBool("reprisal_impact_pending") ) return;
	const idVec3 origin = physicsObj.GetOrigin();
	idEntityFx::StartFx( spawnArgs.GetString( "fx_teleport1", "fx/teleporter1" ), &origin, &mat3_identity, this, false );
}

void idAI::ActivateSpawn( idEntity *activator, bool rush ) {
	Activate( activator );
	if ( ritePalm!=INVALID_JOINT && spawnArgs.GetBool("reprisal_field_rite") && activator &&
	     activator->IsType(idPlayer::Type) && spawnArgs.GetInt("reprisal_test_desk") ) {
		// In the practice lane, do not queue an attack before starting the rite.
		SetEnemy(static_cast<idActor *>(activator));
		SetState("state_Combat");
		SetWaitState("");
		StopMove(MOVE_STATUS_DONE);
	}
	// Start the authored torso and leg states before the first visible frame.
	UpdateAIScript();
	if ( !rush || !activator || !spawnArgs.GetBool( "remake_horde_reinforcement" ) ) return;
	allowMove = true;
	Event_SetMoveType( MOVETYPE_ANIM );
	idScriptFloat missile, leap;
	missile.LinkTo( scriptObject, "nextAttack" );
	leap.LinkTo( scriptObject, "nextLeap" );
	const float approachUntil = MS2SEC( gameLocal.time ) + 5.0f;
	missile = approachUntil;
	leap = approachUntil;
	SetState( "state_Combat" );
}

/*
=====================
idAI::EnemyDead
=====================
*/
void idAI::EnemyDead( void ) {
	ClearEnemy();
	AI_ENEMY_DEAD = true;
}

// RC2 saved both the old spawn arguments and the character script's
// can_talk flag. Leave an existing conversation or path command intact.
void idAI::RestoreMarinePost( const idDict &profile, const idVec3 *post, float yaw ) {
	if ( gameLocal.isMultiplayer || health <= 0 ) return;
	// Existing saves keep their talk progression but need the current voice set.
	for ( const idKeyValue *kv = profile.MatchPrefix( "snd_talk" ); kv; kv = profile.MatchPrefix( "snd_talk", kv ) ) {
		spawnArgs.Set( kv->GetKey(), kv->GetValue() );
	}
	if ( profile.FindKey( "post_briefing_primary" ) ) {
		const idEntity *mission = gameLocal.FindEntity( "item_objectivecomplete_2" );
		if ( gameLocal.world->spawnArgs.GetBool( "rp_kelly_briefed" ) || ( mission && mission->spawnArgs.GetBool( "objEnabled" ) ) ) {
			// Don't direct the player back to HQ after receiving orders.
			spawnArgs.Set( "snd_talk_primary", profile.GetString( "post_briefing_primary" ) );
			spawnArgs.Set( "snd_talk_secondary", profile.GetString( "post_briefing_secondary" ) );
			spawnArgs.Set( "snd_talk_secondary2", profile.GetString( "post_briefing_primary" ) );
		}
	}
	if ( !spawnArgs.GetBool( "talks" ) ) {
		spawnArgs.Set( "npc_name", profile.GetString( "npc_name" ) );
		for ( const idKeyValue *kv = profile.MatchPrefix( "talk" ); kv; kv = profile.MatchPrefix( "talk", kv ) ) {
			spawnArgs.Set( kv->GetKey(), kv->GetValue() );
		}
		int *enabled = reinterpret_cast<int *>( scriptObject.GetVariable( "can_talk", ev_boolean ) );
		if ( enabled ) *enabled = 1;
		talk_state = TALK_OK;
	}
	if ( post ) {
		// The caller checked the space. Don't use Teleport, which kills
		// other entities touching the destination during a restore.
		spawnArgs.SetVector( "origin", *post );
		spawnArgs.SetFloat( "angle", yaw );
		current_yaw = ideal_yaw = idMath::AngleNormalize180( yaw );
		turnVel = 0.0f;
		viewAxis = idAngles( 0, current_yaw, 0 ).ToMat3();
		GetPhysics()->SetLinearVelocity( vec3_origin );
		SetOrigin( *post );
		UpdateVisuals();
	}
}

/*
=====================
idAI::TalkTo
=====================
*/
void idAI::TalkTo( idActor *actor ) {
	if(spawnArgs.GetInt("rp_escort")==1 && spawnArgs.GetBool("reprisal_ally")) {
		if(actor && actor==gameLocal.GetLocalPlayer() && GetTalkState()==TALK_OK)
			Escort::Answer(*this,*static_cast<idPlayer*>(actor));
		return;
	}
	if ( talk_state != TALK_OK ) {
		return;
	}

	talkTarget = actor;
	if ( actor ) {
		AI_TALK = true;
	} else {
		AI_TALK = false;
	}
}

/*
=====================
idAI::GetEnemy
=====================
*/
idActor	*idAI::GetEnemy( void ) const {
	return enemy.GetEntity();
}

/*
=====================
idAI::GetTalkState
=====================
*/
talkState_t idAI::GetTalkState( void ) const {
	if ( spawnArgs.FindKey("rp_bleed_until") ) return TALK_NEVER;
	if ( ( talk_state != TALK_NEVER ) && AI_DEAD ) {
		return TALK_DEAD;
	}
	if ( IsHidden() ) {
		return TALK_NEVER;
	}
	// Saves from the first rescue build stored TALK_BUSY on the pistol guard.
	if(spawnArgs.GetInt("rp_escort")==1 && spawnArgs.GetBool("reprisal_ally"))
		return health<=0 ? TALK_DEAD : (gameLocal.time<spawnArgs.GetInt("rp_reply_due") ? TALK_BUSY : TALK_OK);
	return talk_state;
}

/*
=====================
idAI::TouchedByFlashlight
=====================
*/
void idAI::TouchedByFlashlight( idActor *flashlight_owner ) {
	if ( wakeOnFlashlight ) {
		Activate( flashlight_owner );
	}
}

/*
=====================
idAI::ClearEnemy
=====================
*/
void idAI::ClearEnemy( void ) {
	if ( move.moveCommand == MOVE_TO_ENEMY ) {
		StopMove( MOVE_STATUS_DEST_NOT_FOUND );
	}

	enemyNode.Remove();
	enemy				= NULL;
	AI_ENEMY_IN_FOV		= false;
	AI_ENEMY_VISIBLE	= false;
	AI_ENEMY_DEAD		= true;

	SetChatSound();
	thereWasEnemy = false; //for coop
}

/*
=====================
idAI::EnemyPositionValid
=====================
*/
bool idAI::EnemyPositionValid( void ) const {
	trace_t	tr;
	idVec3	muzzle;
	idMat3	axis;

	if ( !enemy.GetEntity() ) {
		return false;
	}

	if ( AI_ENEMY_VISIBLE ) {
		return true;
	}

	gameLocal.clip.TracePoint( tr, GetEyePosition(), lastVisibleEnemyPos + lastVisibleEnemyEyeOffset, MASK_OPAQUE, this );
	if ( tr.fraction < 1.0f ) {
		// can't see the area yet, so don't know if he's there or not
		return true;
	}

	return false;
}

/*
=====================
idAI::SetEnemyPosition
=====================
*/
void idAI::SetEnemyPosition( const idVec3 *floor, bool grounded, int floorArea, bool floorReachable ) {
	idActor		*enemyEnt = enemy.GetEntity();
	int			enemyAreaNum;
	int			lastVisibleReachableEnemyAreaNum;
	aasPath_t	path;
	idVec3		pos;
	bool		onGround;

	if ( !enemyEnt ) {
		return;
	}

	lastVisibleReachableEnemyPos = lastReachableEnemyPos;
	lastVisibleEnemyEyeOffset = enemyEnt->EyeOffset();
	lastVisibleEnemyPos = enemyEnt->GetPhysics()->GetOrigin();
	if ( floor ) {
		pos=*floor;
		onGround=grounded;
	} else if ( move.moveType == MOVETYPE_FLY ) {
		pos = lastVisibleEnemyPos;
		onGround = true;
	} else {
		onGround = enemyEnt->GetFloorPos( 64.0f, pos );
		if ( enemyEnt->OnLadder() ) {
			onGround = false;
		}
	}

	if ( !onGround ) {
		if ( move.moveCommand == MOVE_TO_ENEMY ) {
			AI_DEST_UNREACHABLE = true;
		}
		return;
	}

	// when we don't have an AAS, we can't tell if an enemy is reachable or not,
	// so just assume that he is.
	if ( !aas ) {
		lastVisibleReachableEnemyPos = lastVisibleEnemyPos;
		if ( move.moveCommand == MOVE_TO_ENEMY ) {
			AI_DEST_UNREACHABLE = false;
		}
		enemyAreaNum = 0;
	} else {
		lastVisibleReachableEnemyAreaNum = move.toAreaNum;
		// UpdateEnemyPosition has already walked the same AAS route on
		// most combat ticks. Reuse only within this call and only if both
		// targets coincide (lifts, ledges and jumps may have a different Z).
		const bool same=floor && *floor==lastVisibleEnemyPos && floorArea!=0;
		enemyAreaNum = same ? floorArea : PointReachableAreaNum( lastVisibleEnemyPos, 1.0f );
		if ( !enemyAreaNum ) {
			enemyAreaNum = PointReachableAreaNum( lastReachableEnemyPos, 1.0f );
			pos = lastReachableEnemyPos;
		}
		if ( !enemyAreaNum ) {
			if ( move.moveCommand == MOVE_TO_ENEMY ) {
				AI_DEST_UNREACHABLE = true;
			}
		} else {
			const idVec3 &org = physicsObj.GetOrigin();
			if ( same ? floorReachable : PathToGoal( path, PointReachableAreaNum(org), org, enemyAreaNum, pos ) ) {
				lastVisibleReachableEnemyPos = pos;
				lastVisibleReachableEnemyAreaNum = enemyAreaNum;
				if ( move.moveCommand == MOVE_TO_ENEMY ) {
					AI_DEST_UNREACHABLE = false;
				}
			} else if ( move.moveCommand == MOVE_TO_ENEMY ) {
				AI_DEST_UNREACHABLE = true;
			}
		}
	}

	if ( move.moveCommand == MOVE_TO_ENEMY ) {
		if ( !aas ) {
			// keep the move destination up to date for wandering
			move.moveDest = lastVisibleReachableEnemyPos;
		} else if ( enemyAreaNum ) {
			move.toAreaNum = lastVisibleReachableEnemyAreaNum;
			move.moveDest = lastVisibleReachableEnemyPos;
		}

		if ( move.moveType == MOVETYPE_FLY ) {
			predictedPath_t path;
			idVec3 end = move.moveDest;
			end.z += enemyEnt->EyeOffset().z + fly_offset;
			idAI::PredictPath( this, aas, move.moveDest, end - move.moveDest, 1000, 1000, SE_BLOCKED, path );
			move.moveDest = path.endPos;
			move.toAreaNum = PointReachableAreaNum( move.moveDest, 1.0f );
		}
	}
}

/*
=====================
idAI::UpdateEnemyPosition
=====================
*/
void idAI::UpdateEnemyPosition( void ) {
	idActor *enemyEnt = enemy.GetEntity();
	int             enemyAreaNum=0;
	bool            floorReachable=false;
	int				areaNum;
	aasPath_t		path;
	idVec3			enemyPos;
	bool			onGround;

	if ( !enemyEnt ) {
		return;
	}

	const idVec3 &org = physicsObj.GetOrigin();

	// Skip only redundant floor, path and visibility queries. Keep normal
	// script ticks, sound alerts, combat animation timing and physics.
	if ( !gameLocal.isMultiplayer && move.moveType==MOVETYPE_ANIM && enemyEnt->IsType(idPlayer::Type) &&
	     !AI_ENEMY_VISIBLE && !AI_PAIN && !AI_DAMAGE && !AI_ACTIVATED && !cinematic && !num_cinematics &&
	     !attack.Length() && !projectile.GetEntity() && !spawnArgs.GetBool("boss") &&
	     !spawnArgs.GetBool("big_monster") && !spawnArgs.FindKey("reprisal_boss_label") &&
	     !spawnArgs.FindKey("reprisal_field_step") && enemyEnt!=gameLocal.GetAlertEntity() &&
	     (org-enemyEnt->GetPhysics()->GetOrigin()).LengthSqr()>Square(1420.f) && !gameLocal.InPlayerPVS(this) ) {
		if ( gameLocal.time<quarters.refresh && quarters.refresh-gameLocal.time<=195 ) return;
		quarters.refresh=gameLocal.time+83+(entityNumber%5)*13+GorePressure()*15;
	} else quarters.refresh=0;

	if ( move.moveType == MOVETYPE_FLY ) {
		enemyPos = enemyEnt->GetPhysics()->GetOrigin();
		onGround = true;
	} else {
		onGround = enemyEnt->GetFloorPos( 64.0f, enemyPos );
		if ( enemyEnt->OnLadder() ) {
			onGround = false;
		}
	}

	if ( onGround ) {
		// when we don't have an AAS, we can't tell if an enemy is reachable or not,
		// so just assume that he is.
		if ( !aas ) {
			enemyAreaNum = 0;
			lastReachableEnemyPos = enemyPos;
		} else {
			enemyAreaNum = PointReachableAreaNum( enemyPos, 1.0f );
			if ( enemyAreaNum ) {
				areaNum = PointReachableAreaNum( org );
				if ( PathToGoal( path, areaNum, org, enemyAreaNum, enemyPos ) ) {
					if ( move.moveType==MOVETYPE_ANIM && !gameLocal.isMultiplayer ) {
						routeFrame=gameLocal.framenum;
						routeArea=areaNum; routeGoalArea=enemyAreaNum;
						routeStart=org; routeEnd=enemyPos; routeSeek=path.moveGoal;
					}
					lastReachableEnemyPos = enemyPos;
					floorReachable=true;
				}
			}
		}
	}

	AI_ENEMY_IN_FOV		= false;
	AI_ENEMY_VISIBLE	= false;

	if ( CanSee( enemyEnt, false ) ) {
		AI_ENEMY_VISIBLE = true;
		if ( CheckFOV( enemyEnt->GetPhysics()->GetOrigin() ) ) {
			AI_ENEMY_IN_FOV = true;
		}

		SetEnemyPosition(&enemyPos,onGround,enemyAreaNum,floorReachable);
	} else {
		// check if we heard any sounds in the last frame
		if ( enemyEnt == gameLocal.GetAlertEntity() ) {
			float dist = ( enemyEnt->GetPhysics()->GetOrigin() - org ).LengthSqr();
			if ( dist < Square( AI_HEARING_RANGE ) ) {
				SetEnemyPosition(&enemyPos,onGround,enemyAreaNum,floorReachable);
			}
		}
	}

	if ( !gameLocal.isMultiplayer ) {
		if ( !AI_ENEMY_IN_FOV || !AI_ENEMY_VISIBLE ) {
			if ( spawnArgs.FindKey("reprisal_pressure_from") ) spawnArgs.Delete("reprisal_pressure_from");
		} else if ( ((gameLocal.framenum+entityNumber*3)&7)==0 ) {
			UpdateInitiative();
		}
	}
	if ( ai_debugMove.GetBool() ) {
		gameRenderWorld->DebugBounds( colorLtGrey, enemyEnt->GetPhysics()->GetBounds(), lastReachableEnemyPos, gameLocal.msec );
		gameRenderWorld->DebugBounds( colorWhite, enemyEnt->GetPhysics()->GetBounds(), lastVisibleReachableEnemyPos, gameLocal.msec );
	}
}

/*
=====================
idAI::SetEnemy
=====================
*/
void idAI::SetEnemy( idActor *newEnemy ) {
	int enemyAreaNum;

	if ( AI_DEAD ) {
		ClearEnemy();
		return;
	}

	AI_ENEMY_DEAD = false;
	if ( !newEnemy ) {
		ClearEnemy();
	} else if ( enemy.GetEntity() != newEnemy ) {
		enemy = newEnemy;
		enemyNode.AddToEnd( newEnemy->enemyList );
		if ( newEnemy->health <= 0 ) {
			EnemyDead();
			return;
		}
		// One local surge per major demon on first contact. The encounter
		// cooldown prevents a whole wave from repeatedly flashing the HUD.
		if ( !gameLocal.isMultiplayer && !gameLocal.inCinematic && !g_skipFX.GetBool() &&
		     !cinematic && !IsHidden() && newEnemy==gameLocal.GetLocalPlayer() &&
		     !spawnArgs.GetBool("rp_arrival") && newEnemy->IsType(idPlayer::Type) ) {
			const char *type=GetEntityDefName();
			const bool major=spawnArgs.GetBool("boss") || !idStr::Icmpn(type,"monster_boss_",13) ||
				idStr::FindText(type,"hellknight",false)>=0 || idStr::FindText(type,"mancubus",false)>=0 ||
				idStr::FindText(type,"baron",false)>=0 || idStr::FindText(type,"archvile",false)>=0;
			if ( major ) {
				spawnArgs.SetBool("rp_arrival",true);
				if ( gameLocal.time>newEnemy->spawnArgs.GetInt("rp_arrival_cooldown") &&
				     (GetPhysics()->GetOrigin()-newEnemy->GetPhysics()->GetOrigin()).LengthSqr()<Square(768.f) &&
				     gameLocal.InPlayerPVS(this) && cvarSystem->GetCVarInteger("g_ballisticFX")>0 ) {
					newEnemy->spawnArgs.SetInt("rp_surge_hud_end",gameLocal.time+295);
					// Briefly dim nearby world lights, leaving their scripted colour and state intact.
					if ( GorePressure()==0 && gameLocal.world && gameLocal.time>gameLocal.world->spawnArgs.GetInt("rp_arrival_light") ) {
						gameLocal.world->spawnArgs.SetInt("rp_arrival_light",gameLocal.time+21000);
						idLight::DemonPresence(GetPhysics()->GetOrigin());
					}
					newEnemy->spawnArgs.SetInt("rp_arrival_cooldown",gameLocal.time+16500);
					if ( g_debugDamage.GetBool() ) gameLocal.Printf("HUD surge %s at %d\n",type,gameLocal.time);
				}
			}
		}
		// let the monster know where the enemy is
		newEnemy->GetAASLocation( aas, lastReachableEnemyPos, enemyAreaNum );
		SetEnemyPosition();
		SetChatSound();

		lastReachableEnemyPos = lastVisibleEnemyPos;
		lastVisibleReachableEnemyPos = lastReachableEnemyPos;
		enemyAreaNum = PointReachableAreaNum( lastReachableEnemyPos, 1.0f );
		if ( aas && enemyAreaNum ) {
			aas->PushPointIntoAreaNum( enemyAreaNum, lastReachableEnemyPos );
			lastVisibleReachableEnemyPos = lastReachableEnemyPos;
		}
	}
}

/*
============
idAI::FirstVisiblePointOnPath
============
*/
idVec3 idAI::FirstVisiblePointOnPath( const idVec3 origin, const idVec3 &target, int travelFlags ) const {
	int i, areaNum, targetAreaNum, curAreaNum, travelTime;
	idVec3 curOrigin;
	idReachability *reach;

	if ( !aas ) {
		return origin;
	}

	areaNum = PointReachableAreaNum( origin );
	targetAreaNum = PointReachableAreaNum( target );

	if ( !areaNum || !targetAreaNum ) {
		return origin;
	}

	if ( ( areaNum == targetAreaNum ) || PointVisible( origin ) ) {
		return origin;
	}

	curAreaNum = areaNum;
	curOrigin = origin;

	for( i = 0; i < 10; i++ ) {

		if ( !aas->RouteToGoalArea( curAreaNum, curOrigin, targetAreaNum, travelFlags, travelTime, &reach ) ) {
			break;
		}

		if ( !reach ) {
			return target;
		}

		curAreaNum = reach->toAreaNum;
		curOrigin = reach->end;

		if ( PointVisible( curOrigin ) ) {
			return curOrigin;
		}
	}

	return origin;
}

/*
===================
idAI::CalculateAttackOffsets

calculate joint positions on attack frames so we can do proper "can hit" tests
===================
*/
void idAI::CalculateAttackOffsets( void ) {
	const idDeclModelDef	*modelDef;
	int						num;
	int						i;
	int						frame;
	const frameCommand_t	*command;
	idMat3					axis;
	const idAnim			*anim;
	jointHandle_t			joint;

	modelDef = animator.ModelDef();
	if ( !modelDef ) {
		return;
	}
	num = modelDef->NumAnims();

	// needs to be off while getting the offsets so that we account for the distance the monster moves in the attack anim
	animator.RemoveOriginOffset( false );

	// anim number 0 is reserved for non-existant anims.  to avoid off by one issues, just allocate an extra spot for
	// launch offsets so that anim number can be used without subtracting 1.
	missileLaunchOffset.SetGranularity( 1 );
	missileLaunchOffset.SetNum( num + 1 );
	missileLaunchOffset[ 0 ].Zero();

	for( i = 1; i <= num; i++ ) {
		missileLaunchOffset[ i ].Zero();
		anim = modelDef->GetAnim( i );
		if ( anim ) {
			frame = anim->FindFrameForFrameCommand( FC_LAUNCHMISSILE, &command );
			if ( frame >= 0 ) {
				joint = animator.GetJointHandle( command->string->c_str() );
				if ( joint == INVALID_JOINT ) {
					gameLocal.Error( "Invalid joint '%s' on 'launch_missile' frame command on frame %d of model '%s'", command->string->c_str(), frame, modelDef->GetName() );
				}
				GetJointTransformForAnim( joint, i, FRAME2MS( frame ), missileLaunchOffset[ i ], axis );
			}
		}
	}

	animator.RemoveOriginOffset( true );
}

/*
=====================
idAI::CreateProjectileClipModel
=====================
*/
void idAI::CreateProjectileClipModel( void ) const {
	if ( projectileClipModel == NULL ) {
		idBounds projectileBounds( vec3_origin );
		projectileBounds.ExpandSelf( projectileRadius );
		projectileClipModel	= new idClipModel( idTraceModel( projectileBounds ) );
	}
}

/*
=====================
idAI::GetAimDir
=====================
*/
bool idAI::GetAimDir( const idVec3 &firePos, idEntity *aimAtEnt, const idEntity *ignore, idVec3 &aimDir ) const {
	idVec3	targetPos1;
	idVec3	targetPos2;
	idVec3	delta;
	float	max_height;
	float	speed_multiplier;
	bool	result;

	speed_multiplier = 1.0f;

	// if no aimAtEnt or projectile set
	if ( !aimAtEnt || !projectileDef ) {
		aimDir = viewAxis[ 0 ] * physicsObj.GetGravityAxis();
		return false;
	}

	if ( projectileClipModel == NULL ) {
		CreateProjectileClipModel();
	}

	if ( aimAtEnt == enemy.GetEntity() && !gameLocal.isClient ) {
		static_cast<idActor *>( aimAtEnt )->GetAIAimTargets( lastVisibleEnemyPos, targetPos1, targetPos2 );
	} else if ( aimAtEnt->IsType( idActor::Type ) ) {
		static_cast<idActor *>( aimAtEnt )->GetAIAimTargets( aimAtEnt->GetPhysics()->GetOrigin(), targetPos1, targetPos2 );
	} else {
		targetPos1 = aimAtEnt->GetPhysics()->GetAbsBounds().GetCenter();
		targetPos2 = targetPos1;
	}

	// The range pane is transparent to sight, solid to actual bullets. The
	// same aim and spread are used, and crates or squadmates still stop fire.
	if ( aimAtEnt && aimAtEnt->IsType(idPlayer::Type) && spawnArgs.GetBool("reprisal_glass_drill") ) {
		trace_t check;
		gameLocal.clip.TracePoint(check,firePos,targetPos1,MASK_SHOT_BOUNDINGBOX,ignore);
		if ( check.fraction==1 || check.c.entityNum==aimAtEnt->entityNumber ) {
			aimDir=targetPos1-firePos;
			return aimDir.Normalize()>.01f;
		}
	}
	// try aiming for chest
	delta = firePos - targetPos1;
	max_height = delta.LengthFast() * projectile_height_to_distance_ratio;
	result = PredictTrajectory( firePos, targetPos1, projectileSpeed*speed_multiplier, projectileGravity, projectileClipModel, MASK_SHOT_RENDERMODEL, max_height, ignore, aimAtEnt, ai_debugTrajectory.GetBool() ? 1000 : 0, aimDir );
	if ( result || !aimAtEnt->IsType( idActor::Type ) ) {
		return result;
	}

	// try aiming for head
	delta = firePos - targetPos2;
	max_height = delta.LengthFast() * projectile_height_to_distance_ratio;
	result = PredictTrajectory( firePos, targetPos2, projectileSpeed*speed_multiplier, projectileGravity, projectileClipModel, MASK_SHOT_RENDERMODEL, max_height, ignore, aimAtEnt, ai_debugTrajectory.GetBool() ? 1000 : 0, aimDir );

	return result;
}

// Only geometry on the far side of the victim qualifies. Never use a
// door, another character or movable furniture as a fixed support.
#include "FinishGeometry.inl"
#include "FinishReactions.inl"

idAI::backdrop_t idAI::FindBackdrop( idVec3 direction, trace_t &face, bool props, bool pellet ) const {
	direction.z=0;
	if ( direction.Normalize()<.1f || physicsObj.GetGravityNormal().z>-.99f ) return OPEN_SPACE;
	if ( props ) {
		const backdrop_t detail=FindFinishSupport(*this,direction,face);
		if ( detail!=OPEN_SPACE ) return detail;
	}
	const idVec3 foot=physicsObj.GetOrigin(), side(-direction.y,direction.x,0);
	const float reach=props ? 35.f : pellet ? 87.f : 52.f;
	auto probe=[&](trace_t &hit, float z, float across) {
		const idVec3 start=foot+idVec3(0,0,z)+side*across;
		gameLocal.clip.TracePoint(hit,start,start+direction*reach,MASK_SHOT_BOUNDINGBOX,this);
		return hit.fraction<1;
	};
	trace_t t;
	bool tall=probe(face,49,0);
	// A centre trace can hit the thin SIDE of an intact shard. In that case
	// search the immediate neighbourhood for a face on that very same pane.
	// A solid object blocking the centre always wins.
	auto paneHit=[](const trace_t &r) {
		idEntity *e=gameLocal.entities[r.c.entityNum];
		return e && e->IsType(idBrittleFracture::Type);
	};
	auto upright=[&](const trace_t &r) {
		return r.c.normal*direction<=-.82f && idMath::Fabs(r.c.normal.z)<=.17f && r.fraction*reach>=7;
	};
	if ( props && (!tall || (paneHit(face) && !upright(face))) ) {
		const int centre=tall?face.c.entityNum:-1;
		tall=false;
		static const float sample[][2]={{50,1.3f},{48,-1.7f},{51,-.65f},{47,.8f},{49,2.1f}};
		for ( const auto &p : sample ) {
			if ( !probe(t,p[0],p[1]) || !paneHit(t) || !upright(t) ||
			     (centre>=0 && t.c.entityNum!=centre) ) continue;
			face=t;
			tall=true;
			break;
		}
	}
	if ( !tall ) {
		if ( !props ) return OPEN_SPACE;
		static const float rails[]={37,33,41,29};
		for ( float z:rails ) if ( probe(face,z,0) ) break;
		if ( face.fraction>=1 ) return OPEN_SPACE;
	}
	const idVec3 normal=face.c.normal;
	if ( normal*direction>-.82f || idMath::Fabs(normal.z)>.17f || face.fraction*reach<7 ) return OPEN_SPACE;
	idEntity *e=gameLocal.entities[face.c.entityNum];
	if ( !e ) return OPEN_SPACE;
	const bool pane=e->IsType(idBrittleFracture::Type);
	if ( pane ) {
		if ( !tall || !props || !static_cast<idBrittleFracture*>(e)->IsBreakableGlass() ) return OPEN_SPACE;
	} else if ( e!=gameLocal.world && (!e->IsType(idStaticEntity::Type) || e->GetBindMaster() || e->IsHidden()) ) return OPEN_SPACE;
	auto same=[&](float z,float across) {
		return probe(t,z,across) && t.c.entityNum==face.c.entityNum && t.c.normal*normal>.96f &&
			idMath::Fabs((t.endpos-face.endpos)*normal)<2.f;
	};
	if ( tall ) {
		// A fracture is a set of small convex shards. A ray exactly on a
		// seam can miss, so verify a second point on that same pane.
		if ( pane ) {
			for ( float sign : {-1.f,1.f} ) {
				if ( !same(54,7*sign) && !same(51,9*sign) && !same(47,6.5f*sign) &&
				     !same(50,8.5f*sign) && !same(56,10*sign) ) return OPEN_SPACE;
			}
			return EnclosedPane(*this,face) ? BACK_CASE : BACK_PANE;
		}
		if ( !same(54,7) || !same(54,-7) ) return OPEN_SPACE;
		if ( !same(26,0) || !same(61,0) ) return OPEN_SPACE;
		return BACK_WALL;
	}
	// A rail must be narrow, shoulder-wide and clear above and beyond.
	// This also rejects a desk, waist-high box or a solid half wall.
	const float z=face.endpos.z-foot.z;
	if ( !same(z,-9) || !same(z,9) || probe(t,z-11,0) || probe(t,z+9,0) ) return OPEN_SPACE;
	const idVec3 beyond=face.endpos-normal*17.f;
	gameLocal.clip.TracePoint(t,beyond+idVec3(0,0,14),beyond-idVec3(0,0,16),MASK_MONSTERSOLID,this);
	if ( t.fraction<1 ) return OPEN_SPACE;
	const idVec3 from=foot+idVec3(0,0,56);
	gameLocal.clip.TraceBounds(t,from,beyond+idVec3(0,0,20),idBounds(vec3_origin).Expand(6),MASK_MONSTERSOLID,this);
	return t.fraction>=1 ? BACK_RAIL : OPEN_SPACE;
}

// Start from the pose captured by StartRagdoll. Only impart velocities:
// the AF remains in charge of contact, support, carried momentum and falls.
void idAI::BackdropFall( backdrop_t kind, const trace_t &face, bool finisher ) {
	if ( kind==OPEN_SPACE || health>0 || !af.IsActive() || IsHidden() || !KeepsCorpse() ||
	     !gameLocal.world || renderEntity.burnedParts & MODEL_BURN_TORSO ) return;
	idPhysics_AF *body=af.GetPhysics();
	const jointHandle_t spine=animator.GetJointHandle("chest");
	if ( spine==INVALID_JOINT ) return;
	const int chest=BodyForClipModelId(JOINT_HANDLE_TO_CLIPMODEL_ID(spine));
	if ( chest<0 || chest>=body->GetNumBodies() ) return;
	const idVec3 p=body->GetOrigin(chest), n=face.c.normal;
	const bool shotgun=kind==BACK_WALL && !finisher && spawnArgs.GetBool("reprisal_slide_pellet");
	const bool steps=kind==BACK_STAIRS;
	const bool top=kind==BACK_TABLE || kind==BACK_CRATE;
	if ( idMath::Fabs(p.z-face.endpos.z)>(steps?82:top?47:kind==BACK_RAIL?31:24) ||
	     (p-face.endpos).LengthSqr()>Square(shotgun ? 96.f : steps?94.f:65.f) ) return;
	const idVec3 up(0,0,1);
	const bool rail=kind==BACK_RAIL;
	const float runup=idMath::ClampFloat(0,1,((p-face.endpos)*n-20.f)/32.f);
	const float speed=rail?185.f:kind==BACK_PANE?220.f:finisher?167.f:shotgun?302.f:118.f+108.f*runup;
	for ( int i=0;i<body->GetNumBodies();++i ) {
		if ( !body->GetContents(i) ) continue;
		const float height=body->GetOrigin(i).z-p.z;
		const float weight=idMath::ClampFloat(.06f,1.08f,1.f+height/42.f);
		const idVec3 v=body->GetLinearVelocity(i);
		// Transfer force from the shoulders through the hips. Lower legs
		// remain free to catch the lip or a tread on the way down.
		if ( kind>=BACK_CASE ) {
			const float upper=idMath::ClampFloat(0,1,(height+31.f)/32.f);
			const float horizontal=steps ? 120+102*upper : kind==BACK_CORNER ? 64+124*upper :
				kind==BACK_CASE ? 42+185*upper : kind==BACK_TABLE ? -18+201*upper : 20+189*upper;
			const float vertical=steps ? 55-77*upper : kind==BACK_CORNER ? -62*upper :
				kind==BACK_CASE ? 31*upper : kind==BACK_TABLE ? 32+46*upper : 97+37*upper;
			idVec3 tangent(-n.y,n.x,0);
			const float spin=kind==BACK_CORNER ? 52.f : steps ? -35.f : top ? 22.f : 0.f;
			body->SetLinearVelocity(-n*horizontal+up*vertical+tangent*spin*(2*upper-1)+v*.10f,i);
			continue;
		}
		const float push=rail?idMath::ClampFloat(-50.f,235.f,speed+height*6.f):speed*weight;
		const float lift=rail?122.f:kind==BACK_PANE?46.f*weight:shotgun ? 64.f*weight : finisher?0.f:runup*55.f*weight;
		body->SetLinearVelocity(v-n*Max(0.f,push+v*n)+up*(lift?Max(0.f,lift-v.z):0.f),i);
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Backdrop fall %s type %d chest %d at %s wall %s\n",GetName(),int(kind),chest,p.ToString(1),face.endpos.ToString(1));
	if ( kind!=BACK_WALL ) return;
	spawnArgs.SetInt("reprisal_slide_start",gameLocal.time);
	spawnArgs.SetInt("reprisal_slide_chest",chest);
	spawnArgs.SetInt("reprisal_slide_ref",gameLocal.GetSpawnId(gameLocal.entities[face.c.entityNum]));
	spawnArgs.SetVector("reprisal_slide_plane",face.endpos);
	spawnArgs.SetVector("reprisal_slide_normal",n);
	spawnArgs.SetFloat("reprisal_slide_bias",idMath::ClampFloat(-1,1,spawnArgs.GetFloat("reprisal_slide_skew")*1.7f+(entityNumber&1?.24f:-.24f)));
	spawnArgs.Delete("reprisal_slide_touch");
	spawnArgs.Delete("reprisal_slide_marks");
}

void idAI::UpdateWallSlide() {
	const int now=gameLocal.time, age=now-spawnArgs.GetInt("reprisal_slide_start");
	idEntityPtr<idEntity> ref;
	ref.SetSpawnId(spawnArgs.GetInt("reprisal_slide_ref"));
	const int chest=spawnArgs.GetInt("reprisal_slide_chest");
	idPhysics_AF *body=af.GetPhysics();
	auto release=[&]() {
		static const char *names[]={"start","chest","ref","plane","normal","touch","marks","last","pellet","bias"};
		for ( const char *s:names ) spawnArgs.Delete(va("reprisal_slide_%s",s));
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Slide released %s age %d\n",GetName(),age);
	};
	const bool shotgun=spawnArgs.GetBool("reprisal_slide_pellet");
	const int duration=shotgun ? 1760 : 1630;
	if ( age<0 || age>duration+(shotgun ? 440 : 310) || health>0 || !af.IsActive() || IsHidden() || gameLocal.inCinematic ||
	     !gameLocal.world || !ref.GetEntity() || chest<0 || chest>=body->GetNumBodies() ||
	     body->IsAtRest() || kickImpactUntil || (renderEntity.burnedParts & MODEL_BURN_TORSO) ||
	     !KeepsCorpse() ) { release(); return; }
	const idVec3 wall=spawnArgs.GetVector("reprisal_slide_plane"), n=spawnArgs.GetVector("reprisal_slide_normal");
	const idVec3 p=body->GetOrigin(chest), v=body->GetLinearVelocity(chest);
	const float gap=(p-wall)*n;
	int touch=spawnArgs.GetInt("reprisal_slide_touch","-1");
	if ( gap<0 || gap>(shotgun?96:62) || v.LengthSqr()>Square(shotgun?775.f:515.f) || v*n>121 || wall.z-p.z>44 ) { release(); return; }
	const idVec3 contact=p-n*gap;
	if ( touch<0 ) {
		if ( age>(shotgun ? 425 : 350) ) { release(); return; }
		if ( gap>13.f ) return;
		// A predicted backdrop only counts if the falling chest reached
		// the original face without a door, prop or an actor in between.
		{
			trace_t actual;
			if ( !gameLocal.clip.TracePoint(actual,p,p-n*(gap+4),MASK_SHOT_BOUNDINGBOX,this) ||
			     actual.c.entityNum!=ref.GetEntity()->entityNumber || actual.c.normal*n<.94f ) { release(); return; }
		}
		touch=now;
		spawnArgs.SetInt("reprisal_slide_touch",now);
		spawnArgs.SetVector("reprisal_slide_last",contact);
		if ( spawnArgs.GetBool("bleed","1") && now>=spawnArgs.GetInt("reprisal_injury_transfer") ) {
			gameLocal.world->WallImpact(contact+n*5,n,idVec3(0,0,-1),entityNumber,this);
			spawnArgs.SetInt("reprisal_injury_transfer",now+1150);
		}
		StartSoundShader(declManager->FindSound("reprisal_soft_fall"),SND_CHANNEL_BODY,0,false,NULL);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Slide touch %s gap %.1f height %.1f\n",GetName(),gap,p.z);
	}
	const int elapsed=now-touch;
	if ( gap>17 || elapsed>duration ) { release(); return; }
	const idVec3 last=spawnArgs.GetVector("reprisal_slide_last");
	const int marks=spawnArgs.GetInt("reprisal_slide_marks");
	const idVec3 tangent(-n.y,n.x,0);
	const float bias=spawnArgs.GetFloat("reprisal_slide_bias");
	const float drop=last.z-contact.z;
	if ( marks<10 && drop>=3.9f && spawnArgs.GetBool("bleed","1") && g_bloodEffects.GetBool() ) {
		// Follow the real AF path, even on a long tick. Each sample checks
		// the original face. Never span a doorway or a separation impulse.
		const idVec3 travel=contact-last;
		if ( travel.LengthSqr()>Square(21.f) ) { release(); return; }
		const int strokes=Min(10-marks,Min(3,int(drop/3.9f)));
		const float drift=idMath::ClampFloat(-.65f,.65f,travel*tangent/drop);
		for ( int i=0;i<strokes;++i )
			gameLocal.world->SlideMark(last+travel*((i+.67f)/strokes),n,ref.GetEntity()->entityNumber,marks+i,drift);
		spawnArgs.SetVector("reprisal_slide_last",contact);
		spawnArgs.SetInt("reprisal_slide_marks",marks+strokes);
	}
	// A brief catch, then progressively less friction. Leave the limbs free
	// and stop immediately when a second impact pulls the torso off the wall.
	const float dt=idMath::ClampFloat(0,.04f,(now-gameLocal.previousTime)*.001f);
	const float t=elapsed/float(duration);
	const float weight=Min(1.f,(1.f-t)*3.f);
	const float rate=Min(1.f,dt*51.f)*weight;
	// Shoulders catch first, the unsupported side twists down, then the
	// pelvis slides away. Let go immediately if another impact separates them.
	const float sag=idMath::ClampFloat(0,1,(t-.15f)/.8f);
	const float along=-2.f-58.f*sag*sag-17*idMath::Sin(sag*idMath::PI);
	const float lean=bias*12*idMath::Sin(sag*idMath::PI);
	if ( elapsed<425 ) {
		const float drift=bias*1.55f*idMath::Sin(elapsed*.00738f);
		const idVec3 roll=n*(.92f*drift);
		const idVec3 spin=body->GetAngularVelocity(chest);
		body->SetAngularVelocity(spin+(roll-spin)*(dt*6.5f),chest);
	}
	const float pressure=-idMath::ClampFloat(8,56,(gap-5.f)*8.f);
	const idVec3 delta=n*(pressure-v*n)+tangent*((lean-v*tangent)*.45f)+
		idVec3(0,0,idMath::ClampFloat(-75.f,139.f,along-v.z));
	body->SetLinearVelocity(v+delta*rate,chest);
	if ( chest!=0 ) {
		const idVec3 pelvis=body->GetLinearVelocity();
		body->SetLinearVelocity(pelvis+n*((-6.f+23*sag-pelvis*n)*rate*.46f)+idVec3(0,0,Max(0.f,along-pelvis.z)*rate*.61f),0);
	}
}

static const int KNEE_STUMBLE_MS = 620;
static const int RECOVERY_BLEND_MS = 180;

static const idPlayer *FinisherPlayer(const idAI &target) {
	if(gameLocal.gameType!=GAME_COOP) return gameLocal.GetLocalPlayer();
	for(int i=0;i<gameLocal.numClients;++i) {
		const idPlayer *p=gameLocal.GetClientByNum(i);
		if(p && p->health>0 && !p->spectating && p->team!=target.team && p->GloryKillsUnlocked()) return p;
	}
	return NULL;
}
bool idAI::CanGloryStagger() {
	const bool coopGround=gameLocal.gameType==GAME_COOP && !gameLocal.inCinematic && !num_cinematics &&
		!IsHidden() && health>0 && fl.takedamage && !GetBindMaster() && move.moveType==MOVETYPE_ANIM &&
		GetPhysics()==&physicsObj && !disableGravity && !spawnArgs.GetInt("reprisal_trample_rise");
	const bool hover=move.moveType==MOVETYPE_FLY && !idStr::Icmp(GetEntityDefName(),"monster_flying_cacodemon") &&
		!gameLocal.isMultiplayer && !gameLocal.inCinematic && !num_cinematics && !IsHidden() && health>0 &&
		fl.takedamage && !GetBindMaster() && GetPhysics()==&physicsObj;
	return (hover || coopGround || CanTakeLimbWound()) && !cinematic && !IsActiveAF() && !kickImpactUntil &&
		!spawnArgs.GetInt("reprisal_crawl_stage") && !spawnArgs.GetInt("reprisal_trample_down") &&
		!spawnArgs.FindKey("reprisal_hook_tug") && !spawnArgs.FindKey("reprisal_dragon_walk") &&
		!spawnArgs.FindKey("reprisal_imp_contact_end") && !corpseGore::HeadMissing(this);
}

// Pin only a grounded, light opponent against a solid wall. Test at both
// belt and shoulder height so a sill, rail, door or another actor cannot pin.
bool idAI::TryShieldPin( idPlayer *marine, const idVec3 &direction ) {
	if ( !marine || !marine->GloryKillsUnlocked() || !CanGloryStagger() || !physicsObj.OnGround() ||
	     spawnArgs.FindKey("reprisal_pin_actor") || spawnArgs.FindKey("reprisal_seat_start") ||
	     spawnArgs.GetBool("reprisal_range_disarmed") || spawnArgs.FindKey("reprisal_pair_move") ||
	     physicsObj.GetGravityNormal().z>-.99f ) return false;
	const char *script=spawnArgs.GetString("scriptobject");
	if ( idStr::Icmp(script,"monster_zombie") && idStr::Icmp(script,"monster_demon_imp") &&
	     idStr::Icmpn(script,"monster_zombie_security",23) && idStr::Icmpn(GetEntityDefName(),"monster_zsec_",13) ) return false;
	idVec3 push(direction.x,direction.y,0);
	const idVec3 origin=physicsObj.GetOrigin();
	const idVec3 offset=origin-marine->GetPhysics()->GetOrigin();
	if ( push.Normalize()<.6f || offset.LengthSqr()>Square(68.f) || offset*push<.82f*offset.Length() ) return false;
	const idVec3 bound=physicsObj.GetBounds()[1];
	const float radius=Max(bound.x,bound.y);
	float gap=0.f;
	for ( int i=0;i<2;++i ) {
		trace_t face;
		const idVec3 p=origin+idVec3(0,0,bound.z*(i?.76f:.42f));
		gameLocal.clip.TracePoint(face,p,p+push*(radius+23.f),MASK_SOLID,this);
		if ( face.fraction>=1.f || face.c.entityNum!=ENTITYNUM_WORLD ||
		     face.c.normal*push>-.86f || idMath::Fabs(face.c.normal.z)>.22f ) return false;
		const float dist=(face.endpos-p)*push-radius;
		if ( i && idMath::Fabs(dist-gap)>5.f ) return false;
		gap=dist;
	}
	TryGloryStagger(health,true);
	if ( GloryTarget()==GLORY_NONE ) return false;
	spawnArgs.SetInt("reprisal_pin_actor",gameLocal.GetSpawnId(marine));
	spawnArgs.Delete("reprisal_impact_dummy");
	physicsObj.SetLinearVelocity(vec3_zero);
	StartBootPush(push,Max(0.f,gap-1.f),155);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Shield pin %s gap %.1f hp %d at %d\n",GetName(),gap,health,gameLocal.time);
	return true;
}

void idAI::TryGloryStagger( int previousHealth, bool pin ) {
	const idPlayer *marine=FinisherPlayer(*this);
	const int full = spawnArgs.GetInt("health");
	// A crossing, not a low-health loop. Extra pellets cannot refresh the timer.
	const int threshold=full/4;
	if ( health <= 0 || (!pin && (health > threshold || previousHealth <= threshold)) ||
	     !CanGloryStagger() || spawnArgs.GetBool("boss") || spawnArgs.GetBool("big_monster") ||
	     spawnArgs.FindKey("reprisal_boss_label") || spawnArgs.GetBool("reprisal_portal_baron") ||
	     UsesRetailDeath(this) || !marine || team==marine->team || !marine->GloryKillsUnlocked() ) return;
	const char *script = spawnArgs.GetString("scriptobject");
	gloryKind_t kind = GLORY_NONE;
	if ( hasLaunchers ) kind=GLORY_REVENANT;
	else if ( !idStr::Icmp(script,"monster_demon_pinky") && animator.GetJointHandle("Jaw")!=INVALID_JOINT ) kind=GLORY_PINKY;
	else if ( !idStr::Icmp(script,"monster_flying_cacodemon") && animator.GetJointHandle("Head")!=INVALID_JOINT ) kind=GLORY_EYE;
	else if ( !idStr::Icmp(GetEntityDefName(),"monster_demon_mancubus") && animator.GetJointHandle("Belly")!=INVALID_JOINT ) kind=GLORY_GUT;
	// Do not take over the scripted portal twins, the Baron, or a cinematic actor.
	else if ( !idStr::Icmp(GetEntityDefName(),"monster_demon_hellknight") && animator.GetJointHandle("neck")!=INVALID_JOINT &&
	          animator.GetJointHandle("head")!=INVALID_JOINT ) kind=GLORY_SNAP;
	else if ( !idStr::Icmp(script,"monster_demon_imp") ) kind = GLORY_IMP;
	else if ( !idStr::Icmp(script,"monster_demon_maggot") && !(spawnArgs.GetInt("remake_sever_mask") & 33) &&
	          animator.GetJointHandle("Lhead")!=INVALID_JOINT && animator.GetJointHandle("Rhead")!=INVALID_JOINT ) kind = GLORY_MAGGOT;
	else if ( !idStr::Icmpn(GetEntityDefName(),"monster_zsec_",13) ||
	          !idStr::Icmpn(script,"monster_zombie_security",23) ) kind = GLORY_ZSEC;
	else if ( !idStr::Icmp(script,"monster_zombie") ) kind = GLORY_ZOMBIE;
	const int duration = pin ? 2450 : 3000;
	if ( kind == GLORY_NONE || !animator.GetAnim("idle") || !StartCombatReaction("idle",duration) ) return;
	// An unarmed guard and a living crawler have their own combat state. A
	// sever on this same tick can still take over via BeginWoundedMelee().
	RemoveProjectile();
	walkIK.ClearJointMods();
	animator.CycleAnim(ANIMCHANNEL_ALL,animator.GetAnim("idle"),gameLocal.time,150);
	animator.CurrentAnim(ANIMCHANNEL_ALL)->AllowFrameCommands(false);
	spawnArgs.SetInt("reprisal_daze_kind",kind);
	if ( hasLaunchers ) {
		SetLauncherWarning(0,0);
		SetLauncherWarning(1,0);
	}
	if ( kind==GLORY_EYE ) physicsObj.SetLinearVelocity(vec3_zero);
	spawnArgs.SetInt("reprisal_daze_start",gameLocal.time);
	spawnArgs.SetInt("reprisal_daze_end",combatReactUntil);
	BecomeActive(TH_THINK | TH_ANIMATE);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Glory stagger %s kind %d hp %d/%d end %d\n",GetName(),kind,health,full,combatReactUntil);
}

idAI::gloryKind_t idAI::GloryTarget() {
	if ( spawnArgs.FindKey("reprisal_seat_start") ) {
		const int age = gameLocal.time - spawnArgs.GetInt("reprisal_seat_start");
		const bool reserved = gameLocal.time < spawnArgs.GetInt("reprisal_seat_brace");
		if ( age>=830 && combatReactUntil-gameLocal.time>(reserved ? 1000 : 1580) &&
		     health>0 && CanGloryStagger() && !spawnArgs.GetBool("reprisal_range_disarmed") ) return GLORY_SEATED;
		return GLORY_NONE;
	}
	const int kind = spawnArgs.GetInt("reprisal_daze_kind");
	if ( !kind || gameLocal.time >= combatReactUntil || combatReactUntil != spawnArgs.GetInt("reprisal_daze_end") ||
	     !CanGloryStagger() ) return GLORY_NONE;
	return static_cast<gloryKind_t>(kind);
}

// Shared clock for the actor pose and the local player's view. Nothing
// owns the actor indefinitely if a save resumes without its partner.
void idAI::CableFall( int variant, const idVec3 &forward ) {
	if ( !variant || health>0 || !af.IsActive() || IsHidden() || !KeepsCorpse() ) return;
	idPhysics_AF *body=af.GetPhysics();
	const idVec3 up(0,0,1), left(-forward.y,forward.x,0);
	const float mid=body->GetAbsBounds().GetCenter().z;
	for ( int i=0;i<body->GetNumBodies();++i ) {
		if ( !body->GetContents(i) ) continue;
		const float h=idMath::ClampFloat(-1,1,(body->GetOrigin(i).z-mid)/19.f);
		const idVec3 v=body->GetLinearVelocity(i);
		idVec3 strike;
		if ( variant==PULL_IMP ) strike=forward*(42.f+54*h)+left*(-54-67*h)-up*(194+108*h);
		else if ( variant==PULL_GUARD ) strike=forward*(74+64*h)+left*(64+57*h)+up*(15+42*h);
		else strike=forward*(47+50*h)+left*(-36+64*h)-up*(50+88*h);
		body->SetLinearVelocity(strike+.09f*v,i);
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Cable fall %s style %d\n",GetName(),variant);
}

void idAI::CommitFinisher( int move, int contact ) {
	if ( move==GLORY_REVENANT ) spawnArgs.SetInt("reprisal_pair_tube",AvailablePod());
	if ( move == GLORY_IMPALER ) {
		spawnArgs.SetBool( "reprisal_hook_stop", true );
		spawnArgs.Delete( "reprisal_hook_tug" );
		spawnArgs.Delete( "reprisal_hook_combo_until" );
		spawnArgs.Delete( "reprisal_impact_dummy" );
		StopMove( MOVE_STATUS_DONE );
		EndAttack();
		RemoveProjectile();
	} else {
		BraceForGlory(contact + 350);
	}
	// Keep the grip anchored while the paired motion takes over the idle pose.
	if ( move==GLORY_EYE || move==GLORY_KNEE || move==GLORY_PINKY || (move>=GLORY_RIP && move<=GLORY_NECK) ) {
		idAnimBlend *base=animator.CurrentAnim(ANIMCHANNEL_ALL);
		if ( base && base->Anim() ) {
			const int frame=Max(1,base->GetFrameNumber(gameLocal.time));
			animator.SetFrame(ANIMCHANNEL_ALL,base->AnimNum(),frame,gameLocal.time,70);
			animator.CurrentAnim(ANIMCHANNEL_ALL)->AllowFrameCommands(false);
		}
	}
	spawnArgs.SetInt( "reprisal_pair_move", move );
	spawnArgs.SetInt( "reprisal_pair_start", gameLocal.time );
	spawnArgs.SetInt( "reprisal_pair_hit", gameLocal.time + contact );
	animator.ForceUpdate();
	BecomeActive( TH_THINK | TH_ANIMATE );
}

void idAI::BraceForGlory( int duration ) {
	if ( spawnArgs.FindKey("reprisal_seat_start") ) {
		spawnArgs.SetInt("reprisal_seat_brace",gameLocal.time+duration);
		return;
	}
	// A key press on the last beat is valid. Reserve only until contact.
	if ( combatReactUntil < gameLocal.time + duration ) {
		combatReactUntil = gameLocal.time + duration;
		combatBlendOutAt = combatReactUntil - RECOVERY_BLEND_MS;
		spawnArgs.SetInt("reprisal_daze_end",combatReactUntil);
		animator.CycleAnim(ANIMCHANNEL_ALL,animator.GetAnim("idle"),gameLocal.time,110);
		animator.CurrentAnim(ANIMCHANNEL_ALL)->AllowFrameCommands(false);
	}
}

void idAI::UpdateGloryStagger() {
	animator.ForceUpdate();
	// A loaded save can still contain a pre-upgrade stagger. Release it
	// normally unless a finisher had already been committed in that save.
	const idPlayer *player=FinisherPlayer(*this);
	const bool enabled=player && player->GloryKillsUnlocked();
	if ( (enabled || (player && player->spawnArgs.GetInt("reprisal_stomp_target")==gameLocal.GetSpawnId(this))) &&
	     GloryTarget() != GLORY_NONE ) return;
	// Give the player the entire finisher window. Only a naturally expired
	// stagger may lead into the seated response, never a disarm or a knockdown.
	const int late = gameLocal.time-spawnArgs.GetInt("reprisal_daze_end");
	const bool lastStand = enabled && !spawnArgs.FindKey("reprisal_pin_actor") && !combatReactUntil && late >= 0 && late < 100 &&
		spawnArgs.GetInt("reprisal_daze_kind") == GLORY_ZSEC;
	// Never clear a newer knockdown, crawl, disarm or scripted animation.
	if ( combatReactUntil && combatReactUntil == spawnArgs.GetInt("reprisal_daze_end") ) {
		animator.Clear(ANIMCHANNEL_ALL,gameLocal.time,90);
		combatReactUntil = combatBlendOutAt = 0;
	}
	spawnArgs.Delete("reprisal_pin_actor");
	spawnArgs.Delete("reprisal_daze_kind");
	spawnArgs.Delete("reprisal_setup_hit");
	spawnArgs.Delete("reprisal_setup_low");
	spawnArgs.Delete("reprisal_daze_start");
	spawnArgs.Delete("reprisal_daze_end");
	if ( health>0 && hasLaunchers && BothLaunchersGone() ) {
		animPrefix="disarmed";
		spawnArgs.SetBool("reprisal_revenant_rage",true);
	}
	if ( lastStand ) TryLastStand();
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Glory resume %s hp %d\n",GetName(),health);
}

bool idAI::AttackInterrupted() const {
	return gameLocal.time < combatReactUntil || spawnArgs.GetInt("reprisal_trample_down") || spawnArgs.GetInt("reprisal_trample_rise") ||
	       spawnArgs.FindKey("reprisal_dragon_walk");
}

bool idAI::CanTakeLimbWound() const {
	return !gameLocal.isMultiplayer && !gameLocal.inCinematic && !num_cinematics && !IsHidden() &&
	       health > 0 && fl.takedamage && !GetBindMaster() && move.moveType == MOVETYPE_ANIM &&
	       GetPhysics() == &physicsObj && !disableGravity && !spawnArgs.GetInt("reprisal_trample_rise");
}

void idAI::BeginWoundedMelee() {
	StopMove( MOVE_STATUS_DONE );
	EndAttack();
	RemoveProjectile();
	combatReactUntil = combatBlendOutAt = buckleSide = kickImpactUntil = wallKneelAt = 0;
	spawnArgs.Delete( "reprisal_kick_stagger_at" );
	walkIK.ClearJointMods();
	animator.ClearAllJoints();
	animator.ClearAFPose();
	headAnim.Disable();
	torsoAnim.Disable();
	legsAnim.Disable();
	SetWaitState( "" );
	allowPain = false;
	allowMove = true;
	animator.ClearAllAnims( gameLocal.time, 110 );
	if ( idPlayer *player = gameLocal.GetLocalPlayer() ) SetEnemy( player );
	BecomeActive( TH_THINK | TH_ANIMATE );
}

void idAI::PlayCombatCue( const char *key, bool pain ) {
	const char *name = spawnArgs.GetString( key );
	PlayCombatCue( *name ? declManager->FindSound( name, false ) : NULL, pain );
}

void idAI::PlayCombatCue( const idSoundShader *sound, bool pain ) {
	if ( !sound || ( gameLocal.gameType == GAME_COOP && gameLocal.isClient ) ) return;
	StartSoundShader( sound, pain ? SND_CHANNEL_VOICE : SND_CHANNEL_WEAPON, 0, false, NULL );
	if ( gameLocal.gameType == GAME_COOP && gameLocal.isServer ) {
		combatCue_t &cue = combatCues[pain ? 1 : 0];
		++cue.serial;
		cue.decl = gameLocal.ServerRemapDecl( -1, DECL_SOUND, sound->Index() );
		cue.time = gameLocal.time;
	}
}

bool idAI::SuppressWeaponCue( const char *soundKey ) const {
	if ( spawnArgs.GetBool( "reprisal_range_disarmed" ) ) return true;
	if ( spawnArgs.FindKey( "reprisal_broken_cannon" ) && soundKey && !idStr::Icmp( soundKey, "snd_attackmissile" ) ) return true;
	// The rifle's fire frame lists its sound before its projectile. Play that cue
	// at the successful release so a burst interrupted by cover also goes silent.
	if ( soundKey && !idStr::Icmp( soundKey, "monster_machinegun_fire" ) && IsCampaignSMGGuard() ) return true;
	return AttackInterrupted() || spawnArgs.GetBool( "reprisal_plasma_rifle" ) || ( (impThrowInterrupted || hasLaunchers) && soundKey && !idStr::Icmp( soundKey, "snd_attackmissile" ) );
}

// An airborne hit keeps the original collision hull and gravity. Only the pose
// rotates. A planted hand needs a solid floor, with room for both the forearm
// and the palm. Never turn a scripted entrance or boss into a damage stun.
void idAI::TryImpactReaction(int joint,int damage,const idVec3 &from) {
	const int now=gameLocal.time;
	const bool imp=!idStr::Icmp(GetEntityDefName(),"monster_demon_imp");
	if ( (!imp && idStr::Icmp(GetEntityDefName(),"monster_demon_hellknight")) || damage<=0 ||
	     !CanTakeLimbWound() || cinematic || AttackInterrupted() || kickImpactUntil ||
	     spawnArgs.GetInt("rp_balance_gap")>now || spawnArgs.FindKey("rp_action_end") ||
	     spawnArgs.GetBool("boss") || spawnArgs.GetBool("reprisal_portal_baron") ||
	     spawnArgs.FindKey("reprisal_boss_label") || spawnArgs.GetBool("reprisal_bench_target") ||
	     spawnArgs.FindKey("reprisal_pull_motion") || spawnArgs.FindKey("reprisal_daze_kind") ||
	     spawnArgs.FindKey("reprisal_pair_move") || spawnArgs.GetInt("reprisal_trample_down") ) return;
	const idVec3 origin=physicsObj.GetOrigin();
	int side=1;
	if (imp) {
		const idVec3 velocity=physicsObj.GetLinearVelocity();
		if (damage<8 || physicsObj.OnGround() || velocity.LengthSqr()<100*100) return;
		bool leaping=!attack.Icmp("melee_impLeapAttack") || spawnArgs.GetInt("rp_bank")==4;
		for (int channel : {ANIMCHANNEL_ALL, ANIMCHANNEL_TORSO, ANIMCHANNEL_LEGS}) {
			auto *a=animator.CurrentAnim(channel);
			if (a && a->AnimNum() && idStr::FindText(a->AnimName(),"jump",false)>=0) leaping=true;
		}
		if (!leaping) return;
		trace_t tr;
		gameLocal.clip.TracePoint(tr,origin+idVec3(0,0,1),origin-idVec3(0,0,180),MASK_SOLID,this);
		const float gravity=Max(1.f,-physicsObj.GetGravity().z);
		const float height=Max(0.f,origin.z-tr.endpos.z);
		const int ms=int(1000*(velocity.z+idMath::Sqrt(velocity.z*velocity.z+2*gravity*height))/gravity);
		if (ms<195 || height<6) return;
		const int flight=idMath::ClampInt(195,620,ms);
		if (spawnArgs.GetInt("rp_bank")) FinishManeuver(false);
		if (!StartCombatReaction("jump_loop",flight+295)) return;
		side=from*viewAxis[1]>.05f ? 1 : from*viewAxis[1]<-.05f ? -1 : (entityNumber&1?1:-1);
		idVec3 v=velocity*.57f+from*Min(140.f,damage*3.1f);
		v.z=velocity.z;
		physicsObj.SetLinearVelocity(v);
		spawnArgs.SetInt("rp_turn_ms",flight);
	} else {
		if (!physicsObj.OnGround() || joint<0 || joint>=animator.NumJoints() ||
		    spawnArgs.FindKey("reprisal_knight_slam") || spawnArgs.FindKey("reprisal_drive_phase") ||
		    spawnArgs.FindKey("rp_power_move") || spawnArgs.FindKey("reprisal_drive_hit")) return;
		const char *bone=animator.GetJointName(static_cast<jointHandle_t>(joint));
		if (!bone || !bone[0]) return;
		if (idStr::Icmp(bone+1,"uparm") && idStr::Icmpn(bone+1,"upmuscle",8) && idStr::Icmp(bone+1,"shldr")) return;
		if (bone[0]!='l' && bone[0]!='r' && bone[0]!='L' && bone[0]!='R') return;
		for (const char *name:{"waist","luparm","ruparm","lhand","rhand","lloarm","rloarm"})
			if (animator.GetJointHandle(name)==INVALID_JOINT) return;
		side=bone[0]=='l'||bone[0]=='L'?-1:1;
		const char *sum=side==1?"rp_shoulder_r":"rp_shoulder_l";
		const char *until=side==1?"rp_shoulder_r_due":"rp_shoulder_l_due";
		if(now>spawnArgs.GetInt(until)) { spawnArgs.SetInt(sum,0); spawnArgs.SetInt(until,now+145); }
		spawnArgs.SetInt(sum,spawnArgs.GetInt(sum)+damage);
		if (spawnArgs.GetInt(sum)<36) return;
		const idVec3 touch=origin+viewAxis[0]*32.f+viewAxis[1]*(side*22.f);
		trace_t tr;
		if ( !gameLocal.clip.TracePoint(tr,touch+idVec3(0,0,18),touch-idVec3(0,0,14),MASK_SOLID,this) ||
		     tr.c.normal.z<.91f || idMath::Fabs(tr.endpos.z-origin.z)>6.f ) return;
		const idVec3 hand=tr.endpos+idVec3(0,0,7);
		if (gameLocal.clip.TracePoint(tr,origin+idVec3(0,0,72),hand,MASK_SOLID,this)) return;
		if (!StartCombatReaction("idle",1180)) return;
		RemoveProjectile();
		spawnArgs.SetVector("rp_palm",hand);
		physicsObj.SetLinearVelocity(vec3_origin);
	}
	walkIK.ClearJointMods();
	spawnArgs.SetInt("rp_balance",side*(imp?1:2));
	spawnArgs.SetInt("rp_balance_at",now);
	spawnArgs.SetInt("rp_balance_end",combatReactUntil);
	spawnArgs.SetInt("rp_balance_gap",now+(imp?2200:4850));
	if(g_debugDamage.GetBool()) gameLocal.Printf("Impact reaction %s side %d damage %d time %d\n",GetName(),side,damage,combatReactUntil-now);
}

static idMat3 ContactRotation(idVec3 a,idVec3 b) {
	if (a.Normalize()<.01f || b.Normalize()<.01f) return mat3_identity;
	idVec3 normal=a.Cross(b);
	if (normal.Normalize()<.0001f) return mat3_identity;
	idMat3 m=idRotation(vec3_origin,normal,RAD2DEG(idMath::ACos(idMath::ClampFloat(-1,1,a*b)))).ToMat3();
	return (a*m)*b>(a*m.Transpose())*b ? m : m.Transpose();
}

void idAI::PoseImpactReaction(int now,bool clear) {
	const int type=spawnArgs.GetInt("rp_balance"), ms=now-spawnArgs.GetInt("rp_balance_at");
	const int side=type<0?-1:1;
	const bool imp=type==side;
	auto handle=[&](const char *name){return animator.GetJointHandle(name);};
	const jointHandle_t body=handle("body");
	if (body>=0) animator.ClearJoint(body);
	const char *joints[]={"waist","lupleg","lloleg","lankle","rupleg","rloleg","rankle",
		"luparm","lloarm","lhand","ruparm","rloarm","rhand","neck"};
	if (!imp) for (const char *name:joints) {
		const jointHandle_t j=handle(name);
		if(j>=0) animator.ClearJoint(j);
	}
	if (clear || body<0 || ms<0) {
		for (const char *key:{"rp_balance","rp_balance_at","rp_balance_end","rp_turn_ms","rp_palm","rp_landed"})
			spawnArgs.Delete(key);
		return;
	}
	auto ease=[](float x){x=idMath::ClampFloat(0,1,x);return x*x*(3-2*x);};
	if (imp) {
		const int turn=spawnArgs.GetInt("rp_turn_ms","400");
		const float u=idMath::ClampFloat(0,1,float(ms)/turn);
		const float floatTime=idMath::Sin(idMath::PI*u);
		const float roll=360.f*side*(.42f*u+.58f*ease(u));
		const float settle=ease((ms-turn+55)/120.f)*(1-ease((ms-turn-60)/193.f));
		animator.SetJointAxis(body,JOINTMOD_WORLD,idAngles(-16.f*floatTime+13*settle,10.f*side*floatTime,roll).ToMat3());
		animator.SetJointPos(body,JOINTMOD_WORLD,idVec3(-3*floatTime,side*3*floatTime,3*floatTime-5*settle));
		if(ms>turn-65 && physicsObj.OnGround() && !spawnArgs.GetBool("rp_landed")) {
			spawnArgs.SetBool("rp_landed",true);
			const int anim=animator.GetAnim("jump_end");
			if(anim) {
				animator.PlayAnim(ANIMCHANNEL_ALL,anim,now,80);
				animator.CurrentAnim(ANIMCHANNEL_ALL)->AllowFrameCommands(false);
			}
		}
		return;
	}
	const float sink=ease((ms-48)/306.f)*(1-ease((ms-628)/466.f));
	const float brace=ease(ms/316.f)*(1-ease((ms-620)/391.f));
	const float weight=ease((ms-248)/148.f)*(1-ease((ms-395)/175.f));
	const float reach=ease((ms-50)/274.f)*(1-ease((ms-739)/310.f));
	const idVec3 drop(5.f*sink,side*3.f*sink,-32.f*sink-1.6f*weight);
	const jointHandle_t waist=handle("waist");
	if(waist<0) return;
	const idMat3 bend=idAngles(56.f*brace+3*weight,side*9.f*brace,-side*8.f*brace).ToMat3();
	int num=0;
	idJointMat *pose=NULL;
	animator.CreateFrame(now,true);
	animator.GetJoints(&num,&pose);
	if(!pose || waist>=num) return;
	const idVec3 pivot=pose[waist].ToVec3();
	// Rotate bones about their own pivots. Solve the knee or elbow first,
	// then counter-rotate the end joint so its contact does not slide.
	auto plant=[&](const char *a,const char *b,const char *c,bool arm,float sign) {
		const jointHandle_t h=handle(a),k=handle(b),f=handle(c);
		if(h<0||k<0||f<0||h>=num||k>=num||f>=num) return;
		const idVec3 x=pose[h].ToVec3(),y=pose[k].ToVec3(),z=pose[f].ToVec3();
		idVec3 start=drop+(arm?pivot+(x-pivot)*bend:x);
		idVec3 end=z;
		if(arm) {
			const idVec3 hand=(spawnArgs.GetVector("rp_palm")-renderEntity.origin)*renderEntity.axis.Transpose();
			end.Lerp(drop+pivot+(z-pivot)*bend,hand,reach);
		}
		const float upper=(y-x).Length(),lower=(z-y).Length();
		idVec3 joint,dir=end-start;
		if(dir.Normalize()>upper+lower-.1f) end=start+dir*(upper+lower-.1f);
		const idVec3 pole=arm?idVec3(-1,sign*.77f,.1f):idVec3(1,.54f*sign,.1f);
		if(!walkIK.SolveTwoBones(start,end,pole,upper,lower,joint)) return;
		const float w=arm?reach:sink;
		joint=(y+drop)*(1-w)+joint*w;
		const idMat3 top=pose[h].ToMat3()*ContactRotation(y-x,joint-start);
		const idMat3 bottom=pose[k].ToMat3()*ContactRotation(z-y,end-joint);
		animator.SetJointAxis(h,JOINTMOD_WORLD_OVERRIDE,top);
		animator.SetJointAxis(k,JOINTMOD_WORLD_OVERRIDE,bottom);
		animator.SetJointAxis(f,JOINTMOD_WORLD_OVERRIDE,pose[f].ToMat3()*(arm?idAngles(-45*reach,0,0).ToMat3():mat3_identity));
	};
	plant("lupleg","lloleg","lankle",false,1);
	plant("rupleg","rloleg","rankle",false,-1);
	if(side>0) plant("luparm","lloarm","lhand",true,1); else plant("ruparm","rloarm","rhand",true,-1);
	animator.SetJointPos(body,JOINTMOD_WORLD,drop);
	animator.SetJointAxis(waist,JOINTMOD_WORLD,bend);
	const jointHandle_t neck=handle("neck");
	if(neck>=0) animator.SetJointAxis(neck,JOINTMOD_WORLD,idAngles(-22.f*brace,0,0).ToMat3());
}

bool idAI::StartCombatReaction( const char *animName, int duration, int holdFrame, int kneeSide ) {
	if ( spawnArgs.GetInt( "reprisal_crawl_stage" ) ) return false;
	if ( (gameLocal.isMultiplayer && !(gameLocal.isServer && gameLocal.gameType == GAME_COOP)) || gameLocal.inCinematic || IsHidden() ||
			health <= 0 || !fl.takedamage || num_cinematics ) return false;
	int anim = animator.GetAnim( animName );
	if ( !anim && !holdFrame ) anim = animator.GetAnim( "pain" );
	if ( !anim && !holdFrame ) anim = animator.GetAnim( "idle" );
	if ( !anim ) return false;
	if (spawnArgs.FindKey("rp_balance")) PoseImpactReaction(gameLocal.time,true);

	spawnArgs.Delete( "reprisal_imp_followup" );
	EndAttack();
	if ( buckleSide ) animator.ClearJoint( animator.GetJointHandle( "Body" ) );
	spawnArgs.Delete( "reprisal_kick_stagger_at" );
	spawnArgs.Delete( "reprisal_imp_roar" );
	spawnArgs.Delete( "reprisal_imp_contact_end" );
	spawnArgs.Delete( "reprisal_injury_start" );
	buckleSide = kneeSide;
	wallKneelAt = 0;
	combatReactUntil = gameLocal.time + duration;
	combatBlendOutAt = gameLocal.time + duration - RECOVERY_BLEND_MS;
	if ( *spawnArgs.GetString("reprisal_drill_pair") && spawnArgs.GetInt("reprisal_cover_role") ) EndZSecCover();
	// The AI's torso and leg scripts keep their original timelines underneath.
	if ( holdFrame ) {
		const int frame = holdFrame < 0 ? animator.NumFrames( anim ) : holdFrame;
		animator.SetFrame( ANIMCHANNEL_ALL, anim, frame, gameLocal.time, 110 );
	} else {
		animator.PlayAnim( ANIMCHANNEL_ALL, anim, gameLocal.time, 70 );
	}
	animator.CurrentAnim( ANIMCHANNEL_ALL )->AllowFrameCommands( false );
	return true;
}

void idAI::UpdateCombatReaction() {
	int start;
	if ( spawnArgs.GetInt( "reprisal_kick_stagger_at", "0", start ) && gameLocal.time - start >= 100 ) {
		const bool grounded = physicsObj.OnGround();
		if ( grounded || gameLocal.time >= combatBlendOutAt ) {
			spawnArgs.Delete( "reprisal_kick_stagger_at" );
			// Hand off to the actor's leg or landing clip on actual contact with
			// the floor. A ledge times out into ordinary airborne movement.
			if ( grounded ) {
				int land = animator.GetAnim( "jump_end" );
				if ( !land ) land = animator.GetAnim( "pain_legs" );
				if ( !land ) land = animator.GetAnim( "crouch_pain_chest" );
				if ( land ) {
					animator.PlayAnim( ANIMCHANNEL_ALL, land, gameLocal.time, 80 );
					animator.CurrentAnim( ANIMCHANNEL_ALL )->AllowFrameCommands( false );
				}
				combatReactUntil = gameLocal.time + 235;
				combatBlendOutAt = gameLocal.time + 85;
			}
			if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Kick stagger recovery %s grounded %d\n", GetName(), int(grounded) );
		}
	}
	if ( wallKneelAt && gameLocal.time >= wallKneelAt ) {
		wallKneelAt = 0;
		if ( gameLocal.time < combatBlendOutAt ) {
			// Hold the wounded kneeling pose after the shoulders have hit the wall.
			const int kneel = animator.GetAnim( "crouch_pain_chest" );
			if ( kneel ) {
				animator.SetFrame( ANIMCHANNEL_ALL, kneel, Min( 6, animator.NumFrames( kneel ) ), gameLocal.time, 240 );
				animator.CurrentAnim( ANIMCHANNEL_ALL )->AllowFrameCommands( false );
			}
		}
	}
	if ( combatBlendOutAt && gameLocal.time >= combatBlendOutAt ) {
		animator.Clear( ANIMCHANNEL_ALL, gameLocal.time, Max( 0, combatReactUntil - gameLocal.time ) );
		combatBlendOutAt = 0;
	}
	if ( gameLocal.time >= combatReactUntil ) {
		if ( buckleSide ) animator.ClearJoint( animator.GetJointHandle( "Body" ) );
		combatReactUntil = buckleSide = 0;
	} else if ( buckleSide ) {
		// Drop toward the knee that gave way, then shift the weight back over the feet.
		const float phase = 1.0f - float( combatReactUntil - gameLocal.time ) / KNEE_STUMBLE_MS;
		const float lean = idMath::Sin( idMath::PI * phase );
		animator.SetJointAxis( animator.GetJointHandle( "Body" ), JOINTMOD_WORLD,
			idAngles( 0, 0, 9.0f * buckleSide * lean ).ToMat3() );
	}
}

void idAI::ReactToBullet( const idPlayer *shooter, jointHandle_t joint, const idVec3 &point, const idVec3 &direction ) {
	if ( gameLocal.isMultiplayer || spawnArgs.GetBool( "reprisal_range_disarmed" ) || gameLocal.time < nextLimbReaction || AttackInterrupted() ||
			team == shooter->team || idStr::Icmp( spawnArgs.GetString( "scriptobject" ), "monster_zombie_security_pistol" ) ) return;

	idVec3 impact = point;
	if ( joint == INVALID_JOINT && GetModelDefHandle() >= 0 ) {
		// Some map actors use a bounding box. Resolve the hit on their posed mesh.
		modelTrace_t hit;
		if ( gameRenderWorld->ModelTrace( hit, GetModelDefHandle(), point - direction * 12.0f, point + direction * 20.0f, 0.0f ) ) {
			joint = static_cast<jointHandle_t>( hit.jointNumber );
			impact = hit.point;
		}
	}
	const bool located = joint >= 0 && joint < animator.NumJoints();
	const char *zone = located ? GetDamageGroup( joint ) : "";
	bool reacted = false;
	if ( !located || !idStr::Icmp( zone, "legs" ) ) {
		// The shin pivot is the actual knee. The similarly named knee IK target floats in front of it.
		const char *knees[] = { "Lloleg", "Rloleg" };
		for ( int i = 0; i < 2; i++ ) {
			idVec3 pos; idMat3 axis;
			if ( GetJointWorldTransform( animator.GetJointHandle( knees[i] ), gameLocal.time, pos, axis ) &&
					( impact - pos ).LengthSqr() <= 7.5f * 7.5f ) {
				reacted = StartCombatReaction( "crouch_range_attack_aim", KNEE_STUMBLE_MS, 1, i ? -1 : 1 );
				break;
			}
		}
	} else if ( !idStr::Icmp( zone, "left_arm" ) || !idStr::Icmp( zone, "right_arm" ) ) {
		// The weapon and muzzle joints inherit the arm damage zone on the original rigs.
		const char first = animator.GetJointName( joint )[0];
		if ( first == 'L' || first == 'l' || first == 'R' || first == 'r' ) {
			const char *stance = animator.CurrentAnim( ANIMCHANNEL_TORSO )->AnimName();
			const char *lower = stance && !idStr::Icmpn( stance, "crouch", 6 ) ? "crouch_range_attack_end" : "range_attack_end";
			reacted = StartCombatReaction( lower, 650, -1 );
		}
	}
	if ( reacted ) nextLimbReaction = gameLocal.time + 1900;
}

static const float MIN_KICK_IMPACT_SPEED = 85.0f;

bool idAI::InterceptImpLeap( const idPlayer *defender, const idVec3 &direction, float strength ) {
	// Both the scripted doorway lunge and the ballistic combat leap arm this
	// contact attack at takeoff. The animated lunge can still report OnGround.
	if ( attack.Icmp( "melee_impLeapAttack" ) || enemy.GetEntity() != defender ||
			idStr::Icmp( spawnArgs.GetString( "scriptobject" ), "monster_demon_imp" ) ||
			GetBindMaster() || GetPhysics() != &physicsObj || move.moveType != MOVETYPE_ANIM ||
			!StartCombatReaction( "pain_chest", 760 ) ) {
		return false;
	}

	// Cabinet ambushes temporarily force animation-driven movement. Release
	// that constraint and replace the inbound velocity so a fast leap reverses.
	disableGravity = false;
	physicsObj.SetLinearVelocity( ( direction * 540.0f - physicsObj.GetGravityNormal() * 325.0f ) * strength );
	return true;
}

void idAI::StartBootPush( const idVec3 &direction, float distance, int duration ) {
	if ( health <= 0 || GetBindMaster() || GetPhysics() != &physicsObj || move.moveType != MOVETYPE_ANIM ) return;
	bootPushUntil = gameLocal.time + duration;
	spawnArgs.SetInt( "reprisal_boot_end", bootPushUntil );
	spawnArgs.SetInt( "reprisal_boot_duration", duration );
	spawnArgs.SetVector( "reprisal_boot_travel", direction * distance );
	physicsObj.Activate();
}

void idAI::RepelFromBFG( const idVec3 &direction, float distance ) {
	if ( GetPhysics() != &physicsObj ) return;
	if ( move.moveType == MOVETYPE_FLY ) {
		physicsObj.ApplyImpulse( 0, physicsObj.GetOrigin(), direction * ( distance * 5.0f * physicsObj.GetMass() ) );
	} else if ( move.moveType == MOVETYPE_ANIM ) {
		idVec3 groundDir = direction;
		groundDir.ProjectOntoPlane( physicsObj.GetGravityNormal() );
		if ( groundDir.Normalize() > 0.001f ) StartBootPush( groundDir, distance, 300 );
	}
}

void idAI::AddBootMotion( idVec3 &delta ) {
	const float duration = float( Max( 1, spawnArgs.GetInt( "reprisal_boot_duration" ) ) );
	const float before = idMath::ClampFloat( 0, 1, ( bootPushUntil - gameLocal.previousTime ) / duration );
	const float after = idMath::ClampFloat( 0, 1, ( bootPushUntil - gameLocal.time ) / duration );
	if ( before > after ) {
		const idVec3 travel = spawnArgs.GetVector( "reprisal_boot_travel" );
		const float stride = delta * travel;
		// Preserve sideways footwork and sweep the combined motion against the level.
		if ( stride < 0 ) delta -= travel * ( stride / Max( 0.001f, travel.LengthSqr() ) );
		delta += travel * ( before * before - after * after );
	}
	if ( gameLocal.time >= bootPushUntil ) {
		bootPushUntil = 0;
		spawnArgs.Delete( "reprisal_boot_end" );
		spawnArgs.Delete( "reprisal_boot_duration" );
		spawnArgs.Delete( "reprisal_boot_travel" );
	}
}

// A launch is armed only by a real kick or by the preceding contact. The
// saved depth limits a single burst to the original target and two more.
static bool ImpactTarget( const idAI &actor ) {
	const idPlayer *player = gameLocal.GetLocalPlayer();
	const char *type = actor.GetEntityDefName();
	return player && actor.team != player->team && actor.CanTakeLimbWound() && !actor.cinematic &&
	       idStr::Icmpn(type, "monster_boss_", 13) && !actor.spawnArgs.GetBool("boss") &&
	       !actor.spawnArgs.FindKey("reprisal_boss_label") && !actor.spawnArgs.GetBool("reprisal_portal_baron") &&
	       !actor.spawnArgs.GetInt("reprisal_crawl_stage") && !actor.spawnArgs.GetInt("reprisal_trample_down") &&
	       !actor.spawnArgs.GetBool("reprisal_range_disarmed");
}

static const int maxDominoDepth = 2;

void idAI::TrackKickImpact( const idVec3 &direction, int depth ) {
	if ( depth == 0 && health <= 0 && af.IsActive() && !IsHidden() && !gameLocal.isMultiplayer && !gameLocal.inCinematic ) {
		kickDirection = direction;
		kickImpactUntil = gameLocal.time + 650;
		return;
	}
	if ( gameLocal.isMultiplayer || gameLocal.inCinematic || num_cinematics || IsHidden() ||
			health <= 0 || !fl.takedamage || GetBindMaster() || GetPhysics() != &physicsObj ||
			move.moveType != MOVETYPE_ANIM || disableGravity || cinematic ||
			physicsObj.GetLinearVelocity() * direction < MIN_KICK_IMPACT_SPEED ) return;
	// Cinematic bosses and the floor-crawler own their full-body animations.
	// Keep the full counter animation instead of cutting it short on landing.
	if ( spawnArgs.GetInt("rp_action")==response::RECOIL &&
	     gameLocal.time<spawnArgs.GetInt("rp_action_at")+475 ) return;
	if ( !idStr::Icmpn( GetEntityDefName(), "monster_boss_", 13 ) || spawnArgs.GetBool( "reprisal_portal_baron" ) ||
	     spawnArgs.GetInt( "reprisal_crawl_stage" ) || spawnArgs.GetInt( "reprisal_trample_down" ) ||
	     spawnArgs.GetInt( "reprisal_trample_rise" ) ) return;
	const float side = direction * (viewAxis[1] * physicsObj.GetGravityAxis());
	const char *pose = "pain_chest";
	if ( idMath::Fabs( side ) > 0.55f ) {
		const char *arm = side > 0 ? "pain_right_arm" : "pain_left_arm";
		if ( animator.GetAnim( arm ) ) pose = arm;
	}
	if ( !animator.GetAnim( pose ) ) pose = "pain";
	if ( animator.GetAnim( pose ) && StartCombatReaction( pose, 840 ) ) {
		spawnArgs.SetInt( "reprisal_kick_stagger_at", gameLocal.time );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Kick stagger %s %s\n", GetName(), pose );
	}
	if ( depth < 0 && idStr::Icmp( spawnArgs.GetString( "scriptobject" ), "monster_zombie_security_pistol" ) ) return;
	if ( depth >= 0 && !ImpactTarget(*this) ) return;
	spawnArgs.SetInt( "reprisal_impact_depth", depth );
	spawnArgs.Delete( "reprisal_impact_dummy" );
	kickDirection = direction;
	kickImpactUntil = gameLocal.time + 650;
}

bool idAI::PassKickImpact( idAI &next, const idVec3 &direction, float speed, int depth ) {
	if ( &next == this || !ImpactTarget(next) || depth >= maxDominoDepth || next.kickImpactUntil > gameLocal.time ||
	     next.spawnArgs.GetInt("reprisal_impact_cooldown") > gameLocal.time ) return false;
	const float mass = next.physicsObj.GetMass();
	if ( mass > 230.0f || next.spawnArgs.GetBool("big_monster") ) {
		next.StartCombatReaction( "pain_chest", 380 );
		return false;
	}
	const idVec3 up = -next.physicsObj.GetGravityNormal();
	idVec3 away = direction - up * (up * direction);
	if ( away.Normalize() < .5f ) return false;
	const float transfer = idMath::ClampFloat(150.0f,520.0f,speed * .80f * Min(1.0f,150.0f/Max(1.0f,mass)));
	next.physicsObj.SetLinearVelocity( away * transfer + up * (120.0f + transfer * .17f) );
	next.physicsObj.Activate();
	next.spawnArgs.Delete("reprisal_hook_tug");
	next.spawnArgs.SetBool("reprisal_hook_stop", true);
	next.TrackKickImpact( away, depth + 1 );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Domino %s -> %s depth %d speed %.1f\n", GetName(), next.GetName(), depth+1, transfer );
	return true;
}

// Lethal hits use the real articulated bodies and their collision callbacks.
// Never forward an ordinary ragdoll bounce, a secondary limb or a floor hit.
bool idAI::Collide( const trace_t &hit, const idVec3 &velocity ) {
	const bool stop = idActor::Collide( hit, velocity );
	// A hard wall contact can also come from an external impulse. Ignore
	// settling bounces, limbs, floor contacts and the kick path handled below.
	if ( !kickImpactUntil && -(velocity*hit.c.normal)>205.0f && hit.c.entityNum==ENTITYNUM_WORLD &&
	     !gameLocal.isMultiplayer && gameLocal.world && !IsHidden() && !gameLocal.inCinematic &&
	     !cinematic && !num_cinematics && !renderEntity.burnedParts && spawnArgs.GetBool("bleed","1") &&
	     health<spawnArgs.GetInt("health","1") && gameLocal.time>=spawnArgs.GetInt("reprisal_injury_transfer") &&
	     idMath::Fabs(hit.c.normal*GetPhysics()->GetGravityNormal())<.38f &&
	     (hit.c.point-GetPhysics()->GetAbsBounds().GetCenter()).LengthSqr()<Square(31.0f) ) {
		gameLocal.world->WallImpact(hit.c.point+hit.c.normal*6,hit.c.normal,GetPhysics()->GetGravityNormal(),entityNumber,this,&velocity);
		spawnArgs.SetInt("reprisal_injury_transfer",gameLocal.time+1150);
	}
	if ( !kickImpactUntil || health > 0 || !af.IsActive() || IsHidden() || gameLocal.inCinematic ||
	     gameLocal.time >= kickImpactUntil || hit.c.normal * kickDirection > -.35f ) return stop;
	const float speed = -(velocity * hit.c.normal);
	if ( speed < MIN_KICK_IMPACT_SPEED ) return stop;
	idEntity *other = gameLocal.entities[hit.c.entityNum];
	if ( other && other->IsType(idAFAttachment::Type) ) other = static_cast<idAFAttachment *>(other)->GetBody();
	if ( !other || other == this ) return stop;
	if ( other->IsType(idAI::Type) ) {
		if ( PassKickImpact( *static_cast<idAI *>(other), kickDirection, speed, 0 ) ) kickImpactUntil = 0;
	} else if ( (hit.c.contents & CONTENTS_SOLID) && (other == gameLocal.world ||
	            other->IsType(idDoor::Type) || other->IsType(idStaticEntity::Type)) &&
	            idMath::Fabs(hit.c.normal * af.GetPhysics()->GetGravityNormal()) < .40f ) {
		kickImpactUntil = 0;
		if ( gameLocal.world && spawnArgs.GetBool("bleed","1") )
			gameLocal.world->WallImpact( hit.c.point + hit.c.normal * 6.0f, hit.c.normal, af.GetPhysics()->GetGravityNormal(), entityNumber, this, &velocity );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Wall impact ragdoll %s speed %.1f\n", GetName(), speed );
	}
	return stop;
}

// Some AF definitions mask living characters out of their physical contacts.
// Sweep the moving pelvis only during a fatal launch. Do not change the
// permanent collision mask or push a target behind the first obstruction.
void idAI::RunLaunchedRagdoll() {
	if ( gameLocal.time >= kickImpactUntil || !af.IsActive() || IsHidden() || gameLocal.inCinematic || health > 0 ) {
		kickImpactUntil = 0;
		RunPhysics();
		return;
	}
	idPhysics_AF *body = af.GetPhysics();
	const idVec3 from = body->GetOrigin();
	const idMat3 axis = body->GetAxis();
	const float speed = body->GetLinearVelocity() * kickDirection;
	RunPhysics();
	if ( !kickImpactUntil || speed < MIN_KICK_IMPACT_SPEED || !af.IsActive() ) return;
	const idVec3 to = body->GetOrigin();
	if ( (to - from) * kickDirection <= 0.0f || (to-from).LengthSqr() > Square(72.0f) ) return;
	trace_t contact;
	gameLocal.clip.Translation( contact, from, to, body->GetClipModel(), axis, MASK_MONSTERSOLID, this );
	if ( contact.fraction >= 1.0f || contact.c.normal * kickDirection > -.35f ) return;
	idEntity *hit = gameLocal.entities[contact.c.entityNum];
	if ( !hit || !hit->IsType(idAI::Type) ) return;
	kickImpactUntil = 0;
	if ( !PassKickImpact( *static_cast<idAI *>(hit), kickDirection, speed, 0 ) ) return;
	for ( int i=0; i<body->GetNumBodies(); ++i ) {
		const idVec3 v = body->GetLinearVelocity(i);
		const float excess = v * kickDirection - 40.0f;
		if ( excess > 0.0f ) body->SetLinearVelocity( v - kickDirection * excess, i );
	}
}

void idAI::CheckKickImpact() {
	const int depth = spawnArgs.GetInt( "reprisal_impact_depth", "-1" );
	if ( gameLocal.time >= kickImpactUntil || health <= 0 || IsHidden() || gameLocal.inCinematic || GetBindMaster() ) {
		kickImpactUntil = 0;
		return;
	}
	const monsterImpact_t impact = physicsObj.GetAirImpact();
	if ( impact.speed < MIN_KICK_IMPACT_SPEED || impact.contact.normal * kickDirection > -0.35f ) {
		if ( physicsObj.OnGround() ) {
			kickImpactUntil = 0;
			if ( depth > 0 ) BeginImpactFall( kickDirection * 124.0f );
		}
		return;
	}
	kickImpactUntil = 0;
	const contactInfo_t &contact = impact.contact;
	idEntity *other = gameLocal.entities[contact.entityNum];
	if ( other && other->IsType( idAFAttachment::Type ) ) other = static_cast<idAFAttachment *>(other)->GetBody();
	if ( !other || other == this ) return;
	const idVec3 down = physicsObj.GetGravityNormal();
	const char *sound;
	if ( other->IsType( idAI::Type ) ) {
		idAI &struck = *static_cast<idAI *>(other);
		if ( !ImpactTarget( struck ) ) return;
		if ( depth >= 0 ) {
			spawnArgs.SetInt( "reprisal_impact_cooldown", gameLocal.time + 850 );
			PassKickImpact( struck, kickDirection, impact.speed, depth );
			if ( !BeginImpactFall( down * 60.0f - kickDirection * 70.0f ) ) StartCombatReaction( "pain_chest", 690 );
		} else {
			// Preserve the original light kick on a pistol guard.
			if ( !struck.StartCombatReaction( "pain_chest", 640 ) ) return;
			StartCombatReaction( "pain_chest", 640 );
			const float mass = idMath::ClampFloat( 1.0f, 125.0f, struck.GetPhysics()->GetMass() );
			struck.ApplyImpulse( this, 0, contact.point, (kickDirection * 90.0f - down * 45.0f) * mass );
		}
		sound = "player_sounds_thud";
	} else {
		const bool door = other->IsType( idDoor::Type );
		if ( !(contact.contents & CONTENTS_SOLID) || (contact.entityNum != ENTITYNUM_WORLD && !door &&
		     !other->IsType(idStaticEntity::Type)) ) return;
		if ( depth >= 0 && spawnArgs.GetBool("bleed","1") && gameLocal.world ) {
			const idVec3 center = physicsObj.GetAbsBounds().GetCenter() - down * 6.0f;
			gameLocal.world->WallImpact( center, contact.normal, down, entityNumber, this );
			if ( g_bloodEffects.GetBool() ) corpseGore::EmitDrops( "reprisal_blood_ribbon", center + kickDirection * 10, contact.normal - down*.4f, entityNumber ^ gameLocal.time );
		}
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Wall impact %s speed %.1f depth %d\n", GetName(), impact.speed, depth );
		// A light tap, a moving door and a glancing blow keep the normal
		// response. Only a solid broadside arrests a living imp in flight.
		const bool slam = depth >= 0 && !door && !other->GetBindMaster() && !cinematic &&
			!idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_imp") &&
			idMath::Fabs(contact.normal*down)<.32f && impact.speed>=155.0f &&
			af.IsLoaded() && animator.GetAnim("af_pose") && animator.GetAnim("idle");
		if ( slam && StartCombatReaction("pain_chest",540) ) {
			const float force = idMath::ClampFloat(0,1,(impact.speed-155.0f)/395.0f);
			spawnArgs.SetInt("reprisal_imp_contact_end",gameLocal.time+128);
			spawnArgs.SetVector("reprisal_imp_contact_normal",contact.normal);
			spawnArgs.SetFloat("reprisal_imp_contact_speed",70.0f+50.0f*force);
			physicsObj.SetLinearVelocity(down*18.0f);
			animator.ForceUpdate();
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Imp wall catch %s speed %.0f\n", GetName(),impact.speed);
		} else if ( depth < 0 || !BeginImpactFall( down * 140.0f + contact.normal * 54.0f ) ) {
			if ( !StartCombatReaction( "pain_chest", 1080 ) ) return;
			wallKneelAt = gameLocal.time + 110;
			const idVec3 velocity = physicsObj.GetLinearVelocity();
			if ( velocity * down < 0.0f ) physicsObj.SetLinearVelocity( velocity - down * (velocity * down) );
		}
		const int surface = contact.material ? contact.material->GetSurfaceType() : SURFTYPE_NONE;
		// Many original doorframe shaders have no explicit surface type.
		const char *material = contact.material ? contact.material->GetName() : "";
		const bool doorFrame = door || idStr::FindText( material, "textures/base_door/", false ) == 0 ||
			idStr::FindText( material, "doorframe", false ) >= 0 ||
			idStr::FindText( other->spawnArgs.GetString( "model" ), "doorframe", false ) >= 0;
		const bool metal = surface == SURFTYPE_METAL || surface == SURFTYPE_RICOCHET || ( surface == SURFTYPE_NONE && doorFrame );
		sound = metal ? "smallpanel_impact" : "solid_impact";
	}

	idSoundEmitter *emitter = gameSoundWorld->AllocSoundEmitter();
	const soundShaderParms_t parms = {};
	emitter->UpdateEmitter( contact.point, 0, &parms );
	emitter->StartSound( declManager->FindSound( sound ), SND_CHANNEL_BODY );
	emitter->Free( false );
}

// The range stages takeoff. The same imp torso script controls the
// wind-up, attack window, velocity and landing. Never synthesize a block.
bool idAI::RangeLeapStep() {
	idPlayer *marine=gameLocal.GetLocalPlayer();
	const int now=gameLocal.time;
	const int start=spawnArgs.GetInt("reprisal_trial_flight","-1");
	if ( !marine || marine->health<=0 || health<spawnArgs.GetInt("health") || !CanTakeLimbWound() ||
	     AttackInterrupted() || (start>=0 && (now-start>2500 || (now-start>160 &&
	     idStr::Icmp(GetAnimState(ANIMCHANNEL_TORSO),"Torso_LeapAttack")))) ) {
		spawnArgs.Delete("reprisal_trial_leap");
		spawnArgs.Delete("reprisal_impact_dummy");
		return false;
	}
	if ( start<0 ) {
		idVec3 to=marine->GetPhysics()->GetOrigin()-physicsObj.GetOrigin();
		const float range=to.LengthFast();
		if ( !physicsObj.OnGround() || range>395 || range<100 || idMath::Fabs(to.y)>110 ||
		     (marine->viewAngles.ToForward()*to)>-.83f*range || !CanSee(marine,false) ) return false;
		idVec3 *v=reinterpret_cast<idVec3 *>(scriptObject.GetVariable("jumpVelocity",ev_vector));
		spawnArgs.Delete("reprisal_impact_dummy");
		if ( !v || !scriptObject.GetFunction("Torso_LeapAttack") ) {
			spawnArgs.Delete("reprisal_trial_leap");
			return false;
		}
		StopMove(MOVE_STATUS_DONE);
		SetEnemy(marine);
		Event_SetAngles(idAngles(0,to.ToYaw(),0));
		const float flight=Max(.36f,range/630.f);
		*v=to/flight-physicsObj.GetGravity()*(.5f*flight);
		// The waiting dummy uses a full-body idle, which otherwise masks
		// the script's torso and leg tracks even when the attack is armed.
		animator.Clear(ANIMCHANNEL_ALL,now,105);
		SetAnimState(ANIMCHANNEL_TORSO,"Torso_LeapAttack",4);
		spawnArgs.SetInt("reprisal_trial_flight",now);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Range leap %s at %d, speed %.1f\n",GetName(),now,v->Length());
	}
	UpdateAnimState();
	physicsObj.SetDelta(vec3_origin);
	physicsObj.ForceDeltaMove(false);
	RunPhysics();
	AI_ONGROUND=physicsObj.OnGround();
	if ( attack.Length() && TestMelee() ) DirectDamage(attack,marine);
	return true;
}

bool idAI::CounterPounce( const idPlayer *defender ) {
	if ( cinematic || team==defender->team || spawnArgs.GetBool("boss") || spawnArgs.GetBool("big_monster") ||
	     attack.Icmp("melee_impLeapAttack") || enemy.GetEntity()!=defender ||
	     idStr::Icmp(spawnArgs.GetString("scriptobject"),"monster_demon_imp") || GetBindMaster() ||
	     GetPhysics()!=&physicsObj || move.moveType!=MOVETYPE_ANIM || !StartCombatReaction("pain_chest",760) ) return false;
	const idVec3 down=physicsObj.GetGravityNormal();
	idVec3 away=physicsObj.GetOrigin()-defender->GetPhysics()->GetOrigin();
	away-=down*(away*down);
	if ( away.Normalize()<.01f ) away=defender->viewAngles.ToForward();
	disableGravity=false;
	physicsObj.SetLinearVelocity(away*145.f-down*48.f);
	spawnArgs.SetInt("reprisal_parried_at",gameLocal.time);
	spawnArgs.SetInt("reprisal_imp_contact_end",gameLocal.time+128);
	spawnArgs.SetVector("reprisal_imp_contact_normal",away);
	spawnArgs.SetFloat("reprisal_imp_contact_speed",235.f);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Imp pounce counter %s at %d\n",GetName(),gameLocal.time);
	return true;
}

bool idAI::ParryMelee( const idPlayer *defender ) {
	if ( team == defender->team ) return false;
	if ( spawnArgs.GetInt( "reprisal_crawl_stage" ) ) {
		spawnArgs.SetBool( "reprisal_crawl_parried", true );
		return true;
	}
	// Do not consume a daze, a pin, or a recovery with a second parry.
	if ( AttackInterrupted() || spawnArgs.GetBool("boss") || spawnArgs.GetBool("big_monster") ) return false;
	const bool open=CanGloryStagger() && physicsObj.OnGround();
	if ( !StartCombatReaction("pain_chest",open?1260:760) ) return false;
	if ( open ) {
		idVec3 away=physicsObj.GetOrigin()-defender->GetPhysics()->GetOrigin(); away.z=0;
		if ( away.Normalize()>.01f ) physicsObj.SetLinearVelocity(away*82.f+idVec3(0,0,45));
		spawnArgs.SetInt("reprisal_open_guard",gameLocal.time+1000);
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Perfect guard %s %d\n",GetName(),open);
	return true;
}

bool idAI::CanContinueImpThrow() {
	idActor *opponent = enemy.GetEntity();
	return !gameLocal.isMultiplayer && !gameLocal.inCinematic && !cinematic && !IsHidden() && health > 0 &&
		!AttackInterrupted() && !impThrowInterrupted && !( spawnArgs.GetInt( "remake_sever_mask" ) & (2|(1<<16)) ) &&
		opponent && opponent->health > 0 && !opponent->IsHidden() && CanSee( opponent, false );
}

idProjectile *idAI::HeldFireballOnShot( const idProjectile *shot, const idVec3 &shotCenter, const idVec3 &direction, trace_t &hit ) const {
	idProjectile *ball = projectile.GetEntity();
	if ( !ball || health <= 0 || ball->GetBindMaster() != this ||
	     idStr::Icmp( ball->GetEntityDefName(), "projectile_impfireball" ) ) return NULL;

	// A swept bullet can graze an arm before its centerline reaches the visible orb.
	// Recheck only that short segment with a point trace through the scene, including the imp's posed skin.
	const idBounds &bounds = ball->GetPhysics()->GetAbsBounds();
	const float radius = bounds.GetRadius( bounds.GetCenter() );
	const float margin = radius + shot->GetPhysics()->GetBounds().GetRadius() + 1.0f;
	const idVec3 delta = bounds.GetCenter() - shotCenter;
	const float along = delta * direction;
	if ( along < -margin || (delta - direction * along).LengthSqr() > radius * radius ) return NULL;
	const idVec3 start = shotCenter - direction * margin;
	const idVec3 end = shotCenter + direction * (along + margin);
	if ( !gameLocal.clip.TracePoint( hit, start, end, MASK_SHOT_RENDERMODEL, shot ) ||
	     hit.c.entityNum != ball->entityNumber ) return NULL;
	return ball;
}

bool idAI::BreakHeldFireball( idProjectile *ball ) {
	if ( projectile.GetEntity() != ball || ball->GetBindMaster() != this ||
			idStr::Icmp( spawnArgs.GetString( "scriptobject" ), "monster_demon_imp" ) ) return false;
	projectile = NULL;
	impThrowInterrupted = true;
	const bool left = ball->GetBindJoint() == animator.GetJointHandle( "LMissile" );
	StartCombatReaction( left ? "pain_left_arm" : "pain_right_arm", 680 );
	return true;
}

/*
=====================
idAI::BeginAttack
=====================
*/
void idAI::BeginAttack( const char *name ) {
	if ( AttackInterrupted() ) return;
	attack = name;

	if (attack.Length() && gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isServer) {
		const idDeclEntityDef *meleeDef = gameLocal.FindEntityDef( attack, false );
		if ( !meleeDef ) {
			gameLocal.Error( "Unknown damage def '%s' on '%s'", attack.c_str(), this->name.c_str() );
		}
		currentAttackDefNum = meleeDef->Index();
	}


	lastAttackTime = gameLocal.time;
}

/*
=====================
idAI::EndAttack
=====================
*/
void idAI::EndAttack( void ) {
	attack = "";
	currentAttackDefNum = -1; 
}

/*
=====================
idAI::CreateProjectile
=====================
*/
idProjectile *idAI::CreateProjectile( const idVec3 &pos, const idVec3 &dir ) {
	idEntity *ent;
	const char *clsname;

	if ( !projectile.GetEntity() ) {

		if (gameLocal.mpGame.IsGametypeCoopBased() && g_clientsideDamage.GetBool()) {
			idDict			args;
			args.Clear();
			args.Copy(*projectileDef);
			args.Set("clientside", "1");
			gameLocal.SpawnEntityDef( args, &ent, false , true );
		} else {
			gameLocal.SpawnEntityDef( *projectileDef, &ent, false );
		}
		if ( !ent ) {
			clsname = projectileDef->GetString( "classname" );
			gameLocal.Error( "Could not spawn entityDef '%s'", clsname );
		}

		if ( !ent->IsType( idProjectile::Type ) ) {
			clsname = ent->GetClassname();
			gameLocal.Error( "'%s' is not an idProjectile", clsname );
		}
		projectile = ( idProjectile * )ent;
	}
	if (g_clientsideDamage.GetBool() && gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased()) {
		projectile.GetEntity()->allowClientsideThink = true;
	}
	projectile.GetEntity()->Create( this, pos, dir );

	return projectile.GetEntity();
}

/*
=====================
idAI::RemoveProjectile
=====================
*/
void idAI::RemoveProjectile( void ) {
	if ( projectile.GetEntity() ) {
		if (gameLocal.mpGame.IsGametypeCoopBased() && gameLocal.isClient && projectile.GetEntity()->clientsideNode.InList()) {
			projectile.GetEntity()->CS_PostEventMS( &EV_Remove, 0 );
		} else {
			projectile.GetEntity()->PostEventMS( &EV_Remove, 0 );
		}
		projectile = NULL;
	}
}

/*
=====================
idAI::CS_LaunchProjectile
=====================
*/

idProjectile *idAI::CS_LaunchProjectile( idVec3 muzzle, idVec3 inidir, idEntity *target, bool clampToAttackCone ) {
	idVec3				dir;
	idVec3				start;
	trace_t				tr;
	idBounds			projBounds;
	float				distance;
	const idClipModel	*projClip;
	float				attack_accuracy;
	float				attack_cone;
	float				projectile_spread;
	float				diff;
	float				angle;
	float				spin;
	idAngles			ang;
	int					num_projectiles;
	int					i;
	idMat3				axis;
	idVec3				tmp;
	idProjectile		*lastProjectile;

	if ( !projectileDef ) {
		gameLocal.Warning( "%s (%s) doesn't have a projectile specified", name.c_str(), GetEntityDefName() );
		return NULL;
	}

	attack_accuracy = spawnArgs.GetFloat( "attack_accuracy", "7" );
	attack_cone = spawnArgs.GetFloat( "attack_cone", "70" );
	projectile_spread = spawnArgs.GetFloat( "projectile_spread", "0" );
	num_projectiles = spawnArgs.GetInt( "num_projectiles", "1" );

	if ( !projectile.GetEntity() ) {
		CreateProjectile( muzzle, inidir );
	}

	if (gameLocal.mpGame.IsGametypeCoopBased() && g_clientsideDamage.GetBool() && !projectile.GetEntity()->clientsideNode.InList()) {
		projectile.GetEntity()->ForceClientsideEntityHack();
	}

	lastProjectile = projectile.GetEntity();

	if ( target != NULL ) {
		tmp = target->GetPhysics()->GetAbsBounds().GetCenter() - muzzle;
		tmp.Normalize();
		axis = tmp.ToMat3();
	} else {
		axis = viewAxis;
	}

	// rotate it because the cone points up by default
	tmp = axis[2];
	axis[2] = axis[0];
	axis[0] = -tmp;

	// make sure the projectile starts inside the monster bounding box
	const idBounds &ownerBounds = physicsObj.GetAbsBounds();
	projClip = lastProjectile->GetPhysics()->GetClipModel();
	projBounds = projClip->GetBounds().Rotate( axis );

	// check if the owner bounds is bigger than the projectile bounds
	if ( ( ( ownerBounds[1][0] - ownerBounds[0][0] ) > ( projBounds[1][0] - projBounds[0][0] ) ) &&
		( ( ownerBounds[1][1] - ownerBounds[0][1] ) > ( projBounds[1][1] - projBounds[0][1] ) ) &&
		( ( ownerBounds[1][2] - ownerBounds[0][2] ) > ( projBounds[1][2] - projBounds[0][2] ) ) ) {
		if ( (ownerBounds - projBounds).RayIntersection( muzzle, viewAxis[ 0 ], distance ) ) {
			start = muzzle + distance * viewAxis[ 0 ];
		} else {
			start = ownerBounds.GetCenter();
		}
	} else {
		// projectile bounds bigger than the owner bounds, so just start it from the center
		start = ownerBounds.GetCenter();
	}

	gameLocal.clip.Translation( tr, start, muzzle, projClip, axis, MASK_SHOT_RENDERMODEL, this );
	muzzle = tr.endpos;

	// set aiming direction
	GetAimDir( muzzle, target, this, dir );
	ang = dir.ToAngles();

	// adjust his aim so it's not perfect.  uses sine based movement so the tracers appear less random in their spread.
	float t = MS2SEC( gameLocal.time + entityNumber * 497 );
	ang.pitch += idMath::Sin16( t * 5.1 ) * attack_accuracy;
	ang.yaw	+= idMath::Sin16( t * 6.7 ) * attack_accuracy;

	if ( clampToAttackCone ) {
		// clamp the attack direction to be within monster's attack cone so he doesn't do
		// things like throw the missile backwards if you're behind him
		diff = idMath::AngleDelta( ang.yaw, current_yaw );
		if ( diff > attack_cone ) {
			ang.yaw = current_yaw + attack_cone;
		} else if ( diff < -attack_cone ) {
			ang.yaw = current_yaw - attack_cone;
		}
	}

	axis = ang.ToMat3();

	float spreadRad = DEG2RAD( projectile_spread );
	for( i = 0; i < num_projectiles; i++ ) {
		// spread the projectiles out
		angle = idMath::Sin( spreadRad * gameLocal.random.RandomFloat() );
		spin = (float)DEG2RAD( 360.0f ) * gameLocal.random.RandomFloat();
		dir = axis[ 0 ] + axis[ 2 ] * ( angle * idMath::Sin( spin ) ) - axis[ 1 ] * ( angle * idMath::Cos( spin ) );
		dir.Normalize();

		// launch the projectile
		if ( !projectile.GetEntity() ) {
			CreateProjectile( muzzle, dir );
		}
		lastProjectile = projectile.GetEntity();
		lastProjectile->Launch( muzzle, dir, vec3_origin );
		projectile = NULL;
	}

	TriggerWeaponEffects( muzzle );

	lastAttackTime = gameLocal.time;

	return lastProjectile;
}

/*
=====================
idAI::LaunchProjectile
=====================
*/
idProjectile *idAI::LaunchProjectile( const char *jointname, idEntity *target, bool clampToAttackCone, bool seated ) {
    if (gameLocal.time<spawnArgs.GetInt("rp_hold_fire")) { RemoveProjectile();return NULL; }
	if ( spawnArgs.GetBool( "reprisal_range_disarmed" ) ) return NULL;
    if(spawnArgs.GetBool("rp_brawler") && target && !gameLocal.inCinematic &&
       (target->GetPhysics()->GetOrigin()-physicsObj.GetOrigin()).LengthSqr()<Square(590.f)) {
        RemoveProjectile();
        if(allowMove && enemy.GetEntity()==target) MoveToEnemy();
        return NULL;
    }
	if ( jointname && !idStr::Icmp(jointname,"RMissile") && spawnArgs.GetInt("reprisal_imp_hand")<0 ) return NULL;
	const char *broken = spawnArgs.GetString( "reprisal_broken_cannon" );
	if ( *broken && jointname && !idStr::Icmp( broken, jointname ) ) {
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "%s: suppressed %s\n", GetName(), jointname );
		return NULL;
	}
	const bool drill = spawnArgs.GetBool( "reprisal_range_pistol" );
	if ( drill ) {
		if ( spawnArgs.GetInt( "reprisal_range_rounds" ) <= 0 ) {
			if ( gameLocal.time < spawnArgs.GetInt( "reprisal_range_reload" ) ) return NULL;
			spawnArgs.SetInt( "reprisal_range_rounds", spawnArgs.GetInt( "reprisal_range_clip" ) );
		}
	}
	if ( (!seated && AttackInterrupted()) || impThrowInterrupted ) return NULL;
	if ( jointname && !idStr::Icmp( jointname, "LMissile" ) &&
	     !idStr::Icmp( spawnArgs.GetString( "scriptobject" ), "monster_demon_imp" ) &&
	     ( !CanContinueImpThrow() || !projectile.GetEntity() || projectile.GetEntity()->GetBindMaster() != this ||
	       projectile.GetEntity()->GetBindJoint() != animator.GetJointHandle( "LMissile" ) ) ) {
		RemoveProjectile();
		return NULL;
	}
	idVec3				muzzle;
	idVec3				dir;
	idVec3				start;
	trace_t				tr;
	idBounds			projBounds;
	float				distance;
	const idClipModel	*projClip;
	float				attack_accuracy;
	float				attack_cone;
	float				projectile_spread;
	float				diff;
	float				angle;
	float				spin;
	idAngles			ang;
	int					num_projectiles;
	int					i;
	idMat3				axis;
	idVec3				tmp;
	idProjectile		*lastProjectile;

	const int coverRole = spawnArgs.GetInt( "reprisal_cover_role" );
	if ( coverRole == 2 || (coverRole == 1 && spawnArgs.GetInt("reprisal_cover_shots") >= (IsCampaignSMGGuard()?6:3)) ) return NULL;
	const bool covering = coverRole == 1;
	const bool machinegun = IsCampaignSMGGuard();
	const int fieldStage=spawnArgs.GetInt("rp_stage");
	const bool blindFire=fieldStage==RP_COVER_BLIND;
	const bool exercise=fieldStage==RP_COVER_BURST || blindFire || fieldStage==RP_COVER_RETREAT;
	if ( spawnArgs.FindKey("reprisal_guard") && !exercise ) return NULL;
	const int pairStage = spawnArgs.GetInt( "reprisal_pair_stage" );
	if ( pairStage ) {
		if ( !target || target != enemy.GetEntity() || !target->IsType(idPlayer::Type) ) return NULL;
		const int rounds = spawnArgs.GetInt( "reprisal_pair_rounds" );
		if ( pairStage == PAIR_PISTOL ) {
			if ( rounds || !AI_ENEMY_VISIBLE || !ShieldPairRifleInCover(gameLocal.FindEntity(spawnArgs.GetString("reprisal_pair_peer"))) ) return NULL;
		} else if ( pairStage != PAIR_FIRE || rounds >= 3 ) {
			return NULL;
		}
	}
	const bool aimedRifle = machinegun && !seated && !covering && clampToAttackCone && !num_cinematics && !gameLocal.inCinematic &&
	                       target && target == enemy.GetEntity() && target->IsType( idPlayer::Type );
	// A guard can keep firing while backpedalling. The live barrel trace and
	// attack cone below still veto fire into scenery or across a squadmate.
	const bool peek = exercise || (aimedRifle && !AI_ENEMY_VISIBLE && !pairStage &&
	                  !idStr::Icmpn(animator.CurrentAnim(ANIMCHANNEL_TORSO)->AnimName(),"rotout",6));
	if ( aimedRifle && ( (!AI_ENEMY_VISIBLE && !peek) || target->health<=0 || target->IsHidden() ||
	     target->fl.notarget || gameLocal.time-lastAttackTime<105 ) ) return NULL;
	const idVec3 coverAim = covering ? spawnArgs.GetVector("reprisal_cover_aim") : vec3_origin;
	if ( !projectileDef ) {
		gameLocal.Warning( "%s (%s) doesn't have a projectile specified", name.c_str(), GetEntityDefName() );
		return NULL;
	}

	const bool plasmaRifle = spawnArgs.GetBool( "reprisal_plasma_rifle" );
	if ( plasmaRifle && !seated && !PlasmaRifleReady( jointname ) ) return NULL;

	const int pod = LauncherSide( jointname );
	if ( pod >= 0 ) {
		const bool skip = !podHP[pod] || podWarning[pod] < 0;
		SetLauncherWarning( pod, 0 );
		if ( skip ) return NULL;
		if ( gameLocal.time - lastPodSound >= 85 ) {
			PlayCombatCue( "snd_attackmissile" );
			lastPodSound = gameLocal.time;
		}
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Revenant %s fired %s launcher\n", GetName(), pod ? "right" : "left" );
	}
	attack_accuracy = spawnArgs.GetFloat( "attack_accuracy", "7" );
	attack_cone = spawnArgs.GetFloat( "attack_cone", "70" );
	projectile_spread = spawnArgs.GetFloat( "projectile_spread", "0" );
	const float fan = spawnArgs.GetFloat( "reprisal_plasma_fan" );
	num_projectiles = fan > 0 ? 3 : spawnArgs.GetInt( "num_projectiles", "1" );

	GetMuzzle( jointname, muzzle, axis );

	if ( !projectile.GetEntity() ) {
		CreateProjectile( muzzle, axis[ 0 ] );
	}

	if (gameLocal.mpGame.IsGametypeCoopBased() && g_clientsideDamage.GetBool() && !projectile.GetEntity()->clientsideNode.InList()) {
		projectile.GetEntity()->ForceClientsideEntityHack();
	}

	lastProjectile = projectile.GetEntity();

	if ( covering || target != NULL ) {
		tmp = (covering ? coverAim : target->GetPhysics()->GetAbsBounds().GetCenter()) - muzzle;
		tmp.Normalize();
		axis = tmp.ToMat3();
	} else {
		axis = viewAxis;
	}

	// rotate it because the cone points up by default
	tmp = axis[2];
	axis[2] = axis[0];
	axis[0] = -tmp;

	// make sure the projectile starts inside the monster bounding box
	const idBounds &ownerBounds = physicsObj.GetAbsBounds();
	projClip = lastProjectile->GetPhysics()->GetClipModel();
	projBounds = projClip->GetBounds().Rotate( axis );

	// check if the owner bounds is bigger than the projectile bounds
	if ( ( ( ownerBounds[1][0] - ownerBounds[0][0] ) > ( projBounds[1][0] - projBounds[0][0] ) ) &&
		( ( ownerBounds[1][1] - ownerBounds[0][1] ) > ( projBounds[1][1] - projBounds[0][1] ) ) &&
		( ( ownerBounds[1][2] - ownerBounds[0][2] ) > ( projBounds[1][2] - projBounds[0][2] ) ) ) {
		if ( (ownerBounds - projBounds).RayIntersection( muzzle, viewAxis[ 0 ], distance ) ) {
			start = muzzle + distance * viewAxis[ 0 ];
		} else {
			start = ownerBounds.GetCenter();
		}
	} else {
		// projectile bounds bigger than the owner bounds, so just start it from the center
		start = ownerBounds.GetCenter();
	}

	gameLocal.clip.Translation( tr, start, muzzle, projClip, axis, MASK_SHOT_RENDERMODEL, this );
	muzzle = tr.endpos;

	// set aiming direction
	if ( blindFire ) {
		dir=spawnArgs.GetVector("rp_memory")-muzzle;
		if ( dir.Normalize()<127 || dir*viewAxis[0]<.73f || muzzle.z-physicsObj.GetOrigin().z<64.f ) {
			RemoveProjectile();
			return NULL;
		}
		// Irregular, deliberately imprecise sweep across the last sighting.
		dir=dir*idAngles(0,spawnArgs.GetFloat("rp_sweep"),0).ToMat3();
		attack_accuracy=4.8f;
	} else if ( covering ) {
		dir = coverAim - muzzle;
		dir.Normalize();
		trace_t check;
		gameLocal.clip.TracePoint(check,muzzle,coverAim+dir*6.f,MASK_SHOT_BOUNDINGBOX,this);
		idEntity *block=check.fraction<1 ? gameLocal.GetTraceEntity(check) : NULL;
		if ( block && block->IsType(idActor::Type) && static_cast<idActor*>(block)->team==team ) {
			RemoveProjectile();
			return NULL;
		}
		attack_accuracy = 0.0f;
	} else {
		bool clear;
		if ( peek ) {
			// A scripted corner lean can expose the barrel before the eyes.
			// Require a real intersection with the player from the clipped muzzle.
			const idVec3 chest=target->GetPhysics()->GetAbsBounds().GetCenter();
			const int mask=exercise && spawnArgs.GetBool("reprisal_glass_drill")?MASK_SHOT_BOUNDINGBOX:MASK_SHOT_BOUNDINGBOX|CONTENTS_RENDERMODEL;
			gameLocal.clip.Translation(tr,muzzle,chest,projClip,axis,mask,this);
			clear=tr.fraction<1.f && tr.c.entityNum==target->entityNumber;
			dir=chest-muzzle;
			if ( exercise && !clear ) {
				const idVec3 eye=static_cast<idPlayer*>(target)->GetEyePosition();
				gameLocal.clip.Translation(tr,muzzle,eye,projClip,axis,mask,this);
				clear=tr.fraction<1.f && tr.c.entityNum==target->entityNumber;
				dir=eye-muzzle;
			}
			dir.Normalize();
		} else {
			clear=GetAimDir( muzzle, target, this, dir );
		}
		if ( aimedRifle && ( !clear || idMath::Fabs( idMath::AngleDelta( dir.ToYaw(), current_yaw ) ) > Min( 35.0f, attack_cone ) ) ) {
			RemoveProjectile();
			if ( !pairStage && !peek && !clear && allowMove && aas && gameLocal.time >= spawnArgs.GetInt( "reprisal_smg_seek_until" ) ) {
				const int firing = GetAnim( ANIMCHANNEL_LEGS, "range_attack_loop" );
				if ( firing ) MoveToAttackPosition( target, firing );
				spawnArgs.SetInt( "reprisal_smg_seek_until", gameLocal.time + 480 );
			}
			return NULL;
		}
	}
	ang = dir.ToAngles();

	// adjust his aim so it's not perfect.  uses sine based movement so the tracers appear less random in their spread.
	float t = MS2SEC( gameLocal.time + entityNumber * 497 );
	if ( spawnArgs.GetInt("reprisal_sensory_loss")==WEAK_EYE ) {
		const int round=spawnArgs.GetInt("reprisal_wild_round");
		spawnArgs.SetInt("reprisal_wild_round",round+1);
		const float phase=(gameLocal.time+entityNumber*103)*.0063f;
		ang.yaw+=(round%2?1.f:-1.f)*(12.f+7.f*idMath::Sin(phase));
		ang.pitch+=8.f*idMath::Cos(phase*.67f);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Blind discharge %s\n",GetName());
	}
	ang.pitch += idMath::Sin16( t * 5.1 ) * attack_accuracy;
	ang.yaw	+= idMath::Sin16( t * 6.7 ) * attack_accuracy;

	if ( clampToAttackCone ) {
		// clamp the attack direction to be within monster's attack cone so he doesn't do
		// things like throw the missile backwards if you're behind him
		diff = idMath::AngleDelta( ang.yaw, current_yaw );
		if ( diff > attack_cone ) {
			ang.yaw = current_yaw + attack_cone;
		} else if ( diff < -attack_cone ) {
			ang.yaw = current_yaw - attack_cone;
		}
	}

	axis = ang.ToMat3();

	// The first ball identifies its two siblings even after a save or the Baron's death.
	const int volleyId = fan > 0 ? gameLocal.GetSpawnId( lastProjectile ) : 0;
	bool launched = false;
	float spreadRad = DEG2RAD( projectile_spread );
	for( i = 0; i < num_projectiles; i++ ) {
		idVec3 launch = muzzle;
		if ( fan > 0 ) {
			// The ball already in the hand is the center shot. The two side shots
			// leave on the same animation frame and at the same elevation.
			dir = axis[0];
			if ( i != 0 ) {
				const int side = i == 1 ? -1 : 1;
				idAngles aim = ang;
				aim.yaw += side * fan;
				dir = aim.ToForward();
				const idVec3 edge = muzzle + axis[1] * (side * (2.0f * projClip->GetBounds().GetRadius() + 1.0f));
				gameLocal.clip.Translation( tr, muzzle, edge, projClip, projClip->GetAxis(), MASK_SHOT_RENDERMODEL, this );
				launch = tr.endpos;
			}
		} else {
			angle = idMath::Sin( spreadRad * gameLocal.random.RandomFloat() );
			spin = (float)DEG2RAD( 360.0f ) * gameLocal.random.RandomFloat();
			dir = axis[0] + axis[2] * (angle * idMath::Sin( spin )) - axis[1] * (angle * idMath::Cos( spin ));
			dir.Normalize();
		}

		if ( blindFire ) {
			gameLocal.clip.Translation(tr,launch,launch+dir*680.f,projClip,projClip->GetAxis(),
			                           MASK_SHOT_BOUNDINGBOX|CONTENTS_RENDERMODEL,this);
			idEntity *block=tr.fraction<1.f?gameLocal.GetTraceEntity(tr):NULL;
			if ( block && block!=target && block->IsType(idActor::Type) ) continue;
		}
		if ( exercise ) {
			gameLocal.clip.Translation(tr,launch,launch+dir*80.f,projClip,projClip->GetAxis(),
			                           MASK_SHOT_BOUNDINGBOX|CONTENTS_RENDERMODEL,this);
			if ( tr.fraction<1.f && tr.c.entityNum!=target->entityNumber ) continue;
		}
		if ( pairStage ) {
			// Check the real barrel, the player's current position and the actual scattered shot.
			// A colleague crossing the muzzle after the first round can interrupt this burst.
			const idPlayer &marine = *static_cast<const idPlayer *>( target );
			if ( !ShieldPairLane( launch, marine ) ) continue;
			const float distance = (marine.GetPhysics()->GetAbsBounds().GetCenter() - launch) * dir;
			gameLocal.clip.Translation( tr, launch, launch + dir * Max( 1.0f, distance ), projClip,
			                            projClip->GetAxis(), MASK_SHOT_BOUNDINGBOX | CONTENTS_RENDERMODEL, this );
			if ( tr.fraction < 1.0f && tr.c.entityNum != marine.entityNumber ) continue;
		}
		if ( covering ) {
			// Check each authored pellet from the corrected muzzle. Fire only at the
			// remembered cover, never through an actor or through an open lane.
			const float distance = (coverAim - launch).Length() + 40.0f;
			gameLocal.clip.Translation( tr, launch, launch + dir * distance, projClip, projClip->GetAxis(),
			                            MASK_SHOT_BOUNDINGBOX | CONTENTS_RENDERMODEL, this );
			if ( tr.fraction == 1.0f || (tr.endpos - coverAim).LengthSqr() > Square(72.0f) ||
			     !ZSecCoverSurface( tr.c.entityNum ) ) continue;
		}
		if ( !projectile.GetEntity() ) CreateProjectile( launch, dir );
		lastProjectile = projectile.GetEntity();
		if ( volleyId ) lastProjectile->spawnArgs.SetInt( "reprisal_baron_volley", volleyId );
		lastProjectile->Launch( launch, dir, vec3_origin );
		launched = true;
		projectile = NULL;
	}
	if ( exercise ) {
		if ( !launched ) { RemoveProjectile(); return NULL; }
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Rifle %d fired %d from %s\n",spawnArgs.GetInt("reprisal_guard"),gameLocal.time,muzzle.ToString(1));
	}
	if ( launched && !gameLocal.isMultiplayer && !drill && !seated && !pairStage && (!exercise || spawnArgs.GetBool("rp_blind_only")) && !covering && !num_cinematics &&
	     !idStr::Icmpn(GetEntityDefName(),"monster_zsec_",13) && target && target==gameLocal.GetLocalPlayer() ) {
		spawnArgs.SetInt("reprisal_mag_used",Min(40,1+spawnArgs.GetInt("reprisal_mag_used")));
	}
	if ( launched && aimedRifle && spawnArgs.FindKey("reprisal_smg_seek_until") ) {
		spawnArgs.Delete("reprisal_smg_seek_until");
	}
	if ( pairStage ) {
		if ( !launched ) { RemoveProjectile(); return NULL; }
		spawnArgs.SetInt( "reprisal_pair_rounds", spawnArgs.GetInt("reprisal_pair_rounds") + 1 );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Shield pair %sshot %d at %d from %s\n",
		     pairStage == PAIR_PISTOL ? "pistol " : "", spawnArgs.GetInt("reprisal_pair_rounds"), gameLocal.time, muzzle.ToString(1) );
	}
	if ( drill && launched ) {
		const int rounds = spawnArgs.GetInt( "reprisal_range_rounds" ) - 1;
		spawnArgs.SetInt( "reprisal_range_rounds", rounds );
		if ( rounds == 0 ) spawnArgs.SetInt( "reprisal_range_reload", gameLocal.time + 1500 );
	}
	// High difficulties favor a second throw. Keep explicit addon overrides,
	// boss patterns and the two cast animations unchanged.
	const int pressure=gameLocal.isMultiplayer || spawnArgs.FindKey("reprisal_double_throw_chance") ||
		spawnArgs.GetInt("reprisal_test_desk") ? 0 : Max(0,CampaignSkill::Tier(g_skill.GetInteger())-2);
	// Only a released right-hand combat shot can arm the follow-up. Store its
	// animation start so a pain, cinematic or leap transition invalidates it.
	if ( launched && jointname && g_debugDamage.GetBool() && spawnArgs.GetInt("reprisal_imp_hand") )
		gameLocal.Printf("Single claw %s %s\n",GetName(),jointname);
	if ( launched && jointname && !idStr::Icmp( jointname, "RMissile" ) &&
	     !idStr::Icmp( spawnArgs.GetString( "scriptobject" ), "monster_demon_imp" ) &&
	     !idStr::Icmp( animator.CurrentAnim( ANIMCHANNEL_TORSO )->AnimName(), "range_attack" ) &&
	     gameLocal.time >= spawnArgs.GetInt( "reprisal_imp_next_double" ) && CanContinueImpThrow() &&
	     gameLocal.random.RandomFloat() < spawnArgs.GetFloat( "reprisal_double_throw_chance", "0.45" )+.05f*pressure ) {
		spawnArgs.SetInt( "reprisal_imp_followup", animator.CurrentAnim( ANIMCHANNEL_TORSO )->GetStartTime() );
		spawnArgs.SetInt( "reprisal_imp_next_double", gameLocal.time + 5000 - 300*pressure );
	}
	if ( launched && volleyId && !idStr::Icmp( jointname, "rmissile" ) &&
	     spawnArgs.GetInt( "reprisal_baron_phase" ) == 2 && gameLocal.random.RandomInt( 3 ) == 0 ) {
		spawnArgs.SetInt( "reprisal_baron_followup", animator.CurrentAnim( ANIMCHANNEL_TORSO )->GetStartTime() );
	}
	if ( covering ) {
		if ( !launched ) {
			RemoveProjectile();
			spawnArgs.SetInt( "reprisal_cover_until", gameLocal.time );
			return NULL;
		}
		spawnArgs.SetInt( "reprisal_cover_shots", spawnArgs.GetInt("reprisal_cover_shots") + 1 );
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Cover round %d by %s\n",spawnArgs.GetInt("reprisal_cover_shots"),GetName());
	}

	if ( launched && *broken ) {
		PlayCombatCue( "snd_attackmissile" );
		if ( g_debugDamage.GetBool() && jointname ) gameLocal.Printf( "%s: fired %s\n", GetName(), jointname );
	}
	if ( machinegun && launched ) PlayCombatCue( declManager->FindSound( "monster_machinegun_fire" ) );
	if ( plasmaRifle && launched ) {
		if ( seated ) PlayCombatCue( "snd_plasma_fire" );
		else PlasmaRifleFired();
	}
	TriggerWeaponEffects( muzzle );

	lastAttackTime = gameLocal.time;

	return lastProjectile;
}

/*
================
idAI::DamageFeedback

callback function for when another entity received damage from this entity.  damage can be adjusted and returned to the caller.

FIXME: This gets called when we call idPlayer::CalcDamagePoints from idAI::AttackMelee, which then checks for a saving throw,
possibly forcing a miss.  This is harmless behavior ATM, but is not intuitive.
================
*/
void idAI::DamageFeedback( idEntity *victim, idEntity *inflictor, int &damage ) {
    if(!gameLocal.isMultiplayer && victim && victim!=this && damage>0 && response::Guard(*this) &&
        victim->IsType(idAI::Type) && static_cast<idAI*>(victim)->team==team && response::Guard(*static_cast<idAI*>(victim))
        && !cinematic && !num_cinematics && !spawnArgs.GetBool("reprisal_range_disarmed")) {
        spawnArgs.SetInt("rp_hold_fire",gameLocal.time+780);
        spawnArgs.SetInt("rp_step_aside",gameLocal.time+1450);
        spawnArgs.SetInt("rp_read",0);
        if (g_debugDamage.GetBool()) gameLocal.Printf("Cease fire %s -> %s\n",GetName(),victim->GetName());
    }
	if ( ( victim == this ) && inflictor->IsType( idProjectile::Type ) ) {
		// monsters only get half damage from their own projectiles
		damage = ( damage + 1 ) / 2;  // round up so we don't do 0 damage

	} else if ( victim == enemy.GetEntity() ) {
		AI_HIT_ENEMY = true;
	}
}

// Both animation contacts and scripted touch attacks go through the same shield test.
bool idAI::ApplyMeleeHit( idEntity *target, const char *damageName, const idDict &meleeDef ) {
	const idVec3 kick = ( viewAxis * physicsObj.GetGravityAxis() ) * meleeDef.GetVector( "kickDir", "0 0 0" );
	if ( target->IsType( idPlayer::Type ) ) {
		const idPlayer::shieldHit_t block = static_cast<idPlayer *>( target )->DamageWithOrigin( this, this, kick, damageName, 1.0f, INVALID_JOINT, NULL );
		if ( block == idPlayer::SHIELD_ABSORB ) {
			// A regular guard still counts as contact. A parried attack stops the combo.
			return !AttackInterrupted();
		}
	} else {
		target->Damage( this, this, kick, damageName, 1.0f, INVALID_JOINT );
	}
	const char *hit = meleeDef.GetString( "snd_hit" );
	if ( *hit ) StartSoundShader( declManager->FindSound( hit ), SND_CHANNEL_DAMAGE, 0, false, NULL );
	return true;
}

/*
=====================
idAI::DirectDamage

Causes direct damage to an entity

kickDir is specified in the monster's coordinate system, and gives the direction
that the view kick and knockback should go
=====================
*/
void idAI::DirectDamage( const char *meleeDefName, idEntity *ent, bool canBeClientDamage ) {
	// This first integration uses server-authoritative combat.
	if ( gameLocal.isClient && gameLocal.mpGame.IsGametypeCoopBased() ) return;
	if ( AttackInterrupted() ) return;
	const idDict *meleeDef;

	meleeDef = gameLocal.FindEntityDefDict( meleeDefName, false );
	if ( !meleeDef ) {
		gameLocal.Error( "Unknown damage def '%s' on '%s'", meleeDefName, name.c_str() );
	}

	if ( !ent->fl.takedamage && (!gameLocal.isClient || gameLocal.mpGame.IsGametypeCoopBased()) ) {
		const idSoundShader *shader = declManager->FindSound(meleeDef->GetString( "snd_miss" ));
		StartSoundShader(shader, SND_CHANNEL_DAMAGE, 0, false, NULL);
		return;
	}

	ApplyMeleeHit( ent, meleeDefName, *meleeDef );

	// end the attack if we're a multiframe attack
	EndAttack();
}

/*
=====================
idAI::TestMelee
=====================
*/
bool idAI::TestMelee( void ) const {
	trace_t trace;
	idActor *enemyEnt = enemy.GetEntity();

	if ( !enemyEnt || !melee_range ) {
		return false;
	}

	//FIXME: make work with gravity vector
	idVec3 org = physicsObj.GetOrigin();
	const idBounds &myBounds = physicsObj.GetBounds();
	idBounds bounds;

	// expand the bounds out by our melee range
	bounds[0][0] = -melee_range;
	bounds[0][1] = -melee_range;
	bounds[0][2] = myBounds[0][2] - 4.0f;
	bounds[1][0] = melee_range;
	bounds[1][1] = melee_range;
	bounds[1][2] = myBounds[1][2] + 4.0f;
	bounds.TranslateSelf( org );

	idVec3 enemyOrg = enemyEnt->GetPhysics()->GetOrigin();
	idBounds enemyBounds = enemyEnt->GetPhysics()->GetBounds();
	enemyBounds.TranslateSelf( enemyOrg );

	if ( ai_debugMove.GetBool() ) {
		gameRenderWorld->DebugBounds( colorYellow, bounds, vec3_zero, gameLocal.msec );
	}

	if ( !bounds.IntersectsBounds( enemyBounds ) ) {
		return false;
	}

	idVec3 start = GetEyePosition();
	idVec3 end = enemyEnt->GetEyePosition();

	gameLocal.clip.TracePoint( trace, start, end, MASK_SHOT_BOUNDINGBOX, this );
	if ( ( trace.fraction == 1.0f ) || ( gameLocal.GetTraceEntity( trace ) == enemyEnt ) ) {
		return true;
	}

	return false;
}

/*
=====================
idAI::AttackMelee

jointname allows the endpoint to be exactly specified in the model,
as for the commando tentacle.  If not specified, it will be set to
the facing direction + melee_range.

kickDir is specified in the monster's coordinate system, and gives the direction
that the view kick and knockback should go
=====================
*/
bool idAI::AttackMelee( const char *meleeDefName ) {
	if ( AttackInterrupted() ) return false;
	const int hand=spawnArgs.GetInt("reprisal_imp_hand");
	if ( (hand<0 && !idStr::Icmp(meleeDefName,"melee_impRightClaw")) ||
	     (hand>0 && !idStr::Icmp(meleeDefName,"melee_impLeftClaw")) ) return false;
	if ( spawnArgs.GetInt("reprisal_sensory_loss")==WEAK_JAW ) {
		meleeDefName="melee_pinky_back";
		spawnArgs.SetInt("reprisal_barge_hit",gameLocal.time);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Pinky shoulder strike %s\n",GetName());
	}
	const idDict *meleeDef;
	idActor *enemyEnt = enemy.GetEntity();
	const char *p;
	const idSoundShader *shader;

	meleeDef = gameLocal.FindEntityDefDict( meleeDefName, false );
	if ( !meleeDef ) {
		gameLocal.Error( "Unknown melee '%s'", meleeDefName );
	}

	if ( !enemyEnt ) {
		p = meleeDef->GetString( "snd_miss" );
		if ( p && *p ) {
			shader = declManager->FindSound( p );
			if (gameLocal.mpGame.IsGametypeCoopBased()) {
				StartSoundShader( shader, SND_CHANNEL_DAMAGE, 0, true, NULL ); //broadcast in coop
			} else {
				StartSoundShader( shader, SND_CHANNEL_DAMAGE, 0, false, NULL );
			}
		}
		return false;
	}

	// check for the "saving throw" automatic melee miss on lethal blow
	// stupid place for this.
	bool forceMiss = false;
	if ( enemyEnt->IsType( idPlayer::Type ) && g_skill.GetInteger() < 2 ) {
		int	damage, armor;
		idPlayer *player = static_cast<idPlayer*>( enemyEnt );
		player->CalcDamagePoints( this, this, meleeDef, 1.0f, INVALID_JOINT, &damage, &armor );

		if ( enemyEnt->health <= damage ) {
			int	t = gameLocal.time - player->lastSavingThrowTime;
			if ( t > SAVING_THROW_TIME ) {
				player->lastSavingThrowTime = gameLocal.time;
				t = 0;
			}
			if ( t < 1000 ) {
				gameLocal.Printf( "Saving throw.\n" );
				forceMiss = true;
			}
		}
	}

	// make sure the trace can actually hit the enemy
	if ( forceMiss || !TestMelee() ) {
		// missed
		p = meleeDef->GetString( "snd_miss" );
		if ( p && *p ) {
			shader = declManager->FindSound( p );
			if (gameLocal.mpGame.IsGametypeCoopBased()) {
				StartSoundShader( shader, SND_CHANNEL_DAMAGE, 0, true, NULL ); //broadcast in coop
			} else {
				StartSoundShader( shader, SND_CHANNEL_DAMAGE, 0, false, NULL );
			}
			
		}
		return false;
	}

	const bool landed = ApplyMeleeHit( enemyEnt, meleeDefName, *meleeDef );
	if ( landed && health>0 && enemyEnt->health>0 && spawnArgs.GetInt("reprisal_sensory_loss")==WEAK_JAW &&
	     enemyEnt->IsType(idPlayer::Type) && !static_cast<idPlayer*>(enemyEnt)->GuardingWithShield() ) {
		idVec3 shove=enemyEnt->GetPhysics()->GetOrigin()-physicsObj.GetOrigin();
		shove.z=0;
		if ( shove.Normalize()>0 ) {
			const idVec3 old=enemyEnt->GetPhysics()->GetLinearVelocity();
			enemyEnt->GetPhysics()->SetLinearVelocity(old+shove*idMath::ClampFloat(0,125,155-old*shove)+idVec3(0,0,35));
		}
	}
	lastAttackTime = gameLocal.time;
	return landed;
}

/*
================
idAI::PushWithAF
================
*/
void idAI::PushWithAF( void ) {
	int i, j;
	afTouch_t touchList[ MAX_GENTITIES ];
	idEntity *pushed_ents[ MAX_GENTITIES ];
	idEntity *ent;
	idVec3 vel;
	int num_pushed;

	num_pushed = 0;
	af.ChangePose( this, gameLocal.time );
	int num = af.EntitiesTouchingAF( touchList );
	for( i = 0; i < num; i++ ) {
		if ( touchList[ i ].touchedEnt->IsType( idProjectile::Type ) ) {
			// skip projectiles
			continue;
		}

		// make sure we havent pushed this entity already.  this avoids causing double damage
		for( j = 0; j < num_pushed; j++ ) {
			if ( pushed_ents[ j ] == touchList[ i ].touchedEnt ) {
				break;
			}
		}
		if ( j >= num_pushed ) {
			ent = touchList[ i ].touchedEnt;
			pushed_ents[num_pushed++] = ent;
			vel = ent->GetPhysics()->GetAbsBounds().GetCenter() - touchList[ i ].touchedByBody->GetWorldOrigin();
			vel.Normalize();
			if ( attack.Length() && ent->IsType( idActor::Type ) ) {
				ent->Damage( this, this, vel, attack, 1.0f, INVALID_JOINT );
			} else {
				ent->GetPhysics()->SetLinearVelocity( 100.0f * vel, touchList[ i ].touchedClipModel->GetId() );
			}
		}
	}
}

/***********************************************************************

	Misc

***********************************************************************/

/*
================
idAI::GetMuzzle
================
*/
void idAI::GetMuzzle( const char *jointname, idVec3 &muzzle, idMat3 &axis ) {
	jointHandle_t joint;

	if ( !jointname || !jointname[ 0 ] ) {
		muzzle = physicsObj.GetOrigin() + viewAxis[ 0 ] * physicsObj.GetGravityAxis() * 14;
		muzzle -= physicsObj.GetGravityNormal() * physicsObj.GetBounds()[ 1 ].z * 0.5f;
	} else {
		joint = animator.GetJointHandle( jointname );
		if ( joint == INVALID_JOINT ) {
			gameLocal.Error( "Unknown joint '%s' on %s", jointname, GetEntityDefName() );
		}
		GetJointWorldTransform( joint, gameLocal.time, muzzle, axis );
	}
}

/*
================
idAI::TriggerWeaponEffects
================
*/
void idAI::TriggerWeaponEffects( const idVec3 &muzzle ) {
	if ( gameLocal.world && (IsCampaignSMGGuard() || !idStr::Icmp(GetEntityDefName(),"monster_zombie_commando_cgun")) )
		gameLocal.world->BarrelHeat(*this,muzzle,viewAxis[0]);
	idVec3 org;
	idMat3 axis;

	if ( !g_muzzleFlash.GetBool() ) {
		return;
	}

	// muzzle flash
	// offset the shader parms so muzzle flashes show up
	renderEntity.shaderParms[SHADERPARM_TIMEOFFSET] = -MS2SEC( gameLocal.time );
	renderEntity.shaderParms[ SHADERPARM_DIVERSITY ] = gameLocal.random.CRandomFloat();
	if ( gameLocal.world && gameLocal.world->RifleFlash(muzzle,spawnArgs.GetString("def_projectile")) ) {
		UpdateVisuals();
		return;
	}

	if ( flashJointWorld != INVALID_JOINT ) {
		GetJointWorldTransform( flashJointWorld, gameLocal.time, org, axis );

		if ( worldMuzzleFlash.lightRadius.x > 0.0f ) {
			worldMuzzleFlash.axis = axis;
			worldMuzzleFlash.shaderParms[SHADERPARM_TIMEOFFSET] = -MS2SEC( gameLocal.time );
			if ( worldMuzzleFlashHandle != - 1 ) {
				gameRenderWorld->UpdateLightDef( worldMuzzleFlashHandle, &worldMuzzleFlash );
			} else {
				worldMuzzleFlashHandle = gameRenderWorld->AddLightDef( &worldMuzzleFlash );
			}
			muzzleFlashEnd = gameLocal.time + flashTime;
			UpdateVisuals();
		}
	}
}

/*
================
idAI::UpdateMuzzleFlash
================
*/
void idAI::UpdateMuzzleFlash( void ) {
	if ( worldMuzzleFlashHandle != -1 ) {
		if ( gameLocal.time >= muzzleFlashEnd ) {
			gameRenderWorld->FreeLightDef( worldMuzzleFlashHandle );
			worldMuzzleFlashHandle = -1;
		} else {
			idVec3 muzzle;
			animator.GetJointTransform( flashJointWorld, gameLocal.time, muzzle, worldMuzzleFlash.axis );
			animator.GetJointTransform( flashJointWorld, gameLocal.time, muzzle, worldMuzzleFlash.axis );
			muzzle = physicsObj.GetOrigin() + ( muzzle + modelOffset ) * viewAxis * physicsObj.GetGravityAxis();
			worldMuzzleFlash.origin = muzzle;
			gameRenderWorld->UpdateLightDef( worldMuzzleFlashHandle, &worldMuzzleFlash );
		}
	}
}

/*
================
idAI::Hide
================
*/
bool idAI::UsesRetailDeath( const idEntity *target ) {
	if ( target && target->IsType( idAFAttachment::Type ) ) {
		target = static_cast<const idAFAttachment *>( target )->GetBody();
	}
	if ( !target || !target->IsType( idAI::Type ) ) return false;
	// Tick inherits Trite's script. Map-specific derived types use the same death.
	for ( const idTypeDef *type = target->scriptObject.GetTypeDef(); type && type->Type() == ev_object; type = type->SuperClass() ) {
		if ( !idStr::Cmp( type->Name(), "monster_demon_trite" ) ||
		     !idStr::Cmp( type->Name(), "monster_flying_lostsoul" ) ||
		     !idStr::Cmp( type->Name(), "monster_boss_guardian_seeker" ) ) return true;
	}
	return false;
}

bool idAI::KeepsCorpse() const {
	if ( (gameLocal.isMultiplayer && gameLocal.gameType!=GAME_COOP) || !DeathConfirmed() || spawnArgs.GetBool("coop_retired") || spawnArgs.GetBool( "reprisal_gauss_dispersed" ) ) return false;
	// The Guardian dies through its separate weak point. Its death script sets
	// AI_DEAD while the body keeps its original health.
	if ( health > 0 ) return !idStr::Cmp( scriptObject.GetTypeName(), "monster_boss_guardian" );
	// Its energy core removes itself and its bound beam and lights after the lethal hit.
	return idStr::Cmp( scriptObject.GetTypeName(), "monster_boss_guardian_spawner" ) && !UsesRetailDeath( this );
}

// Only the dying actor's own script gets persistent remains. Map scripts can
// still explicitly clean up or relocate actors to advance an encounter.
bool idAI::InDeathCleanup() const {
	return idThread::CurrentThread() == scriptThread && state && KeepsCorpse() &&
		( state == scriptObject.GetFunction( "state_Dead" ) || state == scriptObject.GetFunction( "state_Killed" ) );
}

void idAI::LeaveRecycledCorpse() {
	// Some spawners recycle a hidden AI object for a later spawn.
	// Preserve the visible body separately before the script moves that object.
	idDict args;
	args.Set( "model", spawnArgs.GetString( "model" ) );
	args.SetVector( "origin", renderEntity.origin );
	args.SetMatrix( "rotation", renderEntity.axis );
	args.SetBool( "remakeCorpse", true );
	args.Set( "reprisal_corpse_class", GetEntityDefName() );
	args.SetInt( "team", team );
	const int trialDesk = spawnArgs.GetInt( "reprisal_test_desk" );
	if ( trialDesk ) args.SetInt( "reprisal_test_desk", trialDesk );
	if ( spawnArgs.GetBool("reprisal_resurrected") ) args.SetBool( "reprisal_resurrected", true );
	corpseGore::CopyWounds( this, args );
	if ( hasLaunchers ) args.SetFloat( "shaderParm11", renderEntity.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] );
	if ( renderEntity.customSkin ) args.Set( "skin", renderEntity.customSkin->GetName() );
	if ( af.IsActive() ) {
		args.Set( "articulatedFigure", af.GetName() );
		af.SaveState( args );
		idAFEntity_Base *remains;
		if ( CorpseHead() ) {
			args.Set( "def_head", spawnArgs.GetString( "def_head" ) );
			args.Set( "head_joint", spawnArgs.GetString( "head_joint" ) );
			remains = static_cast<idAFEntity_Base *>( gameLocal.SpawnEntityType( idAFEntity_WithAttachedHead::Type, &args ) );
		} else {
			remains = static_cast<idAFEntity_Base *>( gameLocal.SpawnEntityType( idAFEntity_Generic::Type, &args ) );
		}
		if ( remains ) {
			// The replacement starts in the source pose and carries its momentum
			// when a summon is recycled before its body reaches the ground.
			const idPhysics_AF *source = af.GetPhysics();
			idPhysics_AF *copy = remains->GetAFPhysics();
			for ( int i = 0; i < source->GetNumBodies(); ++i ) {
				copy->SetLinearVelocity( source->GetLinearVelocity( i ), i );
				copy->SetAngularVelocity( source->GetAngularVelocity( i ), i );
			}
			if ( gameLocal.world ) gameLocal.world->RememberRemains(*remains);
			remains->SetModelBlood( renderEntity.blood );
			if ( gameLocal.world ) gameLocal.world->TransferCharredRemains( *this, *remains, false );
			if ( remains->CorpseHead() && CorpseHead() ) {
				idAFAttachment *from = CorpseHead(), *to = remains->CorpseHead();
				const idKeyValue *burn = NULL;
				while ( (burn = from->spawnArgs.MatchPrefix( "reprisal_burn_", burn )) != NULL )
					to->spawnArgs.Set( burn->GetKey(), burn->GetValue() );
				corpseGore::ReadChestWound( to->spawnArgs, *to->GetRenderEntity() );
				to->SetModelBlood( from->GetRenderEntity()->blood );
			}
		}
	} else {
		idAnimatedEntity *body = static_cast<idAnimatedEntity *>( gameLocal.SpawnEntityType( idAnimatedEntity::Type, &args ) );
		if ( !body ) return;
		for ( int i = 0; i < animator.NumJoints(); ++i ) {
			idVec3 origin;
			idMat3 axis;
			jointHandle_t joint = static_cast<jointHandle_t>( i );
			if ( animator.GetJointTransform( joint, gameLocal.time, origin, axis ) ) {
				body->GetAnimator()->SetJointPos( joint, JOINTMOD_WORLD_OVERRIDE, origin );
				body->GetAnimator()->SetJointAxis( joint, JOINTMOD_WORLD_OVERRIDE, axis );
			}
		}
		if ( gameLocal.world ) gameLocal.world->RememberRemains(*body);
		body->SetModelBlood( renderEntity.blood );
		if ( gameLocal.world ) gameLocal.world->TransferCharredRemains( *this, *body, false );
	}
}

void idAI::ClearCrushedCorpse() {
	const int *recycles = reinterpret_cast<const int *>( scriptObject.GetVariable( "resurrect", ev_boolean ) );
	const bool reusable = ( recycles && *recycles ) || !idStr::Icmp( scriptObject.GetTypeName(), "monster_boss_guardian_seeker" );
	GetPhysics()->DisableClip();
	Hide();
	if ( !reusable ) PostEventMS( &EV_Remove, 0 );
}

void idAI::Hide( void ) {
	HideActor( false );
}

void idAI::RecordCoopSnapshot() {
	const int time = gameLocal.time;
	const idVec3 &origin = physicsObj.GetOrigin();
	if ( motionCount ) {
		const motionSample_t &last = motionSamples[motionCount - 1];
		if ( time == last.time ) return;
		if ( time < last.time || time - last.time > 160 || ( origin - last.origin ).LengthSqr() > Square( 96.0f ) ) {
			motionCount = 0;
		}
	}
	const double now = Sys_MillisecondsPrecise();
	if ( !motionCount ) {
		motionRenderTime = time;
		motionWallTime = now;
	}
	if ( motionCount == 4 ) {
		for ( int i = 0; i < 3; ++i ) motionSamples[i] = motionSamples[i + 1];
		--motionCount;
	}
	motionSamples[motionCount++] = { time, origin, current_yaw };
	motionArrival = now;
}

void idAI::PresentCoopSnapshot( double now ) {
	if ( motionCount < 2 || health <= 0 || af.IsActive() || IsHidden() || GetBindMaster() || GetModelDefHandle() < 0 ) return;

	const double elapsed = now - motionWallTime;
	motionWallTime = now;
	const double newest = motionSamples[motionCount - 1].time;
	const double target = newest - 32.0 + Min( 32.0, now - motionArrival );
	const double error = target - ( motionRenderTime + elapsed );
	const double correction = Max( -elapsed * 0.25, Min( elapsed * 0.25, error ) );
	motionRenderTime = Min( newest, Max( double( motionSamples[0].time ), motionRenderTime + elapsed + correction ) );
	int next = 1;
	while ( next < motionCount - 1 && motionSamples[next].time < motionRenderTime ) ++next;
	const motionSample_t &from = motionSamples[next - 1];
	const motionSample_t &to = motionSamples[next];
	const float fraction = idMath::ClampFloat( 0.0f, 1.0f, float( ( motionRenderTime - from.time ) / ( to.time - from.time ) ) );
	static const bool measure = getenv( "COOP_NPC_STATS" ) != NULL;
	if ( measure && fraction > 0.0f && fraction < 1.0f && ( from.origin != to.origin || from.yaw != to.yaw ) ) {
		static double lastReport = -1000.0;
		if ( now - lastReport >= 1000.0 ) {
			gameLocal.Printf( "NPC_INTERP entity=%d span=%d phase=%.2f\n", entityNumber, to.time - from.time, fraction );
			lastReport = now;
		}
	}

	renderEntity_t pose = renderEntity;
	idVec3 origin;
	origin.Lerp( from.origin, to.origin, fraction );
	const float yaw = from.yaw + fraction * idMath::AngleNormalize180( to.yaw - from.yaw );
	pose.axis = idAngles( 0, yaw, 0 ).ToMat3() * GetPhysics()->GetAxis();
	pose.origin = origin + modelOffset * pose.axis;

	if ( pose.numJoints > 0 ) {
		if ( motionJointCount != pose.numJoints ) {
			Mem_Free16( motionJoints );
			motionJoints = static_cast<idJointMat *>( Mem_Alloc16( pose.numJoints * sizeof( idJointMat ) ) );
			motionJointCount = pose.numJoints;
		}
		if ( animator.SamplePresentationJoints( int( motionRenderTime ), motionJoints ) ) pose.joints = motionJoints;
	}
	gameRenderWorld->UpdateEntityDef( GetModelDefHandle(), &pose );

	// Rebase directly bound render models on the same visual joint.
	auto presentAttachment = [&]( idEntity *part ) {
		if ( !part || part->GetBindMaster() != this || part->IsHidden() || part->GetModelDefHandle() < 0 ) return;
		renderEntity_t attached = *part->GetRenderEntity();
		idVec3 before = renderEntity.origin, after = pose.origin;
		idMat3 fromAxis = renderEntity.axis, toAxis = pose.axis;
		const jointHandle_t joint = part->GetBindJoint();
		if ( joint >= 0 && joint < pose.numJoints && renderEntity.joints && pose.joints ) {
			before += renderEntity.joints[joint].ToVec3() * fromAxis;
			after += pose.joints[joint].ToVec3() * toAxis;
			fromAxis = renderEntity.joints[joint].ToMat3() * fromAxis;
			toAxis = pose.joints[joint].ToMat3() * toAxis;
		}
		const idMat3 delta = fromAxis.Transpose() * toAxis;
		attached.origin = after + ( attached.origin - before ) * delta;
		attached.axis *= delta;
		if ( part == head.GetEntity() && attached.numJoints > 0 ) {
			if ( motionHeadJointCount != attached.numJoints ) {
				Mem_Free16( motionHeadJoints );
				motionHeadJoints = static_cast<idJointMat *>( Mem_Alloc16( attached.numJoints * sizeof( idJointMat ) ) );
				motionHeadJointCount = attached.numJoints;
			}
			if ( head.GetEntity()->GetAnimator()->SamplePresentationJoints( int( motionRenderTime ), motionHeadJoints ) ) attached.joints = motionHeadJoints;
		}
		gameRenderWorld->UpdateEntityDef( part->GetModelDefHandle(), &attached );
	};
	presentAttachment( head.GetEntity() );
	for ( int i = 0; i < attachments.Num(); ++i ) {
		idEntity *part = attachments[i].ent.GetEntity();
		if ( part != head.GetEntity() ) presentAttachment( part );
	}
}

void idAI::Present( void ) {
	if ( health <= 0 && (thinkFlags & TH_UPDATEVISUALS) && spawnArgs.GetBool( "reprisal_gauss_dispersed" ) ) {
		FreeModelDef();
		BecomeInactive( TH_UPDATEVISUALS );
		return;
	}
	idActor::Present();
}

namespace corpseGore { void ReleasePieces(idAI &); }
void idAI::HideActor( bool dispersedCorpse ) {
	if(gameLocal.gameType==GAME_COOP && health<=0){
		if(!dispersedCorpse && InDeathCleanup())return;
		corpseGore::ReleasePieces(*this);
	}
	if ( spawnArgs.GetInt("reprisal_trample_down") || spawnArgs.GetInt("reprisal_trample_rise") ) CancelTrample();
	EndCorpseResurrection( false );
	if ( !IsHidden() && (dispersedCorpse || InDeathCleanup()) ) {
		// A summoned actor may be reused. Restore its original model and pod state,
		// and leave a separate corpse only when the explosion has not consumed it.
		if ( !dispersedCorpse ) LeaveRecycledCorpse();
		corpseGore::Reset( this );
		if ( spawnArgs.GetInt("reprisal_plate_stage") ) {
			if ( spawnArgs.FindKey("reprisal_plate_item") )
				spawnArgs.Set("def_dropDeathItem10",spawnArgs.GetString("reprisal_plate_item"));
			while ( const idKeyValue *entry=spawnArgs.MatchPrefix("reprisal_plate_") )
				spawnArgs.Delete(entry->GetKey());
			const char *skinName=spawnArgs.GetString("skin");
			SetSkin(*skinName ? declManager->FindSkin(skinName,false) : NULL);
		}
		if ( spawnArgs.GetBool( "reprisal_range_disarmed" ) ) {
			if ( spawnArgs.FindKey("reprisal_disarmed_item") ) spawnArgs.Set( "def_dropDeathItem9", spawnArgs.GetString("reprisal_disarmed_item") );
			spawnArgs.Delete( "reprisal_disarmed_item" );
			spawnArgs.Delete( "reprisal_range_disarmed" );
			spawnArgs.Delete( "reprisal_range_punch" );
			spawnArgs.Delete( "reprisal_range_punch_contact" );
			spawnArgs.Delete( "reprisal_range_next_punch" );
			const char *skinName = spawnArgs.GetString( "skin" );
			SetSkin( *skinName ? declManager->FindSkin( skinName, false ) : NULL );
		}
		if ( spawnArgs.FindKey( "reprisal_crawl_height" ) ) {
			idClipModel *hull = physicsObj.GetClipModel();
			idBounds standing = hull->GetBounds();
			standing[1].z = spawnArgs.GetFloat("reprisal_crawl_height");
			hull->LoadModel( idTraceModel( standing ) );
			physicsObj.SetMaxStepHeight( spawnArgs.GetFloat("reprisal_crawl_step") );
			SetEyeHeight( spawnArgs.GetFloat("reprisal_crawl_eye") );
			while ( const idKeyValue *entry = spawnArgs.MatchPrefix("reprisal_crawl_") ) spawnArgs.Delete( entry->GetKey() );
		}
		if ( hasLaunchers ) {
			for ( int i = 0; i < 2; ++i ) { podHP[i] = launcherHealth; spawnArgs.Delete( podIntegrityKeys[i] ); SetLauncherWarning( i, 0 ); }
			renderEntity.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] = 0;
			animPrefix.Clear();
		}
	}
	idActor::Hide();
	fl.takedamage = false;
	physicsObj.SetContents( 0 );
	physicsObj.GetClipModel()->Unlink();
	StopSound( SND_CHANNEL_AMBIENT, false );
	SetChatSound();

	AI_ENEMY_IN_FOV		= false;
	AI_ENEMY_VISIBLE	= false;
	StopMove( MOVE_STATUS_DONE );
}

/*
================
idAI::Show
================
*/
void idAI::Show( void ) {
	if ( health > 0 ) spawnArgs.Delete( "reprisal_gauss_dispersed" );
	idActor::Show();
	if ( spawnArgs.GetBool( "big_monster" ) ) {
		physicsObj.SetContents( 0 );
	} else if ( use_combat_bbox ) {
		physicsObj.SetContents( CONTENTS_BODY|CONTENTS_SOLID|CONTENTS_PLAYERCLIP  ); //CONTENTS_PLAYERCLIP  added for coop
	} else {
		physicsObj.SetContents( CONTENTS_BODY|CONTENTS_PLAYERCLIP  ); //CONTENTS_PLAYERCLIP  added for coop
	}
	physicsObj.GetClipModel()->Link( gameLocal.clip );
	fl.takedamage = !spawnArgs.GetBool( "noDamage" );
	if(gameLocal.gameType==GAME_COOP && spawnArgs.FindKey("coop_script_damage"))fl.takedamage=spawnArgs.GetInt("coop_script_damage")>0;
	SetChatSound();
	StartSound( "snd_ambient", SND_CHANNEL_AMBIENT, 0, false, NULL );
}

/*
=====================
idAI::SetChatSound
=====================
*/
void idAI::SetChatSound( void ) {
	const char *snd;

	if ( IsHidden() ) {
		snd = NULL;
	} else if ( enemy.GetEntity() ) {
		snd = spawnArgs.GetString( "snd_chatter_combat", NULL );
		chat_min = SEC2MS( spawnArgs.GetFloat( "chatter_combat_min", "5" ) );
		chat_max = SEC2MS( spawnArgs.GetFloat( "chatter_combat_max", "10" ) );
	} else if ( !spawnArgs.GetBool( "no_idle_chatter" ) ) {
		snd = spawnArgs.GetString( "snd_chatter", NULL );
		chat_min = SEC2MS( spawnArgs.GetFloat( "chatter_min", "5" ) );
		chat_max = SEC2MS( spawnArgs.GetFloat( "chatter_max", "10" ) );
	} else {
		snd = NULL;
	}

	if ( snd && *snd ) {
		chat_snd = declManager->FindSound( snd );

		// set the next chat time
		chat_time = gameLocal.time + chat_min + gameLocal.random.RandomFloat() * ( chat_max - chat_min );
	} else {
		chat_snd = NULL;
	}
}

/*
================
idAI::CanPlayChatterSounds

Used for playing chatter sounds on monsters.
================
*/
bool idAI::CanPlayChatterSounds( void ) const {
	if ( AI_DEAD ) {
		return false;
	}

	if ( IsHidden() ) {
		return false;
	}

	if ( enemy.GetEntity() ) {
		return true;
	}

	if ( spawnArgs.GetBool( "no_idle_chatter" ) ) {
		return false;
	}

	return true;
}

/*
=====================
idAI::PlayChatter
=====================
*/
void idAI::PlayChatter( void ) {
	// check if it's time to play a chat sound
	if ( AI_DEAD || !chat_snd || ( chat_time > gameLocal.time ) ) {
		return;
	}

	if (gameLocal.mpGame.IsGametypeCoopBased()) {
		StartSoundShader( chat_snd, SND_CHANNEL_VOICE, 0, true, NULL ); //broadcast in coop
	} else {
		StartSoundShader( chat_snd, SND_CHANNEL_VOICE, 0, false, NULL );
	}
	

	// set the next chat time
	chat_time = gameLocal.time + chat_min + gameLocal.random.RandomFloat() * ( chat_max - chat_min );
}

/*
=====================
idAI::UpdateParticles
=====================
*/
void idAI::UpdateParticles( void ) {
	if ( ( thinkFlags & TH_UPDATEPARTICLES) && !IsHidden() ) {
		idVec3 realVector;
		idMat3 realAxis;

		int particlesAlive = 0;
		for ( int i = 0; i < particles.Num(); i++ ) {
			if ( particles[i].particle && particles[i].time ) {
                if(spawnArgs.GetBool("rp_quenched") && health>0){particles[i].time=0;continue;}
				particlesAlive++;
				if (af.IsActive()) {
					realAxis = mat3_identity;
					realVector = GetPhysics()->GetOrigin();
				} else {
					animator.GetJointTransform( particles[i].joint, gameLocal.time, realVector, realAxis );
					realAxis *= renderEntity.axis;
					realVector = physicsObj.GetOrigin() + ( realVector + modelOffset ) * ( viewAxis * physicsObj.GetGravityAxis() );
				}

				if ( !gameLocal.smokeParticles->EmitSmoke( particles[i].particle, particles[i].time, gameLocal.random.CRandomFloat(), realVector, realAxis )) {
					if ( restartParticles ) {
						particles[i].time = gameLocal.time;
					} else {
						particles[i].time = 0;
						particlesAlive--;
					}
				}
			}
		}
		if ( particlesAlive == 0 ) {
			BecomeInactive( TH_UPDATEPARTICLES );
		}
	}
}

/*
=====================
idAI::TriggerParticles
=====================
*/
void idAI::TriggerParticles( const char *jointName ) {
	jointHandle_t jointNum;

	jointNum = animator.GetJointHandle( jointName );
	for ( int i = 0; i < particles.Num(); i++ ) {
		if ( particles[i].joint == jointNum ) {
			particles[i].time = gameLocal.time;
			BecomeActive( TH_UPDATEPARTICLES );
		}
	}
}


/***********************************************************************

	Head & torso aiming

***********************************************************************/

/*
================
idAI::UpdateAnimationControllers
================
*/
bool idAI::UpdateAnimationControllers( void ) {
	idVec3		local;
	idVec3		focusPos;
	idQuat		jawQuat;
	idVec3		left;
	idVec3		dir;
	idVec3		orientationJointPos;
	idVec3		localDir;
	idAngles	newLookAng;
	idAngles	diff;
	idMat3		mat;
	idMat3		axis;
	idMat3		orientationJointAxis;
	idAFAttachment	*headEnt = head.GetEntity();
	idVec3		eyepos;
	idVec3		pos;
	int			i;
	idAngles	jointAng;
	float		orientationJointYaw;

	if (health>0 && spawnArgs.FindKey("rp_balance") && !af.IsActive()) {
		PoseImpactReaction(gameLocal.time,false);
		CopyJointsFromBodyToHead();
		return true;
	}
	// Do not let walking IK plant the feet a second time during a pull.
	// The standard look controller writes the chest and both upper arms
	// after pose sampling, which would take the hand off the live grenade.
	if ( health>0 && (spawnArgs.FindKey("rp_in_shaft") || spawnArgs.FindKey("rp_gap_air") || spawnArgs.FindKey("reprisal_frag_live") || spawnArgs.FindKey("reprisal_frag_follow") ||
		spawnArgs.FindKey("reprisal_reel_pose") || spawnArgs.FindKey("reprisal_daze_kind") || spawnArgs.FindKey("reprisal_pair_move")) && !af.IsActive() ) {
		CopyJointsFromBodyToHead();
		return true;
	}
	// Gun tracking writes Luparm and Shoulders after Think. Let the unarmed
	// swing own these joints and its planted feet for the duration of contact.
	if ( health > 0 && (spawnArgs.GetInt( "reprisal_crawl_stage" ) || spawnArgs.FindKey( "reprisal_range_punch" )) ) {
		CopyJointsFromBodyToHead();
		return true;
	}
	if ( spawnArgs.GetInt("reprisal_trample_rise") ) {
		// The AF pose is fading onto the living idle animation in standing model space.
		if ( spawnArgs.GetBool("reprisal_possession_rise") ) CopyJointsFromBodyToHead();
		return true;
	}
	if ( AI_DEAD || (af.IsActive() && spawnArgs.GetInt("reprisal_trample_down")) ) {
		return idActor::UpdateAnimationControllers();
	}

	if ( orientationJoint == INVALID_JOINT ) {
		orientationJointAxis = viewAxis;
		orientationJointPos = physicsObj.GetOrigin();
		orientationJointYaw = current_yaw;
	} else {
		GetJointWorldTransform( orientationJoint, gameLocal.time, orientationJointPos, orientationJointAxis );
		orientationJointYaw = orientationJointAxis[ 2 ].ToYaw();
		orientationJointAxis = idAngles( 0.0f, orientationJointYaw, 0.0f ).ToMat3();
	}

	if ( focusJoint != INVALID_JOINT ) {
		if ( headEnt ) {
			headEnt->GetJointWorldTransform( focusJoint, gameLocal.time, eyepos, axis );
		} else {
			GetJointWorldTransform( focusJoint, gameLocal.time, eyepos, axis );
		}
		eyeOffset.z = eyepos.z - physicsObj.GetOrigin().z;
		if ( ai_debugMove.GetBool() ) {
			gameRenderWorld->DebugLine( colorRed, eyepos, eyepos + orientationJointAxis[ 0 ] * 32.0f, gameLocal.msec );
		}
	} else {
		eyepos = GetEyePosition();
	}

	if ( headEnt ) {
		CopyJointsFromBodyToHead();
	}

	// Update the IK after we've gotten all the joint positions we need, but before we set any joint positions.
	// Getting the joint positions causes the joints to be updated.  The IK gets joint positions itself (which
	// are already up to date because of getting the joints in this function) and then sets their positions, which
	// forces the heirarchy to be updated again next time we get a joint or present the model.  If IK is enabled,
	// or if we have a seperate head, we end up transforming the joints twice per frame.  Characters with no
	// head entity and no ik will only transform their joints once.  Set g_debuganim to the current entity number
	// in order to see how many times an entity transforms the joints per frame.
	idActor::UpdateAnimationControllers();

	idEntity *focusEnt = focusEntity.GetEntity();
	if ( !allowJointMod || !allowEyeFocus || ( gameLocal.time >= focusTime ) ) {
		focusPos = GetEyePosition() + orientationJointAxis[ 0 ] * 512.0f;
	} else if ( focusEnt == NULL ) {
		// keep looking at last position until focusTime is up
		focusPos = currentFocusPos;
	} else if ( focusEnt == enemy.GetEntity() ) {
		focusPos = lastVisibleEnemyPos + lastVisibleEnemyEyeOffset - eyeVerticalOffset * enemy.GetEntity()->GetPhysics()->GetGravityNormal();
	} else if ( focusEnt->IsType( idActor::Type ) ) {
		focusPos = static_cast<idActor *>( focusEnt )->GetEyePosition() - eyeVerticalOffset * focusEnt->GetPhysics()->GetGravityNormal();
	} else {
		focusPos = focusEnt->GetPhysics()->GetOrigin();
	}

	if ( focusEnt && focusEnt->IsType(idPlayer::Type) && spawnArgs.FindKey("rp_nod_start") ) {
		const int age=gameLocal.time-spawnArgs.GetInt("rp_nod_start");
		if(age<0 || age>810)spawnArgs.Delete("rp_nod_start");
		else {
			float t=idMath::ClampFloat(0.f,1.f,(age-140)/485.f);
			focusPos.z-=Max(28.f,(focusPos-GetEyePosition()).Length()*.58f)*idMath::Sin(t*idMath::PI);
		}
	}
	currentFocusPos = currentFocusPos + ( focusPos - currentFocusPos ) * eyeFocusRate;

	// determine yaw from origin instead of from focus joint since joint may be offset, which can cause us to bounce between two angles
	dir = focusPos - orientationJointPos;
	newLookAng.yaw = idMath::AngleNormalize180( dir.ToYaw() - orientationJointYaw );
	newLookAng.roll = 0.0f;
	newLookAng.pitch = 0.0f;

#if 0
	gameRenderWorld->DebugLine( colorRed, orientationJointPos, focusPos, gameLocal.msec );
	gameRenderWorld->DebugLine( colorYellow, orientationJointPos, orientationJointPos + orientationJointAxis[ 0 ] * 32.0f, gameLocal.msec );
	gameRenderWorld->DebugLine( colorGreen, orientationJointPos, orientationJointPos + newLookAng.ToForward() * 48.0f, gameLocal.msec );
#endif

	// determine pitch from joint position
	dir = focusPos - eyepos;
	dir.NormalizeFast();
	orientationJointAxis.ProjectVector( dir, localDir );
	newLookAng.pitch = -idMath::AngleNormalize180( localDir.ToPitch() );
	newLookAng.roll	= 0.0f;

	diff = newLookAng - lookAng;

	if ( eyeAng != diff ) {
		eyeAng = diff;
		eyeAng.Clamp( eyeMin, eyeMax );
		idAngles angDelta = diff - eyeAng;
		if ( !angDelta.Compare( ang_zero, 0.1f ) ) {
			alignHeadTime = gameLocal.time;
		} else {
			alignHeadTime = gameLocal.time + ( 0.5f + 0.5f * gameLocal.random.RandomFloat() ) * focusAlignTime;
		}
	}

	if ( idMath::Fabs( newLookAng.yaw ) < 0.1f ) {
		alignHeadTime = gameLocal.time;
	}

	if ( ( gameLocal.time >= alignHeadTime ) || ( gameLocal.time < forceAlignHeadTime ) ) {
		alignHeadTime = gameLocal.time + ( 0.5f + 0.5f * gameLocal.random.RandomFloat() ) * focusAlignTime;
		destLookAng = newLookAng;
		destLookAng.Clamp( lookMin, lookMax );
	}

	diff = destLookAng - lookAng;
	if ( ( lookMin.pitch == -180.0f ) && ( lookMax.pitch == 180.0f ) ) {
		if ( ( diff.pitch > 180.0f ) || ( diff.pitch <= -180.0f ) ) {
			diff.pitch = 360.0f - diff.pitch;
		}
	}
	if ( ( lookMin.yaw == -180.0f ) && ( lookMax.yaw == 180.0f ) ) {
		if ( diff.yaw > 180.0f ) {
			diff.yaw -= 360.0f;
		} else if ( diff.yaw <= -180.0f ) {
			diff.yaw += 360.0f;
		}
	}
	lookAng = lookAng + diff * headFocusRate;
	lookAng.Normalize180();

	jointAng.roll = 0.0f;
	for( i = 0; i < lookJoints.Num(); i++ ) {
		jointAng.pitch	= lookAng.pitch * lookJointAngles[ i ].pitch;
		jointAng.yaw	= lookAng.yaw * lookJointAngles[ i ].yaw;
		animator.SetJointAxis( lookJoints[ i ], JOINTMOD_WORLD, jointAng.ToMat3() );
	}

	if ( move.moveType == MOVETYPE_FLY ) {
		// lean into turns
		AdjustFlyingAngles();
	}

	if ( headEnt ) {
		idAnimator *headAnimator = headEnt->GetAnimator();

		if ( allowEyeFocus ) {
			idMat3 eyeAxis = ( lookAng + eyeAng ).ToMat3(); idMat3 headTranspose = headEnt->GetPhysics()->GetAxis().Transpose();
			axis =  eyeAxis * orientationJointAxis;
			left = axis[ 1 ] * eyeHorizontalOffset;
			eyepos -= headEnt->GetPhysics()->GetOrigin();
			headAnimator->SetJointPos( leftEyeJoint, JOINTMOD_WORLD_OVERRIDE, eyepos + ( axis[ 0 ] * 64.0f + left ) * headTranspose );
			headAnimator->SetJointPos( rightEyeJoint, JOINTMOD_WORLD_OVERRIDE, eyepos + ( axis[ 0 ] * 64.0f - left ) * headTranspose );
		} else {
			headAnimator->ClearJoint( leftEyeJoint );
			headAnimator->ClearJoint( rightEyeJoint );
		}
	} else {
		if ( allowEyeFocus ) {
			idMat3 eyeAxis = ( lookAng + eyeAng ).ToMat3();
			axis =  eyeAxis * orientationJointAxis;
			left = axis[ 1 ] * eyeHorizontalOffset;
			eyepos += axis[ 0 ] * 64.0f - physicsObj.GetOrigin();
			animator.SetJointPos( leftEyeJoint, JOINTMOD_WORLD_OVERRIDE, eyepos + left );
			animator.SetJointPos( rightEyeJoint, JOINTMOD_WORLD_OVERRIDE, eyepos - left );
		} else {
			animator.ClearJoint( leftEyeJoint );
			animator.ClearJoint( rightEyeJoint );
		}
	}

	return true;
}

/*************************************************
AI COOP Stuff
*************************************************/

/*
================
idAI::ClientPredictionThink
================
*/
void idAI::ApplyCoopPose(){
	idPhysics_AF *rig=af.GetPhysics();
	if(!coopPose.count || !af.IsActive() || coopPose.count!=rig->GetNumBodies())return;
	const float f=coopPose.duration ? idMath::ClampFloat(0,1,float(gameLocal.time-coopPose.stamp)/coopPose.duration):1.f;
	for(int j=0;j<coopPose.count;j++){
		idAFBody *part=rig->GetBody(j);
		idQuat q;
		part->SetWorldOrigin(coopPose.from[j]+(coopPose.to[j]-coopPose.from[j])*f);
		part->SetWorldAxis(q.Slerp(coopPose.rot[j],coopPose.target[j],f).ToMat3());
	}
	rig->UpdateClipModels();
	af.UpdateAnimation();
	UpdateVisuals();
}

void idAI::ClientPredictionThink( void ) {
	if (!gameLocal.mpGame.IsGametypeCoopBased()) {
		return idEntity::ClientPredictionThink(); //original non-coop
	}

	// NPC movement and root motion were already integrated on the server.
	if(coopNpcPose && health>0){
		// The snapshot already contains server root motion and facing.
		// Do not run client navigation, turning or animation movement again.
		viewAxis=idAngles(0,current_yaw,0).ToMat3();
		if ( GetBindMaster() ) RunPhysics();
		UpdateVisuals();
		UpdateAnimation();
		idAFAttachment *face=head.GetEntity();
		if(face && face->GetBindMaster()==this && !face->IsHidden()){
			face->GetPhysics()->Evaluate(gameLocal.msec,gameLocal.time);
			CopyJointsFromBodyToHead();
			face->UpdateVisuals();
			face->Present();
		}
		UpdateMuzzleFlash();
		UpdateParticles();
		Present();
		UpdateDamageEffects();
		LinkCombat();
		return;
	}
	// Server poses already include gravity and impacts. Never extrapolate a sleeping
	// or out-of-PVS ragdoll through the world between snapshots.
	if(health<=0 && af.IsActive() && coopPose.count){
		ApplyCoopPose();
		UpdateAnimation();
		// Prediction skips RunPhysics, so the bound head needs its joint transform here.
		idAFAttachment *face=head.GetEntity();
		if(face && face->GetBindMaster()==this){
			if(spawnArgs.GetInt("remake_sever_mask")&1){
				if(!face->IsHidden())face->Hide();
			}else if(!face->IsHidden()){
				face->GetPhysics()->Evaluate(gameLocal.msec,gameLocal.time);
				CopyJointsFromBodyToHead();
				face->UpdateVisuals();
				face->Present();
			}
		}
		Present();
		LinkCombat();
		return;
	}
	//this->Think();
	if (g_fastMonsters.GetBool() && allowFastMonsters && team == 1) {
		if (gameLocal.inCinematic) {
			animator.UpdateFrameRateMultiplier(1.0f);
		}
		else {
			animator.UpdateFrameRateMultiplier(FM_SPEED_MULTIPLIER);
		}
	}

	if (gameLocal.isNewFrame && g_clientsideDamage.GetBool()) {
		if (clientsideDamageInflicted > 0) {
			idBitMsg	msg;
			byte		msgBuf[MAX_EVENT_PARAM_SIZE];
			msg.Init( msgBuf, sizeof( msgBuf ) );
			msg.BeginWriting();
			msg.WriteBits( gameLocal.localClientNum, idMath::BitsForInteger(MAX_CLIENTS) );
			msg.WriteShort(clientsideDamageInflicted);
			msg.WriteShort(clientsideDamageLocation);
			msg.WriteFloat( clientsideDamageDir.x );
			msg.WriteFloat( clientsideDamageDir.y );
			msg.WriteFloat( clientsideDamageDir.z );
			ClientSendEvent( EVENT_CLIENTDAMAGE, &msg );
			nextTimeHealthReaded = gameLocal.clientsideTime + 1000;
		}
		clientsideDamageInflicted = 0;
	}

	if ( thinkFlags & TH_PHYSICS ) { //edited

		idActor *enemyEnt = enemy.GetEntity();
		if ( enemyEnt ) {
			thereWasEnemy = true;
			if ( enemyEnt->health <= 0 ) {
				EnemyDead();
			}
		} else if (gameLocal.mpGame.IsGametypeCoopBased() && thereWasEnemy) { //COOP: probably a player disconnected from server
			ClearEnemy();
		}

		current_yaw += deltaViewAngles.yaw;
		ideal_yaw = idMath::AngleNormalize180( ideal_yaw + deltaViewAngles.yaw );
		deltaViewAngles.Zero();
		viewAxis = idAngles( 0, current_yaw, 0 ).ToMat3();

		if ( num_cinematics ) {
			/*if ( !IsHidden() && torsoAnim.AnimDone( 0 ) ) {
				CS_PlayCinematic();
			}*/
			RunPhysics();
		} else if ( !allowHiddenMovement && IsHidden() ) {
			// hidden monsters
			//UpdateAIScript();
		} else {
			// clear the ik before we do anything else so the skeleton doesn't get updated twice
			walkIK.ClearJointMods();

			switch( move.moveType ) {
			case MOVETYPE_DEAD :
				// dead monsters
				DeadMove(); //TODO: Replace with a clientside specific function
				break;

			case MOVETYPE_FLY :
				// flying monsters
				FlyMove(); //TODO: Replace with a clientside specific function
				break;

			case MOVETYPE_STATIC :
				// static monsters
				StaticMove(); //TODO: Replace with a clientside specific function
				break;

			case MOVETYPE_ANIM :
				// animation based movement
				CSAnimMove();
				break;

			case MOVETYPE_SLIDE :
				// velocity based movement
				SlideMove(); //TODO: Replace with a clientside specific function
				break;
			}
		}

		AI_PAIN = false;
		AI_SPECIAL_DAMAGE = 0;
		AI_PUSHED = false;
	}

	//else if ( thinkFlags & TH_PHYSICS ) {
	//	RunPhysics();
	//}

	UpdateMuzzleFlash();
	UpdateAnimation();
	UpdateParticles();
	Present();
	UpdateDamageEffects();
	LinkCombat();
}

/*
================
 idAI::WriteAnimToSnapshot
================
*/

void  idAI::WriteAnimToSnapshot(idBitMsgDelta& msg) const {
	msg.WriteFloat(anim_turn_yaw);
	msg.WriteFloat(anim_turn_amount);
	msg.WriteFloat(anim_turn_angles);
	msg.WriteShort(currentAnimType);
	msg.WriteShort(currentTorsoAnim);
	msg.WriteShort(currentLegsAnim);
	msg.WriteBits(animator.GetAllowFrameCommands(ANIMCHANNEL_TORSO), 1);
	msg.WriteBits(animator.GetAllowFrameCommands(ANIMCHANNEL_LEGS), 1);
}

/*
================
 idAI::ReadAnimFromSnapshot
================
*/

void idAI::ReadAnimFromSnapshot(const idBitMsgDelta& msg) {
	anim_turn_yaw = msg.ReadFloat();
	anim_turn_amount = msg.ReadFloat();
	anim_turn_angles = msg.ReadFloat();
	snapshotAnimType = msg.ReadShort();
	snapshotTorsoAnim = msg.ReadShort();
	snapshotLegsAnim = msg.ReadShort();
	animator.SetAllowFrameCommands(ANIMCHANNEL_TORSO, (msg.ReadBits(1) != 0));
	animator.SetAllowFrameCommands(ANIMCHANNEL_LEGS, (msg.ReadBits(1) != 0));
}

/*
================
 idAI::WriteToSnapshot
================
*/
namespace corpseGore { void WritePieces(const idAI &,idBitMsgDelta &); void ReadPieces(idAI &,const idBitMsgDelta &,int,const idVec3 &); }
// Story characters also use the all-body channel directly, bypassing
// idActor's last requested torso/legs animation. Transmit the actual blends.
static const int npcChannels[]={ANIMCHANNEL_ALL,ANIMCHANNEL_TORSO,ANIMCHANNEL_LEGS,ANIMCHANNEL_HEAD};
static void WriteNpcPose(idBitMsgDelta &msg,idAnimator &model,idAnimator *face){
	for(int i=0;i<5;i++){
		idAnimator *anim=i==4?face:&model;
		idAnimBlend *blend=anim?anim->CurrentAnim(i==4?ANIMCHANNEL_ALL:npcChannels[i]):NULL;
		const int index=blend && (!blend->IsDone(gameLocal.time) || blend->GetWeight(gameLocal.time)>0.f)?blend->AnimNum():0;
		msg.WriteShort(index);
		if(index>0){
			msg.WriteInt(blend->GetStartTime());
			msg.WriteShort(blend->GetCycleCount());
			msg.WriteFloat(blend->GetPlaybackRate());
			msg.WriteInt(blend->GetPlaybackOffset());
			msg.WriteShort(blend->GetFixedFrame());
		}
	}
}
static void ReadNpcPose(const idBitMsgDelta &msg,idAnimator &model,idAnimator *face,bool scriptedActor){
	bool bodyMotion=false,allMotion=false;
	for(int i=0;i<5;i++){
		const int channel=i==4?ANIMCHANNEL_ALL:npcChannels[i];
		idAnimator *anim=i==4?face:&model;
		const int index=msg.ReadShort();
		if(index<=0){
			if(anim && i!=0 && anim->CurrentAnim(channel)->AnimNum())anim->Clear(channel,gameLocal.time,60);
			continue;
		}
		const int start=msg.ReadInt(),cycles=msg.ReadShort();
		const float rate=msg.ReadFloat();
		const int playbackOffset=msg.ReadInt();
		const int fixedFrame=msg.ReadShort();
		if(!anim || !anim->GetAnim(index))continue;
		if(i<3)bodyMotion=true;
		if(i==0)allMotion=true;
		idAnimBlend *blend=anim->CurrentAnim(channel);
		if ( fixedFrame > 0 ) {
			if ( blend->AnimNum() != index || blend->GetFixedFrame() != fixedFrame ) {
				anim->SetFrame( channel, index, fixedFrame, gameLocal.time, 0 );
			}
			continue;
		}
		if(blend->GetFixedFrame() || blend->AnimNum()!=index || blend->GetStartTime()!=start || blend->GetCycleCount()!=cycles){
			if(cycles<0)anim->CycleAnim(channel,index,gameLocal.time,60);
			else anim->PlayAnim(channel,index,gameLocal.time,60);
			blend=anim->CurrentAnim(channel);
			blend->SetCycleCount(cycles);
			blend->SetStartTime(start);
		}
		blend->SetPlaybackTiming( rate, playbackOffset );
		if ( scriptedActor ) anim->SetAllowFrameCommands(channel,false);
	}
	if(!bodyMotion){
		int idle=model.GetAnim("idle");
		if(idle>0 && model.CurrentAnim(ANIMCHANNEL_ALL)->AnimNum()!=idle)model.CycleAnim(ANIMCHANNEL_ALL,idle,gameLocal.time,0);
	}else if(!allMotion && model.CurrentAnim(ANIMCHANNEL_ALL)->AnimNum()){
		model.Clear(ANIMCHANNEL_ALL,gameLocal.time,60);
	}
}

void idAI::WriteToSnapshot( idBitMsgDelta &msg ) const {

	if (!gameLocal.mpGame.IsGametypeCoopBased()) {
		return idEntity::WriteToSnapshot(msg); //original non-coop 
	}

	idVec3 moveDirVec = vec3_zero;
	idVec3 normalizedLastDamageDir = vec3_zero;

	if ( (move.moveDir.LengthSqr() - 1.0f) < 0.01f) //Avoid crash
	{
		moveDirVec = move.moveDir;
	}
	if ( (lastDamageDir.LengthSqr() - 1.0f) < 0.01f) //Avoid crash
	{
		normalizedLastDamageDir = lastDamageDir;
	}

	const bool sendOrigin=forceSnapshotUpdateOrigin || health<=0;
	msg.WriteBits( sendOrigin, 1 );
	if (sendOrigin) {
		//sending origin position
		msg.WriteFloat(GetPhysics()->GetOrigin().x);
		msg.WriteFloat(GetPhysics()->GetOrigin().y);
		msg.WriteFloat(GetPhysics()->GetOrigin().z);
	}

	WriteHiddenToSnapshot(msg);
	physicsObj.WriteToSnapshot( msg );
	WriteBindToSnapshot( msg );
	WriteAnimToSnapshot(msg); //maybe this to be an event instead of snapshot?

	msg.WriteDeltaFloat( 0.0f, deltaViewAngles[0] );
	msg.WriteDeltaFloat( 0.0f, deltaViewAngles[1] );
	msg.WriteDeltaFloat( 0.0f, deltaViewAngles[2] );
	msg.WriteDeltaFloat( 0.0f , deltaViewAngles.yaw);
	msg.WriteShort( health );
	msg.WriteInt(spawnArgs.GetInt("remake_sever_mask"));
	if(spawnArgs.GetInt("remake_sever_mask")){
		idVec3 dir=lastDamageDir;
		if(dir.Normalize()<0.001f)dir=idVec3(0,0,1);
		msg.WriteDir(dir,16);
	}
	msg.WriteInt(spawnArgs.GetInt("reprisal_hanging"));
	msg.WriteInt(renderEntity.burnedParts);
	corpseGore::WritePieces(*this,msg);
	for(int bit=2;bit<=16;bit<<=1){
		int value=spawnArgs.GetInt(va("reprisal_limb_damage_%d",bit));
		msg.WriteBits(value>0,1);
		if(value>0)msg.WriteBits(Min(65535,value),16);
	}
	msg.WriteShort(spawnArgs.GetInt("reprisal_daze_kind"));
	msg.WriteInt(spawnArgs.GetInt("reprisal_daze_end"));
	msg.WriteBits( move.moveType, idMath::BitsForInteger(NUM_MOVETYPES)); 
	msg.WriteBits( move.moveCommand, idMath::BitsForInteger(NUM_MOVE_COMMANDS)); 
	msg.WriteBits( move.moveStatus, idMath::BitsForInteger(NUM_MOVE_STATUS));
	msg.WriteInt( move.startTime );
	msg.WriteFloat( move.speed );
	msg.WriteFloat(move.moveDest.x);
	msg.WriteFloat(move.moveDest.y);
	msg.WriteFloat(move.moveDest.z);

	msg.WriteDir( moveDirVec, 9 );
	msg.WriteShort(move.anim);
	msg.WriteFloat(current_yaw);
	msg.WriteFloat(ideal_yaw);
	msg.WriteByte(currentNetAction);
	
	msg.WriteFloat(turnTowardPos.x);
	msg.WriteFloat(turnTowardPos.y);
	msg.WriteFloat(turnTowardPos.z);

	int enemyEntityNum = enemy.GetEntity() ? enemy.GetEntity()->entityCoopNumber : -1;
	int goalEntityNum = move.goalEntity.GetEntity() ? move.goalEntity.GetEntity()->entityCoopNumber : -1;

	msg.WriteShort( enemyEntityNum );
	msg.WriteShort( goalEntityNum );

	msg.WriteShort( currentChannelOverride );
	msg.WriteBits( disableGravity, 1 );
	msg.WriteBits(gameLocal.inCinematic, 1);
	if (gameLocal.inCinematic) {
		msg.WriteShort(current_cinematic);
	}
		
	msg.WriteBits( fl.takedamage, 1 );

	//renderEntity FX
	msg.WriteBits(renderEntity.noShadow, 1);
	msg.WriteFloat(renderEntity.shaderParms[SHADERPARM_TIME_OF_DEATH]);

	if (currentAttackDefNum != -1) {
		msg.WriteBits(true, 1);
		msg.WriteBits( gameLocal.ServerRemapDecl( -1, DECL_ENTITYDEF, currentAttackDefNum ), gameLocal.entityDefBits );
	} else {
		msg.WriteBits(false, 1);
	}

	//Head entity info
	int headEntitySendInfo = head.GetEntity() ? 1 : 0;
	msg.WriteBits( headEntitySendInfo, 1 );
	if (headEntitySendInfo) {
		msg.WriteShort(currentHeadAnim);
		msg.WriteBits(head.GetEntity()->GetAnimator()->GetAllowFrameCommands(ANIMCHANNEL_ALL), 1);
		int focusEntityNum = focusEntity.GetEntity() ? focusEntity.GetEntity()->entityCoopNumber : -1;
		msg.WriteInt( focusEntityNum );
		msg.WriteInt( alignHeadTime );
		msg.WriteInt( forceAlignHeadTime );
		msg.WriteInt( blink_time );
		msg.WriteInt( focusTime );
	}
	const bool npcPose = health > 0;
	for ( int i = 0; i < 2; ++i ) {
		const combatCue_t &cue = combatCues[i];
		const bool fresh = cue.decl >= 0 && gameLocal.time - cue.time <= 400 && health > 0;
		msg.WriteBits( fresh, 1 );
		if ( fresh ) {
			msg.WriteUShort( cue.serial );
			msg.WriteInt( cue.decl );
			msg.WriteInt( cue.time );
		}
	}
	msg.WriteBits(npcPose,1);
	if(npcPose)WriteNpcPose(msg,const_cast<idAnimator&>(animator),head.GetEntity()?head.GetEntity()->GetAnimator():NULL);
	// The root was sent above. Bound the extra payload to 120 bytes per corpse.
	if(health<=0){
		const idPhysics_AF *rig=af.GetPhysics();
		int count=af.IsActive() && !IsHidden()?rig->GetNumBodies():0;
		if(count>16)count=0;
		msg.WriteBits(count,5);
		for(int j=0;j<count;j++){
			const idAFBody *body=rig->GetBody(j);
			const idVec3 offset=body->GetWorldOrigin()-GetPhysics()->GetOrigin();
			const idCQuat q=body->GetWorldAxis().ToCQuat();
			for(int k=0;k<3;k++)msg.WriteBits(idMath::ClampInt(0,1023,512+idMath::Ftoi(offset[k]*4)),10);
			for(int k=0;k<3;k++)msg.WriteBits(idMath::ClampInt(0,1023,512+idMath::Ftoi(q[k]*511)),10);
		}
	}
}

/*
================
 idAI::ReadFromSnapshot
================
*/
void idAI::ReadFromSnapshot( const idBitMsgDelta &msg ) {

	if (!gameLocal.mpGame.IsGametypeCoopBased()) {
		return idEntity::ReadFromSnapshot(msg); //original non-coop 
	}

	int		i, oldHealth, enemySpawnId, headAnimId, enemyEntityId, goalEntityId, focusEntityId;
	bool	newHitToggle, stateHitch, hasEnemy, getOriginInfo, headEntityReceivedInfo;
	int		newTorsoFrame, newLegsFrame, newHeadFrame, oldCurrentDefAttack;
	bool	snapshotInCinematic, headAllowCommandsFrame;

	headAnimId = 0;

	netActionType_t newNetAction;
	idVec3	tmpOrigin = vec3_zero;

	oldCurrentDefAttack = currentAttackDefNum;
	oldHealth = health;

	getOriginInfo  = msg.ReadBits( 1 ) != 0;
	if (getOriginInfo) {
		//receiving origin position
		tmpOrigin.x = msg.ReadFloat();
		tmpOrigin.y = msg.ReadFloat();
		tmpOrigin.z = msg.ReadFloat();
	}

	ReadHiddenFromSnapshot( msg );
	physicsObj.ReadFromSnapshot( msg );
	ReadBindFromSnapshot( msg );
	ReadAnimFromSnapshot( msg ); //maybe this to be an event instead of snapshot?

	deltaViewAngles[0] = msg.ReadDeltaFloat( 0.0f );
	deltaViewAngles[1] = msg.ReadDeltaFloat( 0.0f );
	deltaViewAngles[2] = msg.ReadDeltaFloat( 0.0f );
	deltaViewAngles.yaw = msg.ReadDeltaFloat( 0.0f );
	health = msg.ReadShort();
	// A first snapshot can already contain a dead actor. Place its hull before
	// constructing the AF, otherwise the ragdoll starts at the spawn default.
	if(getOriginInfo && health<=0 && !AI_DEAD)
		physicsObj.SetOrigin(tmpOrigin + idVec3(0,0,CM_CLIP_EPSILON));
	const int sever=msg.ReadInt();
	const idVec3 cutDir=sever?msg.ReadDir(16):vec3_origin;
	const int hanging=msg.ReadInt(), burned=msg.ReadInt();
	const int added=sever & ~spawnArgs.GetInt("remake_sever_mask");
#ifdef COOP_TEST
	if(getenv("COOP_FOCUS") && sever && oldHealth>0) gameLocal.Printf("DEATH id=%d old=%d hp=%d origin=%s explicit=%d\n",entityNumber,oldHealth,health,tmpOrigin.ToString(),getOriginInfo);
#endif
	if(sever!=spawnArgs.GetInt("remake_sever_mask") ||
	   hanging!=spawnArgs.GetInt("reprisal_hanging") || burned!=renderEntity.burnedParts) {
		spawnArgs.SetInt("remake_sever_mask",sever);
		spawnArgs.SetInt("reprisal_hanging",hanging);
		renderEntity.burnedParts=burned;
		if(g_bloodEffects.GetBool()) corpseGore::ApplyAppearance(this);
		UpdateVisuals();
	}
	corpseGore::ReadPieces(*this,msg,added,cutDir);
	for(int bit=2;bit<=16;bit<<=1){
		const int value=msg.ReadBits(1)?msg.ReadBits(16):0;
		const idStr key=va("reprisal_limb_damage_%d",bit);
		if(value!=spawnArgs.GetInt(key)){
			spawnArgs.SetInt(key,value);
#ifdef COOP_TEST
			if(getenv("COOP_FOCUS"))gameLocal.Printf("WOUND part=%d damage=%d hp=%d\n",bit,value,health);
#endif
		}
	}
	const int dazeKind=msg.ReadShort(), dazeEnd=msg.ReadInt();
	if(dazeKind && health>0) {
		spawnArgs.SetInt("reprisal_daze_kind",dazeKind);
		spawnArgs.SetInt("reprisal_daze_end",dazeEnd);
		combatReactUntil=dazeEnd;
	} else if(spawnArgs.FindKey("reprisal_daze_kind")) {
		if(combatReactUntil==spawnArgs.GetInt("reprisal_daze_end")) combatReactUntil=0;
		spawnArgs.Delete("reprisal_daze_kind");
		spawnArgs.Delete("reprisal_daze_end");
	}
	move.moveType = static_cast<moveType_t>(msg.ReadBits(idMath::BitsForInteger(NUM_MOVETYPES)));
	move.moveCommand = static_cast<moveCommand_t>(msg.ReadBits(idMath::BitsForInteger(NUM_MOVE_COMMANDS)));
	move.moveStatus = static_cast<moveStatus_t>(msg.ReadBits(idMath::BitsForInteger(NUM_MOVE_STATUS)));
	move.startTime = msg.ReadInt();
	move.speed = msg.ReadFloat();
	move.moveDest.x = msg.ReadFloat();
	move.moveDest.y = msg.ReadFloat();
	move.moveDest.z = msg.ReadFloat();
	move.moveDir = msg.ReadDir( 9 );
	move.anim = msg.ReadShort();
	current_yaw = msg.ReadFloat();
	viewAxis = idAngles( 0, current_yaw, 0 ).ToMat3();
	ideal_yaw = msg.ReadFloat();

	newNetAction = static_cast<netActionType_t>(msg.ReadByte());

	turnTowardPos.x= msg.ReadFloat();
	turnTowardPos.y= msg.ReadFloat();
	turnTowardPos.z= msg.ReadFloat();

	lastVisibleEnemyPos = turnTowardPos; //DELETE ME LATER

	enemyEntityId = msg.ReadShort();
	goalEntityId =  msg.ReadShort();

	if (enemyEntityId >= 0 && enemyEntityId < MAX_GENTITIES && gameLocal.coopentities[enemyEntityId] && gameLocal.coopentities[enemyEntityId]->IsType(idActor::Type)) {
		enemy = static_cast<idActor*>(gameLocal.coopentities[enemyEntityId]);
	} else {
		enemy = NULL;
	}
	move.goalEntity = (goalEntityId >= 0 && goalEntityId < MAX_GENTITIES)
		? gameLocal.coopentities[goalEntityId] : NULL;
	currentChannelOverride = msg.ReadShort();

	disableGravity = msg.ReadBits( 1 ) != 0;
	snapshotInCinematic = msg.ReadBits( 1 ) != 0;

	if (snapshotInCinematic) {
		current_cinematic = msg.ReadShort();
	}

	fl.takedamage = msg.ReadBits( 1 ) != 0;

	//fx
	renderEntity.noShadow = msg.ReadBits(1) != 0;
	renderEntity.shaderParms[SHADERPARM_TIME_OF_DEATH] = msg.ReadFloat();

	if ( msg.ReadBits( 1 ) ) {
		currentAttackDefNum = gameLocal.ClientRemapDecl( DECL_ENTITYDEF, msg.ReadBits( gameLocal.entityDefBits ) );
	} else {
		currentAttackDefNum = -1;
	}

	//Head entity info
	headEntityReceivedInfo = msg.ReadBits( 1 ) != 0;
	if (headEntityReceivedInfo) {
		headAnimId = msg.ReadShort();
		headAllowCommandsFrame = msg.ReadBits(1);
		focusEntityId = msg.ReadInt();
		if (focusEntityId >= 0 && gameLocal.coopentities[focusEntityId]) {
			focusEntity = gameLocal.coopentities[focusEntityId];
		}
		alignHeadTime =  msg.ReadInt();
		forceAlignHeadTime = msg.ReadInt();
		blink_time = msg.ReadInt();
		focusTime = msg.ReadInt();
	}
	for ( int i = 0; i < 2; ++i ) {
		if ( !msg.ReadBits( 1 ) ) continue;
		const unsigned short serial = msg.ReadUShort();
		const int remoteIndex = msg.ReadInt();
		const int time = msg.ReadInt();
		combatCue_t &cue = combatCues[i];
		if ( cue.time == time && cue.serial == serial ) continue;
		cue.time = time;
		cue.serial = serial;
		const int index = gameLocal.ClientRemapDecl( DECL_SOUND, remoteIndex );
		if ( health > 0 && gameLocal.time - time <= 400 && index >= 0 && index < declManager->GetNumDecls( DECL_SOUND ) ) {
			StartSoundShader( declManager->SoundByIndex( index, false ), i ? SND_CHANNEL_VOICE : SND_CHANNEL_WEAPON, 0, false, NULL );
		}
	}
	const bool npcPose=msg.ReadBits(1)!=0;
	coopNpcPose=npcPose;
	if ( !npcPose || GetBindMaster() ) motionCount = 0;
	if(npcPose){
		const bool scriptedActor = !idStr::Icmp( spawnArgs.GetString( "scriptobject" ), "character" ) ||
			!idStr::Icmpn( GetEntityDefName(), "char_", 5 );
		ReadNpcPose(msg,animator,head.GetEntity()?head.GetEntity()->GetAnimator():NULL,scriptedActor);
		if(!GetBindMaster()){
			physicsObj.LinkSnapshotOrigin();
			if ( gameLocal.gameType == GAME_COOP && !IsHidden() && !af.IsActive() ) RecordCoopSnapshot();
			else motionCount = 0;
			if(getenv("COOP_CHECK") && !(gameLocal.framenum%60))
				gameLocal.Printf("NPC %d pos %s anim %d/%d/%d\n",entityNumber,physicsObj.GetOrigin().ToString(),animator.CurrentAnim(ANIMCHANNEL_ALL)->AnimNum(),animator.CurrentAnim(ANIMCHANNEL_TORSO)->AnimNum(),animator.CurrentAnim(ANIMCHANNEL_LEGS)->AnimNum());
		}
	}
	int bones=0;
	idVec3 positions[16];
	idMat3 rotations[16];
	if(health<=0){
		bones=msg.ReadBits(5);
		if(bones>16){gameLocal.Error("Invalid coop AF snapshot");return;}
		for(int j=0;j<bones;j++){
			idCQuat q;
			for(int k=0;k<3;k++)positions[j][k]=tmpOrigin[k]+(msg.ReadBits(10)-512)*.25f;
			for(int k=0;k<3;k++)q[k]=(msg.ReadBits(10)-512)/511.f;
			rotations[j]=q.ToMat3();
		}
	}
	//No more msg read from here 

	if (g_clientsideDamage.GetBool() && nextTimeHealthReaded > gameLocal.clientsideTime && health > oldHealth) { //In case server is trying to override our recent clientside damage. Could be a problem for enemies with regeneration
		health = oldHealth; //avoid bug with g_clientsideDamage 1
	}

	if (oldCurrentDefAttack != currentAttackDefNum) {
		const idDeclEntityDef *tmpDef;
		//ugly avoid crash in coop
		int declTypeCount = declManager->GetNumDecls(DECL_ENTITYDEF);
		if (currentAttackDefNum < 0 || currentAttackDefNum >= declTypeCount) {
			tmpDef = NULL;
		} else {
			tmpDef = static_cast<const idDeclEntityDef *>( declManager->DeclByIndex( DECL_ENTITYDEF, currentAttackDefNum, false ) );
		}
		//avoid crash in coop
		if ( tmpDef ) {
			BeginAttack(tmpDef->GetName());
		} else {
			EndAttack();
		}

	}

	if ( health <= 0 && !AI_DEAD ) {
		CSKilled();
	}

	if (!snapshotInCinematic || !num_cinematics || health <= 0) {

		if (AI_DEAD && health > 0) { //Resurrected
			if (g_clientsideDamage.GetBool()) {
				idBitMsg	msg;
				byte		msgBuf[MAX_EVENT_PARAM_SIZE];

				msg.Init(msgBuf, sizeof(msgBuf));
				msg.BeginWriting();
				msg.WriteBits(gameLocal.localClientNum, idMath::BitsForInteger(MAX_CLIENTS));
				msg.WriteShort(clientsideDamageLocation);
				msg.WriteFloat(clientsideDamageDir.x);
				msg.WriteFloat(clientsideDamageDir.y);
				msg.WriteFloat(clientsideDamageDir.z);
				ClientSendEvent(EVENT_CLIENTKILL, NULL); //Server probably didn't receive he message, try again!
				health = 0;
				nextTimeHealthReaded = gameLocal.clientsideTime + 1000;
			}
			else {
				CSResurrected();
			}
		}
		else if (health < oldHealth && health > 0) {
			//pain
			//AI_PAIN = Pain( NULL, NULL, oldHealth - health, lastDamageDir, lastDamageLocation ); //causing crash.
		}
		if(health<=0 && bones && af.IsActive() && af.GetPhysics()->GetNumBodies()==bones && msg.HasChanged()){
			idPhysics_AF *rig=af.GetPhysics();
			const int gap=gameLocal.time-coopPose.stamp;
			const bool reset=coopPose.count!=bones || gap>120 || gap<=0 ||
				(positions[0]-rig->GetOrigin()).LengthSqr()>Square(96.f);
			if(!reset && gap<coopPose.duration) ApplyCoopPose();
			const bool complete=!reset && gap>=coopPose.duration;
			coopPose.count=bones;
			coopPose.duration=reset?0:Min(gap,48);
			coopPose.stamp=gameLocal.time;
			for(int j=0;j<bones;j++){
				idAFBody *part=rig->GetBody(j);
				coopPose.from[j]=complete?coopPose.to[j]:part->GetWorldOrigin();
				coopPose.rot[j]=complete?coopPose.target[j]:part->GetWorldAxis().ToQuat();
				coopPose.to[j]=positions[j];
				coopPose.target[j]=rotations[j].ToQuat();
			}
			if(reset) ApplyCoopPose();
			if(!spawnArgs.GetBool("coop_sync_pose"))spawnArgs.SetBool("coop_sync_pose",true);
			// Client poses follow the server and must never be latched at rest.
			UpdateVisuals();
		}
		if (health <= 0) {
			UpdateVisuals(); 
			return; //Don't play animations in dead bodies in case the server didn't receive the death info yet!
		}

		if(!npcPose)CSProcessAnimations(snapshotTorsoAnim, headAnimId, snapshotLegsAnim, snapshotAnimType, snapshotInCinematic);
		if (!npcPose && headEntityReceivedInfo && head.GetEntity() && currentHeadAnim != headAnimId) {
			head.GetEntity()->GetAnimator()->SetAllowFrameCommands(ANIMCHANNEL_ALL, headAllowCommandsFrame);
		}
	} else {
		gameLocal.DebugPrintf("current anim: %d\n", current_cinematic);
		if(!npcPose)CSProcessAnimations(snapshotTorsoAnim, headAnimId, snapshotLegsAnim, snapshotAnimType, snapshotInCinematic);
		if (!npcPose && headEntityReceivedInfo && head.GetEntity() && currentHeadAnim != headAnimId) {
			head.GetEntity()->GetAnimator()->SetAllowFrameCommands(ANIMCHANNEL_ALL, headAllowCommandsFrame);
		}
	}
	if ( msg.HasChanged() ) {
		if (getOriginInfo && health>0 && !npcPose) { // dead actors were positioned before CSKilled
			physicsObj.SetOrigin( tmpOrigin + idVec3( 0, 0, CM_CLIP_EPSILON ) );
		}
		if ( !npcPose ) ClientProcessNetAction(newNetAction);
		UpdateVisuals();
	}
}

/*
================
 idAI::ServerReceiveEvent
================
*/
bool  idAI::ServerReceiveEvent( int event, int time, const idBitMsg &msg ) {


	// client->server events
	switch( event ) {
		case EVENT_CLIENTKILL: {
			if(gameLocal.gameType==GAME_COOP && (!g_clientsideDamage.GetBool() || !fl.takedamage || !idStr::Icmp(spawnArgs.GetString("scriptobject"),"character")))return true;
			int clientEntityNum, damageToInflict, location;
			bool gibEntity=false;
			idVec3 tmpDir = vec3_zero;
			
			clientEntityNum = msg.ReadBits(idMath::BitsForInteger(MAX_CLIENTS));
			location = msg.ReadShort();
			tmpDir.x = msg.ReadFloat();
			tmpDir.y = msg.ReadFloat();
			tmpDir.z = msg.ReadFloat();
			if (this->health > 0) {
				if (spawnArgs.GetBool( "gib" )) { //instant gib in coop
					gibEntity = true;
				}
				this->health = 0;
			}

			if (clientEntityNum >= 0 && clientEntityNum < MAX_CLIENTS && gameLocal.entities[clientEntityNum] && gameLocal.entities[clientEntityNum]->IsType(idPlayer::Type)) {
				lastPlayerDamage = gameLocal.entities[clientEntityNum];
			}

			Killed( NULL, lastPlayerDamage, 1, tmpDir, location );
			if (gibEntity) {
				Gib( tmpDir, NULL );
			}
		}
	}

	return idActor::ServerReceiveEvent( event, time, msg );
}

/*
================
idAI::ClientReceiveEvent
================
*/
bool  idAI::ClientReceiveEvent( int event, int time, const idBitMsg &msg ) {

	if (!gameLocal.mpGame.IsGametypeCoopBased()) {
		return idActor::ClientReceiveEvent( event, time, msg ); //original non-coop
	}

	int damageDefIndex;
	int materialIndex;
	jointHandle_t jointNum;
	idVec3 localOrigin, localNormal, localDir;

	switch( event ) {
		case EVENT_RESURRECTED: {
			health = msg.ReadShort();
			CSResurrected();
			return true;
		}
		case EVENT_ADD_DAMAGE_EFFECT: {
			jointNum = (jointHandle_t) msg.ReadShort();
			localOrigin[0] = msg.ReadFloat();
			localOrigin[1] = msg.ReadFloat();
			localOrigin[2] = msg.ReadFloat();
			localNormal = msg.ReadDir( 24 );
			localDir = msg.ReadDir( 24 );
			damageDefIndex = gameLocal.ClientRemapDecl( DECL_ENTITYDEF, msg.ReadInt() );
			materialIndex = gameLocal.ClientRemapDecl( DECL_MATERIAL, msg.ReadInt() );

			//AI_DEAD && haveModelDeath is important cause avoid crash while trying to send a damage effect to a already dead AI with a model_death (lost soul)
			if ((damageDefIndex == -1 || materialIndex  == -1 || (AI_DEAD && haveModelDeath)) && gameLocal.mpGame.IsGametypeCoopBased()){ //ugly avoid crash in coop
				return true;
			}

			//ugly avoid crash in coop
			int declTypeCount = declManager->GetNumDecls(DECL_ENTITYDEF);
			if (damageDefIndex < 0 || damageDefIndex >= declTypeCount) {
				common->DWarning("[COOP] index declType out of range at idAI::ClientReceiveEvent\n");
				return true;
			}
			declTypeCount = declManager->GetNumDecls(DECL_MATERIAL);
			if (materialIndex < 0 || materialIndex >= declTypeCount) {
				common->DWarning("[COOP] index declType out of range at idAI::ClientReceiveEvent\n");
				return true;
			}
			//avoid crash in coop

			const idDeclEntityDef *damageDef = static_cast<const idDeclEntityDef *>( declManager->DeclByIndex( DECL_ENTITYDEF, damageDefIndex ) );
			const idMaterial *collisionMaterial = static_cast<const idMaterial *>( declManager->DeclByIndex( DECL_MATERIAL, materialIndex ) );
			AddLocalDamageEffect( jointNum, localOrigin, localNormal, localDir, damageDef, collisionMaterial );
			return true;
		}
		default:
			break;
	}

	return idActor::ClientReceiveEvent( event, time, msg );
}

/*
================
idAI::ClientProcessNetAction
================
*/

void idAI::ClientProcessNetAction(netActionType_t newAction) {

	if (newAction == currentNetAction) {
		return; //no changes
	}
	currentNetAction = newAction;
	switch (currentNetAction) {
		case NETACTION_NONE:
			//Nothing
		break;
		case NETACTION_OVERRIDEANIM:
			Event_OverrideAnim(currentChannelOverride);
		break;
	}
		

	return;
}

/*
================
idAI::GetClosestPlayerEnemy
================
*/

idPlayer *idAI::GetClosestPlayerEnemy( void ) {
	idPlayer* closestPlayer = NULL;
	float shortestDist = idMath::INFINITY;
	idPlayer *player;
	float dist;
	idVec3		delta;
	for (int i = 0; i < gameLocal.numClients; i++) {
		player = gameLocal.GetClientByNum(i);

		if (!player || player->spectating || player->health <= 0 || !(ReactionTo(player) & ATTACK_ON_SIGHT)) {
			continue;
		}

		delta = physicsObj.GetOrigin() - player->GetPhysics()->GetOrigin();
		dist = delta.LengthSqr();

		if (dist < shortestDist) {
			shortestDist = dist;
			closestPlayer = player;
		}
	}

	return closestPlayer;
}

/*
================
idAI::GetClosestPlayer
================
*/

idPlayer *idAI::GetClosestPlayer( void ) {
	idPlayer* closestPlayer = NULL;
	float shortestDist = idMath::INFINITY;
	idPlayer *player;
	float dist;
	idVec3		delta;
	for (int i = 0; i < gameLocal.numClients; i++) {
		player = gameLocal.GetClientByNum(i);

		if (!player || player->spectating || player->health <= 0) {
			continue;
		}

		delta = physicsObj.GetOrigin() - player->GetPhysics()->GetOrigin();
		dist = delta.LengthSqr();

		if (dist < shortestDist) {
			shortestDist = dist;
			closestPlayer = player;
		}
	}

	return closestPlayer;
}

/*
================
idAI::GetClosestPlayer
================
*/

idPlayer *idAI::GetFocusPlayer( void ) {
	idPlayer *player;
	for (int i = 0; i < gameLocal.numClients; i++) {
		player = gameLocal.GetClientByNum(i);
		if (!player || player->spectating || player->health <= 0) {
			continue;
		}
		if (player->GetFocusCharacter() == this)
			return player;
	}

	return NULL;
}

/*
=======================
idAI::CSProcessAnimations
======================
*/

void idAI::CSProcessAnimations(int newTorsoAnimId, int newHeadAnimId, int newLegsAnimId, int newAnimType, bool cinematic) {

	if (newTorsoAnimId != currentTorsoAnim || currentAnimType != newAnimType) {
		switch (newAnimType) {
		case idActor::ACTOR_ANIM_CYCLE:
			//PlayCycleID(ANIMCHANNEL_TORSO, newTorsoAnimId);
			torsoAnim.idleAnim = false;
			animator.CycleAnim(ANIMCHANNEL_TORSO, newTorsoAnimId, gameLocal.time, 2); //FIXME, this is not the right way to sync this!
			break;

		case idActor::ACTOR_ANIM_PLAY:
			if (cinematic) {
				PlayAnimID(ANIMCHANNEL_TORSO, newTorsoAnimId);
			}
			else {
				//PlayCycleID(ANIMCHANNEL_TORSO, newTorsoAnimId);
				torsoAnim.idleAnim = false;
				animator.CycleAnim(ANIMCHANNEL_TORSO, newTorsoAnimId, gameLocal.time, 2); //FIXME, this is not the right way to sync this!
			}
			break;
		case idActor::ACTOR_ANIM_IDLE:
			if (cinematic) {
				PlayIdleID(ANIMCHANNEL_TORSO, newTorsoAnimId);
			}
			else {
				//PlayCycleID(ANIMCHANNEL_TORSO, newTorsoAnimId);
				torsoAnim.idleAnim = false;
				animator.CycleAnim(ANIMCHANNEL_TORSO, newTorsoAnimId, gameLocal.time, 2); //FIXME, this is not the right way to sync this!
			}

		}
	}

	if (newLegsAnimId != currentLegsAnim || currentAnimType != newAnimType) {
		switch (newAnimType) {
		case idActor::ACTOR_ANIM_CYCLE:
			//PlayCycleID(ANIMCHANNEL_LEGS, newLegsAnimId);
			legsAnim.idleAnim = false;
			animator.CycleAnim(ANIMCHANNEL_LEGS, newLegsAnimId, gameLocal.time, 2); //FIXME, this is not the right way to sync this!
			break;

		case idActor::ACTOR_ANIM_PLAY:
			if (cinematic) {
				PlayAnimID(ANIMCHANNEL_LEGS, newLegsAnimId);
			}
			else {
				//PlayCycleID(ANIMCHANNEL_LEGS, newLegsAnimId);
				legsAnim.idleAnim = false;
				animator.CycleAnim(ANIMCHANNEL_LEGS, newLegsAnimId, gameLocal.time, 2); //FIXME, this is not the right way to sync this!
			}
			break;
		case idActor::ACTOR_ANIM_IDLE:
			if (cinematic) {
				PlayIdleID(ANIMCHANNEL_LEGS, newLegsAnimId);
			}
			else {
				//PlayCycleID(ANIMCHANNEL_LEGS, newLegsAnimId);
				legsAnim.idleAnim = false;
				animator.CycleAnim(ANIMCHANNEL_LEGS, newLegsAnimId, gameLocal.time, 2); //FIXME, this is not the right way to sync this!
			}
		}
	}

	//FIXME, this is not the right way to sync this!
	if (head.GetEntity() && currentHeadAnim != newHeadAnimId) {
		if (cinematic) {
			head.GetEntity()->GetAnimator()->PlayAnim(ANIMCHANNEL_ALL, newHeadAnimId, gameLocal.time, 2);
		}
		else {
			head.GetEntity()->GetAnimator()->CycleAnim(ANIMCHANNEL_ALL, newHeadAnimId, gameLocal.time, 2);
		}
	}

	currentTorsoAnim = newTorsoAnimId;
	currentLegsAnim = newLegsAnimId;
	currentAnimType = newAnimType;
	currentHeadAnim = newHeadAnimId;
}


/*
=======================
idAI::CSAnimMove
======================
*/

void idAI::CSAnimMove( void ) {

	idVec3				goalPos;
	idVec3				delta;
	idVec3				goalDelta;
	float				goalDist;
	idVec3				newDest;

	idVec3 oldorigin = physicsObj.GetOrigin();
	idMat3 oldaxis = viewAxis;

	AI_BLOCKED = false;

	if ( move.moveCommand < NUM_NONMOVING_COMMANDS ){
		move.lastMoveOrigin.Zero();
		move.lastMoveTime = gameLocal.time;
	}

	move.obstacle = NULL;
	if ( (move.moveCommand == MOVE_FACE_ENEMY) && enemy.GetEntity()  ) {  //Clients don't know the enemy entity COOP
		TurnToward( turnTowardPos );
		goalPos = oldorigin;
	} else if ( (move.moveCommand == MOVE_FACE_ENTITY) && move.goalEntity.GetEntity()) { //Clients don't know the enemy entity COOP
		TurnToward( turnTowardPos );
		goalPos = oldorigin;
	} else if ( GetMovePos( goalPos ) ) {
		TurnToward( turnTowardPos ); //no need for CheckObstacleAvoidance in coop
	}

	Turn();

	if ( move.moveCommand == MOVE_SLIDE_TO_POSITION ) {
		if ( gameLocal.time < move.startTime + move.duration ) {
			goalPos = move.moveDest - move.moveDir * MS2SEC( move.startTime + move.duration - gameLocal.time );
			delta = goalPos - oldorigin;
			delta.z = 0.0f;
		} else {
			delta = move.moveDest - oldorigin;
			delta.z = 0.0f;
			StopMove( MOVE_STATUS_DONE );
		}
	} else if ( allowMove ) {
		GetMoveDelta( oldaxis, viewAxis, delta );
	} else {
		delta.Zero();
	}

	if ( move.moveCommand == MOVE_TO_POSITION ) {
		goalDelta = move.moveDest - oldorigin;
		goalDist = goalDelta.LengthFast();
		if ( goalDist < delta.LengthFast() ) {
			delta = goalDelta;
		}
	}

	physicsObj.SetDelta( delta );
	physicsObj.ForceDeltaMove( disableGravity );

	RunPhysics();

	if ( ai_debugMove.GetBool() ) {
		gameRenderWorld->DebugLine( colorCyan, oldorigin, physicsObj.GetOrigin(), 5000 );
	}

	if ( !af_push_moveables && attack.Length() && TestMelee() ) {
		DirectDamage( attack, enemy.GetEntity(), true ); //No damage in COOP
	} else {
		idEntity *blockEnt = physicsObj.GetSlideMoveEntity();
		if ( blockEnt && blockEnt->IsType( idMoveable::Type ) && blockEnt->GetPhysics()->IsPushable() ) {
			KickObstacles( viewAxis[ 0 ], kickForce, blockEnt );
		}
	}

	BlockedFailSafe();

	AI_ONGROUND = physicsObj.OnGround();

	
	idVec3 org = physicsObj.GetOrigin();

	if ( oldorigin != org ) {
		ClientTouchTriggers(); //client-side triggers only
	}
	

	if ( ai_debugMove.GetBool() ) {
		gameRenderWorld->DebugBounds( colorMagenta, physicsObj.GetBounds(), org, gameLocal.msec );
		gameRenderWorld->DebugBounds( colorMagenta, physicsObj.GetBounds(), move.moveDest, gameLocal.msec );
		gameRenderWorld->DebugLine( colorYellow, org + EyeOffset(), org + EyeOffset() + viewAxis[ 0 ] * physicsObj.GetGravityAxis() * 16.0f, gameLocal.msec, true );
		DrawRoute();
	}
	
}

/*
=====================
idAI::CSKilled
COOP: Behaviour when killed clientside
=====================
*/
void idAI::CSKilled( void ) {

	forceNetworkSync = false;
	
	idAngles ang;
	const char *modelDeath;

	// Breathing and armor loops can use body, voice or the default channel.
	StopSound( SND_CHANNEL_ANY, false );
	if ( head.GetEntity() ) {
		head.GetEntity()->StopSound( SND_CHANNEL_ANY, false );
		head.GetEntity()->GetAnimator()->ClearAllAnims( gameLocal.time, 100 );
	}

	disableGravity = false;
	move.moveType = MOVETYPE_DEAD;
	af_push_moveables = false;

	physicsObj.UseFlyMove( false );
	physicsObj.ForceDeltaMove( false );

	// end our looping ambient sound
	StopSound( SND_CHANNEL_AMBIENT, false );

	//RemoveAttachments(); //fix this later
	RemoveProjectile();

	StopMove( MOVE_STATUS_DONE );

	AI_DEAD = true;
	// make monster nonsolid
	physicsObj.SetContents( 0 );
	physicsObj.GetClipModel()->Unlink();

	Unbind();

	if ( StartRagdoll() ) {
			StartSound( "snd_death", SND_CHANNEL_VOICE, 0, false, NULL );
	}

	if ( spawnArgs.GetString( "model_death", "", &modelDeath ) ) {
		StartSound( "snd_death", SND_CHANNEL_VOICE, 0, false, NULL );
		renderEntity.shaderParms[ SHADERPARM_TIMEOFFSET ] = -MS2SEC( gameLocal.time );
		SetModel( modelDeath );
		physicsObj.SetLinearVelocity( vec3_zero );
		physicsObj.PutToRest();
		physicsObj.DisableImpact();
	}

	restartParticles = false;
		
	SetWaitState( "" );
	animator.ClearAllJoints();
	animator.ClearAllAnims( gameLocal.time, 0 );
	EndAttack();
	ClearEnemy();
	if ( getenv( "COOP_CHECK" ) ) {
		gameLocal.Printf( "COOP death %s af=%d anim=%d\n", name.c_str(), af.IsActive(), animator.CurrentAnim( ANIMCHANNEL_ALL )->AnimNum() );
	}
}

/*
=====================
idAI::CSResurrected
COOP: Behaviour when resurrected clientside
=====================
*/
void idAI::CSResurrected( void ) {
	coopPose.count=0;
	spawnArgs.Delete("coop_sync_pose");
	gameLocal.DebugPrintf("%s was resurrected\n", this->GetName());
	StopMove( MOVE_STATUS_DONE );
	Hide();
	StopRagdoll();
	SetPhysics( &physicsObj );
	AI_DEAD = false;
	forceNetworkSync = true;
}

/*
===============
idAI::Event_OverrideAnim
===============
*/
void idAI::Event_OverrideAnim( int channel ) {
	if (gameLocal.isServer) {
		currentChannelOverride = channel;
		currentNetAction = NETACTION_OVERRIDEANIM;
	}

	idActor::Event_OverrideAnim(channel);

	return;
}

/***********************************************************************

idCombatNode

***********************************************************************/

const idEventDef EV_CombatNode_MarkUsed( "markUsed" );

CLASS_DECLARATION( idEntity, idCombatNode )
	EVENT( EV_CombatNode_MarkUsed,				idCombatNode::Event_MarkUsed )
	EVENT( EV_Activate,							idCombatNode::Event_Activate )
END_CLASS

/*
=====================
idCombatNode::idCombatNode
=====================
*/
idCombatNode::idCombatNode( void ) {
	min_dist = 0.0f;
	max_dist = 0.0f;
	cone_dist = 0.0f;
	min_height = 0.0f;
	max_height = 0.0f;
	cone_left.Zero();
	cone_right.Zero();
	offset.Zero();
	disabled = false;
}

/*
=====================
idCombatNode::Save
=====================
*/
void idCombatNode::Save( idSaveGame *savefile ) const {
	savefile->WriteFloat( min_dist );
	savefile->WriteFloat( max_dist );
	savefile->WriteFloat( cone_dist );
	savefile->WriteFloat( min_height );
	savefile->WriteFloat( max_height );
	savefile->WriteVec3( cone_left );
	savefile->WriteVec3( cone_right );
	savefile->WriteVec3( offset );
	savefile->WriteBool( disabled );
}

/*
=====================
idCombatNode::Restore
=====================
*/
void idCombatNode::Restore( idRestoreGame *savefile ) {
	savefile->ReadFloat( min_dist );
	savefile->ReadFloat( max_dist );
	savefile->ReadFloat( cone_dist );
	savefile->ReadFloat( min_height );
	savefile->ReadFloat( max_height );
	savefile->ReadVec3( cone_left );
	savefile->ReadVec3( cone_right );
	savefile->ReadVec3( offset );
	savefile->ReadBool( disabled );
}

/*
=====================
idCombatNode::Spawn
=====================
*/
void idCombatNode::Spawn( void ) {
	float fov;
	float yaw;
	float height;

	min_dist = spawnArgs.GetFloat( "min" );
	max_dist = spawnArgs.GetFloat( "max" );
	height = spawnArgs.GetFloat( "height" );
	fov = spawnArgs.GetFloat( "fov", "60" );
	offset = spawnArgs.GetVector( "offset" );

	const idVec3 &org = GetPhysics()->GetOrigin() + offset;
	min_height = org.z - height * 0.5f;
	max_height = min_height + height;

	const idMat3 &axis = GetPhysics()->GetAxis();
	yaw = axis[ 0 ].ToYaw();

	idAngles leftang( 0.0f, yaw + fov * 0.5f - 90.0f, 0.0f );
	cone_left = leftang.ToForward();

	idAngles rightang( 0.0f, yaw - fov * 0.5f + 90.0f, 0.0f );
	cone_right = rightang.ToForward();

	disabled = spawnArgs.GetBool( "start_off" );
}

/*
=====================
idCombatNode::IsDisabled
=====================
*/
bool idCombatNode::IsDisabled( void ) const {
	return disabled;
}

/*
=====================
idCombatNode::DrawDebugInfo
=====================
*/
void idCombatNode::DrawDebugInfo( void ) {
	idEntity		*ent;
	idCombatNode	*node;
	idPlayer		*player = gameLocal.GetLocalPlayer();
	idVec4			color;
	idBounds		bounds( idVec3( -16, -16, 0 ), idVec3( 16, 16, 0 ) );

	for( ent = gameLocal.spawnedEntities.Next(); ent != NULL; ent = ent->spawnNode.Next() ) {
		if ( !ent->IsType( idCombatNode::Type ) ) {
			continue;
		}

		node = static_cast<idCombatNode *>( ent );
		if ( node->disabled ) {
			color = colorMdGrey;
		} else if ( player && node->EntityInView( player, player->GetPhysics()->GetOrigin() ) ) {
			color = colorYellow;
		} else {
			color = colorRed;
		}

		idVec3 leftDir( -node->cone_left.y, node->cone_left.x, 0.0f );
		idVec3 rightDir( node->cone_right.y, -node->cone_right.x, 0.0f );
		idVec3 org = node->GetPhysics()->GetOrigin() + node->offset;

		bounds[ 1 ].z = node->max_height;

		leftDir.NormalizeFast();
		rightDir.NormalizeFast();

		const idMat3 &axis = node->GetPhysics()->GetAxis();
		float cone_dot = node->cone_right * axis[ 1 ];
		if ( idMath::Fabs( cone_dot ) > 0.1 ) {
			float cone_dist = node->max_dist / cone_dot;
			idVec3 pos1 = org + leftDir * node->min_dist;
			idVec3 pos2 = org + leftDir * cone_dist;
			idVec3 pos3 = org + rightDir * node->min_dist;
			idVec3 pos4 = org + rightDir * cone_dist;

			gameRenderWorld->DebugLine( color, node->GetPhysics()->GetOrigin(), ( pos1 + pos3 ) * 0.5f, gameLocal.msec );
			gameRenderWorld->DebugLine( color, pos1, pos2, gameLocal.msec );
			gameRenderWorld->DebugLine( color, pos1, pos3, gameLocal.msec );
			gameRenderWorld->DebugLine( color, pos3, pos4, gameLocal.msec );
			gameRenderWorld->DebugLine( color, pos2, pos4, gameLocal.msec );
			gameRenderWorld->DebugBounds( color, bounds, org, gameLocal.msec );
		}
	}
}

/*
=====================
idCombatNode::EntityInView
=====================
*/
bool idCombatNode::EntityInView( idActor *actor, const idVec3 &pos ) {
	if ( !actor || ( actor->health <= 0 ) ) {
		return false;
	}

	const idBounds &bounds = actor->GetPhysics()->GetBounds();
	if ( ( pos.z + bounds[ 1 ].z < min_height ) || ( pos.z + bounds[ 0 ].z >= max_height ) ) {
		return false;
	}

	const idVec3 &org = GetPhysics()->GetOrigin() + offset;
	const idMat3 &axis = GetPhysics()->GetAxis();
	idVec3 dir = pos - org;
	float  dist = dir * axis[ 0 ];

	if ( ( dist < min_dist ) || ( dist > max_dist ) ) {
		return false;
	}

	float left_dot = dir * cone_left;
	if ( left_dot < 0.0f ) {
		return false;
	}

	float right_dot = dir * cone_right;
	if ( right_dot < 0.0f ) {
		return false;
	}

	return true;
}

/*
=====================
idCombatNode::Event_Activate
=====================
*/
void idCombatNode::Event_Activate( idEntity *activator ) {
	disabled = !disabled;
}

/*
=====================
idCombatNode::Event_MarkUsed
=====================
*/
void idCombatNode::Event_MarkUsed( void ) {
	if ( spawnArgs.GetBool( "use_once" ) ) {
		disabled = true;
	}
}


void idAI::Init_CoopScriptFix( void ) {
	LinkScriptVariables();
	if ( num_cinematics || spawnArgs.GetBool( "hide" ) || spawnArgs.GetBool( "teleport" ) || spawnArgs.GetBool( "trigger_anim" ) || gameLocal.isClient ) {
		Hide();
	} 
	StopMove( MOVE_STATUS_DONE );
}
