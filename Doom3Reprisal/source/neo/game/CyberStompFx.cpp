// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
#include "sys/platform.h"
#include "ai/AI.h"
#include "renderer/ModelManager.h"
#include "Fx.h"
#include "SmokeParticles.h"
#include "CyberStompFx.h"

namespace {
const int sectorCount = 64;
const int radialSteps = 16;
const float waveRange = 590.0f;
const float bandWidth = 44.0f;
const float crestTexCoord = 0.72f;
const float flameSpacing = 36.0f;
const char *const warningKey = "reprisal_stomp_warning_fx";

struct FloorRing {
	idAI *owner;
	idRenderModel *model;
	renderEntity_t entity;
	int handle;
	CyberStompFx::RingStyle style;
	int sectors, steps;
	float range, width;
	float previousRadius;
	float currentRadius;
	float presentedRadius;
	int lastFlameBand;
	const idDeclParticle *flame;
	float floorHeight[sectorCount][radialSteps + 1];
};
idList<FloorRing *> rings;

int FindRing( const idAI &boss ) {
	for ( int i = 0; i < rings.Num(); ++i ) {
		if ( rings[i]->owner == &boss ) return i;
	}
	return -1;
}

void ReleaseRing( int index ) {
	if ( index < 0 ) return;
	FloorRing *ring = rings[index];
	if ( ring->handle >= 0 ) gameRenderWorld->FreeEntityDef( ring->handle );
	renderModelManager->FreeModel( ring->model );
	delete ring;
	rings.RemoveIndex( index );
}

void StopWarning( idAI &boss ) {
	const int id = boss.spawnArgs.GetInt( warningKey );
	if ( !id ) return;
	boss.spawnArgs.Delete( warningKey );
	idEntityPtr<idEntityFx> warning;
	if ( warning.SetSpawnId( id ) && warning.GetEntity() ) {
		warning.GetEntity()->Stop();
		warning.GetEntity()->StopSound( SND_CHANNEL_ANY, false );
		warning.GetEntity()->PostEventMS( &EV_Remove, 0 );
	}
}

bool FloorPoint( idAI &boss, const idVec3 &origin, const idVec3 &offset, idVec3 &point ) {
	trace_t floor;
	const idVec3 probe = origin + offset;
	gameLocal.clip.TracePoint( floor, probe + idVec3( 0, 0, 45 ), probe - idVec3( 0, 0, 45 ), MASK_SOLID, &boss );
	if ( floor.fraction >= 1.0f || floor.c.normal.z < 0.55f ) return false;
	trace_t wall;
	const idVec3 height( 0.0f, 0.0f, 30.0f );
	gameLocal.clip.TracePoint( wall, origin + height, floor.endpos + height, MASK_SOLID, &boss );
	if ( wall.fraction < 1.0f ) return false;
	point = floor.endpos - origin + idVec3( 0, 0, 1.7f );
	return true;
}

// Sample the floor once per impact. Sliding the crest across radial UVs keeps
// it attached to the sampled stairs and slopes without tracing on render frames.
FloorRing *MakeRing( idAI &boss, const idVec3 &origin, float radius, CyberStompFx::RingStyle style ) {
	const bool fire=style==CyberStompFx::CYBER_FIRE, trap=style==CyberStompFx::GRAVITY_WELL;
	// Smaller encounters need fewer samples. Keep spacing close to the boss
	// grid and retrace neither the floor nor the cover during presentation.
	const int sectors=fire ? sectorCount : trap ? 32 : 40;
	const int steps=fire ? radialSteps : trap ? 5 : 8;
	FloorRing *ring = new FloorRing();
	ring->owner = &boss;
	ring->style=style;
	ring->sectors=sectors;
	ring->steps=steps;
	ring->range=fire ? waveRange : trap ? CyberStompFx::trapRadius+26.f : CyberStompFx::knightRange;
	ring->width=fire ? bandWidth : trap ? 22.f : 36.f;
	ring->handle = -1;
	ring->presentedRadius = -1.0f;
	ring->lastFlameBand = Max( 0, int( radius / flameSpacing ) - 1 );
	ring->flame = trap ? NULL : static_cast<const idDeclParticle *>( declManager->FindType( DECL_PARTICLE,
		fire ? "reprisal_cyber_fire_edge" : "reprisal_knight_edge" ) );
	ring->previousRadius = ring->currentRadius = radius;
	ring->model = renderModelManager->AllocModel();
	ring->model->InitEmpty( va( "_reprisalSeismicFloor_%d", boss.entityNumber ) );

	const int stride = steps + 1;
	srfTriangles_t *tri = ring->model->AllocSurfaceTriangles( ( sectors + 1 ) * stride, sectors * steps * 6 );
	bool valid[(sectorCount + 1) * (radialSteps + 1)];
	for ( int sector = 0; sector <= sectors; ++sector ) {
		float sine, cosine;
		idMath::SinCos( idMath::TWO_PI * ( sector % sectors ) / sectors, sine, cosine );
		for ( int step = 0; step <= steps; ++step ) {
			const int index = tri->numVerts++;
			const float distance = ring->range * step / steps;
			idDrawVert &v = tri->verts[index];
			v.Clear();
			if ( sector == sectors ) {
				valid[index] = valid[step];
				v.xyz = tri->verts[step].xyz;
			} else if ( step == 0 ) {
				valid[index] = true;
				v.xyz.Set( 0, 0, 1.7f );
			} else {
				valid[index] = FloorPoint( boss, origin, idVec3( cosine * distance, sine * distance, 0 ), v.xyz );
			}
			if ( sector < sectors ) {
				ring->floorHeight[sector][step] = valid[index] ? v.xyz.z : -idMath::INFINITY;
			}
			v.st.Set( float( sector ) / sectors, crestTexCoord + distance / ring->width );
			v.normal.Set( 0, 0, 1 );
			v.tangents[0].Set( -sine, cosine, 0 );
			v.tangents[1].Set( cosine, sine, 0 );
			v.SetColor( 0xffffffff );
		}
	}
	for ( int sector = 0; sector < sectors; ++sector ) {
		for ( int step = 0; step < steps; ++step ) {
			const int inner = sector * stride + step;
			const int next = inner + stride;
			if ( valid[inner] && valid[inner+1] && valid[next+1] ) {
				tri->indexes[tri->numIndexes++] = inner;
				tri->indexes[tri->numIndexes++] = inner + 1;
				tri->indexes[tri->numIndexes++] = next + 1;
			}
			if ( step && valid[inner] && valid[next+1] && valid[next] ) {
				tri->indexes[tri->numIndexes++] = inner;
				tri->indexes[tri->numIndexes++] = next + 1;
				tri->indexes[tri->numIndexes++] = next;
			}
		}
	}
	if ( tri->numIndexes ) {
		modelSurface_t surface = {};
		surface.shader = declManager->FindMaterial( fire ? "fx/reprisal/seismic_front" : "fx/reprisal/psi_front" );
		surface.geometry = tri;
		ring->model->AddSurface( surface );
		ring->model->FinishSurfaces();
	} else {
		ring->model->FreeSurfaceTriangles( tri );
	}
	ring->entity.entityNum = RENDER_ENTITY_DECORATION;
	ring->entity.origin = origin;
	ring->entity.axis = mat3_identity;
	ring->entity.hModel = ring->model;
	ring->entity.bounds = ring->model->Bounds();
	ring->entity.noShadow = ring->entity.noSelfShadow = true;
	for ( int i = 0; i < 4; ++i ) ring->entity.shaderParms[i] = 1.0f;
	if ( !fire ) {
		ring->entity.shaderParms[0]=trap ? .92f : 0.f;
		ring->entity.shaderParms[1]=trap ? .24f : .886f;
		ring->entity.shaderParms[2]=trap ? .86f : 1.f;
	}
	rings.Append( ring );
	return ring;
}

// Sample only traversable floor from the impact mesh. Spacing is in world units,
// so an uncapped frame rate cannot multiply emissions or shift the dodge cue.
void EmitFlameBand( FloorRing &ring, float radius ) {
	const int band = int( radius / flameSpacing );
	if ( band <= ring.lastFlameBand ) return;
	ring.lastFlameBand = band;
	const float sample = radius * ring.steps / ring.range;
	const int inner = Min( int( sample ), ring.steps - 1 );
	const float frac = sample - inner;
	const int count = idMath::ClampInt( 8, ring.sectors, int( idMath::TWO_PI * radius / 43.0f ) );
	for ( int i = 0; i < count; ++i ) {
		const int sector = ( i * ring.sectors / count + band * 7 ) % ring.sectors;
		const float z0 = ring.floorHeight[sector][inner], z1 = ring.floorHeight[sector][inner+1];
		if ( z0 == -idMath::INFINITY || z1 == -idMath::INFINITY ) continue;
		float sine, cosine;
		idMath::SinCos( idMath::TWO_PI * sector / ring.sectors, sine, cosine );
		const idVec3 point = ring.entity.origin + idVec3( cosine * radius, sine * radius, z0 + frac * ( z1 - z0 ) );
		const float seed = float( ( sector * 47 + band * 31 ) % 127 ) / 127.0f;
		gameLocal.smokeParticles->EmitSmoke( ring.flame, gameLocal.time, seed, point, mat3_identity );
	}
}
}

void CyberStompFx::Windup( idAI &boss, const idVec3 &ground, bool second ) {
	StopWarning( boss );
	const idVec3 point = ground + idVec3( 0, 0, 3 );
	idEntityFx *warning = idEntityFx::StartFx( "fx/reprisal_seismic_pressure", &point, &mat3_identity, NULL, false );
	const idSoundShader *sound = declManager->FindSound( second ? "reprisal_stomp_rearm" : "reprisal_stomp_servo" );
	if ( warning ) {
		boss.spawnArgs.SetInt( warningKey, gameLocal.GetSpawnId( warning ) );
		warning->StartSoundShader( sound, SND_CHANNEL_BODY, 0, false, NULL );
	} else {
		boss.StartSoundShader( sound, SND_CHANNEL_BODY3, 0, false, NULL );
	}
}

void CyberStompFx::Impact( idAI &boss, const idVec3 &ground ) {
	StopWarning( boss );
	ReleaseRing( FindRing( boss ) );
	const idVec3 point = ground + idVec3( 0, 0, 4 );
	idEntityFx::StartFx( "fx/reprisal_seismic_impact", &point, &mat3_identity, NULL, false );
}

void CyberStompFx::Wave( idAI &boss, const idVec3 &ground, float radius, RingStyle style ) {
	const int index = FindRing( boss );
	if ( radius >= (style==CYBER_FIRE ? waveRange : knightRange) ) {
		ReleaseRing( index );
		return;
	}
	FloorRing *ring = index >= 0 ? rings[index] : MakeRing( boss, ground, radius, style );
	ring->previousRadius = ring->currentRadius;
	ring->currentRadius = radius;
	if ( ring->flame ) EmitFlameBand( *ring, radius );
}

void CyberStompFx::Present( float fraction ) {
	for ( int i = 0; i < rings.Num(); ++i ) {
		FloorRing *ring = rings[i];
		const float radius = ring->previousRadius + (ring->currentRadius - ring->previousRadius) * fraction;
		if ( radius == ring->presentedRadius || !ring->model->NumBaseSurfaces() ) continue;
		ring->presentedRadius = radius;
		ring->entity.shaderParms[7] = -radius / ring->width;
		if ( ring->handle < 0 ) ring->handle = gameRenderWorld->AddEntityDef( &ring->entity );
		else gameRenderWorld->UpdateEntityDef( ring->handle, &ring->entity );
	}
}

void CyberStompFx::Clear( idAI &boss ) {
	ReleaseRing( FindRing( boss ) );
	StopWarning( boss );
}
