#ifndef GAME_CORPSEGORE_H
#define GAME_CORPSEGORE_H

class idAFEntity_Base;
class idAI;
class idPlayer;
class idProjectile;
class idEntity;
class idVec3;

namespace corpseGore {
	enum shotBlood_t { BULLET_HIT, CHAINGUN_HIT, PELLET_HIT, SOUL_HIT, BLAST_HIT, BFG_HIT, BFG_BEAM_HIT };
	float DetachedBlastSpeed( const char *damageName, float power );
	void PrecacheBodyMedia( idAFEntity_Base *body );
	bool MarkDragonHit( idAI &actor, const idVec3 &from, const idVec3 &aim );
	bool HasSawSeam( idAI &victim );
	bool UpperBodyContact( idAI &body, const idProjectile &shot, const char *damage, int joint, idVec3 dir );
	bool BurstUpperBody( idAI &body, const idProjectile &shot, const char *damage, idVec3 dir );
	bool SawWaistHit( idAI &victim, jointHandle_t joint, const idVec3 &point );
	bool SawBladeCut( idAI &victim, const idPlayer &owner, const idVec3 &heel, const idVec3 &tip,
	                  const idVec3 &bladeSide, float reach, int lane );
	int AxeTorsoContact( idAI &victim, const trace_t &contact, const idVec3 &left );
	void AxeImpact( idAI &victim, const trace_t &hit, const idVec3 &forward, const idVec3 &left, int plane );
	void SplitSawWaist( idAI &victim, const idVec3 &side, int axe=0 );
	bool IsDetachedLimb( const idEntity *entity );
	bool IsLooseFlesh( const idEntity *entity );
	void PushLimbAtContact( idEntity &piece, const idVec3 &contact, const idVec3 &deltaVelocity );
	float BlastExposure( const idVec3 &origin, float radius, const idVec3 &center, const idEntity *ignore );
	void PushBlastPieces( const idVec3 &origin, float radius, float speed, const idEntity *ignore );
	bool IsPlasmaDamage( const char *damageName );
	float FleshWoundSize( const char *damageName );
	void TipThermalLimb( idAI &body, const idProjectile &shot, const idVec3 &direction, int location );
	void BurnCrushedBody( idEntity &body );
	void CharDragonVictim( idAI &body );
	// Visual timing in milliseconds, independent of the damage ticks.
	enum { DRAGON_FLAME_MS = 4220, DRAGON_REMAINS_END_MS = DRAGON_FLAME_MS + 840,
	       DRAGON_TRAIL_END_MS = DRAGON_FLAME_MS + 1250 };
	int DragonBurnGrade( int age );
	void SetBurnGrade( idEntity &remains, int grade );
	void AshStep( idEntity &remains, const idVec3 &center, bool close );
	void HeatPhaseRemains( idEntity *target );
	void DropLauncher( idAFEntity_Base *body, int bit, const idVec3 &dir );
	void ScorchImpact( idEntity *target, const idVec3 &source, const idVec3 &aim, modelWoundType_t type, float size, const idVec3 *contactNormal = NULL, int clipId = 0 );
	bool SealPlasmaCut( idEntity *target, const trace_t &impact );
	void GaussImpact( idEntity *target, const trace_t &impact, const idVec3 &dir );
	bool VestImpact( idEntity *target, const idVec3 &contact, const idVec3 &dir );
	void ShotSpray( idEntity *target, trace_t &woundHit, const idVec3 &direction, shotBlood_t kind, int projectileNumber );
	struct chestWound_t {
		jointHandle_t joint;
		idVec3 point, normal, up;
		float radius, height, depth;
		bool charred;
		bool abdomen;
		int side; // Shot entry in the pose at impact.
		idVec3 impactPoint, impactNormal; // Joint-local, including across the transition to a ragdoll.
		int surface, triangle;
		idVec3 barycentric;
	};
	bool ChestContact( idAI *body, const idProjectile &projectile, idVec3 shotDirection, const char *damageName, chestWound_t &wound );
	int ImpChestLimit( idAFEntity_Base &body, const char *damageName );
	bool DamageImpChest( idAFEntity_Base &body, const trace_t &hit, const idVec3 &direction, int damage, int limit, const idProjectile &shot );
	bool OpenShotCorpseTorso( idEntity *target, const trace_t &contact, const idVec3 &dir, const char *damageName, float scale, const idProjectile &shot );
	bool OpenShotMancubusTorso( idEntity *target, const trace_t &contact, const idVec3 &dir, const char *damageName, float scale );
	bool OpenChestWound( idAFEntity_Base *body, chestWound_t wound, const char *damageName );
	bool BeginSoulImpact( idAI &body );
	bool SoulChestFrame( idAI &body, idVec3 &center, idVec3 &normal, float &halfDepth );
	void SoulChestBurst( idAI &body, const idVec3 &center, const idVec3 &normal, float halfDepth, int pulse );
	void RestoreTorsoFit( idAFEntity_Base *body );
	void ReadChestWound( const idDict &args, renderEntity_t &render );
	void UpdateTorsoSupport( idAFEntity_Base &body, renderEntity_t &render );
	int LivingLimbContact( idAI &actor, const trace_t &hit, const idVec3 &dir, const char *damageName );
	void FieldTrauma( idAI &actor, int mode );
	void WoundLivingLimb( idAI &actor, int part, int healthLost, const idVec3 &dir, const char *damageName );
	void FinisherTrauma( idAI &body, int kind, const idVec3 &point, const idVec3 &aim );
	void SmolderScrap( idEntity &piece );
	void CranialContact( idAFEntity_Base &body, int part, const idVec3 &point, const idVec3 &dir, int damage );
	int HeadContact( idAI *body, idEntity *target, const trace_t &hit, const idVec3 &dir, bool forOptic = false );
	void LethalHeadshot( idAI *body, int part, const trace_t &hit, const idVec3 &dir, const char *damageName );
	bool AreaImpact( idEntity *target, const idVec3 &source, const idVec3 &aim, shotBlood_t kind, int projectileNumber, float bfgScorchSize = 0.0f );
	void EmitDrops( const char *particle, const idVec3 &point, idVec3 direction, int seed );
	void EmitStumpStreams( int part, const idVec3 &cut, const idVec3 &jointDirection, const idMat3 &jointAxis, int age, int seed, int pulseAge );
	bool HeadMissing( idAFEntity_Base *body );
	bool IsThermalBreakDamage( const char *damageName );
	void ThermalKill( idAI *actor, const idEntity &inflictor, idVec3 direction, const char *damageName, int location );
	void SeverHeads( idAFEntity_Base *body, const idVec3 &direction, const char *damageName );
	void ToothImpact( idEntity *surface, const idVec3 &contact, const idVec3 &dir, bool shield, bool finisher=false );
	bool GloryHeadPoint( idAI &actor, idVec3 &point );
	void FinishSecondHead( idAI &actor );
	void ReleaseGuardArmor( idAI &actor, const idVec3 &point, const idVec3 &forward );
	bool TakeImpArm( idAI &actor, idPlayer &player, int start, int strike );
	void OpenGripWound( idAI &actor );
	void OpenExtractionWound( idAI &actor, const idVec3 &point, const idVec3 &forward );
	void StainGear( idPlayer &actor, const char *weapon, float lateral=0.f );
	float GearMoisture( const idPlayer &actor, const char *key );
	void CrushGloryHead( idAI &actor, const idVec3 &point, const idVec3 &direction );
	void FatalHit( idAFEntity_Base *body, int location, const idVec3 &dir, int excess, bool throwPiece, bool aimedShot, const char *damageName );
	void FatalContact( idEntity *target, const idVec3 &point, const idVec3 &dir, int clipId, int excess, bool throwPiece, bool aimedShot, const char *damageName );
	bool DirectBlast( idEntity *target, const idVec3 &origin, const char *damageName );
	bool FatalBlast( idEntity *target, const idVec3 &origin, const idDict &damage, int excess, float scale );
	bool AcceptsDamage( idEntity *target );
	void FatalMelee( idAI &actor, const trace_t &hit, const idVec3 &swing, const idVec3 &forward,
	                 int previousMask, bool bash, bool powered );
	bool BerserkMelee( idPlayer &attacker, idEntity *target, const trace_t &hit, const idVec3 &swing,
	                  const idVec3 &push, float scale, bool kick );
	bool Hit( idEntity *target, const idVec3 &point, const idVec3 &dir, const char *damageName, float scale, int clipId, bool throwPiece = true );
	bool Blast( idEntity *target, const idVec3 &origin, const char *damageName, float scale );
	void CopyWounds( const idAFEntity_Base *source, idDict &args );
	void ApplyAppearance( idAFEntity_Base *body );
	void Reset( idAFEntity_Base *body );
}

#endif
