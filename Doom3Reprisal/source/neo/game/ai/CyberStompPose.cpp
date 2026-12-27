// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "idlib/geometry/JointTransform.h"
#include "ai/AI.h"
#include "ai/CyberStompPose.h"

namespace {
struct Leg {
	jointHandle_t thigh, shin, hock, toe, kneecap;
	bool Find( idAnimator &a, const char *side ) {
		thigh = a.GetJointHandle( va( "%supleg", side ) );
		shin = a.GetJointHandle( va( "%sloleg", side ) );
		hock = a.GetJointHandle( va( "%sankle_r", side ) );
		toe = a.GetJointHandle( va( "%stoe_r", side ) );
		kneecap = a.GetJointHandle( va( "%sknee", side ) );
		return thigh != INVALID_JOINT && shin != INVALID_JOINT && hock != INVALID_JOINT && toe != INVALID_JOINT;
	}
};
struct Rig {
	Leg left, right;
	jointHandle_t body, waist, chest, neck, fist, launcher;
	bool Find( idAnimator &a ) {
		body = a.GetJointHandle( "Body" );
		waist = a.GetJointHandle( "Waist" );
		chest = a.GetJointHandle( "Chest" );
		neck = a.GetJointHandle( "Neck" );
		fist = a.GetJointHandle( "Luparm" );
		launcher = a.GetJointHandle( "Ruparm" );
		return body != INVALID_JOINT && waist != INVALID_JOINT && a.GetJointHandle( "cyber_lfoot_dust" ) != INVALID_JOINT
			&& left.Find( a, "L" ) && right.Find( a, "R" );
	}
};

// The finale has one Cyberdemon. Gameplay keeps the current pose, while the
// renderer gets a separate palette sampled between the last two simulation ticks.
idEntityPtr<idAI> activeBoss;
const idRenderModel *activeModel = NULL;
int poseTime = -1;
int lastElapsed = 0;
int releaseTime = -1;
Rig rig;
idList<idJointQuat> previousPose, currentPose;
idList<idJointMat> drawPose;

float Ease( int time, int from, int to ) {
	const float x = idMath::ClampFloat( 0.0f, 1.0f, ( time - from ) / float( to - from ) );
	return x * x * ( 3.0f - 2.0f * x );
}

idMat3 Swing( idVec3 from, idVec3 to ) {
	from.Normalize();
	to.Normalize();
	idVec3 normal = from.Cross( to );
	if ( normal.Normalize() < 0.00001f ) return mat3_identity;
	const idMat3 start( from, normal, from.Cross( normal ) );
	const idMat3 end( to, normal, to.Cross( normal ) );
	return start.Transpose() * end;
}

void Place( const idJointMat *base, idJointMat *pose, bool *placed, jointHandle_t j, const idVec3 &p, const idMat3 &turn ) {
	pose[j].SetRotation( base[j].ToMat3() * turn );
	pose[j].SetTranslation( p );
	placed[j] = true;
}

void PlaceLeg( const Leg &leg, const idJointMat *base, idJointMat *pose, bool *placed,
		const idVec3 &shift, const idVec3 &travel, const idMat3 &footTurn ) {
	const idVec3 hip0 = base[leg.thigh].ToVec3(), knee0 = base[leg.shin].ToVec3();
	const idVec3 hock0 = base[leg.hock].ToVec3(), toe0 = base[leg.toe].ToVec3();
	const idVec3 hip = hip0 + shift;
	idVec3 toe = toe0 + travel;
	idVec3 hock = toe + ( hock0 - toe0 ) * footTurn;
	const float thighLength = ( knee0 - hip0 ).Length(), shinLength = ( hock0 - knee0 ).Length();
	// Preserve the two bone lengths even if a map or an alternate model starts
	// the action from an unusually deep crouch.
	idVec3 line = hock - hip;
	const float distance = line.Normalize();
	const float reach = idMath::ClampFloat( idMath::Fabs( thighLength - shinLength ) + 0.01f, thighLength + shinLength - 0.01f, distance );
	if ( reach != distance ) {
		const idVec3 correction = line * ( reach - distance );
		hock += correction;
		toe += correction;
	}
	idVec3 knee;
	idIK solver;
	solver.SolveTwoBones( hip, hock, knee0 - hip0, thighLength, shinLength, knee );
	const idMat3 thighTurn = Swing( knee0 - hip0, knee - hip );
	const idMat3 shinTurn = Swing( hock0 - knee0, hock - knee );
	Place( base, pose, placed, leg.thigh, hip, thighTurn );
	Place( base, pose, placed, leg.shin, knee, shinTurn );
	Place( base, pose, placed, leg.hock, hock, footTurn );
	Place( base, pose, placed, leg.toe, toe, footTurn );
	if ( leg.kneecap != INVALID_JOINT ) {
		Place( base, pose, placed, leg.kneecap, knee + ( base[leg.kneecap].ToVec3() - knee0 ) * thighTurn, thighTurn );
	}
}
} // namespace

bool CyberStompPose::Supports( idAI &boss ) {
	Rig candidate;
	return candidate.Find( *boss.GetAnimator() );
}

void CyberStompPose::Apply( idAI &boss, int elapsedMS ) {
	idAnimator &a = *boss.GetAnimator();
	const bool sameModel = activeBoss.GetEntity() == &boss && activeModel == a.ModelHandle();
	if ( !sameModel && !rig.Find( a ) ) return;
	// Resample the untouched animation rather than integrating offsets into
	// yesterday's pose. This preserves idle breathing, script blends and saves.
	a.CreateFrame( gameLocal.time, true );
	int count;
	idJointMat *joints;
	a.GetJoints( &count, &joints );
	if ( !joints || count <= 0 ) return;
	idJointMat *local = (idJointMat *)_alloca16( count * sizeof( idJointMat ) );
	idJointMat *base = (idJointMat *)_alloca16( count * sizeof( idJointMat ) );
	bool *placed = (bool *)_alloca( count * sizeof( bool ) );
	memcpy( local, joints, count * sizeof( *local ) );
	memcpy( base, joints, count * sizeof( *base ) );
	memset( placed, 0, count * sizeof( *placed ) );
	const int *parents = a.ModelDef()->JointParents();
	SIMDProcessor->UntransformJoints( local, parents, 1, count - 1 );

	const float load = Ease( elapsedMS, 0, 170 ) * ( 1.0f - Ease( elapsedMS, 170, 490 ) );
	const float weight = Ease( elapsedMS, 25, 390 ) * ( 1.0f - Ease( elapsedMS, 845, 1350 ) );
	// Slow at the top, then accelerate into the 900 ms contact without an ease-out.
	const float down = idMath::ClampFloat( 0.0f, 1.0f, ( elapsedMS - 730 ) / 170.0f );
	const float lift = Ease( elapsedMS, 160, 680 ) * ( 1.0f - down * down );
	const float compress = Ease( elapsedMS, 900, 975 ) * ( 1.0f - Ease( elapsedMS, 975, 1220 ) );
	const float settle = Ease( elapsedMS, 1080, 1220 ) * ( 1.0f - Ease( elapsedMS, 1220, 1500 ) );
	const float brace = Ease( elapsedMS, 240, 680 ) * ( 1.0f - Ease( elapsedMS, 800, 1160 ) );
	const idVec3 shift( -4.5f * lift + 5.0f * compress, -16.0f * weight + 3.0f * compress, -8.0f * load + 3.0f * lift - 12.0f * compress + 1.8f * settle );
	const idVec3 step( 23.0f * lift, 6.0f * lift, 71.0f * lift );
	const idMat3 toeTilt = idAngles( -16.0f * lift, -6.0f * lift, 5.0f * lift ).ToMat3();
	Place( base, joints, placed, rig.body, base[rig.body].ToVec3() + shift, mat3_identity );
	PlaceLeg( rig.left, base, joints, placed, shift, step, toeTilt );
	PlaceLeg( rig.right, base, joints, placed, shift, vec3_origin, mat3_identity );

	for ( int i = 1; i < count; ++i ) {
		if ( placed[i] ) continue;
		joints[i] = local[i];
		joints[i] *= joints[parents[i]];
		// The hips lead, then the rib cage and heavy launcher catch up. Rotating
		// after FK preserves the installed idle and propagates motion to the fingers.
		if ( i == rig.waist ) joints[i].SetRotation( joints[i].ToMat3() * idAngles( -7.0f * lift + 6.0f * compress, -5.0f * brace, 7.0f * weight ).ToMat3() );
		if ( i == rig.chest ) joints[i].SetRotation( joints[i].ToMat3() * idAngles( -4.0f * brace + 4.0f * compress - 2.0f * settle, 3.0f * brace, -3.0f * weight ).ToMat3() );
		if ( i == rig.neck ) joints[i].SetRotation( joints[i].ToMat3() * idAngles( 6.0f * brace - 3.0f * compress, 2.0f * brace, -3.0f * weight ).ToMat3() );
		if ( i == rig.fist ) joints[i].SetRotation( joints[i].ToMat3() * idAngles( -10.0f * brace + 5.0f * compress, 8.0f * brace, -9.0f * weight ).ToMat3() );
		if ( i == rig.launcher ) joints[i].SetRotation( joints[i].ToMat3() * idAngles( 11.0f * brace - 3.0f * compress + 2.0f * settle, -4.0f * brace, 5.0f * weight ).ToMat3() );
	}
	const bool continuous = sameModel && poseTime == gameLocal.previousTime && currentPose.Num() == count;
	previousPose.SetNum( count );
	currentPose.SetNum( count );
	drawPose.SetNum( count );
	for ( int i = 0; i < count; ++i ) {
		const idJointQuat next = joints[i].ToJointQuat();
		previousPose[i] = continuous ? currentPose[i] : next;
		currentPose[i] = next;
	}
	activeBoss = &boss;
	activeModel = a.ModelHandle();
	poseTime = gameLocal.time;
	lastElapsed = elapsedMS;
	releaseTime = -1;
}

void CyberStompPose::Draw( float fraction ) {
	idAI *boss = activeBoss.GetEntity();
	if ( !boss || boss->IsHidden() || boss->GetModelDefHandle() < 0 ) return;
	renderEntity_t view = *boss->GetRenderEntity();
	if ( view.numJoints != currentPose.Num() || view.hModel != activeModel ) return;
	const bool releasing = releaseTime >= 0;
	if ( !releasing && poseTime != gameLocal.time ) return;
	if ( releasing ) {
		const int now = gameLocal.previousTime + idMath::Ftoi( fraction * ( gameLocal.time - gameLocal.previousTime ) );
		fraction = Ease( now, releaseTime, releaseTime + 260 );
		boss->GetAnimator()->CreateFrame( gameLocal.time, false );
		if ( fraction >= 1.0f || boss->health <= 0 || gameLocal.inCinematic || gameLocal.time < releaseTime ) {
			gameRenderWorld->UpdateEntityDef( boss->GetModelDefHandle(), &view );
			activeBoss = NULL;
			releaseTime = -1;
			return;
		}
	}
	for ( int i = 0; i < view.numJoints; ++i ) {
		idQuat orientation;
		idVec3 position;
		const idJointQuat &from = releasing ? currentPose[i] : previousPose[i];
		const idJointQuat to = releasing ? view.joints[i].ToJointQuat() : currentPose[i];
		orientation.Slerp( from.q, to.q, fraction );
		position.Lerp( from.t, to.t, fraction );
		drawPose[i].SetRotation( orientation.ToMat3() );
		drawPose[i].SetTranslation( position );
	}
	view.joints = drawPose.Ptr();
	view.bounds.ExpandSelf( 14.0f );
	gameRenderWorld->UpdateEntityDef( boss->GetModelDefHandle(), &view );
}

void CyberStompPose::Clear( idAI &boss, bool easeOut ) {
	if ( activeBoss.GetEntity() != &boss ) return;
	boss.GetAnimator()->CreateFrame( gameLocal.time, true );
	// If weapon fire exposes him during the windup, immediately release the
	// gameplay skeleton. The visible foot eases down without another impact.
	if ( easeOut && releaseTime < 0 && lastElapsed < 1460 && boss.health > 0 && !boss.IsHidden() && !gameLocal.inCinematic ) {
		releaseTime = gameLocal.time;
		poseTime = -1;
		return;
	}
	if ( easeOut && releaseTime >= 0 && boss.health > 0 && !boss.IsHidden() && !gameLocal.inCinematic ) return;
	if ( !boss.IsHidden() && boss.GetModelDefHandle() >= 0 ) gameRenderWorld->UpdateEntityDef( boss.GetModelDefHandle(), boss.GetRenderEntity() );
	activeBoss = NULL;
	activeModel = NULL;
	poseTime = -1;
	releaseTime = -1;
}
