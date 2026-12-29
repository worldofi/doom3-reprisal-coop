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
#include "sys/parallel.h"

#include "framework/Session.h"
#include "renderer/tr_local.h"

#include "renderer/Model_local.h"

static const char *MD5_SnapshotName = "_MD5_Snapshot_";

// Corpse traces, mark projection and rendering can request the same expensive
// carved pose several times. Keep it only on its owning dynamic snapshot.
class idWoundedMD5Snapshot : public idRenderModelStatic {
	const idRenderModelMD5 *owner = NULL;
	ID_TIME_T stamp;
	const idDeclSkin *skin;
	const idMaterial *shader;
	float skinScale, corpseParts, wearLeft, wearRight;
	renderTorsoWound_t chest, belly;
	renderSkullCut_t skull[2];
	bool skipMarks, deferredTangents;
	idVec3 localDown;
	int hangingParts, sealedStumps, burnedParts, plasmaBurns, burnPositiveX, burnPositiveY;
	idList<idJointMat> pose;
	idStr markModel;
	idList<modelBloodTriangle_t> marks;
public:
	explicit idWoundedMD5Snapshot( const idRenderModelMD5 *source ) : sourceModel( source ) {}
	tissueMotion_t swing[4]; // two torso sockets and two independent cranial sites
	idList<tissueMotion_t> torn;
	const idRenderModelMD5 *const sourceModel;
	bool Matches( const idRenderModelMD5 &model, const renderEntity_t &e ) const {
		if ( owner != &model || stamp != model.Timestamp() || !(chest == e.chestWound) || !(belly == e.bellyWound) || memcmp(skull,e.skull,sizeof(skull)) ||
		     hangingParts != e.hangingParts || ((hangingParts || e.HasTorsoWound()) && localDown!=idVec3(e.axis[0].z,e.axis[1].z,e.axis[2].z)) || sealedStumps != e.sealedStumps || burnedParts != e.burnedParts || plasmaBurns != e.plasmaBurns || burnPositiveX != e.burnPositiveX || burnPositiveY != e.burnPositiveY ||
		     skin != e.customSkin || shader != e.customShader || skipMarks != r_skipOverlays.GetBool() ||
		     deferredTangents != r_useDeferredTangents.GetBool() || skinScale != e.shaderParms[SHADERPARM_MD5_SKINSCALE] ||
		     wearLeft != e.shaderParms[SHADERPARM_MD5_WEAR_LEFT] || wearRight != e.shaderParms[SHADERPARM_MD5_WEAR_RIGHT] ||
		     corpseParts != e.shaderParms[SHADERPARM_MD5_CORPSE_PARTS] ||
		     pose.Num() != e.numJoints || memcmp(pose.Ptr(), e.joints, pose.MemoryUsed()) ) return false;
		const int count = e.blood ? e.blood->triangles.Num() : 0;
		return count == marks.Num() && (!count || (markModel == e.blood->model &&
			!memcmp(marks.Ptr(), e.blood->triangles.Ptr(), marks.MemoryUsed())));
	}

	void Remember( const idRenderModelMD5 &model, const renderEntity_t &e ) {
		owner = &model;
		stamp = model.Timestamp();
		chest = e.chestWound;
		belly = e.bellyWound;
		memcpy(skull,e.skull,sizeof(skull));
		hangingParts=e.hangingParts;
		localDown.Set(e.axis[0].z,e.axis[1].z,e.axis[2].z);
		sealedStumps = e.sealedStumps;
		burnedParts = e.burnedParts; plasmaBurns = e.plasmaBurns; burnPositiveX = e.burnPositiveX; burnPositiveY = e.burnPositiveY;
		skin = e.customSkin; shader = e.customShader;
		skipMarks = r_skipOverlays.GetBool(); deferredTangents = r_useDeferredTangents.GetBool();
		skinScale = e.shaderParms[SHADERPARM_MD5_SKINSCALE];
		wearLeft = e.shaderParms[SHADERPARM_MD5_WEAR_LEFT];
		wearRight = e.shaderParms[SHADERPARM_MD5_WEAR_RIGHT];
		corpseParts = e.shaderParms[SHADERPARM_MD5_CORPSE_PARTS];
		pose.SetNum( e.numJoints, false );
		memcpy( pose.Ptr(), e.joints, pose.MemoryUsed() );
		marks.SetNum( e.blood ? e.blood->triangles.Num() : 0, false );
		if ( marks.Num() ) {
			markModel = e.blood->model;
			memcpy( marks.Ptr(), e.blood->triangles.Ptr(), marks.MemoryUsed() );
		}
	}

	void Invalidate() { owner = NULL; }
};

/***********************************************************************

	idMD5Mesh

***********************************************************************/

// Retail character meshes are faster as a single SIMD call. Split high-detail surfaces only.
static const int SKIN_BLOCK_VERTS = 2048;
static int c_numVerts = 0;
static int c_numWeights = 0;
static int c_numWeightJoints = 0;

typedef struct vertexWeight_s {
	int							vert;
	int							joint;
	idVec3						offset;
	float						jointWeight;
} vertexWeight_t;

/*
====================
idMD5Mesh::idMD5Mesh
====================
*/
idMD5Mesh::idMD5Mesh() {
	bloodSource = -1;
	corpsePart = -1;
	corpseParent = 0;
	woundCap = NO_CAP;
	capSkin = NULL;
	scaledWeights	= NULL;
	weightIndex		= NULL;
	shader			= NULL;
	numTris			= 0;
	deformInfo		= NULL;

}

/*
====================
idMD5Mesh::~idMD5Mesh
====================
*/
idMD5Mesh::~idMD5Mesh() {
	Mem_Free16( scaledWeights );
	Mem_Free16( burnWeights[0] );
	Mem_Free16( burnWeights[1] );
	Mem_Free16( weightIndex );
	if ( deformInfo ) {
		R_FreeDeformInfo( deformInfo );
		deformInfo = NULL;
	}
}

// Holmes keeps the embedded SMG, the guard's joint numbers and all the
// saved animation slots. Substitute just the uniform at model load, using
// the player's local Marine mesh. No per-frame attachment or duplicate AI.
static const char *escortMarine = "models/reprisal/escort/holmes.md5mesh";
static const char *escortRig = "models/md5/monsters/zombies/zsec_machinegun/zsecmachinegun.md5mesh";

static bool ReadMarineUniform( idLexer &body, const idRenderModel &model, idList<int> &links, int &surfaces ) {
	if ( !body.LoadFile( "models/md5/chars/marine.md5mesh" ) || !body.SkipUntilString("numJoints") ) return false;
	const int count = body.ParseInt();
	if ( count < 1 || count > 256 || !body.CheckTokenString("numMeshes") ) return false;
	surfaces = body.ParseInt();
	if ( surfaces < 1 || surfaces > 128 || !body.SkipUntilString("joints") || !body.CheckTokenString("{") ) return false;
	links.SetNum( count );
	idToken key;
	for ( int j=0; j<count; ++j ) {
		if ( !body.ReadToken(&key) ) return false;
		// The guard collapses the pelvis and left palm helpers.
		const char *joint = key.c_str();
		if ( !key.Icmp("Body") ) joint = "Body2";
		else if ( !key.Icmp("Lhand1") || !key.Icmp("LHANDCONNECTOR") ) joint = "Lhand";
		else if ( !key.Icmp("RHANDCONNECTOR") ) joint = "Rhand1";
		else if ( !key.Icmp("chair") || !key.Icmp("eyecontrol") ) joint = "origin";
		links[j] = model.GetJointHandle( joint );
		// If another add-on changes the skeleton, retain the intact guard
		// rig rather than passing an invalid joint to the skinning code.
		if ( links[j] == INVALID_JOINT ) return false;
		body.SkipRestOfLine();
	}
	return body.CheckTokenString("}") != 0;
}

/*
====================
idMD5Mesh::ParseMesh
====================
*/
bool idMD5Mesh::ParseMesh( idLexer &parser, int numJoints, const idJointMat *joints, bool mirrorY, const idRenderModel &model, const idList<int> *jointMap, bool weaponOnly ) {
	idToken		token;
	idToken		name;
	int			num;
	int			count;
	int			jointnum;
	idStr		shaderName;
	int			i, j;
	idList<int>	tris;
	idList<int>	firstWeightForVertex;
	idList<int>	numWeightsForVertex;
	int			maxweight;
	idList<vertexWeight_t> tempWeights;

	parser.ExpectTokenString( "{" );

	//
	// parse name
	//
	if ( parser.CheckTokenString( "name" ) ) {
		parser.ReadToken( &name );
	}

	//
	// parse shader
	//
	if ( parser.CheckTokenString( "goreParent" ) ) corpseParent = parser.ParseInt();
	if ( parser.CheckTokenString( "gorePart" ) ) {
		corpsePart = parser.ParseInt();
		const int cap = parser.ParseInt();
		if ( cap < NO_CAP || cap > PIECE_CAP ) parser.Error( "Invalid corpse cap mode %d", cap );
		woundCap = static_cast<capUse_t>(cap);
	}
	if ( parser.CheckTokenString( "goreSource" ) ) bloodSource = parser.ParseInt();
	if ( parser.CheckTokenString( "goreSkin" ) ) {
		parser.ReadToken( &token );
		capSkin = declManager->FindMaterial( token );
	}
	parser.ExpectTokenString( "shader" );

	parser.ReadToken( &token );
	shaderName = token;

	if ( weaponOnly && shaderName.Icmpn("models/weapons/",15) ) {
		parser.SkipBracedSection( false );
		return false;
	}
	shader = declManager->FindMaterial( shaderName );

	//
	// parse texture coordinates
	//
	parser.ExpectTokenString( "numverts" );
	count = parser.ParseInt();
	if ( count < 0 ) {
		parser.Error( "Invalid size: %s", token.c_str() );
	}

	texCoords.SetNum( count );
	firstWeightForVertex.SetNum( count );
	numWeightsForVertex.SetNum( count );

	numWeights = 0;
	maxweight = 0;
	for( i = 0; i < texCoords.Num(); i++ ) {
		parser.ExpectTokenString( "vert" );
		parser.ParseInt();

		parser.Parse1DMatrix( 2, texCoords[ i ].ToFloatPtr() );

		firstWeightForVertex[ i ]	= parser.ParseInt();
		numWeightsForVertex[ i ]	= parser.ParseInt();

		if ( !numWeightsForVertex[ i ] ) {
			parser.Error( "Vertex without any joint weights." );
		}

		numWeights += numWeightsForVertex[ i ];
		if ( numWeightsForVertex[ i ] + firstWeightForVertex[ i ] > maxweight ) {
			maxweight = numWeightsForVertex[ i ] + firstWeightForVertex[ i ];
		}
	}

	//
	// parse tris
	//
	parser.ExpectTokenString( "numtris" );
	count = parser.ParseInt();
	if ( count < 0 ) {
		parser.Error( "Invalid size: %d", count );
	}

	tris.SetNum( count * 3 );
	numTris = count;
	if ( bloodSource >= 0 ) sourceTriangles.SetNum( count );
	for( i = 0; i < count; i++ ) {
		parser.ExpectTokenString( "tri" );
		const int sourceTriangle = parser.ParseInt();
		if ( bloodSource >= 0 ) sourceTriangles[i] = sourceTriangle;

		tris[ i * 3 + 0 ] = parser.ParseInt();
		tris[ i * 3 + 1 ] = parser.ParseInt();
		tris[ i * 3 + 2 ] = parser.ParseInt();
	}

	//
	// parse weights
	//
	parser.ExpectTokenString( "numweights" );
	count = parser.ParseInt();
	if ( count < 0 ) {
		parser.Error( "Invalid size: %d", count );
	}

	if ( maxweight > count ) {
		parser.Warning( "Vertices reference out of range weights in model (%d of %d weights).", maxweight, count );
	}

	tempWeights.SetNum( count );

	for( i = 0; i < count; i++ ) {
		parser.ExpectTokenString( "weight" );
		parser.ParseInt();

		jointnum = parser.ParseInt();
		if ( jointMap ) {
			if ( jointnum < 0 || jointnum >= jointMap->Num() ) parser.Error( "Invalid Marine weight joint %d", jointnum );
			jointnum = (*jointMap)[jointnum];
		}
		if ( ( jointnum < 0 ) || ( jointnum >= numJoints ) ) {
			parser.Error( "Joint Index out of range(%d): %d", numJoints, jointnum );
		}

		tempWeights[ i ].joint			= jointnum;
		tempWeights[ i ].jointWeight	= parser.ParseFloat();

		parser.Parse1DMatrix( 3, tempWeights[ i ].offset.ToFloatPtr() );
	}

	// create pre-scaled weights and an index for the vertex/joint lookup
	scaledWeights = (idVec4 *) Mem_Alloc16( numWeights * sizeof( scaledWeights[0] ) );
	weightIndex = (int *) Mem_Alloc16( numWeights * 2 * sizeof( weightIndex[0] ) );
	memset( weightIndex, 0, numWeights * 2 * sizeof( weightIndex[0] ) );

	const int numBlocks = texCoords.Num() / SKIN_BLOCK_VERTS + ( texCoords.Num() % SKIN_BLOCK_VERTS != 0 );
	if ( texCoords.Num() >= 2 * SKIN_BLOCK_VERTS ) {
		weightBlockStarts.SetNum( numBlocks + 1 );
		weightBlockStarts[numBlocks] = numWeights;
	}
	count = 0;
	for( i = 0; i < texCoords.Num(); i++ ) {
		if ( weightBlockStarts.Num() && i % SKIN_BLOCK_VERTS == 0 ) {
			weightBlockStarts[i / SKIN_BLOCK_VERTS] = count;
		}
		num = firstWeightForVertex[i];
		for( j = 0; j < numWeightsForVertex[i]; j++, num++, count++ ) {
			scaledWeights[count].ToVec3() = tempWeights[num].offset * tempWeights[num].jointWeight;
			scaledWeights[count].w = tempWeights[num].jointWeight;
			weightIndex[count * 2 + 0] = tempWeights[num].joint * sizeof( idJointMat );
		}
		weightIndex[count * 2 - 1] = 1;
	}

	tempWeights.Clear();
	numWeightsForVertex.Clear();
	firstWeightForVertex.Clear();

	parser.ExpectTokenString( "}" );

	// update counters
	c_numVerts += texCoords.Num();
	c_numWeights += numWeights;
	c_numWeightJoints++;
	for ( i = 0; i < numWeights; i++ ) {
		c_numWeightJoints += weightIndex[i*2+1];
	}

	//
	// build the information that will be common to all animations of this mesh:
	// silhouette edge connectivity and normal / tangent generation information
	//
	bool onStack;
	idDrawVert *verts = (idDrawVert*)Mem_MallocA( texCoords.Num()*sizeof(idDrawVert), onStack );

	for ( i = 0; i < texCoords.Num(); i++ ) {
		verts[i].Clear();
		verts[i].st = texCoords[i];
	}
	TransformVerts( verts, joints, scaledWeights );
	// The guard's jacket and plates share one skin. Identify the raised
	// armour in the bind pose once, never the hands crossing it in combat.
	if ( corpsePart <= 0 && !idStr::IcmpPath(shader->GetName(),"models/characters/male_npc/security/dsecurity") ) {
		const int chest=model.GetJointHandle("Chest"), shoulders=model.GetJointHandle("Shoulders");
		const int left=model.GetJointHandle("Lshldr"), right=model.GetJointHandle("Rshldr");
		if ( chest>=0 && shoulders>=0 && left>=0 && right>=0 ) {
			const idVec3 base=joints[chest].ToVec3();
			idVec3 up=joints[shoulders].ToVec3()-base, side=joints[left].ToVec3()-joints[right].ToVec3();
			const float height=up.Normalize();
			side-=up*(side*up);
			if ( side.Normalize()>1 && height>1 ) {
				const idVec3 front=side.Cross(up);
				vestJoint=chest;
				vestInward=(-front)*joints[chest].ToMat3().Transpose();
				for ( int v=0; v<texCoords.Num(); ++v ) {
					const idVec3 p=verts[v].xyz-base;
					const float y=p*side, z=p*up, x=p*front;
					if ( x<4.2f || x>13 || idMath::Fabs(y)>10.5f || z< -2.5f || z>height+2.7f ) continue;
					const float edge=Min(Min(z+2.5f,height+2.7f-z),10.5f-idMath::Fabs(y));
					const vestVertex_t vertex={v, y>3.6f ? 1 : y< -3.6f ? 4 : 2,
						Min(1.0f,.52f*edge)*Min(1.62f,.47f*(x-4.2f))};
					vest.Append(vertex);
				}
			}
		}
	}
	if ( mirrorY ) {
		for ( int v = 0; v < texCoords.Num(); ++v ) verts[v].xyz.y = -verts[v].xyz.y;
		for ( int index = 0; index < tris.Num(); index += 3 ) {
			const int second = tris[index+1];
			tris[index+1] = tris[index+2];
			tris[index+2] = second;
		}
	}
	deformInfo = R_BuildDeformInfo( texCoords.Num(), verts, tris.Num(), tris.Ptr(), shader->UseUnsmoothedTangents() );
	Mem_FreeA( verts, onStack );
	return true;
}

/*
====================
idMD5Mesh::TransformVerts
====================
*/
struct skinBlocks_t {
	idDrawVert *verts;
	const idJointMat *joints;
	const idVec4 *weights;
	const int *index;
	const int *weightStarts;
	int numVerts;
};

static void SkinVertexBlocks( void *context, int begin, int end ) {
	const skinBlocks_t &mesh = *static_cast<skinBlocks_t *>( context );
	const int first = begin * SKIN_BLOCK_VERTS;
	const int last = end > mesh.numVerts / SKIN_BLOCK_VERTS ? mesh.numVerts : end * SKIN_BLOCK_VERTS;
	const int weight = mesh.weightStarts[begin];
	SIMDProcessor->TransformVerts( mesh.verts + first, last - first, mesh.joints,
			mesh.weights + weight, mesh.index + 2 * weight, mesh.weightStarts[end] - weight );
}

void idMD5Mesh::TransformVerts( idDrawVert *verts, const idJointMat *entJoints, const idVec4 *weights ) {
	if ( weightBlockStarts.Num() == 0 ) {
		SIMDProcessor->TransformVerts( verts, texCoords.Num(), entJoints, weights, weightIndex, numWeights );
		return;
	}
	skinBlocks_t mesh = { verts, entJoints, weights, weightIndex, weightBlockStarts.Ptr(), texCoords.Num() };
	Sys_ParallelFor( weightBlockStarts.Num() - 1, 1, SkinVertexBlocks, &mesh );
}

/*
====================
idMD5Mesh::TransformScaledVerts

Special transform to make the mesh seem fat or skinny.  May be used for zombie deaths
====================
*/
void idMD5Mesh::TransformScaledVerts( idDrawVert *verts, const idJointMat *entJoints, float scale, const idVec4 *weights ) {
	idVec4 *tmpScaledWeights = (idVec4 *) _alloca16( numWeights * sizeof( scaledWeights[0] ) );
	//SIMDProcessor->Mul( tmpScaledWeights[0].ToFloatPtr(), scale, this->scaledWeights[0].ToFloatPtr(), numWeights * 4 );
	// DG: for this effect to work, we must scale x, y, z but not w (when also scaling w it just shrinks)
	//     (still doesn't look right with all monsters, e.g. the fat zombies face looks real weird,
	//      but I don't think that can be fixed here)
	for( int i=0, n=numWeights; i < n; ++i ) {
		const idVec4& sw = weights[i];
		tmpScaledWeights[i].x = sw.x * scale;
		tmpScaledWeights[i].y = sw.y * scale;
		tmpScaledWeights[i].z = sw.z * scale;
		tmpScaledWeights[i].w = sw.w;
	}
	TransformVerts( verts, entJoints, tmpScaledWeights );
}

/*
====================
idMD5Mesh::UpdateSurface
====================
*/
void idMD5Mesh::UpdateSurface( const struct renderEntity_s *ent, const idJointMat *entJoints, modelSurface_t *surf, bool mirrorY ) {
	int i, base;
	srfTriangles_t *tri;

	tr.pc.c_deformedSurfaces++;
	tr.pc.c_deformedVerts += deformInfo->numOutputVerts;
	tr.pc.c_deformedIndexes += deformInfo->numIndexes;

	const bool sealed = corpsePart > 0 && woundCap != NO_CAP && woundCap != PIECE_CAP &&
	                    ent->shaderParms[SHADERPARM_MD5_CORPSE_PARTS] >= 0 && (ent->sealedStumps & corpsePart);
	const bool charredTorso = corpsePart == 0 && (ent->burnedParts & MODEL_BURN_TORSO);
	surf->shader = sealed || charredTorso || BurnCap(*ent) ? burnMaterial : shader;

	if ( surf->geometry ) {
		// if the number of verts and indexes are the same we can re-use the triangle surface
		// the number of indexes must be the same to assure the correct amount of memory is allocated for the facePlanes
		if ( surf->geometry->deformedSurface && surf->geometry->numVerts == deformInfo->numOutputVerts && surf->geometry->numIndexes == deformInfo->numIndexes ) {
			R_FreeStaticTriSurfVertexCaches( surf->geometry );
		} else {
			R_FreeStaticTriSurf( surf->geometry );
			surf->geometry = R_AllocStaticTriSurf();
		}
	} else {
		surf->geometry = R_AllocStaticTriSurf();
	}

	tri = surf->geometry;

	// note that some of the data is references, and should not be freed
	tri->deformedSurface = true;
	tri->tangentsCalculated = false;
	tri->facePlanesCalculated = false;

	tri->numIndexes = deformInfo->numIndexes;
	tri->indexes = deformInfo->indexes;
	tri->silIndexes = deformInfo->silIndexes;
	tri->numMirroredVerts = deformInfo->numMirroredVerts;
	tri->mirroredVerts = deformInfo->mirroredVerts;
	tri->numDupVerts = deformInfo->numDupVerts;
	tri->dupVerts = deformInfo->dupVerts;
	tri->numSilEdges = deformInfo->numSilEdges;
	tri->silEdges = deformInfo->silEdges;
	tri->dominantTris = deformInfo->dominantTris;
	tri->numVerts = deformInfo->numOutputVerts;

	if ( tri->verts == NULL ) {
		R_AllocStaticTriSurfVerts( tri, tri->numVerts );
		for ( i = 0; i < deformInfo->numSourceVerts; i++ ) {
			tri->verts[i].Clear();
			tri->verts[i].st = texCoords[i];
		}
	}

	const idVec4 *weights = scaledWeights;
	if ( ent->burnedParts & burnPart ) {
		const int facing = burnAcross == 0 ? ent->burnPositiveX : ent->burnPositiveY;
		weights = burnWeights[(facing & burnPart) != 0];
		// A head sharing its torso surface retains the surrounding skin and its projected scorch.
		if ( burnPart != MODEL_BURN_INTEGRATED_HEAD && !(ent->plasmaBurns & burnPart) )
			surf->shader = burnMaterial;
	}
	// Both guns and the backpack share a material, even in the HD pack.
	// Only the two forearms and their metal collars receive soot. Leave
	// the skin, the hoses, the backpack and any plasma burn override alone.
	tri->surfaceDarkening = 0;
	const int arm = corpseParent ? corpseParent : corpsePart;
	if ( (arm == 2 || arm == 4) && woundCap == NO_CAP && surf->shader == shader ) {
		const float soot = ent->shaderParms[arm == 2 ? SHADERPARM_MD5_WEAR_LEFT : SHADERPARM_MD5_WEAR_RIGHT];
		if ( soot > 0.0f && !idStr::IcmpPath( shader->GetName(), "models/monsters/mancubus/mancubus_metal" ) ) {
			const float strength = corpseParent ? 1.0f : 0.65f;
			tri->surfaceDarkening = idMath::ClampInt( 0, 255, int(255.0f * strength * soot + 0.5f) );
		}
	}
	if ( ent->shaderParms[ SHADERPARM_MD5_SKINSCALE ] != 0.0f ) {
		TransformScaledVerts( tri->verts, entJoints, ent->shaderParms[ SHADERPARM_MD5_SKINSCALE ], weights );
	} else {
		TransformVerts( tri->verts, entJoints, weights );
	}

	if ( mirrorY ) {
		for ( int v = 0; v < texCoords.Num(); ++v ) tri->verts[v].xyz.y = -tri->verts[v].xyz.y;
	}

	// A negative wear value is the missing-panel mask on a security vest.
	// Recess the padded layer without opening the silhouette or changing
	// triangle IDs used by existing wounds, decals and saved ragdolls.
	if ( vest.Num() && ent->shaderParms[SHADERPARM_MD5_WEAR_LEFT] < 0 ) {
		const int panels = -int(ent->shaderParms[SHADERPARM_MD5_WEAR_LEFT]);
		const idVec3 inward=vestInward*entJoints[vestJoint].ToMat3();
		for ( int v=0; v<vest.Num(); ++v ) {
			const vestVertex_t &point=vest[v];
			if ( panels & point.panel ) tri->verts[point.index].xyz+=inward*point.depth;
		}
	}
	// replicate the mirror seam vertexes
	base = deformInfo->numOutputVerts - deformInfo->numMirroredVerts;
	for ( i = 0; i < deformInfo->numMirroredVerts; i++ ) {
		tri->verts[base + i] = tri->verts[deformInfo->mirroredVerts[i]];
	}

	R_BoundTriSurf( tri );

	// If a surface is going to be have a lighting interaction generated, it will also have to call
	// R_DeriveTangents() to get normals, tangents, and face planes.  If it only
	// needs shadows generated, it will only have to generate face planes.  If it only
	// has ambient drawing, or is culled, no additional work will be necessary
	if ( !r_useDeferredTangents.GetBool() ) {
		// set face planes, vertex normals, tangents
		R_DeriveTangents( tri );
	}
}

/*
====================
idMD5Mesh::CalcBounds
====================
*/
idBounds idMD5Mesh::CalcBounds( const idJointMat *entJoints ) {
	idBounds	bounds;
	bool onStack;
	idDrawVert *verts = (idDrawVert*)Mem_MallocA( texCoords.Num()*sizeof(idDrawVert), onStack );

	TransformVerts( verts, entJoints, scaledWeights );

	SIMDProcessor->MinMax( bounds[0], bounds[1], verts, texCoords.Num() );

	Mem_FreeA( verts, onStack );

	return bounds;
}

/*
====================
idMD5Mesh::NearestJoint
====================
*/
int idMD5Mesh::NearestJoint( int a, int b, int c ) const {
	int i, bestJoint, vertNum, weightVertNum;
	float bestWeight;

	// duplicated vertices might not have weights
	if ( a >= 0 && a < texCoords.Num() ) {
		vertNum = a;
	} else if ( b >= 0 && b < texCoords.Num() ) {
		vertNum = b;
	} else if ( c >= 0 && c < texCoords.Num() ) {
		vertNum = c;
	} else {
		// all vertices are duplicates which shouldn't happen
		return 0;
	}

	// find the first weight for this vertex
	weightVertNum = 0;
	for( i = 0; weightVertNum < vertNum; i++ ) {
		weightVertNum += weightIndex[i*2+1];
	}

	// get the joint for the largest weight
	bestWeight = scaledWeights[i].w;
	bestJoint = weightIndex[i*2+0] / sizeof( idJointMat );
	for( ; ; i++ ) {
		if ( scaledWeights[i].w > bestWeight ) {
			bestWeight = scaledWeights[i].w;
			bestJoint = weightIndex[i*2+0] / sizeof( idJointMat );
		}
		if ( weightIndex[i*2+1] ) break;
	}
	return bestJoint;
}

/*
====================
idMD5Mesh::NumVerts
====================
*/
int idMD5Mesh::NumVerts( void ) const {
	return texCoords.Num();
}

/*
====================
idMD5Mesh::NumTris
====================
*/
int	idMD5Mesh::NumTris( void ) const {
	return numTris;
}

/*
====================
idMD5Mesh::NumWeights
====================
*/
int	idMD5Mesh::NumWeights( void ) const {
	return numWeights;
}

/***********************************************************************

	idRenderModelMD5

***********************************************************************/

/*
====================
idRenderModelMD5::ParseJoint
====================
*/
void idRenderModelMD5::ParseJoint( idLexer &parser, idMD5Joint *joint, idJointQuat *defaultPose ) {
	idToken	token;
	int		num;

	//
	// parse name
	//
	parser.ReadToken( &token );
	joint->name = token;

	//
	// parse parent
	//
	num = parser.ParseInt();
	if ( num < 0 ) {
		joint->parent = NULL;
	} else {
		if ( num >= joint - joints.Ptr() ) {
			parser.Error( "Invalid parent for joint '%s'", joint->name.c_str() );
		}
		joint->parent = &joints[ num ];
	}

	//
	// parse default pose
	//
	parser.Parse1DMatrix( 3, defaultPose->t.ToFloatPtr() );
	parser.Parse1DMatrix( 3, defaultPose->q.ToFloatPtr() );
	defaultPose->q.w = defaultPose->q.CalcW();
}

/*
====================
idRenderModelMD5::InitFromFile
====================
*/
void idRenderModelMD5::InitFromFile( const char *fileName ) {
	name = fileName;
	const char *partition = "models/remake/gore/";
	bloodModelName = name;
	if ( !idStr::Icmpn( fileName, partition, idStr::Length(partition) ) ) {
		bloodModelName = "models/md5/";
		bloodModelName += fileName + idStr::Length(partition);
	}
	LoadModel();
}

/*
====================
idRenderModelMD5::LoadModel

used for initial loads, reloadModel, and reloading the data of purged models
Upon exit, the model will absolutely be valid, but possibly as a default model
====================
*/
void idRenderModelMD5::LoadModel() {
	int			version;
	int			i;
	int			num;
	int			parentNum;
	idToken		token;
	idLexer		parser( LEXFL_ALLOWPATHNAMES | LEXFL_NOSTRINGESCAPECHARS );
	idJointQuat	*pose;
	idMD5Joint	*joint;
	idJointMat *poseMat3;

	if ( !purged ) {
		PurgeModel();
	}
	purged = false;
	capSurfaceBase = 0;

	const char *sourcePath = !name.Icmp( escortMarine ) ? escortRig : name.c_str();
	if ( !parser.LoadFile( sourcePath ) ) {
		MakeDefaultModel();
		return;
	}

	parser.ExpectTokenString( MD5_VERSION_STRING );
	version = parser.ParseInt();

	if ( version != MD5_VERSION ) {
		parser.Error( "Invalid version %d.  Should be version %d\n", version, MD5_VERSION );
	}

	//
	// skip commandline
	//
	parser.ExpectTokenString( "commandline" );
	parser.ReadToken( &token );

	// parse num joints
	parser.ExpectTokenString( "numJoints" );
	num  = parser.ParseInt();
	if ( num < 0 ) parser.Error( "Invalid joint count: %d", num );
	joints.SetGranularity( 1 );
	joints.SetNum( num );
	defaultPose.SetGranularity( 1 );
	defaultPose.SetNum( num );
	poseMat3 = ( idJointMat * )_alloca16( num * sizeof( *poseMat3 ) );

	// parse num meshes
	parser.ExpectTokenString( "numMeshes" );
	num = parser.ParseInt();
	if ( num < 0 ) {
		parser.Error( "Invalid size: %d", num );
	}
	meshes.SetGranularity( 1 );
	if ( parser.CheckTokenString( "goreCapLayout" ) ) {
		const int revision = parser.ParseInt();
		if ( revision < 1 || revision > 32767 || num > 65536 ) parser.Error( "Invalid corpse cap layout" );
		capSurfaceBase = revision << 16;
	}

	//
	// parse joints
	//
	parser.ExpectTokenString( "joints" );
	parser.ExpectTokenString( "{" );
	pose = defaultPose.Ptr();
	joint = joints.Ptr();
	for( i = 0; i < joints.Num(); i++, joint++, pose++ ) {
		ParseJoint( parser, joint, pose );
		poseMat3[ i ].SetRotation( pose->q.ToMat3() );
		poseMat3[ i ].SetTranslation( pose->t );
		if ( joint->parent ) {
			parentNum = joint->parent - joints.Ptr();
			pose->q = ( poseMat3[ i ].ToMat3() * poseMat3[ parentNum ].ToMat3().Transpose() ).ToQuat();
			pose->t = ( poseMat3[ i ].ToVec3() - poseMat3[ parentNum ].ToVec3() ) * poseMat3[ parentNum ].ToMat3().Transpose();
		}
	}
	parser.ExpectTokenString( "}" );

	// Every attached light, muzzle and wound can query several bones per
	// frame. Build once, in reverse so duplicated names still resolve to
	// the first joint in the file. Mesh parsing itself uses this index.
	jointNames.Clear( idMath::CeilPowerOfTwo( Max( 8, joints.Num() * 2 ) ), joints.Num() );
	for ( i = joints.Num() - 1; i >= 0; --i ) {
		jointNames.Add( idStr::IHash( joints[i].name.c_str() ), i );
	}

	// Read all uniform surfaces, including arms and shadows split out by
	// HD packs. Retain the gun and flashes from the original animated rig.
	idLexer uniform( LEXFL_ALLOWPATHNAMES | LEXFL_NOSTRINGESCAPECHARS );
	idList<int> links;
	int extra = 0;
	const bool marine = !name.Icmp( escortMarine ) && ReadMarineUniform( uniform, *this, links, extra );
	if ( !marine ) extra = 0;
	if ( extra && num > 65536 ) parser.Error( "Invalid escort mesh count" );
	meshes.SetNum( num + extra );
	int used = 0;
	for( i = 0; i < num; i++ ) {
		parser.ExpectTokenString( "mesh" );
		if ( meshes[used].ParseMesh( parser, defaultPose.Num(), poseMat3, mirrorY, *this, NULL, marine ) ) ++used;
	}
	for ( i = 0; i < extra; ++i ) {
		uniform.ExpectTokenString( "mesh" );
		meshes[used++].ParseMesh( uniform, defaultPose.Num(), poseMat3, mirrorY, *this, &links, false );
	}
	meshes.SetNum( used, false );

	//
	// calculate the bounds of the model
	//
	BuildBloodRemap( parser );
	if ( capSurfaceBase || name.Find( "/heads/", false ) >= 0 || name.Find( "/zheads/", false ) >= 0 ) BuildBurnShapes( poseMat3 );
	CalculateBounds( poseMat3 );

	// set the timestamp for reloadmodels
	fileSystem->ReadFile( sourcePath, NULL, &timeStamp );
}

/*
==============
idRenderModelMD5::Print
==============
*/
void idRenderModelMD5::Print() const {
	const idMD5Mesh	*mesh;
	int			i;

	common->Printf( "%s\n", name.c_str() );
	common->Printf( "Dynamic model.\n" );
	common->Printf( "Generated smooth normals.\n" );
	common->Printf( "    verts  tris weights material\n" );
	int	totalVerts = 0;
	int	totalTris = 0;
	int	totalWeights = 0;
	for( mesh = meshes.Ptr(), i = 0; i < meshes.Num(); i++, mesh++ ) {
		totalVerts += mesh->NumVerts();
		totalTris += mesh->NumTris();
		totalWeights += mesh->NumWeights();
		common->Printf( "%2i: %5i %5i %7i %s\n", i, mesh->NumVerts(), mesh->NumTris(), mesh->NumWeights(), mesh->shader->GetName() );
	}
	common->Printf( "-----\n" );
	common->Printf( "%4i verts.\n", totalVerts );
	common->Printf( "%4i tris.\n", totalTris );
	common->Printf( "%4i weights.\n", totalWeights );
	common->Printf( "%4i joints.\n", joints.Num() );
}

/*
==============
idRenderModelMD5::List
==============
*/
void idRenderModelMD5::List() const {
	int			i;
	const idMD5Mesh	*mesh;
	int			totalTris = 0;
	int			totalVerts = 0;

	for( mesh = meshes.Ptr(), i = 0; i < meshes.Num(); i++, mesh++ ) {
		totalTris += mesh->numTris;
		totalVerts += mesh->NumVerts();
	}
	common->Printf( " %4ik %3i %4i %4i %s(MD5)", Memory()/1024, meshes.Num(), totalVerts, totalTris, Name() );

	if ( defaulted ) {
		common->Printf( " (DEFAULTED)" );
	}

	common->Printf( "\n" );
}

/*
====================
idRenderModelMD5::CalculateBounds
====================
*/
void idRenderModelMD5::CalculateBounds( const idJointMat *entJoints ) {
	int			i;
	idMD5Mesh	*mesh;

	bounds.Clear();
	for( mesh = meshes.Ptr(), i = 0; i < meshes.Num(); i++, mesh++ ) {
		bounds.AddBounds( mesh->CalcBounds( entJoints ) );
	}
}

/*
====================
idRenderModelMD5::Bounds

This calculates a rough bounds by using the joint radii without
transforming all the points
====================
*/
idBounds idRenderModelMD5::Bounds( const renderEntity_t *ent ) const {
#if 0
	// we can't calculate a rational bounds without an entity,
	// because joints could be positioned to deform it into an
	// arbitrarily large shape
	if ( !ent ) {
		common->Error( "idRenderModelMD5::Bounds: called without entity" );
	}
#endif

	if ( !ent ) {
		// this is the bounds for the reference pose
		return bounds;
	}

	if ( ent->mirroredWeapon ) {
		idBounds reflected = ent->bounds;
		reflected[0].y = -ent->bounds[1].y;
		reflected[1].y = -ent->bounds[0].y;
		return reflected;
	}
	return ent->bounds;
}

/*
====================
idRenderModelMD5::DrawJoints
====================
*/
void idRenderModelMD5::DrawJoints( const renderEntity_t *ent, const struct viewDef_s *view ) const {
	int					i;
	int					num;
	idVec3				pos;
	const idJointMat	*joint;
	const idMD5Joint	*md5Joint;
	int					parentNum;

	num = ent->numJoints;
	joint = ent->joints;
	md5Joint = joints.Ptr();
	for( i = 0; i < num; i++, joint++, md5Joint++ ) {
		pos = ent->origin + joint->ToVec3() * ent->axis;
		if ( md5Joint->parent ) {
			parentNum = md5Joint->parent - joints.Ptr();
			session->rw->DebugLine( colorWhite, ent->origin + ent->joints[ parentNum ].ToVec3() * ent->axis, pos );
		}

		session->rw->DebugLine( colorRed,	pos, pos + joint->ToMat3()[ 0 ] * 2.0f * ent->axis );
		session->rw->DebugLine( colorGreen,	pos, pos + joint->ToMat3()[ 1 ] * 2.0f * ent->axis );
		session->rw->DebugLine( colorBlue,	pos, pos + joint->ToMat3()[ 2 ] * 2.0f * ent->axis );
	}

	idBounds bounds;

	bounds.FromTransformedBounds( ent->bounds, vec3_zero, ent->axis );
	session->rw->DebugBounds( colorMagenta, bounds, ent->origin );

	if ( ( r_jointNameScale.GetFloat() != 0.0f ) && ( bounds.Expand( 128.0f ).ContainsPoint( view->renderView.vieworg - ent->origin ) ) ) {
		idVec3	offset( 0, 0, r_jointNameOffset.GetFloat() );
		float	scale;

		scale = r_jointNameScale.GetFloat();
		joint = ent->joints;
		num = ent->numJoints;
		for( i = 0; i < num; i++, joint++ ) {
			pos = ent->origin + joint->ToVec3() * ent->axis;
			session->rw->DrawText( joints[ i ].name, pos + offset, scale, colorWhite, view->renderView.viewaxis, 1 );
		}
	}
}

// Frozen detached pelvis. Form two uneven loops rooted below the actual
// waist cap, in the same model space as the legs. They share the original
// cut material and the piece's single rigid body and survive pose restores.
static srfTriangles_t *BuildWaistLoops( const srfTriangles_t &cap, idVec3 up ) {
	if ( cap.numVerts<4 || up.Normalize()<.01f ) return NULL;
	const idVec3 center=cap.bounds.GetCenter();
	idVec3 x,y;
	up.NormalVectors(x,y);
	float radius=0;
	for ( int i=0; i<cap.numVerts; ++i ) {
		const idVec3 p=cap.verts[i].xyz-center;
		radius=Max(radius,(p-up*(p*up)).Length());
	}
	radius=idMath::ClampFloat(4.0f,11.0f,radius);
	const int spans=22, edges=8, loops=2;
	srfTriangles_t *tri=R_AllocStaticTriSurf();
	tri->numVerts=loops*(spans+1)*(edges+1);
	tri->numIndexes=loops*spans*edges*6;
	R_AllocStaticTriSurfVerts(tri,tri->numVerts);
	R_AllocStaticTriSurfIndexes(tri,tri->numIndexes);
	int index=0, vertex=0;
	for ( int lane=0; lane<loops; ++lane ) {
		const float side=lane ? -1.0f : 1.0f;
		auto path = [&](float t) {
			const float s=idMath::Sin(idMath::PI*t);
			const float a=idMath::TWO_PI*t;
			const float u=.34f*idMath::Cos(a+.42f*side)+.17f*side;
			const float v=side*(.29f+.27f*idMath::Sin(a))+.15f*idMath::Cos(a);
			const float h=-.21f+(.60f+.13f*side)*s+.16f*idMath::Sin(2*a+.55f*side);
			return center+radius*(x*u+y*v+up*h);
		};
		idVec3 normal=x;
		for ( int j=0; j<=spans; ++j ) {
			const float t=float(j)/spans;
			const idVec3 c=path(t);
			idVec3 tangent=path(t+.002f)-path(t-.002f);
			tangent.Normalize();
			normal-=tangent*(tangent*normal);
			idVec3 v;
			if ( normal.Normalize()<.001f ) tangent.NormalVectors(normal,v);
			v=tangent.Cross(normal);
			const float width=radius*(.117f+.016f*idMath::Sin(t*21+side)+.011f*side);
			for ( int k=0; k<=edges; ++k ) {
				float sn,cs;
				idMath::SinCos(idMath::TWO_PI*(float(k%edges)/edges),sn,cs);
				idDrawVert &vert=tri->verts[vertex];
				vert.Clear();
				vert.xyz=c+(cs*normal+sn*v)*width;
				vert.st.Set(.03f+.94f*t,.08f+.84f*float(k)/edges);
				vert.SetColor(0xffffffff);
				if ( j<spans && k<edges ) {
					const int next=vertex+edges+1;
					tri->indexes[index++]=vertex;
					tri->indexes[index++]=next;
					tri->indexes[index++]=next+1;
					tri->indexes[index++]=vertex;
					tri->indexes[index++]=next+1;
					tri->indexes[index++]=vertex+1;
				}
				++vertex;
			}
		}
	}
	R_CleanupTriangles(tri,true,false,false);
	return tri;
}

idRenderModel *idRenderModelMD5::InstantiateDynamicModel( const struct renderEntity_s *ent, const struct viewDef_s *view, idRenderModel *cachedModel ) {
	return BuildSnapshot( ent, view, cachedModel, false );
}

// Keep the joint palette (including collapsed jaws), missing limbs and hanging
// parts identical to the visible actor. The caller owns this transient mesh.
idRenderModel *idRenderModelMD5::InstantiateContactModel( const renderEntity_t *ent ) {
	return BuildSnapshot( ent, NULL, NULL, true );
}

idRenderModel *idRenderModelMD5::BuildSnapshot( const renderEntity_t *ent, const struct viewDef_s *view, idRenderModel *cachedModel, bool contactOnly ) {
	if ( ent && ent->mirroredWeapon && !mirrorY ) {
		if ( !mirroredModel ) {
			mirroredModel = new idRenderModelMD5;
			mirroredModel->mirrorY = true;
			mirroredModel->InitFromFile( Name() );
		}
		return mirroredModel->BuildSnapshot( ent, view, cachedModel, contactOnly );
	}

	int					i, surfaceNum;
	idMD5Mesh			*mesh;
	idRenderModelStatic	*staticModel;

	if ( cachedModel && !r_useCachedDynamicModels.GetBool() ) {
		delete cachedModel;
		cachedModel = NULL;
	}

	const int partMask=int(ent->shaderParms[SHADERPARM_MD5_CORPSE_PARTS]);
	const bool cutEnds=partMask && meshes.Num() && (meshes[0].corpsePart>=0 || meshes[meshes.Num()-1].corpsePart>0);
	const bool wounded = cutEnds || ( (ent->hangingParts || ent->burnedParts || ent->HasTorsoWound() || ent->skull[0].stage || ent->skull[1].stage) &&
	                     ent->shaderParms[SHADERPARM_MD5_CORPSE_PARTS] >= 0 );
	idWoundedMD5Snapshot *woundSnapshot = dynamic_cast<idWoundedMD5Snapshot *>( cachedModel );
	if ( cachedModel && ((wounded && !woundSnapshot) || (woundSnapshot && woundSnapshot->sourceModel != this)) ) {
		delete cachedModel;
		cachedModel = NULL;
		woundSnapshot = NULL;
	}
	if ( purged ) {
		if ( woundSnapshot ) woundSnapshot->Invalidate();
		common->DWarning( "model %s instantiated while purged", Name() );
		LoadModel();
	}

	if ( !ent->joints ) {
		common->Printf( "idRenderModelMD5::InstantiateDynamicModel: NULL joints on renderEntity for '%s'\n", Name() );
		delete cachedModel;
		return NULL;
	} else if ( ent->numJoints != joints.Num() ) {
		common->Printf( "idRenderModelMD5::InstantiateDynamicModel: renderEntity has different number of joints than model for '%s'\n", Name() );
		delete cachedModel;
		return NULL;
	}

	tr.pc.c_generateMd5++;

	if ( cachedModel ) {
		assert( dynamic_cast<idRenderModelStatic *>(cachedModel) != NULL );
		assert( idStr::Icmp( cachedModel->Name(), MD5_SnapshotName ) == 0 );
		staticModel = static_cast<idRenderModelStatic *>(cachedModel);
		const int now=view?view->renderView.time:tr.primaryRenderView.time;
		bool hinge=false;
		if ( wounded ) for ( const auto &site:ent->skull ) if (site.stage==4 && now>=site.opened && now-site.opened<2600) hinge=true;
		if(woundSnapshot && !hinge && wounded) {
			for(int k=0;k<2;++k) if(ent->skull[k].stage==4) {
				const tissueMotion_t &jaw=woundSnapshot->swing[2+k];
				if(jaw.last>=0 && now-jaw.last<=138 &&
				   (jaw.velocity.LengthSqr()>.28f || jaw.displacement.LengthSqr()>.0009f)) hinge=true;
			}
		}
		// A resting ragdoll can stop submitting new poses before loose tissue
		// settles. Only invalidate at 40 Hz, never for a second mirror view.
		if ( woundSnapshot && wounded && !hinge ) {
			const auto mobile=[now](const tissueMotion_t &m) {
				return m.last>=0 && now-m.last>=25 && now-m.last<=168 &&
					(m.velocity.LengthSqr()>1.f || m.displacement.LengthSqr()>.0025f);
			};
			hinge=mobile(woundSnapshot->swing[0]) || mobile(woundSnapshot->swing[1]);
			if ( ent->hangingParts ) for ( int j=0;!hinge && j<woundSnapshot->torn.Num();++j )
				hinge=mobile(woundSnapshot->torn[j]);
		}
		if ( woundSnapshot && wounded && !hinge && !r_showSkel.GetInteger() && woundSnapshot->Matches(*this, *ent) ) return staticModel;
		if ( woundSnapshot ) woundSnapshot->Invalidate();
	} else {
		if ( wounded && !contactOnly ) woundSnapshot = new idWoundedMD5Snapshot( this );
		staticModel = woundSnapshot ? woundSnapshot : new idRenderModelStatic;
		staticModel->InitEmpty( MD5_SnapshotName );
	}

	staticModel->bounds.Clear();

	if ( r_showSkel.GetInteger() ) {
		if ( ( view != NULL ) && ( !r_skipSuppress.GetBool() || !ent->suppressSurfaceInViewID || ( ent->suppressSurfaceInViewID != view->renderView.viewID ) ) ) {
			// only draw the skeleton
			DrawJoints( ent, view );
		}

		if ( r_showSkel.GetInteger() > 1 ) {
			// turn off the model when showing the skeleton
			staticModel->InitEmpty( MD5_SnapshotName );
			return staticModel;
		}
	}

	if ( (ent->burnedParts&MODEL_BURN_FRAME) && partMask>=0 && PoseAshFrame(*staticModel,*ent) ) {
		if ( woundSnapshot ) woundSnapshot->Remember(*this,*ent);
		return staticModel;
	}

	// A Revenant's first two part bits belong to its pods. Collapse only the
	// head weights into the neck, leaving the AF, attachments and both pods alone.
	const idJointMat *palette=ent->joints;
	bool skullLost=false;
	for ( int k=0; wounded && k<2; ++k ) {
		const renderSkullCut_t &site=ent->skull[k];
		if ( (site.stage!=9 && site.stage!=6 && site.stage!=4) || site.joint<0 || site.joint>=ent->numJoints ) continue;
		const int jaw=GetJointHandle("Jaw"), head=GetJointHandle("Head");
		if ( jaw<0 || head<0 || jaw>=ent->numJoints || head>=ent->numJoints ) continue;
		if ( site.stage==9 && GetJointHandle("l_gun")==INVALID_JOINT ) continue;
		idJointMat *cut=(idJointMat *)_alloca16(ent->numJoints*sizeof(idJointMat));
		memcpy(cut,palette,ent->numJoints*sizeof(idJointMat));
		const idJointMat &base=ent->joints[site.joint];
		const idVec3 anchor=site.stage==9 ? base.ToVec3()+base*site.point : ent->joints[jaw].ToVec3();
		auto close=[&](int j) {
			if ( j<0 || j>=ent->numJoints ) return;
			cut[j].SetTranslation(anchor);
			cut[j].SetRotation(ent->joints[j].ToMat3()*.045f);
		};
		if ( site.stage==9 ) {
			skullLost=true;
			close(head); close(GetJointHandle("Head_tracking"));
		} else if ( site.stage==6 ) close(GetJointHandle("Chin"));
		close(jaw);
		palette=cut;
	}

	// create all the surfaces
	for( mesh = meshes.Ptr(), i = 0; i < meshes.Num(); i++, mesh++ ) {
		// avoid deforming the surface if it will be a nodraw due to a skin remapping
		// FIXME: may have to still deform clipping hulls
		const idMaterial *shader = mesh->shader;

		shader = R_RemapShaderBySkin( shader, ent->customSkin, ent->customShader );

		// Old gore packs may have cut a flame billboard along with the body.
		// Never submit a partial quad to the sprite/tube deformer. Keep the
		// rest of the model (and any intact effects) visible on both halves.
		if ( mesh->corpsePart >= 0 && shader &&
		     ( shader->Deform() == DFRM_SPRITE || shader->Deform() == DFRM_TUBE ) ) {
			const deformInfo_t &info = *mesh->deformInfo;
			if ( (info.numOutputVerts & 3) || info.numIndexes != (info.numOutputVerts / 4) * 6 ) {
				staticModel->DeleteSurfaceWithId( i );
				continue;
			}
		}

		const bool drawPart = VisiblePart( *mesh, *ent ) && !(skullLost && shader && idStr::FindText(shader->GetName(),"/reye",false)>=0);
		if ( !drawPart || !shader || ( !shader->IsDrawn() && !shader->SurfaceCastsShadow() ) ) {
			staticModel->DeleteSurfaceWithId( i );

			continue;
		}

		modelSurface_t *surf;

		if ( staticModel->FindSurfaceWithId( i, surfaceNum ) ) {

			surf = &staticModel->surfaces[surfaceNum];
		} else {

			// Remove Overlays before adding new surfaces
			idRenderModelOverlay::RemoveOverlaySurfacesFromModel( staticModel );

			surf = &staticModel->surfaces.Alloc();
			surf->geometry = NULL;
			surf->shader = NULL;
			surf->id = i;
		}

		mesh->UpdateSurface( ent, palette, surf, mirrorY );

		staticModel->bounds.AddPoint( surf->geometry->bounds[0] );
		staticModel->bounds.AddPoint( surf->geometry->bounds[1] );
	}

	const int bodyPart=-int(ent->shaderParms[SHADERPARM_MD5_CORPSE_PARTS]);
	if ( bodyPart>0 && (bodyPart&MODEL_BLAST_WAIST) && (bodyPart&MODEL_IMP_WAIST) ) {
		const int surfaceId=meshes.Num()+WOUND_TYPE_COUNT;
		int slot;
		if ( !staticModel->FindSurfaceWithId(surfaceId,slot) ) {
			const jointHandle_t waist=GetJointHandle("waist")>=0 ? GetJointHandle("waist") : GetJointHandle("spine_1");
			const jointHandle_t chest=GetJointHandle("chest")>=0 ? GetJointHandle("chest") : GetJointHandle("spine_4");
			const modelSurface_t *cap=NULL;
			for ( int j=0; j<meshes.Num(); ++j ) {
				if ( meshes[j].corpsePart!=MODEL_IMP_WAIST || meshes[j].woundCap!=idMD5Mesh::PIECE_CAP ||
				     !staticModel->FindSurfaceWithId(j,slot) ) continue;
				const modelSurface_t *s=staticModel->Surface(slot);
				if ( s->geometry && (!cap || s->geometry->numVerts>cap->geometry->numVerts) ) cap=s;
			}
			if ( cap && waist>=0 && chest>=0 ) {
				modelSurface_t tissue={};
				tissue.id=surfaceId;
				tissue.shader=cap->shader;
				tissue.geometry=BuildWaistLoops(*cap->geometry,ent->joints[chest].ToVec3()-ent->joints[waist].ToVec3());
				if ( tissue.geometry ) {
					idRenderModelOverlay::RemoveOverlaySurfacesFromModel(staticModel);
					staticModel->AddSurface(tissue);
				}
			}
		}
		if ( staticModel->FindSurfaceWithId(surfaceId,slot) )
			staticModel->bounds.AddBounds(staticModel->Surface(slot)->geometry->bounds);
	}
	if ( contactOnly ) {
		if ( ent->hangingParts ) PoseHangingParts( *staticModel, *ent );
		return staticModel;
	}
	if ( woundSnapshot ) {
		if ( ent->hangingParts && !woundSnapshot->torn.Num() ) {
			woundSnapshot->torn.SetGranularity(9);
			woundSnapshot->torn.SetNum(9);
		}
		PoseHangingParts(*staticModel,*ent,woundSnapshot->torn.Ptr(),view ? view->renderView.time : tr.primaryRenderView.time);
	}
	UpdateBloodSurface( staticModel, ent );
	if ( woundSnapshot ) {
		if ( partMask>=0 ) {
			UpdateTorsoWounds( *staticModel, *ent, woundSnapshot->swing, view ? view->renderView.time : tr.primaryRenderView.time );
			UpdateBurnInteriors( *staticModel, *ent );
		}
	}
	if ( woundSnapshot && wounded && !r_showSkel.GetInteger() ) woundSnapshot->Remember( *this, *ent );
	return staticModel;
}

/*
====================
idRenderModelMD5::IsDynamicModel
====================
*/
dynamicModel_t idRenderModelMD5::IsDynamicModel() const {
	return DM_CACHED;
}

/*
====================
idRenderModelMD5::NumJoints
====================
*/
int idRenderModelMD5::NumJoints( void ) const {
	return joints.Num();
}

/*
====================
idRenderModelMD5::GetJoints
====================
*/
const idMD5Joint *idRenderModelMD5::GetJoints( void ) const {
	return joints.Ptr();
}

/*
====================
idRenderModelMD5::GetDefaultPose
====================
*/
const idJointQuat *idRenderModelMD5::GetDefaultPose( void ) const {
	return defaultPose.Ptr();
}

/*
====================
idRenderModelMD5::GetJointHandle
====================
*/
jointHandle_t idRenderModelMD5::GetJointHandle( const char *name ) const {
	if ( !name || !joints.Num() ) return INVALID_JOINT;
	for ( int i = jointNames.First( idStr::IHash( name ) ); i >= 0; i = jointNames.Next( i ) ) {
		if ( idStr::Icmp( joints[i].name.c_str(), name ) == 0 ) {
			return ( jointHandle_t )i;
		}
	}

	return INVALID_JOINT;
}

/*
=====================
idRenderModelMD5::GetJointName
=====================
*/
const char *idRenderModelMD5::GetJointName( jointHandle_t handle ) const {
	if ( ( handle < 0 ) || ( handle >= joints.Num() ) ) {
		return "<invalid joint>";
	}

	return joints[ handle ].name;
}

/*
====================
idRenderModelMD5::NearestJoint
====================
*/
int idRenderModelMD5::BodyCapPart( int surfaceId ) const {
	if ( surfaceId < 0 || surfaceId >= meshes.Num() ) return 0;
	const idMD5Mesh &part = meshes[surfaceId];
	return part.corpsePart > 0 && part.woundCap != idMD5Mesh::NO_CAP && part.woundCap != idMD5Mesh::PIECE_CAP ? part.corpsePart : 0;
}

int idRenderModelMD5::NearestJoint( int surfaceId, int a, int b, int c ) const {
	// The snapshot surface ID stays stable when skins or missing parts hide other meshes.
	if ( surfaceId < 0 || surfaceId >= meshes.Num() ) return INVALID_JOINT;
	return meshes[surfaceId].NearestJoint( a, b, c );
}

/*
====================
idRenderModelMD5::TouchData

models that are already loaded at level start time
will still touch their materials to make sure they
are kept loaded
====================
*/
void idRenderModelMD5::TouchData() {
	idMD5Mesh	*mesh;
	int			i;

	for( mesh = meshes.Ptr(), i = 0; i < meshes.Num(); i++, mesh++ ) {
		declManager->FindMaterial( mesh->shader->GetName() );
	}
}

/*
===================
idRenderModelMD5::PurgeModel

frees all the data, but leaves the class around for dangling references,
which can regenerate the data with LoadModel()
===================
*/
void idRenderModelMD5::PurgeModel() {
	delete mirroredModel;
	mirroredModel = NULL;
	purged = true;
	bloodRemap.Clear();
	jointNames.Free();
	joints.Clear();
	defaultPose.Clear();
	meshes.Clear();
}

/*
===================
idRenderModelMD5::Memory
===================
*/
int	idRenderModelMD5::Memory() const {
	int		total, i;

	total = sizeof( *this ) + ( mirroredModel ? mirroredModel->Memory() : 0 );
	total += joints.MemoryUsed() + jointNames.Allocated() + defaultPose.MemoryUsed() + meshes.MemoryUsed();
	total += bloodModelName.DynamicMemoryUsed() + bloodRemap.Allocated();
	for ( i = 0; i < bloodRemap.Num(); ++i ) total += bloodRemap[i].Allocated();

	// count up strings
	for ( i = 0; i < joints.Num(); i++ ) {
		total += joints[i].name.DynamicMemoryUsed();
	}

	// count up meshes
	for ( i = 0 ; i < meshes.Num() ; i++ ) {
		const idMD5Mesh *mesh = &meshes[i];

		total += mesh->sourceTriangles.Allocated();
		total += mesh->burnHeadIndexes.Allocated();
		total += mesh->weightBlockStarts.Allocated();
		total += mesh->texCoords.MemoryUsed() + mesh->numWeights * ( sizeof( mesh->scaledWeights[0] ) + sizeof( mesh->weightIndex[0] ) * 2 );
		if ( mesh->burnPart ) total += 2 * mesh->numWeights * sizeof(idVec4);

		// sum up deform info
		total += sizeof( mesh->deformInfo );
		total += R_DeformInfoMemoryUsed( mesh->deformInfo );
	}
	return total;
}
