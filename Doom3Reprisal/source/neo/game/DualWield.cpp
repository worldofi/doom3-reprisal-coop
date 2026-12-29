// Campaign dual-wielding uses two normal weapon scripts and a shared reserve.
#include "Game_local.h"
#include "Player.h"
#include "WorldSpawn.h"

static idCVar g_swapDualFire( "g_swapDualFire", "0", CVAR_GAME | CVAR_ARCHIVE | CVAR_BOOL,
	"Dual wielding only: attack fires the right weapon and offhand fires the left" );

static int DualTrigger( bool left ) {
	return left != g_swapDualFire.GetBool() ? BUTTON_ATTACK : BUTTON_6;
}

// Map the two optional explicit bindings before the normal shot/reload
// filters. They follow the named hand even if the primary pair is reversed.
void idPlayer::MapDualTriggers() {
	if ( !(usercmd.flags & (UCF_DUAL_LEFT | UCF_DUAL_RIGHT)) || (gameLocal.isMultiplayer && gameLocal.gameType!=GAME_COOP) ||
	     !DualWielding() || currentWeapon!=dualSlot || currentWeapon!=idealWeapon ||
	     health<=0 || objectiveSystemOpen || gameLocal.inCinematic || ActiveGui() ||
	     focusCharacter || influenceActive || !weaponEnabled || hiddenWeapon ) return;
	if ( usercmd.flags & UCF_DUAL_LEFT ) usercmd.buttons |= DualTrigger(true);
	if ( usercmd.flags & UCF_DUAL_RIGHT ) usercmd.buttons |= DualTrigger(false);
}

enum dualReloadPhase_t { DUAL_IDLE, STOW_LEFT, RELOAD_RIGHT, STOW_RIGHT, RELOAD_LEFT };

static const int dualStowTime = 300;
static const int dualDrawTime = 420;

// Keep position and velocity continuous if the player changes direction mid-draw.
// The tangent is measured over one full draw, rather than per simulation tick.
float idPlayer::DualDrawFraction( float time, float *tangent ) const {
	const float target = DualWielding() ? 1.0f : 0.0f;
	if ( tangent ) *tangent = 0.0f;
	if ( dualDrawStart < 0 || time >= dualDrawStart + dualDrawTime ) return target;
	const float t = idMath::ClampFloat( 0.0f, 1.0f, ( time - dualDrawStart ) / dualDrawTime );
	const float remain = 1.0f - t;
	const float delta = target - dualDrawFrom;
	const float value = dualDrawFrom + delta * t*t*(3.0f-2.0f*t) + dualDrawTangent * t*remain*remain;
	if ( tangent && value >= 0.0f && value <= 1.0f )
		*tangent = delta * 6.0f*t*remain + dualDrawTangent * remain*(1.0f-3.0f*t);
	return idMath::ClampFloat( 0.0f, 1.0f, value );
}

void idPlayer::RestoreDualDraw() {
	pendingDualSlot = -1;
	dualStowing = dualSlot >= 0 && spawnArgs.GetBool( "reprisal_dual_stowing" );
	dualShieldTrack = dualSlot >= 0 && spawnArgs.GetBool( "reprisal_dual_shield_track" );
	dualDrawStart = dualSlot >= 0 ? spawnArgs.GetInt( "reprisal_dual_draw_start", "-1" ) : -1;
	dualDrawFrom = spawnArgs.GetFloat( "reprisal_dual_draw_from" );
	dualDrawTangent = spawnArgs.GetFloat( "reprisal_dual_draw_tangent" );
}

void idPlayer::BeginDualDraw( bool stow ) {
	float tangent;
	dualDrawFrom = DualDrawFraction( gameLocal.time, &tangent );
	dualDrawTangent = tangent;
	dualDrawStart = gameLocal.time;
	dualStowing = stow;
	// These keys travel with in-level saves without changing the binary save layout.
	spawnArgs.SetBool( "reprisal_dual_stowing", stow );
	spawnArgs.SetInt( "reprisal_dual_draw_start", dualDrawStart );
	spawnArgs.SetFloat( "reprisal_dual_draw_from", dualDrawFrom );
	spawnArgs.SetFloat( "reprisal_dual_draw_tangent", tangent );
}

int idPlayer::MagazineRounds( int slot, bool leftHand ) const {
	if ( leftHand ) {
		idWeapon *left = dualWeapon.GetEntity();
		if ( left && slot == dualSlot && left->IsLinked() ) return left->AmmoInClip();
		return spawnArgs.GetInt( va( "reprisal_left_clip_%d", slot ), "-1" );
	}
	idWeapon *right = weapon.GetEntity();
	if ( right && slot == currentWeapon && right->IsLinked() ) return right->AmmoInClip();
	return inventory.clip[slot];
}

int idPlayer::OtherHandRounds( const idWeapon *hand, const char *type ) const {
	if ( (gameLocal.isMultiplayer && gameLocal.gameType!=GAME_COOP) || !dualOwned || !type ) return 0;
	const int slot = SlotForWeapon( type );
	if ( slot < 0 || !(dualOwned & (1 << slot)) ) return 0;
	return Max( 0, MagazineRounds( slot, !hand->IsLeftGun() ) );
}

bool idPlayer::DualReloadHand( bool left ) const {
	const int phase = spawnArgs.GetInt( "reprisal_dual_reload" );
	return DualWielding() && (left ? phase == RELOAD_LEFT : phase == RELOAD_RIGHT);
}

void idPlayer::ClearDualReload() {
	if ( spawnArgs.GetInt( "reprisal_dual_reload" ) != DUAL_IDLE && !IsHidden() && health > 0 && !spectating && !weaponGone && weapon.GetEntity() ) {
		weapon.GetEntity()->ShowWorldModel();
	}
	spawnArgs.Delete( "reprisal_dual_reload" );
	spawnArgs.Delete( "reprisal_dual_auto" );
	spawnArgs.Delete( "reprisal_dual_stow_until" );
}

void idPlayer::MaskDualTriggers() {
	const int triggers = BUTTON_ATTACK | BUTTON_6;
	buttonMask |= usercmd.buttons & triggers;
	// Equipment impulses run after this frame's input was filtered.
	usercmd.buttons &= ~triggers;
}

void idPlayer::StopDualWield() {
	pendingDualSlot = -1;
	if ( dualSlot < 0 ) return;
	idWeapon *left = dualWeapon.GetEntity();
	if ( !left ) {
		idEntity *saved = gameLocal.FindEntity( va( "%s_leftweapon", name.c_str() ) );
		if ( saved && saved->IsType( idWeapon::Type ) && static_cast<idWeapon *>( saved )->GetOwner() == this )
			left = static_cast<idWeapon *>( saved );
	}
	if ( left ) {
		if ( left->IsLinked() ) spawnArgs.SetInt( va( "reprisal_left_clip_%d", dualSlot ), left->AmmoInClip() );
		left->EndAttack();
		delete left;
	}
	dualWeapon = NULL;
	dualSlot = -1;
	spawnArgs.Delete( "reprisal_dual_slot" );
	ClearDualReload();
	if ( !dualStowing ) {
		if ( weapon.GetEntity() ) weapon.GetEntity()->EndAttack();
		MaskDualTriggers();
	}
	dualStowing = false;
	dualShieldTrack = false;
	spawnArgs.Delete( "reprisal_dual_shield_track" );
	dualDrawStart = -1;
	spawnArgs.Delete( "reprisal_dual_stowing" );
	spawnArgs.Delete( "reprisal_dual_draw_start" );
	spawnArgs.Delete( "reprisal_dual_draw_from" );
	spawnArgs.Delete( "reprisal_dual_draw_tangent" );
}

void idPlayer::SyncDualWeapon() {
	if ( dualSlot < 0 ) return;
	if ( (dualStowing && gameLocal.time >= dualDrawStart + dualDrawTime) ||
	     dualSlot >= MAX_WEAPONS || !(dualOwned & inventory.weapons & (1 << dualSlot)) ||
	     (currentWeapon >= 0 && currentWeapon != dualSlot) || health <= 0 || gameLocal.inCinematic || spectating ||
	     !weaponEnabled || gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) ) {
		const bool drawShield = dualStowing && !shieldStowed && ownsSecurityShield;
		StopDualWield();
		if ( drawShield ) UpdateHudWeapon();
		return;
	}
	if ( idealWeapon != dualSlot && !dualStowing ) {
		if ( currentWeapon != dualSlot || !dualWeapon.GetEntity() ) { StopDualWield(); return; }
		HolsterDualWeapon();
	}
	if ( dualWeapon.GetEntity() || currentWeapon != dualSlot || !weapon.GetEntity() || !weapon.GetEntity()->IsLinked() ) return;
	// Weapon entities are saved by the game. Reconnect to the restored script before creating a new one.
	idEntity *saved = gameLocal.FindEntity( va( "%s_leftweapon", name.c_str() ) );
	if ( saved && saved->IsType( idWeapon::Type ) && static_cast<idWeapon *>( saved )->GetOwner() == this ) {
		dualWeapon = static_cast<idWeapon *>( saved );
		dualWeapon.GetEntity()->RefreshMagazineCapacity();
		dualWeapon.GetEntity()->ApplyWeaponModuleModel();
		return;
	}
	if ( dualStowing ) { StopDualWield(); return; }
	idDict args;
	args.SetBool( "reprisal_dual_left", true );
	idWeapon *left = static_cast<idWeapon *>( gameLocal.SpawnEntityType( idWeapon::Type, &args ) );
	if ( !left ) { StopDualWield(); return; }
	dualWeapon = left;
	left->SetOwner( this );
	const char *type = spawnArgs.GetString( va( "def_weapon%d", dualSlot ) );
	left->GetWeaponDef( type, spawnArgs.GetInt( va( "reprisal_left_clip_%d", dualSlot ), "-1" ) );
	left->Raise();
}

void idPlayer::HolsterDualWeapon( bool forShield ) {
	BeginDualDraw( true );
	// Choose the wrist path at full extension. If the player reverses mid-swing,
	// retrace the same path so the arm cannot jump to a different height.
	if ( dualDrawFrom >= 0.999f ) {
		dualShieldTrack = forShield;
		spawnArgs.SetBool( "reprisal_dual_shield_track", forShield );
	}
	if ( dualWeapon.GetEntity() ) dualWeapon.GetEntity()->EndAttack();
	if ( weapon.GetEntity() ) weapon.GetEntity()->EndAttack();
	ClearDualReload();
	MaskDualTriggers();
	UpdateHudWeapon();
}

void idPlayer::ToggleDualWield() {
	if ( DualWielding() ) { HolsterDualWeapon(); return; }
	if ( pendingDualSlot >= 0 ) { pendingDualSlot = -1; return; }
	if ( !SupportsOffhandItem( currentWeapon ) || !(dualOwned & inventory.weapons & (1 << currentWeapon)) ) return;
	pendingDualSlot = currentWeapon;
	TryDrawDualWeapon();
}

void idPlayer::TryDrawDualWeapon() {
	if (!(cvarSystem->GetCVarBool("g_allowDual") && cvarSystem->GetCVarInteger("g_campaignStyle")!=2)) { pendingDualSlot=-1; return; }
	if ( pendingDualSlot != currentWeapon || idealWeapon != currentWeapon || (gameLocal.isMultiplayer && (!gameLocal.isServer || gameLocal.gameType!=GAME_COOP)) ||
	     health <= 0 || spectating || gameLocal.inCinematic || hiddenWeapon || !weaponEnabled || privateCameraView ||
	     objectiveSystemOpen || gameLocal.world->spawnArgs.GetBool( "no_Weapons" ) || !(dualOwned & inventory.weapons & (1 << currentWeapon)) ) {
		pendingDualSlot = -1;
		return;
	}
	// A locker panel lowers the weapon. Honor the key once the normal combat pose returns.
	idWeapon *right = weapon.GetEntity();
	if ( focusUI || focusCharacter || quickStart >= 0 || !right || !right->IsReady() || right->ReloadUsesOffhand() ) return;
	pendingDualSlot = -1;
	SetSoulCubeOffhand( false );
	shieldStowed = true;
	spawnArgs.SetBool( "shield_stowed", true );
	shieldGuard = false;
	shieldReloadSlot = -1;
	parryUntil = 0;
	BeginDualDraw( false );
	dualSlot = currentWeapon;
	spawnArgs.SetInt( "reprisal_dual_slot", dualSlot );
	MaskDualTriggers();
	weapon.GetEntity()->EndAttack();
	SyncDualWeapon();
	if ( dualWeapon.GetEntity() && !IsHidden() ) dualWeapon.GetEntity()->ShowWorldModel();
	UpdateHudWeapon();
}

static bool NeedsDualReload( idWeapon *gun ) {
	return gun && gun->IsLinked() && gun->AmmoInClip() < gun->MaxLoadedRounds() && gun->AmmoAvailable() > gun->AmmoInClip();
}

void idPlayer::StartDualReload( bool automatic ) {
	idWeapon *left = dualWeapon.GetEntity(), *right = weapon.GetEntity();
	if ( !left || !right || spawnArgs.GetInt( "reprisal_dual_reload" ) != DUAL_IDLE ) return;
	const bool rightFirst = automatic ? right->NeedsAutoReload() : NeedsDualReload( right );
	if ( !rightFirst && !(automatic ? left->NeedsAutoReload() : NeedsDualReload( left )) ) return;
	if ( automatic ) {
		// Let the other gun finish firing before borrowing its hand.
		if ( DualDrawFraction( gameLocal.time ) < 0.96f || !left->IsReady() || !right->IsReady() ||
		     ((usercmd.buttons & DualTrigger(true)) && left->AmmoInClip() > 0) ||
		     ((usercmd.buttons & DualTrigger(false)) && right->AmmoInClip() > 0) ) return;
		spawnArgs.SetBool( "reprisal_dual_auto", true );
	}
	left->EndAttack();
	right->EndAttack();
	spawnArgs.SetInt( "reprisal_dual_reload", rightFirst ? STOW_LEFT : STOW_RIGHT );
	spawnArgs.SetInt( "reprisal_dual_stow_until", gameLocal.time + dualStowTime );
}

void idPlayer::DualCombat() {
	idWeapon *left = dualWeapon.GetEntity(), *right = weapon.GetEntity();
	if ( !left || !right ) return;
	int phase = spawnArgs.GetInt( "reprisal_dual_reload" );
	if ( phase != DUAL_IDLE ) {
		const bool rightFirst = phase == STOW_LEFT || phase == RELOAD_RIGHT;
		idWeapon *loading = rightFirst ? right : left, *parked = rightFirst ? left : right;
		parked->EndAttack();
		parked->LowerWeapon();
		loading->RaiseWeapon();
		if ( phase == STOW_LEFT || phase == STOW_RIGHT ) {
			if ( gameLocal.time < spawnArgs.GetInt( "reprisal_dual_stow_until" ) || !loading->IsReady() ) return;
			parked->HideWorldModel();
			if ( !IsHidden() ) loading->ShowWorldModel();
			loading->Reload();
			spawnArgs.SetInt( "reprisal_dual_reload", rightFirst ? RELOAD_RIGHT : RELOAD_LEFT );
		} else if ( !loading->ReloadUsesOffhand() ) {
			if ( rightFirst && NeedsDualReload( left ) &&
			     (!spawnArgs.GetBool("reprisal_dual_auto") || left->ClipTooLowToFire()) ) {
				spawnArgs.SetInt( "reprisal_dual_reload", STOW_RIGHT );
				spawnArgs.SetInt( "reprisal_dual_stow_until", gameLocal.time + dualStowTime );
			} else {
				spawnArgs.Delete( "reprisal_dual_reload" );
				spawnArgs.Delete( "reprisal_dual_auto" );
				parked->RaiseWeapon();
				if ( !IsHidden() ) parked->ShowWorldModel();
			}
		}
		AI_ATTACK_HELD = false;
		return;
	}
	if ( left->IsHolstered() ) left->Raise();
	left->RaiseWeapon();
	right->RaiseWeapon();
	bool attacking = false;
	idWeapon *hands[] = { left, right };
	const int buttons[] = { DualTrigger(true), DualTrigger(false) };
	for ( int i = 0; i < 2; ++i ) {
		idWeapon *gun = hands[i];
		const int trigger = buttons[i];
		if ( !(usercmd.buttons & trigger) || influenceActive || weaponGone || hiddenWeapon || quickStart >= 0 ||
		     !gun->IsReady() || gun->PlasmaCooling() || gun->ReloadUsesOffhand() || (gun == left && DualDrawFraction( gameLocal.time ) < 0.96f) ) {
			gun->EndAttack();
		} else if ( !gun->ClipTooLowToFire() && gun->AmmoInClip() > 0 && gun->AmmoAvailable() != 0 ) {
			gun->BeginAttack();
			attacking = true;
		} else {
			gun->EndAttack();
			if ( !(oldButtons & trigger) ) gun->DryFire();
		}
	}
	AI_ATTACK_HELD = attacking;
	if ( attacking ) DismissWeaponHudMessages();
}

