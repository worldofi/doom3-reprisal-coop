// Ambient props. Only the local player's interact key, contact events and
// the short event queue below drive these. Never poll all actors or appliances.
static float Ease(float x);
enum Refreshment { Soda, Java, Chocolate, Giving };


static bool Guard(const idEntity &a) {
    const char *d=a.GetEntityDefName();
    return Has(d,"marine") || Has(d,"security") || Has(d,"soldier") || Has(d,"sec_") ||
        a.spawnArgs.GetBool("reprisal_ally") || a.spawnArgs.GetBool("rp_escort");
}
// Rescued guards use the escort target selector. The original security
// AI can retain an unrelated enemy reference, including in older saves.
static bool EscortAtRest(const idEntity &e) {
    const auto &s=e.spawnArgs;
    return s.GetInt("rp_escort") && !s.FindKey("rp_bleed_until") && !s.GetInt("reprisal_test_desk") && !s.GetInt("reprisal_escort_target") &&
           gameLocal.time>=s.GetInt("rp_mag_due") && gameLocal.time>=s.GetInt("rp_evade") &&
           gameLocal.time>=s.GetInt("rp_check_until") && !s.FindKey("rp_passage");
}
static bool Available(idEntity &e) {
    return Friendly(e) && !Has(e.GetEntityDefName(),"cinematic") &&
        (e.spawnArgs.GetInt("rp_escort") ? EscortAtRest(e) : !static_cast<idAI&>(e).GetEnemy()) && !e.spawnArgs.GetBool("rp_wait_for_gate") &&
        !gameLocal.inCinematic && !gameLocal.GetCamera();
}
static idAI *OfferTarget(idPlayer &p) {
    trace_t tr;
    const idVec3 src=p.GetEyePosition();
    gameLocal.clip.TracePoint(tr,src,src+p.viewAngles.ToForward()*94,MASK_SHOT_BOUNDINGBOX,&p);
    if(tr.fraction>=1 || tr.c.entityNum<0 || tr.c.entityNum>=ENTITYNUM_WORLD)return NULL;
    idEntity *e=gameLocal.entities[tr.c.entityNum];
    if(e && e->IsType(idAFAttachment::Type))e=static_cast<idAFAttachment*>(e)->GetBody();
    if(!e || !Available(*e) || e->spawnArgs.GetBool("rp_has_drink") || e->spawnArgs.GetBool("rp_bench") ||
       e->GetPhysics()->GetLinearVelocity().LengthSqr()>Square(26.f))return NULL;
    if(tr.fraction*94>76 && !e->spawnArgs.GetInt("rp_escort"))return NULL;
    idAI &npc=static_cast<idAI&>(*e);
    const idVec3 toPlayer=src-npc.GetEyePosition();
    if((!npc.spawnArgs.GetInt("rp_escort") && toPlayer*npc.GetRenderEntity()->axis[0]<-.28f*toPlayer.Length()) || !npc.GetAnimator() ||
       npc.GetAnimator()->GetJointHandle("Lhand")==INVALID_JOINT)return NULL;
    trace_t line;
    if(gameLocal.clip.TracePoint(line,src,tr.endpos,MASK_SHOT_RENDERMODEL,&p) && line.c.entityNum!=e->entityNumber &&
       line.c.entityNum!=tr.c.entityNum && line.fraction<.99f)return NULL;
    return &npc;
}
// Stay out of scripted exchanges. Gestures have a separate cooldown from voice.
static void Speak(idPlayer &p,idAI &a,int code) {
    const int now=gameLocal.time;
    if(now<p.spawnArgs.GetInt("rp_voice_after") || now<p.spawnArgs.GetInt("rp_radio_end") ||
       now<p.spawnArgs.GetInt("rp_pda_voice_end") || now<a.spawnArgs.GetInt("rp_reply_end") ||
       (a.GetSoundEmitter() && a.GetSoundEmitter()->CurrentlyPlaying()))return;
    const char *line=code==Challenge?"enpro_watch_yourself":code==HandsUp || code==Shy ||
        code==Flinch?"enpro_what_the_hell":code==Protest?"enpro_quiet":NULL;
    if(!line)return;
    const auto *shader=declManager->FindSound(line,false);
    int ms=0;
    if(shader && a.StartSoundShader(shader,SND_CHANNEL_VOICE,0,false,&ms)) {
        p.spawnArgs.SetInt("rp_voice_after",now+ms+1850);
        a.spawnArgs.SetInt("rp_reply_end",now+ms);
        if(g_debugDamage.GetBool())gameLocal.Printf("Social line %s %s\n",a.GetName(),line);
    }
}
static void Gesture(idPlayer &p,idAI &a,int code) {
    const int now=gameLocal.time;
    auto &s=a.spawnArgs;
    if(!Available(a) || now<s.GetInt("rp_react_lock") || p.health<=0 || p.objectiveSystemOpen)return;
    if(code==Accept && s.GetBool("rp_has_drink"))return;
    if(code==ReturnSalute && !Guard(a))return;
    const bool calm=code==Accept || code==ReturnSalute;
    if(!calm && now<s.GetInt("rp_notice_after"))return;
    const int length=code==Accept?2600:code==HandsUp?3080:code==ReturnSalute?1550:1740;
    s.SetInt("rp_react",code);s.SetInt("rp_react_time",now);s.SetInt("rp_react_lock",now+length);
    s.SetInt("rp_notice_after",now+length+(calm?500:3520));
    s.SetBool("rp_sitting_npc",Has(a.GetEntityDefName(),"chair") || s.GetBool("rp_bench") || Has(a.GetEntityDefName(),"pda"));
    s.SetBool("rp_armed_npc",Guard(a));
    const float yaw=idMath::AngleNormalize180((p.GetEyePosition()-a.GetEyePosition()).ToYaw()-a.GetRenderEntity()->axis[0].ToYaw());
    s.SetFloat("rp_react_yaw",idMath::ClampFloat(-50,50,yaw));
    if(!calm)Speak(p,a,code);
    if(g_debugDamage.GetBool())gameLocal.Printf("Social gesture %s %d\n",a.GetName(),code);
}
static void Disturb(idPlayer &p,const idVec3 &at) {
    if(gameLocal.inCinematic || p.objectiveSystemOpen || p.health<=0)return;
    const int now=gameLocal.time;
    auto &s=p.spawnArgs;
    int count=now<s.GetInt("rp_manners_end")?s.GetInt("rp_manners"):0;
    s.SetInt("rp_manners_end",now+9400);
    s.SetInt("rp_manners",(count+1)%3);
    if(now<s.GetInt("rp_crowd_next"))return;
    idEntity *nearby[32];idAI *witness=NULL;
    const int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(at).Expand(315),CONTENTS_BODY,nearby,32);
    float best=Square(315.f);
    for(int i=0;i<n;++i) {
        idEntity *e=nearby[i];
        if(!Available(*e) || now<e->spawnArgs.GetInt("rp_notice_after"))continue;
        idAI *a=static_cast<idAI*>(e);
        const idVec3 eye=a->GetEyePosition();
        const float d=(eye-at).LengthSqr();
        trace_t tr;
        if(d>best || (gameLocal.clip.TracePoint(tr,p.GetEyePosition(),eye,MASK_SOLID,&p) && tr.c.entityNum!=e->entityNumber))continue;
        best=d;witness=a;
    }
    if(witness) {
        witness->NoticeMarine(p,count>=2?Protest:Flinch);
        s.SetInt("rp_crowd_next",now+2200);
    }
}
static void BloodyClothes(idPlayer &p) {
    if(p.spawnArgs.GetInt("reprisal_hand_stains")<2 ||
        gameLocal.time<p.spawnArgs.GetInt("rp_blood_check") || p.objectiveSystemOpen)return;
    p.spawnArgs.SetInt("rp_blood_check",gameLocal.time+846);
    idEntity *nearby[24];
    const idVec3 org=p.GetEyePosition();
    const int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(org).Expand(163),CONTENTS_BODY,nearby,24);
    for(int i=0;i<n;i++) {
        idEntity &e=*nearby[i];
        if(!Available(e) || e.spawnArgs.GetBool("rp_saw_blood") || gameLocal.time<e.spawnArgs.GetInt("rp_notice_after"))continue;
        idAI &a=static_cast<idAI&>(e);
        const idVec3 diff=org-a.GetEyePosition();
        if(diff.LengthSqr()>Square(154.f) || diff*e.GetRenderEntity()->axis[0]<.23f*diff.Length())continue;
        trace_t tr;
        if(gameLocal.clip.TracePoint(tr,org,a.GetEyePosition(),MASK_SOLID,&p) && tr.c.entityNum!=e.entityNumber)continue;
        a.NoticeMarine(p,Shy);
        if(e.spawnArgs.GetInt("rp_react_time")==gameLocal.time)e.spawnArgs.SetBool("rp_saw_blood",true);
        break;
    }
}
static void FlushNoise(idPlayer &p,const idVec3 &at) {
    // Limit this to one unengaged, already awake walker. The normal hearing
    // script still owns target selection. Do not fire a map trigger or spawn.
    if(!Haunted() && !(Has(gameLocal.GetMapName(),"mc_underground") && !gameLocal.world->spawnArgs.GetBool("no_Weapons")))return;
    idEntity *nearby[64],*candidate=NULL;
    const int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(at).Expand(576),CONTENTS_BODY,nearby,64);
    float best=Square(576.f);
    for(int i=0;i<n;++i) {
        idEntity *e=nearby[i];
        if(!e->IsType(idAI::Type) || e->IsHidden() || e->health<=0 || e->cinematic ||
           idStr::Icmpn(e->GetEntityDefName(),"monster_zombie_",15) || Has(e->GetEntityDefName(),"zsec") ||
           Has(e->GetEntityDefName(),"commando") || e->GetBindMaster() || static_cast<idAI*>(e)->GetEnemy() ||
           e->spawnArgs.GetBool("rp_wait_for_gate") || e->spawnArgs.GetBool("triggered") ||
           e->spawnArgs.GetBool("ambush") || e->spawnArgs.GetBool("sleep") || e->spawnArgs.GetBool("hide") ||
           e->spawnArgs.GetBool("never_target") || !gameLocal.InPlayerPVS(e))continue;
        const float d=(e->GetPhysics()->GetOrigin()-at).LengthSqr();
        if(d<best){best=d;candidate=e;}
    }
    if(candidate) {
        candidate->spawnArgs.SetInt("rp_flush_listen",gameLocal.time+1270);
        if(g_debugDamage.GetBool())gameLocal.Printf("Flush nearby %s\n",candidate->GetName());
    }
}
static const char *Prop(const char *key){return va("models/reprisal/station/%s.ase",key);}
static void Pantry() {
    if(gameLocal.isMultiplayer || !gameLocal.world)return;
    const bool kitchen=City() || Has(gameLocal.GetMapName(),"/mars_city2.");
    for(const char *m:{"dent1","dent2"})renderModelManager->FindModel(Prop(m));
    if(!kitchen)return;
    for(const char *m:{"brewer","oven","oven_hatch","heat","mocha","mocha2","mocha1","mocha0","pour","idbar","bite","tab","counter0","counter1","counter2","counter3"})renderModelManager->FindModel(Prop(m));
    for(const char *s:{"brew","heat","ready","snap","unwrap","crumple"})declManager->FindSound(va("rp_site_%s",s),false);
    auto &s=gameLocal.world->spawnArgs;
    if(s.GetBool("rp_kitchen") || !Room(14))return;
    s.SetBool("rp_kitchen",true);
    // Keep the PDA, loose cups and the cook's scripted workspace clear.
    for(const bool java:{true,false}) {
        idVec3 org=java?idVec3(-2988,-1355,176):idVec3(-2850,-1204,176);
        trace_t tr;
        if(!gameLocal.clip.TracePoint(tr,org+up*2,org-up*4,MASK_SOLID,NULL) || tr.c.normal.z<.96f)continue;
        org=tr.endpos+up*.07f;
        const idBounds b=java?idBounds(idVec3(-7,-8,0),idVec3(7,7,19)):idBounds(idVec3(-12,-9,0),idVec3(12,9,15));
        if(gameLocal.clip.TraceBounds(tr,org+up*.42f,org+up*.85f,b,MASK_SHOT_BOUNDINGBOX,NULL))continue;
        auto *e=Model(Prop(java?"brewer":"oven"),org,mat3_identity,0,java?Brewer:Oven);
        if(!e)continue;
        if(!java) {
            const idVec3 hinge=org+idVec3(-12,-8.84f,7.83f);
            auto *h=Model(Prop("oven_hatch"),hinge,mat3_identity,0,Hatch);
            if(!h){e->PostEventMS(&EV_Remove,0);continue;}
            e->spawnArgs.SetInt("rp_hatch",gameLocal.GetSpawnId(h));
            h->spawnArgs.SetInt("rp_oven",gameLocal.GetSpawnId(e));
            if(auto *digit=Model(Prop("counter0"),org,mat3_identity))
                e->spawnArgs.SetInt("rp_digit",gameLocal.GetSpawnId(digit));
        }
        if(g_debugDamage.GetBool())gameLocal.Printf("Pantry %s at %s\n",java?"brewer":"oven",org.ToString(1));
    }
}
static void Microwave(idEntity &e,bool manual) {
    auto &s=e.spawnArgs;
    const int now=gameLocal.time;
    if(now<s.GetInt("rp_oven_busy"))return;
    const bool close=s.GetBool("rp_door_open");
    if(!manual && !close)return;
    s.SetBool("rp_door_open",!close);
    s.SetBool("rp_cook",close && manual);
    s.SetInt("rp_oven_start",now);
    s.SetInt("rp_oven_busy",now+(close && manual?4130:760));
    Sound(e,close?"rp_site_switch":"rp_site_drawer");
    Later(e,12,MoveHatch);
    if(!close)Later(e,9500,CloseHatch,idVec3(float(now),0,0));
    if(g_debugDamage.GetBool())gameLocal.Printf("Pantry hatch open %d heat %d\n",!close,close && manual);
}
// Baked indicators stay readable at rest. Only the working appliance casts
// light, with a small unshadowed volume confined to the tray or oven grille.
static void TaskLight(idEntity &e,bool brewer) {
    if(g_skipFX.GetBool() || !Room(2))return;
    idDict a;
    a.SetVector("origin",brewer?Local(e,-1.6f,-6.8f,9.3f):Local(e,-3.2f,-11.2f,8));
    a.SetVector("light_radius",brewer?idVec3(10,11,10):idVec3(18,16,12));
    a.SetVector("_color",brewer?idVec3(.79f,.39f,.095f):idVec3(.86f,.22f,.035f));
    a.SetBool("noshadows",true);a.SetBool("nospecular",true);
    if(auto *l=gameLocal.SpawnEntityType(idLight::Type,&a))l->PostEventMS(&EV_Remove,brewer?2800:3000);
}
static void SetDial(idEntity &e,int n) {
    static const char *digits[]={"counter0","counter1","counter2","counter3"};
    if(auto *digit=Ref(e.spawnArgs,"rp_digit")){
        digit->SetModel(Prop(digits[idMath::ClampInt(0,3,n)]));
        digit->UpdateVisuals();
    }
}
static void Brew(idEntity &e) {
    auto &s=e.spawnArgs;
    if(Ref(s,"rp_cup") || !Room(4))return;
    const idVec3 at=Local(e,-1.6f,-5.27f,4.59f);
    idEntity *cup=Model(Prop("mocha"),at,mat3_identity,0,Coffee);
    if(!cup)return;
    s.SetInt("rp_fixture_ready",gameLocal.time+2260);
    s.SetInt("rp_cup",gameLocal.GetSpawnId(cup));
    cup->spawnArgs.SetInt("rp_fixture_ready",gameLocal.time+2010);
    TaskLight(e,true);
    Sound(e,"rp_site_brew");
    Later(e,342,Pour);
    Later(e,1910,CoffeeReady);
}
static idEntity *Package(const idVec3 &org,const idVec3 &v,const idMat3 &rot,bool snack) {
    if(!Room(3))return NULL;
    auto &s=gameLocal.world->spawnArgs;
    int slot=0;
    for(;slot<8 && Ref(s,va("rp_wrap%d",slot));slot++){}
    if(slot==8)return NULL;
    idDict a;
    a.SetVector("origin",org);a.SetMatrix("rotation",rot);
    a.Set("model",Prop(snack?"idbar":"dent2"));
    a.SetBool("rp_morsel",snack);a.SetBool("rp_empty_tin",!snack);
    if(snack)a.SetInt("rp_amenity",Snack);
    a.SetBool("nonsolid",true);a.SetBool("nodrop",true);a.SetBool("noshadows",true);
    a.SetFloat("mass",snack?.35f:.23f);a.SetFloat("friction",.36f);
    a.SetFloat("bouncyness",snack?.14f:.29f);
    a.Set("snd_bounce",snack?"paper_impact":"tincan");
    auto *item=gameLocal.SpawnEntityType(idMoveable::Type,&a);
    if(!item)return NULL;
    auto *ph=item->GetPhysics();
    if(!snack) {
        ph->SetClipMask(ph->GetClipMask()|CONTENTS_BODY);
        ph->GetClipModel()->SetOwner(gameLocal.GetLocalPlayer());
    }
    ph->SetLinearVelocity(v);
    ph->SetAngularVelocity(snack?idVec3(-4.2f,.7f,1.3f):idVec3(4,17,-6));
    s.SetInt(va("rp_wrap%d",slot),gameLocal.GetSpawnId(item));
    item->PostEventMS(&EV_Remove,snack?45000:11600);
    if(g_debugDamage.GetBool())gameLocal.Printf("Package %s %s speed %s\n",snack?"RIP & TEAR HERE":"tin",org.ToString(1),v.ToString(1));
    return item;
}
static void VendSnack(idEntity &e, int attempt) {
    if(e.IsHidden() || !e.GetRenderEntity() || Identify(e,NULL)!=VendingFood)return;
    const auto &m=*e.GetRenderEntity();
    const idVec3 f=-m.axis[1], across=m.axis[0];
    const idMat3 rot=idAngles(88,5,0).ToMat3()*m.axis;
    const idVec3 tray=Local(e,0,-31.6f,12.7f);
    idPlayer *player=gameLocal.GetLocalPlayer();
    const idVec3 delta=player ? player->GetPhysics()->GetOrigin()-tray : vec3_origin;
    const float side=across*delta>0 ? -1.f : 1.f;
    const bool atTray=player && idMath::Fabs(across*delta)<21 && f*delta<37 && f*delta>=0;
    idBounds shape;
    shape.FromTransformedBounds(idBounds(idVec3(-.84f,-1.22f,-3.39f),idVec3(.84f,1.22f,3.39f)),
                                vec3_origin,rot);
    shape.ExpandSelf(.18f);
    // A marine standing at the keypad can cover the entire tray. Prefer
    // a clear lane. Only a light, non-solid wrapper may pass the user's
    // legs, and only if the real tray, other actors and clutter are clear.
    const int mask=MASK_SOLID|CONTENTS_BODY|CONTENTS_CORPSE|CONTENTS_MOVEABLECLIP;
    const float lanes[]={0,5,-5,9,-9};
    const int count=sizeof(lanes)/sizeof(*lanes);
    for(int pass=0; pass<(player?2:1); ++pass) {
        for(int i=0;i<count;++i) {
            const float lane=side*lanes[(i+(atTray?3:0))%count];
            const idVec3 port=tray+across*lane;
            const float drift=atTray ? (lane<0?-1.f:lane>0?1.f:side)*68.f : 0.f;
            const idVec3 velocity=f*67.f+up*18.f+across*drift;
            trace_t tr;
            if(gameLocal.clip.TraceBounds(tr,port,port+velocity*.075f,shape,mask,pass?player:NULL))continue;
            if(auto *item=Package(port,velocity,rot,true)){
                Sound(*item,"rp_site_snap");
                return;
            }
            // At the prop limit, keep the same small pool of wrappers.
            if(g_debugDamage.GetBool())gameLocal.Printf("Snack dispenser at capacity\n");
            return;
        }
    }
    // A previously dispensed bar may be crossing the opening.
    if(attempt<3)Later(e,116,DropSnack,idVec3(attempt+1,0,0));
    else if(g_debugDamage.GetBool())gameLocal.Printf("Snack tray obstructed on %s\n",e.GetName());
}
// Keep the empty harmless. An aimed shot compensates for gravity at short
// range. The rigid body, not the aim ray, determines what was actually hit.
static void PitchCan(idPlayer &p) {
    // When seated the collision hull stays in the aisle. Throw from
    // the actual first-person view on the chair or the bench instead.
    const auto *seatView=p.spawnArgs.FindKey("rp_sit_id") && !pm_thirdPerson.GetBool() ? p.GetRenderView() : NULL;
    const idVec3 eye=seatView ? seatView->vieworg : p.GetEyePosition();
    const auto axis=seatView ? seatView->viewaxis : p.viewAngles.ToMat3();
    idVec3 start=eye+idVec3(18,3,-2)*axis;
    trace_t tr;
    if(gameLocal.clip.TraceBounds(tr,eye,start,idBounds(vec3_origin).Expand(1.7f),MASK_SHOT_BOUNDINGBOX,&p))start=tr.endpos;
    if((start-eye).LengthSqr()<Square(5.f))return;
    const idVec3 f=axis[0];
    idVec3 v=f*386.f+up*98.f;
    if(gameLocal.clip.TracePoint(tr,eye,eye+f*238.f,MASK_SHOT_BOUNDINGBOX|CONTENTS_CORPSE,&p) && tr.c.entityNum<ENTITYNUM_WORLD) {
        idEntity *e=gameLocal.entities[tr.c.entityNum];
        if(e && e->IsType(idAFAttachment::Type))e=static_cast<idAFAttachment*>(e)->GetBody();
        if(e && (Available(*e) || Is(e->GetEntityDefName(),"moveable_trashcan01"))) {
            const bool bin=!e->IsType(idActor::Type);
            idVec3 dest=tr.endpos;
            if(bin) {
                auto bounds=e->GetPhysics()->GetAbsBounds();
                dest=bounds.GetCenter();dest.z=bounds[1].z-2;
            }
            const float dt=idMath::ClampFloat(.10f,.61f,(dest-start).Length()/372.f);
            v=(dest-start)/dt-gameLocal.GetGravity()*(dt*.5f);
        }
    }
    Package(start,v,axis,false);
}
void TinContact(idEntity &can,const contactInfo_t &hit) {
    if(hit.entityNum<0 || hit.entityNum>=ENTITYNUM_WORLD || can.spawnArgs.GetBool("rp_landed"))return;
    auto *e=gameLocal.entities[hit.entityNum];
    if(e && e->IsType(idAFAttachment::Type))e=static_cast<idAFAttachment*>(e)->GetBody();
    if(!e)return;
    const bool bin=Is(e->GetEntityDefName(),"moveable_trashcan01") &&
        hit.point.z>=e->GetPhysics()->GetAbsBounds()[1].z-5.f && e->GetPhysics()->GetAxis()[2].z>.7f;
    if(!bin && !Available(*e))return;
    can.spawnArgs.SetBool("rp_landed",true);
    Later(*e,1,bin?Basket:TinHit);
    if(bin)can.PostEventMS(&EV_Remove,1);
    if(g_debugDamage.GetBool())gameLocal.Printf("Tin hit %s bin=%d\n",e->GetName(),bin);
}
static void Food(idPlayer &p,idEntity &e,bool snack){
    if(e.IsHidden() || e.spawnArgs.GetBool("rp_spent"))return;
    e.spawnArgs.SetBool("rp_spent",true);
    e.Hide();e.GetPhysics()->SetContents(0);e.PostEventMS(&EV_Remove,0);
    p.spawnArgs.SetInt("rp_refresh",snack?Chocolate:Java);
    p.spawnArgs.SetInt("rp_drink_stage",1);
    if(snack)p.inventory.AddPickupName("RIP & TEAR HERE","");
    else p.spawnArgs.SetInt("rp_coffee_left",3);
    Sound(p,"rp_site_switch");
}
static void TakeCan(idPlayer &p,idAI &a) {
    auto &s=p.spawnArgs;
    const idVec3 ray=a.GetEyePosition()-p.GetEyePosition();
    if(!Available(a) || a.spawnArgs.GetInt("rp_react")!=Accept || a.spawnArgs.GetBool("rp_has_drink") ||
       ray.LengthSqr()>Square(92.f) || ray*p.viewAngles.ToForward()<.46f*ray.Length())return;
    trace_t tr;
    if(gameLocal.clip.TracePoint(tr,p.GetEyePosition(),a.GetEyePosition(),MASK_SOLID,&p) && tr.c.entityNum!=a.entityNumber)return;
    auto *rig=a.GetAnimator();
    if(!rig)return;
    const auto hand=rig->GetJointHandle("Lhand");
    idVec3 org;idMat3 xyz;
    if(hand==INVALID_JOINT || !a.GetJointWorldTransform(hand,gameLocal.time,org,xyz))return;
    // The static physics origin of a bound prop is in joint space,
    // even when we leave its world orientation upright.
    const auto index=rig->GetJointHandle("Lindex1");
    const auto fingers=rig->GetJointHandle("Lfings1");
    idVec3 i,f;idMat3 ignored;
    idVec3 grip(2.6f,-2.4f,0);
    if(index!=INVALID_JOINT && fingers!=INVALID_JOINT &&
       a.GetJointWorldTransform(index,gameLocal.time,i,ignored) && a.GetJointWorldTransform(fingers,gameLocal.time,f,ignored)){
        grip=(.5f*(i+f)-org)*a.GetRenderEntity()->axis.Transpose();
        grip+=idVec3(-.84f,-1.02f,.31f);
    }
    const int gift=s.GetInt("rp_gift");
    const char *item=gift==Chocolate?"idbar":gift==Java?"mocha":"drink";
    if(auto *prop=Model(Prop(item),org,mat3_identity,1510)){
        prop->BindToJoint(&a,hand,false);
        prop->SetOrigin(grip*a.GetRenderEntity()->axis*xyz.Transpose());
        prop->SetAxis(mat3_identity);
        if(!a.spawnArgs.GetInt("rp_escort"))a.spawnArgs.SetBool("rp_has_drink",true);
        else {
            if(gift==Chocolate && a.health<100)a.health++;
            if(gift==Java)a.spawnArgs.SetInt("rp_java_until",gameLocal.time+30000);
            SquadUI::Hint(p,va("%s   /   %s",SquadUI::Label(a.spawnArgs.GetInt("rp_escort")),
                gift==Chocolate?"SNACK ACCEPTED":gift==Java?"COFFEE ACCEPTED":"SODA ACCEPTED"));
        }
        Sound(a,gift==Chocolate?"rp_site_unwrap":gift==Java?"rp_site_swallow":"rp_site_can");
        s.SetInt("rp_drink_stage",6);
        if(g_debugDamage.GetBool())gameLocal.Printf("Can handed to %s\n",a.GetName());
    }
}
static void GalleyEvent(idEntity &e,int mode,const idVec3 &at,idPlayer *p) {
    if(e.IsHidden())return;
    auto &s=e.spawnArgs;
    switch(mode) {
        case Pour:
            if(Ref(s,"rp_cup"))Model(Prop("pour"),Local(e,-1.6f,-5.27f,8.35f),mat3_identity,1390);
            break;
        case CoffeeReady:
            Sound(e,"rp_site_beep");
            Fx("mist",Local(e,-1.6f,-5.27f,6.6f),up,1980);
            break;
        case MoveHatch:{
            auto *door=Ref(s,"rp_hatch");if(!door)return;
            const int ms=gameLocal.time-s.GetInt("rp_oven_start");
            const float t=Ease(ms/620.f);
            const float latch=Ease((ms-374)/133.f)*(1-Ease((ms-507)/113.f));
            door->SetAxis(idAngles(0,-95.f*(s.GetBool("rp_door_open")?t:1-t)-2.4f*latch,0).ToMat3());
            if(ms<620){Later(e,16,MoveHatch);return;}
            if(!s.GetBool("rp_cook"))return;
            Model(Prop("heat"),e.GetPhysics()->GetOrigin(),mat3_identity,3000);
            TaskLight(e,false);
            SetDial(e,3);
            Later(e,1000,TickDial,idVec3(2,0,0));
            Later(e,2000,TickDial,idVec3(1,0,0));
            Sound(e,"rp_site_heat");
            Later(e,3000,Ding);
            break;
        }
        case CloseHatch:
            if(int(at.x)==s.GetInt("rp_oven_start"))Microwave(e,false);
            break;
        case TickDial: SetDial(e,int(at.x));break;
        case Ding: SetDial(e,0);Sound(e,"rp_site_ready");break;
        case DropSnack: VendSnack(e,int(at.x));break;
        case Basket: Sound(e,"rp_site_can");break;
        case TinHit: if(p && Available(e))static_cast<idAI&>(e).NoticeMarine(*p,Flinch);break;
        case Grumble: if(p)Disturb(*p,at);break;
    }
}
