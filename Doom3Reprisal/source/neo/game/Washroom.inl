// Use a render ray only on key-down and at palm contact. These props are
// func_statics with shared collision hulls, not individually scripted buttons.
namespace Washroom {
using namespace Station;
using Device=Station::Kind;
enum { Contact = 308, Duration = 708, CanRest = 750, SnackRest = 538 };
static int CarryRest(const idDict &args) {
    return args.GetInt("rp_refresh") == Chocolate ? SnackRest : CanRest;
}
static int Hold(int mode) {
    switch(abs(mode)) {
    case DryPalms:return 2132;
    case Coffee:case Snack:case Can:return 2412;
    case Lean:return 1230;
    case Stretch:return 2120;
    case Punch:return 102;
    case Extinguisher:case Oven:case Hatch:return 297;
    case Wipe:return 385;
    case Salute:return 698;
    case Window:case Tank:return 490;
    case Drawers:return 165;
    default:return 0;
    }
}
// Keep the reach and return at full speed. Extend only the time at contact.
static float Phase(int mode,float t) {
    const int extra=Hold(mode);
    if(t<Contact || extra==0)return t;
    return t<Contact+extra+52 ? Contact+52.f*(t-Contact)/(extra+52) : t-extra;
}

// Use the original pickup time while waiting. The simulation parks
// fixtureStart on the same animation frame each tick, but the renderer
// can sample several times between two ticks. Reusing the moving start
// would replay the last part of the reach over and over.
static int DrinkPoseAge(const idDict &args, int renderTime, int start) {
    if (!args.GetBool("rp_can_wait")) return renderTime - start;
    const int pickup = args.FindKey("rp_drink_time") ? args.GetInt("rp_drink_time") : start;
    return idMath::ClampInt(0, CarryRest(args), renderTime - pickup);
}

// Consume only a fresh offhand press. This is the configurable secondary
// action, including before the marine receives his first weapon.
static bool DrinkButton(idPlayer &p, int kind, int start) {
    idDict &s = p.spawnArgs;
    if (kind == Can || kind == Coffee || kind == Snack) {
        s.SetBool("rp_can_early", true);
        return true;
    }
    if (kind != -Can) return false;
    const int item = s.GetInt("rp_refresh");
    if (item != Soda && item != Java && item != Chocolate) return false;
    if (s.GetBool("rp_can_wait")) {
        s.Delete("rp_can_wait");
        s.SetInt("rp_drink_time", start);
        if (g_debugDamage.GetBool())
            gameLocal.Printf("Station right click drink %d at %d\n", item, gameLocal.time);
    }
    return true;
}

// Sample the installed articulated hands in bind pose. Hide the other
// surfaces via a whitelist. An incompatible add-on falls back to fists.
static bool Hands(idAnimator &rig,int mode) {
    if(mode==Can || mode==Coffee || mode==Snack || mode==DryPalms || mode==Salute || mode==Stretch || mode==Lean) {
        const idDeclSkin *skin=declManager->FindSkin("skins/reprisal/station/palms",false);
        if(skin && rig.SetModel("viewmodel_grenade")) {
            bool complete=true;
            for(const char *joint:{"Lhand","Lmiddle1","Lindex1","Lpinky1","Lthumb1","Rhand","Rmiddle1","Rindex1","Rpinky1","Rthumb1"})
                if(rig.GetJointHandle(joint)==INVALID_JOINT)complete=false;
            if(complete)return true;
        }
    }
    if(!rig.SetModel("viewmodel_fists"))return false;
    const int idle=rig.GetAnim("idle");
    if(idle)rig.CycleAnim(ANIMCHANNEL_ALL,idle,gameLocal.time,0);
    return true;
}
// Share one target for the air emitter and the second press.
static idVec3 Nozzle(const renderEntity_t &model) {
    return model.origin+idVec3(-5.65f,-9.f,.7f)*model.axis;
}
static bool Running(idEntity *unit) {
    return unit && !unit->IsHidden() && unit->spawnArgs.GetInt("rp_dryer_until")>gameLocal.time;
}
static bool Facing(idPlayer &p,const idVec3 &at) {
    const idVec3 ray=at-p.GetEyePosition();
    const float d=ray.Length();
    return d<84.f && (d<19.f || ray*p.viewAngles.ToForward()>.80f*d);
}
// Sample a horizontal handrail, not a wall, a counter or a one-sided door.
// A narrow render ray often misses the tubular trim. Probe downward across
// the waist at key-down, verify the top on either side and room above it.
static bool FindRail(idPlayer &p,idVec3 &rail) {
    if(p.noclip || p.GetBindMaster() || p.usercmd.upmove || p.viewAngles.pitch<8 ||
       p.viewAngles.pitch>68 || !p.GetPhysics()->HasGroundContacts())return false;
    const auto axes=idAngles(0,p.viewAngles.yaw,0).ToMat3();
    const idVec3 src=p.GetPhysics()->GetOrigin();
    const idVec3 eye=p.GetEyePosition();
    for(float level:{39.f,38.f,40.f,42.f,36.f,45.f,33.f,41.f,43.f,44.f,37.f,35.f,34.f}) {
        trace_t f;
        const idVec3 start=src+up*level;
        if(!gameLocal.clip.TracePoint(f,start,start+axes[0]*36,MASK_SHOT_RENDERMODEL,&p))continue;
        if(!f.c.material || f.fraction<.26f || f.c.entityNum<0)continue;
        const char *mat=f.c.material->GetName();
        if(!(Has(mat,"rail") || Has(mat,"stesilverswatch") || Has(mat,"pipe") || Has(mat,"base_trim/ste")))continue;
        idVec3 n=f.c.normal;n.z=0;
        if(n.Normalize()<.05f || n*axes[0]>-.77f)continue;
        if(g_debugDamage.GetBool())gameLocal.Printf("Rail lip %s %s\n",f.endpos.ToString(1),mat);
        const idVec3 center=f.endpos-n*.82f;
        const idVec3 side=n.Cross(up);
        bool narrow=true;
        for(float offset:{-8.f,0.f,8.f}) {
            const idVec3 point=center+side*offset;
            trace_t top;
            if(!gameLocal.clip.TracePoint(top,point+up*13,point-up*4,MASK_SHOT_RENDERMODEL,&p) ||
                top.endpos.z>point.z+6.f || top.c.entityNum!=f.c.entityNum){narrow=false;break;}
            if(!offset)rail=top.endpos;
        }
        if(!narrow || gameLocal.clip.TracePoint(f,eye,rail+up*6-n*9,MASK_SHOT_BOUNDINGBOX,&p))continue;
        idVec3 look=rail-eye;look.Normalize();
        if(p.viewAngles.ToForward()*look<.90f)continue;
        p.spawnArgs.SetFloat("rp_lean_yaw",(-n).ToYaw());
        return true;
    }
    return false;
}
static void LeanView(const idPlayer &p,int t,idVec3 &eye,idAngles &angles,const idVec3 &rail) {
    const float w=Ease(t/672.f)*(1-Ease((t-1310)/552.f));
    const auto dir=idAngles(0,p.spawnArgs.GetFloat("rp_lean_yaw"),0).ToForward();
    const float d=idMath::ClampFloat(0,10,(rail-eye)*dir-17.f);
    const idVec3 target=eye+dir*d+up*(rail.z+17.9f-eye.z);
    trace_t tr;
    gameLocal.clip.TraceBounds(tr,eye,target,idBounds(vec3_origin).Expand(3),MASK_SOLID,&p);
    eye+=(tr.endpos-eye)*w;
    angles.roll+=1.2f*w;
    angles.pitch+=2.6f*Ease(t/410.f)*(1-Ease((t-407)/346.f));
}
static bool SmallItem(idPlayer &p,trace_t &hit,idEntity *&target) {
    const idVec3 eye=p.GetEyePosition(), end=eye+p.viewAngles.ToForward()*81;
    const idBounds test=idBounds(vec3_origin).Expand(3.2f);
    trace_t outer;
    if(!gameLocal.clip.TraceBounds(outer,eye,end,test,CONTENTS_CORPSE|CONTENTS_RENDERMODEL,&p) ||
       outer.c.entityNum<0 || outer.c.entityNum>=ENTITYNUM_WORLD)return false;
    auto *item=gameLocal.entities[outer.c.entityNum];
    if(!item || item->IsHidden() || item->spawnArgs.GetInt("rp_amenity")!=Snack)return false;
    const idVec3 goal=item->GetPhysics()->GetAbsBounds().GetCenter();
    if((goal-eye).LengthSqr()>Square(81.f))return false;
    trace_t testSight;
    if(gameLocal.clip.TracePoint(testSight,eye,goal,MASK_SHOT_BOUNDINGBOX,&p) && testSight.c.entityNum!=item->entityNumber)return false;
    target=item;hit=outer;hit.c.point=goal;
    return true;
}
static Device Aim(idPlayer &p,modelTrace_t &hit,idEntity *&target) {
    const idVec3 eye=p.GetEyePosition(), end=eye+p.viewAngles.ToForward()*78.f;
    trace_t trace;
    gameLocal.clip.TracePoint(trace,eye,end,MASK_SHOT_RENDERMODEL,&p);
    target=trace.fraction<1 && trace.c.entityNum>=0 && trace.c.entityNum<MAX_GENTITIES ? gameLocal.entities[trace.c.entityNum] : NULL;
    Device kind=target?Identify(*target,trace.c.material):None;
    if(kind==None && SmallItem(p,trace,target))kind=Snack;
    // The cup is short and recessed in the tray. Permit a press on
    // the dispenser body once the coffee is ready, as well as on the cup.
    if(kind==Brewer && target) {
        if(auto *cup=Ref(target->spawnArgs,"rp_cup")) {
            target=cup;kind=Coffee;trace.c.point=cup->GetPhysics()->GetOrigin();
        }
    }
    if(kind==None || kind==Salute) {
        trace_t actor;
        if(gameLocal.clip.TracePoint(actor,eye,end,MASK_SHOT_BOUNDINGBOX,&p) && actor.c.entityNum>=0 &&
           actor.c.entityNum<ENTITYNUM_WORLD && actor.fraction<=trace.fraction+.01f) {
            idEntity *e=gameLocal.entities[actor.c.entityNum];
            if(e && e->IsType(idAFAttachment::Type))e=static_cast<idAFAttachment*>(e)->GetBody();
            if(e && Friendly(*e)){kind=Salute;target=e;trace=actor;}
        }
    }
    // Allow aiming a little below the nozzle on the second key press.
    // The fallback only applies to the specific dryer just activated.
    if(kind==None || kind==Dryer) {
        idEntity *unit=kind==Dryer?target:Ref(p.spawnArgs,"rp_last_dryer");
        if(Running(unit) && unit->GetRenderEntity()) {
            const idVec3 nozzle=Nozzle(*unit->GetRenderEntity());
            if(Facing(p,nozzle)) {
                trace_t reach;
                gameLocal.clip.TracePoint(reach,eye,nozzle,MASK_SOLID,&p);
                if(reach.fraction>=1.f || reach.c.entityNum==unit->entityNumber){
                    target=unit;
                    hit.entity=target->GetRenderEntity();hit.point=nozzle-idVec3(0,0,6.35f);
                    hit.normal=up;
                    return DryPalms;
                }
            }
        }
    }
    if(!target || !kind || kind==Sprinkler || (kind==Extinguisher && target->spawnArgs.GetBool("rp_valve")) || kind==Fan || kind==Cylinder ||
        kind==Sample || kind==Chamber || kind==Bulb || target->spawnArgs.GetBool("rp_spent") ||
        target->spawnArgs.GetBool("reprisal_shorted") || gameLocal.time<target->spawnArgs.GetInt("rp_fixture_ready"))return None;
    hit.entity=target->GetRenderEntity();hit.point=trace.c.point;hit.normal=trace.c.normal;
    if(g_debugDamage.GetBool())gameLocal.Printf("Fixture aim %s kind %d at %s\n",target->GetName(),int(kind),hit.point.ToString(1));
    return kind;
}

static void Dispense(idPlayer &p,Device kind,const renderEntity_t &model) {
	if(!Room())return;
	const bool soap=kind==Soap, dryer=kind==Dryer;
	const int ms=soap?980:dryer?7180:3840;
	const idVec3 local=soap?idVec3(0,-2.61f,-.21f):
		kind==LabSink?idVec3(0,-7.96f,2.88f):kind==DamagedSink?idVec3(-1.15f,-14.5f,24.09f):idVec3(0,-12.63f,24.47f);
	const idVec3 at=dryer?Nozzle(model):model.origin+local*model.axis;
	const bool cursed=!soap && !dryer && Scare(*gameLocal.entities[model.entityNum],"rp_red_water",6);
	const char *particle=cursed?"rp_site_tapblood.prt":dryer?"rp_handdryer.prt":soap?"rp_soap.prt":kind==LabSink?"rp_labtap.prt":"rp_faucet.prt";
	const char *sound=dryer?"rp_handdryer":soap?"rp_soap":"rp_faucet";
	idEntity *unit=gameLocal.entities[model.entityNum];
	idDict a;
	a.SetVector("origin",at);
	a.SetMatrix("rotation",model.axis);
	a.Set("model",particle);
	a.SetBool("noshadows",true);
	a.SetBool("solid",false);
	// A single short-lived, non-solid emitter per appliance. The sound
	// plays from the nozzle and can decay after the particles stop.
	idEntity *fx=Make(idFuncEmitter::Type,&a);
	if(!fx)return;
	fx->SetShaderParm(SHADERPARM_TIMEOFFSET,-MS2SEC(gameLocal.time));
	fx->PostEventMS(&EV_Remove,ms);
	unit->spawnArgs.SetInt("rp_fixture_ready",gameLocal.time+ms);
	int length=0;
	const idSoundShader *snd=declManager->FindSound(sound,false);
	if(snd)CoopScenery::Sound(*fx,snd,SND_CHANNEL_BODY,&length);
	if(dryer) {
        unit->spawnArgs.SetInt("rp_dryer_until",gameLocal.time+(length>0?Min(ms,length):ms));
        p.spawnArgs.SetInt("rp_last_dryer",gameLocal.GetSpawnId(unit));
    }
    if(!soap && !dryer && !cursed) {SetWater(p);Spot(p.GetPhysics()->GetOrigin()+up*9,"wet",24,&p,true);}
	if(g_debugDamage.GetBool())gameLocal.Printf("Fixture use %s on %s at %s sound %d ms\n",sound,unit->GetName(),at.ToString(2),length);
}

// Tell a coop player what is in reach. "u:" is the interact key, "o:" the offhand one.
static const char *Prompt(idPlayer &p,bool free) {
    const idDict &s=p.spawnArgs;
    if(Sitting::Active(p))return Sitting::Age(s,gameLocal.time)>=1040 && gameLocal.time-s.GetInt("rp_sit_start")<6000?"u:STAND UP":"";
    if(s.GetBool("rp_can_wait")) {
        const int item=s.GetInt("rp_refresh");
        return item==Chocolate?"o:EAT":"o:DRINK";
    }
    if(!free || s.FindKey("rp_play") || s.FindKey("rp_held_id"))return "";
    modelTrace_t hit;
    idEntity *target=NULL;
    switch(Aim(p,hit,target)) {
    case Sink:case DamagedSink:case LabSink:return "u:WASH HANDS";
    case Soap:return "u:SOAP";
    case Dryer:return "u:HAND DRYER";
    case DryPalms:return "u:DRY HANDS";
    case Toilet:case Urinal:return "u:FLUSH";
    case Vend:return "u:BUY SODA";
    case VendingFood:return "u:BUY SNACK";
    case Can:return "u:TAKE CAN";
    case Snack:return "u:TAKE SNACK";
    case Coffee:return "u:TAKE COFFEE";
    case Brewer:return "u:BREW COFFEE";
    case Oven:case Hatch:return "u:MICROWAVE";
    case Chair:return "u:SIT DOWN";
    case DeskLamp:return "u:LAMP";
    case Screen:return "u:SCREEN";
    case Drawers:case Cabinet:return "u:OPEN";
    case Scope:return "u:MICROSCOPE";
    case Projection:return "u:PROJECTOR";
    case Wipe:return "u:WIPE MIRROR";
    case Extinguisher:return "u:EXTINGUISHER";
    case Salute:return "u:SALUTE";
    default:break;
    }
    const idVec3 eye=p.GetEyePosition();
    trace_t t;
    if(!gameLocal.clip.TracePoint(t,eye,eye+p.viewAngles.ToForward()*86,MASK_SHOT_RENDERMODEL|CONTENTS_CORPSE,&p) ||
       t.c.entityNum<0 || t.c.entityNum>=ENTITYNUM_WORLD || !gameLocal.entities[t.c.entityNum])return "";
    idEntity &e=*gameLocal.entities[t.c.entityNum];
    return e.spawnArgs.GetInt("rp_amenity")==Towel?"u:PAPER TOWEL":Pocketable(e)?"u:PICK UP":"";
}
}

void idPlayer::PackFixture(idDict &out) const {
    if(!fixtureKind)return;
    out.SetInt("fx_kind",fixtureKind);
    out.SetVector("fx_point",fixturePoint);
    // A held item or a lean parks on one frame. Both sides hold it there themselves.
    const int age=gameLocal.time-fixtureStart;
    if(fixtureKind==-Station::Can && spawnArgs.GetBool("rp_can_wait") && age>=Washroom::CarryRest(spawnArgs))out.SetInt("fx_park",Washroom::CarryRest(spawnArgs));
    else if(fixtureKind==-Station::Lean && !spawnArgs.GetBool("rp_lean_exit") && age>=984)out.SetInt("fx_park",984);
    else out.SetInt("fx_start",fixtureStart);
}
void idPlayer::UnpackFixture() {
    UnpackModules();
    const int kind=spawnArgs.GetInt("fx_kind");
    if(kind!=fixtureKind) {
        if(kind && abs(kind)!=abs(fixtureKind)) {Washroom::Hands(meleeAnimator,abs(kind));gripJoint=INVALID_JOINT;}
        if(!kind) {
            FreeDrinkModels();
            if(finishLight>=0)FreeFinishEffects();
        }
        fixtureKind=kind;
    }
    fixturePoint=spawnArgs.GetVector("fx_point");
    if(spawnArgs.FindKey("fx_start"))fixtureStart=spawnArgs.GetInt("fx_start");
    FollowFixture();
}
// Coop client, once per predicted tick.
void idPlayer::FollowFixture() {
    if(fixtureKind && spawnArgs.FindKey("fx_park"))fixtureStart=gameLocal.time-spawnArgs.GetInt("fx_park");
}

void idPlayer::TryFixture() {
    if(fixtureKind==-Station::Lean){
        fixtureStart=Min(fixtureStart,gameLocal.time-1310);
        spawnArgs.SetBool("rp_lean_exit",true);
        return;
    }
    // Keep an unaccepted item in hand. A full coffee or a wrapped bar
    // can go to an escort. Other staff still accept only a sealed soda.
    if(spawnArgs.GetBool("rp_can_wait")) {
        if(!HasFixtureControl() || fixtureKind!=-Station::Can)return;
        // Match the same chair, reach, floor and occupancy checks used
        // with empty hands. Keep the offhand rig and its pending item.
        modelTrace_t hit;
        idEntity *seat=NULL;
        if(!ActiveGui() && Washroom::Aim(*this,hit,seat)==Station::Chair && seat) {
            if(!noclip && !physicsObj.IsCrouching() && physicsObj.HasGroundContacts() &&
               !spawnArgs.FindKey("reprisal_stomp_target"))
                Sitting::Begin(*this,*seat);
            return;
        }
        const int gift=spawnArgs.GetInt("rp_refresh");
        if(gift==Station::Soda || gift==Station::Chocolate || (gift==Station::Java && spawnArgs.GetInt("rp_coffee_left")==3)) {
            if(auto *friendAI=Station::OfferTarget(*this)) {
                if(gift!=Station::Soda && !friendAI->spawnArgs.GetInt("rp_escort"))return;
                if(friendAI->spawnArgs.GetInt("rp_escort")) {
                    if(!Station::EscortAtRest(*friendAI))return;
                    // A handoff can interrupt an ambient warning or a salute.
                    if(friendAI->spawnArgs.GetInt("rp_react")!=Station::Accept)friendAI->spawnArgs.Delete("rp_react_lock");
                    friendAI->spawnArgs.SetInt("rp_reply_face",gameLocal.time+2130);
                }
                if(gameLocal.time<friendAI->spawnArgs.GetInt("rp_react_lock"))return;
                friendAI->NoticeMarine(*this,Station::Accept);
                if(friendAI->spawnArgs.GetInt("rp_react_time")==gameLocal.time) {
                    spawnArgs.SetInt("rp_offer",gameLocal.GetSpawnId(friendAI));
                    spawnArgs.SetInt("rp_gift",gift);
                    spawnArgs.SetInt("rp_refresh",Station::Giving);
                    spawnArgs.Delete("rp_can_wait");
                    spawnArgs.SetInt("rp_drink_time",fixtureStart);
                }
            }
        }
        return;
    }
	if(spawnArgs.GetInt("rp_slide_until")>gameLocal.time){spawnArgs.SetInt("rp_slide_until",0);return;}
	if((fixtureKind && fixtureKind!=-Station::Dryer) || !HasFixtureControl() || shieldGuard || quickStart>=0 || ActiveGui() ||
	   gameLocal.time<meleeEndTime || physicsObj.OnLadder() || (usercmd.buttons & BUTTON_ATTACK) ||
	   (weapon.GetEntity() && weapon.GetEntity()->IsReloading()))return;
	modelTrace_t hit;
	idEntity *target=NULL;
	const int kind=Washroom::Aim(*this,hit,target);
    if(!kind && !fixtureKind && !focusCharacter && !physicsObj.IsCrouching() &&
       Washroom::FindRail(*this,fixturePoint) && Washroom::Hands(meleeAnimator,Station::Lean)) {
        fixtureStart=gameLocal.time;
        fixtureKind=-Station::Lean;
        gripJoint=INVALID_JOINT;
        spawnArgs.Delete("rp_lean_exit");
        if(g_debugDamage.GetBool())gameLocal.Printf("Rail at %s\n",fixturePoint.ToString(1));
        return;
    }
    if(kind==Station::Chair) {
        if(!fixtureKind && target && !noclip && !GetBindMaster() &&
           !physicsObj.IsCrouching() && physicsObj.HasGroundContacts() &&
           !spawnArgs.FindKey("reprisal_stomp_target")) {
            if(weapon.GetEntity())weapon.GetEntity()->CancelInspection();
            Sitting::Begin(*this,*target);
        }
        return;
    }
	if(!kind || (fixtureKind && kind!=Station::DryPalms) || (focusCharacter && kind!=Station::Salute))return;
	if(weapon.GetEntity())weapon.GetEntity()->CancelInspection();
	if(!Washroom::Hands(meleeAnimator,kind))return;
	gripJoint=INVALID_JOINT;
	fixtureStart=gameLocal.time;
	fixtureKind=kind==Station::DryPalms?-kind:kind;
    if(kind==Station::Can || kind==Station::Snack || kind==Station::Coffee){
        spawnArgs.Delete("rp_can_early");spawnArgs.Delete("rp_refresh");spawnArgs.Delete("rp_offer");
    }
    if(kind==Station::DryPalms && g_debugDamage.GetBool())
        gameLocal.Printf("Dry hands under %s at %s\n",target->GetName(),hit.point.ToString(1));
	fixturePoint=hit.point;
	spawnArgs.SetInt("rp_device",gameLocal.GetSpawnId(target));
}

float idPlayer::FixtureDip(int now) const {
	if(!fixtureKind || fixtureKind==-Station::Stretch)return Sitting::Stow(*this,now);
	const int age=now-fixtureStart;
	const bool drink=abs(fixtureKind)==Station::Can || abs(fixtureKind)==Station::DryPalms;
    const float v=idMath::ClampFloat(0.f,1.f,Min(age/(drink?218.f:132.f),(Washroom::Duration+Washroom::Hold(fixtureKind)-age)/(drink?282.f:157.f)));
    const float dip=v*v*(3.f-2.f*v);
    return Sitting::Active(*this) ? Max(dip,Sitting::Stow(*this,now)) : dip;
}

void idPlayer::UpdateFixture() {
    // Restore only a committed pickup. Timers and milestones are in the
    // normal entity dictionary so the binary save layout stays unchanged.
    if(fixtureKind==-Station::Lean && !spawnArgs.GetBool("rp_lean_exit")){
        const int t=gameLocal.time-fixtureStart;
        if(usercmd.forwardmove || usercmd.rightmove || usercmd.upmove || t>0 && lastDmgTime>fixtureStart ||
           idMath::Fabs(idMath::AngleNormalize180(viewAngles.yaw-spawnArgs.GetFloat("rp_lean_yaw")))>73 ||
           !physicsObj.HasGroundContacts()){
            fixtureStart=gameLocal.time-(t<590?1936-t:1310);
            spawnArgs.SetBool("rp_lean_exit",true);
        } else fixtureStart=Max(fixtureStart,gameLocal.time-984);
    }
    bool waiting=spawnArgs.GetBool("rp_can_wait");
    const bool busy=!HasFixtureControl() || quickStart>=0 || gameLocal.time<meleeEndTime ||
        shieldGuard || ((usercmd.buttons&BUTTON_ATTACK) && abs(fixtureKind)!=Station::Punch) ||
        (fixtureKind==-Station::Stretch && (!Sitting::Active(*this) || spawnArgs.GetInt("rp_sit_lift"))) ||
        (weapon.GetEntity() && weapon.GetEntity()->IsReloading());
    if(busy && fixtureKind==-Station::Can && spawnArgs.GetInt("rp_refresh")==Station::Giving && spawnArgs.GetInt("rp_drink_stage")==1) {
        spawnArgs.Delete("rp_offer");
        spawnArgs.SetInt("rp_refresh",spawnArgs.GetInt("rp_gift"));
        spawnArgs.SetBool("rp_can_wait",true);
        waiting=true;
    }
    // A combat interruption can interrupt the sip, but the current
    // level is committed only at the swallowing cue below.
    if(busy && fixtureKind==-Station::Can && spawnArgs.GetInt("rp_refresh")==Station::Java &&
       spawnArgs.GetInt("rp_coffee_left")>0 && !waiting) {
        spawnArgs.SetInt("rp_drink_time",gameLocal.time-Washroom::CanRest);
        spawnArgs.SetBool("rp_can_wait",true);
        spawnArgs.SetInt("rp_drink_stage",1);
        waiting=true;
    }
    // Keep a held pickup during a fight, PDA use or a cinematic.
    // Avoid swapping the melee rig underneath a higher priority animation.
    if(waiting && busy && health>0 && !spectating && spawnArgs.GetInt("rp_drink_stage")==1) {
        if(fixtureKind) {
            fixtureKind=0;
            if(finishLight>=0)FreeFinishEffects();
            FreeDrinkModels();
        }
        return;
    }
    if(!fixtureKind && spawnArgs.GetInt("rp_drink_stage")) {
        fixtureStart=spawnArgs.GetInt("rp_drink_time");
        fixturePoint=spawnArgs.GetVector("rp_drink_point");
        fixtureKind=-Station::Can;
        Washroom::Hands(meleeAnimator,Station::Can);
        gripJoint=INVALID_JOINT;
    }
    if(waiting && fixtureKind==-Station::Can)
        fixtureStart=Max(fixtureStart,gameLocal.time-Washroom::CarryRest(spawnArgs));
    const int age=gameLocal.time-fixtureStart, mode=abs(fixtureKind);
    if(age<0 || age>=Washroom::Duration+Washroom::Hold(fixtureKind) || busy) {
        if(mode==Station::Can) {
            spawnArgs.Delete("rp_can_wait");
            spawnArgs.Delete("rp_can_early");
            spawnArgs.Delete("rp_drink_time");
            spawnArgs.Delete("rp_drink_stage");
            spawnArgs.Delete("rp_drink_point");
            spawnArgs.Delete("rp_coffee_left");
            spawnArgs.Delete("rp_refresh");spawnArgs.Delete("rp_offer");
            FreeDrinkModels();
        }
        if((mode==Station::DryPalms || mode==Station::Can) && finishLight>=0)FreeFinishEffects();
        spawnArgs.Delete("rp_knock_next");
        fixtureKind=0;
        return;
    }
    if(mode==Station::DryPalms) {
        const auto *unit=Station::Ref(spawnArgs,"rp_device");
        const int remaining=unit?unit->spawnArgs.GetInt("rp_dryer_until")-gameLocal.time:0;
        // Blend back to the grip when the fan stops or the player moves away.
        if(age<2340 && (remaining<365 || !Washroom::Facing(*this,fixturePoint))){
            fixtureStart=gameLocal.time-(age<436?2840-age:2340);
        } else if(age>=927 && age<2330 && spawnArgs.FindKey("reprisal_hand_stains_wet")) {
            spawnArgs.Delete("reprisal_hand_stains_wet");
        }
        return;
    }
    if(fixtureKind>0 && age>=((mode==Station::Can || mode==Station::Snack || mode==Station::Coffee)?414:Washroom::Contact)) {
        modelTrace_t hit;
        idEntity *target=NULL;
        const Washroom::Device kind=Washroom::Aim(*this,hit,target);
        if(fixtureKind==Station::Punch && kind==Station::Screen && target && gameLocal.GetSpawnId(target)==spawnArgs.GetInt("rp_device")){
            contactInfo_t c={};c.point=hit.point;c.normal=hit.normal;c.entityNum=target->entityNumber;
            Station::StrikeScreen(*target,c,*this);
        }
        // Pressing a vendor commits to the selected button. Let the player
        // look down at the tray during the reach, but not walk out of range
        // or activate another machine through an obstacle.
        if(mode==Station::VendingFood) {
            auto *machine=Station::Ref(spawnArgs,"rp_device");
            const idVec3 eye=GetEyePosition();
            if(machine && Station::Identify(*machine,NULL)==Station::VendingFood &&
               (eye-fixturePoint).LengthSqr()<=Square(81.f) &&
               gameLocal.time>=machine->spawnArgs.GetInt("rp_fixture_ready")) {
                trace_t tr;
                gameLocal.clip.TracePoint(tr,eye,fixturePoint,MASK_SHOT_BOUNDINGBOX,this);
                if(tr.fraction>=1.f || tr.c.entityNum==machine->entityNumber)
                    Station::Use(*this,Station::VendingFood,*machine,fixturePoint,tr.c.normal);
            }
        } else if(kind==fixtureKind && target && gameLocal.GetSpawnId(target)==spawnArgs.GetInt("rp_device") &&
           (hit.point-fixturePoint).LengthSqr()<Square(13.f)) {
            if(kind<=Station::Dryer)Washroom::Dispense(*this,kind,*hit.entity);
            else Station::Use(*this,kind,*target,hit.point,hit.normal);
        }
        if(mode==Station::Can || mode==Station::Coffee || mode==Station::Snack) {
            if(!spawnArgs.GetInt("rp_drink_stage")) {spawnArgs.Delete("rp_can_early");fixtureKind=0;return;}
            fixtureKind=Station::Can;
            if(!spawnArgs.GetBool("rp_can_early"))
                spawnArgs.SetBool("rp_can_wait",true);
            spawnArgs.Delete("rp_can_early");
            spawnArgs.SetInt("rp_drink_time",fixtureStart);
            spawnArgs.SetVector("rp_drink_point",fixturePoint);
        }
        fixtureKind=-fixtureKind;
    }
    if(fixtureKind<0 && (mode==Station::Window || mode==Station::Tank)) {
        const int next=spawnArgs.GetInt("rp_knock_next");
        if(next && gameLocal.time>=next) {
            spawnArgs.Delete("rp_knock_next");
            const idVec3 ray=fixturePoint-GetEyePosition();
            if(ray.LengthSqr()<Square(81.f) && ray*viewAngles.ToForward()>.91f*ray.Length()) {
                Station::Sound(*this,"rp_site_knock2");
                if(g_debugDamage.GetBool())gameLocal.Printf("Station knock return %d ms\n",age);
            }
        }
    }
    if(fixtureKind==-Station::Can && !waiting) {
        const int stage=spawnArgs.GetInt("rp_drink_stage");
        const int item=spawnArgs.GetInt("rp_refresh");
        if(item==Station::Giving) {
            if(stage==1 && age>=1318) {
                auto *npc=Station::Ref(spawnArgs,"rp_offer");
                if(npc && npc->IsType(idAI::Type))Station::TakeCan(*this,*static_cast<idAI*>(npc));
                if(spawnArgs.GetInt("rp_drink_stage")==1){
                    spawnArgs.Delete("rp_offer");spawnArgs.SetInt("rp_refresh",spawnArgs.GetInt("rp_gift"));
                    spawnArgs.SetBool("rp_can_wait",true);fixtureStart=gameLocal.time-Washroom::CanRest;
                }
            }
            return;
        }
        if(item==Station::Java) {
            // One click, one swallow. Each fresh cup starts full. Older
            // saves can still finish a one-use cup already in progress.
            if(stage<5 && age>=1500) {
                const int left=idMath::ClampInt(1,3,spawnArgs.GetInt("rp_coffee_left","1"))-1;
                spawnArgs.SetInt("rp_coffee_left",left);
                spawnArgs.SetInt("rp_drink_stage",5);
                spawnArgs.SetInt("rp_java_until",gameLocal.time+30000);
                Station::Sound(*this,"rp_site_swallow");
                if(g_debugDamage.GetBool())gameLocal.Printf("Coffee recovery 30 seconds, remaining %d\n",left);
            } else if(stage==5 && age>=2250 && spawnArgs.GetInt("rp_coffee_left")>0) {
                fixtureStart=gameLocal.time-Washroom::CanRest;
                spawnArgs.SetInt("rp_drink_time",fixtureStart);
                spawnArgs.SetInt("rp_drink_stage",1);
                spawnArgs.SetBool("rp_can_wait",true);
            }
            return;
        }
        if(stage==1 && age>=(item==Station::Chocolate?588:863)) {
            if(item==Station::Soda)Station::Sound(*this,"rp_site_open");
            else if(item==Station::Chocolate)Station::Sound(*this,"rp_site_unwrap");
            spawnArgs.SetInt("rp_drink_stage",2);
        } else if(stage==2 && age>=1482) {
            Station::Sound(*this,item==Station::Chocolate?"rp_site_snap":"rp_site_swallow");
            spawnArgs.SetInt("rp_drink_stage",3);
        } else if(stage==3 && age>=1842) {
            Station::Sound(*this,item==Station::Chocolate?"rp_site_snap":"rp_site_swallow");
            spawnArgs.SetInt("rp_drink_stage",4);
        } else if(stage==4 && age>=2030) {
            spawnArgs.SetInt("rp_drink_stage",5);
            const int before=health;
            if(health>0 && !gameLocal.IsReaper() && inventory.maxHealth>1)Give("health","1");
            if(g_debugDamage.GetBool())gameLocal.Printf("Station sip health %d -> %d max %d\n",before,health,inventory.maxHealth);
        } else if(stage==5 && item==Station::Soda && age>=2315){
            Station::Sound(*this,"rp_site_crumple");
            spawnArgs.SetInt("rp_drink_stage",6);
        } else if(stage==6 && item==Station::Soda && age>=2742) {
            spawnArgs.SetInt("rp_drink_stage",7);
            Station::PitchCan(*this);
        }
    }
}
