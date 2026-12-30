// Reprisal. Bounded secondary effects, independent of AI state and damage.
#include "sys/platform.h"
#include "framework/FileSystem.h"
#include "idlib/geometry/JointTransform.h"
#include "gamesys/SysCvar.h"
#include "script/Script_Thread.h"
#include "WorldSpawn.h"
#include "ai/AI.h"
#include "Player.h"
#include "AFEntity.h"
#include "renderer/ModelManager.h"
#include "CorpseGore.h"
#include "CoopScenery.h"

idCVar g_corpseLimit("g_corpseLimit","-1",CVAR_GAME|CVAR_ARCHIVE|CVAR_INTEGER|CVAR_NOCHEAT,
	"Retained enemy bodies per map (-1 unlimited, 0 remove after 3 seconds)",-1,64);
idCVar g_goreQuality("g_goreQuality","2",CVAR_GAME|CVAR_ARCHIVE|CVAR_INTEGER|CVAR_NOCHEAT,
	"Blood, fragment and distant corpse detail (-1 Performance, 0 Low, 1 Medium, 2 High, 3 Ultra)",-1,3);
idCVar g_goreExtras("g_goreExtras","1",CVAR_GAME|CVAR_BOOL,"Reprisal secondary blood and debris effects");
idCVar g_chunkLimit("g_chunkLimit","2048",CVAR_GAME|CVAR_ARCHIVE|CVAR_INTEGER|CVAR_NOCHEAT,
	"Maximum retained cosmetic chunks; separate from gameplay bodies",0,2048);
idCVar g_bloodMarkLimit("g_bloodMarkLimit","6144",CVAR_GAME|CVAR_ARCHIVE|CVAR_INTEGER|CVAR_NOCHEAT,
	"World blood mark ceiling per map. Existing stains persist until map change",0,6144);
idCVar g_goreBudget("g_adaptiveGore","60",CVAR_GAME|CVAR_ARCHIVE|CVAR_INTEGER|CVAR_NOCHEAT,
	"Adaptive effects target (0 off, 30, 60 or 120 FPS, legacy 1 = 60)",0,120);
idCVar g_gloryCamera("g_gloryCamera","100",CVAR_GAME|CVAR_ARCHIVE|CVAR_INTEGER|CVAR_NOCHEAT,
	"Glory kill camera motion, percent",0,100);
idCVar g_performanceMode("g_performanceMode","0",CVAR_GAME|CVAR_ARCHIVE|CVAR_BOOL|CVAR_NOCHEAT,
	"Performance preset: reduce secondary lights, decals, particles and distant detail without changing saved quality settings");
// Campaign tuning is opt-in. The horror preset is a reversible overlay.
static const int campaignFlags=CVAR_GAME|CVAR_ARCHIVE|CVAR_INTEGER|CVAR_NOCHEAT;
static idCVar campaignStyle("g_campaignStyle","0",campaignFlags,"0 standard, 1 custom, 2 vanilla horror",0,2);
static idCVar campaignHits("g_campaignHits","0",campaignFlags,"Damage taken percent, 0 follows skill",0,300);
static idCVar campaignAmmo("g_campaignAmmo","0",campaignFlags,"Ammo yield percent, 0 follows skill",0,200);
static idCVar campaignResidents("g_campaignResidents","100",campaignFlags,"Percent of additional residents",0,100);
static idCVar campaignWaves("g_campaignWaves","100",campaignFlags,"Percent of reinforcement tickets",0,100);
static idCVar campaignRecap("g_deathRecap","1",CVAR_GAME|CVAR_ARCHIVE|CVAR_BOOL|CVAR_NOCHEAT,"Show recent hits on death");
idCVar g_runLoss("g_runLoss","",CVAR_GAME,"Last single-life fatal hit, current session only");
idCVar g_combatCamera("g_combatCamera","100",CVAR_GAME|CVAR_ARCHIVE|CVAR_INTEGER|CVAR_NOCHEAT,"Motion of melee and shield camera, percent",0,100);
idCVar g_allowFinishers("g_allowFinishers","1",CVAR_GAME|CVAR_ARCHIVE|CVAR_BOOL,"Allow single player executions");
idCVar g_allowDual("g_allowDual","1",CVAR_GAME|CVAR_ARCHIVE|CVAR_BOOL,"Allow dual wielding");
idCVar g_allowBreach("g_allowBreach","1",CVAR_GAME|CVAR_ARCHIVE|CVAR_BOOL,"Allow upgraded shotgun and shield combinations");
idCVar g_allowCharge("g_allowCharge","1",CVAR_GAME|CVAR_ARCHIVE|CVAR_BOOL,"Sprint with raised shield to charge");
idCVar g_horrorFX("g_horrorFX","1",CVAR_GAME|CVAR_ARCHIVE|CVAR_BOOL,"One-shot environmental cues");
idCVar g_corpseSleep("g_corpseSleep","1",CVAR_GAME|CVAR_ARCHIVE|CVAR_BOOL|CVAR_NOCHEAT,
	"Allow early sleep for motionless ragdolls on stable floors");
namespace {
int pressure=0;
// A second cap covers bursts of fragments that are already airborne.
// The first several volleys still get their primary debris.
static int streamPressure=0,streamCount=0,streamStart=-1;
int DebrisLoad() {
	const int t=gameLocal.time;
	if(!g_goreBudget.GetBool() || !gameLocal.world || !CoopScenery::GorePaint()) return 0;
	if(t<streamStart || t-streamStart>=220 || streamStart<0) {
		streamCount=0;streamPressure=0;streamStart=t;
	}
	return streamPressure;
}

double cost=16.7, stableMS=0;
int slowFrames=0;
int pendingPressure=0;
}
int GorePressure() {
	// Keep the player's custom limits intact when switching profiles.
	const int base=g_performanceMode.GetBool() && !gameLocal.isMultiplayer ? 2 : 0;
	if ( !g_goreBudget.GetBool() ) return base;
	const auto *world=gameLocal.world;
	const int burst=world && gameLocal.time<world->fxUntil ? world->fxPressure : 0;
	return Max(Max(base,pressure),Max(burst,DebrisLoad()));
}

// Count incoming requests, including culled ones. React to concentrated
// fire before the next frame-time average, without iterating over actors.
void idWorldspawn::CountCosmeticBurst() {
	if ( !g_goreBudget.GetBool() || !CoopScenery::GorePaint() || gameLocal.inCinematic ) return;
	if ( gameLocal.time>=burstWindow ) {
		burstRequests=0;
		burstWindow=gameLocal.time+180;
	}
	const int hits=++burstRequests;
	if ( hits!=15 && hits!=26 && hits!=42 ) return;
	const int tier=hits==15?1:hits==26?2:3;
	if ( gameLocal.time>=fxUntil ) fxPressure=0;
	fxPressure=Max(tier,fxPressure);
	if ( tier>=fxPressure ) fxUntil=gameLocal.time+235;
	sprayLeft=Min(sprayLeft,58>>tier);
	roundSprayLeft=Min(roundSprayLeft,66>>tier);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("FX surge tier %d at %d requests\n",tier,hits);
}
void RecordGoreFrame( double ms ) {
	// Profiles through RC1 stored 0/1 here. 1 still means the old 60 Hz
	// target. This changes only the cosmetic budget, never presentation.
	const int configured=g_goreBudget.GetInteger();
	const int limit=cvarSystem->GetCVarInteger("com_remakeFPS");
	const int selected=configured==120?120:configured==30?30:60;
	const int target=limit>0 ? Min(selected, Max(15,limit)) : selected;
	const double interval=1000.0/target;
	static int currentTarget=0;
	if ( !configured || currentTarget!=target || ms<=0 || ms>500 || gameLocal.inCinematic || !CoopScenery::GorePaint() ) {
		currentTarget=target;
		pressure=pendingPressure=0; cost=interval; stableMS=0; slowFrames=0; return;
	}
	// Count display frames, not catch-up tics. One loading hitch cannot
	// change tiers. Sustained stalls shed the most expensive trails first.
	// Do not wait for a long moving average during a multi-kill.
    // Two or more slow display frames are required, not a single I/O stall.
    slowFrames=ms>interval*1.72 ? Min(4,slowFrames+1) : 0;
    if(slowFrames>=2 && pressure<2) {
        pressure=pendingPressure=2; stableMS=0;
    }
    cost+=(Min(ms,100.0)-cost)*Min(.65,ms/188.0);
	// Hysteresis keeps light and smoke detail stable near each threshold.
	const double load=cost/interval;
	const int requested=load>1.91 || (pressure==3 && load>1.64)?3:
		load>1.46 || (pressure>=2 && load>1.29)?2:load>1.18 || (pressure>=1 && load>1.08)?1:0;
	if ( requested!=pendingPressure ) { pendingPressure=requested; stableMS=0; }
	else if ( requested==pressure ) stableMS=0;
	else if ( (stableMS+=Min(ms,85.0)) >= (requested>pressure?(requested==3?82:158):1150) ) {
		pressure=requested>pressure ? requested : pressure-1;
		stableMS=0;
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Gore pressure %d at %.1f ms\n",pressure,cost);
	}
}
namespace {
const char *const goreSounds[] = {
	"reprisal_gore_chest", "reprisal_gore_sever", "reprisal_gore_shatter", "reprisal_gore_crush", "reprisal_gore_burst", "reprisal_gore_decap"
};
static_assert(sizeof(goreSounds)/sizeof(*goreSounds)==idWorldspawn::GORE_CUE_COUNT, "Missing gore sound");
const char *const cues[] = { "reprisal_soft_fall", "reprisal_bone_fall", "reprisal_armor_fall", "reprisal_drop_fall" };
bool Extras() {
	return g_goreExtras.GetBool() && g_bloodEffects.GetBool() && CoopScenery::GorePaint();
}
bool LocalEffect( const idVec3 &where, float radius ) {
	const idPlayer *viewer=gameLocal.GetLocalPlayer();
	return viewer && (viewer->GetEyePosition()-where).LengthSqr()<radius*radius;
}
}

// Shared by every pellet and every victim. Count individual emitted particles,
// not particle systems. Existing marks, damage, playable limbs and pickups
// never compete with purely decorative fragments for slots.
int *idWorldspawn::GoreParticleBudget() {
	const int quality = idMath::ClampInt(0,3,g_goreQuality.GetInteger());
	if ( gameLocal.time >= burstEnd || quality != burstTier ) {
		static const int particles[] = { 96, 192, 384, 640 };
		static const int fragments[] = { 8, 16, 32, 48 };
		static const int secondary[] = { 16, 44, 104, 196 };
		burstEnd = gameLocal.time + 144;
		burstTier = quality;
		const int tier=GorePressure();
		const int scale=tier>=3?18:tier==2?38:tier==1?68:100;
		const bool lean=g_goreQuality.GetInteger()<0;
		dropsLeft = Max(10,(lean?48:particles[quality])*scale/100);
		chipsLeft = Min(g_chunkLimit.GetInteger(),Max(1,(lean?3:fragments[quality])*scale/100));
		sprayLeft = (lean?5:secondary[quality])*scale/100;
	}
	return &dropsLeft;
}

int idWorldspawn::TakeFragmentSlots( int wanted ) {
	if(wanted>0 && CoopScenery::GorePaint() && g_goreBudget.GetBool()) {
		DebrisLoad();
		streamCount+=Min(14,wanted);
		const int load=streamCount>=68?3:streamCount>=44?2:streamCount>=28?1:0;
		if(load>streamPressure) {
			streamPressure=load;
			if(burstEnd>gameLocal.time) {
				dropsLeft=Min(dropsLeft,128>>load);
				sprayLeft=Min(sprayLeft,52>>load);
				chipsLeft=Min(chipsLeft,24>>load);
			}
		}
	}

	if ( wanted <= 0 ) return 0;
	GoreParticleBudget();
	static const int perCut[] = { 4, 8, 18, 24 };
	const int assigned = Min(chipsLeft,Min(wanted,perCut[burstTier]));
	chipsLeft -= assigned;
	return assigned;
}

void idWorldspawn::CacheAftermath() {
	if ( CoopScenery::GorePaint() ) {
		static const char *const utilities[]={ "reprisal_fuse_arc", "reprisal_pressure_jet", "reprisal_pressure_fade" };
		for ( const char *fx : utilities )
			declManager->FindType(DECL_PARTICLE,fx,false);
		declManager->FindSound("theedge2_steamblasts",false);
		declManager->FindSound("electrical_sparks",false);
	}
	if ( !Extras() ) return;
	declManager->FindType(DECL_PARTICLE,"reprisal_aerosol",false);
	for ( const char *shader : cues ) declManager->FindSound(shader);
	for ( const char *shader : goreSounds ) declManager->FindSound(shader);
	if ( !g_decals.GetBool() ) return;
	for ( int i=0; i<BOOT_FADES; ++i ) declManager->FindMaterial(va("models/reprisal/trace/claw_%d",i));
	declManager->FindMaterial("models/reprisal/trace/bead");
	declManager->FindMaterial("models/reprisal/trace/contact");
	declManager->FindMaterial("models/reprisal/trace/bone");
	for ( int i=0; i<3; ++i ) declManager->FindMaterial(va("models/reprisal/trace/fracture%d",i));
	renderModelManager->CheckModel("models/reprisal/trace/visor.ase");
	renderModelManager->CheckModel("models/reprisal/trace/jacket.ase");
	renderModelManager->FindModel("_sprite");
}

// Resolve a whole volley after damage events have finished. A nearby crushing
// blow wins over a tear or a surface wound from the same shot.
void idWorldspawn::QueueGoreCue( const idVec3 &where, goreCue_t kind ) {
	if ( CoopScenery::Cue( where, kind ) ) return;
	if ( !Extras() || (kind<GORE_CRUSH && gameLocal.time < nextGore) || gameLocal.inCinematic || kind < GORE_CHEST || kind >= GORE_CUE_COUNT ) return;
	const idPlayer *viewer = gameLocal.GetLocalPlayer();
	if ( !viewer ) return;
	const float distSq = (viewer->GetEyePosition() - where).LengthSqr();
	if ( distSq > Square(1200.f) ) return;
	// A lesser hit on the previous tic must never mute a killing blow.
	// Keep distinct loud impacts spatial, coalesce secondary cuts of the
	// same body. Bound simultaneous voices during a crowded blast.
	const bool mainHit=kind>=GORE_CRUSH;
	if ( mainHit && pendingGore>=GORE_CRUSH && pendingGore!=GORE_CUE_COUNT &&
	     (goreOrigin-where).LengthSqr()>Square(48.f) ) {
		if ( spawnArgs.GetInt("rp_sfx_window")<=gameLocal.time ) {
			spawnArgs.SetInt("rp_sfx_window",gameLocal.time+90);
			spawnArgs.SetInt("rp_sfx_count",0);
		}
		int count=spawnArgs.GetInt("rp_sfx_count");
		if ( count<(GorePressure()>1?1:3) ) {
			PlayGoreCue();
			spawnArgs.SetInt("rp_sfx_count",count+1);
		}
	}
	// If the same victim loses its head and bursts this frame,
	// prioritise the whole-body sound regardless of the outlet height.
	const float score = (kind==GORE_BURST?18.f:mainHit?10.f:0.f) + (1.f+float(kind)) / (1.f + distSq / Square(240.f));
	if ( pendingGore != GORE_CUE_COUNT && score <= goreScore ) return;
	goreOrigin = where;
	pendingGore = kind;
	goreScore = score;
}

void idWorldspawn::PlayGoreCue() {
	const goreCue_t kind = pendingGore;
	pendingGore = GORE_CUE_COUNT;
	if ( !Extras() || !gameSoundWorld ) return;
	const idSoundShader *shader = declManager->FindSound(goreSounds[kind], false);
	const int variants = shader ? shader->GetNumSounds() : 0;
	if ( !variants ) return;
	// Fresh positional emitters cannot share the shader's no_dups history.
	// Store a 1-based choice per family and keep gameplay randomness untouched.
	idRandom rng(gameLocal.time ^ (kind * 613));
	int choice = rng.RandomInt(variants);
	if ( variants > 1 && choice + 1 == lastSample[kind] )
		choice = (choice + 1 + rng.RandomInt(variants - 1)) % variants;
	lastSample[kind] = choice + 1;
	nextGore = gameLocal.time + 110;
	idSoundEmitter *emitter = gameSoundWorld->AllocSoundEmitter();
	const soundShaderParms_t parms = {};
	emitter->UpdateEmitter(goreOrigin, 0, &parms);
	const int length = emitter->StartSound(shader, SND_CHANNEL_ANY, (choice + .5f) / variants);
	emitter->Free(false);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Gore audio %d %s %dms at %s\n",
		gameLocal.time, shader->GetSound(choice), length, goreOrigin.ToString(1));
}

// Avoid reusing a flying piece's emitter. Debris can settle into a static
// batch on the very next tick and would cut off the tail of the impact.
void idWorldspawn::ImpactCue( const idVec3 &where, int kind, float speed ) {
	const int now=gameLocal.time;
	if ( !Extras() || kind<0 || kind>DROP_CONTACT || speed<48 || now<nextCue[kind] || !LocalEffect(where,820) ) return;
	if ( now>=cueWindow ) { cueWindow=now+235; cueCount=0; }
	if ( cueCount>=3 ) return;
	++cueCount;
	nextCue[kind]=now+(kind==DROP_CONTACT?245:135);
	idSoundEmitter *emitter=gameSoundWorld->AllocSoundEmitter();
	soundShaderParms_t parms={};
	parms.volume=-7.f+8.f*idMath::ClampFloat(0,1,(speed-60.f)/338.f);
	emitter->UpdateEmitter(where,0,&parms);
	emitter->StartSound(declManager->FindSound(cues[kind]),SND_CHANNEL_ANY,0.001f*float((now*13+kind*113)%997));
	emitter->Free(false);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Aftermath sound %s\n",cues[kind]);
}

// Animated marks share the ceiling budget. No physical entities or queued
// events. Only the settled drops on solid geometry are saved.
void idWorldspawn::ReactWetFace( const BloodMark &mark ) {
	const int now=gameLocal.time;
	idEntity *support=mark.surface.GetEntity();
	if ( !support || !Extras() || !g_decals.GetBool() || mark.size<14 || GetWorldBloodCount()>=g_bloodMarkLimit.GetInteger() ) return;
	const renderEntity_t &m=*support->GetRenderEntity();
	const idMat3 local=support==this ? mat3_identity : m.axis.Transpose();
	const idVec3 p=support==this ? mark.point : m.origin+mark.point*m.axis;
	if ( !LocalEffect(p,1050) ) return;
	idVec3 down=gameLocal.GetGravity();
	if ( down.Normalize()<.1f ) return;
	const idVec3 n=mark.normal*local.Transpose();
	idRandom rng(now^(bloodMarks.Num()*193));
	if ( mark.face==WET_CONCRETE ) {
		if ( now<nextConcrete || mark.size<20 || mark.sprite==2 ) return;
		nextConcrete=now+95;
		// A broken rim of finer dry specks on the same rough face. Disallow
		// recursion and do not bridge trim or a change in wall angle.
		idVec3 u,v;
		n.NormalVectors(u,v);
		const float angle=rng.RandomFloat()*idMath::TWO_PI;
		const idVec3 rim=p+(u*idMath::Sin(angle)+v*idMath::Cos(angle))*(mark.size*.37f);
		BloodMark edge;
		if ( TraceBloodSurface(rim+n*2,rim-n*2,edge) && edge.surface.GetEntity()==support &&
		     edge.face==WET_CONCRETE && edge.normal*mark.normal>.94f ) {
			edge.face=WET_DEFAULT;
			edge.sprite=2;
			edge.size=Min(31.f,mark.size*.61f);
			StoreBlood(edge,down,rng);
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Wet concrete rim at %s\n",rim.ToString(1));
		}
		return;
	}
	if ( now<nextWetFace || drips.Num()>=MAX_ACTIVE_DRIPS ) return;
	const bool glass=mark.face==WET_GLASS && idMath::Fabs(n*down)<.5f;
	if ( !glass && (mark.face!=WET_GRATE || n*down>-.75f) ) return;
	for ( int i=0;i<drips.Num();++i ) if ( (drips[i].origin-p).LengthSqr()<Square(15.f) ) return;
	nextWetFace=now+100;
	float distance=0;
	idVec3 axis=down;
	if ( glass ) {
		axis-=n*(n*axis);
		axis.Normalize();
		// Check the edge of the pane once, including thin mullions.
		for ( int step=1;step<=5;++step ) {
			const idVec3 q=p+axis*(step*4.5f);
			BloodMark face;
			if ( !TraceBloodSurface(q+n*1.1f,q-n*1.1f,face,NULL,true) || face.face!=WET_GLASS ||
			     face.surface.GetEntity()!=support || face.normal*mark.normal<.96f ) break;
			distance=step*4.5f;
		}
		if ( distance<4 ) return;
	} else {
		// Only drip through real open space. A solid slab just below the
		// grate suppresses the effect, and a second grate cannot recurse.
		BloodMark below;
		if ( !FindPoolFloor(p+down*1.5f,down,460,below) || below.face==WET_GRATE ) return;
	}
	Drip &d=drips.Alloc();
	d.face=mark.face;
	d.handle=d.line=-1;
	d.count=glass?1:2;
	d.start=now;
	d.finish=glass ? now+3150 : 0;
	d.next=now+(glass ? 0 : 145);
	d.distance=distance;
	d.origin=glass ? p+n*.18f : p+down*1.5f;
	d.axis=axis;
	d.pane=support;
	d.local=mark.point+mark.normal*.18f;
	d.paneNormal=mark.normal;
	d.run=axis*local;
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Wet %s start %s count %d\n",glass?"glass":"grate",p.ToString(1),drips.Num());
}

bool idWorldspawn::SlideGlass( Drip &d, int now ) {
	idEntity *pane=d.pane.GetEntity();
	if ( !pane || (pane!=this && pane->IsHidden()) || now>=d.finish ) return false;
	if ( pane!=this ) {
		const renderEntity_t &m=*pane->GetRenderEntity();
		d.origin=m.origin+d.local*m.axis;
		d.axis=d.run*m.axis;
	}
	const float age=now-d.start;
	const float t=Min(1.f,age/2770.f);
	const float length=Max(.1f,d.distance*t*(1.9f-.9f*t));
	const idVec3 end=d.origin+length*d.axis;
	if ( pane!=this && now>=d.next ) {
		// A breakable pane can disappear one shard at a time.
		d.next=now+165;
		const idVec3 toward=d.paneNormal*pane->GetRenderEntity()->axis;
		BloodMark face;
		if ( !TraceBloodSurface(end+toward*2,end-toward*2,face,NULL,true) || face.surface.GetEntity()!=pane || face.face!=WET_GLASS ) return false;
	}
	renderEntity_t e={};
	e.entityNum=RENDER_ENTITY_DECORATION;
	e.noShadow=e.noSelfShadow=true;
	e.axis=mat3_identity;
	e.customShader=declManager->FindMaterial("models/reprisal/trace/bead");
	for ( int k=0;k<4;++k ) e.shaderParms[k]=1;
	const float shrink=Min(1.f,(d.finish-now)/410.f);
	e.hModel=renderModelManager->FindModel("_beam");
	e.origin=d.origin;
	e.shaderParms[SHADERPARM_BEAM_END_X]=end.x;
	e.shaderParms[SHADERPARM_BEAM_END_Y]=end.y;
	e.shaderParms[SHADERPARM_BEAM_END_Z]=end.z;
	e.shaderParms[SHADERPARM_BEAM_WIDTH]=shrink*1.45f;
	e.bounds.Clear();
	e.bounds.AddPoint(vec3_origin);
	e.bounds.AddPoint(end-e.origin);
	e.bounds.ExpandSelf(2);
	if ( d.line<0 ) d.line=gameRenderWorld->AddEntityDef(&e);
	else gameRenderWorld->UpdateEntityDef(d.line,&e);
	e.hModel=renderModelManager->FindModel("_sprite");
	e.origin=end;
	e.shaderParms[SHADERPARM_SPRITE_WIDTH]=2.15f*shrink;
	e.shaderParms[SHADERPARM_SPRITE_HEIGHT]=3.4f*shrink;
	e.bounds=idBounds(idVec3(-4,-4,-4),idVec3(4,4,4));
	if ( d.handle<0 ) d.handle=gameRenderWorld->AddEntityDef(&e);
	else gameRenderWorld->UpdateEntityDef(d.handle,&e);
	return true;
}

bool idWorldspawn::CeilingBlood( idEntity &actor, const idVec3 &center ) {
	const int now=gameLocal.time;
	if ( !Extras() || !g_decals.GetBool() || now<nextDrip || drips.Num()>=MAX_ACTIVE_DRIPS ||
	     GetWorldBloodCount()>=g_bloodMarkLimit.GetInteger() || !LocalEffect(center,1000) || !gameLocal.InPlayerPVS(&actor) ) return false;
	nextDrip=now+110;
	const idVec3 up=-actor.GetPhysics()->GetGravityNormal();
	if ( up.LengthSqr()<.9f ) return false;
	idVec3 side, across;
	up.NormalVectors(side,across);
	idRandom rng(now^(actor.entityNumber*733));
	BloodMark ceiling;
	const idVec3 target=center+up*288+side*(24*rng.CRandomFloat())+across*(24*rng.CRandomFloat());
	if ( !TraceBloodSurface(center,target,ceiling) || ceiling.surface.GetEntity()!=this || ceiling.normal*up>-.70f ) return false;
	for ( int i=0; i<drips.Num(); ++i ) if ( (drips[i].origin-ceiling.point).LengthSqr()<Square(42.0f) ) return false;
	ceiling.size=46+16*rng.RandomFloat();
	ceiling.sprite=0;
	if ( !StoreBlood(ceiling,up,rng) ) return false;
	Drip &d=drips.Alloc();
	d.face=WET_DEFAULT;
	d.line=-1;
	d.axis=-up;
	d.origin=ceiling.point-up*1.1f;
	d.next=now+260+rng.RandomInt(320);
	d.count=4+rng.RandomInt(3);
	d.handle=-1;
	d.finish=d.start=0;
	d.distance=0;
	
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Ceiling source %s at %s\n",actor.GetName(),d.origin.ToString(1));
	return true;
}

// Thread endpoints follow different physics objects, never constrain them.
// Keep only a few close, transient render handles. No entities or network state.
void idWorldspawn::BloodChains( idAI &upper, idEntity &lower, jointHandle_t spine, const idVec3 &seam, bool vertical ) {
	if ( !Extras() || !g_decals.GetBool() || !LocalEffect(seam,630.f) || !lower.GetPhysics() ) return;
	const int pressure=g_goreQuality.GetInteger()<0?3:GorePressure();
	if ( tissueLinks.Num()>=(pressure>=2?1:3) ) return;
	idVec3 origin; idMat3 axis;
	if ( !upper.GetJointWorldTransform(spine,gameLocal.time,origin,axis) ) return;
	SplitLink &link=tissueLinks.Alloc();
	link.a=&upper; link.b=&lower; link.base=spine;
	link.from=(seam-origin)*axis.Transpose();
	link.to=(seam-lower.GetPhysics()->GetOrigin())*lower.GetPhysics()->GetAxis().Transpose();
	link.began=gameLocal.time;
	link.strands=pressure>=2?1:3;
	const idVec3 across=upper.GetRenderEntity()->axis[vertical?2:1];
	link.acrossA=across*axis.Transpose();
	link.acrossB=across*lower.GetPhysics()->GetAxis().Transpose();
	for ( int i=0;i<6;++i ) link.handle[i]=-1;
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Blood chains %s strands %d\n",upper.GetName(),link.strands);
}

void idWorldspawn::UpdateChains( int now, bool purge ) {
	if ( !tissueLinks.Num() || (!purge && now<nextChainTick) ) return;
	nextChainTick=now+(g_goreQuality.GetInteger()<0?40:19);
	for ( int i=tissueLinks.Num()-1;i>=0;--i ) {
		SplitLink &link=tissueLinks[i];
		idEntity *a=link.a.GetEntity(), *b=link.b.GetEntity();
		idVec3 root; idMat3 axis;
		const int age=now-link.began;
		const bool valid=!purge && age>=0 && age<880 && a && b && !a->IsHidden() && !b->IsHidden() &&
		                 a->IsType(idAI::Type) && static_cast<idAI*>(a)->GetJointWorldTransform(link.base,now,root,axis) &&
		                 LocalEffect(root,740.f);
		auto clear=[&](int k) {
			if ( link.handle[k]>=0 ) gameRenderWorld->FreeEntityDef(link.handle[k]);
			link.handle[k]=-1;
		};
		if ( !valid ) {
			for ( int k=0;k<6;++k ) clear(k);
			tissueLinks.RemoveIndex(i);
			continue;
		}
		const idMat3 bottom=b->GetPhysics()->GetAxis();
		const idVec3 start=root+link.from*axis, end=b->GetPhysics()->GetOrigin()+link.to*bottom;
		const float span=(end-start).LengthFast();
		const int was=link.strands;
		while ( link.strands>0 && (age>850-link.strands*115 || span>81-link.strands*14) ) {
			--link.strands;
			clear(2*link.strands); clear(2*link.strands+1);
		}
		if ( !link.strands ) {
			if ( span<125 ) {
				const idVec3 snap=start+(end-start)*.42f;
				DropBlood(snap,idVec3(10,-16,27),a->GetPhysics()->GetGravity(),a->entityNumber+now);
				// Axe splits have already played the blade and body impact.
				if ( !a->spawnArgs.FindKey("reprisal_axe_plane") ) QueueGoreCue(snap,GORE_SEVER);
			}
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Chains snapped %d ms %.1f u\n",age,span);
			tissueLinks.RemoveIndex(i);
			continue;
		}
		if ( span<2.f ) { for ( int k=0;k<was*2;++k ) clear(k); continue; }
		for ( int k=0;k<link.strands;++k ) {
			const float spread=k==0?.25f:k==1?-2.45f:2.7f;
			const float pull=idMath::ClampFloat(0,1,Max(span/(67-14*k),float(age)/float(735-115*k)));
			idVec3 path[3];
			path[0]=start+(link.acrossA*axis)*spread;
			path[2]=end+(link.acrossB*bottom)*(spread*1.12f);
			path[1]=(path[0]+path[2])*.5f+idVec3(0,0,-(1.f-pull)*(4.6f+1.6f*k));
			for ( int j=0;j<2;++j ) {
				const idVec3 d=path[j+1]-path[j];
				int &h=link.handle[k*2+j];
				if ( d.LengthSqr()<.01f ) {clear(k*2+j);continue;}
				renderEntity_t e={};
				e.entityNum=RENDER_ENTITY_DECORATION;
				e.noShadow=e.noSelfShadow=true;
				e.axis=mat3_identity;
				e.hModel=renderModelManager->FindModel("_beam");
				e.customShader=declManager->FindMaterial("models/reprisal/trace/bead");
				e.origin=path[j];
				for ( int n=0;n<4;++n ) e.shaderParms[n]=1;
				for ( int n=0;n<3;++n ) e.shaderParms[SHADERPARM_BEAM_END_X+n]=path[j+1][n];
				e.shaderParms[SHADERPARM_BEAM_WIDTH]=(k==0?2.45f:1.55f)*(1.f-.7f*pull);
				e.bounds.Clear(); e.bounds.AddPoint(vec3_origin); e.bounds.AddPoint(d); e.bounds.ExpandSelf(3);
				if ( h<0 ) h=gameRenderWorld->AddEntityDef(&e);
				else gameRenderWorld->UpdateEntityDef(h,&e);
			}
		}
	}
}

void idWorldspawn::ClearAftermath() {
	UpdateChains(gameLocal.time,true);
	pendingGore = GORE_CUE_COUNT;
	nextGore = 0;
	for ( int i=0;i<drips.Num();++i ) if ( drips[i].handle>=0 ) gameRenderWorld->FreeEntityDef(drips[i].handle);
	for ( int i=0;i<drips.Num();++i ) if ( drips[i].line>=0 ) gameRenderWorld->FreeEntityDef(drips[i].line);
	drips.Clear();
	trails.Clear();
}

void idWorldspawn::UpdateDrips( int now ) {
	// No rigid bodies or events. Trace once per drop, then evaluate its
	// ballistic height analytically. A lift gets a fresh trace on landing.
	for ( int i=drips.Num()-1; i>=0; --i ) {
		Drip &d=drips[i];
		if ( !g_decals.GetBool() || !LocalEffect(d.origin,1200) ) d.count=0;
		if ( d.face==WET_GLASS && d.count>0 ) {
			if ( SlideGlass(d,now) ) continue;
			d.count=0;
		}
		if ( d.count<=0 ) {
			if ( d.handle>=0 ) gameRenderWorld->FreeEntityDef(d.handle);
			if ( d.line>=0 ) gameRenderWorld->FreeEntityDef(d.line);
			drips.RemoveIndex(i);
			continue;
		}
		if ( now<d.next ) continue;
		if ( d.handle<0 ) {
			BloodMark floor;
			if ( !FindPoolFloor(d.origin,d.axis,460,floor) ) { d.count=0; continue; }
			idEntity *support=floor.surface.GetEntity();
			idVec3 p=floor.point;
			if ( support!=this ) p=support->GetRenderEntity()->origin+p*support->GetRenderEntity()->axis;
			d.distance=(p-d.origin)*d.axis;
			if ( d.distance<20 ) { d.count=0; continue; }
			d.start=now;
			d.finish=now+150+int(1000*idMath::Sqrt(2*d.distance/Max(100.0f,gameLocal.GetGravity().Length())));
		}
		if ( now>=d.finish ) {
			gameRenderWorld->FreeEntityDef(d.handle);
			d.handle=-1;
			idRandom rng(d.start);
			BloodMark landing;
			if ( FindPoolFloor(d.origin,d.axis,460,landing) ) {
				idEntity *support=landing.surface.GetEntity();
				idVec3 p=landing.point;
				if ( support!=this ) p=support->GetRenderEntity()->origin+p*support->GetRenderEntity()->axis;
				if ( idMath::Fabs((p-d.origin)*d.axis-d.distance)<5 ) {
					landing.sprite=2;
					landing.size=9+4*rng.RandomFloat();
					StoreBlood(landing,d.axis,rng);
					ImpactCue(p,DROP_CONTACT,80);
					if ( g_debugDamage.GetBool() ) gameLocal.Printf("%s landing at %s\n",d.face==WET_GRATE?"Grate":"Ceiling",p.ToString(1));
				}
			}
			--d.count;
			d.next=now+90+rng.RandomInt(520);
			continue;
		}
		const float t=Max(0,now-d.start-150)/float(d.finish-d.start-150);
		const float swell=Min(1.0f,(now-d.start)/150.f);
		renderEntity_t sprite={};
		sprite.entityNum=RENDER_ENTITY_DECORATION;
		sprite.hModel=renderModelManager->FindModel("_sprite");
		sprite.customShader=declManager->FindMaterial("models/reprisal/trace/bead");
		sprite.noShadow=sprite.noSelfShadow=true;
		sprite.origin=d.origin+d.axis*(d.distance*t*t);
		sprite.axis=mat3_identity;
		sprite.shaderParms[0]=sprite.shaderParms[1]=sprite.shaderParms[2]=sprite.shaderParms[3]=1;
		sprite.shaderParms[SHADERPARM_SPRITE_WIDTH]=.65f+swell*.92f;
		sprite.shaderParms[SHADERPARM_SPRITE_HEIGHT]=.75f+swell*1.55f+t*3.1f;
		sprite.bounds=idBounds(idVec3(-4,-4,-4),idVec3(4,4,4));
		if ( d.handle<0 ) d.handle=gameRenderWorld->AddEntityDef(&sprite);
		else gameRenderWorld->UpdateEntityDef(d.handle,&sprite);
	}
}


namespace {
const char *const remainsTime="reprisal_remains_time";

bool CombatRemains( idEntity &body ) {
	if ( body.IsHidden() || body.GetBindMaster() || body.cinematic ) return false;
	const idDict &args=body.spawnArgs;
	if ( body.IsType(idAI::Type) ) {
		idAI &actor=static_cast<idAI&>(body);
		if ( body.health>0 || !actor.KeepsCorpse() || args.GetBool("boss") || args.FindKey("reprisal_boss_label") ||
		     !idStr::Icmpn(body.GetEntityDefName(),"monster_boss_",13) || args.GetBool("num_cinematics") ) return false;
		// Old saves have no timestamp. Only infer combat deaths for actual
		// monster ragdolls, never authored bodies, civilians or dormant actors.
		return args.FindKey(remainsTime) || (actor.IsActiveAF() && !idStr::Icmpn(body.GetEntityDefName(),"monster_",8)
			&& args.GetInt("health","1")>0 && !args.GetBool("dead"));
	}
	return body.IsType(idAnimatedEntity::Type) && args.GetBool("remakeCorpse") && args.FindKey("reprisal_corpse_class");
}

bool InUse( const idEntity &body ) {
	if ( body.GetBindMaster() || body.spawnArgs.GetInt("reprisal_club_owner") ) return true;
	idEntityPtr<idEntity> caster;
	if ( !caster.SetSpawnId(body.spawnArgs.GetInt("reprisal_rite_caster")) ) return false;
	idEntity *owner=caster.GetEntity();
	return owner && !owner->IsHidden() && owner->health>0 &&
		owner->spawnArgs.GetInt("reprisal_rite_body")==gameLocal.GetSpawnId(&body);
}
}

static idCVar coopBodies("g_coopCorpseLimit","32",CVAR_GAME|CVAR_INTEGER|CVAR_ARCHIVE,"Coop retained bodies",1,128);
static idCVar coopPieces("g_coopPieceLimit","96",CVAR_GAME|CVAR_INTEGER|CVAR_ARCHIVE,"Coop retained detached parts",1,384);

void idWorldspawn::RememberRemains( idEntity &body, bool piece ) {
	if(gameLocal.gameType==GAME_COOP && gameLocal.isServer){
		idList<Remnant> &queue=remains[piece];
		for(int i=queue.Num()-1;i>=0;--i){
			idEntity *e=queue[i].subject.GetEntity();
			if(!e || e==&body || e->IsHidden() || (!piece && e->health>0))queue.RemoveIndex(i);
		}
		const int cap=piece?coopPieces.GetInteger():coopBodies.GetInteger();
		while(queue.Num()>=cap){
			idEntity *e=queue[0].subject.GetEntity();
			queue.RemoveIndex(0);
			if(!e)continue;
			e->GetPhysics()->PutToRest();
			if(piece)e->PostEventMS(&EV_Remove,0);
			else if(e->IsType(idAI::Type)){
				idAI *actor=static_cast<idAI*>(e);
				actor->UnlinkCombat();
				actor->GetPhysics()->DisableClip();
				actor->spawnArgs.SetBool("coop_retired",true);
				e->Hide();
				for(int j=0;j<gameLocal.numClients;j++)actor->inSnapshotQueue[j]++;
			}
		}
		Remnant &item=queue.Alloc();
		item.subject=&body;
		item.since=gameLocal.time;
		return;
	}
	if ( gameLocal.isMultiplayer ) return;
	body.spawnArgs.SetInt(remainsTime,gameLocal.time);
	if ( corpseSetting<0 ) return;
	Remnant &item=remains[piece].Alloc();
	item.subject=&body;
	item.since=gameLocal.time;
}

void idWorldspawn::TrimCorpses() {
	const int limit=g_corpseLimit.GetInteger();
	if ( (limit<0 && corpseSetting<0) || gameLocal.isMultiplayer || gameLocal.inCinematic || !gameLocal.GetLocalPlayer() ) return;
	if ( limit!=corpseSetting ) {
		// One rebuild when enabling the limit, including after loading a save.
		// Further kills append directly. A reused entity slot cannot match a stale handle.
		if ( limit<0 ) {
			for ( auto &queue : remains ) queue.Clear();
		} else if ( corpseSetting<0 ) {
			for ( idEntity *e=gameLocal.spawnedEntities.Next();e;e=e->spawnNode.Next() ) {
				const bool piece=corpseGore::IsDetachedLimb(e);
				if ( piece ? e->IsHidden() : !CombatRemains(*e) ) continue;
				Remnant &item=remains[piece].Alloc();
				item.subject=e;
				item.since=e->spawnArgs.GetInt(remainsTime);
			}
			for ( auto &queue : remains ) {
				queue.Sort([](const Remnant *a,const Remnant *b)->int {
					if ( a->since!=b->since ) return a->since<b->since ? -1 : 1;
					const unsigned x=a->subject.GetSpawnId(), y=b->subject.GetSpawnId();
					return (x>y)-(x<y);
				});
			}
		}
		corpseSetting=limit;
		nextCorpseTrim=gameLocal.time;
	}
	if ( limit<0 || gameLocal.time<nextCorpseTrim ) return;
	nextCorpseTrim=gameLocal.time+250;
	// Never discard a fresh kill mid-animation. Cap detached limbs separately
	// so tearing off an arm doesn't consume the slot of a complete ragdoll.
	int budget=3;
	for ( int piece=0;piece<2 && budget;++piece ) {
		idList<Remnant> &queue=remains[piece];
		const int cap=limit*(piece ? 2 : 1);
		if ( queue.Num()<=cap ) continue;
		int n=0;
		for ( int i=0;i<queue.Num();++i ) {
			const Remnant &item=queue[i];
			idEntity *e=item.subject.GetEntity();
			if ( !e || e->IsHidden() || item.since!=e->spawnArgs.GetInt(remainsTime) ||
			     !(piece ? corpseGore::IsDetachedLimb(e) : CombatRemains(*e)) ) continue;
			queue[n++]=item;
		}
		int keep=0, excess=n-cap;
		for ( int i=0;i<n;++i ) {
			const Remnant &item=queue[i];
			idEntity *e=item.subject.GetEntity();
			if ( !e ) continue;
			if ( excess<=0 || !budget || gameLocal.time-item.since<3000 || InUse(*e) ) {
				queue[keep++]=item;
				continue;
			}
			--budget;
			--excess;
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Corpse limit %d retired %s age %d piece %d\n",limit,e->GetName(),gameLocal.time-item.since,piece);
			e->GetPhysics()->PutToRest();
			if ( e->IsType(idAI::Type) ) {
				idAI &actor=static_cast<idAI&>(*e);
				actor.UnlinkCombat();
				if ( actor.targets.Num() ) {
					// Keep script references intact after a map trigger has fired.
					actor.GetPhysics()->DisableClip();
					e->Hide();
				} else actor.ClearCrushedCorpse();
			} else {
				e->GetPhysics()->DisableClip();
				e->Hide();
				e->PostEventMS(&EV_Remove,0);
			}
		}
		queue.SetNum(keep,false);
		// Avoid a single mass removal when loading a crowded map.
		if ( !budget ) nextCorpseTrim=gameLocal.time+75;
	}
}

void idWorldspawn::FollowBody( idAI &actor, bool fresh, idEntity *killer ) {
	if ( !Extras() || !actor.KeepsCorpse() || actor.IsHidden() || !actor.IsActiveAF() || gameLocal.inCinematic ||
	     idAI::UsesRetailDeath(&actor) || !actor.spawnArgs.GetBool("bleed") ) return;
	idPhysics_AF *af=actor.GetAFPhysics();
	if ( !LocalEffect(af->GetOrigin(),g_goreQuality.GetInteger()<0 ? 470.f : 1150.f-125.f*GorePressure()) ) return;
	if ( fresh && killer && killer->IsType(idPlayer::Type) ) {
		idPlayer &player=*static_cast<idPlayer*>(killer);
		const idVec3 delta=af->GetOrigin()-player.GetPhysics()->GetOrigin();
		if ( !actor.spawnArgs.GetBool("reprisal_bench_target") && delta.LengthSqr()<Square(152.f) && player.viewAngles.ToForward()*delta>8.0f ) {
			StainGuard(player);
			if ( !actor.spawnArgs.GetInt("reprisal_burn_grade") ) {
				const idStr equipped=player.EquippedGunName();
				if ( !equipped.IsEmpty() )
					corpseGore::StainGear(player,equipped,(delta*player.viewAngles.ToMat3()[1])/Max(15.f,delta.LengthFast()*.62f));
			}
		}
	}
	const int now=gameLocal.time;
	for ( int i=0;i<trails.Num();++i ) {
		if ( trails[i].subject.GetEntity()==&actor ) {
			trails[i].end=now+(fresh?3250:6700);
			trails[i].remaining=Max(trails[i].remaining,fresh?5:12);
			return;
		}
	}
	if ( trails.Num()>=12 ) return;
	Trail &t=trails.Alloc();
	t.subject=&actor;
	t.last=af->GetOrigin();
	t.touching=false;
	t.next=now;
	t.end=now+(fresh?3250:6700);
	t.remaining=fresh?8:12;
	t.limb=-1;
	t.pulses=0;
	t.left=t.hand=false;
	t.twitch=now+600+(actor.entityNumber*79)%470;
	idRandom rng((now>>4)^(actor.entityNumber*733));
	if ( fresh && rng.RandomInt(100)<(GorePressure()?29:57) ) {
		const bool hand=rng.RandomInt(3)!=0;
		const bool left=rng.RandomInt(2)!=0;
		idAnimator *anim=actor.GetAnimator();
		const jointHandle_t joint=anim->GetJointHandle(hand ? (left?"Lhand":"Rhand") : (left?"Ltoe_r":"Rtoe_r"));
		if ( joint!=INVALID_JOINT ) {
			const int index=actor.BodyForClipModelId(JOINT_HANDLE_TO_CLIPMODEL_ID(joint));
			if ( index>0 && index<af->GetNumBodies() ) {
				t.limb=index;
				t.hand=hand;
				t.left=left;
				const int kind=actor.spawnArgs.GetInt("rp_terminal");
				t.pulses=kind==1?1:(!GorePressure() && (kind==2 || (hand && (actor.entityNumber&1)))) ? 3 : 2;
				if(kind==2)t.twitch=now+310+(actor.entityNumber*79)%260;
			}
		}
	}
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Aftermath tracking %s limb %d\n",actor.GetName(),t.limb);
}

// Sample the posed outlet, not the pelvis. No extra physics object or ray.
// Favour the wound closest to the floor on a body with several exposed cuts.
static idVec3 DragSource( idAI &actor,const idVec3 &root,const idVec3 &up ) {
	const renderEntity_t &model=*actor.GetRenderEntity();
	if ( !model.joints || model.numJoints<=0 ) return root;
	idVec3 spot=root;
	float lowest=13.f;
	auto consider=[&](int j,const idVec3 &point){
		if ( j<0 || j>=model.numJoints ) return;
		const idJointMat &pose=model.joints[j];
		const idVec3 cut=model.origin+(pose.ToVec3()+pose*point)*model.axis;
		const idVec3 gap=cut-root;
		const float height=gap*up;
		if ( height<lowest && height>-14 && gap.LengthSqr()<Square(36.f) ) {
			spot=cut; lowest=height;
		}
	};
	if ( model.chestWound.radius>0 && !model.chestWound.charred ) consider(model.chestWound.joint,model.chestWound.point);
	if ( model.bellyWound.radius>0 && !model.bellyWound.charred ) consider(model.bellyWound.joint,model.bellyWound.point);
	const int open=actor.spawnArgs.GetInt("remake_sever_mask") & ~model.sealedStumps;
	if ( open ) {
		const int anchors[]={1,2,4,8,16,32,MODEL_IMP_WAIST,65536,131072,262144,524288};
		for ( int bit:anchors ) if ( open & bit ) {
			const int j=actor.spawnArgs.GetInt(va("reprisal_stump_anchor_%d",bit),"-1");
			if ( j>=0 ) consider(j,actor.spawnArgs.GetVector(va("reprisal_stump_offset_%d",bit)));
		}
	}
	// The horizontal position follows the wound, height is anchored to
	// the supported body so flexing a shoulder cannot break the trail.
	return spot-up*((spot-root)*up);
}

bool idWorldspawn::SampleTrail( Trail &t, int now, int &rays ) {
	idAI *actor=static_cast<idAI*>(t.subject.GetEntity());
	if ( now>=t.end || !actor || actor->IsHidden() || actor->health>0 || !actor->IsActiveAF() ||
	     actor->GetRenderEntity()->burnedParts & MODEL_BURN_TORSO ) return false;
	if ( now<t.next ) return true;
	t.next=now+48;
	idPhysics_AF *af=actor->GetAFPhysics();
	const idVec3 root=af->GetOrigin(), up=-af->GetGravityNormal();
	if ( !LocalEffect(root,1180) ) return false;
	const idVec3 p=DragSource(*actor,root,up);
	bool grounded=false;
	for ( int i=0; i<af->GetNumContacts(); ++i ) {
		const contactInfo_t &contact=af->GetContact(i);
		if ( contact.entityNum!=actor->entityNumber && contact.normal*up>.71f && idMath::Fabs((p-contact.point)*up)<19 ) {
			grounded=true; break;
		}
	}
	if ( t.pulses && now>=t.twitch && grounded ) {
		// One light, local contraction and a much weaker follow-through.
		// Never move an amputated limb or restart a settled body in the distance.
		if ( t.limb>=af->GetNumBodies() || (actor->spawnArgs.GetInt("remake_sever_mask") & (t.hand?(t.left?2|65536:4|131072):(t.left?8|262144:16|524288))) ||
		     !LocalEffect(p,610) || !gameLocal.InPlayerPVS(actor) ) t.pulses=0;
		else {
			const idVec3 origin=af->GetOrigin(t.limb);
			idVec3 side=(p-origin).Cross(up);
			side.Normalize();
			// Brief flex, counter-pull and release, all in the AF's own space.
			const unsigned seed=(unsigned)actor->entityNumber*2654435761u;
			const float weight=(t.hand?1.f:.82f)*(.86f+.025f*((seed>>20)&15));
			const float lateral=(seed&0x200)?1.f:-1.f;
			const idVec3 kick=(up*(t.pulses==3 ? 32.f : t.pulses==2 ? 47.f : 13.f)
				+side*(lateral*(t.pulses==3 ? -12.f : t.pulses==2 ? 21.f : -7.f)))*weight;
			af->ApplyImpulse(t.limb,origin,kick*af->GetMass(t.limb));
			t.twitch=now+(actor->spawnArgs.GetInt("rp_terminal")==2?86+int(seed%58):
				t.pulses==3?81+int(seed%53):206+int((seed>>13)%211));
			if ( t.pulses>=2 && t.hand ) {
				actor->spawnArgs.SetInt("reprisal_flex_at",now);
				actor->spawnArgs.SetBool("reprisal_flex_left",t.left);
			}
			--t.pulses;
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Aftermath twitch %s body %d\n",actor->GetName(),t.limb);
		}
	}
	if ( !t.pulses && (!t.remaining || af->IsAtRest()) ) return false;
	if ( !grounded || !t.touching || !g_decals.GetBool() || !t.remaining ) {
		t.last=p;
		t.touching=grounded;
		return true;
	}
	const idVec3 shift=p-t.last;
	if ( shift.LengthSqr()>Square(13.f) && af->GetLinearVelocity().LengthSqr()<Square(12.f) ) {
		t.last=p;
		return true;
	}
	const idVec3 travel=shift-up*(shift*up);
	// Short overlapping strokes follow a slow drag. Reset the segment
	// on steps, teleports, lost contact or airborne throws.
	if ( travel.LengthSqr()<Square(GorePressure()?8.f:6.f) && idMath::Fabs(shift*up)<7 ) return true;
	const idVec3 middle=(t.last+p)*.5f;
	t.last=p;
	if ( travel.LengthSqr()>Square(44.f) || idMath::Fabs(shift*up)>7.f || !rays || GetWorldBloodCount()>=g_bloodMarkLimit.GetInteger() ) return true;
	--rays;
	BloodMark skid;
	if ( !FindPoolFloor(middle+up*2,-up,23,skid) || skid.surface.GetEntity()!=this ) return true;
	idRandom pattern(now^(actor->entityNumber*131));
	const bool drag=travel.LengthSqr()<Square(18.f);
	const float wet=Min(1.f,.43f+.075f*t.remaining);
	skid.size=Min(56.f,travel.Length()+(drag?17.f:21.f)*wet+4.f*pattern.RandomFloat());
	skid.sprite=BLOOD_SKID;
	if ( StoreBlood(skid,travel,pattern) ) {
		--t.remaining;
		// A narrower parallel streak at the trailing shoulder. It has its
		// own floor check and costs one of this frame's three ray slots.
		if ( drag && rays>0 && t.remaining>=3 && (t.remaining%3)==0 && !GorePressure() &&
		     GetWorldBloodCount()<g_bloodMarkLimit.GetInteger() ) {
			idVec3 side=travel.Cross(up);
			side.Normalize();
			const float offset=(actor->entityNumber&1) ? -8.f : 8.f;
			BloodMark edge;
			--rays;
			if ( FindPoolFloor(middle+side*offset+up*2,-up,23,edge) && edge.surface.GetEntity()==this &&
			     (edge.point-skid.point).LengthSqr()<Square(10.f) ) {
				edge.sprite=BLOOD_SKID;
				edge.size=skid.size*.53f;
				StoreBlood(edge,travel,pattern);
			}
		}
		if ( g_debugDamage.GetBool() ) gameLocal.Printf("Body smear %s at %s\n",actor->GetName(),skid.point.ToString(1));
	}
	return true;
}

void idWorldspawn::UpdateAftermath() {
	const int now=gameLocal.time;
	if ( !Extras() ) { ClearAftermath(); return; }
	if ( spawnArgs.FindKey("rp_crush_at") ) {
		const int age=now-spawnArgs.GetInt("rp_crush_at");
		const idVec3 p=spawnArgs.GetVector("rp_crush_position");
		spawnArgs.Delete("rp_crush_at");
		spawnArgs.Delete("rp_crush_position");
		if ( age>=0 && age<330 && LocalEffect(p,810) && !gameLocal.inCinematic ) {
			const idVec3 up(0,0,1);
			QueueGoreCue(p,GORE_CRUSH);
			SprayBlood(this,p,up,CHEST_SPRAY);
			Mist(p,up,84);
			if ( !g_skipFX.GetBool() && GorePressure()<2 ) {
				corpseGore::EmitDrops("reprisal_chest_rupture",p,up,now);
				BurstWallBlood(*this,p);
			}
			if ( g_debugDamage.GetBool() ) gameLocal.Printf("Crush contact at %s\n",p.ToString(1));
		}
	}
	if ( tissueLinks.Num() ) UpdateChains(now,false);
	if ( drips.Num() && now>=nextDripTick ) {
		nextDripTick=now+32+16*GorePressure();
		UpdateDrips(now);
	}
	if ( trails.Num() && now>=nextTrailTick ) {
		const int pressure=g_goreQuality.GetInteger()<0?3:GorePressure();
		nextTrailTick=now+16+12*pressure;
		int rays=Max(1,3-pressure);
		for ( int i=trails.Num()-1;i>=0;--i )
			if ( !SampleTrail(trails[i],now,rays) ) trails.RemoveIndex(i);
	}
}


void idWorldspawn::StainGuard( idPlayer &player ) {
	if ( !Extras() || !g_decals.GetBool() || !player.HasSecurityShieldEquipped() ||
	     gameLocal.time<player.spawnArgs.GetInt("reprisal_next_visor") ) return;
	const int count=player.spawnArgs.GetInt("reprisal_visor_stains");
	if ( count>=4 && gameLocal.time-player.spawnArgs.GetInt("rp_guard_wet")<6400 ) return;
	player.spawnArgs.SetInt("rp_guard_wet",gameLocal.time);
	player.spawnArgs.SetInt("reprisal_visor_stains",Min(4,count+1));
	player.spawnArgs.SetInt("reprisal_next_visor",gameLocal.time+260);
	if ( g_debugDamage.GetBool() ) gameLocal.Printf("Visor stain %d\n",count+1);
}
