// Seated interaction for the campaign. Leave the walking hull on its
// last clear foothold instead of pushing a chair with a standing hull or
// teleporting the player out through another person on exit. The eye,
// full character mesh and its attachments share one seat transform.
namespace Sitting {
using Station::up;
static bool Active(const idPlayer &p) {return p.spawnArgs.FindKey("rp_sit_id")!=nullptr;}
static float S(float x){return Station::Ease(x);}
static int Age(const idDict &s,int now) {
    const int lift=s.GetInt("rp_sit_lift");
    return lift?Max(0,s.GetInt("rp_sit_at")-(now-lift)*3/2):idMath::ClampInt(0,1040,now-s.GetInt("rp_sit_start"));
}
static float Stow(const idPlayer &p,int now) {
    return Active(p)?S(Age(p.spawnArgs,now)/263.f):0.f;
}
static void End(idPlayer &p) {
    if(g_debugDamage.GetBool())gameLocal.Printf("Seat clear %s\n",p.GetPhysics()->GetOrigin().ToString(1));
    for(const char *k:{"rp_sit_id","rp_sit_start","rp_sit_at","rp_sit_lift","rp_sit_from",
        "rp_sit_base","rp_sit_target","rp_sit_entry","rp_sit_yaw","rp_sit_check","rp_sit_sound"})
        p.spawnArgs.Delete(k);
    p.GetRenderEntity()->suppressSurfaceInViewID=p.entityNumber+1;
    p.UpdateVisuals();
}
static void Rise(idPlayer &p) {
    const int now=gameLocal.time;
    if(p.spawnArgs.GetInt("rp_sit_lift"))return;
    const int t=Age(p.spawnArgs,now);
    if(t<85){End(p);return;}
    p.spawnArgs.SetInt("rp_sit_at",t);
    p.spawnArgs.SetInt("rp_sit_lift",now);
    if(g_debugDamage.GetBool())gameLocal.Printf("Seat rise age %d\n",t);
}
static bool Free(const idPlayer &p,idEntity &prop,const idVec3 &pad) {
    // Limit this to the actual cushion. A person on an adjacent 32-unit
    // bench seat should not claim a strip of otherwise usable seating.
    const idBounds lap(pad-idVec3(10,10,-3),pad+idVec3(10,10,33));
    idEntity *nearby[16];
    const int count=gameLocal.clip.EntitiesTouchingBounds(lap,CONTENTS_BODY|CONTENTS_CORPSE|CONTENTS_SOLID,nearby,16);
    for(int i=0;i<count;i++){
        idEntity *e=nearby[i];
        if(e==&prop || e==&p || e==gameLocal.world || e->IsHidden())continue;
        if(e->IsType(idActor::Type) || e->IsType(idAFEntity_Base::Type) || e->IsType(idMoveable::Type))return false;
    }
    return true;
}
static void Reject(const idEntity &prop,const char *why){
    if(g_debugDamage.GetBool())gameLocal.Printf("Seat blocked %s %s\n",prop.GetName(),why);
}
static void Begin(idPlayer &p,idEntity &prop) {
    const auto *ph=prop.GetPhysics();
    const idMat3 &rot=ph->GetAxis();
    if(prop.IsHidden() || prop.GetBindMaster() || rot[2].z<.975f ||
        ph->GetLinearVelocity().LengthSqr()>Square(5.f) || ph->GetAngularVelocity().LengthSqr()>.05f)
        return Reject(prop,"unstable");
    const idVec3 from=p.GetPhysics()->GetOrigin();
    const idVec3 base=ph->GetOrigin();
    const char *model=prop.spawnArgs.GetString("model");
    const bool corner=Station::Has(model,"/modcorner.");
    idVec3 f=corner?-rot[0]-rot[1]:-rot[1];
    f.z=0;
    if(f.Normalize()<.9f)return;
    const float h=Station::Has(model,"/chair5.")?26.1f:Station::Has(model,"/chair1.")?26.4f:
        Station::Has(model,"/kitchenchair.")?22.5f:20.1f;
    const idVec3 pad=base+up*h+(corner?rot[0]*3.f:f*2.7f);
    const idVec3 delta=from-pad;
    if(idMath::Fabs(from.z-base.z)>13.f || delta.ToVec2().LengthSqr()>Square(69.f) || delta*f< (corner?5.f:-4.f))
        return Reject(prop,"approach from front");
    if(!Free(p,prop,pad))return Reject(prop,"occupied");
    trace_t tr;
    const idVec3 eye=pad+up*33.f+f*3.2f;
    // A sight line through a window, over a desk or a closed door is
    // not a path to the seat. Check headroom and the approach separately.
    const idBounds head(idVec3(-4,-4,-4),idVec3(4,4,5));
    if(gameLocal.clip.TraceBounds(tr,p.GetEyePosition(),eye,head,MASK_SOLID,&p))
        return Reject(prop,"headroom");
    const idVec3 entry=from+up*32.f;
    if(gameLocal.clip.TraceBounds(tr,entry,pad+up*11.f+f*6.f,
         idBounds(idVec3(-6,-6,-5),idVec3(6,6,6)),MASK_SOLID|CONTENTS_BODY,&p) && tr.c.entityNum!=prop.entityNumber)
        return Reject(prop,"aisle");
    auto &s=p.spawnArgs;
    s.SetInt("rp_sit_id",gameLocal.GetSpawnId(&prop));
    s.SetInt("rp_sit_start",gameLocal.time);
    s.SetVector("rp_sit_from",from);
    s.SetVector("rp_sit_base",base);
    s.SetVector("rp_sit_target",pad);
    s.SetAngles("rp_sit_entry",p.viewAngles);
    s.SetFloat("rp_sit_yaw",f.ToYaw());
    s.SetInt("rp_sit_check",gameLocal.time+276);
    if(g_debugDamage.GetBool())gameLocal.Printf("Seat begin %s pad=%s yaw=%.1f\n",prop.GetName(),pad.ToString(1),f.ToYaw());
}
static void Tick(idPlayer &p,bool allowed) {
    auto &s=p.spawnArgs;
    const int now=gameLocal.time;
    idEntity *prop=Station::Ref(s,"rp_sit_id");
    const int t=Age(s,now);
    if(!allowed || !prop || prop->IsHidden() || p.noclip || p.GetBindMaster() ||
       p.lastDmgTime>s.GetInt("rp_sit_start") || (s.GetInt("rp_sit_lift") && !t) ||
       (p.GetPhysics()->GetOrigin()-s.GetVector("rp_sit_from")).LengthSqr()>Square(7.f))return End(p);
    if(now>=s.GetInt("rp_sit_check") && !s.GetInt("rp_sit_lift")) {
        s.SetInt("rp_sit_check",now+215);
        const idPhysics *ph=prop->GetPhysics();
        if((ph->GetOrigin()-s.GetVector("rp_sit_base")).LengthSqr()>Square(2.f) ||
           ph->GetAxis()[2].z<.97f || ph->GetAngularVelocity().LengthSqr()>.05f ||
           !Free(p,*prop,s.GetVector("rp_sit_target")))Rise(p);
    }
    usercmd_t &cmd=p.usercmd;
    if((t>164 && (cmd.forwardmove || cmd.rightmove || cmd.upmove)) ||
        (cmd.buttons&(BUTTON_ATTACK|BUTTON_5|BUTTON_6|BUTTON_7)))Rise(p);
    cmd.forwardmove=cmd.rightmove=cmd.upmove=0;
    cmd.buttons&=BUTTON_MLOOK|BUTTON_SCORES;
    if(t>=733 && !s.GetInt("rp_sit_lift") && !s.GetBool("rp_sit_sound")) {
        s.SetBool("rp_sit_sound",true);
        if(prop->IsType(idMoveable::Type))Station::Sound(*prop,"rp_site_chair");
        if(g_debugDamage.GetBool())gameLocal.Printf("Seat settled %s\n",prop->GetName());
    }
    // The head is a separate, permanently first-person-hidden attachment.
    // Show the posed hands and legs when looking down from a settled seat.
    p.GetRenderEntity()->suppressSurfaceInViewID=(t>888 && p.viewAngles.pitch>14.f && !s.FindKey("rp_drink_time"))?0:p.entityNumber+1;
    p.UpdateVisuals();
}
// The coop server decides when to stand. Its client only stops predicting steps.
static void Follow(idPlayer &p,bool active) {
    if(!active) {
        if(p.spawnArgs.GetBool("rp_sit_seen")) {
            p.spawnArgs.Delete("rp_sit_seen");
            p.GetRenderEntity()->suppressSurfaceInViewID=p.entityNumber+1;
            p.UpdateVisuals();
        }
        return;
    }
    p.spawnArgs.SetBool("rp_sit_seen",true);
    usercmd_t &cmd=p.usercmd;
    cmd.forwardmove=cmd.rightmove=cmd.upmove=0;
    cmd.buttons&=BUTTON_MLOOK|BUTTON_SCORES;
    p.GetRenderEntity()->suppressSurfaceInViewID=(Age(p.spawnArgs,gameLocal.time)>888 && p.viewAngles.pitch>14.f && !p.spawnArgs.FindKey("rp_drink_time"))?0:p.entityNumber+1;
}
// Adjust actual view deltas as the player turns so mouse control returns
// without a snap. Once seated, eyes and head are free, hips face the aisle.
static void Aim(idPlayer &p) {
    auto &s=p.spawnArgs;
    if(s.GetInt("rp_sit_lift"))return;
    const int t=Age(s,gameLocal.time);
    const float yaw=s.GetFloat("rp_sit_yaw");
    idAngles a=p.viewAngles;
    if(t<920) {
        const auto start=s.GetAngles("rp_sit_entry");
        a.yaw=start.yaw+idMath::AngleNormalize180(yaw-start.yaw)*S((t-45)/671.f);
        a.pitch=start.pitch+(4.f-start.pitch)*S((t-72)/667.f)+6.f*S((t-364)/257.f)*(1.f-S((t-634)/272.f));
    } else {
        a.yaw=yaw+idMath::ClampFloat(-94,94,idMath::AngleNormalize180(a.yaw-yaw));
        a.pitch=idMath::ClampFloat(-65,67,a.pitch);
    }
    a.Normalize180();p.SetViewAngles(a);
}
static void View(const idDict &s,idVec3 &org,idAngles &angles) {
    const int t=Age(s,gameLocal.time);
    const float slide=S((t-76)/734.f),drop=S((t-416)/452.f);
    const float lean=S((t-318)/287.f)*(1-S((t-633)/324.f));
    const float settle=S((t-696)/141.f)*(1-S((t-843)/197.f));
    const idVec3 f=idAngles(0,s.GetFloat("rp_sit_yaw"),0).ToForward();
    const float lookDown=S((angles.pitch-14.f)/47.f)*S((t-868)/128.f);
    const idVec3 eye=s.GetVector("rp_sit_target")+up*(33.f-lookDown)+f*(3.2f+3.1f*lookDown);
    const float z=org.z;
    org+=(eye-org)*slide;
    org+=f*(4.4f*lean);
    org.z=z+(eye.z-z)*drop-1.08f*settle;
    angles.roll+=1.2f*lean;
}
static void Body(const idPlayer &p,idVec3 &origin,idMat3 &axis) {
    const auto &s=p.spawnArgs;
    const int t=Age(s,gameLocal.time);
    const float turn=S((t-74)/546.f);
    const float yaw=axis[0].ToYaw();
    axis=idAngles(0,yaw+idMath::AngleNormalize180(s.GetFloat("rp_sit_yaw")-yaw)*turn,0).ToMat3();
    idVec3 move=s.GetVector("rp_sit_target")-p.GetPhysics()->GetOrigin();
    move.z=0;
    origin+=move*axis.Transpose()*S((t-78)/739.f);
}
}
