#include "sys/platform.h"
#include "renderer/RenderWorld.h"
#include "idlib/geometry/JointTransform.h"
#include "renderer/ModelManager.h"
#include "Game_local.h"
#include "Player.h"
#include "Camera.h"
#include "Light.h"
#include "Mover.h"
#include "Misc.h"
#include "Weapon.h"
#include "ai/AI.h"
#include "CoopPresentation.h"

float RemakeRenderFraction();

namespace CoopPresentation {

static const int HISTORY = 12;

struct sample_t {
	int time;
	idVec3 origin;
	idMat3 axis;
	// Cinematic poses are kept, because a cut or the end of a cue replaces the animations before the old shot has been shown to its end.
	idJointMat *joints;
	int numJoints;
	int anims[ANIM_NumAnimChannels];
};

struct track_t {
	int spawnId = -1;
	int count = 0;
	sample_t samples[HISTORY] = {};
	idJointMat *joints = NULL;
	int numJoints = 0;
	bool dirty = false;
	int listed = -1;
	// Pose submitted by the current draw, used by whatever is bound to this entity.
	int drawn = -1;
	idVec3 origin;
	idMat3 axis;
	const idJointMat *drawnJoints = NULL;
};

struct cameraSample_t {
	int time;
	idEntityPtr<idCamera> camera;
	idVec3 origin;
	idMat3 axis;
	float fov;
};

static track_t *tracks[MAX_GENTITIES];
static idList<int> roots;
static idList<cameraSample_t> cameras;
static int newestSnapshot = -1;
static int drawCount = 0;
static double shownLag = 48.0;
static double lastWall = 0.0;
static double playTime = 0.0;	// local prediction clock
static double steadyTime = 0.0;	// the same clock without its packet jitter
static double pastTime = 0.0;	// steady clock, delayed until server poses exist

static track_t &Track( const idEntity *ent ) {
	track_t *&slot = tracks[ent->entityNumber];
	if ( !slot ) slot = new track_t;
	const int id = gameLocal.GetSpawnId( ent );
	if ( slot->spawnId != id ) {
		slot->spawnId = id;
		slot->count = 0;
		slot->dirty = false;
		slot->listed = slot->drawn = -1;
	}
	return *slot;
}

static bool Drawable( idEntity *ent ) {
	return ent->GetModelDefHandle() >= 0 || ent->IsType( idLight::Type );
}

static void Animations( idEntity *ent, int *anims ) {
	idAnimator *animator = ent->GetAnimator();
	for ( int i = 0; i < ANIM_NumAnimChannels; ++i ) anims[i] = animator ? animator->CurrentAnim( i )->AnimNum() ^ ( animator->CurrentAnim( i )->GetStartTime() << 10 ) : 0;
}

static void Resize( idJointMat *&joints, int &count, int wanted ) {
	if ( count == wanted ) return;
	Mem_Free16( joints );
	joints = wanted ? static_cast<idJointMat *>( Mem_Alloc16( wanted * sizeof( idJointMat ) ) ) : NULL;
	count = wanted;
}

static void Remember( idEntity *ent ) {
	const renderEntity_t &pose = *ent->GetRenderEntity();
	track_t &track = Track( ent );
	// Prediction runs again from every snapshot and may revise the newest ticks.
	while ( track.count && track.samples[track.count - 1].time >= gameLocal.time ) --track.count;
	if ( track.count && gameLocal.time - track.samples[track.count - 1].time > 160 ) track.count = 0;
	if ( track.count == HISTORY ) {
		const sample_t oldest = track.samples[0];
		memmove( track.samples, track.samples + 1, sizeof( sample_t ) * ( HISTORY - 1 ) );
		track.samples[HISTORY - 1] = oldest;	// hands its joint buffer over
		--track.count;
	}
	sample_t &now = track.samples[track.count];
	now.time = gameLocal.time;
	now.origin = pose.origin;
	now.axis = pose.axis;
	const bool animated = ( gameLocal.inCinematic || gameLocal.GetCamera() ) && ent->GetAnimator() && pose.joints;
	Resize( now.joints, now.numJoints, animated ? pose.numJoints : 0 );
	if ( animated ) {
		memcpy( now.joints, pose.joints, pose.numJoints * sizeof( idJointMat ) );
		Animations( ent, now.anims );
	}
	++track.count;
}

void Snapshot( int serverTime ) {
	if ( newestSnapshot > serverTime + 1000 ) Clear();
	newestSnapshot = serverTime;
}

void Record() {
	roots.SetNum( 0, false );
	const idPlayer *local = gameLocal.GetLocalPlayer();
	auto list = [&]( idEntity *ent ) {
		idEntity *root = ent->GetTeamMaster();
		if ( !root ) root = ent;
		if ( root == local || root->IsType( idWeapon::Type ) ) return;
		track_t &track = Track( root );
		if ( track.listed == gameLocal.framenum ) return;
		track.listed = gameLocal.framenum;
		roots.Append( root->entityNumber );
		for ( idEntity *part = root; part; part = part->GetNextTeamEntity() ) {
			// Carried props only move when a snapshot rebinds them. Put them into the hand on every tick.
			if ( part != root && part->IsType( idAnimated::Type ) && part->GetBindJoint() != INVALID_JOINT &&
			     part->GetPhysics()->IsType( idPhysics_Static::Type ) && part->GetPhysics()->Evaluate( gameLocal.msec, gameLocal.time ) ) {
				part->UpdateVisuals();
				part->Present();
			}
			if ( Drawable( part ) ) Remember( part );
		}
	};
	for ( idEntity *ent = gameLocal.snapshotEntities.Next(); ent; ent = ent->snapshotNode.Next() ) list( ent );
	for ( idEntity *ent = gameLocal.activeEntities.Next(); ent; ent = ent->activeNode.Next() ) list( ent );

	while ( cameras.Num() && cameras[cameras.Num() - 1].time >= gameLocal.time ) cameras.SetNum( cameras.Num() - 1, false );
	if ( cameras.Num() >= HISTORY ) cameras.RemoveIndex( 0 );
	cameraSample_t &now = cameras.Alloc();
	now.time = gameLocal.time;
	now.camera = gameLocal.GetCamera();
	now.origin.Zero();
	now.axis.Identity();
	now.fov = 0.0f;
	// Animated cameras are evaluated directly, so only cameras riding an entity need a history.
	if ( gameLocal.GetCamera() && gameLocal.GetCamera()->IsType( idCameraView::Type ) ) {
		renderView_t view;
		memset( &view, 0, sizeof( view ) );
		gameLocal.GetCamera()->GetViewParms( &view );
		now.origin = view.vieworg;
		now.axis = view.viewaxis;
		now.fov = view.fov_x;
	}
}

static void Advance() {
	const double wall = Sys_MillisecondsPrecise();
	const double elapsed = idMath::ClampFloat( 0.0f, 100.0f, float( wall - lastWall ) );
	lastWall = wall;
	playTime = gameLocal.previousTime + double( RemakeRenderFraction() ) * ( gameLocal.time - gameLocal.previousTime );
	const double error = playTime - ( steadyTime + elapsed );
	if ( fabs( error ) > 60.0 ) steadyTime = playTime;
	else steadyTime += elapsed + Max( -elapsed * 0.02, Min( elapsed * 0.02, error * 0.02 ) );
	// All server-driven poses share one delay. It grows when a snapshot is late
	// and shrinks very slowly, so relative motion never wobbles.
	const double needed = steadyTime - newestSnapshot + 4.0;
	if ( needed > shownLag + 200.0 || needed < 0.0 ) shownLag = idMath::ClampFloat( 32.0f, 160.0f, float( needed ) );
	else if ( needed > shownLag ) shownLag += Min( needed - shownLag, elapsed * 0.1 );
	else if ( shownLag > 32.0 ) shownLag -= Min( shownLag - needed, elapsed * 0.005 );
	const double wanted = steadyTime - shownLag;
	pastTime = ( wanted < pastTime && pastTime - wanted < 100.0 ) ? pastTime : wanted;
}

static bool Sample( const track_t &track, double time, idVec3 &origin, idMat3 &axis ) {
	if ( track.count < 2 ) return false;
	int next = 1;
	while ( next < track.count - 1 && track.samples[next].time < time ) ++next;
	const sample_t &from = track.samples[next - 1], &to = track.samples[next];
	const float f = idMath::ClampFloat( 0.0f, 1.0f, float( ( time - from.time ) / ( to.time - from.time ) ) );
	if ( ( to.origin - from.origin ).LengthSqr() > Square( 64.0f ) ) {
		origin = f < 1.0f ? from.origin : to.origin;
		axis = f < 1.0f ? from.axis : to.axis;
		return true;
	}
	origin.Lerp( from.origin, to.origin, f );
	axis = from.axis.Compare( to.axis, 0.00001f ) ? to.axis : idQuat().Slerp( from.axis.ToQuat(), to.axis.ToQuat(), f ).ToMat3();
	return true;
}

// The pose recorded around the moment on display.
static bool FormerPose( const track_t &track, double time, int numJoints, idJointMat *output ) {
	if ( track.count < 2 ) return false;
	int next = 1;
	while ( next < track.count - 1 && track.samples[next].time < time ) ++next;
	const sample_t &from = track.samples[next - 1], &to = track.samples[next];
	if ( from.numJoints != numJoints || time < from.time || time >= to.time ) return false;
	if ( to.numJoints != numJoints || memcmp( from.anims, to.anims, sizeof( from.anims ) ) ) {
		memcpy( output, from.joints, numJoints * sizeof( idJointMat ) );
		return true;
	}
	const float f = float( ( time - from.time ) / ( to.time - from.time ) );
	const float *a = from.joints->ToFloatPtr(), *b = to.joints->ToFloatPtr();
	float *mixed = output->ToFloatPtr();
	for ( int i = 0; i < numJoints * 12; ++i ) mixed[i] = a[i] + ( b[i] - a[i] ) * f;
	return true;
}

static void DrawTeam( idEntity *root, bool cinematic ) {
	idAI *actor = root->IsType( idAI::Type ) ? static_cast<idAI *>( root ) : NULL;
	bool serverPose = false;
	idVec3 rootOrigin;
	idMat3 rootAxis;
	if ( actor ) serverPose = actor->SampleCoopMotion( pastTime, rootOrigin, rootAxis );
	const double time = ( cinematic || serverPose ) ? pastTime : playTime;

	for ( idEntity *part = root; part; part = part->GetNextTeamEntity() ) {
		if ( !Drawable( part ) || part->IsHidden() || part->IsType( idWeapon::Type ) ) continue;
		const renderEntity_t &tick = *part->GetRenderEntity();
		track_t &track = Track( part );
		idVec3 origin = tick.origin;
		idMat3 axis = tick.axis;
		idAFEntity_Base *rig = part->IsType( idAFEntity_Base::Type ) ? static_cast<idAFEntity_Base *>( part ) : NULL;
		const bool ragdoll = rig && rig->IsActiveAF();
		idEntity *master = part->GetBindMaster();
		const track_t *base = master ? tracks[master->entityNumber] : NULL;

		if ( ragdoll ) {
			// Networked ragdolls already interpolate their bodies on the simulation tick.
		} else if ( part == root ) {
			if ( serverPose ) {
				origin = rootOrigin;
				axis = rootAxis;
			} else {
				Sample( track, time, origin, axis );
			}
		} else if ( base && base->drawn == drawCount && ( serverPose || part->GetBindJoint() != INVALID_JOINT ) ) {
			// Carry the part along with the joint or model that is actually being shown.
			const renderEntity_t &old = *master->GetRenderEntity();
			const jointHandle_t joint = part->GetBindJoint();
			idVec3 before = old.origin, after = base->origin;
			idMat3 fromAxis = old.axis, toAxis = base->axis;
			if ( joint >= 0 && joint < old.numJoints && old.joints && base->drawnJoints ) {
				before += old.joints[joint].ToVec3() * fromAxis;
				after += base->drawnJoints[joint].ToVec3() * toAxis;
				fromAxis = old.joints[joint].ToMat3() * fromAxis;
				toAxis = base->drawnJoints[joint].ToMat3() * toAxis;
			}
			const idMat3 delta = fromAxis.Transpose() * toAxis;
			origin = after + ( tick.origin - before ) * delta;
			axis = tick.axis * delta;
		} else {
			Sample( track, time, origin, axis );
		}

		const idJointMat *joints = tick.joints;
		idAnimator *animator = part->GetAnimator();
		if ( !ragdoll && animator && tick.joints && tick.numJoints > 0 && ( cinematic || animator->IsAnimating( gameLocal.time ) ) ) {
			Resize( track.joints, track.numJoints, tick.numJoints );
			if ( cinematic && FormerPose( track, time, tick.numJoints, track.joints ) ) joints = track.joints;
			else if ( animator->IsAnimating( gameLocal.time ) && animator->SamplePresentationJoints( idMath::Ftoi( float( time - gameLocal.time ) ) + gameLocal.time, track.joints ) ) joints = track.joints;
		}
		track.drawn = drawCount;
		track.origin = origin;
		track.axis = axis;
		track.drawnJoints = joints;

		const bool moved = joints != tick.joints || !origin.Compare( tick.origin, 0.0001f ) || !axis.Compare( tick.axis, 0.00001f );
		if ( !moved && !track.dirty ) continue;
		track.dirty = moved;
		if ( part->GetModelDefHandle() >= 0 && tick.hModel ) {
			renderEntity_t pose = tick;
			pose.origin = origin;
			pose.axis = axis;
			pose.joints = const_cast<idJointMat *>( joints );
			gameRenderWorld->UpdateEntityDef( part->GetModelDefHandle(), &pose );
		}
		if ( part->IsType( idLight::Type ) ) {
			const idLight *lamp = static_cast<const idLight *>( part );
			if ( lamp->GetLightDefHandle() >= 0 ) {
				renderLight_t light = lamp->GetRenderLight();
				const idMat3 delta = tick.axis.Transpose() * axis;
				light.origin = origin + ( light.origin - tick.origin ) * delta;
				light.axis *= delta;
				gameRenderWorld->UpdateLightDef( lamp->GetLightDefHandle(), &light );
			}
		}
	}
}

#ifdef COOP_TEST
static void Report( const renderView_t &shown, const renderView_t &tick, int camera ) {
	static const char *wanted = getenv( "COOP_JITTER" );
	if ( !wanted ) return;
	for ( int i = 0; i < roots.Num(); ++i ) {
		for ( idEntity *part = gameLocal.entities[roots[i]]; part; part = part->GetNextTeamEntity() ) {
		if ( part->IsHidden() || ( !part->GetAnimator() && !part->IsType( idMover::Type ) ) ) continue;
		const track_t &track = Track( part );
		if ( track.drawn != drawCount ) continue;
		// Ships fly by their skeleton, far away from their origin.
		const bool ship = idStr::FindText( part->GetName(), "ship", false ) >= 0 && track.drawnJoints && part->GetRenderEntity()->numJoints > 1;
		const int bone = ship ? part->GetRenderEntity()->numJoints - 1 : 0;
		const idVec3 now = ( track.origin + ( ship ? track.drawnJoints[bone].ToVec3() * track.axis : vec3_origin ) - shown.vieworg ) * shown.viewaxis.Transpose();
		if ( now.x < 8 || now.x > ( ship ? 200000 : 2500 ) || fabs( now.y ) > now.x || fabs( now.z ) > now.x ) continue;
		const idVec3 old = ( track.origin + ( ship ? part->GetRenderEntity()->joints[bone].ToVec3() * track.axis : vec3_origin ) - tick.vieworg ) * tick.viewaxis.Transpose();
		gameLocal.Printf( "JIT %s %.3f %.2f %.4f %.4f %.4f %.4f %d %.1f %s %d\n", part->GetName(), Sys_MillisecondsPrecise(), pastTime,
			960 * now.y / now.x, 960 * now.z / now.x, 960 * old.y / old.x, 960 * old.z / old.x, camera, now.x, part->GetBindMaster() ? part->GetBindMaster()->GetName() : "-", part->GetBindJoint() );
		}
	}
}
#endif

void Draw() {
	if ( gameLocal.time <= 0 ) return;
	++drawCount;
	Advance();
#ifdef COOP_TEST
	static const bool clocks = getenv( "COOP_JITTER" ) != NULL;
	if ( clocks ) gameLocal.Printf( "CLK %.3f %.3f %.3f %d %d %d %.2f\n", lastWall, playTime, pastTime, gameLocal.time, newestSnapshot, gameLocal.time - gameLocal.previousTime, shownLag );
#endif
	const bool cinematic = gameLocal.inCinematic || gameLocal.GetCamera();
	for ( int i = 0; i < roots.Num(); ++i ) {
		idEntity *root = gameLocal.entities[roots[i]];
		// Bindings may have changed since the tick; the new team is listed by the next one.
		if ( root && !root->GetBindMaster() ) DrawTeam( root, cinematic );
	}
#ifdef COOP_TEST
	if ( clocks && gameLocal.GetLocalPlayer() && gameLocal.GetLocalPlayer()->GetRenderView() ) {
		renderView_t view = *gameLocal.GetLocalPlayer()->GetRenderView();
		gameLocal.GetLocalPlayer()->InterpolateRenderView( view );
		for ( int i = 0; i < roots.Num(); ++i ) {
			idEntity *root = gameLocal.entities[roots[i]];
			if ( !root || !root->IsType( idElevator::Type ) ) continue;
			idStr line = va( "LIFT %.3f %.3f", lastWall, view.vieworg.z );
			for ( idEntity *part = root; part; part = part->GetNextTeamEntity() ) if ( Drawable( part ) ) line += va( " %s=%.3f", part->GetName(), Track( part ).drawn == drawCount ? Track( part ).origin.z : part->GetRenderEntity()->origin.z );
			gameLocal.Printf( "%s\n", line.c_str() );
		}
	}
#endif
}

const idJointMat *Shown( idEntity &ent, idVec3 &origin, idMat3 &axis ) {
	const renderEntity_t &tick = *ent.GetRenderEntity();
	const track_t *track = tracks[ent.entityNumber];
	if ( track && track->spawnId == gameLocal.GetSpawnId( &ent ) && track->drawn == drawCount && track->drawnJoints ) {
		origin = track->origin;
		axis = track->axis;
		return track->drawnJoints;
	}
	origin = tick.origin;
	axis = tick.axis;
	return tick.joints;
}

bool Camera( renderView_t &view ) {
	if ( !gameLocal.GetCamera() || !cameras.Num() ) return false;
	int next = 0;
	while ( next < cameras.Num() - 1 && cameras[next].time < pastTime ) ++next;
	int prev = next > 0 ? next - 1 : 0;
	// Keep the shot that belongs to the moment on display; a cut must not show the old poses.
	idCamera *camera = cameras[prev].camera.GetEntity();
	if ( !camera ) camera = gameLocal.GetCamera();
#ifdef COOP_TEST
	const renderView_t tick = view;
#endif
	if ( camera->IsType( idCameraView::Type ) ) {
		const cameraSample_t &from = cameras[prev], &to = cameras[next];
		if ( from.fov <= 0.0f ) return false;
		view.vieworg = from.origin;
		view.viewaxis = from.axis;
		if ( to.camera.GetEntity() == camera && to.time > from.time && ( to.origin - from.origin ).LengthSqr() < Square( 64.0f ) ) {
			const float f = idMath::ClampFloat( 0.0f, 1.0f, float( ( pastTime - from.time ) / ( to.time - from.time ) ) );
			view.vieworg.Lerp( from.origin, to.origin, f );
			view.viewaxis = idQuat().Slerp( from.axis.ToQuat(), to.axis.ToQuat(), f ).ToMat3();
		}
		gameLocal.CalcFov( from.fov, view.fov_x, view.fov_y );
	} else {
		idCamera::presentTime = idMath::Ftoi( float( pastTime - gameLocal.time ) ) + gameLocal.time;
		camera->GetViewParms( &view );
		idCamera::presentTime = -1;
	}
#ifdef COOP_TEST
	Report( view, tick, camera->entityNumber );
#endif
	return true;
}

void Clear() {
	for ( int i = 0; i < MAX_GENTITIES; ++i ) {
		if ( !tracks[i] ) continue;
		Mem_Free16( tracks[i]->joints );
		for ( sample_t &sample : tracks[i]->samples ) Mem_Free16( sample.joints );
		delete tracks[i];
		tracks[i] = NULL;
	}
	roots.Clear();
	cameras.Clear();
	newestSnapshot = -1;
	shownLag = 48.0;
	pastTime = playTime = steadyTime = 0.0;
}

}
