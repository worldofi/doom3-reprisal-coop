#include <initializer_list>
// Resolve from the victim's feet, independently of object names. Runs only
// on a close finisher request and again at contact. Never tags a drop as stairs.
static idAI::backdrop_t FindFinishSupport( const idAI &actor, const idVec3 &dir, trace_t &face ) {
	const idVec3 at=actor.GetPhysics()->GetOrigin(), across(-dir.y,dir.x,0), up(0,0,1);
	auto fixed=[](const idEntity *e) {
		return e && (e==gameLocal.world || (e->IsType(idStaticEntity::Type) && !e->IsHidden() && !e->GetBindMaster()));
	};
	auto solid=[&](trace_t &t, const idVec3 &from, const idVec3 &to) {
		gameLocal.clip.TracePoint(t,from,to,MASK_SHOT_BOUNDINGBOX,&actor);
		return t.fraction<1 && t.fraction>0;
	};
	trace_t hit,t;
	const idVec3 chest=at+up*51;
	if ( solid(hit,chest,chest+dir*36) && idMath::Fabs(hit.c.normal.z)<.15f ) {
		const idEntity *ent=gameLocal.entities[hit.c.entityNum];
		if ( !fixed(ent) ) return idAI::OPEN_SPACE;
		// Two high continuous surfaces, near perpendicular, within arm's reach.
		const idVec3 along(-hit.c.normal.y,hit.c.normal.x,0);
		if ( dir*hit.c.normal<-.53f && (hit.endpos-at)*dir>8 &&
		     solid(t,chest-up*20,chest-up*20+dir*36) && hit.c.normal*t.c.normal>.95f ) {
			for ( int i : {-1,1} ) {
				trace_t side;
				const idVec3 test=along*float(36*i);
				if ( !solid(side,chest,chest+test) || !fixed(gameLocal.entities[side.c.entityNum]) ||
				     idMath::Fabs(side.c.normal*hit.c.normal)>.19f || idMath::Fabs(side.c.normal.z)>.15f ||
				     side.fraction<.32f || !solid(t,chest-up*20,chest-up*20+test) || t.c.normal*side.c.normal<.95f ) continue;
				face=hit;
				// The diagonal is also the two-wall response direction.
				face.c.normal+=side.c.normal;
				face.c.normal.Normalize();
				return idAI::BACK_CORNER;
			}
		}
		return idAI::OPEN_SPACE;
	}
	// A worktop or crate must span both shoulders, with a flat surface
	// behind the near edge and headroom above. A rail has no such depth.
	for ( float z : {34.f,28.f,22.f,40.f} ) {
		const idVec3 start=at+up*z;
		if ( !solid(hit,start,start+dir*38) || hit.fraction<.19f || dir*hit.c.normal>-.79f ||
		     idMath::Fabs(hit.c.normal.z)>.12f ) continue;
		const idEntity *obj=gameLocal.entities[hit.c.entityNum];
		if ( !fixed(obj) && !(obj && obj->IsType(idMoveable::Type) && !obj->GetBindMaster() &&
		     !obj->IsHidden() && obj->GetPhysics()->IsAtRest()) ) continue;
		const idVec3 edge=hit.endpos-up*z;
		float top=-1;
		bool clear=true;
		for ( float side : {-10.f,0.f,10.f} ) {
			const idVec3 p=edge-hit.c.normal*(side==0?19.f:7.f)+across*side;
			if ( solid(t,chest+across*side,p+up*51) || !solid(t,p+up*51,p+up*20) ||
			     t.c.normal.z<.94f || t.c.entityNum!=hit.c.entityNum ) { clear=false; break; }
			const float height=t.endpos.z-at.z;
			if ( height<22.f || height>46.f || (top>0 && idMath::Fabs(top-height)>4) ) { clear=false; break; }
			top=height;
		}
		if ( !clear ) continue;
		const idVec3 under=at+up*(top*.42f);
		face=hit;
		face.endpos.z=at.z+top;
		return solid(t,under,under+dir*46) ? idAI::BACK_CRATE : idAI::BACK_TABLE;
	}
	// Require three distinct, progressively lower treads. Check both boot
	// paths and the descent corridor, including the first landing.
	float previous=at.z;
	int steps=0;
	trace_t first;
	for ( int d=16;d<=96;d+=8 ) {
		const idVec3 p=at+dir*float(d);
		if ( !solid(t,p+up*6,p-up*66) || t.c.normal.z<.96f || !fixed(gameLocal.entities[t.c.entityNum]) ) break;
		const float drop=previous-t.endpos.z;
		if ( drop< -1.5f || drop>16.5f ) break;
		if ( drop<3.5f ) {
			if ( steps==0 && d>=40 ) break;
			continue;
		}
		for ( int side : {-1,1} ) {
			trace_t edge;
			const idVec3 q=p+across*float(side*11);
			if ( !solid(edge,q+up*6,q-up*66) || edge.c.normal.z<.94f || idMath::Fabs(edge.endpos.z-t.endpos.z)>12.f )
				return idAI::OPEN_SPACE;
		}
		previous=t.endpos.z;
		if ( !steps++ ) first=t;
		if ( steps==3 ) {
			const idVec3 dest=p+up*8;
			gameLocal.clip.TraceBounds(t,chest,dest,idBounds(vec3_origin).Expand(8),MASK_MONSTERSOLID,&actor);
			if ( t.fraction<1 ) break;
			face=first;
			face.c.normal=-dir;
			return idAI::BACK_STAIRS;
		}
	}
	return idAI::OPEN_SPACE;
}

static bool EnclosedPane( const idAI &actor, const trace_t &face ) {
	const idVec3 f=-face.c.normal, side(-f.y,f.x,0);
	const idVec3 inside=face.endpos+f*4.f;
	trace_t back;
	gameLocal.clip.TracePoint(back,inside,inside+f*46,MASK_SOLID,&actor);
	if ( back.fraction>=1 || back.fraction<.2f || back.c.normal*f>-.86f ) return false;
	const idVec3 p=inside+f*6;
	for ( float sign : {-1.f,1.f} ) {
		trace_t edge;
		gameLocal.clip.TracePoint(edge,p,p+side*(sign*58),MASK_SOLID,&actor);
		if ( edge.fraction>=1 || edge.fraction<.24f || idMath::Fabs(edge.c.normal*side)<.8f ) return false;
	}
	return true;
}
