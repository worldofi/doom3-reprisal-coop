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
#include "renderer/VertexCache.h"
#include "renderer/tr_local.h"

#include "renderer/Model_local.h"

// decalFade	filter 5 0.1
// polygonOffset
// {
// map invertColor( textures/splat )
// blend GL_ZERO GL_ONE_MINUS_SRC
// vertexColor
// clamp
// }

/*
==================
idRenderModelDecal::idRenderModelDecal
==================
*/
idRenderModelDecal::idRenderModelDecal( void ) {
	memset( &tri, 0, sizeof( tri ) );
	tri.bounds.Clear();
	tri.verts = verts;
	tri.indexes = indexes;
	oldestStartTime = newestStartTime = 0;
	material = NULL;
	nextDecal = NULL;
}

/*
==================
idRenderModelDecal::~idRenderModelDecal
==================
*/
idRenderModelDecal::~idRenderModelDecal( void ) {
	FreeVertexData();
}

void idRenderModelDecal::FreeVertexData() {
	vertexCache.Free( tri.ambientCache );
	vertexCache.Free( tri.indexCache );
	tri.ambientCache = tri.indexCache = NULL;
}

/*
==================
idRenderModelDecal::idRenderModelDecal
==================
*/
idRenderModelDecal *idRenderModelDecal::Alloc( void ) {
	return new idRenderModelDecal;
}

/*
==================
idRenderModelDecal::idRenderModelDecal
==================
*/
void idRenderModelDecal::Free( idRenderModelDecal *decal ) {
	delete decal;
}

/*
=================
idRenderModelDecal::CreateProjectionInfo
=================
*/
bool idRenderModelDecal::CreateProjectionInfo( decalProjectionInfo_t &info, const idFixedWinding &winding, const idVec3 &projectionOrigin, const bool parallel, const float fadeDepth, const idMaterial *material, const int startTime ) {

	if ( winding.GetNumPoints() != NUM_DECAL_BOUNDING_PLANES - 2 ) {
		common->Printf( "idRenderModelDecal::CreateProjectionInfo: winding must have %d points\n", NUM_DECAL_BOUNDING_PLANES - 2 );
		return false;
	}

	assert( material != NULL );

	info.projectionOrigin = projectionOrigin;
	info.material = material;
	info.parallel = parallel;
	info.fadeDepth = fadeDepth;
	info.startTime = startTime;
	info.force = false;

	// get the winding plane and the depth of the projection volume
	idPlane windingPlane;
	winding.GetPlane( windingPlane );
	float depth = windingPlane.Distance( projectionOrigin );

	// find the bounds for the projection
	winding.GetBounds( info.projectionBounds );
	if ( parallel ) {
		info.projectionBounds.ExpandSelf( depth );
	} else {
		info.projectionBounds.AddPoint( projectionOrigin );
	}

	// calculate the world space projection volume bounding planes, positive sides face outside the decal
	if ( parallel ) {
		for ( int i = 0; i < winding.GetNumPoints(); i++ ) {
			idVec3 edge = winding[(i+1)%winding.GetNumPoints()].ToVec3() - winding[i].ToVec3();
			info.boundingPlanes[i].Normal().Cross( windingPlane.Normal(), edge );
			info.boundingPlanes[i].Normalize();
			info.boundingPlanes[i].FitThroughPoint( winding[i].ToVec3() );
		}
	} else {
		for ( int i = 0; i < winding.GetNumPoints(); i++ ) {
			info.boundingPlanes[i].FromPoints( projectionOrigin, winding[i].ToVec3(), winding[(i+1)%winding.GetNumPoints()].ToVec3() );
		}
	}
	info.boundingPlanes[NUM_DECAL_BOUNDING_PLANES - 2] = windingPlane;
	info.boundingPlanes[NUM_DECAL_BOUNDING_PLANES - 2][3] -= depth;
	info.boundingPlanes[NUM_DECAL_BOUNDING_PLANES - 1] = -windingPlane;

	// fades will be from these plane
	info.fadePlanes[0] = windingPlane;
	info.fadePlanes[0][3] -= fadeDepth;
	info.fadePlanes[1] = -windingPlane;
	info.fadePlanes[1][3] += depth - fadeDepth;

	// calculate the texture vectors for the winding
	float	len, texArea, inva;
	idVec3	temp;
	idVec5	d0, d1;

	const idVec5 &a = winding[0];
	const idVec5 &b = winding[1];
	const idVec5 &c = winding[2];

	d0 = b.ToVec3() - a.ToVec3();
	d0.s = b.s - a.s;
	d0.t = b.t - a.t;
	d1 = c.ToVec3() - a.ToVec3();
	d1.s = c.s - a.s;
	d1.t = c.t - a.t;

	texArea = ( d0[3] * d1[4] ) - ( d0[4] * d1[3] );
	inva = 1.0f / texArea;

	temp[0] = ( d0[0] * d1[4] - d0[4] * d1[0] ) * inva;
	temp[1] = ( d0[1] * d1[4] - d0[4] * d1[1] ) * inva;
	temp[2] = ( d0[2] * d1[4] - d0[4] * d1[2] ) * inva;
	len = temp.Normalize();
	info.textureAxis[0].Normal() = temp * ( 1.0f / len );
	info.textureAxis[0][3] = winding[0].s - ( winding[0].ToVec3() * info.textureAxis[0].Normal() );

	temp[0] = ( d0[3] * d1[0] - d0[0] * d1[3] ) * inva;
	temp[1] = ( d0[3] * d1[1] - d0[1] * d1[3] ) * inva;
	temp[2] = ( d0[3] * d1[2] - d0[2] * d1[3] ) * inva;
	len = temp.Normalize();
	info.textureAxis[1].Normal() = temp * ( 1.0f / len );
	info.textureAxis[1][3] = winding[0].t - ( winding[0].ToVec3() * info.textureAxis[1].Normal() );

	return true;
}

/*
=================
idRenderModelDecal::CreateProjectionInfo
=================
*/
void idRenderModelDecal::GlobalProjectionInfoToLocal( decalProjectionInfo_t &localInfo, const decalProjectionInfo_t &info, const idVec3 &origin, const idMat3 &axis ) {
	float modelMatrix[16];

	R_AxisToModelMatrix( axis, origin, modelMatrix );

	for ( int j = 0; j < NUM_DECAL_BOUNDING_PLANES; j++ ) {
		R_GlobalPlaneToLocal( modelMatrix, info.boundingPlanes[j], localInfo.boundingPlanes[j] );
	}
	R_GlobalPlaneToLocal( modelMatrix, info.fadePlanes[0], localInfo.fadePlanes[0] );
	R_GlobalPlaneToLocal( modelMatrix, info.fadePlanes[1], localInfo.fadePlanes[1] );
	R_GlobalPlaneToLocal( modelMatrix, info.textureAxis[0], localInfo.textureAxis[0] );
	R_GlobalPlaneToLocal( modelMatrix, info.textureAxis[1], localInfo.textureAxis[1] );
	R_GlobalPointToLocal( modelMatrix, info.projectionOrigin, localInfo.projectionOrigin );
	localInfo.projectionBounds = info.projectionBounds;
	localInfo.projectionBounds.TranslateSelf( -origin );
	localInfo.projectionBounds.RotateSelf( axis.Transpose() );
	localInfo.material = info.material;
	localInfo.parallel = info.parallel;
	localInfo.fadeDepth = info.fadeDepth;
	localInfo.startTime = info.startTime;
	localInfo.force = info.force;
}

inline bool idRenderModelDecal::CanAppend( const idMaterial *decalMaterial, int startTime, int vertices, int indices ) const {
	if ( material && material != decalMaterial ) return false;
	if ( tri.numVerts + vertices > MAX_DECAL_VERTS || tri.numIndexes + indices > MAX_DECAL_INDEXES ) return false;
	return !tri.numIndexes || ( indexStartTime[0] == idRenderWorld::PERMANENT_DECAL ) == ( startTime == idRenderWorld::PERMANENT_DECAL );
}

/*
=================
idRenderModelDecal::AddWinding
=================
*/
void idRenderModelDecal::AddWinding( const idWinding &w, const idMaterial *decalMaterial, const idPlane fadePlanes[2], float fadeDepth, int startTime ) {
	// A wall can collect many batches. Search without recursing per batch.
	idRenderModelDecal *batch = this;
	const int vertsNeeded = w.GetNumPoints();
	const int indexesNeeded = ( vertsNeeded - 2 ) * 3;
	if ( vertsNeeded < 3 || vertsNeeded > MAX_DECAL_VERTS || indexesNeeded > MAX_DECAL_INDEXES ) return;
	while ( !batch->CanAppend( decalMaterial, startTime, vertsNeeded, indexesNeeded ) ) {
		if ( !batch->nextDecal ) batch->nextDecal = Alloc();
		batch = batch->nextDecal;
	}
	batch->AppendWinding( w, decalMaterial, fadePlanes, fadeDepth, startTime );
}

void idRenderModelDecal::AppendWinding( const idWinding &w, const idMaterial *decalMaterial, const idPlane fadePlanes[2], float fadeDepth, int startTime ) {
	int i;
	float invFadeDepth, fade;
	decalInfo_t	decalInfo;

	FreeVertexData();
	material = decalMaterial;
	// Reprojecting saved stains can insert an older mark into a newer batch.
	if ( !tri.numIndexes ) oldestStartTime = newestStartTime = startTime;
	else {
		if ( startTime < oldestStartTime ) oldestStartTime = startTime;
		if ( startTime > newestStartTime ) newestStartTime = startTime;
	}

	// add to this decal
	decalInfo = material->GetDecalInfo();
	invFadeDepth = -1.0f / fadeDepth;

	for ( i = 0; i < w.GetNumPoints(); i++ ) {
		fade = fadePlanes[0].Distance( w[i].ToVec3() ) * invFadeDepth;
		if ( fade < 0.0f ) {
			fade = fadePlanes[1].Distance( w[i].ToVec3() ) * invFadeDepth;
		}
		if ( fade < 0.0f ) {
			fade = 0.0f;
		} else if ( fade > 0.99f ) {
			fade = 1.0f;
		}
		fade = 1.0f - fade;
		vertDepthFade[tri.numVerts + i] = fade;
		tri.verts[tri.numVerts + i].xyz = w[i].ToVec3();
		tri.bounds.AddPoint( w[i].ToVec3() );
		tri.verts[tri.numVerts + i].st[0] = w[i].s;
		tri.verts[tri.numVerts + i].st[1] = w[i].t;
		for ( int k = 0 ; k < 4 ; k++ ) {
			int icolor = idMath::FtoiFast( decalInfo.start[k] * fade * 255.0f );
			if ( icolor < 0 ) {
				icolor = 0;
			} else if ( icolor > 255 ) {
				icolor = 255;
			}
			tri.verts[tri.numVerts + i].color[k] = icolor;
		}
	}
	for ( i = 2; i < w.GetNumPoints(); i++ ) {
		tri.indexes[tri.numIndexes + 0] = tri.numVerts;
		tri.indexes[tri.numIndexes + 1] = tri.numVerts + i - 1;
		tri.indexes[tri.numIndexes + 2] = tri.numVerts + i;
		indexStartTime[tri.numIndexes] =
		indexStartTime[tri.numIndexes + 1] =
		indexStartTime[tri.numIndexes + 2] = startTime;
		tri.numIndexes += 3;
	}
	tri.numVerts += w.GetNumPoints();
}

/*
=================
idRenderModelDecal::AddDepthFadedWinding
=================
*/
void idRenderModelDecal::AddDepthFadedWinding( const idWinding &w, const idMaterial *decalMaterial, const idPlane fadePlanes[2], float fadeDepth, int startTime ) {
	idFixedWinding front, back;

	front = w;
	if ( front.Split( &back, fadePlanes[0], 0.1f ) == SIDE_CROSS ) {
		AddWinding( back, decalMaterial, fadePlanes, fadeDepth, startTime );
	}

	if ( front.Split( &back, fadePlanes[1], 0.1f ) == SIDE_CROSS ) {
		AddWinding( back, decalMaterial, fadePlanes, fadeDepth, startTime );
	}

	AddWinding( front, decalMaterial, fadePlanes, fadeDepth, startTime );
}

/*
=================
idRenderModelDecal::CreateDecal
=================
*/
void idRenderModelDecal::CreateDecal( const idRenderModel *model, const decalProjectionInfo_t &localInfo ) {
	// Reuse a single aligned array across all intersecting model surfaces.
	// alloca inside the surface loop used stack space until the entire
	// projection returned, especially on detailed multi-surface props.
	ALIGN16( byte localCull[2048] );
	idList<byte> largeCull;
	idRenderModelDecal *candidate = this;
	const bool mirrorCrack = localInfo.material && !idStr::Icmp(localInfo.material->GetName(),"reprisal/washroom/fracture");

	// check all model surfaces
	for ( int surfNum = 0; surfNum < model->NumSurfaces(); surfNum++ ) {
		const modelSurface_t *surf = model->Surface( surfNum );

		// if no geometry or no shader
		if ( !surf->geometry || !surf->shader ) {
			continue;
		}

		// Fractures belong only to reflective glass. Clip to the actual triangles,
		// even on a tilted mirror or the broken segments in Delta Labs.
		if ( mirrorCrack ) {
			if ( idStr::Icmp(surf->shader->GetName(),"textures/washroom/mirror") ) continue;
		} else if ( !localInfo.force && !surf->shader->AllowOverlays() &&
		     !(localInfo.material && (surf->shader->GetSurfaceType()==SURFTYPE_GLASS ||
		        idStr::FindText(surf->shader->GetName(),"glass",false)>=0) &&
		       !idStr::Icmp(localInfo.material->GetName(),"textures/decals/handprint01")) ) {
			continue;
		}

		srfTriangles_t *stri = surf->geometry;

		// if the triangle bounds do not overlap with projection bounds
		if ( !localInfo.projectionBounds.IntersectsBounds( stri->bounds ) ) {
			continue;
		}

		if ( !stri->verts || !stri->indexes || stri->numVerts <= 0 || stri->numIndexes < 3 ) continue;
		byte *cullBits = localCull;
		if ( stri->numVerts > int(sizeof(localCull)) ) {
			if ( largeCull.Num() < stri->numVerts + 15 ) largeCull.SetNum( stri->numVerts + 15 );
			cullBits = reinterpret_cast<byte *>( (reinterpret_cast<uintptr_t>(largeCull.Ptr()) + 15) & ~uintptr_t(15) );
		}

		// catagorize all points by the planes
		SIMDProcessor->DecalPointCull( cullBits, localInfo.boundingPlanes, stri->verts, stri->numVerts );

		// find triangles inside the projection volume
		for ( int triNum = 0, index = 0; index <= stri->numIndexes - 3; index += 3, triNum++ ) {
			int v1 = stri->indexes[index+0];
			int v2 = stri->indexes[index+1];
			int v3 = stri->indexes[index+2];
			if ( unsigned(v1) >= unsigned(stri->numVerts) || unsigned(v2) >= unsigned(stri->numVerts) ||
			     unsigned(v3) >= unsigned(stri->numVerts) ) continue;

			// skip triangles completely off one side
			if ( cullBits[v1] & cullBits[v2] & cullBits[v3] ) {
				continue;
			}

			// skip back facing triangles
			if ( stri->facePlanes && stri->facePlanesCalculated &&
					stri->facePlanes[triNum].Normal() * localInfo.boundingPlanes[NUM_DECAL_BOUNDING_PLANES - 2].Normal() < -0.1f ) {
				continue;
			}

			// create a winding with texture coordinates for the triangle
			idFixedWinding fw;
			fw.SetNumPoints( 3 );
			if ( localInfo.parallel ) {
				for ( int j = 0; j < 3; j++ ) {
					fw[j] = stri->verts[stri->indexes[index+j]].xyz;
					fw[j].s = localInfo.textureAxis[0].Distance( fw[j].ToVec3() );
					fw[j].t = localInfo.textureAxis[1].Distance( fw[j].ToVec3() );
				}
			} else {
				for ( int j = 0; j < 3; j++ ) {
					idVec3 dir;
					float scale;

					fw[j] = stri->verts[stri->indexes[index+j]].xyz;
					dir = fw[j].ToVec3() - localInfo.projectionOrigin;
					if (!localInfo.boundingPlanes[NUM_DECAL_BOUNDING_PLANES - 1].RayIntersection( fw[j].ToVec3(), dir, scale ))
						scale = 0.0f;
					dir = fw[j].ToVec3() + scale * dir;
					fw[j].s = localInfo.textureAxis[0].Distance( dir );
					fw[j].t = localInfo.textureAxis[1].Distance( dir );
				}
			}

			int orBits = cullBits[v1] | cullBits[v2] | cullBits[v3];

			// clip the exact surface triangle to the projection volume
			for ( int j = 0; j < NUM_DECAL_BOUNDING_PLANES; j++ ) {
				if ( orBits & ( 1 << j ) ) {
					if ( !fw.ClipInPlace( -localInfo.boundingPlanes[j] ) ) {
						break;
					}
				}
			}

			if ( fw.GetNumPoints() == 0 ) {
				continue;
			}

			// A projection may hit hundreds of triangles. Skip a batch for the
			// rest of this projection only if even one triangle cannot fit.
			while ( candidate->nextDecal && !candidate->CanAppend( localInfo.material, localInfo.startTime, 3, 3 ) ) {
				candidate = candidate->nextDecal;
			}
			candidate->AddDepthFadedWinding( fw, localInfo.material, localInfo.fadePlanes, localInfo.fadeDepth, localInfo.startTime );
		}
	}
}

/*
=====================
idRenderModelDecal::RemoveFadedDecals
=====================
*/
idRenderModelDecal *idRenderModelDecal::KeepPermanentDecals( idRenderModelDecal *head ) {
	idRenderModelDecal **link = &head;
	while ( *link ) {
		idRenderModelDecal *batch = *link;
		if ( batch->tri.numIndexes && batch->indexStartTime[0] == idRenderWorld::PERMANENT_DECAL ) {
			link = &batch->nextDecal;
		} else {
			*link = batch->nextDecal;
			Free( batch );
		}
	}
	return head;
}

idRenderModelDecal *idRenderModelDecal::RemoveFadedDecals( idRenderModelDecal *head, int time ) {
	// Long-lived marks can leave many batches in a single portal area. Walk the list
	// iteratively so a dense room never needs a call stack proportional to its marks.
	auto keepBatch = [time]( idRenderModelDecal *batch ) {
		if ( !batch->material || !batch->tri.numIndexes ) return false;
		if ( batch->indexStartTime[0] == idRenderWorld::PERMANENT_DECAL ) return true;

		const decalInfo_t info = batch->material->GetDecalInfo();
		const int minTime = time - ( info.stayTime + info.fadeTime );
		if ( batch->oldestStartTime > minTime ) return true;
		if ( batch->newestStartTime <= minTime ) return false;
		int oldest = batch->newestStartTime;
		srfTriangles_t &tri = batch->tri;
		int write = 0;
		for ( int i = 0; i < tri.numIndexes; i += 3 ) {
			if ( batch->indexStartTime[i] <= minTime ) continue;
			if ( batch->indexStartTime[i] < oldest ) oldest = batch->indexStartTime[i];
			if ( write != i ) {
				for ( int j = 0; j < 3; ++j ) {
					tri.indexes[write+j] = tri.indexes[i+j];
					batch->indexStartTime[write+j] = batch->indexStartTime[i+j];
				}
			}
			write += 3;
		}
		if ( !write ) return false;
		batch->oldestStartTime = oldest;
		if ( write == tri.numIndexes ) return true;
		tri.numIndexes = write;

		int remap[MAX_DECAL_VERTS] = {};
		for ( int i = 0; i < tri.numIndexes; ++i ) remap[tri.indexes[i]] = 1;
		int numVerts = 0;
		tri.bounds.Clear();
		for ( int i = 0; i < tri.numVerts; ++i ) {
			if ( !remap[i] ) continue;
			tri.bounds.AddPoint( tri.verts[i].xyz );
			tri.verts[numVerts] = tri.verts[i];
			batch->vertDepthFade[numVerts] = batch->vertDepthFade[i];
			remap[i] = numVerts++;
		}
		tri.numVerts = numVerts;
		for ( int i = 0; i < tri.numIndexes; ++i ) tri.indexes[i] = remap[tri.indexes[i]];
		return true;
	};

	idRenderModelDecal **link = &head;
	while ( *link ) {
		idRenderModelDecal *batch = *link;
		if ( keepBatch( batch ) ) {
			link = &batch->nextDecal;
		} else {
			*link = batch->nextDecal;
			Free( batch );
		}
	}
	return head;
}

/*
=====================
idRenderModelDecal::AddDecalDrawSurf
=====================
*/
void idRenderModelDecal::AddDecalDrawSurf( viewEntity_t *space ) {
	int i, j, maxTime;
	float f;
	decalInfo_t	decalInfo;

	// A portal area may hold a whole room's permanent blood and bullet marks.
	// Their local bounds follow moving props through the same transform as the mesh.
	if ( tri.numIndexes == 0 || R_CullLocalBox( tri.bounds, space->modelMatrix, 5, tr.viewDef->frustum ) ) {
		return;
	}

	// fade down all the verts with time
	decalInfo = material->GetDecalInfo();
	maxTime = decalInfo.stayTime + decalInfo.fadeTime;

	// No per-triangle work while the entire batch is still at full opacity.
	const bool permanent = indexStartTime[0] == idRenderWorld::PERMANENT_DECAL;
	const bool fading = !permanent && decalInfo.fadeTime > 0 &&
		tr.viewDef->renderView.time - oldestStartTime > decalInfo.stayTime;
	for ( i = 0 ; fading && i < tri.numIndexes ; i += 3 ) {
		int	deltaTime = tr.viewDef->renderView.time - indexStartTime[i];

		if ( deltaTime > maxTime ) {
			continue;
		}

		if ( deltaTime <= decalInfo.stayTime ) {
			continue;
		}

		deltaTime -= decalInfo.stayTime;
		f = (float)deltaTime / decalInfo.fadeTime;

		for ( j = 0; j < 3; j++ ) {
			int	ind = tri.indexes[i+j];

			for ( int k = 0; k < 4; k++ ) {
				float fcolor = decalInfo.start[k] + ( decalInfo.end[k] - decalInfo.start[k] ) * f;
				int icolor = idMath::FtoiFast( fcolor * vertDepthFade[ind] * 255.0f );
				if ( icolor < 0 ) {
					icolor = 0;
				} else if ( icolor > 255 ) {
					icolor = 255;
				}
				tri.verts[ind].color[k] = icolor;
			}
		}
	}

	// copy the tri and indexes to temp heap memory,
	// because if we are running multi-threaded, we wouldn't
	// be able to reorganize the index list
	srfTriangles_t *newTri = (srfTriangles_t *)R_FrameAlloc( sizeof( *newTri ) );
	if ( permanent ) {
		// Blood, boot prints and bullet holes do not change color as they age.
		// The cache zeros these owner pointers if the renderer purges the data.
		if ( !tri.ambientCache ) vertexCache.Alloc( tri.verts, tri.numVerts * sizeof( idDrawVert ), &tri.ambientCache );
		if ( tri.ambientCache ) vertexCache.Touch( tri.ambientCache );
		if ( r_useIndexBuffers.GetBool() ) {
			if ( !tri.indexCache ) vertexCache.Alloc( tri.indexes, tri.numIndexes * sizeof( glIndex_t ), &tri.indexCache, true );
			if ( tri.indexCache ) vertexCache.Touch( tri.indexCache );
		}
	}
	*newTri = tri;
	if ( !r_useIndexBuffers.GetBool() ) newTri->indexCache = NULL;
	if ( !newTri->ambientCache ) newTri->ambientCache = vertexCache.AllocFrameTemp( tri.verts, tri.numVerts * sizeof( idDrawVert ) );

	// create the drawsurf
	R_AddDrawSurf( newTri, space, &space->entityDef->parms, material, space->scissorRect );
}

/*
====================
idRenderModelDecal::ReadFromDemoFile
====================
*/
void idRenderModelDecal::ReadFromDemoFile( idDemoFile *f ) {
	// FIXME: implement
}

/*
====================
idRenderModelDecal::WriteToDemoFile
====================
*/
void idRenderModelDecal::WriteToDemoFile( idDemoFile *f ) const {
	// FIXME: implement
}
