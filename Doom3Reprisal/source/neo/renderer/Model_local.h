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

#ifndef __MODEL_LOCAL_H__
#define __MODEL_LOCAL_H__

#include "idlib/geometry/JointTransform.h"
#include "renderer/Model.h"

/*
===============================================================================

	Static model

===============================================================================
*/

class idRenderModelStatic : public idRenderModel {
public:
	// the inherited public interface
	static idRenderModel *		Alloc();

								idRenderModelStatic();
	virtual						~idRenderModelStatic();

	virtual void				InitFromFile( const char *fileName );
	virtual void				PartialInitFromFile( const char *fileName );
	virtual void				PurgeModel();
	virtual void				Reset() {};
	virtual void				LoadModel();
	virtual bool				IsLoaded() const;
	virtual void				SetLevelLoadReferenced( bool referenced );
	virtual bool				IsLevelLoadReferenced();
	virtual void				TouchData();
	virtual void				InitEmpty( const char *name );
	virtual void				AddSurface( modelSurface_t surface );
	virtual void				FinishSurfaces();
	virtual void				FreeVertexCache();
	virtual const char *		Name() const;
	virtual void				Print() const;
	virtual void				List() const;
	virtual int					Memory() const;
	virtual ID_TIME_T				Timestamp() const;
	virtual int					NumSurfaces() const;
	virtual int					NumBaseSurfaces() const;
	virtual const modelSurface_t *Surface( int surfaceNum ) const;
	virtual srfTriangles_t *	AllocSurfaceTriangles( int numVerts, int numIndexes ) const;
	virtual void				FreeSurfaceTriangles( srfTriangles_t *tris ) const;
	virtual srfTriangles_t *	ShadowHull() const;
	virtual bool				IsStaticWorldModel() const;
	virtual dynamicModel_t		IsDynamicModel() const;
	virtual bool				IsDefaultModel() const;
	virtual bool				IsReloadable() const;
	virtual idRenderModel *		InstantiateDynamicModel( const struct renderEntity_s *ent, const struct viewDef_s *view, idRenderModel *cachedModel );
	virtual int					NumJoints( void ) const;
	virtual const idMD5Joint *	GetJoints( void ) const;
	virtual jointHandle_t		GetJointHandle( const char *name ) const;
	virtual const char *		GetJointName( jointHandle_t handle ) const;
	virtual const idJointQuat *	GetDefaultPose( void ) const;
	virtual int					NearestJoint( int surfaceNum, int a, int b, int c ) const;
	virtual idBounds			Bounds( const struct renderEntity_s *ent ) const;
	virtual void				ReadFromDemoFile( class idDemoFile *f );
	virtual void				WriteToDemoFile( class idDemoFile *f );
	virtual float				DepthHack() const;

	void						MakeDefaultModel();

	bool						LoadASE( const char *fileName );
	bool						LoadLWO( const char *fileName );
	bool						LoadFLT( const char *fileName );
	bool						LoadMA( const char *filename );

	bool						ConvertASEToModelSurfaces( const struct aseModel_s *ase );
	bool						ConvertLWOToModelSurfaces( const struct st_lwObject *lwo );
	bool						ConvertMAToModelSurfaces (const struct maModel_s *ma );

	struct aseModel_s *			ConvertLWOToASE( const struct st_lwObject *obj, const char *fileName );

	bool						DeleteSurfaceWithId( int id );
	void						DeleteSurfacesWithNegativeId( void );
	bool						FindSurfaceWithId( int id, int &surfaceNum );

public:
	idList<modelSurface_t>		surfaces;
	idBounds					bounds;
	int							overlaysAdded;

protected:
	int							lastModifiedFrame;
	int							lastArchivedFrame;

	idStr						name;
	srfTriangles_t *			shadowHull;
	bool						isStaticWorldModel;
	bool						defaulted;
	bool						purged;					// eventually we will have dynamic reloading
	bool						fastLoad;				// don't generate tangents and shadow data
	bool						reloadable;				// if not, reloadModels won't check timestamp
	bool						levelLoadReferenced;	// for determining if it needs to be freed
	ID_TIME_T						timeStamp;

	static idCVar				r_mergeModelSurfaces;	// combine model surfaces with the same material
	static idCVar				r_slopVertex;			// merge xyz coordinates this far apart
	static idCVar				r_slopTexCoord;			// merge texture coordinates this far apart
	static idCVar				r_slopNormal;			// merge normals that dot less than this
};

/*
===============================================================================

	MD5 animated model

===============================================================================
*/

class idMD5Mesh {
	friend class				idRenderModelMD5;

public:
								idMD5Mesh();
								~idMD5Mesh();

	bool						ParseMesh( idLexer &parser, int numJoints, const idJointMat *joints, bool mirrorY, const idRenderModel &model, const idList<int> *jointMap, bool weaponOnly );
	void						UpdateSurface( const struct renderEntity_s *ent, const idJointMat *joints, modelSurface_t *surf, bool mirrorY );
	bool						BurnCap( const renderEntity_t &ent ) const;
	idBounds					CalcBounds( const idJointMat *joints );
	int							NearestJoint( int a, int b, int c ) const;
	int							NumVerts( void ) const;
	int							NumTris( void ) const;
	int							NumWeights( void ) const;

private:
	int							bloodSource; // original surface of a partitioned mesh
	idList<int>					sourceTriangles;
	int							corpsePart; // -1 on ordinary MD5s, zero for the torso
	int							corpseParent; // upper limb that also carries this surface
	enum capUse_t { NO_CAP, SHARED_CAP, BODY_CAP, PIECE_CAP };
	capUse_t					woundCap;
	const idMaterial *			capSkin; // source shell whose skin controls this cap
	idList<idVec2>				texCoords;			// texture coordinates
	idList<int>					weightBlockStarts;	// offsets into the packed weights for parallel skinning
	int							numWeights;			// number of weights
	idVec4 *					scaledWeights;		// joint weights
	idVec4 *burnWeights[2] = {}; // two shared bind-pose shapes for a burned region
	int burnPart = 0;
	const idMaterial *burnMaterial = NULL;
	int burnAcross = 0;
	idList<glIndex_t> burnHeadIndexes;
	idList<bool> burnHeadFaces; // original triangles covered by the integrated head tint
	struct vestVertex_t { int index, panel; float depth; };
	idList<vestVertex_t> vest;
	int vestJoint = -1;
	idVec3 vestInward;
	int *						weightIndex;		// pairs of: joint offset + bool true if next weight is for next vertex
	const idMaterial *			shader;				// material applied to mesh
	int							numTris;			// number of triangles
	struct deformInfo_s *		deformInfo;			// used to create srfTriangles_t from base frames and new vertexes


	void						TransformVerts( idDrawVert *verts, const idJointMat *joints, const idVec4 *weights );
	void						TransformScaledVerts( idDrawVert *verts, const idJointMat *joints, float scale, const idVec4 *weights );
};

struct md5TorsoCut_t;
// This state belongs to one posed, wounded instance, never the shared MD5.
struct tissueMotion_t {
	int last = -1;
	idVec3 anchor, displacement, velocity;
};

class idRenderModelMD5 : public idRenderModelStatic {
public:
	int                         BodyCapPart( int surfaceId ) const;
	idRenderModel *             InstantiateContactModel( const renderEntity_t *ent );
	virtual ~idRenderModelMD5() { delete mirroredModel; }
	virtual void				InitFromFile( const char *fileName );
	virtual dynamicModel_t		IsDynamicModel() const;
	virtual idBounds			Bounds( const struct renderEntity_s *ent ) const;
	virtual void				Print() const;
	virtual void				List() const;
	virtual void				TouchData();
	virtual void				PurgeModel();
	virtual void				LoadModel();
	virtual int					Memory() const;
	virtual idRenderModel *		InstantiateDynamicModel( const struct renderEntity_s *ent, const struct viewDef_s *view, idRenderModel *cachedModel );
	virtual int					NumJoints( void ) const;
	virtual const idMD5Joint *	GetJoints( void ) const;
	virtual jointHandle_t		GetJointHandle( const char *name ) const;
	virtual const char *		GetJointName( jointHandle_t handle ) const;
	virtual const idJointQuat *	GetDefaultPose( void ) const;
	virtual int					NearestJoint( int surfaceNum, int a, int b, int c ) const;

	void						ProjectBlood( const idRenderModel *snapshot, const idPlane planes[3], float depth, modelWoundType_t type, modelBlood_t &blood ) const;
	void						FilterBlood( const renderEntity_t &target, modelBlood_t &blood ) const;
	virtual bool				AnchorTorsoWound( const renderEntity_t &pose, renderTorsoWound_t &wound );

private:
	idRenderModel *             BuildSnapshot( const renderEntity_t *ent, const struct viewDef_s *view, idRenderModel *cachedModel, bool contactOnly );
	idRenderModelMD5 *mirroredModel = NULL;
	bool mirrorY = false;
	struct bloodRef_t { int mesh, triangle; };
	idStr						bloodModelName;
	int							capSurfaceBase; // namespaces cap-local blood hits when the cut topology changes
	idList<idList<bloodRef_t> >	bloodRemap;
	void						BuildBloodRemap( idLexer &parser );
	void						BuildBurnShapes( const idJointMat *bind );
	bool						BloodTriangle( const modelBloodTriangle_t &t, bloodRef_t &ref ) const;
	void                        PoseHangingParts( idRenderModelStatic &snapshot, const renderEntity_t &ent, tissueMotion_t *motion=NULL, int now=0 ) const;
	bool                        PoseAshFrame( idRenderModelStatic &snapshot, const renderEntity_t &ent ) const;
	bool						VisiblePart( const idMD5Mesh &mesh, const renderEntity_t &ent ) const;
	void						UpdateBloodSurface( idRenderModelStatic *snapshot, const renderEntity_t *ent ) const;
	void						UpdateTorsoWounds( idRenderModelStatic &snapshot, const renderEntity_t &ent, tissueMotion_t *motion, int now ) const;
	bool						PrepareTorsoCut( idRenderModelStatic &snapshot, const renderEntity_t &ent, const renderTorsoWound_t &wound,
							                 const idList<int> &skins, bool plasma, md5TorsoCut_t &cut ) const;
	void						UpdateBurnInteriors( idRenderModelStatic &snapshot, const renderEntity_t &ent ) const;
	bool						ChestSkin( const modelSurface_t &s, const renderEntity_t &ent ) const;
	bool						ChestAnchorFrame( idRenderModelStatic &snapshot, const renderEntity_t &ent, const renderTorsoWound_t &wound, idVec3 &center, idVec3 &normal, idVec3 &side ) const;
	idList<idMD5Joint>			joints;
	idHashIndex					jointNames; // local to this mesh, also for mirrored variants
	idList<idJointQuat>			defaultPose;
	idList<idMD5Mesh>			meshes;

	void						CalculateBounds( const idJointMat *joints );
	void						GetFrameBounds( const renderEntity_t *ent, idBounds &bounds ) const;
	void						DrawJoints( const renderEntity_t *ent, const struct viewDef_s *view ) const;
	void						ParseJoint( idLexer &parser, idMD5Joint *joint, idJointQuat *defaultPose );
};

/*
===============================================================================

	MD3 animated model

===============================================================================
*/

struct md3Header_s;
struct md3Surface_s;

struct silInfo_t {
	int numIndexes;
	int numSilEdges;
	glIndex_t* indexes;
	glIndex_t* silIndexes;
	silEdge_t* silEdges;
};

class idRenderModelMD3 : public idRenderModelStatic {
public:
	idRenderModelMD3();
	~idRenderModelMD3();

	virtual void				InitFromFile( const char *fileName );
	virtual dynamicModel_t		IsDynamicModel() const;
	virtual idRenderModel *		InstantiateDynamicModel( const struct renderEntity_s *ent, const struct viewDef_s *view, idRenderModel *cachedModel );
	virtual idBounds			Bounds( const struct renderEntity_s *ent ) const;

private:
	int							index;			// model = tr.models[model->index]
	int							dataSize;		// just for listing purposes
	struct md3Header_s *		md3;			// only if type == MOD_MESH
	int							numLods;
	idList<const idMaterial*>	shaders;		// DG: md3Shader_t::shaderIndex indexes into this array

	// DG: added the following so we can generate/store sil edges for shadows
	idList<silInfo_t>			silInfos;		// used to create srfTriangles_t from base frames and new vertexes (md3->numSurfaces entries)

	struct silInfo_t			BuildSilInfo(struct md3Surface_s* surf);

	void						LerpMeshVertexes( srfTriangles_t *tri, const struct md3Surface_s *surf, const float backlerp, const int frame, const int oldframe ) const;
};

/*
===============================================================================

	Liquid model

===============================================================================
*/

class idRenderModelLiquid : public idRenderModelStatic {
public:
								idRenderModelLiquid();

	virtual void				InitFromFile( const char *fileName );
	virtual dynamicModel_t		IsDynamicModel() const;
	virtual idRenderModel *		InstantiateDynamicModel( const struct renderEntity_s *ent, const struct viewDef_s *view, idRenderModel *cachedModel );
	virtual idBounds			Bounds( const struct renderEntity_s *ent ) const;

	virtual void				Reset();
	void						IntersectBounds( const idBounds &bounds, float displacement );

private:
	modelSurface_t				GenerateSurface( float lerp );
	void						WaterDrop( int x, int y, float *page );
	void						Update( void );

	int							verts_x;
	int							verts_y;
	float						scale_x;
	float						scale_y;
	int							time;
	int							liquid_type;
	int							update_tics;
	int							seed;

	idRandom					random;

	const idMaterial *			shader;
	struct deformInfo_s	*		deformInfo;		// used to create srfTriangles_t from base frames
											// and new vertexes

	float						density;
	float						drop_height;
	int							drop_radius;
	float						drop_delay;

	idList<float>				pages;
	float *						page1;
	float *						page2;

	idList<idDrawVert>			verts;

	int							nextDropTime;

};

/*
===============================================================================

	PRT model

===============================================================================
*/

class idRenderModelPrt : public idRenderModelStatic {
public:
								idRenderModelPrt();

	virtual void				InitFromFile( const char *fileName );
	virtual void				TouchData();
	virtual dynamicModel_t		IsDynamicModel() const;
	virtual idRenderModel *		InstantiateDynamicModel( const struct renderEntity_s *ent, const struct viewDef_s *view, idRenderModel *cachedModel );
	virtual idBounds			Bounds( const struct renderEntity_s *ent ) const;
	virtual float				DepthHack() const;
	virtual int					Memory() const;

	float						SofteningRadius( const int stage ) const;	// #3878 soft particles

private:
	void						SetSofteningRadii(); // #3878 soft particles

	const idDeclParticle *		particleSystem;
	idList<float>				softeningRadii; // #3878 soft particles
};

/*
===============================================================================

	Beam model

===============================================================================
*/

class idRenderModelBeam : public idRenderModelStatic {
public:
	virtual dynamicModel_t		IsDynamicModel() const;
	virtual bool				IsLoaded() const;
	virtual idRenderModel *		InstantiateDynamicModel( const struct renderEntity_s *ent, const struct viewDef_s *view, idRenderModel *cachedModel );
	virtual idBounds			Bounds( const struct renderEntity_s *ent ) const;
};

/*
===============================================================================

	Beam model

===============================================================================
*/
#define MAX_TRAIL_PTS	20

struct Trail_t {
	int							lastUpdateTime;
	int							duration;

	idVec3						pts[MAX_TRAIL_PTS];
	int							numPoints;
};

class idRenderModelTrail : public idRenderModelStatic {
	idList<Trail_t>				trails;
	int							numActive;
	idBounds					trailBounds;

public:
								idRenderModelTrail();

	virtual dynamicModel_t		IsDynamicModel() const;
	virtual bool				IsLoaded() const;
	virtual idRenderModel *		InstantiateDynamicModel( const struct renderEntity_s *ent, const struct viewDef_s *view, idRenderModel *cachedModel );
	virtual idBounds			Bounds( const struct renderEntity_s *ent ) const;

	int							NewTrail( idVec3 pt, int duration );
	void						UpdateTrail( int index, idVec3 pt );
	void						DrawTrail( int index, const struct renderEntity_s *ent, srfTriangles_t *tri, float globalAlpha );
};

/*
===============================================================================

	Lightning model

===============================================================================
*/

class idRenderModelLightning : public idRenderModelStatic {
public:
	virtual dynamicModel_t		IsDynamicModel() const;
	virtual bool				IsLoaded() const;
	virtual idRenderModel *		InstantiateDynamicModel( const struct renderEntity_s *ent, const struct viewDef_s *view, idRenderModel *cachedModel );
	virtual idBounds			Bounds( const struct renderEntity_s *ent ) const;
};

/*
================================================================================

	idRenderModelSprite

================================================================================
*/
class idRenderModelSprite : public idRenderModelStatic {
public:
	virtual	dynamicModel_t	IsDynamicModel() const;
	virtual	bool			IsLoaded() const;
	virtual	idRenderModel *	InstantiateDynamicModel( const struct renderEntity_s *ent, const struct viewDef_s *view, idRenderModel *cachedModel );
	virtual	idBounds		Bounds( const struct renderEntity_s *ent ) const;
};

#endif /* !__MODEL_LOCAL_H__ */
