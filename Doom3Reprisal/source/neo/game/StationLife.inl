static idMat3 OffhandBoneRotation( idVec3 from, idVec3 to );
// Ambient interactions. All enduring state is on the affected entity. Short
// animations use the stock event queue, which is already saved by Doom 3.
namespace Station {
enum Kind {
    None, Sink, DamagedSink, LabSink, Soap, Dryer, Toilet, Urinal, Vend, Can, Cup, Paper,
    Chair, DeskLamp, Screen, Drawers, Scope, Sample, Projection, LegacyShower, LegacySwitch,
    Sprinkler, Extinguisher, Cylinder, Fan, Bulb, Wipe, Window, Salute, Chamber, Cabinet, Tank, DryPalms,
    VendingFood, Snack, Brewer, Coffee, Oven, Hatch, Lean, Stretch, Punch, Towel
};
enum Operation { MoveDrawer=100, CloseDrawer, PowerSpike, RestoreBlack, TurnHelix, Flood,
    Spurt, Thrust, Brake, DropCan, Quench, Rattle, Wake, Unveil, LightOff, Shiver, Swallow, Sway, AnswerKnock, BootCan, MachineWitness,
    Pour, CoffeeReady, MoveHatch, CloseHatch, Ding, DropSnack, Basket, TinHit, Grumble, TickDial, RinseBowl, TipMachine, SpillStock, TubePulse };
static const idVec3 up(0,0,1);
static bool Has(const char *text,const char *pattern) {return idStr::FindText(text,pattern,false)>=0;}
static bool Is(const char *a,const char *b) {return !idStr::Icmp(a,b);}
static bool City() {return Has(gameLocal.GetMapName(),"/mars_city1.");}
static bool Haunted() {
    const char *map=gameLocal.GetMapName();
    return !City() && !Has(map,"mc_underground") && !Has(map,"test") && !Has(map,"range");
}
static bool Room(int extra=0) {
    const int need=48+extra;
    if(gameLocal.num_entities+need<ENTITYNUM_MAX_NORMAL)return true;
    // Near the engine limit the first gap alone says nothing about space.
    int spare=0;
    for(int i=gameLocal.firstFreeIndex;i<ENTITYNUM_MAX_NORMAL;++i)
        if(!gameLocal.entities[i] && ++spare>=need)return true;
    return false;
}
static idEntity *Ref(const idDict &s,const char *key) {
    idEntityPtr<idEntity> ref;
    if(!ref.SetSpawnId(s.GetInt(key)))return NULL;
    return ref.GetEntity();
}
static void Later(idEntity &e,int ms,int mode,idVec3 p=vec3_origin,idVec3 n=vec3_origin) {
    e.PostEventMS(&EV_StationPulse,ms,mode,p,n);
}
static void Sound(idEntity &e,const char *name) {
    const idSoundShader *snd=declManager->FindSound(name,false);
    int milliseconds=0;
    if(snd && CoopScenery::Sound(e,snd,SND_CHANNEL_ANY,&milliseconds) && g_debugDamage.GetBool())
        gameLocal.Printf("Station sound %s %d ms at %d\n",name,milliseconds,gameLocal.time);
}
// Coop clients only mirror the scenery which their server runs.
static bool Off(){return gameLocal.isMultiplayer && !CoopScenery::Host();}
static idEntity *Make(const idTypeInfo &type,idDict *args) {
    args->SetBool("networkSync",false);
    idEntity *e=gameLocal.SpawnEntityType(type,args);
    CoopScenery::Track(e);
    return e;
}
static idPlayer *Near(const idVec3 &at) {
    if(!gameLocal.isMultiplayer)return gameLocal.GetLocalPlayer();
    idPlayer *best=NULL;float range=idMath::INFINITY;
    for(int i=0;i<gameLocal.numClients;i++) {
        idPlayer *p=gameLocal.GetClientByNum(i);
        if(!p || p->spectating || p->health<=0)continue;
        const float d=(p->GetPhysics()->GetOrigin()-at).LengthSqr();
        if(d<range){range=d;best=p;}
    }
    return best;
}
static idVec3 Local(idEntity &e,float x,float y,float z) {
    const auto &m=*e.GetRenderEntity();
    return m.origin+idVec3(x,y,z)*m.axis;
}
static bool Wired(idEntity &e) {
    return e.GetBindMaster() || e.targets.Num() || e.spawnArgs.MatchPrefix("target") ||
        e.spawnArgs.MatchPrefix("call") || e.spawnArgs.GetBool("cinematic");
}
static bool Passive(idEntity &e) {
    const char *gui=e.spawnArgs.GetString("gui");
    if(*gui && idStr::Icmpn(gui,"guis/screens/",13))return false;
    for(const auto ui:e.GetRenderEntity()->gui)if(ui && ui->IsInteractive() && !e.spawnArgs.GetBool("gui_noninteractive"))return false;
    return !Wired(e) && !e.fl.takedamage && !e.spawnArgs.FindKey("gui_parm1");
}
static bool Friendly(idEntity &e) {
    const char *def=e.GetEntityDefName();
    return e.IsType(idAI::Type) && e.health>0 && !e.IsHidden() && !Has(def,"zombie") &&
        (e.spawnArgs.GetBool("reprisal_ally") || e.spawnArgs.GetBool("rp_escort") ||
        Has(def,"marscity_civilian") || Has(def,"reprisal_bioscan_marine") || Has(def,"reprisal_monorail_marine") ||
        Has(def,"char_security") || Has(def,"marine_helmet") || Has(def,"char_marine") ||
        Has(def,"labcoat") || Has(def,"marscity_security") || Has(def,"char_suit") || Has(def,"security_helmet"));
}
static Kind Identify(idEntity &e,const idMaterial *surface) {
    const char *mat=surface?surface->GetName():"";
    if(Is(mat,"textures/washroom/mirror"))return Wipe;
    if(&e==gameLocal.world)return (surface && (surface->GetSurfaceType()==SURFTYPE_GLASS || Has(mat,"glass")))?Window:None;
    if(e.IsHidden())return None;
    const idDict &s=e.spawnArgs;
    if(s.FindKey("rp_amenity")){
        const int amenity=s.GetInt("rp_amenity");
        return amenity==LegacyShower || amenity==LegacySwitch ? None:Kind(amenity);
    }
    if(e.IsType(idActor::Type))return Friendly(e)?Salute:None;
    if(e.IsType(idRotater::Type) && Has(mat,"/fan") && !Wired(e) && !s.GetBool("damage"))return Fan;
    const char *def=e.GetEntityDefName();
    if(e.IsType(idMoveable::Type)) {
        if(Is(def,"moveable_desklamp"))return DeskLamp;
        if(Wired(e))return None;
        if(Is(def,"moveable_cokecan"))return Can;
        if(Is(def,"moveable_foamcup") || Is(def,"moveable_paperwad"))return Cup;
        if(Is(def,"moveable_fireext"))return Extinguisher;
        if(Is(def,"moveable_cannister") || Is(def,"moveable_spigotcan"))return Cylinder;
        if(Is(def,"moveable_chair2") || Is(def,"moveable_chair5") || Is(def,"moveable_kitchenchair"))return Chair;
        if(Is(def,"moveable_microscope"))return Scope;
        if(Has(def,"moveable_plasticjar") || Is(def,"moveable_bottle1"))return Sample;
        if(Has(def,"laptop") || Is(def,"moveable_monitorflip"))return Passive(e)?Screen:None;
        return None;
    }
    const char *m=s.GetString("model");
    if(e.IsType(idStaticEntity::Type)) {
        if(Has(m,"/chairs/modchair/modseat.") || Has(m,"/chairs/modchair/modcorner.") ||
           Has(m,"/base/chairs/chair1.") || Has(m,"/base/chairs/chair2."))return Chair;
        // Two specific set pieces. An add-on with other props or scripts wins.
        if(Is(e.GetName(),"tim_func_static_2217") && Has(m,"/lab/newfridge/") &&
            Has(gameLocal.GetMapName(),"/mars_city2.") && !Wired(e) &&
            (e.GetPhysics()->GetOrigin()-idVec3(-2912,-1220,128)).LengthSqr()<1)return Cabinet;
        if(Is(e.GetName(),"func_static_9637") && Has(gameLocal.GetMapName(),"/delta2b.") &&
            surface && Has(mat,"glass") && !Wired(e))return Tank;
        if(Has(m,"/washroom/")) {
            if(Has(m,"tippy_bsink"))return DamagedSink;
            if(Has(m,"bsink."))return Sink;
            if(Has(m,"soap."))return Soap;
            if(Has(m,"dryer."))return Dryer;
            if(Has(m,"toilet."))return Toilet;
            if(Has(m,"urinal"))return Urinal;
        }
        if(Has(m,"/sink2/"))return LabSink;
        if(Has(m,"/sodamachine.") && !Wired(e))return Vend;
        if(Has(m,"/snackmachine.") && !Wired(e))return VendingFood;
        if(Has(m,"/lamps/desklamp"))return DeskLamp;
        if(Has(m,"/filecabinet1/") && !Wired(e))return Drawers;
        if(Has(m,"/misc/fireext.") && !Wired(e))return Extinguisher;
        if(Has(m,"/filler/paper") && !Wired(e))return Paper;
        if(Has(m,"/lab/plasticjar") && !Wired(e))return Sample;
        if(Has(m,"/lab/electromic/"))return Scope;
        if((Has(m,"/mcity/deskcomp/") || Has(m,"/monitors/") || Has(m,"/flatmonitor/") ||
             Has(m,"/cpu/boxmonitor") || Has(m,"/filler/monitor") || Has(m,"/filler/laptop") ||
             s.GetBool("reprisal_lab_monitor")) && Passive(e))return Screen;
        if((Has(m,"/lights/doublegood/") || Has(m,"/lights/cagelight/") || Has(m,"/misc/emerlight.") ||
            Has(m,"/swinglight_long_wbulbs_bulb.") || s.GetBool("reprisal_lab_lamp")) && !Wired(e) && !e.fl.takedamage)return Bulb;
        if(Has(m,"/lab/infusion/") && !Wired(e))return Chamber;
    }
    if(surface && (surface->GetSurfaceType()==SURFTYPE_GLASS || Has(mat,"glass")))return Window;
    return None;
}

static idEntity *Model(const char *model,const idVec3 &p,const idMat3 &rot,int life=0,Kind kind=None) {
    if(!Room())return NULL;
    idDict a;
    a.Set("model",model); a.SetVector("origin",p); a.SetMatrix("rotation",rot);
    a.SetBool("noshadows",true); a.SetBool("solid",kind!=None);
    if(kind!=None)a.SetInt("rp_amenity",int(kind));
    idEntity *e=Make(idStaticEntity::Type,&a);
    if(e) {
        e->GetPhysics()->SetContents(kind==None?0:CONTENTS_RENDERMODEL);
        if(life)e->PostEventMS(&EV_Remove,life);
    }
    return e;
}
static idEntity *Fx(const char *name,const idVec3 &p,idVec3 dir,int ms) {
    if(!Room() || g_skipFX.GetBool() || !gameLocal.world)return NULL;
    idDict &s=gameLocal.world->spawnArgs;
    const int now=gameLocal.time;
    if(now>=s.GetInt("rp_site_window")) {
        s.SetInt("rp_site_window",now+500);s.SetInt("rp_site_count",0);
    }
    int used=s.GetInt("rp_site_count");
    if(used>=7)return NULL;
    s.SetInt("rp_site_count",used+1);
    if(dir.Normalize()<.01f)dir=up;
    idMat3 rot;
    rot[2]=dir;dir.NormalVectors(rot[0],rot[1]);
    idDict a;
    a.SetVector("origin",p);a.SetMatrix("rotation",rot);
    a.Set("model",va("rp_site_%s.prt",name));a.SetBool("solid",false);a.SetBool("noshadows",true);
    idEntity *e=Make(idFuncEmitter::Type,&a);
    if(e) {
        e->SetShaderParm(SHADERPARM_TIMEOFFSET,-MS2SEC(now));
        e->PostEventMS(&EV_Remove,ms);
    }
    return e;
}
static void Spot(const idVec3 &pos,const char *mat,float size,idEntity *ignore,bool wet=false) {
    trace_t tr;
    if(!gameLocal.clip.TracePoint(tr,pos,pos-up*192,MASK_SOLID,ignore) || tr.c.normal.z<.64f)return;
    const idVec3 at=tr.endpos;
    if(g_decals.GetBool())CoopScenery::Decal(at+up*.7f,-up,3,size,va("reprisal/station/%s",mat),gameLocal.time*.001f);
    if(wet && gameLocal.world) {
        auto &s=gameLocal.world->spawnArgs;
        int n=s.GetInt("rp_spot")%6;
        for(int i=0;i<6;i++)if(s.GetInt(va("rp_wet_t%d",i))>gameLocal.time &&
            (at-s.GetVector(va("rp_wet_p%d",i))).LengthSqr()<100){n=i;break;}
        s.SetVector(va("rp_wet_p%d",n),at);s.SetInt(va("rp_wet_t%d",n),gameLocal.time+11800);
        s.SetFloat(va("rp_wet_r%d",n),size*.44f+6.f);
        s.SetInt("rp_spot",(n+1)%6);s.SetInt("rp_wet_end",gameLocal.time+11800);
    }
}
void OnStep(idPlayer &p) {
    idDict &a=p.spawnArgs;
    const int now=gameLocal.time;
    if(!gameLocal.world || !p.GetPhysics()->HasGroundContacts() || now<a.GetInt("rp_trail_step"))return;
    idDict &s=gameLocal.world->spawnArgs;
    const idVec3 pos=p.GetPhysics()->GetOrigin();
    bool damp=false;
    if(now<s.GetInt("rp_wet_end"))for(int i=0;i<6;i++) {
        if(now>=s.GetInt(va("rp_wet_t%d",i)))continue;
        idVec3 d=pos-s.GetVector(va("rp_wet_p%d",i));
        if(idMath::Fabs(d.z)<13 && d.LengthSqr()<Square(s.GetFloat(va("rp_wet_r%d",i)))){damp=true;break;}
    }
    if(damp) {a.SetInt("rp_damp",now+7400);a.SetInt("rp_steps",7);}
    if(now>=a.GetInt("rp_damp") || a.GetInt("rp_steps")<1 || !g_decals.GetBool())return;
    idVec3 d=pos-a.GetVector("rp_trail_at");
    if(d.LengthSqr()<Square(22.f))return;
    a.SetVector("rp_trail_at",pos);
    a.SetInt("rp_trail_step",now+132);
    const int step=a.GetInt("rp_steps");
    a.SetInt("rp_steps",step-1);
    const bool left=!a.GetBool("rp_wet_left");a.SetBool("rp_wet_left",left);
    d.z=0;
    if(d.Normalize()>100)d=idAngles(0,p.viewAngles.yaw,0).ToForward();
    const idVec3 foot=pos+idVec3(-d.y,d.x,0)*(left?4.f:-4.f);
    trace_t tr;
    if(gameLocal.clip.TracePoint(tr,foot+up*5,foot-up*10,MASK_SOLID,&p) && tr.c.normal.z>.7f) {
        CoopScenery::Decal(tr.endpos+up*.3f,-up,2,13,"reprisal/station/trail",DEG2RAD(d.ToYaw()));
        if(g_debugDamage.GetBool())gameLocal.Printf("Station wet step %d\n",step);
    }
}
static void PanelSkin(idEntity &e,const char *tag) {
    CoopScenery::Watch(&e);
    const idDeclSkin *skin=*tag?declManager->FindSkin(va("skins/reprisal/%s",tag),false):NULL;
    e.SetSkin(skin);e.UpdateVisuals();
}
static idEntity *Loose(const char *def,const idVec3 &p,const idMat3 &r,idVec3 direction,int life) {
    if(!Room())return NULL;
    idDict a;
    a.Set("classname",def);a.SetVector("origin",p);a.SetMatrix("rotation",r);
    a.SetBool("nodrop",true);a.SetBool("noshadows",true);
    idEntity *out=NULL;
    if(!gameLocal.SpawnEntityDef(a,&out) || !out)return NULL;
    out->GetPhysics()->SetLinearVelocity(direction);
    out->GetPhysics()->SetAngularVelocity(idVec3(-1,4,1.3f));
    out->PostEventMS(&EV_Remove,life);
    return out;
}
static void SetWater(idPlayer &p) {
    p.spawnArgs.SetInt("rp_wash_until",gameLocal.time+1750);
    p.spawnArgs.SetInt("rp_damp",gameLocal.time+7400);
    p.spawnArgs.SetInt("rp_steps",7);
}
static void SprayArea(idEntity &source,const idVec3 &point,float radius,bool water) {
    idEntity *actors[24];
    const int count=gameLocal.clip.EntitiesTouchingBounds(idBounds(point).Expand(radius),CONTENTS_BODY,actors,24);
    for(int j=0;j<count;j++) {
        idEntity *e=actors[j];
        if(e->health<=0 || (!e->IsType(idAI::Type) && !e->IsType(idPlayer::Type)))continue;
        const idVec3 mid=e->GetPhysics()->GetAbsBounds().GetCenter();
        if((mid-point).LengthSqr()>Square(radius))continue;
        trace_t tr;
        if(gameLocal.clip.TracePoint(tr,point,mid,MASK_SOLID,&source) && tr.c.entityNum!=e->entityNumber)continue;
        if(e->IsType(idAI::Type))static_cast<idAI*>(e)->QuenchFlames();
        else if(water)SetWater(*static_cast<idPlayer*>(e));
    }
}
// A tap is heard on the far side of the pane, even when both rooms
// belong to the same render area. A sentry, corpse, cinematic double or
// a character in the adjacent office must not answer for the listener.
static bool AtWindow(idEntity &e) {
    if(!e.IsType(idAI::Type) || e.health<=0 || e.IsHidden())return false;
    const char *name=e.GetEntityDefName();
    if(Has(name,"cinematic") || Has(name,"zombie") || Has(name,"sentry") ||
       Has(name,"betruger") || Has(name,"campbell") || Has(name,"swann") || Has(name,"sarge"))return false;
    return Friendly(e) || (Is(e.spawnArgs.GetString("scriptobject"),"character") &&
        e.spawnArgs.GetInt("team")==0);
}
static bool PaneSight(idAI &actor,idEntity &pane,const idVec3 &eye,const idVec3 &point,const idVec3 &normal) {
    trace_t t;
    // Trace FROM the listener. Tracing from the player stopped on the
    // near face of the glass, concealing partitions behind it.
    if(!gameLocal.clip.TracePoint(t,eye,point+3.f*normal,MASK_SOLID,&actor))return true;
    if(t.c.entityNum==pane.entityNumber && &pane!=gameLocal.world)return true;
    const auto *m=t.c.material;
    return m && (m->GetSurfaceType()==SURFTYPE_GLASS || Has(m->GetName(),"glass")) &&
        (t.endpos-point).LengthSqr()<Square(22.f);
}
static void Knock(idPlayer &p,idEntity &pane,const idVec3 &point,idVec3 normal) {
    if(gameLocal.inCinematic || p.objectiveSystemOpen || p.health<=0 || Off())return;
    const int now=gameLocal.time;
    const idVec3 from=p.GetEyePosition();
    if(normal*(from-point)<0)normal=-normal;
    idEntity *nearby[64];
    const int count=gameLocal.clip.EntitiesTouchingBounds(idBounds(point).Expand(448),CONTENTS_BODY,nearby,64);
    idAI *lead=nullptr,*second=nullptr;
    float best=1e8f,next=1e8f;
    const idVec3 aim=p.viewAngles.ToForward();
    for(int i=0;i<count;i++) {
        idEntity &e=*nearby[i];
        if(!AtWindow(e))continue;
        idAI &actor=static_cast<idAI &>(e);
        if(actor.GetEnemy())continue;
        const idVec3 eye=actor.GetEyePosition(),delta=eye-point;
        if(delta*normal>-5.f || delta.LengthSqr()>Square(425.f) || idMath::Fabs(delta.z)>128.f)continue;
        idVec3 ray=eye-from;
        const float distance=ray.Normalize();
        const float dot=ray*aim;
        if(dot<.24f || !PaneSight(actor,pane,eye,point,normal))continue;
        const bool busy=actor.GetSoundEmitter() && actor.GetSoundEmitter()->CurrentlyPlaying();
        const float score=(1.f-dot)*470.f+distance*.38f+(busy?130.f:0.f)+
            (now<e.spawnArgs.GetInt("rp_knock_cooldown")?65.f:0.f);
        if(score<best){second=lead;next=best;lead=&actor;best=score;}
        else if(score<next){second=&actor;next=score;}
    }
    if(!lead)return;
    // One speaker. The colleague glances up a moment later, without
    // competing for a voice channel or advancing a scripted conversation.
    lead->NoticeMarine(p,1);
    if(second && second!=lead && (second->GetEyePosition()-point).LengthSqr()<Square(295.f))
        second->NoticeMarine(p,6);
}
static const char *WindowVoice(idAI &a,bool alt) {
    const char *def=a.GetEntityDefName();
    if(Is(def,"marscity_sec_checkin"))return "marscity_sec_checkin_waisting";
    const char *line=a.spawnArgs.GetString(alt?"snd_talk_secondary2":"snd_talk_secondary");
    if(!*line)line=a.spawnArgs.GetString("snd_talk_secondary");
    if(*line && !Has(line,"default_") && declManager->FindSound(line,false))return line;
    if(Has(def,"labcoat"))return alt?"marscity_sci_monitor_secondary2":"marscity_sci_monitor_secondary1";
    if(Has(def,"sec_") || Has(def,"security") || Has(def,"marine") || Has(def,"soldier"))
        return alt?"marscity_security_guard_admin_secondary2":"marscity_security_guard_admin_secondary1";
    return alt?"marscity_marine3_hq_secondary2":"marscity_marine3_hq_secondary1";
}
static void Social(idPlayer &p,const idVec3 &at,int cause) {
    const int now=gameLocal.time;
    if(gameLocal.inCinematic || p.objectiveSystemOpen || p.health<=0 || now<p.spawnArgs.GetInt("rp_crowd_next"))return;
    idEntity *list[40];
    const int n=gameLocal.clip.EntitiesTouchingBounds(idBounds(at).Expand(385),CONTENTS_BODY,list,40);
    idAI *pick=NULL;
    float best=Square(380.f);
    for(int i=0;i<n;i++) {
        idEntity &e=*list[i];
        if(!Friendly(e) && !(cause==5 && Has(e.GetEntityDefName(),"marscity_civilian") && e.IsType(idAI::Type) && e.health>0 && !e.IsHidden()))continue;
        auto &a=static_cast<idAI&>(e);
        const idVec3 eye=a.GetEyePosition();
        const float d=(eye-at).LengthSqr();
        if(d>best || a.GetEnemy() || (cause==5 && (now<a.spawnArgs.GetInt("rp_notice_after") || now<a.spawnArgs.GetInt("rp_knock_cooldown"))))continue;
        trace_t tr;
        if(gameLocal.clip.TracePoint(tr,at+(p.GetEyePosition()-at)*.063f,eye,MASK_SOLID,&p) &&
           (!tr.c.material || (tr.c.material->GetSurfaceType()!=SURFTYPE_GLASS && !Has(tr.c.material->GetName(),"glass"))))continue;
        best=d;pick=&a;
    }
    if(pick) {pick->NoticeMarine(p,cause);p.spawnArgs.SetInt("rp_crowd_next",now+2100);}
}
#include "StationGalley.inl"
#include "StationViews.inl"
#include "Recreation.inl"
void KnockProp(idEntity &e,const idVec3 &at){Later(e,40,Grumble,at);}
void StrikeScreen(idEntity &e,const contactInfo_t &hit,idPlayer &p) {
    if(Off() || gameLocal.inCinematic || e.spawnArgs.GetBool("reprisal_shorted") ||
       Identify(e,hit.material)!=Screen || !Passive(e))return;
    Hit(e,hit,p.viewAngles.ToForward());
    KnockProp(e,hit.point);
}
} // namespace Station

bool idAI::QuenchFlames() {
    if(health<=0 || IsHidden() || gameLocal.inCinematic || Station::Off())return false;
    const bool bernie=Station::Has(GetEntityDefName(),"bernie");
    if(!spawnArgs.FindKey("reprisal_dragon_until") && (!bernie || spawnArgs.GetBool("rp_quenched")))return false;
    if(spawnArgs.FindKey("reprisal_dragon_until")) {
        spawnArgs.Delete("reprisal_dragon_until");
        UpdateBurnReaction();
    }
    if(bernie) {
        spawnArgs.SetBool("rp_quenched",true);
        for(int i=0;i<particles.Num();i++)particles[i].time=0;
        StopSound(SND_CHANNEL_AMBIENT,CoopScenery::Host());
        spawnArgs.Set("snd_ambient","");
    }
    Station::Sound(*this,"rp_site_hiss");
    Station::Fx("mist",GetPhysics()->GetAbsBounds().GetCenter(),Station::up,2330);
    if(g_debugDamage.GetBool())gameLocal.Printf("Station quenched %s\n",GetName());
    return true;
}
void idAI::NoticeMarine(idPlayer &p,int cause) {
    CoopScenery::Pose(this);
    const int now=gameLocal.time;
    const bool accepting=cause==Station::Accept && Station::EscortAtRest(*this);
    if(health<=0 || IsHidden() || AI_TALK || (GetEnemy() && !accepting) || ((cause==2 || cause==3 || cause==5) && now<spawnArgs.GetInt("rp_notice_after")) ||
       gameLocal.inCinematic || p.objectiveSystemOpen)return;
    const bool escort=spawnArgs.GetBool("reprisal_ally") || spawnArgs.GetInt("rp_escort")!=0;
    const bool scientist=Station::Has(GetEntityDefName(),"labcoat");
    if(cause>=Station::ReturnSalute || cause==2) {
        const int reply=cause==2?(Station::Guard(*this)?Station::Challenge:Station::HandsUp):cause;
        if(now>=spawnArgs.GetInt("rp_react_lock")) {
            Station::Gesture(p,*this,reply);
            if(spawnArgs.GetInt("rp_react_time")==now)Event_LookAtEntity(&p,1.58f);
        }
        return;
    }
    if(cause==1 || cause==6) {
        const bool primary=cause==1;
        const bool repeat=spawnArgs.FindKey("rp_pane_start") && now-spawnArgs.GetInt("rp_pane_start")<4050;
        const int active=spawnArgs.GetBool("rp_pane_peer")?1730:2640;
        if(!repeat || now-spawnArgs.GetInt("rp_pane_start")>active) {
            spawnArgs.SetInt("rp_pane_start",now+(primary?62:256));
            spawnArgs.SetBool("rp_pane_peer",!primary);
            spawnArgs.SetBool("rp_pane_desk",Station::Has(GetEntityDefName(),"chair") ||
                Station::Has(GetEntityDefName(),"checkin") || Station::Has(GetEntityDefName(),"pda"));
            idVec3 to=(p.GetEyePosition()-GetEyePosition())*GetRenderEntity()->axis.Transpose();
            spawnArgs.SetFloat("rp_pane_yaw",idMath::AngleNormalize180(to.ToYaw()));
            spawnArgs.SetFloat("rp_pane_pitch",idMath::ClampFloat(-18.f,14.f,idMath::AngleNormalize180(to.ToPitch())));
        }
        if(repeat)spawnArgs.SetInt("rp_pane_again",now);
        if(primary)spawnArgs.SetBool("rp_pane_peer",false);
        spawnArgs.SetInt("rp_notice_after",now+2790);
        if(primary && now+410>=spawnArgs.GetInt("rp_knock_cooldown")) {
            spawnArgs.SetInt("rp_pane_until",now+1190);
            Station::Later(*this,418,Station::AnswerKnock);
        }
        if(g_debugDamage.GetBool())gameLocal.Printf("Pane %s %s yaw %.0f repeat %d\n",primary?"speaker":"witness",GetName(),spawnArgs.GetFloat("rp_pane_yaw"),int(repeat));
        return;
    }
    if(cause==4 || cause==5){
        if(p.health<=0 || p.spectating || now<p.spawnArgs.GetInt("rp_radio_end") ||
           now<p.spawnArgs.GetInt("rp_pda_voice_end") || now<p.spawnArgs.GetInt("rp_voice_after") ||
           now<spawnArgs.GetInt("rp_reply_end") || now<spawnArgs.GetInt("rp_knock_cooldown") ||
           (p.GetEyePosition()-GetEyePosition()).LengthSqr()>Square(cause==4?510.f:425.f))return;
        if(GetSoundEmitter() && GetSoundEmitter()->CurrentlyPlaying()) {
            // A walking NPC can be midway through a footstep. Allow two
            // short retries, while leaving any existing dialogue intact.
            if(cause==4 && now+335<=spawnArgs.GetInt("rp_pane_until"))
                Station::Later(*this,335,Station::AnswerKnock);
            return;
        }
        // A secondary line, never a trigger or primary line. Don't advance
        // talk indices, script threads or the NPC's normal conversation.
        const bool alt=spawnArgs.GetBool("rp_knock_alt");
        const char *line=cause==5?"enpro_what_the_hell":Station::WindowVoice(*this,alt);
        const auto *shader=declManager->FindSound(line,false);
        int ms=0;
        if(!shader || !CoopScenery::Sound(*this,shader,SND_CHANNEL_VOICE,&ms))return;
        const int stop=now+Max(ms,900);
        if(g_debugDamage.GetBool())gameLocal.Printf("%s reply %s %s %d ms\n",cause==5?"Vendor":"Glass",GetName(),line,ms);
        if(cause==4)spawnArgs.SetBool("rp_knock_alt",!alt);
        spawnArgs.SetInt("rp_knock_cooldown",stop+(cause==5?5650:470));
        spawnArgs.SetInt("rp_reply_end",stop);
        p.spawnArgs.SetInt("rp_voice_after",stop+(cause==5?600:310));
        if(cause==5){Event_LookAtEntity(&p,idMath::ClampFloat(1.6f,3.8f,ms*.001f));Station::Gesture(p,*this,Station::Protest);}
        return;
    }
    spawnArgs.SetInt("rp_notice_after",now+(cause==2?7200:3200));
    Event_LookAtEntity(&p,1.75f);
    if(escort && cause==0)TurnToward(p.GetPhysics()->GetOrigin());
    if(cause==0){
        if(Station::Guard(*this))Station::Gesture(p,*this,Station::ReturnSalute);
        else spawnArgs.SetInt("rp_nod_start",now);
    }
    if(cause>=2 && !scientist && !AI_TALK && now>=p.spawnArgs.GetInt("rp_radio_end") &&
       now>=p.spawnArgs.GetInt("rp_pda_voice_end") && now>=p.spawnArgs.GetInt("rp_voice_after") &&
       now>=spawnArgs.GetInt("rp_reply_end") && (escort || !cinematic) &&
       (!GetSoundEmitter() || !GetSoundEmitter()->CurrentlyPlaying())) {
        int ms=0;
        if(const auto *snd=declManager->FindSound(cause==3 && escort?"enpro_quiet":"enpro_watch_yourself",false)) {
            CoopScenery::Sound(*this,snd,SND_CHANNEL_VOICE,&ms);
            p.spawnArgs.SetInt("rp_voice_after",now+ms+1200);
            spawnArgs.SetInt("rp_reply_end",now+ms);
        }
    }
    if(g_debugDamage.GetBool())gameLocal.Printf("Station NPC %s cause %d\n",GetName(),cause);
}

namespace Station {

// An anchored prop has a render collision surface but never changes the AAS
// or the walkable volume. The mount is checked against the actual loaded map.
static idEntity *Anchor(Kind kind,const char *name,idVec3 face,idVec3 normal,float yaw) {
    trace_t tr;
    if(!gameLocal.clip.TracePoint(tr,face+normal*6,face-normal*5,MASK_SOLID,NULL) ||
       tr.c.normal*normal<.92f || (face-tr.endpos).LengthSqr()>13)return NULL;
    idEntity *e=Model(va("models/reprisal/station/%s.ase",name),tr.endpos+normal*.08f,idAngles(0,yaw,0).ToMat3(),0,kind);
    if(e && g_debugDamage.GetBool())gameLocal.Printf("Station mount %s %s\n",name,tr.endpos.ToString(1));
    return e;
}
static void Smudge(idEntity &e,const idVec3 &hit,idVec3 normal);
void Install() {
    if(!gameLocal.world || (gameLocal.isMultiplayer && !CoopScenery::Coop()))return;
    declManager->FindSkin("skins/reprisal/station/palms",false);
    for(const char *n:{"drink","pull"})
        renderModelManager->FindModel(va("models/reprisal/station/%s.ase",n));
    for(const char *s:{"rp_site_open","rp_site_swallow","rp_site_knock1","rp_site_knock2","rp_site_machine","rp_site_vendor_hit"})
        declManager->FindSound(s,false);
    const bool mars=City() || Has(gameLocal.GetMapName(),"/mars_city2.");
    if(mars || Has(gameLocal.GetMapName(),"/alphalabs2.") || Has(gameLocal.GetMapName(),"/delta2a.") ||
       Has(gameLocal.GetMapName(),"/delta3."))declManager->FindSkin("skins/reprisal/station/rinsed",false);
    // Load these textures while the level loading screen is up. Old saves
    // need the same warmup as new games, including after a map transition.
    if(mars) {
        for(const char *s:{"marscity_sec_checkin_waisting","marscity_sci_monitor_secondary1","marscity_sci_monitor_secondary2",
            "marscity_security_guard_admin_secondary1","marscity_security_guard_admin_secondary2",
            "marscity_marine3_hq_secondary1","marscity_marine3_hq_secondary2"})declManager->FindSound(s,false);
        for(const char *n:{"wet","trail","suds","slide","off","soda"})
            declManager->FindMaterial(va("reprisal/station/%s",n),false);
        for(const char *n:{"helix","drawer","print","cold","cold_door"})
            renderModelManager->FindModel(va("models/reprisal/station/%s.ase",n));
        if(!City() && gameEdit) {
            gameEdit->ANIM_GetModelFromEntityDef("env_ragdoll_lab1");
            gameEdit->ANIM_GetAnimFromEntityDef("env_ragdoll_lab1","af_pose");
        }
    }
    if(Off()){Pantry();return;}
    idDict &s=gameLocal.world->spawnArgs;
    // Do not renumber the old device IDs. Previously saved maps can still
    // contain a live appliance, a pending water event or a darkened lamp.
    if(mars && s.GetBool("rp_facilities_21") && !s.GetBool("rp_bath_retired")) {
        for(idEntity *e=gameLocal.spawnedEntities.Next();e;e=e->spawnNode.Next()) {
            auto &a=e->spawnArgs;
            const int type=a.GetInt("rp_amenity");
            const char *m=a.GetString("model");
            const bool panel=type==LegacySwitch && Is(m,"models/reprisal/station/switch.ase");
            const bool shower=type==LegacyShower && Is(m,"models/reprisal/station/shower.ase");
            if(!panel && !shower && !Is(m,"rp_site_shower.prt"))continue;
            if(panel && a.GetBool("rp_off")) {
                for(const char *name:{City()?"light_5362":"light_5365","tim_light_3901"}) {
                    idEntity *l=gameLocal.FindEntity(name);
                    if(!l || !l->IsType(idLight::Type) || l->GetBindMaster() || l->targets.Num() ||
                       l->spawnArgs.GetBool("start_off") || l->spawnArgs.GetBool("reprisal_failing") ||
                       l->IsHidden() || (static_cast<idLight*>(l)->GetRenderLight().origin-e->GetPhysics()->GetOrigin()).LengthSqr()>Square(256.f))continue;
                    static_cast<idLight*>(l)->On();
                    if(g_debugDamage.GetBool())gameLocal.Printf("Station restored light %s\n",name);
                }
            }
            e->CancelEvents(&EV_StationPulse);
            e->StopSound(SND_CHANNEL_ANY,false);
            e->Hide();
            e->GetPhysics()->SetContents(0);
            e->PostEventMS(&EV_Remove,0);
            if(g_debugDamage.GetBool())gameLocal.Printf("Station retired %s\n",m);
        }
        s.SetBool("rp_bath_retired",true);
    }
    Pantry();
    Facilities();
    if(s.GetBool("rp_facilities_21") || !Room(12))return;
    if(mars)s.SetBool("rp_bath_retired",true);
    s.SetBool("rp_facilities_21",true);
    // A one-time lookup at load, instead of a map search on each shot.
    int fans=0;
    for(idEntity *fan=gameLocal.spawnedEntities.Next();fan && fans<8;fan=fan->spawnNode.Next()){
        if(!fan->IsType(idRotater::Type) || Wired(*fan) || fan->spawnArgs.GetBool("damage") ||
            !fan->spawnArgs.GetBool("rotate") || !fan->spawnArgs.GetBool("start_on"))continue;
        idRenderModel *m=fan->GetRenderEntity()->hModel;
        if(!m)continue;
        for(int j=0;j<m->NumSurfaces();j++) {
            const modelSurface_t *surf=m->Surface(j);
            if(!surf || !surf->shader || !Is(surf->shader->GetName(),"textures/object/fan"))continue;
            s.SetInt(va("rp_vent%d",fans++),gameLocal.GetSpawnId(fan));break;
        }
    }
    if(g_debugDamage.GetBool())gameLocal.Printf("Station fans %d\n",fans);
    if(mars) {
        Anchor(Sprinkler,"sprinkler",idVec3(-2540,-1146,312),-up,0);
        trace_t wall;
        if(gameLocal.clip.TracePoint(wall,idVec3(-2830,-1420,218),idVec3(-2830,-1420,335),MASK_SOLID,NULL) && wall.c.normal.z<-.96f && wall.endpos.z>240)
            Anchor(Sprinkler,"sprinkler",wall.endpos,-up,0);
        if(!City() && gameLocal.clip.TracePoint(wall,idVec3(-2610,-1111,221),idVec3(-2660,-1111,221),MASK_SHOT_RENDERMODEL,NULL) &&
           wall.c.material && Is(wall.c.material->GetName(),"textures/washroom/mirror"))
            Smudge(*gameLocal.world,wall.endpos,wall.c.normal);
        // The small window ledge behind the infirmary microscope.
        Anchor(Sample,"samples",idVec3(-2208,-2705,227),up,180);
        Anchor(Projection,"projector",idVec3(-2251,-2705,227),up,180);
    }
}
static void ToggleDeskLamp(idEntity &e) {
    const idVec3 src=e.GetPhysics()->GetOrigin();
    bool off=!e.spawnArgs.GetBool("rp_off");
    int changed=0;
    idEntity *saved=Ref(e.spawnArgs,"rp_ownlight");
    // Only the local, neutral fixtures. Never invoke a light's targets.
    auto light=[&](idEntity *l) {
        if(!l || !l->IsType(idLight::Type) || l->spawnArgs.GetBool("reprisal_failing") ||
            l->targets.Num() || l->spawnArgs.GetBool("start_off") || l->IsHidden())return;
        auto &v=*static_cast<idLight*>(l);
        if((v.GetRenderLight().origin-src).LengthSqr()>Square(52.f))return;
        if(gameLocal.isMultiplayer)v.ProcessEvent(off?&EV_Light_Off:&EV_Light_On);
        else if(off)v.Off();else v.On();
        ++changed;
    };
    {
        for(int i=0;i<e.targets.Num();i++)light(e.targets[i].GetEntity());
        if(saved)light(saved);
        if(!changed) {
            idLight *best=NULL;
            float radius=Square(25.f);
            for(idEntity *l=gameLocal.spawnedEntities.Next();l;l=l->spawnNode.Next()) {
                if(!l->IsType(idLight::Type) || (l->GetBindMaster() && l->GetBindMaster()!=&e))continue;
                auto &lampLight=*static_cast<idLight*>(l);
                const auto &def=lampLight.GetRenderLight();
                float d=(def.origin-src).LengthSqr();
                if(d<radius && def.pointLight && def.lightRadius.LengthSqr()<Square(250.f) &&
                    !l->spawnArgs.GetBool("start_off") && !l->targets.Num()) {best=&lampLight;radius=d;}
            }
            if(best)light(best);
            if(!changed && Room()) {
                idDict a;
                a.SetVector("origin",Local(e,0,-6,16));a.SetVector("light_radius",idVec3(62,62,47));
                a.SetVector("_color",idVec3(.64f,.7f,.63f));a.SetBool("noshadows",true);
                idEntity *l=Make(idLight::Type,&a);
                if(l) {
                    off=false;
                    l->Bind(&e,true);e.spawnArgs.SetInt("rp_ownlight",gameLocal.GetSpawnId(l));
                    ++changed;
                }
            }
        }
        if(changed)PanelSkin(e,off?"lamp_off":"");
    }
    if(changed)e.spawnArgs.SetBool("rp_off",off);
    Sound(e,"rp_site_switch");
    if(g_debugDamage.GetBool())gameLocal.Printf("Station light %d changed=%d\n",off,changed);
}
static void ScreenMode(idEntity &e,int state) {
    if(!e.spawnArgs.FindKey("rp_screen")) {
        const idDeclSkin *skin=e.GetRenderEntity()->customSkin;
        e.spawnArgs.Set("rp_screen_skin",skin?skin->GetName():"");
    }
    e.spawnArgs.SetInt("rp_screen",state);
    if(state)PanelSkin(e,state==1?"screen_off":state==2?"screen_broken":"screen_star");
    else {
        const char *skin=e.spawnArgs.GetString("rp_screen_skin");
        e.SetSkin(*skin?declManager->FindSkin(skin,false):NULL);
        e.UpdateVisuals();
    }
}
static bool Scare(idEntity &source,const char *name,int frequency) {
    if(!Haunted() || gameLocal.inCinematic)return false;
    auto &s=gameLocal.world->spawnArgs;
    if(s.GetBool(name) || gameLocal.time<s.GetInt("rp_odd_until"))return false;
    const int visits=source.spawnArgs.GetInt("rp_odd_roll")+1;
    source.spawnArgs.SetInt("rp_odd_roll",visits);
    if((source.entityNumber*17+visits)%frequency)return false;
    s.SetBool(name,true);
    s.SetInt("rp_odd_until",gameLocal.time+11400);
    return true;
}
static void Project(idEntity &e) {
    if(Ref(e.spawnArgs,"rp_helix"))return;
    idEntity *h=Model("models/reprisal/station/helix.ase",Local(e,0,0,7),mat3_identity,7400);
    if(!h)return;
    h->spawnArgs.SetInt("rp_first",gameLocal.time);
    e.spawnArgs.SetInt("rp_helix",gameLocal.GetSpawnId(h));
    Later(*h,28,TurnHelix,h->GetPhysics()->GetOrigin());
    Sound(e,"rp_site_holo");
}
static void Drawer(idPlayer &p,idEntity &e,const idVec3 &hit) {
    if(idEntity *drawer=Ref(e.spawnArgs,"rp_open_drawer")) {
        if(!drawer->spawnArgs.GetInt("rp_closing") && gameLocal.time-drawer->spawnArgs.GetInt("rp_first")>420)
            Later(*drawer,1,CloseDrawer);
        return;
    }
    const auto &r=e.GetRenderEntity()->axis;
    if(r[2].z<.97f)return;
    idVec3 local=(hit-e.GetRenderEntity()->origin)*r.Transpose();
    if(local.y>-8 || local.z<2 || local.z>61)return;
    // The four printed panels sit on a slightly tilted front. Start the
    // sliding skin on its own row, including the wider label at the bottom.
    static const float height[]={10.02f,22.62f,34.95f,47.44f};
    const int row=local.z<16.32f?0:local.z<28.78f?1:local.z<41.20f?2:3;
    idVec3 front=Local(e,-.07f,-13.35f-.0042f*height[row],height[row]),d=-r[1];
    idBounds box(idVec3(-10,-.5f,-5.7f),idVec3(10,.5f,5.7f));box.RotateSelf(r);
    trace_t tr;
    gameLocal.clip.TraceBounds(tr,front,front+d*14,box,MASK_SHOT_BOUNDINGBOX,&e);
    const float run=tr.fraction*12.3f;
    if(run<5 || ((p.GetEyePosition()-front)*d<run+10))return;
    const char *insert=row?va("models/reprisal/station/drawer%d.ase",row):"models/reprisal/station/drawer.ase";
    idEntity *drawer=Model(insert,front,r,8800);
    if(!drawer)return;
    e.spawnArgs.SetInt("rp_open_drawer",gameLocal.GetSpawnId(drawer));
    drawer->spawnArgs.SetInt("rp_first",gameLocal.time);
    drawer->spawnArgs.SetVector("rp_rail",d*run);
    drawer->spawnArgs.SetVector("rp_face",front);
    Later(*drawer,5,MoveDrawer);Later(*drawer,5670,CloseDrawer);
    Sound(e,"rp_site_drawer");
    if(g_debugDamage.GetBool())gameLocal.Printf("Station drawer row %d travel %.1f\n",row,run);
}
static void StartSprinkler(idEntity &e) {
    const idVec3 pos=Local(e,0,0,-8);
    const int ms=8200;
    Fx("sprinkler",pos,-up,ms);
    Sound(e,"rp_faucet");
    e.spawnArgs.SetInt("rp_flow_end",gameLocal.time+ms-480);
    e.spawnArgs.SetInt("rp_fixture_ready",gameLocal.time+ms+140);
    Later(e,530,Flood,pos,up);
}
static bool IsVendor(idEntity *e) {
    return e && e->IsType(idStaticEntity::Type) && (!gameLocal.isMultiplayer || CoopScenery::Coop()) && !e->IsHidden() &&
        (Has(e->spawnArgs.GetString("model"),"/sodamachine.") || Has(e->spawnArgs.GetString("model"),"/snackmachine.")) && !Wired(*e);
}
static void KickVendor(idEntity &e){
    const int now=gameLocal.time;
    if(Off() || now<e.spawnArgs.GetInt("rp_fixture_ready") || e.spawnArgs.GetBool("rp_unsteady") || e.spawnArgs.GetBool("rp_down"))return;
    e.spawnArgs.SetInt("rp_fixture_ready",now+1220);
    Sound(e,"rp_site_vendor_hit");
    if(Identify(e,NULL)==Vend && (City() || Has(gameLocal.GetMapName(),"/mars_city2."))) {
        idDict &s=e.spawnArgs;
        int n=s.GetInt("rp_boot_count")+1;s.SetInt("rp_boot_count",n);
        if(n>=4) {
            const idPhysics *ph=e.GetPhysics();
            const auto &bounds=e.GetRenderEntity()->bounds;
            s.SetBool("rp_unsteady",true);s.SetInt("rp_tip_deadline",now+8400);
            s.SetVector("rp_upright",ph->GetOrigin());s.SetMatrix("rp_upright_axis",ph->GetAxis());
            s.SetFloat("rp_depth",idMath::ClampFloat(12,21,-bounds[0].y));
            s.SetFloat("rp_height",idMath::ClampFloat(62,95,bounds[1].z));
            s.SetInt("rp_stock",Max(0,12-s.GetInt("rp_delivered")));
            if(idPlayer *p=Near(ph->GetOrigin()))SquadUI::Hint(*p,"STAND CLEAR   /   MACHINE TIPPING");
            Later(e,650,TipMachine);Later(e,305,MachineWitness);return;
        }
    }
    Later(e,86,Identify(e,NULL)==VendingFood?DropSnack:BootCan);
    Later(e,362,MachineWitness);
    if(g_debugDamage.GetBool())gameLocal.Printf("Station vendor kicked %s\n",e.GetName());
}
static void DispenseCan(idEntity &e,bool kick) {
    if(e.spawnArgs.GetBool("rp_down") || e.spawnArgs.GetBool("rp_unsteady"))return;
    const auto &m=*e.GetRenderEntity();
    const idVec3 out=-m.axis[1],port=Local(e,-5,-19.8f,10.7f);
    if(!kick && Scare(e,"rp_bad_batch",5)){
        Fx("blood",port,out,4510);Spot(port+out*19,"rust",32,&e);
        Sound(e,"rp_soap");return;
    }
    idBounds b(idVec3(-3.6f,-3.6f,-3.5f),idVec3(3.6f,3.6f,3.5f));
    trace_t tr;
    // When the boot is right against the grille, try the other side of
    // the same tray. Never create a rigid body inside the player or wall.
    idVec3 spawn=port;
    bool free=false;
    for(float lane:{-3.f,4.f,10.f,-9.f,15.f}){
        spawn=port+m.axis[0]*lane;
        gameLocal.clip.TraceBounds(tr,spawn,spawn+out*4,b,MASK_SHOT_BOUNDINGBOX,&e);
        if(tr.fraction>=1.f){free=true;break;}
    }
    if(!free)return;
    auto &s=gameLocal.world->spawnArgs;
    int slot=-1;
    for(int i=0;i<6;i++)if(!Ref(s,va("rp_cola%d",i))) {slot=i;break;}
    if(slot<0)return;
    const float spin=(slot&1)?-1.f:1.f;
    const idVec3 launch=kick?out*143.f+up*93.f+m.axis[0]*(spin*29.f):out*65+up*17;
    idEntity *can=Loose("moveable_cokecan",spawn,idAngles(90,0,0).ToMat3()*m.axis,launch,45000);
    if(can) {
        if(kick)can->GetPhysics()->SetAngularVelocity(idVec3(10,spin*6.5f,-3.5f)*m.axis);
        can->spawnArgs.SetBool("rp_vended",true);
        s.SetInt(va("rp_cola%d",slot),gameLocal.GetSpawnId(can));
        e.spawnArgs.SetInt("rp_delivered",e.spawnArgs.GetInt("rp_delivered")+1);
        Sound(*can,"rp_site_can");
        if(g_debugDamage.GetBool())gameLocal.Printf("Station can #%d at %s\n",slot,spawn.ToString());
    }
}
static void Drink(idPlayer &p,idEntity &e) {
    if(e.spawnArgs.GetBool("rp_opened") || e.IsHidden())return;
    e.spawnArgs.SetBool("rp_opened",true);
    e.Hide();e.GetPhysics()->SetContents(0);
    if(e.spawnArgs.GetBool("rp_vended"))e.PostEventMS(&EV_Remove,1);
    // The full-size rigid body ends here. Render the small prop and its
    // lever on the animated wrist at view time, even at high refresh rates.
    p.spawnArgs.SetInt("rp_drink_stage",1);
    Sound(p,"rp_site_can");
}
static void Smudge(idEntity &e,const idVec3 &hit,idVec3 normal) {
    if(!g_decals.GetBool() || !g_bloodEffects.GetBool() || !gameLocal.world)return;
    idDict &s=gameLocal.world->spawnArgs;
    int slot=-1;
    for(int i=0;i<6;i++) {
        idEntity *patch=Ref(s,va("rp_mark_%d",i));
        if(!patch)slot=i;
        else if((patch->GetPhysics()->GetOrigin()-hit).LengthSqr()<Square(18.f))return;
    }
    if(slot<0)return;
    normal.Normalize();
    idMat3 m=normal.ToMat3();
    for(float side:{-9.f,9.f})for(float top:{-9.f,9.f}) {
        trace_t tr;
        const idVec3 origin=hit+m[1]*side+m[2]*top;
        if(!gameLocal.clip.TracePoint(tr,origin+normal*2,origin-normal*2,MASK_SHOT_RENDERMODEL,NULL) ||
           !tr.c.material || !Is(tr.c.material->GetName(),"textures/washroom/mirror"))return;
    }
    idEntity *blood=Model("models/reprisal/station/print.ase",hit+normal*.14f,m,115000);
    if(blood)s.SetInt(va("rp_mark_%d",slot),gameLocal.GetSpawnId(blood));
}
static void CleanMirror(idPlayer &p,const idVec3 &point,idVec3 normal) {
    const idDict &s=gameLocal.world->spawnArgs;
    bool cleaned=false;
    for(int i=0;i<6;i++) {
        idEntity *patch=Ref(s,va("rp_mark_%d",i));
        if(!patch || (patch->GetPhysics()->GetOrigin()-point).LengthSqr()>Square(26.f))continue;
        Later(*patch,8,Shiver);
        cleaned=true;
    }
    if(!cleaned && p.spawnArgs.GetInt("reprisal_hand_stains")>0)Smudge(*gameLocal.world,point,normal);
    Sound(p,"rp_soap");
}
// The cafeteria in Mars City has a single, full-height decorative cooler.
// On the return visit only, keep its original collision model and use an
// animated fascia. No targets, loot, script flags or AAS changes.
static void Cooler(idPlayer &p,idEntity &e) {
    auto &s=e.spawnArgs;
    if(!Room(8) || !Haunted() || s.GetBool("rp_spent") || gameLocal.inCinematic)return;
    const idVec3 org=e.GetPhysics()->GetOrigin();
    const idVec3 at=org+idVec3(0,-26,4);
    if((p.GetPhysics()->GetOrigin()-at).LengthSqr()<Square(23.f))return;
    trace_t tr;
    if(gameLocal.clip.TraceBounds(tr,at,at+idVec3(0,-4,0),
         idBounds(idVec3(-12,-10,0),idVec3(12,10,75)),MASK_SHOT_BOUNDINGBOX,&e)){
        if(g_debugDamage.GetBool())gameLocal.Printf("Station cabinet blocked %d\n",tr.c.entityNum);
        return;
    }
    const idVec3 face=org+idVec3(0,-10.65f,0);
    idEntity *door=Model("models/reprisal/station/cold_door.ase",face-idVec3(18,1,0),mat3_identity,8480);
    if(!door)return;
    // Keep an extra lip in front of the freezer where the prop meets the old cabinet.
    idEntity *lining=Model("models/reprisal/station/cold.ase",face,mat3_identity,8520);
    if(!lining){door->PostEventMS(&EV_Remove,0);return;}
    s.SetBool("rp_spent",true);s.SetInt("rp_first",gameLocal.time);
    s.SetInt("rp_latch",gameLocal.GetSpawnId(door));
    s.SetInt("rp_chest",gameLocal.GetSpawnId(lining));
    e.SetSkin(declManager->FindSkin("skins/reprisal/fridge_open"));
    e.UpdateVisuals();
    idDict a;
    a.SetVector("origin",at+idVec3(5,-16,48));a.SetVector("light_radius",idVec3(66,72,81));
    a.SetVector("_color",idVec3(.42f,.61f,.69f));a.SetBool("noshadows",true);
    if(auto *l=Make(idLight::Type,&a))l->PostEventMS(&EV_Remove,7960);
    Sound(e,"rp_site_drawer");Later(e,1,Unveil,at);
    if(g_debugDamage.GetBool())gameLocal.Printf("Station cabinet opening\n");
}
// The standard AF pose holds both arms horizontally. Rotate around the real
// shoulder and elbow pivots before the first visible frame and physics tick.
void FoldSleeves(idAFEntity_Base &corpse) {
    auto *ph=corpse.GetAFPhysics();
    for(int side:{-1,1}) {
        const char *top=side<0?"ruparm":"luparm", *bottom=side<0?"rloarm":"lloarm";
        auto *upper=ph->GetBody(top), *lower=ph->GetBody(bottom);
        auto *c=ph->GetConstraint(top), *d=ph->GetConstraint(bottom);
        if(!upper || !lower || !c || !d || c->GetType()!=CONSTRAINT_UNIVERSALJOINT ||
           d->GetType()!=CONSTRAINT_UNIVERSALJOINT)continue;
        idVec3 pivot=static_cast<idAFConstraint_UniversalJoint*>(c)->GetAnchor();
        idVec3 elbow=static_cast<idAFConstraint_UniversalJoint*>(d)->GetAnchor();
        const idMat3 tilt=OffhandBoneRotation(elbow-pivot,idVec3(.17f*side,-.13f,-1));
        for(auto *part:{upper,lower}){
            part->SetWorldOrigin(pivot+(part->GetWorldOrigin()-pivot)*tilt);
            part->SetWorldAxis(part->GetWorldAxis()*tilt);
        }
        elbow=pivot+(elbow-pivot)*tilt;
        const idMat3 curl=OffhandBoneRotation(lower->GetWorldOrigin()-elbow,
            side<0?idVec3(.39f,-.52f,-.76f):idVec3(-.2f,-.26f,-.93f));
        lower->SetWorldOrigin(elbow+(lower->GetWorldOrigin()-elbow)*curl);
        lower->SetWorldAxis(lower->GetWorldAxis()*curl);
    }
    ph->UpdateClipModels();
}
static void Spill(idEntity &e,const idVec3 &at) {
    if(gameLocal.inCinematic || !Room(5))return;
    auto *p=Near(at);
    if(!p || p->health<=0 || (p->GetPhysics()->GetOrigin()-at).LengthSqr()<Square(20.f))return;
    idDict a;
    a.Set("classname","env_ragdoll_lab1");
    a.SetVector("origin",at);a.SetMatrix("rotation",idAngles(5,-90,0).ToMat3());
    a.SetBool("nodrop",false);a.SetBool("sleep",false);a.SetBool("noshadows",true);
    a.SetBool("rp_site_corpse",true);
    idEntity *body=NULL;
    if(!gameLocal.SpawnEntityDef(a,&body) || !body)return;
    auto *ph=body->GetPhysics();
    ph->SetLinearVelocity(idVec3(4,-43,0));
    ph->SetAngularVelocity(idVec3(1.63f,0,-.24f));
    body->PostEventMS(&EV_Remove,24800);
    Fx("mist",at+up*57,idVec3(0,-1,0),1560);
    Sound(e,"rp_site_halt");
    if(g_debugDamage.GetBool())gameLocal.Printf("Station cabinet fall %s at %s\n",body->GetName(),at.ToString());
}
// The containment tank is a cinematic prop. Play only its paired animations.
// Never activate its relay, script targets, damage flags or the nearby trigger.
static void Stir(idEntity &tank) {
    if(gameLocal.inCinematic || tank.spawnArgs.GetBool("rp_stirred"))return;
    for(const char *id:{"delta2b_tankimp_1","delta2b_tankimpwires_1"}) {
        idEntity *thing=gameLocal.FindEntity(id);
        if(!thing || thing->IsHidden() || !thing->IsType(idAnimated::Type))continue;
        idAnimator *an=thing->GetAnimator();
        if(!an)continue;
        int anim=an->GetAnim("twitch"),idle=an->GetAnim("sway");
        if(!anim || !idle || an->CurrentAnim(ANIMCHANNEL_ALL)->AnimNum()!=idle)continue;
        an->PlayAnim(ANIMCHANNEL_ALL,anim,gameLocal.time,87);
        an->CurrentAnim(ANIMCHANNEL_ALL)->AllowFrameCommands(false);
        thing->BecomeActive(TH_ANIMATE);
        thing->spawnArgs.SetInt("rp_twitch",gameLocal.time);
        Later(*thing,Max(160,an->AnimLength(anim)-78),Sway);
        if(!tank.spawnArgs.GetBool("rp_stirred"))Sound(tank,"rp_site_vent");
        tank.spawnArgs.SetBool("rp_stirred",true);
        if(g_debugDamage.GetBool())gameLocal.Printf("Station twitch %s\n",id);
    }
}
static void Use(idPlayer &p,Kind kind,idEntity &e,const idVec3 &point,const idVec3 &n) {
    const int now=gameLocal.time;
    if(g_debugDamage.GetBool())gameLocal.Printf("Station use %d %s at %s\n",int(kind),e.GetName(),point.ToString());
    CoopScenery::Watch(&e);
    if(&e!=gameLocal.world)e.spawnArgs.SetInt("rp_fixture_ready",now+746);
    switch(kind) {
    case Wipe:CleanMirror(p,point,n);break;
    case Cabinet:Cooler(p,e);break;
    case Tank:Later(e,375,Wake,point,n);
        // fall through to the glass knock
    case Window:
        Sound(p,"rp_site_knock1");p.spawnArgs.SetInt("rp_knock_next",now+229);
        Knock(p,e,point,n);break;
    case Salute:
        static_cast<idAI&>(e).NoticeMarine(p,0);break;
    case Toilet:case Urinal:{
        const idVec3 at=kind==Toilet?Local(e,24,0,15):Local(e,0,-11,11);
        Sound(e,"rp_site_flush");Fx("flush",at,up,1850);
        if(kind==Urinal)Fx("mist",Local(e,0,-6,19),-up,835);
        if(kind==Toilet && !e.spawnArgs.GetBool("rp_bowl_clean"))Later(e,730,RinseBowl);
        e.spawnArgs.SetInt("rp_fixture_ready",now+3700);
        FlushNoise(p,at);
        if(Scare(e,"rp_vent_voice",5))Later(e,1800,Rattle);
        break;
    }
    case VendingFood:
        Sound(e,"rp_site_machine");Later(e,476,DropSnack);
        e.spawnArgs.SetInt("rp_fixture_ready",now+1910);break;
    case Brewer:Brew(e);break;
    case Oven:Microwave(e,true);break;
    case Hatch:if(auto *body=Ref(e.spawnArgs,"rp_oven"))Microwave(*body,true);break;
    case Coffee:case Snack:Food(p,e,kind==Snack);break;
    case Extinguisher:
        if(!e.spawnArgs.GetBool("rp_valve")) {
            const idVec3 top=e.GetPhysics()->GetAbsBounds().GetCenter()+up*((e.GetPhysics()->GetAbsBounds()[1].z-e.GetPhysics()->GetAbsBounds()[0].z)*.32f);
            Later(e,1,Extinguisher,top+n*3,n+up*.08f);
            e.spawnArgs.SetInt("rp_fixture_ready",now+3900);
        }
        break;
    case Vend:
        Sound(e,"rp_site_switch");Later(e,285,DropCan);
        e.spawnArgs.SetInt("rp_fixture_ready",now+2000);break;
    case Can:Drink(p,e);break;
    case Cup:{
        auto *ph=e.GetPhysics();
        idVec3 f=p.viewAngles.ToForward();f.z=.04f;f.Normalize();
        ph->SetLinearVelocity(f*98.f+up*31.f);
        ph->SetAngularVelocity(idVec3(3,6,2));
        break;
    }
    case Paper:{
        const idVec3 v=p.viewAngles.ToForward();
        if(Loose("moveable_paperwad",point+up*4,mat3_identity,v*82+up*79,10500))e.Hide();
        break;
    }
    case DeskLamp:ToggleDeskLamp(e);break;
    case Screen:
        if(!e.spawnArgs.GetBool("reprisal_shorted")) {
            int state=e.spawnArgs.GetInt("rp_screen")==1?0:1;
            ScreenMode(e,state);Sound(e,"rp_site_switch");
            if(state && Scare(e,"rp_screen_omen",4))Later(e,1350,PowerSpike);
        }
        break;
    case Drawers:Drawer(p,e,point);break;
    case Scope:
        p.spawnArgs.SetInt("rp_slide_until",now+3600);
        Sound(e,"rp_site_beep");break;
    case Projection:Project(e);break;
    default:break;
    }
}

// Hits can arrive inside a rigid body's collision callback. Defer destruction,
// new entities, impulses and changes to collision until the physics step ends.
void Hit(idEntity &e,const contactInfo_t &hit,const idVec3 &dir) {
    if(gameLocal.inCinematic || Off() || !gameLocal.world || (&e!=gameLocal.world && e.IsHidden()))return;
    if(&e==gameLocal.world) {
        // Most fans are behind an opaque-to-bullets grate. Match its centre
        // with a running cosmetic rotor, never with an adjacent door or light.
        if(hit.material && Has(hit.material->GetName(),"fanvent")) {
            idDict &s=e.spawnArgs;
            if(gameLocal.time<s.GetInt("rp_fan_next"))return;
            s.SetInt("rp_fan_next",gameLocal.time+118);
            for(int i=0;i<8;i++) {
                idEntity *fan=Ref(s,va("rp_vent%d",i));
                if(!fan || (fan->GetPhysics()->GetOrigin()-hit.point).LengthSqr()>Square(19.f) ||
                    fan->spawnArgs.GetBool("rp_spent") || fan->IsHidden() || Wired(*fan))continue;
                Later(*fan,1,Fan,hit.point,hit.normal);
                break;
            }
            return;
        }
        if(hit.material && Is(hit.material->GetName(),"textures/washroom/mirror")) {
            idPlayer *p=Near(hit.point);
            if(p && p->spawnArgs.GetInt("reprisal_hand_stains")>0 &&
               gameLocal.time>=e.spawnArgs.GetInt("rp_speck_next")) {
                e.spawnArgs.SetInt("rp_speck_next",gameLocal.time+635);
                Later(e,1,Wipe,hit.point,hit.normal);
            }
        }
        return;
    }
    const Kind kind=Identify(e,hit.material);
    auto &s=e.spawnArgs;
    if(kind>=VendingFood || kind==None || kind==Window || kind==Wipe || kind==Salute ||
        kind==Toilet || kind==Urinal || kind==Drawers || kind==Cabinet || kind==Projection || kind==Vend ||
        kind==Chair || kind==Cup || kind==Soap || kind==Dryer || kind==Scope ||
        s.GetBool("rp_spent") || gameLocal.time<s.GetInt("rp_impact_after"))return;
    s.SetInt("rp_impact_after",gameLocal.time+108);
    Later(e,1,int(kind),hit.point,hit.normal);
}
static void Consequence(idEntity &e,Kind kind,const idVec3 &hit,const idVec3 &n) {
    const int now=gameLocal.time;
    auto &s=e.spawnArgs;
    if(s.GetBool("rp_spent") || (&e!=gameLocal.world && e.IsHidden()))return;
    const idVec3 at=hit+n*1.1f;
    idPlayer *p=Near(hit);
    CoopScenery::Watch(&e);
    switch(kind) {
    case Wipe:Smudge(e,hit,n);return;
    case Extinguisher:case Cylinder:{
        if(kind==Extinguisher && !s.GetBool("rp_valve")) {
            s.SetBool("rp_valve",true);
            s.SetVector("rp_nozzle",n*e.GetPhysics()->GetAxis().Transpose());
            if(!s.GetBool("reprisal_punctured")) {Fx("foam",at,n,3420);Sound(e,"rp_jet");}
            Later(e,158,Quench,(hit-e.GetPhysics()->GetOrigin())*e.GetPhysics()->GetAxis().Transpose(),s.GetVector("rp_nozzle"));
            if(g_debugDamage.GetBool())gameLocal.Printf("Station foam release\n");
            return;
        }
        idEntity *body=&e;
        if(!e.IsType(idMoveable::Type)) {
            if(Wired(e))return;
            idVec3 from=e.GetPhysics()->GetOrigin()+n*6;
            trace_t tr;
            if(gameLocal.clip.TraceBounds(tr,from,from+n*14,idBounds(idVec3(-5,-5,-12),idVec3(5,5,12)),MASK_SHOT_BOUNDINGBOX,&e))return;
            body=Loose("moveable_fireext",from+n*6,e.GetPhysics()->GetAxis(),n*90,16000);
            if(!body)return;
            e.Hide();
        }
        body->spawnArgs.SetBool("rp_spent",true);
        body->spawnArgs.SetInt("rp_flight",now+1470);
        const idVec3 axis=body->GetPhysics()->GetAxis()[2];
        body->GetPhysics()->SetLinearVelocity(n*101.f+up*174.f-axis*32.f);
        body->GetPhysics()->SetAngularVelocity(idVec3(3.9f,-3.7f,2.4f));
        Later(*body,50,Thrust);
        Sound(*body,"rp_jet");
        if(g_debugDamage.GetBool())gameLocal.Printf("Station loose cylinder %s\n",body->GetName());
        break;
    }
    case Sprinkler: StartSprinkler(e);break;
    case Sink:case DamagedSink:case LabSink:
        Fx("leak",at,n+up*.48f,4910);
        Sound(e,"rp_faucet");
        Later(e,277,Spurt,at,n);
        s.SetInt("rp_fixture_ready",now+4700);
        break;
    case Can:
        s.SetBool("rp_opened",true);
        Fx("fizz",at,up+n,1130);Sound(e,"rp_site_can");
        Spot(at+up*3,"soda",14,&e);
        break;
    case Paper:
        if(p)Use(*p,Paper,e,hit,n);
        break;
    case Sample:
        if(Wired(e))return;
        e.Hide();e.GetPhysics()->SetContents(0);
        Fx("culture",at,n+up*.24f,1540);Fx("sparkle",at,n+up*.3f,625);
        Spot(at+up*7,"spill",24,&e);
        Sound(e,"rp_site_glass");
        if(g_debugDamage.GetBool())gameLocal.Printf("Station broken specimen %s\n",e.GetName());
        break;
    case Tank:
        if(!gameLocal.inCinematic)Later(e,95,Wake,at,n);
        return;
    case Chamber:
        Fx("culture",at,n,1790);Fx("sparkle",at,n,580);
        Spot(at,"spill",45,&e);Sound(e,"rp_site_glass");
        if(Haunted())Later(e,300,Wake,at,n);
        break;
    case Fan:
        if(!s.GetBool("rotate") || Wired(e))return;
        s.SetFloat("rp_rpm",s.GetFloat("speed","100"));
        s.SetInt("rp_first",now);Later(e,20,Brake);
        Sound(e,"rp_site_halt");Fx("arc",at,n,585);
        break;
    case Screen:
        if(!Passive(e))return;
        s.SetBool("reprisal_shorted",true);ScreenMode(e,2);
        Sound(e,"rp_site_glass");
        Fx("sparkle",at,n,610);Fx("arc",at,n,610);
        break;
    case DeskLamp:case Bulb:
        if(kind==DeskLamp && e.fl.takedamage)return;
        if(s.GetBool("rp_fluorescent")) {
            s.SetBool("reprisal_shorted",true);s.SetVector("rp_spark",at);
            Sound(e,"rp_site_glass");Fx("sparkle",at,-up,575);Flicker(e);break;
        }
        if(!s.GetBool("reprisal_shorted")) {
            s.SetBool("reprisal_shorted",true);
            idLight::DarkenFitting(at,&e);
        }
        Fx("arc",at,n,560);Sound(e,"rp_site_hiss");Later(e,286,LightOff);
        if(idEntity *own=Ref(s,"rp_ownlight"))own->PostEventMS(&EV_Remove,0);
        break;
    default:return;
    }
    s.SetBool("rp_spent",true);
    if(kind==Sample || kind==Screen || kind==Chamber)SquadNoise::Emit(SquadNoise::Glass,hit);
    if(kind==Bulb || kind==DeskLamp)SquadNoise::Emit(SquadNoise::Power,hit);
    if(g_debugDamage.GetBool())gameLocal.Printf("Station damage %d %s\n",int(kind),e.GetName());
    if(p)Social(*p,hit,3);
}

static float Ease(float x) {x=idMath::ClampFloat(0,1,x);return x*x*(3-2*x);}

void Pulse(idEntity &e,int mode,const idVec3 &at,const idVec3 &n) {
    if(Off() || !gameLocal.world)return;
    const int now=gameLocal.time;
    idPlayer *p=Near(e.GetPhysics()->GetOrigin());
    if(mode>=MoveDrawer)CoopScenery::Watch(&e);
    auto &s=e.spawnArgs;
    if(mode<MoveDrawer){Consequence(e,Kind(mode),at,n);return;}
    if(mode>=Pour && mode<=TickDial){GalleyEvent(e,mode,at,p);return;}
    const int elapsed=now-s.GetInt("rp_first");
    auto *ph=e.GetPhysics();
    switch(mode) {
    case TipMachine:Tip(e);break;
    case SpillStock:SpillTin(e);break;
    case TubePulse:Flicker(e);break;
    case MoveDrawer:case CloseDrawer:{
        if(mode==CloseDrawer) {
            if(s.GetInt("rp_closing"))return;
            s.SetInt("rp_closing",now);Sound(e,"rp_site_switch");
        }
        const int close=s.GetInt("rp_closing");
        float t=close?1.f-Ease((now-close)/355.f):Ease(elapsed/421.f);
        e.SetOrigin(s.GetVector("rp_face")+s.GetVector("rp_rail")*t);
        if(close?t>0:t<1)Later(e,17,MoveDrawer);
        else if(close)e.PostEventMS(&EV_Remove,0);
        break;
    }
    case TurnHelix:
        e.SetAxis(idAngles(0,elapsed*.084f,0).ToMat3());
        e.SetOrigin(at+up*(.53f*idMath::Sin(elapsed*.004f)));
        if(elapsed<7350)Later(e,32,TurnHelix,at);
        break;
    case Flood:{
        if(e.IsHidden() || now>=s.GetInt("rp_flow_end"))return;
        const bool ceiling=n.z>0;
        const idVec3 mid=at-up*(ceiling?104.f:48.f);
        SprayArea(e,mid,ceiling?71.f:36.f,true);
        const int left=s.GetInt("rp_flow_end")-now;
        if(left>6100 || (left>2750 && left<3350)) {
            Spot(mid,"wet",ceiling?97:56,&e,true);
            if(left<3350)Sound(e,"rp_faucet");
        }
        Later(e,477,Flood,at,n);break;
    }
    case Spurt:
        Spot(at+n*32,"wet",47,&e,true);
        SprayArea(e,at+n*23,42,true);break;
    case Quench:{
        const idVec3 out=ph->GetOrigin()+at*ph->GetAxis()+n*ph->GetAxis()*2;
        const idVec3 aim=n*ph->GetAxis();
        trace_t tr;
        gameLocal.clip.TracePoint(tr,out,out+aim*90,MASK_SOLID,&e);
        const idVec3 center=out+(tr.endpos-out)*.54f;
        SprayArea(e,center,57,false);
        int i=s.GetInt("rp_suds");
        if(!(i%3))Spot(center+up*2,"suds",39,&e);
        if(i<8) {s.SetInt("rp_suds",i+1);Later(e,310,Quench,at,n);}
        break;
    }
    case Thrust:{
        if(e.IsHidden() || e.GetBindMaster() || now>=s.GetInt("rp_flight"))return;
        const idVec3 axis=ph->GetAxis()[2];
        idVec3 speed=ph->GetLinearVelocity()-axis*112.f+up*66.f;
        speed.Truncate(382.f);ph->SetLinearVelocity(speed);
        const idVec3 nozzle=ph->GetOrigin()+axis*12;
        Fx("mist",nozzle,axis,660);
        Later(e,118,Thrust);break;
    }
    case Brake:{
        // Only an unbound, untriggered decorative func_rotating fan.
        if(!e.IsType(idRotater::Type) || !s.GetBool("rotate") || Wired(e))return;
        e.ProcessEvent(&EV_Activate,&e);
        if(elapsed<1750) {
            s.SetFloat("speed",s.GetFloat("rp_rpm")*(1-Ease(elapsed/1750.f)));
            e.ProcessEvent(&EV_Activate,&e);Later(e,60,Brake);
        } else {
            e.StopSound(SND_CHANNEL_ANY,false);
            if(g_debugDamage.GetBool())gameLocal.Printf("Station fan stopped %s\n",e.GetName());
        }
        break;
    }
    case MachineWitness:
        if(p && IsVendor(&e) && (p->GetEyePosition()-e.GetPhysics()->GetOrigin()).LengthSqr()<Square(170.f))
            Social(*p,p->GetEyePosition(),5);
        break;
    case AnswerKnock:
        if(p && AtWindow(e))static_cast<idAI&>(e).NoticeMarine(*p,4);
        break;
    case RinseBowl:
        if(!s.GetBool("rp_bowl_clean") && Has(s.GetString("model"),"/toilet.")) {
            const idDeclSkin *clean=declManager->FindSkin("skins/reprisal/station/rinsed",false);
            if(clean) {
                e.SetSkin(clean);
                s.SetBool("rp_bowl_clean",true);
                if(g_debugDamage.GetBool())gameLocal.Printf("Station rinsed %s at %d\n",e.GetName(),now);
            }
        }
        break;
    case Rattle:
        if(!gameLocal.inCinematic)Sound(e,e.IsType(idPlayer::Type)?"rp_mirror_chip":"rp_site_vent");
        break;
    case BootCan:case DropCan:if(IsVendor(&e))DispenseCan(e,mode==BootCan);break;
    case PowerSpike:
        if(s.GetInt("rp_screen")==1 && !gameLocal.inCinematic) {
            ScreenMode(e,3);Sound(e,"rp_site_halt");Later(e,1190,RestoreBlack);
        }
        break;
    case RestoreBlack:if(s.GetInt("rp_screen")==3)ScreenMode(e,1);break;
    case LightOff:
        PanelSkin(e,"lamp_off");
        // The single-player blackout animates light parameters which are not replicated.
        if(gameLocal.isMultiplayer) {
            idLight *best=NULL;float range=Square(60.f);
            for(idEntity *l=gameLocal.spawnedEntities.Next();l;l=l->spawnNode.Next()) {
                if(!l->IsType(idLight::Type) || l->targets.Num() || l->IsHidden())continue;
                const auto &def=static_cast<idLight*>(l)->GetRenderLight();
                const float d=(def.origin-ph->GetOrigin()).LengthSqr();
                if(d<range && def.pointLight && def.lightRadius.LengthSqr()<Square(420.f)){best=static_cast<idLight*>(l);range=d;}
            }
            if(best)best->ProcessEvent(&EV_Light_Off);
        }
        break;
    case Shiver:{
        const int count=s.GetInt("rp_wipe");
        if(count>=9){e.PostEventMS(&EV_Remove,0);break;}
        e.SetShaderParm(SHADERPARM_ALPHA,1-(count+1)*.1f);
        e.SetOrigin(ph->GetOrigin()+ph->GetAxis()[1]*.34f);
        s.SetInt("rp_wipe",count+1);Later(e,23,Shiver);
        break;
    }
    case Swallow: // Transient view prop serialized by an older build.
        e.PostEventMS(&EV_Remove,0);break;
    case Unveil:{
        idEntity *door=Ref(s,"rp_latch");
        if(elapsed>=7900 || !door) {
            if(door)door->PostEventMS(&EV_Remove,0);
            if(auto *frame=Ref(s,"rp_chest"))frame->PostEventMS(&EV_Remove,0);
            e.SetSkin(NULL);e.UpdateVisuals();
            break;
        }
        const float turn=Ease(elapsed/613.f)*(1-Ease((elapsed-6870)/1000.f));
        door->SetAxis(idAngles(0,-95.f*turn,0).ToMat3());
        if(elapsed>495 && !s.GetBool("rp_spill")){
            s.SetBool("rp_spill",true);Spill(e,at);
        }
        Later(e,elapsed>645 && elapsed<6680 ? 168:19,Unveil,at);break;
    }
    case Sway:{
        idAnimator *an=e.GetAnimator();
        if(!an || gameLocal.inCinematic)break;
        auto *current=an->CurrentAnim(ANIMCHANNEL_ALL);
        if(current->AnimNum()==an->GetAnim("twitch") && current->GetStartTime()==s.GetInt("rp_twitch")) {
            an->CycleAnim(ANIMCHANNEL_ALL,an->GetAnim("sway"),now,105);
            e.BecomeActive(TH_ANIMATE);
            if(g_debugDamage.GetBool())gameLocal.Printf("Station sway %s\n",e.GetName());
        }
        break;
    }
    case Wake:
        if(Is(e.GetName(),"func_static_9637")){Stir(e);break;}
        if(p && !gameLocal.inCinematic && (at-p->GetEyePosition()).LengthSqr()<Square(640.f)) {
            Fx("mist",at,n,1800);Sound(e,"rp_site_vent");
        }
        break;
    }
}
static void Update(idPlayer &p) {
    const int now=gameLocal.time;
    if(gameLocal.inCinematic)return;
    auto &s=gameLocal.world->spawnArgs;
    if(now<p.spawnArgs.GetInt("rp_slide_until") && ((p.usercmd.buttons & BUTTON_ATTACK) ||
        p.GetPhysics()->GetLinearVelocity().LengthSqr()>Square(68.f)))p.spawnArgs.SetInt("rp_slide_until",0);
    if(now<p.spawnArgs.GetInt("rp_site_poll"))return;
    p.spawnArgs.SetInt("rp_site_poll",now+124);
    DisplayHint(p);
    if(now<s.GetInt("rp_wet_end") || now<p.spawnArgs.GetInt("rp_damp"))OnStep(p);
    BloodyClothes(p);
    if(p.objectiveSystemOpen || p.spawnArgs.FindKey("rp_can_wait") || p.spawnArgs.FindKey("rp_offer") ||
       p.spawnArgs.FindKey("rp_orders_at") || !p.ThreateningWeapon() || now<p.spawnArgs.GetInt("rp_watch") ||
        !p.weapon.GetEntity() || p.weapon.GetEntity()->IsReloading() || gameLocal.world->spawnArgs.GetBool("no_Weapons") || (p.usercmd.buttons & BUTTON_ATTACK))return;
    p.spawnArgs.SetInt("rp_watch",now+342);
    trace_t tr;
    const idVec3 from=p.GetEyePosition();
    gameLocal.clip.TracePoint(tr,from,from+p.viewAngles.ToForward()*278,MASK_SHOT_BOUNDINGBOX,&p);
    if(tr.fraction>=1 || tr.c.entityNum<0 || tr.c.entityNum>=ENTITYNUM_WORLD)return;
    idEntity *e=gameLocal.entities[tr.c.entityNum];
    if(e && e->IsType(idAFAttachment::Type))e=static_cast<idAFAttachment*>(e)->GetBody();
    if(e && Available(*e)) {
        const int focus=gameLocal.GetSpawnId(e);
        if(focus==p.spawnArgs.GetInt("rp_aim_target") && now<p.spawnArgs.GetInt("rp_aim_end"))
            static_cast<idAI*>(e)->NoticeMarine(p,2);
        p.spawnArgs.SetInt("rp_aim_target",focus);
        p.spawnArgs.SetInt("rp_aim_end",now+520);
    }
}
} // namespace Station
