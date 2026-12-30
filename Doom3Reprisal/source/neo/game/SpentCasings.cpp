#include "sys/platform.h"
#include "renderer/ModelManager.h"
#include "gamesys/SysCvar.h"
#include "WorldSpawn.h"
#include "Actor.h"
#include "Projectile.h"
#include "SpentCasings.h"
#include "CorpseGore.h"
#include "CoopScenery.h"

static idCVar g_casingLimit("g_casingLimit","512",CVAR_GAME|CVAR_ARCHIVE|CVAR_INTEGER|CVAR_NOCHEAT,
	"Maximum player shell cases in flight and on the ground, 0 disables ejection",0,8192);

namespace {
// Savegames store these indices. Keep the two original shell models first.
const char *const settledModels[] = {
	"models/weapons/shell1/mshell_lo.lwo",
	"models/weapons/shell1/sshell_bigger.lwo",
	"models/gibs/head_pork.lwo",
	"models/reprisal/gore/fragments/arm_muscle_fold.ase",
	"models/reprisal/gore/fragments/torn_muscle_chunk.ase",
	"models/reprisal/gore/fragments/thigh_muscle_lobe.ase",
	"models/reprisal/gore/fragments/shred.ase",
	"models/reprisal/gore/fragments/lobe.ase",
	"models/reprisal/gore/fragments/wedge.ase",
	"models/reprisal/gore/fragments/chip.ase",
	"models/reprisal/gore/fragments/sliver.ase",
	"models/reprisal/gore/fragments/fiber.ase",
	"models/reprisal/gore/fragments/knot.ase",
	"models/reprisal/gore/fragments/flake.ase",
	"models/reprisal/gore/fragments/split.ase",
	"models/reprisal/gore/fragments/bicep_bundle.ase",
	"models/reprisal/gore/fragments/wrist_cuff.ase",
	"models/reprisal/gore/fragments/ulna_splint.ase",
	"models/reprisal/gore/fragments/forearm_tendon.ase",
	"models/reprisal/gore/fragments/calf_belly.ase",
	"models/reprisal/gore/fragments/patella.ase",
	"models/reprisal/gore/fragments/tibia_spike.ase",
	"models/reprisal/gore/fragments/hamstring_strip.ase",
	"models/reprisal/gore/fragments/skull_plate.ase",
	"models/reprisal/gore/fragments/cheek_pad.ase",
	"models/reprisal/gore/fragments/jaw_arc.ase",
	"models/reprisal/gore/fragments/temple_shard.ase",
	"models/reprisal/gore/fragments/cartilage_nub.ase",
	"models/reprisal/gore/fragments/fascia_ribbon.ase",
	"models/reprisal/gore/fragments/elbow_hook.ase",
	"models/reprisal/gore/fragments/palm_fan.ase",
	"models/reprisal/gore/fragments/radius_flake.ase",
	"models/reprisal/gore/fragments/triceps_tail.ase",
	"models/reprisal/gore/fragments/heel_block.ase",
	"models/reprisal/gore/fragments/femur_head.ase",
	"models/reprisal/gore/fragments/fibula_needle.ase",
	"models/reprisal/gore/fragments/quad_leaf.ase",
	"models/reprisal/gore/fragments/imp_ridge.ase",
	"models/reprisal/gore/fragments/imp_clutches.ase",
	"models/reprisal/gore/fragments/imp_brow.ase",
	"models/reprisal/gore/fragments/security_pauldrons.ase",
	"models/reprisal/gore/fragments/security_brace.ase",
	"models/reprisal/gore/fragments/security_webbing.ase",
	"models/reprisal/gore/fragments/commando_lash.ase",
	"models/reprisal/gore/fragments/commando_spurs.ase",
	"models/reprisal/gore/fragments/commando_band.ase",
	"models/reprisal/gore/fragments/work_cuff.ase",
	"models/reprisal/gore/fragments/work_badge.ase",
	"models/reprisal/gore/fragments/work_seam.ase",
	"models/reprisal/gore/fragments/lab_cuff.ase",
	"models/reprisal/gore/fragments/lab_badge.ase",
	"models/reprisal/gore/fragments/lab_seam.ase",
	"models/reprisal/gore/fragments/chest_arc.ase",
	"models/reprisal/gore/fragments/torn_loop.ase",
	"models/reprisal/gore/fragments/muscle_rosette.ase",
	"models/reprisal/gore/fragments/civil_collar.ase",
	"models/reprisal/gore/fragments/jumpsuit_pocket.ase",
	"models/reprisal/gore/fragments/heavy_fold.ase"
};
// Stored in the existing model-kind field, so older save records still read identically.
const int charredFlag = 1 << 12;
const int maxPerBatch = 32;
const int firstFleshModel = 2;
const int numModels = sizeof( settledModels ) / sizeof( settledModels[0] );
static_assert( numModels == firstFleshModel + SpentCasings::FLESH_MODEL_COUNT, "debris model table" );
const int limits[] = { 8192, 2048 };
int counts[] = { 0, 0 };
bool visible[] = { true, true };
unsigned int modelSerial = 0;

struct ShellPose {
	idVec3 origin;
	idMat3 axis;
	float scale;
};

// Keep physics axes, light projection and tangent frames orthonormal. The
// geometry receives the exact same uniform scale in flight and after landing.
void BuildPosedModel( idRenderModel &model, const idRenderModel &source, const ShellPose *poses, int numPoses ) {
	for ( int i = 0; i < source.NumBaseSurfaces(); ++i ) {
		const modelSurface_t &shell = *source.Surface( i );
		if ( !shell.shader->IsDrawn() || !shell.geometry || !shell.geometry->numIndexes ) continue;
		const srfTriangles_t &base = *shell.geometry;
		srfTriangles_t *tri = model.AllocSurfaceTriangles( base.numVerts * numPoses, base.numIndexes * numPoses );
		for ( int j = 0; j < numPoses; ++j ) {
			const ShellPose &pose = poses[j];
			const int first = tri->numVerts;
			for ( int v = 0; v < base.numVerts; ++v ) {
				idDrawVert &vert = tri->verts[tri->numVerts++];
				vert = base.verts[v];
				vert.xyz = pose.origin + (vert.xyz * pose.scale) * pose.axis;
				vert.normal *= pose.axis;
				vert.tangents[0] *= pose.axis;
				vert.tangents[1] *= pose.axis;
			}
			for ( int k = 0; k < base.numIndexes; ++k ) tri->indexes[tri->numIndexes++] = first + base.indexes[k];
		}
		modelSurface_t surface = {};
		surface.id = i;
		surface.shader = shell.shader;
		surface.geometry = tri;
		model.AddSurface( surface );
	}
	model.FinishSurfaces();
}

float fragmentVolumes[SpentCasings::FLESH_MODEL_COUNT] = {};
bool fleshMediaReady = false;

struct Batch {
	idEntityPtr<idEntity> support;
	int kind = 0;
	int area = -1;
	idVec3 center;
	idList<ShellPose> poses;
	idBounds queryBounds;
	idRenderModel *model = NULL;
	int handle = -1;
	bool pending = false;

	Batch() { queryBounds.Clear(); }

	void Hide() {
		if ( handle != -1 ) gameRenderWorld->FreeEntityDef( handle );
		handle = -1;
	}

	~Batch() {
		Hide();
		if ( model ) renderModelManager->FreeModel( model );
	}

	void Build() {
		Hide();
		if ( !model ) model = renderModelManager->AllocModel();
		model->InitEmpty( va( "_remakeSpentCasings_%u", ++modelSerial ) );
		const idRenderModel *source = renderModelManager->FindModel( settledModels[kind & ~charredFlag] );
		BuildPosedModel( *model, *source, poses.Ptr(), poses.Num() );
		queryBounds = model->Bounds();
	}

	void Place() {
		idEntity *floor = support.GetEntity();
		if ( !visible[kind >= firstFleshModel] || !floor || ( floor != gameLocal.world && floor->IsHidden() ) ) {
			Hide();
			return;
		}
		const idMat3 &axis = floor == gameLocal.world ? mat3_identity : floor->GetPhysics()->GetAxis();
		const idVec3 origin = floor == gameLocal.world ? center : floor->GetPhysics()->GetOrigin() + center * axis;
		const renderEntity_t *last = handle == -1 ? NULL : gameRenderWorld->GetRenderEntity( handle );
		if ( last && origin == last->origin && axis == last->axis ) return;
		renderEntity_t entity = {};
		entity.entityNum = RENDER_ENTITY_DECORATION;
		entity.origin = origin;
		entity.axis = axis;
		entity.hModel = model;
		if ( kind & charredFlag ) entity.customShader = declManager->FindMaterial( SpentCasings::charredMaterial );
		entity.bounds = model->Bounds();
		entity.noShadow = true;
		for ( int i = 0; i < 4; ++i ) entity.shaderParms[i] = 1.0f;
		if ( handle == -1 ) handle = gameRenderWorld->AddEntityDef( &entity );
		else gameRenderWorld->UpdateEntityDef( handle, &entity );
	}
};

idList<Batch *> batches, dirty, onMovers, fleshBatches, caseBatches;
idList<idDebris *> flyingCases;
// Registered on launch/restore and removed by the entity destructor. Avoid scanning
// the level's entities (or all the brass batches) for each travelling pellet.
idList<idDebris *> flyingFlesh;

void Dirty( Batch *batch ) {
	if ( !batch->pending ) dirty.Append( batch );
	batch->pending = true;
}

void Keep( idEntity *floor, int kind, const idPhysics &physics, float scale ) {
	const bool world = floor == gameLocal.world;
	const idMat3 inverse = world ? mat3_identity : floor->GetPhysics()->GetAxis().Transpose();
	const idVec3 point = world ? physics.GetOrigin() : ( physics.GetOrigin() - floor->GetPhysics()->GetOrigin() ) * inverse;
	const int area = world ? gameRenderWorld->PointInArea( point ) : -1;
	Batch *batch = NULL;
	for ( int i = batches.Num() - 1; i >= 0; --i ) {
		Batch *b = batches[i];
		if ( b->kind == kind && b->area == area && b->support.GetEntity() == floor && b->poses.Num() < maxPerBatch &&
				( point - b->center ).LengthSqr() < Square( 128.0f ) ) {
			batch = b;
			break;
		}
	}
	if ( !batch ) {
		batch = new Batch;
		batch->support = floor;
		batch->kind = kind;
		batch->area = area;
		batch->center = point;
		batches.Append( batch );
		if ( kind >= firstFleshModel ) fleshBatches.Append( batch );
		else caseBatches.Append( batch );
		if ( !world ) onMovers.Append( batch );
	}
	ShellPose &pose = batch->poses.Alloc();
	pose.origin = point - batch->center;
	pose.axis = physics.GetAxis() * inverse;
	pose.scale = scale;
	if ( kind >= firstFleshModel ) {
		idBounds bounds;
		bounds.FromTransformedBounds( physics.GetBounds(), pose.origin, pose.axis );
		batch->queryBounds.AddBounds( bounds );
	}
	++counts[kind >= firstFleshModel];
	Dirty( batch );
}
}

const char *const SpentCasings::charredMaterial = "models/reprisal/scorch/charred_skin";

const char *SpentCasings::FleshModel( fleshModel_t kind ) {
	return settledModels[firstFleshModel + kind];
}

float SpentCasings::FleshVolume( fleshModel_t kind ) {
	float &cached = fragmentVolumes[kind];
	if ( cached > 0.0f ) return cached;
	const idRenderModel *model = renderModelManager->CheckModel( FleshModel( kind ) );
	if ( !model || model->IsDefaultModel() ) return 0.0f;
	const idVec3 center = model->Bounds().GetCenter();
	double sum = 0.0;
	for ( int i = 0; i < model->NumBaseSurfaces(); ++i ) {
		const modelSurface_t &surface = *model->Surface( i );
		if ( !surface.shader->IsDrawn() || !surface.geometry ) continue;
		const srfTriangles_t &mesh = *surface.geometry;
		for ( int t = 0; t + 2 < mesh.numIndexes; t += 3 ) {
			const idVec3 a = mesh.verts[mesh.indexes[t]].xyz - center;
			const idVec3 b = mesh.verts[mesh.indexes[t+1]].xyz - center;
			const idVec3 c = mesh.verts[mesh.indexes[t+2]].xyz - center;
			sum += a * b.Cross( c );
		}
	}
	cached = idMath::Fabs( static_cast<float>( sum / 6.0 ) );
	return cached;
}

void SpentCasings::PrecacheFlesh() {
	if ( fleshMediaReady ) return;
	for ( int i = 0; i < FLESH_MODEL_COUNT; ++i ) {
		FleshVolume( static_cast<fleshModel_t>(i) );
	}
	declManager->FindMaterial( "models/reprisal/gore/darkblood" );
	declManager->FindType( DECL_PARTICLE, "reprisal_blood_ribbon", false );
	declManager->FindType( DECL_PARTICLE, "reprisal_chunk_trail", false );
	fleshMediaReady = true;
}

int SpentCasings::AvailableFleshSlots() {
	static const int flightCap[]={128,80,40,16};
	int available = Min(g_chunkLimit.GetInteger(),flightCap[GorePressure()]);
	// Num() on idLinkList scans the entire map. The live count follows
	// the same register, restore and release operations even within a volley.
	available = Min( available, ENTITYNUM_MAX_NORMAL - MAX_CLIENTS - gameLocal.spawnedEntityCount - 48 );
	for ( int i = 0; available > 0 && i < flyingFlesh.Num(); ++i ) {
		if ( !flyingFlesh[i]->IsHidden() ) --available;
	}
	return Max( 0, available );
}

void SpentCasings::TrackFleshFlight( idDebris &fragment ) {
	flyingFlesh.AddUnique( &fragment );
}

void SpentCasings::ForgetFleshFlight( idDebris &fragment ) {
	flyingFlesh.Remove( &fragment );
}

bool SpentCasings::HasFleshFragments() {
	return ( counts[1] || flyingFlesh.Num() ) && g_bloodEffects.GetBool() && gameLocal.world && CoopScenery::GorePaint();
}

void SpentCasings::SetFleshFlightArgs( idDict &args ) {
	// Launch installs the scaled collision box. A temporary copy of the visual
	// mesh would be loaded and discarded by SetPhysics on this same tick.
	args.SetBool( "noclipmodel", true );
	args.SetBool( "reprisal_flesh_fragment", true );
	args.SetBool( "noshadows", true );
	args.SetFloat( "gravity", gameLocal.GetGravity().Length() );
	args.SetFloat( "fuse", 1.2f );
	args.SetFloat( "linear_friction", 0.14f );
	args.SetFloat( "angular_friction", 0.37f );
	args.SetFloat( "contact_friction", 0.72f );
	args.SetFloat( "bounce", 0.24f );
}

namespace {
struct FragmentRef {
	idDebris *live;
	Batch *batch;
	int index;
};

bool BatchTransform( const Batch &batch, idVec3 &origin, idMat3 &axis ) {
	idEntity *support = batch.support.GetEntity();
	if ( !support || ( support != gameLocal.world && support->IsHidden() ) ) return false;
	const bool world = support == gameLocal.world;
	axis = world ? mat3_identity : support->GetPhysics()->GetAxis();
	origin = world ? batch.center : support->GetPhysics()->GetOrigin() + batch.center * axis;
	return true;
}

template<class Visitor>
void VisitFlesh( const idVec3 &start, const idVec3 &end, float padding, const Visitor &visit ) {
	for ( int i = 0; i < flyingFlesh.Num(); ++i ) {
		idDebris *fragment = flyingFlesh[i];
		const idRenderModel *model = fragment->GetRenderEntity()->hModel;
		if ( fragment->IsHidden() || !model ) continue;
		const idPhysics *physics = fragment->GetPhysics();
		if ( !physics->GetAbsBounds().Expand( padding ).LineIntersection( start, end ) ) continue;
		const ShellPose pose = { physics->GetOrigin(), physics->GetAxis(), 1.0f };
		visit( FragmentRef{ fragment, NULL, -1 }, *model, pose );
	}
	for ( int i = 0; i < fleshBatches.Num(); ++i ) {
		Batch *batch = fleshBatches[i];
		idVec3 origin;
		idMat3 axis;
		if ( batch->support.GetEntityNum() == ENTITYNUM_WORLD ) {
			origin = batch->center;
			axis = mat3_identity;
			if ( !batch->queryBounds.IsCleared() && !batch->queryBounds.Expand( padding ).LineIntersection( start - origin, end - origin ) ) continue;
		} else {
			if ( !BatchTransform( *batch, origin, axis ) ) continue;
			const idMat3 inverse = axis.Transpose();
			if ( !batch->queryBounds.IsCleared() && !batch->queryBounds.Expand( padding ).LineIntersection(
					( start - origin ) * inverse, ( end - origin ) * inverse ) ) continue;
		}
		const idRenderModel *model = renderModelManager->CheckModel( settledModels[batch->kind & ~charredFlag] );
		if ( !model || model->IsDefaultModel() ) continue;
		for ( int j = 0; j < batch->poses.Num(); ++j ) {
			const ShellPose &stored = batch->poses[j];
			const ShellPose pose = { origin + stored.origin * axis, stored.axis * axis, stored.scale };
			visit( FragmentRef{ NULL, batch, j }, *model, pose );
		}
	}
}

// Remove the baked pose only after its rigid body is ready. Both use the same
// source mesh, scale and mover-relative transform. Ordinary brass never enters here.
idDebris *WakeStored( Batch &batch, int index ) {
	idVec3 origin;
	idMat3 axis;
	if ( !BatchTransform( batch, origin, axis ) ) return NULL;
	const ShellPose &pose = batch.poses[index];
	idDict args;
	SpentCasings::SetFleshFlightArgs( args );
	const int modelKind = batch.kind & ~charredFlag;
	args.Set( "model", settledModels[modelKind] );
	if ( batch.kind & charredFlag ) args.Set( "shader", SpentCasings::charredMaterial );
	args.SetFloat( "reprisal_fragment_scale", pose.scale );
	const float volume = SpentCasings::FleshVolume( static_cast<SpentCasings::fleshModel_t>( modelKind - firstFleshModel ) );
	args.SetFloat( "mass", idMath::ClampFloat( 0.04f, 4.0f, volume * pose.scale * pose.scale * pose.scale * 0.006f ) );
	idDebris *fragment = static_cast<idDebris *>( gameLocal.SpawnEntityType( idDebris::Type, &args ) );
	if ( !fragment ) return NULL;
	fragment->Create( NULL, origin + pose.origin * axis, pose.axis * axis );
	fragment->Launch();
	batch.poses.RemoveIndex( index );
	--counts[1];
	if ( batch.poses.Num() ) {
		batch.Hide();
		Dirty( &batch );
	} else {
		dirty.Remove( &batch );
		onMovers.Remove( &batch );
		batches.Remove( &batch );
		fleshBatches.Remove( &batch );
		delete &batch;
	}
	return fragment;
}

// Keep the closest two-sided triangle on the segment. This leaves gaps between
// splinters and the empty corners of their bounding boxes shootable.
bool TraceMesh( const idRenderModel &model, const ShellPose &pose, const idVec3 &start,
                const idVec3 &end, float &fraction, idVec3 &normal ) {
	const idMat3 inverse = pose.axis.Transpose() * ( 1.0f / pose.scale );
	const idVec3 localStart = ( start - pose.origin ) * inverse;
	const idVec3 delta = ( end - start ) * inverse;
	if ( !model.Bounds().LineIntersection( localStart, localStart + delta * fraction ) ) return false;
	bool found = false;
	for ( int s = 0; s < model.NumBaseSurfaces(); ++s ) {
		const modelSurface_t &surface = *model.Surface( s );
		if ( !surface.shader->IsDrawn() || !surface.geometry ) continue;
		const srfTriangles_t &tri = *surface.geometry;
		for ( int t = 0; t + 2 < tri.numIndexes; t += 3 ) {
			const idVec3 &a = tri.verts[tri.indexes[t]].xyz;
			const idVec3 e1 = tri.verts[tri.indexes[t+1]].xyz - a;
			const idVec3 e2 = tri.verts[tri.indexes[t+2]].xyz - a;
			const idVec3 cross = delta.Cross( e2 );
			const float det = e1 * cross;
			if ( idMath::Fabs( det ) < 1e-8f ) continue;
			const idVec3 offset = localStart - a;
			const float u = ( offset * cross ) / det;
			if ( u < 0.0f || u > 1.0f ) continue;
			const idVec3 q = offset.Cross( e1 );
			const float v = ( delta * q ) / det;
			if ( v < 0.0f || u + v > 1.0f ) continue;
			const float f = ( e2 * q ) / det;
			if ( f < 0.0f || f >= fraction ) continue;
			fraction = f;
			normal = e1.Cross( e2 ) * pose.axis;
			if ( det < 0.0f ) normal = -normal;
			found = true;
		}
	}
	return found;
}
}

idDebris *SpentCasings::TraceFleshFragment( const idVec3 &start, const idVec3 &end, idVec3 &point, idVec3 &normal, int pelletVolley ) {
	if ( !HasFleshFragments() || start == end ) return NULL;
	FragmentRef best = { NULL, NULL, -1 };
	float fraction = 1.0f;
	VisitFlesh( start, end, 0.0f, [&]( const FragmentRef &ref, const idRenderModel &model, const ShellPose &pose ) {
		// One discharge is simultaneous. A chip thrown by its first pellet cannot stop the remaining pellets.
		if ( pelletVolley >= 0 && ref.live && ref.live->spawnArgs.GetInt("reprisal_fragment_volley","-1") == pelletVolley ) return;
		if ( TraceMesh( model, pose, start, end, fraction, normal ) ) best = ref;
	} );
	if ( !best.live && ( !best.batch || !AvailableFleshSlots() ) ) return NULL;
	idDebris *fragment = best.live ? best.live : WakeStored( *best.batch, best.index );
	if ( fragment ) {
		if ( !best.live ) fragment->GetPhysics()->PutToRest();
		point = start + ( end - start ) * fraction;
		normal.Normalize();
	}
	return fragment;
}

bool SpentCasings::KickFleshFragments( const idVec3 &toe, const idVec3 &forward, const idVec3 &up,
                                      float reach, float strength, const idEntity *player ) {
	if ( !HasFleshFragments() || reach <= 0.0f || strength <= 0.0f ) return false;
	const float pileRadius = 21.0f;
	const float bootRadius = 12.0f;
	struct KickPart { FragmentRef ref; idVec3 center; };
	idList<KickPart> nearby;
	int anchor = -1;
	float first = reach;
	VisitFlesh( toe, toe + forward * reach, pileRadius, [&]( const FragmentRef &ref, const idRenderModel &model, const ShellPose &pose ) {
		const idBounds &bounds = model.Bounds();
		const idVec3 center = pose.origin + ( bounds.GetCenter() * pose.scale ) * pose.axis;
		const idVec3 fromToe = center - toe;
		const float depth = fromToe * forward;
		const float extent = Min( 6.0f, bounds.GetRadius( bounds.GetCenter() ) * pose.scale );
		if ( depth < 0.0f || depth - extent >= reach ) return;
		const float acrossSqr = ( fromToe - forward * depth ).LengthSqr();
		if ( acrossSqr > Square( pileRadius + extent ) ) return;
		trace_t sight;
		if ( gameLocal.clip.TracePoint( sight, toe, center, MASK_SHOT_BOUNDINGBOX | CONTENTS_CORPSE, player ) ) return;
		const int i = nearby.Append( KickPart{ ref, center } );
		if ( acrossSqr <= Square( bootRadius + extent ) && depth - extent < first ) {
			anchor = i;
			first = depth - extent;
		}
	} );
	if ( anchor < 0 ) return false;

	const int maxKicked = 16;
	idVec3 centroid = vec3_origin;
	int members = 0;
	for ( int i = 0; i < nearby.Num(); ++i ) {
		if ( ( nearby[i].center - nearby[anchor].center ).LengthSqr() <= Square( pileRadius ) ) {
			centroid += nearby[i].center;
			++members;
		}
	}
	centroid /= members;
	int slots = AvailableFleshSlots();
	int kicked = 0;
	// Visit the recorded indices in descending order so waking one stored pose
	// cannot move a still-pending neighbour's index in the same batch.
	for ( int i = nearby.Num() - 1; i >= 0 && kicked < maxKicked; --i ) {
		const KickPart &part = nearby[i];
		if ( kicked == maxKicked - 1 && i > anchor ) continue;
		if ( ( part.center - nearby[anchor].center ).LengthSqr() > Square( pileRadius ) ) continue;
		idDebris *fragment = part.ref.live;
		if ( !fragment && slots > 0 ) {
			fragment = WakeStored( *part.ref.batch, part.ref.index );
			if ( fragment ) --slots;
		}
		if ( !fragment ) continue;
		idVec3 outward = part.center - centroid;
		outward -= up * ( outward * up );
		if ( outward.Normalize() < 0.25f ) {
			// Coincident centers still fan out on separate trajectories.
			float sn, cs;
			idMath::SinCos( 2.39996f * fragment->entityNumber, sn, cs );
			outward = forward * cs + up.Cross( forward ) * sn;
		}
		const idVec3 velocity = ( forward * 128.0f + outward * 100.0f + up * ( 82.0f + 6.0f * ( fragment->entityNumber % 5 ) ) ) * strength;
		corpseGore::PushLimbAtContact( *fragment, part.center - forward * 1.0f, velocity );
		++kicked;
	}
	return kicked > 0;
}

void SpentCasings::IgniteFleshFragments( const idVec3 &eye, const idVec3 &forward, float range, float slope ) {
	if ( !gameLocal.world || !CoopScenery::GorePaint() || !g_bloodEffects.GetBool() ) return;
	// Fragments lose their collision models when batched. Only bring back a
	// handful of visible pieces, in reverse order so pose indices remain valid.
	FragmentRef selected[8];
	int count = 0, traces = 0;
	int slots = AvailableFleshSlots();
	VisitFlesh(eye,eye+forward*range,range*slope+8.0f,[&](const FragmentRef &ref, const idRenderModel &model, const ShellPose &pose) {
		if ( count >= 8 || traces >= 24 ) return;
		if ( ref.live ) {
			if ( ref.live->spawnArgs.FindKey("reprisal_dragon_loose") ||
			     !idStr::Icmp(ref.live->spawnArgs.GetString("shader"),charredMaterial) ) return;
		} else if ( slots <= 0 || (ref.batch->kind & charredFlag) ) return;
		const idVec3 center = pose.origin + (model.Bounds().GetCenter()*pose.scale)*pose.axis;
		const idVec3 delta = center - eye;
		const float depth = delta * forward;
		if ( depth <= 0 || depth > range || (delta-forward*depth).LengthSqr() > Square(slope*depth+1.5f) ) return;
		trace_t path;
		++traces;
		gameLocal.clip.TracePoint(path,eye,center,MASK_SOLID,NULL);
		if ( path.fraction < 1.0f ) return;
		selected[count++] = ref;
		if ( !ref.live ) --slots;
	});
	while ( count > 0 ) {
		const FragmentRef &ref = selected[--count];
		idDebris *fragment = ref.live ? ref.live : WakeStored(*ref.batch,ref.index);
		if ( fragment ) gameLocal.world->IgniteRemains(*fragment);
	}
}

void SpentCasings::WakeFleshFragments( const idVec3 &origin, float radius ) {
	if ( !counts[1] || !HasFleshFragments() || radius <= 0.0f ) return;
	int available = Min( 32, AvailableFleshSlots() );
	for ( int i = fleshBatches.Num() - 1; i >= 0 && available > 0; --i ) {
		Batch *batch = fleshBatches[i];
		idVec3 batchOrigin;
		idMat3 axis;
		if ( !BatchTransform( *batch, batchOrigin, axis ) ) continue;
		const idVec3 localBlast = ( origin - batchOrigin ) * axis.Transpose();
		if ( !batch->pending && batch->model && !batch->model->Bounds().Expand( radius ).ContainsPoint( localBlast ) ) continue;
		const idRenderModel *model = renderModelManager->CheckModel( settledModels[batch->kind & ~charredFlag] );
		if ( !model || model->IsDefaultModel() ) continue;
		const idVec3 modelCenter = model->Bounds().GetCenter();
		for ( int j = batch->poses.Num() - 1; j >= 0 && available > 0; --j ) {
			const ShellPose &pose = batch->poses[j];
			const idVec3 center = batchOrigin + ( pose.origin + ( modelCenter * pose.scale ) * pose.axis ) * axis;
			if ( corpseGore::BlastExposure( origin, radius, center, NULL ) <= 0.0f ) continue;
			if ( !WakeStored( *batch, j ) ) return;
			--available;
		}
	}
}

idRenderModel *SpentCasings::CreateScaledModel( const idRenderModel &source, float scale ) {
	idRenderModel *model = renderModelManager->AllocModel();
	// SaveRenderEntity records this canonical name. Restore rebuilds the
	// unregistered instance from the original mesh and the saved spawn argument.
	model->InitEmpty( source.Name() );
	const ShellPose pose = { vec3_origin, mat3_identity, scale };
	BuildPosedModel( *model, source, &pose, 1 );
	return model;
}

int SpentCasings::CaseCount() { return counts[0]+flyingCases.Num(); }

bool SpentCasings::CanEjectCase() {
	if ( gameLocal.isMultiplayer ) return true;
	// Bound live rigid bodies independently of the batched display limit.
	static const int live[] = { 96, 64, 36, 20 };
	return flyingCases.Num() < Min( g_casingLimit.GetInteger(), live[idMath::ClampInt(0,3,GorePressure())] );
}

void SpentCasings::TrackCase( idDebris &debris ) {
	debris.spawnArgs.SetBool( "rp_spent_case", true );
	flyingCases.AddUnique( &debris );
}

void SpentCasings::ForgetCase( idDebris &debris ) {
	if ( debris.spawnArgs.GetBool("rp_spent_case") ) {
		flyingCases.Remove( &debris );
		debris.spawnArgs.Delete("rp_spent_case");
	}
}

bool SpentCasings::FinishFlight( idDebris &debris ) {
	if ( !CoopScenery::GorePaint() || !gameLocal.world || debris.IsHidden() ) return true;
	const idRenderModel *model = debris.GetRenderEntity()->hModel;
	if ( !model ) return true;
	int kind = 0;
	while ( kind < numModels && idStr::IcmpPath( model->Name(), settledModels[kind] ) ) ++kind;
	if ( kind == numModels ) return true;
	const bool flesh = kind >= firstFleshModel;
	if ( !flesh && !g_casingLimit.GetInteger() ) return true;
	// Rejoin the normal compact charred batch after the last flame.
	if ( flesh && debris.spawnArgs.FindKey("reprisal_dragon_loose") &&
	     gameLocal.time - debris.spawnArgs.GetInt("reprisal_dragon_loose") < corpseGore::DRAGON_REMAINS_END_MS + 350 ) return false;
	if ( flesh && (!g_corpseLimit.GetInteger() || !g_chunkLimit.GetInteger()) ) return true;
	if ( counts[flesh] >= limits[flesh] || ( flesh && !debris.spawnArgs.GetBool( "reprisal_flesh_fragment" ) ) ) return true;
	const idPhysics &physics = *debris.GetPhysics();
	if ( physics.IsAtRest() || physics.GetLinearVelocity().LengthSqr() < Square( 5.0f ) ) {
		for ( int i = 0; i < physics.GetNumContacts(); ++i ) {
			const contactInfo_t &contact = physics.GetContact( i );
			if ( contact.normal * physics.GetGravityNormal() > -0.45f ) continue;
			idEntity *floor = gameLocal.entities[contact.entityNum];
			if ( !floor || floor->IsType( idActor::Type ) ) continue;
			const bool charred = flesh && !idStr::Cmp( debris.spawnArgs.GetString( "shader" ), charredMaterial );
			if ( flesh && debris.spawnArgs.GetBool( "reprisal_fragment_pool" ) ) {
				gameLocal.world->PoolBlood( physics.GetAbsBounds().GetCenter(), physics.GetGravityNormal(),
				                            physics.GetBounds().GetRadius(), debris.entityNumber, 0.0f, charred );
			}
			if ( charred ) gameLocal.world->TransferCharredRemains( debris, *floor, true );
			if ( !flesh ) ForgetCase(debris);
			Keep( floor, charred ? (kind | charredFlag) : kind, physics, flesh ? debris.spawnArgs.GetFloat( "reprisal_fragment_scale", "1" ) : 1.0f );
			return true;
		}
	}
	// Leave falling cases live, including cases ejected over a lift shaft.
	const int retries = debris.spawnArgs.GetInt( "remake_brass_retries" );
	if ( retries >= 40 || !gameLocal.clip.GetWorldBounds().ContainsPoint( physics.GetOrigin() ) ) return true;
	debris.spawnArgs.SetInt( "remake_brass_retries", retries + 1 );
	return false;
}

void SpentCasings::Present() {
	if ( !batches.Num() ) return;
	// Whole groups need no geometry rebuild. Retire only a few per frame
	// when reducing the limit on a busy map or loading an older save.
	const int bodies=g_corpseLimit.GetInteger();
	const int cap=Min(Max(0,g_chunkLimit.GetInteger()-flyingFlesh.Num()),bodies<0?limits[1]:12*bodies);
	if ( !gameLocal.isMultiplayer && !gameLocal.inCinematic ) {
		for ( int i=0; i<4 && CaseCount()>g_casingLimit.GetInteger() && caseBatches.Num(); ++i ) {
			Batch *old=caseBatches[0];
			counts[0]-=old->poses.Num();
			caseBatches.RemoveIndex(0);
			dirty.Remove(old);
			onMovers.Remove(old);
			batches.Remove(old);
			delete old;
		}
		for ( int i=0;i<3 && counts[1]>cap && fleshBatches.Num();++i ) {
			Batch *old=fleshBatches[0];
			counts[1]-=old->poses.Num();
			dirty.Remove(old);
			onMovers.Remove(old);
			batches.Remove(old);
			fleshBatches.RemoveIndex(0);
			delete old;
		}
	}
	const bool brass = g_showBrass.GetBool(), blood = g_bloodEffects.GetBool();
	if ( visible[0] != brass || visible[1] != blood ) {
		visible[0] = brass;
		visible[1] = blood;
		for ( int i = 0; i < batches.Num(); ++i ) {
			if ( !batches[i]->pending ) batches[i]->Place();
		}
	}
	for ( int i = 0; i < dirty.Num(); ++i ) {
		Batch *b = dirty[i];
		b->Build();
		b->Place();
		b->pending = false;
	}
	dirty.SetNum( 0, false );
	for ( int i = onMovers.Num() - 1; i >= 0; --i ) {
		Batch *b = onMovers[i];
		if ( b->support.GetEntity() ) b->Place();
		else {
			counts[b->kind >= firstFleshModel] -= b->poses.Num();
			batches.Remove( b );
			if ( b->kind >= firstFleshModel ) fleshBatches.Remove( b );
			else caseBatches.Remove( b );
			onMovers.RemoveIndex( i );
			delete b;
		}
	}
}

void SpentCasings::Clear() {
	caseBatches.Clear();
	flyingCases.Clear();
	dirty.Clear();
	onMovers.Clear();
	fleshBatches.Clear();
	batches.DeleteContents( true );
	counts[0] = counts[1] = 0;
	memset( fragmentVolumes, 0, sizeof( fragmentVolumes ) );
	fleshMediaReady = false;
	visible[0] = visible[1] = true;
}

void SpentCasings::Save( idSaveGame *file ) {
	file->WriteInt( batches.Num() );
	for ( int i = 0; i < batches.Num(); ++i ) {
		const Batch &b = *batches[i];
		b.support.Save( file );
		file->WriteInt( b.kind );
		file->WriteInt( b.area );
		file->WriteVec3( b.center );
		file->WriteInt( b.poses.Num() );
		for ( int j = 0; j < b.poses.Num(); ++j ) {
			file->WriteVec3( b.poses[j].origin );
			// This slot has always been a 3x3 matrix. Old unit bases decode at scale one.
			file->WriteMat3( b.poses[j].axis * b.poses[j].scale );
		}
	}
}

void SpentCasings::Restore( idRestoreGame *file ) {
	Clear();
	if ( file->GetInternalSavegameVersion() < 9 ) return;
	int groups;
	file->ReadInt( groups );
	if ( groups < 0 || groups > limits[0] + limits[1] ) file->Error( "Invalid casing batch count" );
	for ( int i = 0; i < groups; ++i ) {
		Batch *b = new Batch;
		batches.Append( b );
		b->support.Restore( file );
		file->ReadInt( b->kind );
		file->ReadInt( b->area );
		file->ReadVec3( b->center );
		int size;
		file->ReadInt( size );
		const bool flesh = b->kind >= firstFleshModel;
		const int modelKind = b->kind & ~charredFlag;
		if ( modelKind < 0 || modelKind >= numModels || ((b->kind & charredFlag) && modelKind < firstFleshModel) ||
				size <= 0 || size > maxPerBatch || size > limits[flesh] - counts[flesh] ) file->Error( "Invalid saved debris batch" );
		b->poses.SetNum( size );
		for ( int j = 0; j < size; ++j ) {
			file->ReadVec3( b->poses[j].origin );
			ShellPose &pose = b->poses[j];
			file->ReadMat3( pose.axis );
			pose.scale = 1.0f;
			if ( flesh ) {
				pose.scale = pose.axis[0].Length();
				if ( !(pose.scale > 0.0f && pose.scale < idMath::INFINITY) ) file->Error( "Invalid saved fragment scale" );
				pose.axis *= 1.0f / pose.scale;
			}
		}
		counts[flesh] += size;
		if ( flesh ) fleshBatches.Append( b );
		else caseBatches.Append( b );
		if ( b->support.GetEntityNum() != ENTITYNUM_WORLD ) onMovers.Append( b );
		Dirty( b );
	}
}
