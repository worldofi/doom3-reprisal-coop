#include "sys/platform.h"
#include "Game_local.h"
#include "ai/Vagary.h"

CLASS_DECLARATION( idProjectile, idVagaryShard )
END_CLASS

void idVagaryShard::Save( idSaveGame *save ) const {
	caster.Save( save );
	save->WriteVec3( restPoint );
	save->WriteVec3( hoverPoint );
	save->WriteVec3( aimPoint );
	save->WriteInt( castTime );
	save->WriteInt( slot );
	save->WriteBool( aimed );
	save->WriteBool( dropped );
}

void idVagaryShard::Restore( idRestoreGame *save ) {
	caster.Restore( save );
	save->ReadVec3( restPoint );
	save->ReadVec3( hoverPoint );
	save->ReadVec3( aimPoint );
	save->ReadInt( castTime );
	save->ReadInt( slot );
	save->ReadBool( aimed );
	save->ReadBool( dropped );
}

// Retain the serialized class for quicksaves from the former three-shard attack.
// Once the map resumes, a suspended or flying legacy shard becomes spent debris.
void idVagaryShard::Think() {
	if ( !dropped && !IsHidden() && (state == CREATED || state == LAUNCHED) ) {
		dropped = true;
		renderEntity.shaderParms[SHADERPARM_MODE] = 0.0f;
		fl.takedamage = false;
		physicsObj.SetContents( 0 );
		physicsObj.SetClipMask( MASK_SOLID );
		physicsObj.SetGravity( gameLocal.GetGravity() );
		physicsObj.SetLinearVelocity( physicsObj.GetLinearVelocity() * 0.07f + idVec3(0,0,-32) );
		physicsObj.SetAngularVelocity( idVec3(1.4f,-1.6f,0.6f) );
		BecomeActive( TH_THINK | TH_PHYSICS );
		PostEventMS( &EV_Remove, 2000 );
		UpdateVisuals();
	}
	idProjectile::Think();
}

bool idVagaryShard::Collide( const trace_t &collision, const idVec3 &velocity ) {
	if ( dropped ) {
		PostEventMS( &EV_Remove, 0 );
		return true;
	}
	return idProjectile::Collide( collision, velocity );
}
