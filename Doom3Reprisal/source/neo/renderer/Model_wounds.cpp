#include "sys/platform.h"
#include "tr_local.h"
#include "Model_local.h"
#include "framework/Game.h"
#include "ModelOverlay.h"
#include "PelletTrace.h"

bool idMD5Mesh::BurnCap( const renderEntity_t &ent ) const {
	if ( woundCap == NO_CAP || !ent.burnedParts ) return false;
	if ( corpsePart < 0 ) return (ent.burnedParts & MODEL_BURN_SEPARATE_HEAD) != 0;
	const int removed = int(ent.shaderParms[SHADERPARM_MD5_CORPSE_PARTS]);
	return woundCap != PIECE_CAP && removed >= 0 && (ent.burnedParts & corpsePart) && !(removed & corpsePart);
}

bool idRenderModelMD5::VisiblePart( const idMD5Mesh &mesh, const renderEntity_t &ent ) const {
	if ( mesh.capSkin ) {
		const idMaterial *owner = R_RemapShaderBySkin( mesh.capSkin, ent.customSkin, ent.customShader );
		if ( !owner || !owner->IsDrawn() ) return false;
	}
	if ( mesh.corpsePart < 0 ) return true;
	int state = int(ent.shaderParms[SHADERPARM_MD5_CORPSE_PARTS]);
	if ( (idMath::Abs(state) & MODEL_AXE_VERTICAL) && (idMath::Abs(state) & MODEL_IMP_WAIST) ) {
		// Sagittal halves own opposite pairs of limbs. Preserve missing
		// distal bits on the detached side as well as on the articulated side.
		if ( mesh.corpsePart & MODEL_AXE_RIGHT ) {
			if ( state >= 0 ) return false;
			state = (-state) & MODEL_AXE_RIGHT;
		}
	} else if ( mesh.corpsePart & MODEL_IMP_LEGS ) {
		if ( state >= 0 && (state & MODEL_IMP_WAIST) ) return false;
		// On the moving lower half, use the same leg skin/cap selection as
		// before the cut, including any leg already lost to a previous hit.
		if ( state < 0 && ((-state) & MODEL_IMP_WAIST) ) state = (-state) & MODEL_IMP_LEGS;
	}
	if ( state < 0 ) {
		const int piece = -state;
		if ( mesh.corpseParent && (piece & mesh.corpseParent) ) {
			// A full arm or leg carries its distal skin. A previously severed one carries only the cut face.
			return (piece & mesh.corpsePart) ? mesh.woundCap == idMD5Mesh::BODY_CAP : mesh.woundCap == idMD5Mesh::NO_CAP;
		}
		return (mesh.corpsePart & piece) != 0 && mesh.woundCap != idMD5Mesh::BODY_CAP;
	}
	if ( state & mesh.corpseParent ) return false;
	if ( mesh.BurnCap(ent) ) return true;
	if ( (ent.hangingParts & mesh.corpsePart) && !(state & mesh.corpsePart) && mesh.woundCap!=idMD5Mesh::NO_CAP ) return true;
	const bool removed = (state & mesh.corpsePart) != 0;
	if ( mesh.woundCap == idMD5Mesh::NO_CAP ) return !removed;
	return removed && mesh.woundCap != idMD5Mesh::PIECE_CAP;
}

void idRenderModelMD5::BuildBloodRemap( idLexer &parser ) {
	bloodRemap.Clear();
	idList<int> counts;
	counts.SetNum( meshes.Num() );
	for ( int i = 0; i < counts.Num(); ++i ) counts[i] = 0;
	int sources = 0;
	for ( int i = 0; i < meshes.Num(); ++i ) {
		const idMD5Mesh &part = meshes[i];
		if ( part.bloodSource < 0 ) continue;
		if ( part.bloodSource >= counts.Num() ) parser.Error( "Invalid source surface on corpse mesh" );
		counts[part.bloodSource] += part.numTris;
		sources = Max( sources, part.bloodSource + 1 );
	}
	bloodRemap.SetNum( sources );
	for ( int i = 0; i < sources; ++i ) {
		bloodRemap[i].SetNum( counts[i] );
		for ( int j = 0; j < counts[i]; ++j ) bloodRemap[i][j].mesh = -1;
	}
	for ( int i = 0; i < meshes.Num(); ++i ) {
		const idMD5Mesh &part = meshes[i];
		if ( part.bloodSource < 0 ) continue;
		idList<bloodRef_t> &map = bloodRemap[part.bloodSource];
		for ( int j = 0; j < part.numTris; ++j ) {
			const int original = part.sourceTriangles[j];
			if ( original < 0 || original >= map.Num() || map[original].mesh != -1 )
				parser.Error( "Invalid original triangle on corpse mesh" );
			map[original].mesh = i;
			map[original].triangle = j;
		}
	}
}

bool idRenderModelMD5::BloodTriangle( const modelBloodTriangle_t &t, bloodRef_t &ref ) const {
	if ( t.triangle < 0 ) return false;
	if ( t.surface >= 0 && bloodRemap.Num() ) {
		if ( t.surface >= bloodRemap.Num() || t.triangle >= bloodRemap[t.surface].Num() ) return false;
		ref = bloodRemap[t.surface][t.triangle];
		return ref.mesh >= 0;
	}
	// Only cap hits depend on the generated topology. A save from a different
	// cap layout still restores its original skin hits and the new textured cap.
	ref.mesh = t.surface < 0 ? -(t.surface + 1) - capSurfaceBase : t.surface;
	ref.triangle = t.triangle;
	return ref.mesh >= 0 && ref.mesh < meshes.Num() && t.triangle < meshes[ref.mesh].numTris &&
		(meshes[ref.mesh].woundCap != idMD5Mesh::NO_CAP) == (t.surface < 0);
}

void idRenderModelMD5::FilterBlood( const renderEntity_t &target, modelBlood_t &blood ) const {
	if ( blood.model != bloodModelName ) { blood.Clear(); return; }
	int kept = 0;
	blood.index.Clear();
	blood.ballisticTriangles = 0;
	for ( int i = 0; i < blood.triangles.Num(); ++i ) {
		bloodRef_t ref;
		if ( !BloodTriangle(blood.triangles[i], ref) || !VisiblePart(meshes[ref.mesh], target) ) continue;
		blood.triangles[kept] = blood.triangles[i];
		blood.index.Add( modelBlood_t::Key(blood.triangles[kept]), kept );
		if ( blood.triangles[kept].type == WOUND_BLOOD ) ++blood.ballisticTriangles;
		++kept;
	}
	blood.triangles.SetNum( kept, false );
}

void idRenderModelMD5::ProjectBlood( const idRenderModel *snapshot, const idPlane planes[3], float depth, modelWoundType_t type, modelBlood_t &blood ) const {
	if ( !snapshot ) return;
	if ( blood.model != bloodModelName ) { blood.Clear(); blood.model = bloodModelName; }
	// Tethers can cross a moving crowd for several seconds. Bound retained
	// streaks per enemy; the latest contact can still glow at the limit.
	int markRoom = type == WOUND_GAUSS ? 384 : 192;
	const bool limited = type == WOUND_BEAM || type == WOUND_GAUSS;
	if ( limited ) {
		for ( int i = 0; i < blood.triangles.Num(); ++i ) if ( blood.triangles[i].type == type ) --markRoom;
		if ( markRoom <= 0 ) return;
	}
	const float textureScale = planes[0].Normal().Length();
	idList<idVec3> projected;
	for ( int s = 0; s < snapshot->NumBaseSurfaces(); ++s ) {
		const modelSurface_t *surf = snapshot->Surface(s);
		if ( surf->id < 0 || surf->id >= meshes.Num() || !surf->geometry ) continue;
		if ( type >= WOUND_VEST_CHIP && type <= WOUND_VEST_TEAR && !strstr(surf->shader->GetName(), "/security/") ) continue;
		if ( !surf->shader->AllowOverlays() && !((type == WOUND_HEAT || type == WOUND_GAUSS) &&
			 !idStr::Cmp(surf->shader->GetName(), "models/reprisal/scorch/charred_skin")) ) continue;
		const srfTriangles_t &g = *surf->geometry;
		const float u = g.bounds.PlaneDistance(planes[0]), v = g.bounds.PlaneDistance(planes[1]);
		if ( u < 0 || u > 1 || v < 0 || v > 1 || idMath::Fabs(g.bounds.PlaneDistance(planes[2])) > depth ) continue;
		const idMD5Mesh &part = meshes[surf->id];
		projected.SetNum( g.numVerts, false );
		for ( int j = 0; j < g.numVerts; ++j ) {
			const idVec3 &p = g.verts[j].xyz;
			projected[j].Set( planes[0].Distance(p), planes[1].Distance(p), planes[2].Distance(p) );
		}
		// A carved snapshot retains the posed MD5 vertices at their original offsets.
		// Use the original triangle identifiers for persistent marks, including later pellets.
		const glIndex_t *sourceIndices = part.deformInfo->indexes;
		for ( int f = 0; f < part.deformInfo->numIndexes / 3; ++f ) {
			modelBloodTriangle_t t;
			int outside = 63;
			for ( int j = 0; j < 3; ++j ) {
				const idVec3 &p = projected[sourceIndices[3*f+j]];
				t.st[j].Set( p.x, p.y );
				if ( type == WOUND_PLASMA || type == WOUND_BFG ) {
					// Soot thins with distance along the skin as well as across it.
					// Moving the sampled radius outwards fades the imprint continuously
					// around curved surfaces, using the same saved UVs after animation.
					const idVec2 center( 0.5f, 0.5f );
					const idVec2 radial = t.st[j] - center;
					const float planar = radial.LengthSqr();
					if ( planar > 1e-8f ) {
						const float dz = p.z * textureScale;
						t.st[j] = center + radial * idMath::Sqrt( 1.0f + dz * dz / planar );
					}
				}
				outside &= (p.x < 0) | ((p.x > 1) << 1) | ((p.y < 0) << 2) | ((p.y > 1) << 3) |
					((p.z < -depth) << 4) | ((p.z > depth) << 5);
			}
			if ( outside ) continue;
			// A mark on the near side of a thin limb does not need geometry on its far side.
			const idVec3 &a = g.verts[sourceIndices[3*f]].xyz;
			const idVec3 &b = g.verts[sourceIndices[3*f+1]].xyz;
			const idVec3 &c = g.verts[sourceIndices[3*f+2]].xyz;
			const idVec3 face = (a-b).Cross(c-b);
			const float facingAway = face * planes[2].Normal();
			if ( facingAway > 0.0f && facingAway * facingAway > 0.36f * face.LengthSqr() ) continue;
			t.type = type;
			t.gaussRim = type == WOUND_GAUSS;
			t.surface = part.woundCap != idMD5Mesh::NO_CAP ? -capSurfaceBase-surf->id-1 :
				(part.bloodSource >= 0 ? part.bloodSource : surf->id);
			t.triangle = part.bloodSource >= 0 ? part.sourceTriangles[f] : f;
			const int before = blood.triangles.Num();
			blood.AddImpact( t );
			if ( type == WOUND_BLOOD && blood.BallisticFull() ) return;
			if ( limited && blood.triangles.Num() != before && --markRoom == 0 ) return;
		}
	}
}

void idRenderModelMD5::UpdateBloodSurface( idRenderModelStatic *snapshot, const renderEntity_t *ent ) const {
	const modelBlood_t *blood = ent->blood;
	const int firstId = meshes.Num(); // decoration surfaces follow all MD5 mesh IDs
	if ( !blood || !blood->triangles.Num() || blood->model != bloodModelName || r_skipOverlays.GetBool() ) {
		for ( int i = snapshot->NumBaseSurfaces() - 1; i >= 0; --i ) {
			const int id = snapshot->Surface(i)->id;
			if ( id >= firstId && id < firstId + WOUND_TYPE_COUNT ) snapshot->DeleteSurfaceWithId( id );
		}
		return;
	}

	const srfTriangles_t **visible = (const srfTriangles_t **)_alloca16( meshes.Num() * sizeof(*visible) );
	memset( visible, 0, meshes.Num() * sizeof(*visible) );
	for ( int i = 0; i < snapshot->NumBaseSurfaces(); ++i ) {
		const modelSurface_t *s = snapshot->Surface(i);
		if ( s->id >= 0 && s->id < meshes.Num() ) visible[s->id] = s->geometry;
	}

	int counts[WOUND_TYPE_COUNT] = {}, written[WOUND_TYPE_COUNT] = {};
	srfTriangles_t *geometry[WOUND_TYPE_COUNT] = {};
	for ( int i = 0; i < blood->triangles.Num(); ++i ) counts[blood->triangles[i].type] += 3;
	for ( int k = 0; k < WOUND_TYPE_COUNT; ++k ) {
		const int id = firstId + k;
		int slot;
		const bool exists = snapshot->FindSurfaceWithId( id, slot );
		if ( !counts[k] ) {
			if ( exists ) snapshot->DeleteSurfaceWithId( id );
			continue;
		}
		if ( !exists ) {
			idRenderModelOverlay::RemoveOverlaySurfacesFromModel( snapshot );
			modelSurface_t &surface = snapshot->surfaces.Alloc();
			surface.id = id;
			surface.shader = declManager->FindMaterial( ModelWoundMaterial( static_cast<modelWoundType_t>(k) ) );
			surface.geometry = NULL;
			slot = snapshot->surfaces.Num() - 1;
		}
		srfTriangles_t *&tri = snapshot->surfaces[slot].geometry;
		// Carved impact overlays have their own indexed topology. Start from the
		// original three vertices per wound before clipping them in the new pose.
		if ( !tri || tri->silIndexes || tri->numVerts < counts[k] ) {
			R_FreeStaticTriSurf( tri );
			tri = R_AllocStaticTriSurf();
			R_AllocStaticTriSurfVerts( tri, counts[k] );
			R_AllocStaticTriSurfIndexes( tri, counts[k] );
			SIMDProcessor->Memset( tri->verts, 0, counts[k] * sizeof(idDrawVert) );
			for ( int i = 0; i < counts[k]; ++i ) tri->indexes[i] = i;
		} else {
			R_FreeStaticTriSurfVertexCaches( tri );
		}
		geometry[k] = tri;
	}
	for ( int i = 0; i < blood->triangles.Num(); ++i ) {
		const modelBloodTriangle_t &t = blood->triangles[i];
		bloodRef_t ref;
		if ( !BloodTriangle(t, ref) || !visible[ref.mesh] ) continue;
		const idMD5Mesh &part = meshes[ref.mesh];
		// Deformed plasma skin already has its half-strength tint. Keep the
		// projected fringe on adjacent materials without multiplying it twice.
		if ( t.type == WOUND_PLASMA && (ent->plasmaBurns & part.burnPart) &&
		     (part.burnPart != MODEL_BURN_INTEGRATED_HEAD || part.burnHeadFaces[ref.triangle]) ) continue;
		const srfTriangles_t &base = *visible[ref.mesh];
		srfTriangles_t *g = geometry[t.type];
		int &n = written[t.type];
		for ( int j = 0; j < 3; ++j, ++n ) {
			g->verts[n].xyz = base.verts[base.indexes[3*ref.triangle+j]].xyz;
			g->verts[n].st[0] = t.st[j].x;
			g->verts[n].st[1] = t.st[j].y;
			if ( t.type == WOUND_GAUSS ) memset( g->verts[n].color, t.gaussRim ? 255 : 0, sizeof(g->verts[n].color) );
		}
	}
	for ( int k = 0; k < WOUND_TYPE_COUNT; ++k ) {
		if ( !geometry[k] ) continue;
		if ( !written[k] ) {
			snapshot->DeleteSurfaceWithId( firstId + k );
			continue;
		}
		geometry[k]->numVerts = geometry[k]->numIndexes = written[k];
		R_BoundTriSurf( geometry[k] );
	}
}

namespace {

const int IMPACT_SIDES = 9;
const int MAX_CHEST_PLANES = IMPACT_SIDES + 2;
const float TISSUE_EDGE = 0.79f;

// Work in chest coordinates. The upper ribs are broader than the lower breast;
// these compact bends break the outline without putting sharp corners in it.
static void BendRim( float x, float y, float cx, float cy, float sx, float sy, float amount,
                     float &field, idVec2 &gradient ) {
	const float dx = (x-cx)*sx, dy = (y-cy)*sy;
	const float t = 1.0f - dx*dx - dy*dy;
	if ( t <= 0.0f ) return;
	const float weight = amount*t*t;
	field += weight*t;
	gradient.x -= 6.0f*weight*dx*sx;
	gradient.y -= 6.0f*weight*dy*sy;
}

static float TorsoProfile( float x, float y, idVec2 &gradient ) {
	const float width = 0.87f + 0.14f*y;
	const float u = (x - 0.07f*y + 0.09f*y*y) / width;
	const float v = y + 0.09f*x + 0.045f*x*x;
	float field = u*u + v*v;
	gradient.Set( 2.0f*u/width + 2.0f*v*(0.09f+0.09f*x),
	              2.0f*v + 2.0f*u*(-0.07f+0.18f*y-0.14f*u)/width );
	BendRim( x, y, -0.75f, 0.24f, 2.2f, 2.0f, 0.32f, field, gradient );
	BendRim( x, y, 0.72f, -0.30f, 2.6f, 2.1f, 0.23f, field, gradient );
	BendRim( x, y, 0.28f, 0.88f, 2.4f, 2.6f, 0.17f, field, gradient );
	return field;
}

} // namespace

struct md5TorsoCut_t {
	idVec3 center, normal, side, up;
	float radius, height, depth, reach, rearReach;
	float backDistance = 0.0f; // Distance from the breast to the opposite skin along its posed normal.
	int planeCount;
	bool curvedProfile = false;
	bool through = false;
	float maxCurveEdgeSquared = 0.24f * 0.24f;
	bool charred = false;
	int impStage = 0;
	idPlane support = idPlane(0,0,0,0);
	bool supported = false;
	idPlane planes[MAX_CHEST_PLANES];
	idBounds bounds;

	void SetPlanes() {
		const idVec2 impact[IMPACT_SIDES] = {
			idVec2(1.00f,0.07f), idVec2(0.72f,0.70f), idVec2(0.15f,1.10f), idVec2(-0.42f,0.94f),
			idVec2(-0.91f,0.37f), idVec2(-0.84f,-0.39f), idVec2(-0.48f,-0.90f), idVec2(0.21f,-1.03f), idVec2(0.83f,-0.60f)
		};
		// The four torso planes are only a broad phase. The actual outline is
		// split inside this box on the posed mesh, including its concave bays.
		const int sides = curvedProfile ? 4 : IMPACT_SIDES;
		idVec2 profile[IMPACT_SIDES];
		if ( curvedProfile ) {
			const float w = radius * 1.18f, h = height * 1.18f;
			profile[0].Set(w,h); profile[1].Set(-w,h);
			profile[2].Set(-w,-h); profile[3].Set(w,-h);
		} else {
			for ( int i = 0; i < sides; ++i ) profile[i] = impact[i] * radius;
		}
		for ( int i = 0; i < sides; ++i ) {
			const idVec2 edge = profile[(i+1) % sides] - profile[i];
			idVec3 outward = side * edge.y - up * edge.x;
			outward.Normalize();
			planes[i] = outward;
			planes[i].FitThroughPoint( center + side * profile[i].x + up * profile[i].y );
		}
		planes[sides] = idPlane( normal, normal * center + reach );
		const float backLimit = backDistance > 0.0f ? backDistance + reach : rearReach;
		planes[sides+1] = idPlane( -normal, -normal * center + backLimit );
		planeCount = sides + 2;
		if ( curvedProfile ) {
			idVec3 extent;
			for ( int i = 0; i < 3; ++i ) {
				extent[i] = idMath::Fabs(side[i])*radius*1.18f + idMath::Fabs(up[i])*height*1.18f +
				            idMath::Fabs(normal[i])*(0.5f*(reach+backLimit)) + 0.02f;
			}
			const idVec3 middle = center + normal*(0.5f*(reach-backLimit));
			bounds = idBounds( middle-extent, middle+extent );
		} else {
			bounds = idBounds( center ).Expand( radius*1.65f + 1.0f );
		}
	}

	// Keep skin on its supporting surface and ease back to full depth above it.
	float Clearance( const idVec3 &point, float &slope ) const {
		slope = 0.0f;
		if ( !supported ) return 1.0f;
		const float band = Max(2.0f, 2.0f*depth);
		const float t = idMath::ClampFloat( 0.0f, 1.0f, (support.Distance(point)-0.5f)/band );
		slope = 6.0f*t*(1.0f-t)/band;
		return t*t*(3.0f-2.0f*t);
	}

	idDrawVert TissueVertex( const idVec3 &surfacePoint, bool recessed ) const {
		idVec3 p = surfacePoint - center;
		const float z = p * normal;
		if ( recessed ) {
			float slope;
			p -= Clearance(surfacePoint,slope) * (0.60f*(p-z*normal) + depth*normal);
		}
		idDrawVert vert;
		vert.Clear();
		vert.xyz = center + p;
		vert.st.Set( 0.50f + (p * side) / (radius * 2.3f), 0.50f + (p * up) / (radius * 2.3f) );
		return vert;
	}

	// Compress layers in order from the intact back to the deepest part of the
	// bowl. A short eased entrance makes both ends tangent to the surrounding skin.
	void AxialRelief( float z, float &offset, float &slope ) const {
		const float ramp = 0.18f * rearReach;
		const float compression = depth / (rearReach - 0.5f*ramp);
		if ( z < 0.0f ) {
			const float t = Max( 0.0f, z + rearReach );
			if ( t < ramp ) {
				slope = compression * t / ramp;
				offset = 0.5f * slope * t;
			} else {
				slope = compression;
				offset = compression * (t - 0.5f*ramp);
			}
		} else {
			const float band = idMath::ClampFloat( 0.0f, 1.0f, (1.0f - z / reach) * 5.0f );
			const float fade = band*band*(3.0f-2.0f*band);
			offset = depth + compression*z;
			slope = compression*fade - offset*30.0f*band*(1.0f-band)/reach;
			offset *= fade;
		}
	}

	// The two recesses meet untouched tissue before the middle of the rib cage.
	// Keep them in one clipping pass so the original skin and seams stay shared.
	bool BackFace( float axial ) const {
		return backDistance > 0.0f && axial < -0.5f*backDistance;
	}

	float ProfileAt( const idVec3 &position ) const {
		const idVec3 p = position - center;
		idVec2 gradient;
		// One continuous aperture in chest space, even through inner armour layers.
		if ( through ) return TorsoProfile( (p*side)/radius, (p*up)/height, gradient );
		// At the depth limits the geometry rejoins intact layers. Return to the
		// uniform here as well, so a curved flank cannot acquire a flat red cut.
		const float axial = p*normal;
		const bool back = BackFace( axial );
		const float z = back ? -backDistance-axial : axial;
		const float end = z >= 0.0f ? z/reach : -z/rearReach;
		const float band = idMath::ClampFloat( 0.0f, 1.0f, (end-0.64f)/0.34f );
		return TorsoProfile( (back ? -1.0f : 1.0f)*(p*side)/radius, (p*up)/height, gradient ) + band*band*(3.0f-2.0f*band);

	}

	idDrawVert TorsoVertex( const idDrawVert &skin, bool tissue ) const {
		const idVec3 p = skin.xyz - center;
		const float axial = p*normal;
		const bool back = BackFace( axial );
		const idVec3 outward = back ? -normal : normal, lateral = back && !through ? -side : side;
		const float x = (p*lateral)/radius, y = (p*up)/height, z = back ? -backDistance-axial : axial;
		idVec2 gradient;
		const float field = TorsoProfile( x, y, gradient );
		idDrawVert v = skin;
		if ( field >= 1.0f ) return v;
		const float radial = 1.0f - field*field;
		float relief, reliefSlope;
		AxialRelief( z, relief, reliefSlope );
		float clearanceSlope;
		const float clearance = Clearance(skin.xyz,clearanceSlope);
		const float offset = radial*radial*relief;
		v.xyz -= outward * (offset*clearance);
		if ( tissue && impStage == 3 && !charred && x > -0.65f && x < 0.48f ) {
			// A strip of exposed rib rises out of the recessed opaque tissue.
			const float arc = 0.12f + 0.22f*x - 0.38f*x*x;
			const float width = Max(0.0f,1.0f-Square((y-arc)/0.105f));
			const float ends = idMath::ClampFloat(0.0f,1.0f,Min(x+0.65f,0.48f-x)*7.0f);
			v.xyz += outward*(0.14f*depth*width*ends*clearance);
		}
		if ( tissue ) {
			// hurt02 has a pale skin border, especially in the HD replacement.
			// Sample just the clot and wet red folds. Soot keeps its full UV range.
			if ( charred ) v.st.Set( 0.5f + 0.5f*x, 0.5f - 0.5f*y );
			else v.st.Set( 0.50f + 0.35f*x, 0.53f - 0.28f*y );
		}

		// The still-textured uniform or breastplate turns in before the tissue
		// begins. Both materials follow the same profile and smooth skin normals.
		const idVec3 radialGradient = (lateral*(gradient.x/radius) + up*(gradient.y/height)) * (-4.0f*field*radial);
		const float facing = skin.normal * outward;
		const idVec3 gradient3 = (radialGradient*relief + outward*(radial*radial*reliefSlope))*clearance +
		                        support.Normal()*(offset*clearanceSlope);
		v.normal = skin.normal*(1.0f-gradient3*outward) + gradient3*facing;
		if ( v.normal.Normalize() < 0.00001f ) v.normal = outward;
		return v;
	}

	// The torso profile fits inside a radius of 1.04 in normalized chest space.
	// Keep whole triangles outside that circle, with margin for rim curvature.
	bool OutsideTorsoProfile( const idVec3 &a, const idVec3 &b, const idVec3 &c ) const {
		const idVec3 da = a-center, db = b-center, dc = c-center;
		if ( !through && backDistance > 0.0f ) {
			const float za = da*normal, zb = db*normal, zc = dc*normal;
			if ( Max(za,Max(zb,zc)) <= -rearReach && Min(za,Min(zb,zc)) >= rearReach-backDistance ) return true;
		}
		const float ax = da*side/radius, bx = db*side/radius, cx = dc*side/radius;
		const float ay = da*up/height, by = db*up/height, cy = dc*up/height;
		const float dx = Max(0.0f,Max(Min(ax,Min(bx,cx)),-Max(ax,Max(bx,cx))));
		const float dy = Max(0.0f,Max(Min(ay,Min(by,cy)),-Max(ay,Max(by,cy))));
		return dx*dx + dy*dy >= 1.075f*1.075f;
	}

	float EdgeLengthSquared( const idVec3 &edge ) const {
		return Square((edge * side) / radius) + Square((edge * up) / height) +
		       0.25f * Square((edge * normal) / reach);
	}
};

namespace {

struct cutPolygon_t {
	int count;
	// Clipping a convex triangle adds at most one vertex per plane.
	idDrawVert verts[3 + MAX_CHEST_PLANES + 1];
};

struct cutGeometry_t {
	idList<idDrawVert> vertices;
	idList<glIndex_t> indices;

	cutGeometry_t() {
		vertices.SetGranularity( 128 );
		indices.SetGranularity( 384 );
	}

	void Reserve( int extraVerts, int extraIndices ) {
		const int v = vertices.Num() + extraVerts, i = indices.Num() + extraIndices;
		if ( v > vertices.NumAllocated() ) vertices.Resize( Max( v, Max( 128, vertices.NumAllocated() * 2 ) ) );
		if ( i > indices.NumAllocated() ) indices.Resize( Max( i, Max( 384, indices.NumAllocated() * 2 ) ) );
	}

	void Triangle( const idDrawVert &a, const idDrawVert &b, const idDrawVert &c ) {
		Reserve( 3, 3 );
		const int first = vertices.Num();
		vertices.Append( a ); vertices.Append( b ); vertices.Append( c );
		indices.Append( first ); indices.Append( first+1 ); indices.Append( first+2 );
	}

	void Fan( const cutPolygon_t &p ) {
		if ( p.count < 3 ) return;
		Reserve( p.count, 3 * (p.count - 2) );
		const int first = vertices.Num();
		for ( int i = 0; i < p.count; ++i ) vertices.Append( p.verts[i] );
		for ( int i = 1; i < p.count-1; ++i ) {
			if ( (p.verts[i].xyz-p.verts[0].xyz).Cross(p.verts[i+1].xyz-p.verts[0].xyz).LengthSqr() < 1e-10f ) continue;
			indices.Append( first );
			indices.Append( first+i );
			indices.Append( first+i+1 );
		}
	}

	srfTriangles_t *Build( bool generateNormals, bool shadows, bool volumeOnly = false ) const {
		srfTriangles_t *tri = R_AllocStaticTriSurf();
		tri->numVerts = vertices.Num();
		tri->numIndexes = indices.Num();
		R_AllocStaticTriSurfVerts( tri, tri->numVerts );
		memcpy( tri->verts, vertices.Ptr(), tri->numVerts * sizeof(*tri->verts) );
		if ( tri->numIndexes ) {
			R_AllocStaticTriSurfIndexes( tri, tri->numIndexes );
			memcpy( tri->indexes, indices.Ptr(), tri->numIndexes * sizeof(*tri->indexes) );
			// A volume probe uses only positions and indices. It is never drawn.
			if ( volumeOnly ) R_BoundTriSurf( tri );
			else R_CleanupTriangles( tri, generateNormals, shadows, false );
		} else {
			R_BoundTriSurf( tri );
		}
		return tri;
	}
};

struct chestLining_t {
	bool plasma;
	cutGeometry_t tissue, soot;

	explicit chestLining_t( bool plasma ) : plasma( plasma ) {}

	// Recess the original opaque skin and lay the soot over the same positions.
	// Each source mesh keeps its own UVs and material, including replacement skins.
	void Floor( const cutPolygon_t &floor, const cutPolygon_t &original, cutGeometry_t &skin ) {
		if ( !plasma ) {
			tissue.Fan( floor );
			return;
		}
		soot.Fan( floor );
		cutPolygon_t base;
		base.count = floor.count;
		for ( int i = 0; i < base.count; ++i ) {
			base.verts[i] = floor.verts[i];
			base.verts[i].st = original.verts[i].st;
		}
		skin.Fan( base );
	}

	void TorsoFloor( const md5TorsoCut_t &cut, const cutPolygon_t &original, cutGeometry_t &skin ) {
		cutPolygon_t floor;
		floor.count = original.count;
		for ( int i = 0; i < floor.count; ++i ) floor.verts[i] = cut.TorsoVertex( original.verts[i], true );
		Floor( floor, original, skin );
	}
};

// Keep the input polygon in place for planes that do not cut it. Interior
// triangles commonly pass every broad-phase plane without creating an edge.
static void SplitCutPolygon( cutPolygon_t &input, const idPlane &plane, cutPolygon_t &outside ) {
	float distances[3 + MAX_CHEST_PLANES + 1];
	int negative = 0, positive = 0;
	outside.count = 0;
	for ( int i = 0; i < input.count; ++i ) {
		distances[i] = plane.Distance( input.verts[i].xyz );
		negative += distances[i] < 0;
		positive += distances[i] > 0;
	}
	if ( !negative ) { input.count = 0; return; }
	if ( !positive ) return;
	cutPolygon_t inside;
	inside.count = 0;
	for ( int i = 0; i < input.count; ++i ) {
		const int next = (i + 1) % input.count;
		const idDrawVert &a = input.verts[i];
		const float da = distances[i], db = distances[next];
		if ( da <= 0 ) inside.verts[inside.count++] = a;
		if ( da >= 0 ) outside.verts[outside.count++] = a;
		if ( (da < 0 && db > 0) || (da > 0 && db < 0) ) {
			idDrawVert v;
			v.LerpAll( a, input.verts[next], da / (da-db) );
			inside.verts[inside.count++] = outside.verts[outside.count++] = v;
		}
	}
	input.count = inside.count;
	memcpy( input.verts, inside.verts, inside.count * sizeof(idDrawVert) );
}

// A posed torso and the adjoining sleeve or plate can be separate meshes.
// Close each final segment directly against the corresponding recessed skin vertices.
static void LineTorsoSeam( const md5TorsoCut_t &cut, const idDrawVert &a, const idDrawVert &b, cutGeometry_t &tissue ) {
	cutPolygon_t wall;
	wall.count = 4;
	wall.verts[0] = a; wall.verts[1] = b;
	wall.verts[2] = cut.TorsoVertex( b, true );
	wall.verts[3] = cut.TorsoVertex( a, true );
	const idVec3 dropA = wall.verts[3].xyz-a.xyz, dropB = wall.verts[2].xyz-b.xyz;
	idVec3 normal = (dropA+dropB).Cross(b.xyz-a.xyz);
	if ( normal.Normalize() < 0.00001f ) return;
	const float u = (b.xyz-a.xyz).Length() / (2.0f*cut.radius);
	wall.verts[0].st.Set(0.4f,0.3f); wall.verts[1].st.Set(0.4f+u,0.3f);
	wall.verts[2].st.Set(0.4f+u,0.3f-0.4f*(dropB*cut.normal)/cut.depth);
	wall.verts[3].st.Set(0.4f,0.3f-0.4f*(dropA*cut.normal)/cut.depth);
	for ( int i = 0; i < 4; ++i ) wall.verts[i].normal = normal;
	tissue.Fan( wall );
	idSwap( wall.verts[1], wall.verts[3] );
	for ( int i = 0; i < 4; ++i ) wall.verts[i].normal = -normal;
	tissue.Fan( wall );
}

// Subdivide shared edges at the same dyadic positions. The outer lip retains
// the original texture; the exposed tissue starts partway down the same wall.
// Sweep a cut edge into the chest. Both lips meet the same narrower contour
// at mid-depth, independent of how the front and back faces are triangulated.
static void LineSoulEdge( const md5TorsoCut_t &cut, const idDrawVert &a, const idDrawVert &b, cutGeometry_t &tissue ) {
	if ( (a.xyz-b.xyz).LengthSqr() < 1e-10f ) return;
	const idDrawVert edge[2] = { cut.TorsoVertex(a,false), cut.TorsoVertex(b,false) };
	const idVec3 mid = cut.center - cut.normal*(0.5f*cut.backDistance);
	const float face = ((edge[0].xyz+edge[1].xyz-2.0f*mid)*cut.normal >= 0.0f) ? 1.0f : -1.0f;
	idDrawVert strip[3][2];
	for ( int i=0; i<2; ++i ) {
		const idVec3 d = edge[i].xyz-mid;
		const float z = d*cut.normal;
		const idVec3 radial = d-cut.normal*z;
		const float x = radial*cut.side/cut.radius, y = radial*cut.up/cut.height;
		idVec2 gradient;
		TorsoProfile(x,y,gradient);
		idVec3 inward = -cut.side*(gradient.x/cut.radius)-cut.up*(gradient.y/cut.height);
		if ( inward.Normalize()<0.001f ) return;
		const float u = 0.51f + 0.26f*x + 0.10f*y;
		for ( int row=0; row<3; ++row ) {
			idDrawVert &v=strip[row][i];
			v=edge[i];
			if ( row==1 ) v.xyz=mid+radial*0.84f+cut.normal*(0.73f*z);
			// A slight overlap covers subpixel differences at opposing seams.
			if ( row==2 ) v.xyz=mid+radial*0.735f-cut.normal*(face*0.018f*cut.backDistance);
			v.normal=inward+cut.normal*(face*(row==0 ? 1.1f : row==1 ? 0.36f : 0.0f));
			v.normal.Normalize();
			v.st.Set(u,0.51f+0.10f*y+face*0.126f*(2-row));
		}
	}
	for ( int row=0; row<2; ++row ) {
		tissue.Triangle(strip[row][0],strip[row][1],strip[row+1][1]);
		tissue.Triangle(strip[row][0],strip[row+1][1],strip[row+1][0]);
	}
}

static void FinishTorsoTriangle( const md5TorsoCut_t &cut, cutGeometry_t &kept, chestLining_t *lining,
                                const idDrawVert &a, const idDrawVert &b, const idDrawVert &c, int seams ) {
	if ( (b.xyz-a.xyz).Cross(c.xyz-a.xyz).LengthSqr() < 1e-10f ) return;
	const idDrawVert *v[3] = { &a, &b, &c };
	const float f[3] = { cut.ProfileAt(a.xyz), cut.ProfileAt(b.xyz), cut.ProfileAt(c.xyz) };
	const bool inside = Max(f[0],Max(f[1],f[2])) < TISSUE_EDGE;
	if ( cut.through && inside ) return;
	if ( inside || Min(f[0],Min(f[1],f[2])) > TISSUE_EDGE ) {
		for ( int i = 0; seams && i < 3; ++i ) {
			if ( seams & (1<<i) ) LineTorsoSeam( cut, *v[i], *v[(i+1)%3], lining->tissue );
		}
		if ( !inside ) {
			kept.Triangle( cut.TorsoVertex(a,false), cut.TorsoVertex(b,false), cut.TorsoVertex(c,false) );
		} else if ( lining && lining->plasma ) {
			cutPolygon_t face;
			face.count = 3;
			face.verts[0] = a; face.verts[1] = b; face.verts[2] = c;
			lining->TorsoFloor( cut, face, kept );
		} else if ( lining ) {
			lining->tissue.Triangle( cut.TorsoVertex(a,true), cut.TorsoVertex(b,true), cut.TorsoVertex(c,true) );
		}
		return;
	}
	cutPolygon_t outer, inner;
	outer.count = inner.count = 0;
	int enter = -1, leave = -1;
	for ( int i = 0; i < 3; ++i ) {
		const int j = (i+1)%3;
		if ( f[i] >= TISSUE_EDGE ) outer.verts[outer.count++] = *v[i];
		if ( f[i] <= TISSUE_EDGE ) inner.verts[inner.count++] = *v[i];
		if ( (f[i]-TISSUE_EDGE)*(f[j]-TISSUE_EDGE) >= 0.0f ) {
			if ( seams & (1<<i) ) LineTorsoSeam( cut, *v[i], *v[j], lining->tissue );
			continue;
		}
		const int lo = f[i] < TISSUE_EDGE ? i : j, hi = lo == i ? j : i;
		float l = 0.0f, h = 1.0f, fl = f[lo], fh = f[hi];
		const idVec3 edge = v[hi]->xyz - v[lo]->xyz;
		for ( int n = 0; n < 4; ++n ) {
			const float t = 0.5f*(l+h), ft = cut.ProfileAt( v[lo]->xyz + edge*t );
			if ( ft < TISSUE_EDGE ) { l = t; fl = ft; }
			else { h = t; fh = ft; }
		}
		idDrawVert seam;
		seam.LerpAll( *v[lo], *v[hi], l+(h-l)*(TISSUE_EDGE-fl)/(fh-fl) );
		if ( cut.through ) {
			if ( lo == i ) leave=inner.count;
			else enter=inner.count;
		}
		outer.verts[outer.count++] = inner.verts[inner.count++] = seam;
		if ( seams & (1<<i) ) {
			LineTorsoSeam( cut, *v[i], seam, lining->tissue );
			LineTorsoSeam( cut, seam, *v[j], lining->tissue );
		}
	}
	for ( int i = 0; i < outer.count; ++i ) outer.verts[i] = cut.TorsoVertex( outer.verts[i], false );
	kept.Fan( outer );
	if ( lining && cut.through ) {
		if ( enter>=0 && leave>=0 ) LineSoulEdge(cut,inner.verts[leave],inner.verts[enter],lining->tissue);
	} else if ( lining ) lining->TorsoFloor( cut, inner, kept );
}

static void CurveTorsoTriangle( const md5TorsoCut_t &cut, cutGeometry_t &kept, chestLining_t *lining,
                               const idDrawVert &a, const idDrawVert &b, const idDrawVert &c, int seams ) {
	const float ab = cut.EdgeLengthSquared(b.xyz-a.xyz), bc = cut.EdgeLengthSquared(c.xyz-b.xyz), ca = cut.EdgeLengthSquared(a.xyz-c.xyz);
	if ( Max(ab, Max(bc, ca)) <= cut.maxCurveEdgeSquared ) {
		FinishTorsoTriangle( cut, kept, lining, a, b, c, seams );
		return;
	}
	if ( cut.OutsideTorsoProfile(a.xyz,b.xyz,c.xyz) ) {
		if ( (b.xyz-a.xyz).Cross(c.xyz-a.xyz).LengthSqr() >= 1e-10f ) kept.Triangle( a, b, c );
		return;
	}
	// Rotate the triangle so i->j is its longest edge. Both children inherit
	// that half-edge. The new midpoint-to-k edge is internal.
	const idDrawVert *v[] = { &a, &b, &c };
	const int i = ab >= bc && ab >= ca ? 0 : (bc >= ca ? 1 : 2);
	const int j = (i+1)%3, k = (i+2)%3;
	idDrawVert mid;
	mid.LerpAll( *v[i], *v[j], 0.5f );
	const int shared = (seams >> i) & 1;
	CurveTorsoTriangle( cut, kept, lining, *v[i], mid, *v[k], shared | (((seams>>k)&1)<<2) );
	CurveTorsoTriangle( cut, kept, lining, mid, *v[j], *v[k], shared | (((seams>>j)&1)<<1) );
}

// A sheet of armour can end inside the clipping volume. Its original open
// border needs a wall just like the border introduced by a clipping plane.
static void FindOpenCutEdges( const srfTriangles_t &mesh, idList<byte> &mask ) {
	mask.SetNum( mesh.numIndexes / 3 );
	memset( mask.Ptr(), 0, mask.Num() );
	if ( !mesh.silIndexes ) return;
	for ( int i = 0; i < mesh.numSilEdges; ++i ) {
		const silEdge_t &edge = mesh.silEdges[i];
		if ( edge.p2 != mask.Num() || edge.p1 >= mask.Num() ) continue;
		const glIndex_t *tri = mesh.silIndexes + 3 * edge.p1;
		for ( int j = 0; j < 3; ++j ) {
			const int v = tri[j], w = tri[(j+1)%3];
			if ( (v == edge.v1 && w == edge.v2) || (v == edge.v2 && w == edge.v1) )
				mask[edge.p1] |= 1 << j;
		}
	}
}

static bool OnOpenCutEdge( const idVec3 &a, const idVec3 &b, const srfTriangles_t &source,
                          const glIndex_t *indices, int openEdges ) {
	for ( int e = 0; e < 3; ++e ) {
		if ( !(openEdges & (1 << e)) ) continue;
		const idVec3 &start = source.verts[indices[e]].xyz;
		const idVec3 edge = source.verts[indices[(e+1)%3]].xyz - start;
		const float epsilon = Square(0.002f) * edge.LengthSqr();
		if ( epsilon > 0 && (a-start).Cross(edge).LengthSqr() <= epsilon && (b-start).Cross(edge).LengthSqr() <= epsilon ) return true;
	}
	return false;
}

static void LineChestCut( const cutPolygon_t &removed, const md5TorsoCut_t &cut, chestLining_t &lining,
                         const srfTriangles_t &source, const glIndex_t *indices, int openEdges ) {
	cutPolygon_t floor;
	floor.count = removed.count;
	for ( int i = 0; i < floor.count; ++i ) floor.verts[i] = cut.TissueVertex( removed.verts[i].xyz, true );
	lining.tissue.Fan( floor );
	for ( int i = 0; i < removed.count; ++i ) {
		const int j = (i+1) % removed.count;
		const idVec3 &a = removed.verts[i].xyz, &b = removed.verts[j].xyz;
		// Adjacent source triangles already share their recessed edge. Build walls
		// only along the exposed perimeter, directly from that posed skin edge.
		bool perimeter = false;
		for ( int p = 0; p < cut.planeCount && !perimeter; ++p )
			perimeter = idMath::Fabs(cut.planes[p].Distance(a)) <= 0.002f && idMath::Fabs(cut.planes[p].Distance(b)) <= 0.002f;
		if ( !perimeter && !OnOpenCutEdge(a,b,source,indices,openEdges) ) continue;
		cutPolygon_t wall;
		wall.count = 4;
		wall.verts[0] = cut.TissueVertex( a, false );
		wall.verts[1] = cut.TissueVertex( b, false );
		wall.verts[2] = floor.verts[j];
		wall.verts[3] = floor.verts[i];
		lining.tissue.Fan( wall );
	}
}

// The far side of the chest can be the only surface behind an oblique wound.
// Use its posed inner faces so the lining follows the body as it falls.
static void LineInnerSkin( const modelSurface_t &surface, const md5TorsoCut_t &cut, cutGeometry_t &lining ) {
	const srfTriangles_t &mesh = *surface.geometry;
	const idBounds region = idBounds( cut.center ).Expand( Max(14.0f, 2.8f * cut.radius) );
	if ( !region.IntersectsBounds(mesh.bounds) ) return;
	idList<int> remap;
	const int insideOrder[3] = { 0, 2, 1 };
	for ( int i = 0; i < mesh.numIndexes; i += 3 ) {
		const idDrawVert &a = mesh.verts[mesh.indexes[i]];
		const idDrawVert &b = mesh.verts[mesh.indexes[i+1]];
		const idDrawVert &c = mesh.verts[mesh.indexes[i+2]];
		idBounds face( a.xyz );
		face.AddPoint( b.xyz ); face.AddPoint( c.xyz );
		if ( !region.IntersectsBounds(face) ) continue;
		if ( !remap.Num() ) {
			remap.SetNum( mesh.numVerts );
			memset( remap.Ptr(), -1, remap.Num() * sizeof(int) );
			if ( cut.curvedProfile && !mesh.tangentsCalculated ) R_DeriveTangents( surface.geometry );
		}
		lining.Reserve( 3, 3 );
		for ( int j = 0; j < 3; ++j ) {
			const int src = mesh.indexes[i + insideOrder[j]];
			if ( remap[src] < 0 ) {
				idDrawVert vertex = mesh.verts[src];
				vertex.normal = -vertex.normal;
				vertex.tangents[1] = -vertex.tangents[1];
				// The inner wall inherits arbitrary skin/armour UVs. Keep it in
				// the dark centre too when the pose exposes it under the lip.
				if ( cut.curvedProfile && !cut.charred ) {
					vertex.st.x = 0.40f + 0.17f * idMath::ClampFloat(0.0f,1.0f,vertex.st.x);
					vertex.st.y = 0.46f + 0.18f * idMath::ClampFloat(0.0f,1.0f,vertex.st.y);
				}
				remap[src] = lining.vertices.Append( vertex );
			}
			lining.indices.Append( remap[src] );
		}
	}
}

static bool CarveChestSurface( modelSurface_t &surf, const md5TorsoCut_t &cut, chestLining_t *lining, bool volumeOnly = false ) {
	srfTriangles_t &source = *surf.geometry;
	if ( !cut.bounds.IntersectsBounds(source.bounds) ) return false;
	const bool keepSkinNormals = lining && cut.curvedProfile;
	if ( keepSkinNormals && !source.tangentsCalculated ) R_DeriveTangents( &source );
	cutGeometry_t kept;
	idList<byte> openEdges;
	for ( int i = 0; i < source.numIndexes; i += 3 ) {
		const glIndex_t *indices = &source.indexes[i];
		idBounds face = idBounds( source.verts[indices[0]].xyz );
		face.AddPoint( source.verts[indices[1]].xyz );
		face.AddPoint( source.verts[indices[2]].xyz );
		bool removed = false;
		if ( cut.bounds.IntersectsBounds(face) ) {
			cutPolygon_t pending, outside[MAX_CHEST_PLANES];
			pending.count = 3;
			for ( int j = 0; j < 3; ++j ) pending.verts[j] = source.verts[indices[j]];
			for ( int p = 0; p < cut.planeCount && pending.count >= 3; ++p ) {
				SplitCutPolygon( pending, cut.planes[p], outside[p] );
			}
			if ( pending.count >= 3 ) {
				if ( !kept.vertices.Num() ) {
					// Keep the bind-mesh vertex prefix intact for overlays and joint traces.
					kept.vertices.Resize( source.numVerts + 128 );
					kept.vertices.SetNum( source.numVerts, false );
					memcpy( kept.vertices.Ptr(), source.verts, source.numVerts * sizeof(idDrawVert) );
					kept.indices.Resize( source.numIndexes + 384 );
					kept.indices.SetNum( i, false );
					if ( i ) memcpy( kept.indices.Ptr(), source.indexes, i * sizeof(glIndex_t) );
				}
				for ( int p = 0; p < cut.planeCount; ++p ) kept.Fan( outside[p] );
				if ( lining && !cut.through && !openEdges.Num() ) FindOpenCutEdges( source, openEdges );
				if ( cut.curvedProfile ) {
					for ( int j = 1; j < pending.count-1; ++j ) {
						const idDrawVert *v[] = { &pending.verts[0], &pending.verts[j], &pending.verts[j+1] };
						int seams = 0;
						if ( lining && !cut.through && openEdges[i/3] ) {
							for ( int e = 0; e < 3; ++e ) {
								if ( OnOpenCutEdge(v[e]->xyz,v[(e+1)%3]->xyz,source,indices,openEdges[i/3]) ) seams |= 1<<e;
							}
						}
						CurveTorsoTriangle( cut, kept, lining, *v[0], *v[1], *v[2], seams );
					}
				} else if ( lining ) {
					LineChestCut( pending, cut, *lining, source, indices, openEdges[i/3] );
				}
				removed = true;
			}
		}
		if ( !removed && kept.vertices.Num() ) {
			kept.Reserve( 0, 3 );
			for ( int j = 0; j < 3; ++j ) kept.indices.Append( indices[j] );
		}
	}
	if ( !kept.vertices.Num() ) return false;
	if ( keepSkinNormals ) {
		for ( int i = source.numVerts; i < kept.vertices.Num(); ++i ) kept.vertices[i].normal.Normalize();
	}
	surf.geometry = kept.Build( !keepSkinNormals, lining && surf.shader->SurfaceCastsShadow(), volumeOnly );
	R_FreeStaticTriSurf( &source );
	return true;
}

struct chestShellHit_t {
	float offset = idMath::INFINITY;
	int mesh = -1, triangle = -1;
	idVec3 weights;
};

// Physics hulls and visual skins do not coincide exactly. Locate the rendered
// chest along the recorded shot, across visible skin/armour layers in this pose.
static void FindChestShell( const modelSurface_t &s, const md5TorsoCut_t &cut, chestShellHit_t &best ) {
	const srfTriangles_t &g = *s.geometry;
	const float reach = Max( 12.0f, cut.radius * 3.2f );
	if ( !idBounds(cut.center).Expand(reach).IntersectsBounds(g.bounds) ) return;
	for ( int i = 0; i < g.numIndexes; i += 3 ) {
		const idVec3 &a = g.verts[g.indexes[i]].xyz;
		const idVec3 ab = g.verts[g.indexes[i+1]].xyz - a, ac = g.verts[g.indexes[i+2]].xyz - a;
		const idVec3 p = cut.normal.Cross(ac);
		const float det = ab * p;
		if ( det < 0.0001f ) continue;  // idTech front winding faces outward on this ray
		const idVec3 delta = cut.center - a;
		const float u = (delta * p) / det;
		if ( u < -0.00001f || u > 1.00001f ) continue;
		const idVec3 q = delta.Cross(ab);
		const float v = (cut.normal * q) / det;
		if ( v < -0.00001f || u+v > 1.00001f ) continue;
		const float hit = (ac * q) / det;
		if ( idMath::Fabs(hit) > reach || idMath::Fabs(hit) >= idMath::Fabs(best.offset) ) continue;
		best.offset = hit;
		best.mesh = s.id;
		best.triangle = i / 3;
		best.weights.Set( Max(0.0f,1.0f-u-v), Max(0.0f,u), Max(0.0f,v) );
		best.weights /= best.weights.x + best.weights.y + best.weights.z;
	}
}
// A bent ragdoll can rotate the skinned shirt or vest away from its one
// chest joint. Take an area-weighted front across the surrounding breast.
// One bevel on an armour plate must not set the angle of the whole opening.
static void AccumulateBreastNormal( const srfTriangles_t &mesh, const md5TorsoCut_t &cut, idVec3 &sum ) {
	for ( int i = 0; i < mesh.numIndexes; i += 3 ) {
		const idVec3 &a = mesh.verts[mesh.indexes[i]].xyz, &b = mesh.verts[mesh.indexes[i+1]].xyz;
		const idVec3 &c = mesh.verts[mesh.indexes[i+2]].xyz;
		const idVec3 delta = (a+b+c)*(1.0f/3.0f) - cut.center;
		const float distance = Square((delta*cut.side)/cut.radius) + Square((delta*cut.up)/cut.height)
		                     + Square((delta*cut.normal)/(0.68f*cut.radius));
		if ( distance >= 1.0f ) continue;
		idVec3 face = (c-a).Cross(b-a);
		const float projectedArea = face * cut.normal;
		if ( projectedArea <= 0.0f || projectedArea*projectedArea < 0.20f*face.LengthSqr() ) continue;
		sum += face * Square(1.0f-distance);
	}
}

// Along the sternum, the rear-facing shell bounds the available depth. Armour
// and skin can overlap at the front; use the far side of the torso, not the
// underside of the breastplate, and never reach a separate limb behind it.
static void MeasureTorsoBack( const srfTriangles_t &mesh, const md5TorsoCut_t &cut, float limit, float &thickness ) {
	for ( int i = 0; i < mesh.numIndexes; i += 3 ) {
		const idVec3 &a = mesh.verts[mesh.indexes[i]].xyz;
		const idVec3 ab = mesh.verts[mesh.indexes[i+1]].xyz - a, ac = mesh.verts[mesh.indexes[i+2]].xyz - a;
		const idVec3 p = cut.normal.Cross(ac);
		const float det = ab * p;
		if ( det >= -0.0001f ) continue;
		const idVec3 delta = cut.center - a;
		const float u = (delta*p) / det;
		if ( u < 0 || u > 1 ) continue;
		const idVec3 q = delta.Cross(ab);
		const float v = (cut.normal * q) / det;
		if ( v < 0 || u+v > 1 ) continue;
		const float distance = -(ac * q) / det;
		if ( distance > 1.0f && distance < limit ) thickness = Max(thickness, distance);
	}
}

} // namespace

bool idRenderModelMD5::ChestSkin( const modelSurface_t &s, const renderEntity_t &ent ) const {
	if ( s.id < 0 || s.id >= meshes.Num() || meshes[s.id].corpsePart > 0 ||
	     meshes[s.id].woundCap != idMD5Mesh::NO_CAP || !s.geometry ) return false;
	const idMaterial *shader = R_RemapShaderBySkin( s.shader, ent.customSkin, ent.customShader );
	return shader && shader->IsDrawn() && shader->Coverage() != MC_TRANSLUCENT;
}

bool idRenderModelMD5::ChestAnchorFrame( idRenderModelStatic &snapshot, const renderEntity_t &ent, const renderTorsoWound_t &wound,
                                        idVec3 &center, idVec3 &normal, idVec3 &side ) const {
	if ( wound.surface < 0 || wound.triangle < 0 ) return false;
	const idVec3 &weights = wound.barycentric;
	const float sum = weights.x + weights.y + weights.z;
	if ( !(sum > 0.95f && sum < 1.05f && weights.x >= 0 && weights.y >= 0 && weights.z >= 0) ) return false;
	modelBloodTriangle_t anchor;
	anchor.surface = wound.surface;
	anchor.triangle = wound.triangle;
	bloodRef_t ref;
	int slot;
	if ( !BloodTriangle(anchor, ref) || !snapshot.FindSurfaceWithId(ref.mesh, slot) ) return false;
	const modelSurface_t &s = snapshot.surfaces[slot];
	const deformInfo_t &deform = *meshes[ref.mesh].deformInfo;
	if ( !ChestSkin(s, ent) || ref.triangle < 0 || ref.triangle >= deform.numIndexes / 3 ) return false;
	const glIndex_t *idx = &deform.indexes[ref.triangle*3];
	const idDrawVert *v = s.geometry->verts;
	const idVec3 &a = v[idx[0]].xyz, &b = v[idx[1]].xyz, &c = v[idx[2]].xyz;
	idVec3 tangent = b-a;
	idVec3 face = (c-a).Cross( tangent );
	if ( face.Normalize() < 0.0001f || tangent.Normalize() < 0.0001f ) return false;
	center = (weights.x*a + weights.y*b + weights.z*c) / sum;
	normal = face;
	side = tangent;
	return true;
}

bool idRenderModelMD5::AnchorTorsoWound( const renderEntity_t &ent, renderTorsoWound_t &wound ) {
	const int j = wound.joint;
	if ( !ent.joints || j < 0 || j >= ent.numJoints || wound.radius <= 0 ) return false;
	renderEntity_t intact = ent;
	intact.chestWound.radius = intact.bellyWound.radius = 0.0f;
	intact.blood = NULL;
	// A skull opening can share a mesh with the chest. The anchor must
	// refer to an original triangle, never to a generated wound triangle.
	idRenderModelStatic *snapshot = static_cast<idRenderModelStatic *>( idScopedPelletTrace::Active()
		? InstantiateContactModel( &intact ) : InstantiateDynamicModel( &intact, NULL, NULL ) );
	if ( !snapshot ) return false;
	const idJointMat &pose = ent.joints[j];
	md5TorsoCut_t cut;
	cut.center = pose.ToVec3() + pose * wound.point;
	cut.normal = pose * wound.normal;
	cut.radius = wound.radius;
	bool found = ChestAnchorFrame( *snapshot, ent, wound, cut.center, cut.normal, cut.side );
	if ( !found && cut.normal.Normalize() > 0.01f ) {
		chestShellHit_t hit;
		for ( int i = 0; i < snapshot->NumBaseSurfaces(); ++i ) {
			const modelSurface_t &s = snapshot->surfaces[i];
			if ( ChestSkin(s, ent) ) FindChestShell( s, cut, hit );
		}
		if ( hit.mesh >= 0 ) {
			const idMD5Mesh &part = meshes[hit.mesh];
			wound.surface = part.bloodSource >= 0 ? part.bloodSource : hit.mesh;
			wound.triangle = part.bloodSource >= 0 ? part.sourceTriangles[hit.triangle] : hit.triangle;
			wound.barycentric = hit.weights;
			found = ChestAnchorFrame( *snapshot, ent, wound, cut.center, cut.normal, cut.side );
		}
	}
	delete snapshot;
	if ( found ) {
		const idMat3 inverse = pose.ToMat3().Transpose();
		wound.point = (cut.center - pose.ToVec3()) * inverse;
		if ( !wound.fullTorso ) wound.normal = cut.normal * inverse;
	}
	return found;
}

bool idRenderModelMD5::PrepareTorsoCut( idRenderModelStatic &snapshot, const renderEntity_t &ent,
		const renderTorsoWound_t &wound, const idList<int> &skins, bool plasma, md5TorsoCut_t &cut ) const {
	const int joint = wound.joint;
	if ( !(wound.radius > 0 && wound.depth > 0) || joint < 0 || joint >= ent.numJoints ||
		ent.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] < 0 ) return false;

	const bool fullTorso = wound.fullTorso;
	cut.curvedProfile = fullTorso || plasma;
	// A compact plasma hit spans fewer pixels than the full breast wound. Only
	// subdivide its local patch, with a coarser limit for this smaller opening.
	if ( plasma && !fullTorso ) cut.maxCurveEdgeSquared = 0.32f * 0.32f;
	cut.charred = wound.charred;
	idVec3 localNormal = wound.normal, localSide, localUp;
	if ( localNormal.Normalize() < 0.01f ) return false;
	localNormal.NormalVectors( localSide, localUp );
	if ( fullTorso ) {
		localUp = wound.up - localNormal * (wound.up * localNormal);
		if ( localUp.Normalize() < 0.01f ) return false;
		localSide = localNormal.Cross(localUp);
	}
	const idJointMat &pose = ent.joints[joint];
	cut.center = pose.ToVec3() + pose * wound.point;
	cut.normal = pose * localNormal;
	cut.side = pose * localSide;
	cut.up = pose * localUp;
	cut.radius = idMath::ClampFloat( 1.0f, fullTorso ? 96.0f : 20.0f, wound.radius );
	cut.height = fullTorso ? idMath::ClampFloat( 1.0f, 96.0f, wound.height ) : cut.radius;
	cut.depth = idMath::ClampFloat( 0.5f, cut.radius * 1.3f, wound.depth );
	cut.reach = Max( 2.0f, cut.radius * 0.85f );
	cut.rearReach = cut.reach;

	idVec3 faceNormal, faceTangent;
	// A single patch of skin can turn with one of the Maggot's two necks.
	// For the Cube, slide the entrance along the same rigid axis as the exit.
	const bool anchored = !wound.through && ChestAnchorFrame( snapshot, ent, wound, cut.center, faceNormal, faceTangent );
	if ( anchored && !fullTorso ) {
		cut.normal = faceNormal;
		cut.side = faceTangent;
		cut.up = cut.side.Cross( cut.normal );
	}
	chestShellHit_t fallback;
	if ( !anchored ) {
		for ( int i = 0; i < skins.Num(); ++i ) FindChestShell( snapshot.surfaces[skins[i]], cut, fallback );
	}
	if ( fallback.mesh >= 0 ) cut.center += fallback.offset * cut.normal;
	if ( fullTorso && !wound.through ) {
		idVec3 breastNormal = vec3_zero;
		for ( int i = 0; i < skins.Num(); ++i ) {
			AccumulateBreastNormal( *snapshot.surfaces[skins[i]].geometry, cut, breastNormal );
		}
		if ( breastNormal.Normalize() > 0.01f ) {
			cut.normal = 0.40f*cut.normal + 0.60f*breastNormal;
			cut.normal.Normalize();
			cut.side = cut.normal.Cross(cut.up);
			cut.side.Normalize();
			cut.up = cut.side.Cross(cut.normal);
		}
	}
	if ( cut.curvedProfile ) {
		// Leave room for the original skin to curl in, even on older saves with
		// a deep cylinder measured from the front of a bulky plate.
		cut.depth = Min( cut.depth, 0.86f*Min(cut.radius,cut.height) );
		const float backLimit = (wound.sides ? 4.0f : 2.5f) * Max(cut.radius,cut.height);
		float thickness = 0;
		for ( int i = 0; i < skins.Num(); ++i ) {
			MeasureTorsoBack( *snapshot.surfaces[skins[i]].geometry, cut, backLimit, thickness );
		}
		// The central ray can pass between triangles when a ragdoll folds.
		// Sample nearby torso skin before placing an opening on the back.
		if ( thickness <= 1.0f && (wound.sides & TORSO_BACK) ) {
			md5TorsoCut_t sample;
			sample.normal = cut.normal;
			const idVec3 offsets[] = { cut.side*cut.radius, -cut.side*cut.radius, cut.up*cut.height, -cut.up*cut.height };
			for ( const idVec3 &offset : offsets ) {
				sample.center = cut.center + 0.20f*offset;
				for ( int i = 0; i < skins.Num(); ++i )
					MeasureTorsoBack( *snapshot.surfaces[skins[i]].geometry, sample, backLimit, thickness );
				if ( thickness > 1.0f ) break;
			}
			if ( thickness <= 1.0f && wound.sides == TORSO_BACK ) return false;
		}
		if ( thickness > 0 ) {
			cut.depth = Min( cut.depth, thickness * 0.80f );
			cut.reach = Min( cut.reach, thickness * 0.76f );
		}
		cut.rearReach = Max( cut.reach, 1.30f*cut.depth );
		if ( thickness > 0 ) cut.rearReach = Min( cut.rearReach, 0.94f*thickness );
		if ( wound.sides && fullTorso && thickness > 1.0f ) {
			if ( wound.sides == TORSO_BACK ) {
				cut.center -= thickness*cut.normal;
				cut.normal = -cut.normal;
				cut.side = -cut.side;
			} else if ( wound.sides == TORSO_BOTH ) {
				cut.backDistance = thickness;
			}
			cut.rearReach = Min( cut.rearReach, 0.47f*thickness );
			cut.depth = Min( cut.depth, 0.76f*cut.rearReach );
			cut.maxCurveEdgeSquared = 0.19f * 0.19f;
		}
	}
	if ( wound.through && fullTorso && wound.sides == TORSO_BOTH ) {
		cut.through = true;
		if ( cut.backDistance <= 1.0f ) cut.backDistance = Max(2.0f,2.25f*wound.depth);
		cut.reach = Max(cut.reach,0.9f*cut.radius);
		cut.radius *= 0.92f;
		cut.height *= 0.85f;
		cut.maxCurveEdgeSquared = 0.22f * 0.22f;
	}
	cut.impStage = wound.sides == TORSO_BACK ? wound.backStage : wound.frontStage;
	if ( cut.impStage ) {
		static const float widths[] = { 1, 0.34f, 0.80f, 1 };
		static const float depths[] = { 1, 0.19f, 0.66f, 1 };
		cut.radius *= widths[cut.impStage];
		cut.height *= widths[cut.impStage];
		cut.depth *= depths[cut.impStage];
	}
	cut.support = wound.support;
	cut.supported = cut.support.Normal().LengthSqr() > 0.5f;
	cut.SetPlanes();
	return true;
}

// Fit each cross-section to the visible, already-carved tissue. This keeps
// the ribs behind the skin, including while a posed torso bends or falls.
static void BrokenShaft( cutGeometry_t &out, const idVec3 &root, const idVec3 &tip, float radius, float phase );
static void FitRibArcs( const md5TorsoCut_t &cut, const cutGeometry_t &lining, bool reverse, cutGeometry_t &out ) {
	const idVec3 n=reverse ? -cut.normal : cut.normal;
	const idVec3 u=reverse ? -cut.side : cut.side;
	const idVec3 o=reverse ? cut.center-cut.normal*cut.backDistance : cut.center;
	const bool shallow=!cut.charred && cut.impStage==2;
	const float width=Min(.57f,Min(cut.radius,cut.height)*.075f)*(shallow?.77f:1.f);
	if ( width<.10f ) return;
	const int rows=3, columns=9, ring=8;
	float heights[rows][columns];
	for ( auto &row:heights ) for ( float &height:row ) height=-idMath::INFINITY;
	auto arch=[](int row,float x) { return .37f-.31f*row+.092f*x-.25f*x*x; };
	for ( int i=0; i<lining.vertices.Num(); ++i ) {
		// Only the freshly recessed surface has these parameter-space UVs.
		// Inverted skin triangles share this buffer and lie ABOVE the cut.
		const idDrawVert &v=lining.vertices[i];
		const idVec3 p=v.xyz-o;
		const float x=(p*u)/cut.radius, y=(p*cut.up)/cut.height;
		const float skinU=cut.charred ? .5f+.5f*x : .50f+.35f*x;
		const float skinV=cut.charred ? .5f-.5f*y : .53f-.28f*y;
		if ( idMath::Fabs(x)>.73f || idMath::Fabs(y)>.56f ||
		     idMath::Fabs(v.st.x-skinU)>.0005f || idMath::Fabs(v.st.y-skinV)>.0005f ) continue;
		const float z=p*n;
		if ( z>cut.reach || z < -cut.rearReach ) continue;
		const int c=idMath::ClampInt(0,columns-1,int((x+.64f)/.16f+.5f));
		for ( int r=0; r<rows; ++r )
			if ( idMath::Fabs(y-arch(r,x))<.108f ) heights[r][c]=Max(heights[r][c],z);
	}
	for ( int r=0;r<rows;++r ) {
		// Stagger the breaks so each arch has two torn ends. Fit the
		// stumps to the recessed skin, never across the empty seam.
		if ( shallow && r==2 ) continue;
		// First expose two short, intact arcs under the torn skin. Only
		// the deepest wound shows splintered ends across the centre.
		const int first=shallow?(r==0?1:3):0, last=shallow?(r==0?5:7):8;
		const int gap=shallow ? -3 : r==1 ? 3 : r==0 ? 5 : 4;
		if ( cut.charred && heights[r][4]>-idMath::INFINITY ) {
			const idVec3 root=o+cut.up*(arch(r,0)*cut.height)+n*(heights[r][4]-.42f*width);
			BrokenShaft(out,root-cut.up*width,root+cut.up*width+n*(.73f*width),width*1.14f,r+.5f);
		}
		int previous=-1;
		for ( int c=first;c<=last;++c ) {
			const float x=-.64f+.16f*c;
			if ( heights[r][c]<=-idMath::INFINITY || c==gap ) { previous=-1; continue; }
			// A smooth profile avoids a kink as the chest folds. Never bridge
			// a gap outside the surface, even on a sharply twisted pose.
			float sum=0, weight=0;
			for ( int j=Max(0,c-2);j<=Min(columns-1,c+2);++j ) {
				if ( heights[r][j]<=-idMath::INFINITY ) continue;
				const float f= j==c ? 6.f : (idMath::Abs(j-c)==1 ? 4.f : 1.f);
				sum+=f*heights[r][j]; weight+=f;
			}
			const float z=sum/weight;
			const bool end=c==first || c==last;
			const bool split=c==gap-1 || c==gap+1;
			const float w=width*(end?.62f:split?.89f:r==1?1.13f:1.f);
			const idVec3 p=o+u*(x*cut.radius)+cut.up*(arch(r,x)*cut.height)+n*(z+width*(end?-.9f:shallow?-.09f:.42f-.71f*x*x));
			if ( split ) {
				const float hand=c<gap ? 1.f : -1.f;
				const idVec3 tip=p+u*(hand*.085f*cut.radius)+n*(width*(1.35f+.34f*r))+
					cut.up*(hand*(r==1 ? -.56f : .52f)*width);
				BrokenShaft(out,p-n*width*.38f,tip,width*.82f,float(r*3+c));
				if ( !shallow && ((r+c)&1) ) {
					// Offset the splinter toward the rim, clear of the wound centre.
					BrokenShaft(out,p+cut.up*(.45f*width),
						p+(tip-p)*.67f+cut.up*(.81f*width),width*.33f,float(3*r+c)+.5f);
				}
			}
			const int pos=out.vertices.Num();
			out.Reserve(ring+1,ring*6);
			for ( int k=0;k<=ring;++k ) {
				float sn,cs;
				idMath::SinCos(idMath::TWO_PI*k/ring,sn,cs);
				idDrawVert v;
				v.Clear();
				v.xyz=p+(cut.up-u*(.092f-.50f*x)*.68f)*(cs*w)+n*(sn*w*(shallow?.86f:1.04f));
				v.st.Set(.5f+x*.69f,float(k)/ring);
				memset(v.color,255,sizeof(v.color));
				out.vertices.Append(v);
				if ( k && previous>=0 ) {
					out.indices.Append(previous+k-1); out.indices.Append(previous+k); out.indices.Append(pos+k);
					out.indices.Append(previous+k-1); out.indices.Append(pos+k); out.indices.Append(pos+k-1);
				}
			}
			previous=pos;
		}
	}
}

// Build broken edges from the recessed skin, never from a fixed skull radius.
// This is bounded to three small splinters per wound even on a dense model.
// Convex, scalloped bone plate inside the skull. Use the nearest actual
// wound floor vertex so cheeks, brows and the two Maggot heads do not float.
static void CranialPlate( const md5TorsoCut_t &cut, const cutGeometry_t &lining, cutGeometry_t &out, int stage ) {
	const idDrawVert *base=NULL;
	float dBest=.19f;
	for ( int i=0;i<lining.vertices.Num();++i ) {
		const idDrawVert &v=lining.vertices[i];
		const idVec3 rel=v.xyz-cut.center;
		const float x=(rel*cut.side)/cut.radius, y=(rel*cut.up)/cut.height;
		const float d=x*x+y*y;
		if ( d<dBest && rel*cut.normal<-.14f ) { dBest=d; base=&v; }
	}
	if ( !base ) return;
	const float scale=stage==2?.41f:stage==3?.76f:1.16f;
	const int count=20, start=out.vertices.Num();
	out.Reserve(1+count*2,9*count);
	for ( int i=-1;i<2*count;++i ) {
		const float a=idMath::TWO_PI*Max(0,i%count)/count;
		const float fissure=(i>=count && (i%count==2 || i%count==9 || i%count==16))?.26f:0.f;
		const float r=scale*(i<0?0.f:i<count?.26f:.61f+.061f*idMath::Sin(a*5.f)-fissure);
		const float x=idMath::Cos(a)*r, y=idMath::Sin(a)*r;
		idDrawVert v; v.Clear();
		v.xyz=base->xyz+cut.side*(x*cut.radius)+cut.up*(y*cut.height)+cut.normal*(Min(1.38f,cut.depth*.63f)-2.65f*r*r);
		v.st.Set(.5f+x*.6f,.5f+y*.6f);
		memset(v.color,255,sizeof(v.color)); out.vertices.Append(v);
	}
	for ( int i=0;i<count;++i ) {
		const int a=start+1+i, b=start+1+(i+1)%count;
		const int face[]={start,a,b,a,a+count,b,b,a+count,b+count};
		for ( int index:face ) out.indices.Append(index);
	}
}

static void FitFracture( const md5TorsoCut_t &cut, const cutGeometry_t &lining, bool jaw, cutGeometry_t &out ) {
	const int sides=5;
	for ( int i=0;i<3;++i ) {
		const float tx=(i-1)*.35f, ty=jaw ? -.36f : (i==1?.34f:-.31f);
		float best=.024f;
		const idDrawVert *base=NULL;
		for ( int j=0;j<lining.vertices.Num();++j ) {
			const idDrawVert &v=lining.vertices[j];
			const idVec3 local=v.xyz-cut.center;
			const float x=(local*cut.side)/cut.radius, y=(local*cut.up)/cut.height;
			const float dist=(x-tx)*(x-tx)+(y-ty)*(y-ty);
			if ( dist>=best || idMath::Fabs(v.st.x-(.50f+.35f*x))>.0005f || idMath::Fabs(v.st.y-(.53f-.28f*y))>.0005f ) continue;
			best=dist;
			base=&v;
		}
		if ( !base ) continue;
		const float width=Min(.55f,cut.height*.107f);
		const idVec3 root=base->xyz-cut.normal*(.76f*width);
		const idVec3 tip=root+cut.normal*(width*2.7f)+cut.up*((ty<0?1:-1)*cut.height*(.26f+.064f*i))-cut.side*(tx*cut.radius*.35f);
		idVec3 dir=tip-root,u,v;
		dir.Normalize();
		dir.NormalVectors(u,v);
		const int first=out.vertices.Num();
		out.Reserve(sides+2,sides*3);
		for ( int k=0;k<sides+2;++k ) {
			idDrawVert vert;
			vert.Clear();
			float sn,cs;
			idMath::SinCos(idMath::TWO_PI*k/sides,sn,cs);
			vert.xyz=k>sides ? tip : root+width*(u*cs+v*(.65f*sn));
			vert.st.Set(k>sides?.43f:float(k)/sides,k>sides?.91f:.09f);
			memset(vert.color,255,sizeof(vert.color));
			out.vertices.Append(vert);
			if ( k>0 && k<=sides ) {
				out.indices.Append(first+k-1); out.indices.Append(first+k); out.indices.Append(first+sides+1);
			}
		}
	}
}

// A narrow tube following a curved centre line. Each ring retains the preceding
// frame so the texture stays continuous at the crest of a loop.
static void TissueCord( cutGeometry_t &out, const idVec3 *path, int count, float width, int ring ) {
	idVec3 right, up;
	int prev=-1;
	for ( int i=0;i<count;++i ) {
		idVec3 tangent=path[Min(count-1,i+1)]-path[Max(0,i-1)];
		if ( tangent.Normalize()<.0001f ) continue;
		if ( prev<0 ) tangent.NormalVectors(right,up);
		else {
			right-=tangent*(right*tangent);
			if ( right.Normalize()<.01f ) tangent.NormalVectors(right,up);
		}
		up=tangent.Cross(right);
		const float t=float(i)/(count-1), w=width*(.72f+.28f*idMath::Sin(t*idMath::PI));
		const int here=out.vertices.Num();
		out.Reserve(ring+1,ring*6);
		for ( int k=0;k<=ring;++k ) {
			float sn,cs; idMath::SinCos(idMath::TWO_PI*k/ring,sn,cs);
			idDrawVert v; v.Clear(); v.xyz=path[i]+(right*cs+up*sn)*w;
			v.st.Set(.18f+.65f*t,.16f+.64f*k/ring); memset(v.color,255,sizeof(v.color)); out.vertices.Append(v);
			if ( k && prev>=0 ) {
				out.indices.Append(prev+k-1); out.indices.Append(here+k); out.indices.Append(prev+k);
				out.indices.Append(prev+k-1); out.indices.Append(here+k-1); out.indices.Append(here+k);
			}
		}
		prev=here;
	}
}

// Short folds only on open, non-charred cavities. Sample the newly recessed
// lining, never the outer mesh. Discontinuous patches terminate the fold.
// Closed-form damped oscillator. Any offscreen jump, rewind or teleport
// re-seeds the anchor. Mirrors share the sample for this time stamp.
static idVec3 FollowFold(tissueMotion_t &state,const idVec3 &p,int now,float span,float damping=13.f) {
	const int gap=now-state.last;
	if ( state.last<0 || gap<0 || gap>138 || (p-state.anchor).LengthSqr()>Square(68.f) ) {
		state.displacement.Zero();
		state.velocity.Zero();
	} else if ( gap>0 ) {
		const float dt=gap*.001f, omega=13.f+damping*.54f, drag=damping;
		const float fall=idMath::Exp(-drag*dt), c=fall*idMath::Cos(omega*dt), s=fall*idMath::Sin(omega*dt)/omega;
		const idVec3 x=state.displacement+(state.anchor-p)*.51f;
		state.displacement=x*(c+drag*s)+state.velocity*s;
		state.velocity=state.velocity*(c-drag*s)-x*((omega*omega+drag*drag)*s);
		state.displacement.Truncate(Min(span*.55f,6.f));
		state.velocity.Truncate(150.f);
	}
	state.last=now;
	state.anchor=p;
	return state.displacement;
}

static void FitViscera( const md5TorsoCut_t &cut, const cutGeometry_t &lining, bool belly, const idVec3 &gravity, cutGeometry_t &folds, const renderEntity_t &ent, tissueMotion_t &state, int now ) {
	const int rows=3, cols=15;
	const float scale=Min(cut.radius,cut.height);
	if ( scale<2.5f ) return;
	const float radius=scale*(belly?.119f:.075f);
	const int n=belly?rows:1;
	// Two rooted folds sampled only while the body's pose changes. The
	// sag follows gravity in model space and bends along the support plane.
	if ( cvarSystem->GetCVarInteger("g_goreQuality")>=2 && lining.vertices.Num()>5 ) {
		const idVec3 trail=FollowFold(state,ent.origin+cut.center*ent.axis,now,scale,belly?6.6f:9.f)*ent.axis.Transpose();
		const idVec3 arc=state.velocity*ent.axis.Transpose()*.013f;
		const int loops=belly?2:1;
		for ( int i=0;i<loops;++i ) {
			idVec3 ends[2];
			for ( int j=0;j<2;++j ) {
				const idVec3 root=cut.center+cut.side*((j?.40f:-.39f)*cut.radius)+
					cut.up*((belly?-.12f:-.46f)+i*.22f)*cut.height;
				float nearest=1e10f;
				for ( int k=0;k<lining.vertices.Num();k++ ) {
					const idVec3 &v=lining.vertices[k].xyz;
					const float span=(v-root).LengthSqr();
					if ( span<nearest ) { nearest=span; ends[j]=v; }
				}
			}
			const float r=idMath::ClampFloat(.42f,1.14f,scale*(belly?.117f:.088f));
			const float sag=Min(14.f,scale*(belly?1.44f:.92f))*(i?.69f:1.f);
			idVec3 path[13];
			for ( int k=0;k<13;++k ) {
				const float f=k/12.f, weight=4*f*(1.f-f);
				const float curl=idMath::Sin(f*idMath::TWO_PI+i*2.1f);
				idVec3 v=ends[0]*(1-f)+ends[1]*f;
				v+=cut.normal*(weight*(scale*(.52f+.22f*i)+r*curl)-r*.6f);
				v+=(gravity*sag+cut.side*(r*curl*1.65f)+trail*(i?.72f:1.f)+arc*(f-.5f+(i?-.35f:.23f)))*weight;
				if ( cut.supported ) v+=cut.support.Normal()*Max(0.f,r+.22f-cut.support.Distance(v));
				path[k]=v;
			}
			TissueCord(folds,path,13,r,7);
		}
	}
	float skin[rows][cols]={}, weight[rows][cols]={};
	auto arc=[&](int row,float x) {
		return (belly?.325f-.306f*row:-.494f)+.115f*idMath::Sin(6.6f*x+row*2.35f)+x*x*(.33f-.29f*row);
	};
	for ( int i=0;i<lining.vertices.Num();++i ) {
		const idDrawVert &v=lining.vertices[i];
		const idVec3 rel=v.xyz-cut.center;
		const float x=(rel*cut.side)/cut.radius, y=(rel*cut.up)/cut.height;
		if ( idMath::Fabs(x)>.80f || idMath::Fabs(y)>.78f || idMath::Fabs(v.st.x-(.50f+.35f*x))>.0005f ||
		     idMath::Fabs(v.st.y-(.53f-.28f*y))>.0005f ) continue;
		const float z=rel*cut.normal;
		if ( z>cut.reach || z < -cut.rearReach ) continue;
		const int bin=idMath::ClampInt(0,cols-1,int((x+.7f)*10+.5f));
		for ( int row=0;row<n;++row ) {
			const float w=1-idMath::Fabs(y-arc(row,x))*7;
			if ( w<=0 ) continue;
			skin[row][bin]+=z*w; weight[row][bin]+=w;
		}
	}
	for ( int row=0;row<n;++row ) {
		idVec3 path[cols]; int used=0;
		const int first=belly?(row==1?0:1):2,last=cols-1-first;
		for ( int c=first;c<=last;++c ) {
			float z=0,w=0;
			for ( int j=Max(0,c-1);j<=Min(cols-1,c+1);++j ) {
				const float k=c==j?3.f:1.f;
				z+=k*skin[row][j]; w+=k*weight[row][j];
			}
			if ( w>0 ) {
				const float x=(c-7)*.10f;
				const float lift=.44f+.35f*idMath::Sin(row*1.65f+x*7);
				path[used++]=cut.center+cut.side*(x*cut.radius)+cut.up*(arc(row,x)*cut.height)+cut.normal*(z/w+radius*lift);
			}
			if ( w==0 || c==last ) {
				if ( used>4 ) {
					path[0]-=cut.normal*(1.55f*radius); path[used-1]-=cut.normal*(1.55f*radius);
					TissueCord(folds,path,used,radius,7);
				}
				used=0;
			}
		}
	}
}

// Stable offsets after the impact overlays. Burn cleanup owns every
// surface after this group. Keep body cuts, cords and shafts independent.
enum {
	TORSO_LINING_SURFACES = 10,
	LIMB_CORDS = TORSO_LINING_SURFACES,
	TORSO_FOLDS,
	LIMB_SHAFTS,
	BURN_LININGS
};

// A short shaft with a closed, asymmetric broken end. The first ring
// sits inside the cap, the remaining rings follow the posed joint gap.
static void BrokenShaft( cutGeometry_t &out, const idVec3 &root, const idVec3 &tip, float radius, float phase ) {
	idVec3 n=tip-root,u,v;
	if ( n.Normalize()<.15f ) return;
	n.NormalVectors(u,v);
	v=n.Cross(u);
	const int sides=7, base=out.vertices.Num();
	out.Reserve(3*(sides+1)+1,15*sides);
	for ( int i=0; i<3; ++i ) {
		for ( int j=0; j<=sides; ++j ) {
			const float angle=idMath::TWO_PI*(j%sides)/sides;
			float a,b;
			idMath::SinCos(angle,a,b);
			const float breakLine=radius*(.29f*idMath::Sin(3*angle+phase)+.36f*b);
			const float thickness=radius*(i==0 ? 1.16f : i==1 ? .88f : .76f);
			idDrawVert vert;
			vert.Clear();
			vert.xyz = (i==0 ? root : i==1 ? root*.34f+tip*.66f : tip+n*breakLine) + (u*b+v*(.83f*a))*thickness;
			vert.st.Set(.12f+.74f*j/sides,.12f+.31f*i);
			memset(vert.color,255,sizeof(vert.color));
			const int k=out.vertices.Num(), prev=k-sides-1;
			out.vertices.Append(vert);
			if ( i && j ) {
				out.indices.Append(prev-1); out.indices.Append(k); out.indices.Append(prev);
				out.indices.Append(prev-1); out.indices.Append(k-1); out.indices.Append(k);
			}
		}
	}
	idDrawVert end;
	end.Clear(); end.xyz=tip-n*(radius*.31f); end.st.Set(.5f,.92f);
	memset(end.color,255,sizeof(end.color));
	const int middle=out.vertices.Append(end);
	for ( int j=base+2*(sides+1); j<middle-1; ++j ) {
		out.indices.Append(j); out.indices.Append(middle); out.indices.Append(j+1);
	}
}

// Retarget the retail Delta Labs 4 ragdoll onto the existing AF. Never
// change the actor's model/animator, spawn a second ragdoll, or copy any
// retail mesh/texture into the mod. Sleeping poses use the MD5 snapshot cache.
static idMat3 AshSwing( idVec3 src, idVec3 dst ) {
	if ( src.Normalize()<.001f || dst.Normalize()<.001f ) return mat3_identity;
	const idVec3 v=dst.Cross(src);
	idQuat q(v.x,v.y,v.z,1.f+src*dst);
	if (q.w<.00001f) {
		idVec3 side,up;
		src.NormalVectors(side,up);
		return idQuat(side.x,side.y,side.z,0).ToMat3();
	}
	q.Normalize();
	return q.ToMat3();
}

bool idRenderModelMD5::PoseAshFrame( idRenderModelStatic &snapshot, const renderEntity_t &ent ) const {
	if ( !gameEdit || !ent.joints || ent.numJoints<2 || ent.numJoints>256 ||
	     defaultPose.Num()!=ent.numJoints ) return false;
	const char *const def="env_ragdoll_skeleton2";
	idRenderModelMD5 *bones=dynamic_cast<idRenderModelMD5 *>(gameEdit->ANIM_GetModelFromEntityDef(def));
	if ( !bones || bones==this || bones->meshes.Num()!=1 || bones->NumJoints()<2 ||
	     bones->NumJoints()>128 || !bones->IsLoaded() ) return false;
	const idMD5Anim *af=gameEdit->ANIM_GetAnimFromEntityDef(def,"af_pose");
	const idDeclSkin *skin=declManager->FindSkin("skins/monsters/skeleton/skragdoll2",false);
	if ( !af || !skin ) return false;
	idMD5Mesh &mesh=bones->meshes[0];
	const idMaterial *surface=R_RemapShaderBySkin(mesh.shader,skin,NULL);
	if ( !surface || !surface->IsDrawn() || !mesh.deformInfo || !mesh.numWeights ||
	     mesh.deformInfo->numSourceVerts!=mesh.texCoords.Num() ) return false;

	// The MD5 bind pose of this prop has a detached neck at the origin.
	// Use its authored articulated pose, including the real skull and digits.
	const int count=bones->NumJoints();
	idJointMat *rest=(idJointMat *)_alloca16(count*sizeof(*rest));
	idJointMat *out=(idJointMat *)_alloca16(count*sizeof(*out));
	gameEdit->ANIM_CreateAnimFrame(bones,af,count,rest,0,vec3_origin,false);
	const int pelvis=bones->GetJointHandle("Hips"), skull=bones->GetJointHandle("Head");
	if ( pelvis<0 || skull<0 || (rest[skull].ToVec3()-rest[pelvis].ToVec3()).LengthSqr()<100.f ) return false;
	idJointMat *bind=(idJointMat *)_alloca16(ent.numJoints*sizeof(*bind));
	for (int i=0;i<ent.numJoints;++i) {
		const idMD5Joint *parent=joints[i].parent;
		const int p=parent?int(parent-joints.Ptr()):-1;
		if (p>=i) return false;
		const idMat3 basis=p<0?mat3_identity:bind[p].ToMat3();
		bind[i].SetRotation(defaultPose[i].q.ToMat3()*basis);
		bind[i].SetTranslation(defaultPose[i].t*basis+(p<0?vec3_origin:bind[p].ToVec3()));
	}

	int map[128], child[128], removed[128];
	bool digit[128];
	int mask=int(ent.shaderParms[SHADERPARM_MD5_CORPSE_PARTS]);
	if (ent.skull[0].stage==9) mask|=1;
	for (int i=0;i<count;++i) {
		const idMD5Joint &j=bones->joints[i];
		const int p=j.parent?int(j.parent-bones->joints.Ptr()):-1;
		if (p>=i) return false;
		const char *name=j.name.c_str();
		map[i]=GetJointHandle(name);
		if (i==skull && map[i]<0) map[i]=GetJointHandle("headcontrol");
		if (map[i]<0 && !j.name.Icmp("Body2")) map[i]=GetJointHandle("Body");
		child[i]=-1;
		removed[i]=p<0?0:removed[p];
		if (i==skull) removed[i]|=1;
		// Inherit masks through wrists, fingers, ankles and toes. Preserve
		// both the proximal and distal cuts instead of growing limbs back.
		const int side=name[0]=='R'?1:0;
		const char *next=NULL;
		if (name[0]=='L' || name[0]=='R') {
			if (!idStr::Icmp(name+1,"uparm")) { removed[i]|=2<<side; next=side?"Rloarm":"Lloarm"; }
			if (!idStr::Icmp(name+1,"loarm")) { removed[i]|=65536<<side; next=side?"Rhand":"Lhand"; }
			if (!idStr::Icmp(name+1,"upleg")) { removed[i]|=8<<side; next=side?"Rloleg":"Lloleg"; }
			if (!idStr::Icmp(name+1,"loleg")) { removed[i]|=262144<<side; next=side?"Rankle_r":"Lankle_r"; }
			if (!idStr::Icmp(name+1,"ankle_r")) next=side?"Rball_r":"Lball_r";
		}
		if (next) child[i]=bones->GetJointHandle(next);
		digit[i]=p>=0 && (digit[p] || !bones->joints[p].name.Icmp("Lhand") || !bones->joints[p].name.Icmp("Rhand"));
		if (digit[i]) map[i]=-1;
	}
	if (map[pelvis]<0 || map[skull]<0) return false;
	for (int i=0;i<count;++i) {
		const idMD5Joint *p=bones->joints[i].parent;
		const int parent=p?int(p-bones->joints.Ptr()):-1;
		const int src=map[i];
		if (src<0) {
			if (parent<0) { out[i]=rest[i]; continue; }
			const idMat3 turn=rest[parent].ToMat3().Transpose()*out[parent].ToMat3();
			out[i].SetRotation(rest[i].ToMat3()*turn);
			out[i].SetTranslation(out[parent].ToVec3()+(rest[i].ToVec3()-rest[parent].ToVec3())*turn);
			continue;
		}
		idMat3 turn=bind[src].ToMat3().Transpose()*ent.joints[src].ToMat3();
		const int k=child[i];
		if ( k>=0 && map[k]>=0 ) {
			const int tip=map[k];
			const idVec3 neutral=rest[k].ToVec3()-rest[i].ToVec3();
			const idVec3 live=ent.joints[tip].ToVec3()-ent.joints[src].ToVec3();
			// Preserve the roll of this actor's forearm or shin even on
			// rigs whose bind pose is very different from the skeleton's.
			turn=AshSwing(neutral,bind[tip].ToVec3()-bind[src].ToVec3())*turn;
			turn*=AshSwing(neutral*turn,live);
			idVec3 axis=live;
			const float stretch=idMath::ClampFloat(.6f,1.55f,axis.Normalize()/Max(.1f,neutral.Length()))-1.f;
			for (int a=0;a<3;++a) turn[a]+=axis*((turn[a]*axis)*stretch);
		}
		out[i].SetRotation(rest[i].ToMat3()*turn);
		out[i].SetTranslation(ent.joints[src].ToVec3());
	}

	const int slot=meshes.Num()+WOUND_TYPE_COUNT+LIMB_SHAFTS;
	idRenderModelOverlay::RemoveOverlaySurfacesFromModel(&snapshot);
	for (int i=snapshot.NumBaseSurfaces()-1;i>=0;--i) {
		const int id=snapshot.surfaces[i].id;
		if (id!=slot || mask) snapshot.DeleteSurfaceWithId(id);
	}
	int n;
	if ( !snapshot.FindSurfaceWithId(slot,n) ) {
		modelSurface_t s={};
		s.id=slot;
		n=snapshot.surfaces.Append(s);
	}
	modelSurface_t &s=snapshot.surfaces[n];
	if ( !mask ) {
		// Reuse the stock deform indices and the snapshot's vertex allocation.
		mesh.UpdateSurface(&ent,out,&s,false);
	} else {
		// Only a previously dismembered victim needs a private index list.
		const deformInfo_t &info=*mesh.deformInfo;
		cutGeometry_t g;
		g.Reserve(info.numSourceVerts,info.numIndexes);
		g.vertices.SetNum(info.numSourceVerts);
		idList<byte> skip;
		skip.SetNum(info.numSourceVerts);
		int w=0;
		for (int i=0;i<info.numSourceVerts;++i) {
			idDrawVert &v=g.vertices[i];
			v.Clear();
			v.st=mesh.texCoords[i];
			float gone=0.f;
			do {
				if (w>=mesh.numWeights) { snapshot.DeleteSurfaceWithId(slot); return false; }
				const int b=mesh.weightIndex[2*w]/sizeof(idJointMat);
				if (b<0 || b>=count) { snapshot.DeleteSurfaceWithId(slot); return false; }
				if (removed[b]&mask) gone+=mesh.scaledWeights[w].w;
				++w;
			} while (w<mesh.numWeights && !mesh.weightIndex[2*w-1]);
			skip[i]=byte(gone>=.48f);
		}
		mesh.TransformVerts(g.vertices.Ptr(),out,mesh.scaledWeights);
		auto original=[&](int i) { return i<info.numSourceVerts ? i : int(info.mirroredVerts[i-info.numSourceVerts]); };
		for (int i=0;i+2<info.numIndexes;i+=3) {
			const int a=original(info.indexes[i]), b=original(info.indexes[i+1]), c=original(info.indexes[i+2]);
			if (skip[a] || skip[b] || skip[c]) continue;
			g.indices.Append(a); g.indices.Append(b); g.indices.Append(c);
		}
		if (!g.indices.Num()) { snapshot.DeleteSurfaceWithId(slot); return false; }
		s.geometry=g.Build(true,false);
	}
	s.shader=surface;
	snapshot.bounds=s.geometry->bounds;
	return true;
}

// Work on posed triangles only. A complete AF stays intact until the last
// strand tears. Parent and child meshes receive the same rigid transform.
void idRenderModelMD5::PoseHangingParts( idRenderModelStatic &snapshot, const renderEntity_t &ent, tissueMotion_t *motion, int now ) const {
	const int slot=meshes.Num()+WOUND_TYPE_COUNT+LIMB_CORDS;
	const int bones=meshes.Num()+WOUND_TYPE_COUNT+LIMB_SHAFTS;
	snapshot.DeleteSurfaceWithId(slot);
	snapshot.DeleteSurfaceWithId(bones);
	const int state=int(ent.shaderParms[SHADERPARM_MD5_CORPSE_PARTS]);
	if ( !state && !ent.hangingParts ) return;
	const idVec3 down(-ent.axis[0].z,-ent.axis[1].z,-ent.axis[2].z);
	cutGeometry_t cords, shafts;
	// Each cut is two coincident patches with opposite winding. Use one
	// closed shaft, fitted to the larger ring, on each *visible* severed end.
	if ( state && !(ent.burnedParts & MODEL_BURN_TORSO) && !ent.customShader ) {
		const int limbs[]={2,4,8,16,1<<16,1<<17,1<<18,1<<19};
		for ( int bit:limbs ) {
			if ( !((state<0?-state:state)&bit) || (ent.hangingParts&bit) ||
			     (ent.sealedStumps&bit) || (ent.burnedParts&bit) ) continue;
			const srfTriangles_t *cap=NULL;
			float extent=0;
			bool piece=false;
			for ( int j=0;j<snapshot.NumBaseSurfaces();j++ ) {
				const modelSurface_t &s=snapshot.surfaces[j];
				if ( s.id<0 || s.id>=meshes.Num() || !s.geometry ) continue;
				const idMD5Mesh &m=meshes[s.id];
				if ( m.corpsePart!=bit || m.woundCap==idMD5Mesh::NO_CAP ) continue;
				const float r=s.geometry->bounds.GetRadius(s.geometry->bounds.GetCenter());
				if ( r<=extent || r>15.f ) continue;
				extent=r; cap=s.geometry; piece=m.woundCap==idMD5Mesh::PIECE_CAP;
			}
			if ( !cap || extent<1.6f || cap->numIndexes<3 ) continue;
			idVec3 normal=vec3_origin;
			for ( int j=0;j+2<cap->numIndexes;j+=3 ) {
				const idVec3 &p=cap->verts[cap->indexes[j]].xyz;
				normal+=(cap->verts[cap->indexes[j+1]].xyz-p).Cross(cap->verts[cap->indexes[j+2]].xyz-p);
			}
			if ( normal.Normalize()<.01f ) continue;
			const bool left=bit==2 || bit==8 || bit==(1<<16) || bit==(1<<18);
			const bool leg=bit==8 || bit==16 || bit>=(1<<18);
			const int joint=GetJointHandle(leg?(left?"Lloleg":"Rloleg"):(left?"Lloarm":"Rloarm"));
			const idVec3 pivot=cap->bounds.GetCenter();
			if ( joint<0 || joint>=ent.numJoints ) continue;
			idVec3 out=ent.joints[joint].ToVec3()-pivot;
			if ( bit>=(1<<16) ) {
				const int upper=GetJointHandle(leg?(left?"Lupleg":"Rupleg"):(left?"Luparm":"Ruparm"));
				if ( upper>=0 && upper<ent.numJoints ) out=pivot-ent.joints[upper].ToVec3();
			}
			if ( (out*normal<0)!=piece ) normal=-normal;
			idVec3 a,b; normal.NormalVectors(a,b);
			const float r=idMath::ClampFloat(.42f,1.18f,extent*(leg?.16f:.135f));
			const float offset=left?1.f:-1.f;
			const idVec3 root=pivot+b*(offset*r*.38f);
			const idVec3 tip=root+normal*(r*(leg?3.5f:2.7f))+a*(offset*r*.43f);
			BrokenShaft(shafts,root-normal*(r*2.7f),tip,r,left?2.36f:.37f);
			if ( extent>3.25f ) BrokenShaft(shafts,root-normal*r*1.9f-b*r*.62f,tip-normal*r*1.23f-b*r*1.11f,r*.44f,2.77f);
		}
	}
	for ( int bit=1;bit<=(1<<19);bit<<=1 ) {
		if ( !(ent.hangingParts&bit) ) continue;
		idBounds cap, limb; cap.Clear(); limb.Clear();
		for ( int j=0;j<snapshot.NumBaseSurfaces();++j ) {
			const modelSurface_t &s=snapshot.surfaces[j];
			if ( s.id<0 || s.id>=meshes.Num() || !s.geometry ) continue;
			const idMD5Mesh &m=meshes[s.id];
			if ( m.corpsePart!=bit ) continue;
			if ( m.woundCap==idMD5Mesh::BODY_CAP ) cap.AddBounds(s.geometry->bounds);
			if ( m.woundCap==idMD5Mesh::NO_CAP ) limb.AddBounds(s.geometry->bounds);
		}
		if ( cap.IsCleared() || limb.IsCleared() ) continue;
		const idVec3 pivot=cap.GetCenter();
		idVec3 longAxis=limb.GetCenter()-pivot;
		if ( longAxis.Normalize()<.01f ) continue;
		const float size=idMath::ClampFloat(.76f,1.58f,cap.GetRadius(pivot)*.18f);
		// Track the actual socket in world space. An abrupt turn or a
		// falling ragdoll tugs the hanging portion behind the parent, with
		// no rigid bodies, time-based cache invalidations or extra thinkers.
		idVec3 lag=vec3_origin;
		if ( motion && now>0 ) {
			const int index=bit==1?0:bit==2?1:bit==4?2:bit==8?3:bit==16?4:bit==65536?5:bit==131072?6:bit==262144?7:8;
			lag=FollowFold(motion[index],ent.origin+pivot*ent.axis,now,4.2f,bit>=65536?6.5f:8.f)*ent.axis.Transpose();
		}
		// Distal parts twist a little when pulled sideways. Never generate a
		// constant idle oscillation on a sleeping corpse.
		const idVec3 tangential=lag-longAxis*(lag*longAxis);
		idVec3 swingDown=down+tangential*.31f;
		if ( swingDown.Normalize()<.05f ) swingDown=down;
		idVec3 axis=longAxis.Cross(swingDown);
		const float hanging=axis.Normalize();
		if ( hanging<.001f ) axis.Set(1,0,0);
		const bool neck=bit==1;
		// A slack neck pivots across the remaining tissue. Use the local
		// gravity vector rather than pitching forward in world coordinates.
		const float torsion=idMath::ClampFloat(-12.f,12.f,tangential*axis*(bit>=65536?3.5f:2.f));
		const idMat3 lean=idRotation(vec3_origin,longAxis,torsion).ToMat3()*
			idRotation(vec3_origin,axis,neck?-(32.f+23.f*hanging):-((bit>=65536?44.f:31.f)*hanging)).ToMat3();
		const idVec3 gap=neck ? (longAxis*2.7f+down*2.35f+axis*1.35f)*size : (longAxis*3.35f+down*2.12f)*size+lag*.62f;
		for ( int j=0;j<snapshot.NumBaseSurfaces();++j ) {
			modelSurface_t &s=snapshot.surfaces[j];
			if ( s.id<0 || s.id>=meshes.Num() || !s.geometry ) continue;
			const idMD5Mesh &m=meshes[s.id];
			if ( m.corpseParent!=bit && !(m.corpsePart==bit && m.woundCap!=idMD5Mesh::BODY_CAP) ) continue;
			srfTriangles_t &tri=*s.geometry;
			for ( int k=0;k<tri.numVerts;++k ) {
				idDrawVert &v=tri.verts[k];
				v.xyz=pivot+gap+(v.xyz-pivot)*lean;
				if ( tri.tangentsCalculated ) { v.normal*=lean; v.tangents[0]*=lean; v.tangents[1]*=lean; }
			}
			tri.facePlanesCalculated=false;
			R_BoundTriSurf(&tri);
			snapshot.bounds.AddBounds(tri.bounds);
		}
		idVec3 a,b; longAxis.NormalVectors(a,b);
		if ( !neck && !(ent.burnedParts&bit) ) {
			const float r=size*(bit==8 || bit==16 ? .89f : .65f);
			const idVec3 start=pivot-b*(.35f*size);
			BrokenShaft(shafts,start-longAxis*(2.f*size),start+gap*.56f+a*(.23f*size),r,.63f*bit);
			BrokenShaft(shafts,start+gap+longAxis*(1.9f*size),start+gap*.79f-a*(.36f*size),r*.84f,.47f*bit);
		}
		for ( int j=-1;j<=1;++j ) {
			const idVec3 anchor=pivot+a*(j*1.21f*size)+b*(j==0?.58f:-.36f);
			idVec3 line[5];
			for ( int k=0;k<5;++k ) {
				const float f=.25f*k;
				const idVec3 tail=pivot+gap+(anchor-pivot+longAxis*(2.1f*size))*lean;
				line[k]=(anchor-longAxis*(2.1f*size))*(1-f)+tail*f+
				        (down*(2.5f+j*.72f)+lag*.61f)*(f*(1-f));
			}
			TissueCord(cords,line,5,size*(j==0?.62f:.32f),5);
		}
	}
	if ( shafts.indices.Num() ) {
		modelSurface_t s={};
		s.id=bones; s.shader=declManager->FindMaterial("models/reprisal/trace/bone");
		s.geometry=shafts.Build(true,false);
		idRenderModelOverlay::RemoveOverlaySurfacesFromModel(&snapshot);
		snapshot.AddSurface(s);
		snapshot.bounds.AddBounds(s.geometry->bounds);
	}
	if ( cords.indices.Num() ) {
		modelSurface_t s={};
		s.id=slot; s.shader=declManager->FindMaterial("models/reprisal/gore/darkblood");
		s.geometry=cords.Build(true,false);
		idRenderModelOverlay::RemoveOverlaySurfacesFromModel(&snapshot);
		snapshot.AddSurface(s);
	}
}

// Join the living hinge to a tooth-bearing arch. Its swing decays into
// a gravity-biased resting pose. The two ribbons are part of the lining.
static void ArticulateJaw(const md5TorsoCut_t &cut,const idVec3 &gravity,const idVec3 &lag,float age,cutGeometry_t &skin,cutGeometry_t &bone) {
	idVec3 down=gravity*.72f-cut.up*.57f;
	if (down.Normalize()<.01f) down=-cut.up;
	const float amp=idMath::Exp(-1.85f*age);
	const float pitch=amp*idMath::Sin(age*12.1f+.34f), sway=amp*idMath::Sin(age*9.1f);
	// Lag is measured at the chin in world space. One attached edge carries
	// more of the load and the opposite corner moves a little farther.
	const float spread=idMath::ClampFloat(-.42f,.42f,lag*cut.side*.22f);
	idVec3 swing=down+cut.normal*(.55f*pitch)+cut.side*(.4f*sway)+lag*.29f;
	swing.Normalize();
	const float drop=2.65f+1.23f*Min(1.f,age*8.f)+.34f*pitch;
	const idVec3 root=cut.center-cut.normal*.8f;
	idVec3 arch[11];
	for (int i=0;i<11;++i) {
		const float t=(i-5)*.2f;
		arch[i]=root+cut.side*(t*2.52f)+swing*(drop+t*(.74f+spread))+cut.normal*(1.46f-t*t*2.4f)+lag*(.06f*(1.f+t));
		if (i>=2 && i<=8 && i!=4) {
			idVec3 tooth[2]={arch[i],arch[i]+cut.up*(.57f+.13f*(i%3))+cut.normal*.12f};
			TissueCord(bone,tooth,2,.19f,5);
		}
	}
	TissueCord(bone,arch,11,.42f,7);
	for (int side=0;side<2;++side) {
		const float d=side ? 1.f:-1.f;
		idVec3 p[4]={root+cut.side*(d*2.94f)+cut.up*.85f,root+cut.side*(d*2.72f)+swing*1.35f,
		             arch[side?10:0]+cut.up*.62f,arch[side?10:0]};
		TissueCord(skin,p,4,side?.22f:.46f,5);
		TissueCord(bone,p+2,2,.33f,5);
	}
	for (int i=0;i<11;++i) arch[i]-=cut.up*.29f+cut.normal*.12f;
	TissueCord(skin,arch,11,.47f,6);
}

static void ExposeShaft(const md5TorsoCut_t &cut,bool full,cutGeometry_t &out) {
	// Paired, offset shafts disappear back into the wound at both ends.
	const int count=full?2:1;
	for (int j=0;j<count;++j) {
		idVec3 path[6];
		for (int i=0;i<6;++i) {
			const float t=(i-2.5f)*.4f;
			path[i]=cut.center+cut.up*(cut.height*1.05f*t)+cut.side*((j?.54f:-.34f)+t*.28f)+
			        cut.normal*(-.45f-(j?.16f:0.f)-.58f*t*t);
		}
		if(full) {
			// Offset the broken ends instead of drawing a single intact shaft.
			path[2]+=cut.normal*.51f-cut.side*.22f;
			path[3]-=cut.normal*.28f-cut.side*.19f;
			TissueCord(out,path,3,j?.31f:.5f,7);
			TissueCord(out,path+3,3,j?.28f:.46f,7);
			idVec3 splinter[]={path[3],path[3]-cut.up*.4f+cut.side*.23f,path[3]-cut.up*.68f+cut.normal*.48f};
			TissueCord(out,splinter,3,.12f,4);
		} else TissueCord(out,path,6,.29f,7);
		if (full && !j) {
			idVec3 spur[3]={path[2],path[2]+cut.normal*.48f,path[3]+cut.normal*.82f-cut.side*.36f};
			TissueCord(out,spur,3,.18f,5);
		}
	}
}

void idRenderModelMD5::UpdateTorsoWounds( idRenderModelStatic &snapshot, const renderEntity_t &ent, tissueMotion_t *motion, int now ) const {
	const int firstLining = meshes.Num() + WOUND_TYPE_COUNT;
	for ( int i = 0; i < TORSO_LINING_SURFACES; ++i ) snapshot.DeleteSurfaceWithId( firstLining+i );
	snapshot.DeleteSurfaceWithId(firstLining+TORSO_FOLDS);
	cutGeometry_t folds;
	// Cranial wounds share the closed curved tissue algorithm. Only the two
	// joint-local sites are saved. Sleeping poses reuse the wound snapshot.
	for ( int k=0; k<2; ++k ) {
		const renderSkullCut_t &s=ent.skull[k];
		if ( s.stage<1 || s.stage>9 || s.joint<0 || s.joint>=ent.numJoints || !ent.joints ||
		     (ent.burnedParts&(MODEL_BURN_INTEGRATED_HEAD|MODEL_BURN_SEPARATE_HEAD)) ||
		     (int(ent.shaderParms[SHADERPARM_MD5_CORPSE_PARTS]) & s.part) ) continue;
		const idJointMat &joint=ent.joints[s.joint];
		md5TorsoCut_t cut;
		cut.center=joint.ToVec3()+joint*s.point;
		cut.normal=joint*s.normal;
		if ( cut.normal.Normalize()<.9f ) continue;
		cut.normal.NormalVectors(cut.side,cut.up);
		const bool shaft=s.stage==8 || ((s.stage==2 || s.stage==3) && s.part && s.part!=1 && s.part!=32);
		if ( shaft || s.stage==4 ) {
			idVec3 up=joint*s.lengthAxis;
			up-=cut.normal*(up*cut.normal);
			if ( up.Normalize()>.2f ) {cut.up=up; cut.side=cut.normal.Cross(up);}
		}
		if ( s.stage==9 ) {
			// A ragged cap follows the animated neck even after the ragdoll rolls over.
			cutGeometry_t cap;
			const int count=14;
			cap.Reserve(2*(count+1)+1,9*count);
			for ( int i=0;i<=count;++i ) {
				float sn,cs;
				idMath::SinCos(idMath::TWO_PI*i/count,sn,cs);
				const float f=.5f+.5f*idMath::Sin(3.1f*(i%count)+.83f);
				for ( int ring=0;ring<2;ring++ ) {
					idDrawVert v; v.Clear();
					v.xyz=cut.center+(cut.side*cs+cut.up*sn)*((ring?2.45f:2.f)+.56f*f)+cut.normal*(ring?.15f+1.5f*f:-2.2f);
					v.st.Set(.5f+.41f*cs,.5f+.41f*sn+.08f*ring);
					memset(v.color,255,sizeof(v.color)); cap.vertices.Append(v);
				}
			}
			const int pole=cap.vertices.Num();
			idDrawVert tip; tip.Clear(); tip.xyz=cut.center; tip.st.Set(.5f,.5f); memset(tip.color,255,sizeof(tip.color));
			cap.vertices.Append(tip);
			for ( int i=0;i<2*count;i+=2 ) {
				const int face[]={i,i+2,i+1,i+1,i+2,i+3,i+1,i+3,pole};
				for ( int j:face ) cap.indices.Append(j);
			}
			modelSurface_t end;
			end.id=firstLining+6+k;
			end.shader=declManager->FindMaterial("models/reprisal/gore/darkblood");
			end.geometry=cap.Build(true,false);
			snapshot.AddSurface(end);
			continue;
		}
		cut.radius=.63f+Min(3,s.stage)*.73f;
		cut.height=cut.radius*.93f;
		cut.depth=s.stage==1 ? .23f : (s.stage==2 ? .77f : 1.53f);
		cut.reach=1.1f;
		if ( s.stage>=4 ) {
			// Jaw, cranial plate, large jaw, eye socket and exposed limb.
			static const float extent[][3]={{4.45f,3.05f,4.52f},{3.47f,3.29f,2.86f},{10.4f,7.9f,7.25f},{5.08f,4.6f,4.1f},{2.35f,3.13f,1.94f}};
			const float *size=extent[s.stage-4];
			cut.radius=size[0]; cut.height=size[1]; cut.depth=size[2];
			cut.reach=s.stage==6?3.5f:1.75f;
		}
		cut.rearReach=cut.depth+1.12f;
		cut.curvedProfile=true;
		cut.maxCurveEdgeSquared=Max(.105f,cut.radius*cut.radius*.018f);
		cut.SetPlanes();
		chestLining_t lining(false);
		const int count=snapshot.NumBaseSurfaces();
		for ( int i=0;i<count;++i ) {
			modelSurface_t &face=snapshot.surfaces[i];
			if ( face.id<0 || face.id>=meshes.Num() || !face.geometry || !face.shader || !face.shader->IsDrawn() ||
			     (!face.shader->AllowOverlays() && !(s.stage==7 && idStr::FindText(face.shader->GetName(),"eye",false)>=0)) ) continue;
			CarveChestSurface(face,cut,&lining);
		}
		if ( !lining.tissue.indices.Num() ) continue;
		for ( int i=snapshot.NumBaseSurfaces()-1;i>=0;--i ) {
			modelSurface_t &mark=snapshot.surfaces[i];
			if ( mark.id>=meshes.Num() && mark.id<firstLining && mark.geometry &&
			     CarveChestSurface(mark,cut,NULL) && !mark.geometry->numIndexes ) snapshot.DeleteSurfaceWithId(mark.id);
		}
		idRenderModelOverlay::RemoveOverlaySurfacesFromModel(&snapshot);
		modelSurface_t skull;
		skull.id=firstLining+6+k;
		skull.shader=declManager->FindMaterial(va("models/reprisal/trace/fracture%d",Min(2,s.stage-1)));
		cutGeometry_t bones;
		const bool details=cvarSystem->GetCVarBool("g_goreExtras");
		if ( details && s.stage==4 ) {
			const idVec3 gravity=idVec3(0,0,-1)*ent.axis.Transpose();
			const idVec3 at=ent.origin+(cut.center+cut.normal*2.8f-cut.up*2.2f)*ent.axis;
			const idVec3 lag=motion?FollowFold(motion[2+k],at,now,3.8f)*ent.axis.Transpose():vec3_origin;
			ArticulateJaw(cut,gravity,lag,idMath::ClampFloat(0.f,3.f,(now-s.opened)*.001f),lining.tissue,bones);
		}
		if ( details && shaft ) {
			// A small ivory sliver appears before the full-length shaft and fractures.
			if ( s.stage==2 ) {
				const idVec3 p=cut.center-cut.normal*.42f;
				idVec3 line[]={p-cut.up*(cut.height*.63f)-cut.normal*.45f,
				                     p+cut.side*.07f,p+cut.up*(cut.height*.52f)-cut.normal*.39f};
				TissueCord(bones,line,3,.18f,5);
			} else ExposeShaft(cut,s.stage==8,bones);
		}
		skull.geometry=lining.tissue.Build(false,false);
		snapshot.AddSurface(skull);
		const bool plate=(s.part==1 || s.part==32) && (s.stage==2 || s.stage==3 || s.stage==5);
		if ( (shaft || plate || s.stage>=3) && s.stage!=7 && details ) {
			if ( plate ) CranialPlate(cut,lining.tissue,bones,s.stage);
			if ( s.stage>=3 ) FitFracture(cut,lining.tissue,s.stage==4 || s.stage==6,bones);
			if ( bones.indices.Num() ) {
				modelSurface_t chips;
				chips.id=firstLining+8+k;
				chips.shader=declManager->FindMaterial("models/reprisal/trace/bone");
				chips.geometry=bones.Build(true,false);
				snapshot.AddSurface(chips);
			}
		}
	}
	if ( !ent.HasTorsoWound() ) return;

	idList<int> skins;
	for ( int i = 0; i < snapshot.NumBaseSurfaces(); ++i ) {
		if ( ChestSkin( snapshot.surfaces[i], ent ) ) skins.Append( i );
	}
	// Measure both anchors, fronts and back walls on the original posed skin.
	// Retessellating the first opening must never move the second opening.
	const renderTorsoWound_t *wounds[] = { &ent.chestWound, &ent.bellyWound };
	int plasmaBits[] = { MODEL_BURN_CHEST, MODEL_BURN_BELLY };
	renderTorsoWound_t front, back;
	if ( ent.chestWound.sides == TORSO_BOTH && (ent.chestWound.frontStage || ent.chestWound.backStage) ) {
		// On the imp the second slot is free. Measure both faces before cutting
		// either one, so a light rear hit cannot deepen the entrance on the front.
		front = back = ent.chestWound;
		front.sides = TORSO_FRONT;
		back.sides = TORSO_BACK;
		wounds[0] = &front;
		wounds[1] = &back;
		plasmaBits[1] = MODEL_BURN_CHEST;
	}
	md5TorsoCut_t cuts[2];
	bool prepared[2], opened[2] = {};
	for ( int i = 0; i < 2; ++i ) {
		const bool plasma = wounds[i]->charred && (ent.plasmaBurns & plasmaBits[i]);
		prepared[i] = PrepareTorsoCut( snapshot, ent, *wounds[i], skins, plasma, cuts[i] );
	}
	for ( int i = 0; i < 2; ++i ) {
		if ( !prepared[i] ) continue;
		const renderTorsoWound_t &wound = *wounds[i];
		const md5TorsoCut_t &cut = cuts[i];
		// An additional cut still needs the silhouette edges from the first.
		const bool volumeOnly = idScopedPelletTrace::Measuring( ent ) && ( i == 1 || !prepared[1] );
		chestLining_t lining( wound.charred && (ent.plasmaBurns & plasmaBits[i]) );
		for ( int j = 0; j < skins.Num(); ++j ) {
			modelSurface_t &skin = snapshot.surfaces[skins[j]];
			if ( !cut.through ) LineInnerSkin( skin, cut, lining.tissue );
			if ( CarveChestSurface( skin, cut, &lining, volumeOnly ) ) opened[i] = true;
		}
		if ( !opened[i] ) continue;
		idRenderModelOverlay::RemoveOverlaySurfacesFromModel( &snapshot );
		if ( lining.tissue.indices.Num() ) {
			modelSurface_t tissue;
			tissue.id = firstLining + 2*i;
			// Keep the retail cut's dark red core anchored to the centre as the
			// opening grows. Stage controls the geometry, independently on each side.
			tissue.shader = declManager->FindMaterial( wound.charred ? "models/reprisal/scorch/charred_tissue" :
				wound.fullTorso ? "models/reprisal/gore/darkblood" : "models/remake/gore/cut_blood" );
			tissue.geometry = lining.tissue.Build( !cut.curvedProfile, false, volumeOnly );
			snapshot.AddSurface( tissue );
			const bool belly=i==1 && wounds[i]==&ent.bellyWound;
			if ( !volumeOnly && !cut.through && !wound.charred && cvarSystem->GetCVarBool("g_goreExtras") && wound.fullTorso &&
			     (wound.sides&TORSO_FRONT) && (!cut.impStage || cut.impStage==3) )
				FitViscera(cut,lining.tissue,belly,idVec3(-ent.axis[0].z,-ent.axis[1].z,-ent.axis[2].z),folds,ent,motion[belly?1:0],now);
			const bool scorched=!i && wound.charred && (ent.burnedParts&MODEL_BURN_SKELETON);
			const bool broken=!wound.charred && (cut.impStage>=2 || (!cut.impStage && wound.fullTorso && !i && wound.sides));
			if ( !volumeOnly && !cut.through && (scorched || broken) && cvarSystem->GetCVarBool("g_goreExtras") ) {
				cutGeometry_t ribs;
				FitRibArcs(cut,lining.tissue,false,ribs);
				if ( cut.backDistance>0 ) FitRibArcs(cut,lining.tissue,true,ribs);
				if ( ribs.indices.Num() ) {
					modelSurface_t arcs;
					arcs.id=firstLining+4+i;
					arcs.shader=declManager->FindMaterial(scorched ? "models/reprisal/trace/ash_bone" : "models/reprisal/trace/bone");
					arcs.geometry=ribs.Build(true,false);
					snapshot.AddSurface(arcs);
				}
			}
		}
		if ( lining.soot.indices.Num() ) {
			modelSurface_t soot;
			soot.id = firstLining + 2*i + 1;
			const bool imp = !bloodModelName.IcmpPath("models/md5/monsters/imp/imp.md5mesh");
			soot.shader = declManager->FindMaterial( imp ? "models/reprisal/scorch/imp_ember" : "models/reprisal/scorch/plasma_tissue" );
			soot.geometry = lining.soot.Build( false, false );
			snapshot.AddSurface( soot );
		}
	}
	if ( folds.indices.Num() ) {
		modelSurface_t organs={};
		organs.id=firstLining+TORSO_FOLDS;
		organs.shader=declManager->FindMaterial("models/reprisal/gore/torn_muscle");
		organs.geometry=folds.Build(true,false);
		snapshot.AddSurface(organs);
		snapshot.bounds.AddBounds(organs.geometry->bounds);
	}
	// Clip projected impact marks after both cuts so deleting an empty mark
	// cannot move a skin surface between passes.
	for ( int i = snapshot.NumBaseSurfaces()-1; i >= 0; --i ) {
		modelSurface_t &mark = snapshot.surfaces[i];
		if ( mark.id < meshes.Num() || mark.id >= firstLining || !mark.geometry ) continue;
		for ( int j = 0; j < 2; ++j ) {
			if ( opened[j] && CarveChestSurface( mark, cuts[j], NULL ) && !mark.geometry->numIndexes ) {
				snapshot.DeleteSurfaceWithId( mark.id );
				break;
			}
		}
	}
}

// Only the inward pass uses the ambient material. It borrows the posed skin
// buffers, so sealing the back of a burned part does not skin its vertices again.
void idRenderModelMD5::UpdateBurnInteriors( idRenderModelStatic &snapshot, const renderEntity_t &ent ) const {
	const int first = meshes.Num() + WOUND_TYPE_COUNT + BURN_LININGS;
	for ( int i = snapshot.NumBaseSurfaces() - 1; i >= 0; --i ) {
		const int id = snapshot.Surface(i)->id;
		if ( id >= first ) snapshot.DeleteSurfaceWithId( id );
	}
	if ( !ent.burnedParts ) return;
	idRenderModelOverlay::RemoveOverlaySurfacesFromModel( &snapshot );
	const idMaterial *inside = declManager->FindMaterial( "models/reprisal/scorch/charred_inside" );
	const int count = snapshot.NumBaseSurfaces();
	for ( int i = 0; i < count; ++i ) {
		const modelSurface_t &s = *snapshot.Surface( i );
		if ( s.id < 0 || s.id >= meshes.Num() || !s.geometry || !s.geometry->numIndexes ) continue;
		const idMaterial *surfaceMaterial = R_RemapShaderBySkin( s.shader, ent.customSkin, ent.customShader );
		if ( !surfaceMaterial || !surfaceMaterial->IsDrawn() || surfaceMaterial->Coverage() == MC_TRANSLUCENT ) continue;
		const idMD5Mesh &mesh = meshes[s.id];
		if ( !(ent.burnedParts & mesh.burnPart) ) continue;
		const bool head = mesh.burnPart == MODEL_BURN_INTEGRATED_HEAD;
		if ( head && !mesh.burnHeadIndexes.Num() ) continue;
		srfTriangles_t *tri = R_AllocStaticTriSurf();
		tri->numVerts = s.geometry->numVerts;
		tri->bounds = s.geometry->bounds;
		R_ReferenceStaticTriSurfVerts( tri, s.geometry );
		if ( head ) {
			tri->indexes = const_cast<glIndex_t *>( mesh.burnHeadIndexes.Ptr() );
			tri->referencedIndexes = true;
			tri->numIndexes = mesh.burnHeadIndexes.Num();
		} else {
			R_ReferenceStaticTriSurfIndexes( tri, s.geometry );
			tri->numIndexes = s.geometry->numIndexes;
		}
		modelSurface_t backing;
		backing.id = first + s.id;
		backing.shader = inside;
		backing.geometry = tri;
		snapshot.AddSurface( backing );
		if ( ent.plasmaBurns & mesh.burnPart ) {
			// Share the already posed buffers with the inward seal and the skin.
			modelSurface_t soot;
			soot.id = backing.id + meshes.Num();
			soot.shader = declManager->FindMaterial( "models/reprisal/scorch/plasma_tissue" );
			soot.geometry = R_AllocStaticTriSurf();
			soot.geometry->numVerts = tri->numVerts;
			soot.geometry->numIndexes = tri->numIndexes;
			soot.geometry->bounds = tri->bounds;
			R_ReferenceStaticTriSurfVerts( soot.geometry, tri );
			R_ReferenceStaticTriSurfIndexes( soot.geometry, tri );
			snapshot.AddSurface( soot );
		}
	}
}

// Bake both sides at model load. A heated arm, leg or head then uses the
// ordinary skinning pass and the original index/shadow topology. Actors
// sharing the model also share these immutable weights.
void idRenderModelMD5::BuildBurnShapes( const idJointMat *bind ) {
	const bool separateHead = name.Find( "/heads/", false ) >= 0 || name.Find( "/zheads/", false ) >= 0;
	idList<idList<idVec3> > positions;
	idList<idList<bool> > affected;
	idList<idList<bool> > fixedRim;
	positions.SetNum( meshes.Num() );
	affected.SetNum( meshes.Num() );
	fixedRim.SetNum( meshes.Num() );
	idList<int> regions;
	regions.SetNum( meshes.Num() );
	int pendingRegions = 0;
	for ( int i = 0; i < meshes.Num(); ++i ) {
		idMD5Mesh &m = meshes[i];
		regions[i] = 0;
		if ( m.woundCap != idMD5Mesh::NO_CAP || m.corpsePart == 0 )
			m.burnMaterial = declManager->FindMaterial( "models/reprisal/scorch/charred_skin" );
		if ( m.woundCap != idMD5Mesh::NO_CAP ) continue;
		if ( !m.texCoords.Num() ) continue;
		const int part = separateHead ? MODEL_BURN_SEPARATE_HEAD :
		                 m.corpsePart == 0 ? MODEL_BURN_INTEGRATED_HEAD : m.corpsePart;
		if ( part <= 0 ) continue;
		affected[i].SetNum( m.texCoords.Num() );
		int count = 0, index = 0;
		for ( int v = 0; v < m.texCoords.Num(); ++v ) {
			int strongest = index;
			do {
				if ( m.scaledWeights[index].w > m.scaledWeights[strongest].w ) strongest = index;
				++index;
			} while ( !m.weightIndex[2*index-1] );
			bool selected = part != MODEL_BURN_INTEGRATED_HEAD;
			if ( !selected ) {
				const int joint = m.weightIndex[2*strongest] / sizeof(idJointMat);
				for ( const idMD5Joint *j = &joints[joint]; j && !selected; j = j->parent )
					selected = j->name.Find("head",false) >= 0 || j->name.Find("jaw",false) >= 0 ||
					           j->name.Find("skull",false) >= 0 || j->name.Find("neck",false) >= 0;
			}
			affected[i][v] = selected;
			if ( selected ) ++count;
		}
		if ( !count ) continue;
		// A detachable head or limb can meet the torso at an open mesh edge.
		// Keep every UV copy of that edge in its original skinned position.
		const deformInfo_t &shape = *m.deformInfo;
		if ( part == MODEL_BURN_INTEGRATED_HEAD ) {
			m.burnHeadFaces.SetNum( shape.numIndexes / 3 );
			for ( int k = 0; k < shape.numIndexes; k += 3 ) {
				bool touchesHead = false;
				for ( int j = 0; j < 3; ++j ) {
					const int index = shape.indexes[k+j];
					const int src = index < m.texCoords.Num() ? index : shape.mirroredVerts[index - m.texCoords.Num()];
					touchesHead |= affected[i][src];
				}
				m.burnHeadFaces[k/3] = touchesHead;
				if ( touchesHead ) for ( int j = 0; j < 3; ++j ) m.burnHeadIndexes.Append( shape.indexes[k+j] );
			}
		}
		idList<bool> open;
		open.SetNum( shape.numOutputVerts );
		memset( open.Ptr(), 0, open.Num() * sizeof(bool) );
		for ( int e = 0; e < shape.numSilEdges; ++e ) {
			const silEdge_t &edge = shape.silEdges[e];
			if ( edge.p2 == shape.numIndexes / 3 ) open[edge.v1] = open[edge.v2] = true;
		}
		fixedRim[i].SetNum( m.texCoords.Num() );
		memset( fixedRim[i].Ptr(), 0, fixedRim[i].Num() * sizeof(bool) );
		for ( int k = 0; k < shape.numIndexes; ++k ) {
			if ( !open[shape.silIndexes[k]] ) continue;
			const int index = shape.indexes[k];
			const int original = index < m.texCoords.Num() ? index : shape.mirroredVerts[index - m.texCoords.Num()];
			fixedRim[i][original] = true;
		}
		regions[i] = part;
		pendingRegions |= part;
		m.burnMaterial = declManager->FindMaterial( "models/reprisal/scorch/charred_skin" );
		idDrawVert *rest = static_cast<idDrawVert *>( Mem_Alloc16( m.texCoords.Num() * sizeof(idDrawVert) ) );
		m.TransformVerts( rest, bind, m.scaledWeights );
		positions[i].SetNum( m.texCoords.Num() );
		for ( int v = 0; v < m.texCoords.Num(); ++v ) positions[i][v] = rest[v].xyz;
		Mem_Free16( rest );
	}

	// Include every region on this rig, including forearms and lower legs with higher part bits.
	for ( ; pendingRegions; pendingRegions &= pendingRegions - 1 ) {
		const int part = pendingRegions & -pendingRegions;
		idBounds bounds, collar;
		bounds.Clear();
		collar.Clear();
		for ( int i = 0; i < meshes.Num(); ++i ) {
			idMD5Mesh &m = meshes[i];
			if ( m.corpsePart == part && m.woundCap != idMD5Mesh::NO_CAP ) collar.AddBounds( m.CalcBounds(bind) );
			if ( regions[i] != part ) continue;
			for ( int v = 0; v < positions[i].Num(); ++v )
				if ( affected[i][v] ) bounds.AddPoint( positions[i][v] );
		}
		if ( bounds.IsCleared() ) continue;
		const idVec3 span = bounds[1] - bounds[0];
		const bool head = part == 1 || part == 32 || part == MODEL_BURN_SEPARATE_HEAD || part == MODEL_BURN_INTEGRATED_HEAD;
		const int along = head ? 2 : (span.x > span.y && span.x > span.z ? 0 : span.y > span.z ? 1 : 2);
		const int across = along == 0 ? 1 : 0;
		const float length = Max( 1.0f, span[along] );
		const int bands = 8;
		float low[bands], high[bands];
		for ( int b = 0; b < bands; ++b ) { low[b] = idMath::INFINITY; high[b] = -idMath::INFINITY; }
		for ( int i = 0; i < meshes.Num(); ++i ) {
			if ( regions[i] != part ) continue;
			for ( int v = 0; v < positions[i].Num(); ++v ) {
				if ( !affected[i][v] ) continue;
				const idVec3 &p = positions[i][v];
				const int b = idMath::ClampInt( 0, bands-1, int((p[along]-bounds[0][along])*bands/length) );
				low[b] = Min( low[b], p[across] );
				high[b] = Max( high[b], p[across] );
			}
		}
		for ( int b = 0; b < bands; ++b ) {
			if ( low[b] <= high[b] ) continue;
			int nearestBand = 0;
			for ( int n = 0; n < bands; ++n ) if ( low[n] <= high[n] && (low[nearestBand] > high[nearestBand] || abs(n-b) < abs(nearestBand-b)) ) nearestBand = n;
			low[b] = low[nearestBand]; high[b] = high[nearestBand];
		}
		for ( int i = 0; i < meshes.Num(); ++i ) {
			idMD5Mesh &m = meshes[i];
			if ( regions[i] != part ) continue;
			m.burnAcross = across;
			for ( int side = 0; side < 2; ++side ) {
				idVec4 *weights = static_cast<idVec4 *>( Mem_Alloc16( m.numWeights * sizeof(idVec4) ) );
				m.burnWeights[side] = weights;
				memcpy( weights, m.scaledWeights, m.numWeights * sizeof(idVec4) );
				int idx = 0;
				for ( int v = 0; v < positions[i].Num(); ++v ) {
					const idVec3 &p = positions[i][v];
					const float where = idMath::ClampFloat( 0.0f, bands-1.0f, (p[along]-bounds[0][along])*bands/length - 0.5f );
					const int b = int(where), next = Min( b+1, bands-1 );
					const float *edge = side ? low : high;
					const float farSide = edge[b] + (where-b) * (edge[next]-edge[b]);
					// Keep the socket attached and taper into half thickness beyond its rim.
					float taper = affected[i][v] && !fixedRim[i][v] ? 1.0f : 0.0f;
					if ( !collar.IsCleared() ) {
						const float outside = Max( collar[0][along]-p[along], p[along]-collar[1][along] );
						taper *= idMath::ClampFloat( 0.0f, 1.0f, outside / Max( 1.0f, 0.07f*length ) );
					} else if ( head ) {
						taper *= idMath::ClampFloat( 0.0f, 1.0f, (p[along]-bounds[0][along]) / (0.17f*length) );
					}
					idVec3 delta = vec3_zero;
					delta[across] = (farSide-p[across]) * (0.5f*taper);
					do {
						const int j = m.weightIndex[2*idx] / sizeof(idJointMat);
						weights[idx].ToVec3() += (delta * bind[j].ToMat3().Transpose()) * weights[idx].w;
						++idx;
					} while ( !m.weightIndex[2*idx-1] );
				}
			}
			// A nonzero burnPart promises the renderer both skinnable poses.
			m.burnPart = part;
		}
	}
}
