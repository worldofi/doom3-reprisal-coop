// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "idlib/geometry/JointTransform.h"
#include "ai/AI.h"
#include "Player.h"
#include "Item.h"
#include "WorldSpawn.h"
#include "Misc.h"
#include "framework/DeclSkin.h"
#include "gamesys/SysCvar.h"

namespace {
const char *const disarmedKey = "reprisal_range_disarmed";
const char *const punchKey = "reprisal_range_punch";

// Rotate the skinned bone along the shortest arc, keeping its existing twist.
idMat3 AimBone( const idMat3 &axis, idVec3 before, idVec3 after ) {
	before.Normalize();
	after.Normalize();
	idVec3 normal = before.Cross( after );
	if ( normal.Normalize() < .0001f ) return axis;
	const idMat3 from( before, normal, before.Cross( normal ) );
	const idMat3 to( after, normal, after.Cross( normal ) );
	return axis * from.Transpose() * to;
}

// A left swipe on the pistol guard's own skeleton. Translate the hips in
// model space, turn the spine, then sweep the wrist across the forward axis.
// The wrist is relative to the moving shoulder, in fractions of arm length.
struct swipeKey_t {
	idVec3 weight;
	idVec3 turn;
	idVec3 wrist;
};
const int keyMS = 55;
const swipeKey_t swipe[] = {
	{ idVec3( 0,0,0 ),         idVec3( 0, 0, 0 ),    idVec3( .10f, .34f,-.89f ) },
	{ idVec3( -.4f,-.5f,-.7f ),idVec3( 3, 5,-2 ),    idVec3( .00f, .42f,-.77f ) },
	{ idVec3( -1,-1,-1.7f ),   idVec3( 7, 13,-5 ),   idVec3( -.16f, .59f,-.57f ) },
	{ idVec3( -1,-1,-2.5f ),   idVec3( 9, 18,-7 ),   idVec3( -.20f, .77f,-.29f ) },
	{ idVec3( 0,-.6f,-2.7f ),  idVec3( 12, 12,-7 ),  idVec3( .02f, .85f,-.04f ) },
	{ idVec3( 1,0,-2.3f ),     idVec3( 17,-6,-4 ),   idVec3( .54f, .73f, .11f ) },
	{ idVec3( 2.8f,.8f,-2 ),   idVec3( 22,-23, 1 ),  idVec3( .94f, .20f, .04f ) },
	{ idVec3( 4,1,-2.2f ),     idVec3( 25,-36, 5 ),  idVec3( .94f,-.27f,-.11f ) },
	{ idVec3( 4.3f,1,-3 ),     idVec3( 26,-47, 8 ),  idVec3( .63f,-.66f,-.28f ) },
	{ idVec3( 4,1,-3.6f ),     idVec3( 25,-52, 10 ), idVec3( .31f,-.71f,-.50f ) },
	{ idVec3( 3,1,-3.6f ),     idVec3( 23,-49, 9 ),  idVec3( .16f,-.58f,-.68f ) },
	{ idVec3( 2,1,-3.1f ),     idVec3( 20,-40, 7 ),  idVec3( .13f,-.32f,-.80f ) },
	{ idVec3( 1,.5f,-2.3f ),   idVec3( 16,-29, 4 ),  idVec3( .13f,-.04f,-.86f ) },
	{ idVec3( .4f,0,-1.6f ),   idVec3( 11,-17, 2 ),  idVec3( .12f, .18f,-.90f ) },
	{ idVec3( 0,0,-.8f ),      idVec3( 6,-7, 0 ),    idVec3( .10f, .30f,-.90f ) },
	{ idVec3( 0,0,-.2f ),      idVec3( 2,-2, 0 ),    idVec3( .10f, .34f,-.89f ) },
	{ idVec3( 0,0,0 ),         idVec3( 0, 0, 0 ),    idVec3( .10f, .34f,-.89f ) }
};
const int lastKey = sizeof(swipe)/sizeof(swipe[0])-1;
const int swingMS = lastKey*keyMS;

float Ease( float t ) {
	t = idMath::ClampFloat( 0, 1, t );
	return t*t*(3-2*t);
}

idVec3 SwipeSample( float frame, idVec3 swipeKey_t::*channel ) {
	const int i = int(frame);
	const float t = frame-i;
	const idVec3 &a = swipe[Max(0,i-1)].*channel, &b = swipe[i].*channel;
	const idVec3 &c = swipe[i+1].*channel, &d = swipe[Min(lastKey,i+2)].*channel;
	const idVec3 tangent = (c-a)*(1-t) - (d-b)*t;
	return b + (c-b)*Ease(t) + tangent*(.5f*t*(1-t));
}
}

bool idAI::CanLosePistol() const {
	// The riflemen and shield carriers also use the pistol combat script.
	const char *type = GetEntityDefName();
	return ( !idStr::Icmp( type, "monster_zsec_pistol" ) || !idStr::Icmp( type, "monster_zsec_pistol_slowfire" ) ) &&
	       !spawnArgs.GetBool( disarmedKey ) && !spawnArgs.FindKey( "reprisal_pair_peer" ) &&
	       animator.GetJointHandle( "pistol" ) != INVALID_JOINT && animator.GetAnim( "run1" ) && animator.GetAnim( "stand" );
}

void idAI::DisarmPistol( const idVec3 &shotDirection ) {
	if ( health <= 0 || spawnArgs.GetBool( disarmedKey ) ) return;
	idVec3 origin; idMat3 axis;
	if ( !GetJointWorldTransform( animator.GetJointHandle( "pistol" ), gameLocal.time, origin, axis ) ) return;
	const char *item = spawnArgs.GetString( "def_dropDeathItem9" );
	if ( *item ) {
		idEntity *gun = idMoveableItem::DropItem( item, origin, axis, shotDirection*52 + idVec3(0,0,42), 0, 0 );
		if ( gun ) {
			if ( spawnArgs.GetInt( "reprisal_test_desk" ) )
				gun->spawnArgs.SetInt( "reprisal_test_desk", spawnArgs.GetInt( "reprisal_test_desk" ) );
			if ( spawnArgs.GetBool( "reprisal_range_pistol" ) )
				gun->spawnArgs.SetInt( "inv_ammo_bullets", spawnArgs.GetInt( "reprisal_range_rounds" ) );
			gun->GetPhysics()->SetAngularVelocity( viewAxis[1]*3.5f );
		}
	}
	// The death skin hides the gun and its muzzle flash. Only drop it once.
	SetSkin( declManager->FindSkin( spawnArgs.GetString( "skin_dropDeath" ) ) );
	if ( *item ) spawnArgs.Set( "reprisal_disarmed_item", item );
	spawnArgs.Delete( "def_dropDeathItem9" );
	EndZSecCover();
	spawnArgs.SetBool( disarmedKey, true );
	muzzleFlashEnd = gameLocal.time;
	BeginWoundedMelee();
	animator.CycleAnim( ANIMCHANNEL_ALL, animator.GetAnim( "run1" ), gameLocal.time, 120 );
	if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Disarmed %s, hp %d\n", GetName(), health );
}

void idAI::PoseUnarmedPunch( int elapsed ) {
	enum { BODY, SPINE, CHEST, NECK, UPPER, FORE, HAND, WRIST, INDEX, LEFT, RIGHT=LEFT+3, COUNT=RIGHT+3 };
	static const char *names[COUNT] = { "Body", "SPINNER", "Chest", "loneckcontrol",
		"Luparm", "Lloarm", "Lhand", "Lhand1", "Lindex1",
		"Lupleg", "Lloleg", "Lankle_r", "Rupleg", "Rloleg", "Rankle_r" };
	jointHandle_t j[COUNT];
	for ( int i = 0; i < COUNT; ++i ) {
		j[i] = animator.GetJointHandle( names[i] );
		if ( j[i] == INVALID_JOINT ) continue;
		if ( elapsed < 0 || elapsed >= swingMS ) animator.ClearJoint( j[i] );
	}
	if ( elapsed < 0 || elapsed >= swingMS ) return;
	const float frame = elapsed/float(keyMS);
	const float influence = Ease(frame/3) * Ease((lastKey-frame)/4);
	const idVec3 weight = SwipeSample( frame, &swipeKey_t::weight );
	const idVec3 turn = SwipeSample( frame, &swipeKey_t::turn );
	const idVec3 reach = SwipeSample( frame, &swipeKey_t::wrist );

	// Restore the underlying blended pose before solving. Keep the existing
	// joint records through the swing instead of reallocating them every tick.
	for ( int i = UPPER; i < COUNT; ++i )
		if ( i != HAND && i != INDEX && j[i] != INVALID_JOINT )
			animator.SetJointAxis( j[i], JOINTMOD_NONE, mat3_identity );
	animator.SetJointPos( j[BODY], JOINTMOD_WORLD, weight );
	const idAngles rotation( turn.x, turn.y, turn.z );
	animator.SetJointAxis( j[SPINE], JOINTMOD_WORLD, (rotation*.56f).ToMat3() );
	animator.SetJointAxis( j[CHEST], JOINTMOD_WORLD, (rotation*.44f).ToMat3() );
	animator.SetJointAxis( j[NECK], JOINTMOD_WORLD, (rotation*(-.66f)).ToMat3() );

	idVec3 pos[COUNT]; idMat3 axis[COUNT];
	for ( int i = UPPER; i < COUNT; ++i ) {
		if ( !animator.GetJointTransform( j[i], gameLocal.time, pos[i], axis[i] ) ) return;
	}
	// Brace on the leading foot and allow the trailing heel to lift. Preserve
	// both leg lengths while the weight moves, without translating the actor.
	const float step = Ease((frame-1)/4) * Ease((15-frame)/4);
	for ( int hip = LEFT; hip <= RIGHT; hip += 3 ) {
		const int knee = hip+1, ankle = hip+2;
		const idVec3 offset = hip == LEFT ? idVec3( 7*step, 0, 6*step*(1-step) ) : idVec3( 0, 0, 1.5f*step );
		const idVec3 foot = pos[ankle]-weight+offset;
		const idVec3 thigh = pos[knee]-pos[hip], shin = pos[ankle]-pos[knee];
		const idVec3 pole = thigh - shin;
		idVec3 bend;
		if ( walkIK.SolveTwoBones( pos[hip], foot, pole, thigh.Length(), shin.Length(), bend ) ) {
			animator.SetJointAxis( j[hip], JOINTMOD_WORLD_OVERRIDE, AimBone(axis[hip],thigh,bend-pos[hip]) );
			animator.SetJointAxis( j[knee], JOINTMOD_WORLD_OVERRIDE, AimBone(axis[knee],shin,foot-bend) );
			animator.SetJointAxis( j[ankle], JOINTMOD_WORLD_OVERRIDE, axis[ankle] );
		}
	}

	const idVec3 arm = pos[FORE]-pos[UPPER], forearm = pos[HAND]-pos[FORE];
	const float length = arm.Length()+forearm.Length();
	idVec3 desired = reach*length;
	desired.Truncate( length-.35f );
	idVec3 goal;
	goal.Lerp( pos[HAND], pos[UPPER]+desired, influence );
	// Keep the elbow outside the chest through the follow-through.
	const idVec3 pole = (arm-forearm)*(1-influence) + idVec3(-4,10,-7)*influence;
	idVec3 elbow;
	if ( walkIK.SolveTwoBones( pos[UPPER], goal, pole, arm.Length(), forearm.Length(), elbow ) ) {
		animator.SetJointAxis( j[UPPER], JOINTMOD_WORLD_OVERRIDE, AimBone(axis[UPPER],arm,elbow-pos[UPPER]) );
		animator.SetJointAxis( j[FORE], JOINTMOD_WORLD_OVERRIDE, AimBone(axis[FORE],forearm,goal-elbow) );
		const idMat3 hand = AimBone( axis[WRIST], forearm, goal-elbow );
		const idVec3 finger = (pos[INDEX]-pos[WRIST]) * axis[WRIST].Transpose() * hand;
		idVec3 direction;
		direction.Lerp( finger, (goal-elbow)*.42f, influence );
		animator.SetJointAxis( j[WRIST], JOINTMOD_WORLD_OVERRIDE, AimBone(hand,finger,direction) );
	}
}

void idAI::UpdateDisarmedGuard() {
	const int now = gameLocal.time;
	if ( combatReactUntil > now ) {
		if ( spawnArgs.FindKey(punchKey) ) {
			PoseUnarmedPunch( -1 );
			spawnArgs.Delete( punchKey );
		}
		idVec3 delta = vec3_origin;
		if ( bootPushUntil ) AddBootMotion( delta );
		physicsObj.SetDelta( delta );
		RunPhysics();
		return;
	}
	idPlayer *target = gameLocal.GetLocalPlayer();
	const bool live = target && target->health > 0 && !target->IsHidden() && !target->fl.notarget;
	int start = spawnArgs.GetInt( punchKey, "-1" );
	bool running = false;
	const idMat3 oldAxis = viewAxis;
	idVec3 motion = vec3_origin;
	if ( start < 0 && live ) {
		const idVec3 org = physicsObj.GetOrigin(), dest = target->GetPhysics()->GetOrigin();
		idVec3 toward = dest - org; toward.z = 0;
		const float distance = toward.Normalize();
		trace_t sight;
		gameLocal.clip.TracePoint( sight, org+idVec3(0,0,45), dest+idVec3(0,0,43), MASK_SHOT_BOUNDINGBOX, this );
		const bool clear = sight.fraction == 1 || sight.c.entityNum == target->entityNumber;
		const bool close = clear && distance <= 44 && idMath::Fabs( dest.z - org.z ) < 24;
		idVec3 goal = dest;
		bool route = clear;
		if ( !clear && aas ) {
			aasPath_t path;
			const int fromArea = PointReachableAreaNum(org), toArea = PointReachableAreaNum(dest);
			if ( fromArea && toArea && PathToGoal(path,fromArea,org,toArea,dest) ) { goal = path.moveGoal; route = true; }
		}
		if ( route ) {
			if ( !close ) { idVec3 adjusted; CheckObstacleAvoidance(goal,adjusted); goal=adjusted; }
			TurnToward( goal ); Turn();
			if ( close && toward*viewAxis[0] > .90f && now >= spawnArgs.GetInt("reprisal_range_next_punch") ) {
				walkIK.ClearJointMods();
				for ( int i = 0; i < lookJoints.Num(); ++i ) animator.ClearJoint( lookJoints[i] );
				start = now;
				spawnArgs.SetInt( punchKey, now );
				spawnArgs.Delete( "reprisal_range_punch_contact" );
				StartSound( "snd_melee_attack_1", SND_CHANNEL_VOICE, 0, false, NULL );
			} else if ( !close ) {
				idVec3 step = goal-org; step.z = 0;
				running = step.Normalize() > 2 && step*viewAxis[0] > .5f;
			}
		}
	}
	const int next = animator.GetAnim( running ? "run1" : "stand" );
	if ( animator.CurrentAnim( ANIMCHANNEL_ALL )->AnimNum() != next ) {
		animator.CycleAnim( ANIMCHANNEL_ALL, next, now, 115 );
	}
	if ( running ) GetMoveDelta( oldAxis,viewAxis,motion );
	if ( start >= 0 ) {
		const int elapsed = now-start;
		PoseUnarmedPunch( elapsed );
		if ( live && elapsed >= 305 && elapsed <= 420 && !spawnArgs.GetBool( "reprisal_range_punch_contact" ) ) {
			idVec3 shoulder, fist; idMat3 axis; trace_t hit;
			GetJointWorldTransform( animator.GetJointHandle("Luparm"), now, shoulder, axis );
			GetJointWorldTransform( animator.GetJointHandle("Lindex1"), now, fist, axis );
			const idBounds knuckles( idVec3(-4,-4,-4),idVec3(4,4,4) );
			gameLocal.clip.TraceBounds( hit,shoulder,fist,knuckles,MASK_SHOT_BOUNDINGBOX,this );
			if ( hit.fraction < 1 && hit.c.entityNum == target->entityNumber ) {
				spawnArgs.SetBool( "reprisal_range_punch_contact", true );
				if ( g_debugDamage.GetBool() ) gameLocal.Printf( "Disarmed %s punch at %d (+%d ms)\n", GetName(), now, elapsed );
				const char *damage = "melee_zombie_maint_Left";
				const idDict *melee = gameLocal.FindEntityDefDict( damage, false );
				if ( melee ) ApplyMeleeHit( target, damage, *melee );
			}
		}
		if ( elapsed >= swingMS ) {
			spawnArgs.Delete( punchKey );
			spawnArgs.SetInt( "reprisal_range_next_punch", start+1100 );
		}
	}
	if ( health <= 0 ) return;
	if ( bootPushUntil ) AddBootMotion( motion );
	const idVec3 previous = physicsObj.GetOrigin();
	physicsObj.SetDelta( motion ); physicsObj.ForceDeltaMove( false );
	RunPhysics();
	AI_ONGROUND = physicsObj.OnGround();
	if ( previous != physicsObj.GetOrigin() ) TouchTriggers();
}
