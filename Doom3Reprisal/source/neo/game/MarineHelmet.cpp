#include "sys/platform.h"
#include "Game_local.h"
#include "Player.h"
#include "WorldSpawn.h"
#include "gamesys/SysCvar.h"
#include "renderer/ModelManager.h"
#include "framework/DeclSkin.h"
#include "MarineHelmet.h"
#include "CoopScenery.h"
#include "idlib/geometry/JointTransform.h"
#include "CoopPresentation.h"

namespace {
const char *const shellPath = "models/reprisal/marine/combat_helmet.lwo";
const char *const oliveSkin = "skins/reprisal/marine_helmet";
const char *const owned = "reprisal_helmet_owned";
const char *const collected = "reprisal_helmet_collected";
const char *const legacyHud = "reprisal_prehelmet_hud";
const char *const started = "reprisal_helmet_start";
const char *const pickupName = "reprisal_armory_helmet";
const char *const equipPhase = "reprisal_helmet_equip_phase";
const char *const coopSuit = "coop_suit";
const char *const gearRules = "coop_gear_rules";
const char *const gearLegacy = "coop_gear_legacy";
idStr GearKey( idPlayer &player ) { return va( "coop_gear:%s", player.CoopProfileKey().c_str() ); }
enum EquipPhase { EQUIP_STARTED = 1, EQUIP_ONLINE };
// The two-handed equip clip is authored at 120 Hz, with the rim seated at 2.90 s.
// Once the lower rim has cleared the eyes, its grazing triangles can clip through the visor view.
const int rimClearTime = 2400;
const int seatTime = 2900;
const int bootTime = 3110;
const int finishTime = 3750;

struct Wearer {
	idEntityPtr<idAnimatedEntity> entity;
	jointHandle_t head;
	bool separate;
	int handle;
	int weathered;
};
idList<Wearer> wearers;
// Bare heads of coop players who have not been issued the helmet yet.
struct BareHead {
	idAnimator rig;
	int handle = -1;
	bool failed = false;
};
BareHead bareHeads[MAX_CLIENTS];
const char *const plainBody = "models/md5/characters/npcs/playermoves/spplayer.md5mesh";
idAnimator hands;
idRenderModel *shell;
const idDeclSkin *skin;
int handsHandle = -1, shellHandle = -1;

bool IsMap( const char *path ) {
	idStr map = gameLocal.GetMapName();
	map.StripFileExtension();
	return !map.Icmp( path );
}

int PresentationTime( const idPlayer &player ) {
	const int dt = gameLocal.time - gameLocal.previousTime;
	return Max( 0, gameLocal.time - player.spawnArgs.GetInt( started ) -
		idMath::Ftoi( (1.0f - RemakeRenderFraction()) * dt ) );
}

void Free( int &handle ) {
	if ( handle != -1 && gameRenderWorld ) gameRenderWorld->FreeEntityDef( handle );
	handle = -1;
}

void Submit( const renderEntity_t &entity, int &handle ) {
	if ( handle == -1 ) handle = gameRenderWorld->AddEntityDef( &entity );
	else gameRenderWorld->UpdateEntityDef( handle, &entity );
}

void ShellEntity( renderEntity_t &entity ) {
	if ( !shell ) {
		shell = renderModelManager->FindModel( shellPath );
		skin = declManager->FindSkin( oliveSkin );
	}
	entity.hModel = shell;
	entity.customSkin = skin;
	entity.bounds = shell->Bounds();
	for ( int i = 0; i < 4; ++i ) entity.shaderParms[i] = 1.0f;
}

// Four independent patches for each of three finishes. Only the mask moves
// between maps. Existing saves already store skinned triangles with the body.
const char *const wearKey="reprisal_suit_wear";
const int chipMask=0xf, charMask=0xf0, bloodMask=0xf00;
const char *WearShader( int bit ) {
	if ( bit & chipMask ) return ModelWoundMaterial(bit==1 || bit==4 ? WOUND_VEST_CHIP : WOUND_VEST_CRACK);
	return bit & charMask ? ModelWoundMaterial(WOUND_BEAM) : "textures/decals/hurt02";
}
int VisibleWear( const idPlayer &player ) {
	return player.spawnArgs.GetInt(wearKey) & (chipMask|charMask|(g_bloodEffects.GetBool()?bloodMask:0));
}

void WeatherSuit( idPlayer &player ) {
	const int mask=VisibleWear(player);
	const char *const painted="reprisal_suit_painted";
	int done=player.spawnArgs.GetInt(painted);
	if ( !(mask & ~done) || player.IsHidden() || player.GetModelDefHandle()<0 || !player.GetRenderEntity()->hModel ) return;
	// Trace the posed surface once per new mark, then let its skinned triangles
	// travel with the Marine instead of projecting a new decal every frame.
	const renderEntity_t &body=*player.GetRenderEntity();
	static const idVec3 pattern[]={
		idVec3(0,4,50),idVec3(0,-8,54),idVec3(0,10,54),idVec3(0,-4,45),
		idVec3(0,-4,49),idVec3(0,7,56),idVec3(0,-9,53),idVec3(0,0,45),
		idVec3(0,-6,53),idVec3(0,3,47),idVec3(0,8,51),idVec3(0,-2,56)
	};
	for ( int i=0;i<12;++i ) {
		const int bit=1<<i;
		if ( !(mask & ~done & bit) ) continue;
		modelTrace_t hit;
		const idVec3 out=body.axis[0];
		const idVec3 center=body.origin+pattern[i]*body.axis;
		const idVec3 chest=body.origin+body.axis[2]*49;
		done|=bit; // An unsupported replacement model must not trigger a retry every tick.
		if ( !gameRenderWorld->ModelTrace(hit,player.GetModelDefHandle(),center+out*20,center-out*10,0,true) &&
		     !gameRenderWorld->ModelTrace(hit,player.GetModelDefHandle(),center+out*20,chest-out*6,0,true) ) continue;
		const float size=bit&bloodMask?15.f:bit&charMask?13.f:10.f;
		player.ProjectOverlayRotated(hit.point,-hit.normal,size,WearShader(bit),.39f+i*1.52f,bit&chipMask?1.3f:1.f);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Suit patch %d at %s on %s\n",i,hit.point.ToString(1),hit.material->GetName());
	}
	player.spawnArgs.SetInt(painted,done);
}

void WeatherShell( const idPlayer &player, const renderEntity_t &hat, Wearer &w ) {
	const int mask=VisibleWear(player);
	if ( w.handle<0 || !(mask & ~w.weathered) ) return;
	const idVec3 center=hat.bounds.GetCenter();
	const idVec3 half=hat.bounds[1]-center;
	static const float x[]={-.46f,.64f,.13f,-.79f,.42f,-.61f,.72f,-.11f,-.23f,.58f,-.79f,.19f};
	for ( int i=0;i<12;++i ) {
		const int bit=1<<i;
		if ( !(mask & ~w.weathered & bit) ) continue;
		w.weathered|=bit;
		// Avoid the clear centre of the visor. Each mark is local to this
		// shell handle and is recreated after the helmet model is rebound.
		const idVec3 p=hat.origin+(center+idVec3(x[i]*half.x,0,(.58f-.12f*(i%3))*half.z))*hat.axis;
		modelTrace_t hit;
		if ( !gameRenderWorld->ModelTrace(hit,w.handle,p-hat.axis[1]*18,p+hat.axis[1]*2,0,true) ) continue;
		idVec3 u,v;
		const idVec3 into=-hit.normal;
		into.NormalVectors(u,v);
		const float r=bit&bloodMask ? 3.1f : bit&charMask ? 2.7f : 2.05f;
		const idVec3 right=(u*idMath::Cos(i*1.47f)+v*idMath::Sin(i*1.47f))*r;
		const idVec3 down=into.Cross(right);
		const idVec3 back=hit.point+into*.95f;
		idFixedWinding winding;
		winding+=idVec5(back+right+down,idVec2(1,1));
		winding+=idVec5(back-right+down,idVec2(0,1));
		winding+=idVec5(back-right-down,idVec2(0,0));
		winding+=idVec5(back+right-down,idVec2(1,0));
		gameRenderWorld->ProjectDecal(w.handle,winding,hit.point-into*.95f,true,.4f,
			declManager->FindMaterial(bit&bloodMask?"models/remake/gore/world_spray":WearShader(bit)),idRenderWorld::PERMANENT_DECAL);
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Helmet patch %d at %s\n",i,hit.point.ToString(1));
	}
}

// Axis of a joint of the mesh in the pose it was modelled in.
idMat3 BindAxis( const idRenderModel &mesh, jointHandle_t joint ) {
	const idMD5Joint *list = mesh.GetJoints();
	const idJointQuat *pose = mesh.GetDefaultPose();
	idMat3 axis = pose[joint].q.ToMat3();
	for ( const idMD5Joint *up = list[joint].parent; up; up = up->parent ) axis *= pose[up - list].q.ToMat3();
	return axis;
}

// Single player binds a separate head entity to the shoulders of the plain body and
// copies the neck. A coop client draws the same head straight from the displayed pose.
bool PresentHead( idPlayer &p, BareHead &h ) {
	const renderEntity_t &body = *p.GetRenderEntity();
	if ( h.failed || p.spectating || p.IsHidden() || p.GetModelDefHandle() < 0 || !body.hModel || idStr::Icmp( body.hModel->Name(), plainBody ) ) return false;
	if ( !h.rig.ModelHandle() ) {
		h.failed = !h.rig.SetModel( "head_player" );
		if ( h.failed ) return false;
		const int idle = h.rig.GetAnim( "idle" );
		if ( idle ) h.rig.CycleAnim( ANIMCHANNEL_ALL, idle, gameLocal.time, 0 );
	}
	idVec3 origin;
	idMat3 axis;
	const idJointMat *joints = CoopPresentation::Shown( p, origin, axis );
	const jointHandle_t base = body.hModel->GetJointHandle( "Shoulders" );
	if ( !joints || base == INVALID_JOINT ) return false;
	static const char *const copied[] = { "neckcontrol", "headcontrol" };
	for ( const char *name : copied ) {
		const jointHandle_t from = body.hModel->GetJointHandle( name ), to = h.rig.GetJointHandle( name );
		if ( from == INVALID_JOINT || to == INVALID_JOINT ) continue;
		const idMD5Joint *list = body.hModel->GetJoints();
		const idJointMat &joint = joints[from], &parent = joints[list[from].parent - list];
		const idMat3 inverse = parent.ToMat3().Transpose();
		h.rig.SetJointPos( to, JOINTMOD_LOCAL_OVERRIDE, ( joint.ToVec3() - parent.ToVec3() ) * inverse );
		h.rig.SetJointAxis( to, JOINTMOD_LOCAL_OVERRIDE, joint.ToMat3() * inverse );
	}
	h.rig.CreateFrame( gameLocal.time, true );
	renderEntity_t head = {};
	head.hModel = h.rig.ModelHandle();
	h.rig.GetJoints( &head.numJoints, &head.joints );
	h.rig.GetBounds( gameLocal.time, head.bounds );
	head.origin = origin + joints[base].ToVec3() * axis;
	head.axis = BindAxis( *body.hModel, base ).Transpose() * joints[base].ToMat3() * axis;
	head.suppressSurfaceInViewID = body.suppressSurfaceInViewID;
	head.suppressShadowInViewID = body.suppressShadowInViewID;
	head.suppressShadowInLightID = body.suppressShadowInLightID;
	head.allowSurfaceInViewID = body.allowSurfaceInViewID;
	head.noShadow = body.noShadow;
	for ( int i = 0; i < 4; ++i ) head.shaderParms[i] = 1.0f;
	Submit( head, h.handle );
	return true;
}

void PresentHeads() {
	for ( int i = 0; i < MAX_CLIENTS; ++i ) {
		idPlayer *p = i < gameLocal.numClients && gameLocal.entities[i] ? gameLocal.GetClientByNum( i ) : NULL;
		if ( !p || !PresentHead( *p, bareHeads[i] ) ) Free( bareHeads[i].handle );
		if ( p && i != gameLocal.localClientNum ) p->PresentPartnerCan();
		if ( p && i != gameLocal.localClientNum ) p->PresentPartnerShield();
	}
}

// A coop head belongs to the player it is bound to. Cinematic doubles follow the local one.
idPlayer &Owner( idAnimatedEntity &e, idPlayer &local ) {
	idEntity *master = gameLocal.isMultiplayer ? e.GetBindMaster() : NULL;
	return master && master->IsType( idPlayer::Type ) ? *static_cast<idPlayer *>( master ) : local;
}

void PresentWearers( idPlayer &local ) {
	for ( int i = wearers.Num() - 1; i >= 0; --i ) {
		Wearer &w = wearers[i];
		idAnimatedEntity *e = w.entity.GetEntity();
		if ( !e ) {
			Free( w.handle );
			wearers.RemoveIndex( i );
			continue;
		}
		idPlayer &player = Owner( *e, local );
		// In cinematics the Marine is a separate mocap actor. Share only the
		// hand layer, leaving the scene's weapon skin and helmet timing intact.
		if ( !gameLocal.isMultiplayer && !w.separate && e->GetRenderEntity()->handSkin != player.GetRenderEntity()->handSkin ) {
			e->GetRenderEntity()->handSkin = player.GetRenderEntity()->handSkin;
			e->BecomeActive( TH_UPDATEVISUALS );
		}
		idVec3 origin;
		idMat3 axis;
		bool posed;
		if ( gameLocal.isMultiplayer ) {
			// Sit on the head that is on display. It trails the tick, so a helmet at the tick pose slides about on it.
			const idJointMat *joints = CoopPresentation::Shown( *e, origin, axis );
			posed = joints && w.head < e->GetRenderEntity()->numJoints;
			if ( posed ) {
				origin += joints[w.head].ToVec3() * axis;
				axis = joints[w.head].ToMat3() * axis;
			}
		} else posed = e->GetJointWorldTransform( w.head, gameLocal.time, origin, axis );
		if ( !player.spawnArgs.GetBool( collected ) || !player.spawnArgs.GetBool( owned ) || e->IsHidden() || e->GetModelDefHandle() < 0 || !posed ) {
			Free( w.handle );
			w.weathered = 0;
			continue;
		}
		// The visor faces local -Y. Keep the shell upright in each head's bind frame.
		static const idMat3 faceAxis( 0,0,1, -.9396f,.3424f,0, -.3424f,-.9396f,0 );
		static const idMat3 mocapAxis( 1,0,0, 0,.1146f,-.9934f, 0,.9934f,.1146f );
		const renderEntity_t &source = *e->GetRenderEntity();
		renderEntity_t hat = {};
		ShellEntity( hat );
		hat.origin = origin + (w.separate ? idVec3(1.777f,1.437f,0) : idVec3(.174f,-3.103f,.136f)) * axis;
		hat.axis = (w.separate ? faceAxis : mocapAxis) * axis;
		hat.allowSurfaceInViewID = source.allowSurfaceInViewID;
		hat.suppressSurfaceInViewID = source.suppressSurfaceInViewID;
		if ( e->GetBindMaster() == &player ) hat.suppressSurfaceInViewID = player.entityNumber + 1;
		hat.suppressShadowInViewID = source.suppressShadowInViewID;
		hat.suppressShadowInLightID = source.suppressShadowInLightID;
		hat.noShadow = source.noShadow;
		hat.noSelfShadow = source.noSelfShadow;
		hat.shaderParms[SHADERPARM_TIMEOFFSET] = source.shaderParms[SHADERPARM_TIMEOFFSET];
		Submit( hat, w.handle );
		if ( g_decals.GetBool() ) WeatherShell(player,hat,w);
	}
}
}

bool MarineHelmet::Busy( const idPlayer &player ) {
	return ( !gameLocal.isMultiplayer || CoopScenery::Coop() ) && player.spawnArgs.FindKey( started ) &&
	       ( player.spawnArgs.FindKey( equipPhase ) || player.spawnArgs.GetInt( started ) >= 0 );
}

bool MarineHelmet::HudReady( const idPlayer &player ) {
	return ( gameLocal.isMultiplayer && !CoopScenery::Coop() ) || player.spawnArgs.GetBool( owned ) || player.spawnArgs.GetBool( legacyHud );
}

void MarineHelmet::InitPlayer( idPlayer &player, bool fromSave ) {
	if ( gameLocal.isMultiplayer ) return;
	if ( fromSave && Busy( player ) && !player.spawnArgs.FindKey( equipPhase ) ) {
		// The previous clip seated the helmet and played its online sound together.
		const int oldSeat = 1630, oldFinish = 2350;
		const int elapsed = idMath::ClampInt( 0, oldFinish, gameLocal.time - player.spawnArgs.GetInt( started ) );
		const bool wasSeated = player.spawnArgs.GetBool( owned );
		const int sample = wasSeated ? seatTime + Max( 0, elapsed - oldSeat ) * ( finishTime - seatTime ) / ( oldFinish - oldSeat ) :
			Min( elapsed, oldSeat ) * seatTime / oldSeat;
		player.spawnArgs.SetInt( started, gameLocal.time - sample );
		player.spawnArgs.SetInt( equipPhase, wasSeated ? EQUIP_ONLINE : EQUIP_STARTED );
	}
	if ( player.spawnArgs.FindKey( collected ) ) return;
	const bool arrival = IsMap( "maps/game/mars_city1" );
	const bool armory = IsMap( "maps/game/mc_underground" );
	const bool hasRecord = player.spawnArgs.FindKey( owned ) != NULL;
	bool woreHelmet = !arrival && player.spawnArgs.GetBool( owned );
	if ( fromSave && armory && woreHelmet && !Busy( player ) ) {
		// Old builds could grant a helmet for possessing the pistol while the real pickup was still on its hook.
		const idEntity *item = gameLocal.FindEntity( pickupName );
		woreHelmet = gameLocal.FindEntity( "reprisal_helmet_peg" ) && ( !item || item->IsHidden() );
	}
	player.spawnArgs.SetBool( collected, woreHelmet || Busy( player ) );
	player.spawnArgs.SetBool( owned, woreHelmet );
	// Pre-helmet late-game saves and the original preview saves retain their instruments.
	// This affects the HUD only. A new campaign always records its actual equipment.
	player.spawnArgs.SetBool( legacyHud, fromSave && !hasRecord && !arrival && !armory );
}

void MarineHelmet::BattleDamage( idPlayer &player, const char *damageName, bool hot, int damage, int absorbed ) {
	if ( !g_decals.GetBool() || (damage<=0 && absorbed<=0) || gameLocal.inCinematic ||
	     gameLocal.time<player.spawnArgs.GetInt("reprisal_next_suit_hit") ) return;
	const bool scorched=hot || idStr::FindText(damageName,"plasma",false)>=0 ||
		idStr::FindText(damageName,"fire",false)>=0 || idStr::FindText(damageName,"bfg",false)>=0 ||
		idStr::FindText(damageName,"rocket",false)>=0 || idStr::FindText(damageName,"explosion",false)>=0;
	int mask=player.spawnArgs.GetInt(wearKey);
	auto add=[&](int group) {
		const int gaps=group & ~mask;
		mask|=gaps & -gaps;
	};
	if ( scorched ) add(charMask);
	else if ( absorbed>0 ) add(chipMask);
	if ( g_bloodEffects.GetBool() && damage>0 && !scorched && (!absorbed || damage>=8) ) add(bloodMask);
	player.spawnArgs.SetInt(wearKey,mask);
	player.spawnArgs.SetInt("reprisal_next_suit_hit",gameLocal.time+390);
}

void MarineHelmet::Store( const idPlayer &player, idDict &info ) {
	const bool hasHelmet = player.spawnArgs.GetBool( collected );
	info.SetBool( collected, hasHelmet );
	info.SetBool( owned, hasHelmet && ( player.spawnArgs.GetBool( owned ) || Busy( player ) ) );
	info.SetBool( legacyHud, player.spawnArgs.GetBool( legacyHud ) );
	info.SetInt( wearKey, player.spawnArgs.GetInt(wearKey) );
}

void MarineHelmet::PlacePickup( bool restored ) {
	if ( CoopScenery::Host() && gameLocal.world && !gameLocal.world->spawnArgs.FindKey( gearRules ) ) {
		gameLocal.world->spawnArgs.SetBool( gearRules, true );
		// Everybody already wore the full suit in worlds saved by earlier builds.
		if ( restored && IsMap( "maps/game/mc_underground" ) ) gameLocal.world->spawnArgs.SetBool( gearLegacy, true );
	}
	if ( ( gameLocal.isMultiplayer && !CoopScenery::Host() ) || !IsMap( "maps/game/mc_underground" ) ||
	     gameLocal.FindEntity( pickupName ) ) return;
	idPlayer *player = gameLocal.GetLocalPlayer();
	if ( player && player->spawnArgs.GetBool( collected ) ) return;
	idEntity *relay = gameLocal.FindEntity( "trigger_relay_255" );
	idDict args;
	args.Set( "classname", "item_reprisal_marine_helmet" );
	args.Set( "name", pickupName );
	args.Set( "origin", "3675 -974 293" );
	args.SetFloat( "angle", 174 );
	args.SetBool( "no_touch", relay != NULL );
	if ( !gameLocal.SpawnEntityDef( args ) ) return;
	if ( !gameLocal.FindEntity( "reprisal_helmet_peg" ) ) {
		idDict peg;
		peg.Set( "classname", "func_static" );
		peg.Set( "name", "reprisal_helmet_peg" );
		peg.Set( "model", "models/mapobjects/storagecab/pegmount/pegmount.lwo" );
		peg.Set( "origin", "3675 -970 296" );
		gameLocal.SpawnEntityDef( peg );
	}
	if ( relay ) {
		relay->spawnArgs.Set( "target_reprisal_helmet", pickupName );
		relay->FindTargets();
	}
}

bool MarineHelmet::PickUp( idPlayer &player ) {
	if ( ( gameLocal.isMultiplayer && !CoopScenery::Host() ) || player.health <= 0 || player.spawnArgs.GetBool( collected ) || Busy( player ) ) return false;
	player.spawnArgs.SetBool( collected, true );
	player.spawnArgs.SetInt( started, gameLocal.time );
	player.spawnArgs.SetInt( equipPhase, EQUIP_STARTED );
	if ( gameLocal.isMultiplayer ) gameLocal.world->spawnArgs.SetBool( GearKey( player ), true );
	return true;
}

// The suit and the helmet are issued in Mars City Underground, separately to each
// player. On every later map they are already part of the equipment.
static void IssueGear( idPlayer &player ) {
	idDict &s = player.spawnArgs;
	const idDict &world = gameLocal.world->spawnArgs;
	const bool early = IsMap( "maps/game/mars_city1" ) || IsMap( "maps/game/mc_underground" );
	const bool issued = !early || world.GetBool( gearLegacy ) || world.GetBool( GearKey( player ) );
	if ( !MarineHelmet::Busy( player ) && s.GetBool( collected ) != issued ) {
		s.SetBool( collected, issued );
		s.SetBool( owned, issued );
	}
	const bool suited = s.GetBool( collected ) || player.inventory.armor > 0;
	if ( s.GetBool( coopSuit ) != suited || !s.FindKey( coopSuit ) ) s.SetBool( coopSuit, suited );
}

// The plain body shares its skeleton with the armoured one.
void MarineHelmet::Dress( idPlayer &player ) {
	if ( !CoopScenery::Coop() || player.health <= 0 || !player.GetAnimator()->ModelHandle() ) return;
	renderEntity_t &body = *player.GetRenderEntity();
	const bool suited = player.spawnArgs.GetBool( coopSuit );
	const idDeclSkin *look = suited ? NULL : declManager->FindSkin( "skins/characters/player/coop_fatigues", false );
	idRenderModel *mesh = suited ? NULL : renderModelManager->FindModel( plainBody );
	if ( look && mesh && mesh->NumJoints() == player.GetAnimator()->NumJoints() ) {
		body.hModel = mesh;
		body.customSkin = look;
	} else body.hModel = player.GetAnimator()->ModelHandle();
}

void MarineHelmet::Update( idPlayer *player ) {
	if ( player && CoopScenery::Host() && !player->spectating ) IssueGear( *player );
	if ( player && !gameLocal.isServer && g_decals.GetBool() && player->spawnArgs.FindKey(wearKey) )
		WeatherSuit(*player);
	if ( !player || !Busy( *player ) ) return;
	const int elapsed = gameLocal.time - player->spawnArgs.GetInt( started );
	if ( player->health > 0 && elapsed >= seatTime && !player->spawnArgs.GetBool( owned ) ) {
		player->spawnArgs.SetBool( owned, true );
		player->StartSoundShader( declManager->FindSound( "reprisal_helmet_latch" ), SND_CHANNEL_BODY2, 0, CoopScenery::Host(), NULL );
	}
	if ( player->health > 0 && elapsed >= bootTime && player->spawnArgs.GetInt( equipPhase ) == EQUIP_STARTED ) {
		player->spawnArgs.SetInt( equipPhase, EQUIP_ONLINE );
		player->StartSoundShader( declManager->FindSound( "reprisal_visor_online" ), SND_CHANNEL_ITEM, 0, CoopScenery::Host(), NULL );
	}
	if ( elapsed >= finishTime || player->health <= 0 ) {
		player->spawnArgs.SetBool( owned, true );
		player->spawnArgs.Delete( started );
		player->spawnArgs.Delete( equipPhase );
	}
}

void MarineHelmet::Track( idAnimatedEntity &entity ) {
	if ( gameLocal.isMultiplayer && ( !CoopScenery::Coop() || gameLocal.isServer ) ) return;
	const idRenderModel *model = entity.GetRenderEntity()->hModel;
	const char *name = model ? model->Name() : "";
	const bool separate = !idStr::Icmp( name, "models/md5/heads/player/player.md5mesh" );
	const bool eligible = separate || !idStr::Icmp( name, "models/md5/characters/player/mocap/player.md5mesh" ) ||
		!idStr::Icmp( name, "models/md5/characters/player/mocap/mgplayer.md5mesh" ) ||
		!idStr::Icmp( name, "models/md5/characters/player/mocap/wepplayer.md5mesh" ) ||
		!idStr::Icmp( name, "models/md5/cinematics/revenant/revintro_player2.md5mesh" );
	for ( int i = 0; i < wearers.Num(); ++i ) {
		if ( wearers[i].entity.GetEntity() != &entity ) continue;
		if ( !wearers[i].separate ) entity.GetRenderEntity()->handSkin = NULL;
		Free( wearers[i].handle );
		wearers.RemoveIndex( i );
		break;
	}
	if ( !eligible ) return;
	jointHandle_t joint = entity.GetAnimator()->GetJointHandle( "Head" );
	if ( joint == INVALID_JOINT ) return;
	Wearer &w = wearers.Alloc();
	w.entity = &entity;
	w.head = joint;
	w.separate = separate;
	w.handle = -1;
	w.weathered = 0;
}

void MarineHelmet::Present( idPlayer &player, const renderView_t &view ) {
	if ( gameLocal.isMultiplayer && !CoopScenery::Coop() ) return;
	PresentWearers( player );
	if ( gameLocal.isClient ) PresentHeads();
	if ( !Busy( player ) || view.viewID != player.entityNumber + 1 || pm_thirdPerson.GetBool() ||
	     player.GetPrivateCameraView() || gameLocal.GetCamera() || !player.CanShowWeaponViewmodel() ) {
		Free( handsHandle );
		Free( shellHandle );
		return;
	}
	if ( !hands.ModelHandle() ) {
		if ( !hands.SetModel( "reprisal_helmet_hands" ) ) return;
		hands.PlayAnim( ANIMCHANNEL_ALL, hands.GetAnim( "equip" ), 0, 0 );
	}
	const int sample = PresentationTime( player );
	hands.CreateFrame( sample, true );
	renderEntity_t arms = {};
	arms.hModel = hands.ModelHandle();
	hands.GetJoints( &arms.numJoints, &arms.joints );
	hands.GetBounds( sample, arms.bounds );
	arms.origin = view.vieworg + idVec3(14,0,-21) * view.viewaxis;
	arms.axis = view.viewaxis;
	arms.allowSurfaceInViewID = player.entityNumber + 1;
	arms.weaponDepthHack = WEAPON_DEPTH_FOREGROUND;
	arms.handSkin = player.ArmourGloves();
	arms.noShadow = arms.noSelfShadow = true;
	for ( int i = 0; i < 4; ++i ) arms.shaderParms[i] = 1.0f;
	Submit( arms, handsHandle );
	if ( sample >= rimClearTime ) {
		Free( shellHandle );
		return;
	}
	idVec3 pos;
	idMat3 axis;
	if ( !hands.GetJointTransform( jointHandle_t(0), sample, pos, axis ) ) return;
	renderEntity_t hat = {};
	ShellEntity( hat );
	hat.origin = arms.origin + pos * view.viewaxis;
	// The visor faces local -Y. At the end of the lift it faces forward, along the player's view.
	hat.axis = idAngles( 0,90,0 ).ToMat3() * axis * view.viewaxis;
	hat.allowSurfaceInViewID = arms.allowSurfaceInViewID;
	hat.weaponDepthHack = WEAPON_DEPTH_FOREGROUND;
	hat.noShadow = hat.noSelfShadow = true;
	Submit( hat, shellHandle );
}

float MarineHelmet::VisorShade( const idPlayer &player ) {
	if ( !Busy( player ) || !player.CanShowWeaponViewmodel() || gameLocal.GetCamera() || player.GetPrivateCameraView() ) return 0.0f;
	const int offset = PresentationTime( player ) - seatTime;
	const float t = idMath::ClampFloat( 0, 1, offset < 0 ? 1.0f + offset / 470.0f : 1.0f - offset / 270.0f );
	return 0.40f * t * t * (3.0f - 2.0f * t);
}

void MarineHelmet::Clear() {
	for ( int i = 0; i < wearers.Num(); ++i ) Free( wearers[i].handle );
	wearers.Clear();
	for ( int i = 0; i < MAX_CLIENTS; ++i ) {
		Free( bareHeads[i].handle );
		bareHeads[i].rig.SetModel( NULL );
		bareHeads[i].failed = false;
	}
	Free( handsHandle );
	Free( shellHandle );
	hands.SetModel( NULL );
	shell = NULL;
	skin = NULL;
}
