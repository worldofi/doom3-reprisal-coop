// Doom 3 Reprisal. See COPYING.txt for the Doom 3 GPL license.
// Pose the current animation in model space. Nothing remains on the
// animator's joint-mod list when a wound, death or cutscene interrupts it.
namespace GroundCast {
static float Ramp(int t,int a,int b) {
	const float x=idMath::ClampFloat(0.f,1.f,(t-a)/float(b-a));
	return x*x*(3.f-2.f*x);
}
static idMat3 Swing(idVec3 a,idVec3 b) {
	if ( a.Normalize()<.001f || b.Normalize()<.001f ) return mat3_identity;
	idVec3 n=a.Cross(b);
	if ( n.Normalize()<.001f ) return mat3_identity;
	return idMat3(a,n,a.Cross(n)).Transpose()*idMat3(b,n,b.Cross(n));
}
struct Rig {
	idAnimator &anim;
	idJointMat *joint;
	const int *parent;
	int Find(const char *name) const { return anim.GetJointHandle(name); }
	idVec3 P(int j) const { return joint[j].ToVec3(); }
	void Turn(int j,const idMat3 &rot,const idVec3 &delta=vec3_origin) {
		if ( j<0 ) return;
		const idVec3 base=P(j);
		for ( int i=j;i<anim.NumJoints();++i ) {
			int k=i;
			while ( k>j ) k=parent[k];
			if ( k!=j ) continue;
			joint[i].SetTranslation(base+delta+(P(i)-base)*rot);
			joint[i].SetRotation(joint[i].ToMat3()*rot);
		}
	}
    // Only the world mesh is posed. The view rig, normal fist attacks and
    // cutscene animations retain their own poses. A small amount of stride
    // comes from the current locomotion cycle, not an independent clock.
    void RestArms(float blend, float walk, bool usingLeft) {
        for(int side:{1,-1}) {
            const bool left=side>0;
            if(left && usingLeft)continue;
            const int a=Find(left?"Luparm":"Ruparm");
            const int b=Find(left?"Lloarm":"Rloarm");
            const int c=Find(left?"Lhand":"Rhand");
            if(a<0 || b<0 || c<0)continue;
            const int knee=Find(left?"Lloleg":"Rloleg");
            const float stride=knee<0?0.f:idMath::ClampFloat(-6,6,-P(knee).x*.51f)*walk;
            const float length=(P(b)-P(a)).Length()+(P(c)-P(b)).Length();
            const idVec3 hang=P(a)+idVec3(2.2f+stride,side*3.35f,-length*.968f+.11f*idMath::Fabs(stride));
            idVec3 target;
            target.Lerp(P(c),hang,blend);
            Reach(a,b,c,target,idVec3(-1.f,.42f*side,-.23f),blend);
            const int f=Find(left?"Lfings1":"Rfings1");
            if(f>=0){
                idVec3 palm=P(f)-P(c),aim;
                aim.Lerp(palm,idVec3(.2f,-.1f*side,-1.f)*palm.Length(),blend);
                Turn(c,Swing(palm,aim));
            }
        }
    }

    // Only the upper body leaves the scripted motion. Feet, chair, held
    // equipment and the script's original focus stay under map control.
    void Window(const idDict &s,int now) {
        const int t=now-s.GetInt("rp_pane_start");
        const bool peer=s.GetBool("rp_pane_peer");
        const int stop=peer?1850:Min(4700,Max(2900,s.GetInt("rp_reply_end")-s.GetInt("rp_pane_start")+125));
        if(t<0 || t>=stop)return;
        const float glance=Ramp(t,22,341)*(1-Ramp(t,stop-548,stop));
        const float torso=Ramp(t,87,554)*(1-Ramp(t,stop-626,stop-61));
        const float flinch=Ramp(t,0,96)*(1-Ramp(t,110,391));
        const int second=now-s.GetInt("rp_pane_again","-5000");
        const float shake=Ramp(second,52,216)-2*Ramp(second,216,416)+Ramp(second,416,662);
        const float nod=Ramp(t,463,648)*(1-Ramp(t,648,933));
        const float yaw=s.GetFloat("rp_pane_yaw"),pitch=s.GetFloat("rp_pane_pitch");
        const float spread=peer?.70f:1.f;
        const float lean=(yaw<0?-1.f:1.f)*spread;
        const float trunk=spread*idMath::ClampFloat(-57,57,.39f*yaw);
        const float neck=spread*idMath::ClampFloat(-71,71,yaw-.39f*yaw);
        Turn(Find("Waist"),idAngles(-3.8f*torso-4.f*flinch,.42f*trunk*torso,2.1f*lean*torso).ToMat3());
        Turn(Find("Chest"),idAngles(-2.f*torso-3.f*flinch,.58f*trunk*torso,1.3f*lean*flinch).ToMat3());
        // Lift the gaze away from a terminal before turning to the glass.
        // Split the turn between the neck and skull on the human rig.
        const bool seated=s.GetBool("rp_pane_desk");
        const int base=Find("neckcontrol");
        if(base>=0)Turn(base,idAngles((seated?-13.f:-5.f)*glance,.32f*neck*glance,0).ToMat3());
        Turn(Find("headcontrol"),idAngles((pitch-(seated?12.f:6.f))*glance+9.f*nod-4.f*flinch,
            ((base>=0?.68f:1.f)*neck+9.f*shake)*glance,-5.f*lean*glance+2.f*nod).ToMat3());
    }

    // Ease the hips down after the step. The hands brace against the
    // thighs and the knees move ahead of the boots as the weight settles.
    void Sit(float surface,int t,float yaw,float pitch) {
        const int root=Find("Body2"),l=Find("Lupleg"),r=Find("Rupleg");
        if(root<0 || l<0 || r<0)return;
        const float turn=Ramp(t,115,594),sink=Ramp(t,404,885);
        const float rest=Ramp(t,238,791),lead=Ramp(t,292,586)*(1-Ramp(t,654,1020));
        const float weight=Ramp(t,695,834)*(1-Ramp(t,838,1026));
        const idVec3 hip0=.5f*(P(l)+P(r));
        const idVec3 hip(-.75f,0,surface+4.6f);
        Turn(root,mat3_identity,(hip-hip0)*sink+idVec3(3.2f*lead,0,-.7f*weight));
        Turn(Find("Waist"),idAngles(14.f*lead+4.f*sink,yaw*.18f*sink,0).ToMat3());
        Turn(Find("headcontrol"),idAngles(-6.f*lead+(.53f*pitch-6.f)*sink,yaw*.57f*sink,0).ToMat3());
        for(int side:{1,-1}) {
            const bool left=side>0;
            const int a=left?l:r,b=Find(left?"Lloleg":"Rloleg"),c=Find(left?"Lankle_r":"Rankle_r");
            if(b<0 || c<0)continue;
            const float stride=Ramp(t,left?215:310,left?730:795);
            const idMat3 ankle=joint[c].ToMat3();
            idVec3 foot;
            foot.Lerp(P(c),idVec3(left?20.5f:17.2f,side*9.5f,3.55f),stride);
            foot.z+=3.8f*stride*(1.f-stride);
            if(stride>0) {
                Reach(a,b,c,foot,idVec3(1,.17f*side,.25f),stride);
                Turn(c,joint[c].ToMat3().Transpose()*ankle);
            }
            const int shoulder=Find(left?"Luparm":"Ruparm"),elbow=Find(left?"Lloarm":"Rloarm");
            const int hand=Find(left?"Lhand":"Rhand");
            if(shoulder<0 || elbow<0 || hand<0)continue;
            const idVec3 old=P(hand);
            idVec3 to;
            to.Lerp(old,P(shoulder)+idVec3(7,side*3,-17),turn);
            to.Lerp(to,P(b)+idVec3(-5.4f,side*.32f,4.35f+lead),rest);
            const float relax=Ramp(t,103,672);
            Reach(shoulder,elbow,hand,to,idVec3(-.72f,.81f*side,-.66f),relax);
            const int digit=Find(left?"Lfings1":"Rfings1");
            const int index=Find(left?"Lindex1":"Rindex1");
            if(digit>=0 && index>=0 && rest>0) {
                // Both the knuckles and the index finger define the wrist.
                // Keep each thumb on the inside with the palm on the thigh.
                idVec3 x=P(digit)-P(hand),z=x.Cross(P(index)-P(hand));
                if(x.Normalize()<.01f || z.Normalize()<.01f)continue;
                idVec3 dx(.96f,-side*.18f,-.22f),dz=dx.Cross(idVec3(0,-side,-.06f));
                dx.Normalize();dz.Normalize();
                const idMat3 delta=idMat3(x,z.Cross(x),z).Transpose()*idMat3(dx,dz.Cross(dx),dz);
                idQuat q;
                q.Slerp(mat3_identity.ToQuat(),delta.ToQuat(),rest);
                // Roll the forearm about its long axis so the wrist doesn't
                // collapse when a weapon grip opens into a palm-down pose.
                const idMat3 wrist=q.ToMat3();
                idVec3 axis=P(hand)-P(elbow);
                if(axis.Normalize()>.01f) {
                    idVec3 from=axis.Cross(z),to=axis.Cross(z*wrist);
                    if(from.Normalize()>.12f && to.Normalize()>.12f){
                        const idMat3 twist=idMat3(axis,from,axis.Cross(from)).Transpose()*idMat3(axis,to,axis.Cross(to));
                        idQuat shared;
                        shared.Slerp(mat3_identity.ToQuat(),twist.ToQuat(),.72f);
                        const idMat3 roll=shared.ToMat3();
                        Turn(elbow,roll);
                        Turn(hand,roll.Transpose()*wrist);
                        continue;
                    }
                }
                Turn(hand,wrist);
            }
        }
    }

    // Helmeted guard in Marine Command Access. Preserve his existing torso,
    // breathing, rifle attachment, speech and gaze. Seat the pelvis, bend
    // both knees outwards and plant the boots in front of the bench.
    void Bench(float height) {
        const int body=Find("Body2"),l=Find("Lupleg"),r=Find("Rupleg");
        if(body<0 || l<0 || r<0)return;
        const idVec3 hips=.5f*(P(l)+P(r));
        Turn(body,mat3_identity,idVec3(-6.f,0.f,25.9f-height)-hips);
        for(int side:{1,-1}) {
            const bool left=side>0;
            const int a=left?l:r,b=Find(left?"Lloleg":"Rloleg"),c=Find(left?"Lankle_r":"Rankle_r");
            if(b<0 || c<0)continue;
            const idMat3 ankle=joint[c].ToMat3();
            Reach(a,b,c,idVec3(left?15.f:12.4f,side*9.1f,4.35f-height),idVec3(1,.21f*side,.22f),1);
            Turn(c,joint[c].ToMat3().Transpose()*ankle);
        }
    }

	// Keep the full leg and arm lengths. The pole steers the elbow outside
	// the chest, and keeps each knee on its original side of the foot.
	void Reach(int a,int b,int c,idVec3 target,idVec3 pole,float blend) {
		const idVec3 start=P(a),mid=P(b),end=P(c);
		const float l=(mid-start).Length(),r=(end-mid).Length();
		idVec3 ray=target-start;
		const float span=ray.Normalize();
		if ( l<1 || r<1 || span<.01f ) return;
		const float d=idMath::ClampFloat(idMath::Fabs(l-r)+.05f,l+r-.05f,span);
		idVec3 elbow=(mid-start)*(1-blend)+pole*blend;
		elbow-=ray*(elbow*ray);
		if ( elbow.Normalize()<.001f ) return;
		const float x=(l*l-r*r+d*d)/(2*d);
		const idVec3 aim=ray*x+elbow*idMath::Sqrt(Max(0.f,l*l-x*x));
		Turn(a,Swing(mid-start,aim));
		Turn(b,Swing(P(c)-P(b),start+ray*d-P(b)));
	}
#include "SquadPose.inl"
    // Acknowledge a friendly without replacing the map's locomotion track.
    // Keep the gun in its carrying hand. A turn of the chest precedes
    // shoulder lift, elbow extension and finally rotation of the palm.
    void Reply(const idDict &s,int now) {
        const int t=now-s.GetInt("rp_react_time");
        const int code=s.GetInt("rp_react");
        const bool armed=s.GetBool("rp_armed_npc"),seated=s.GetBool("rp_sitting_npc");
        const bool salute=code==Station::ReturnSalute, gift=code==Station::Accept;
        const bool surrender=code==Station::HandsUp;
        const bool jolt=code==Station::Flinch || code==Station::Shy;
        const int length=gift?2600:surrender?3080:salute?1550:1740;
        if(t<0 || t>=length)return;
        const float glance=Ramp(t,0,jolt?119:287)*(1-Ramp(t,length-418,length));
        const float flinch=jolt?Ramp(t,1,118)*(1-Ramp(t,175,708)):0.f;
        const float weight=Ramp(t,76,412)*(1-Ramp(t,length-538,length-36));
        const float check=Ramp(t,157,514)*(1-Ramp(t,704,1040));
        const float nod=Ramp(t,506,673)*(1-Ramp(t,702,989));
        const float yaw=s.GetFloat("rp_react_yaw");
        if(!seated && (jolt || surrender)){
            // Shift weight to the back leg without moving the NPC's
            // collision hull off a platform or out of a scripted mark.
            const float distance=(surrender?2.36f:3.85f)*weight;
            const int hip=Find("Body2");
            const int l=Find("Lankle_r"),r=Find("Rankle_r");
            if(hip>=0 && l>=0 && r>=0){
                const idVec3 feet[2]={P(l),P(r)};
                Turn(hip,mat3_identity,idVec3(-distance,.51f*weight,-1.2f*weight));
                for(int i:{0,1}){
                    const int a=Find(i?"Rupleg":"Lupleg"),b=Find(i?"Rloleg":"Lloleg");
                    if(a<0 || b<0)continue;
                    const float step=i?Ramp(t,90,232)*(1-Ramp(t,232,452)) +
                        Ramp(t,length-482,length-302)*(1-Ramp(t,length-302,length-106)):0;
                    Reach(a,b,i?r:l,feet[i]+idVec3(i?-distance:0,0,2.1f*step),idVec3(1,i?-.19f:.19f,.13f),weight);
                }
            }
        }
        Turn(Find("Waist"),idAngles((gift?5.f:-2.f)*weight-4.f*flinch,.24f*yaw*weight,2.f*flinch).ToMat3());
        Turn(Find("Chest"),idAngles(-7.f*flinch+(surrender?-4:0)*weight,.24f*yaw*weight,3.f*flinch).ToMat3());
        Turn(Find("headcontrol"),idAngles(7.f*nod-10.f*flinch+(gift?11.f:0.f)*check,.41f*yaw*glance+
            (code==Station::Protest?8.f*idMath::Sin(t*.014f)*weight:0),-6.f*flinch).ToMat3());
        for(int side:{1,-1}){
            const bool left=side>0;
            if((armed || gift || salute || code==Station::Protest) && !left)continue;
            const int a=Find(left?"Luparm":"Ruparm"),b=Find(left?"Lloarm":"Rloarm"),c=Find(left?"Lhand":"Rhand");
            if(a<0 || b<0 || c<0)continue;
            const int delay=left?0:67;
            const float reach=Ramp(t,41+delay,(jolt?236:salute?457:539)+delay)*(1-Ramp(t,length-535+delay,length-15));
            if(reach<=0)continue;
            const float ripple=Ramp(t,496,756)*(1-Ramp(t,756,1068));
            const float out=Ramp(t,37,278)*(1-Ramp(t,281,479));
            const float take=Ramp(t,413,649)*(1-Ramp(t,856,1392));
            const float breathe=idMath::Sin(t*.007f+.45f*side);
            idVec3 target,dir;
            if(salute) {
                target.Set(4.65f+3.4f*out,side*(1.9f+4.5f*out),7.8f-2.f*out+.23f*nod);
                dir.Set(-.55f,-side*.82f,.34f);
            } else if(gift) {
                target.Set(10.f+9.f*take,-2.14f+1.6f*take,-10.7f+7.5f*take+3.1f*ripple-6.5f*Ramp(t,1600,2065));
                dir.Set(.6f,-.79f,.06f);
            } else if(surrender){
                target.Set(4.2f+.62f*breathe,side*(7.6f+.46f*breathe),6.2f+1.3f*ripple+.28f*breathe);
                dir.Set(-.13f,side*.11f,1);
            } else if(jolt){
                target.Set(9.86f-3.f*flinch,side*1.1f-3.1f,2.1f-4.f*ripple+2.6f*flinch);
                dir.Set(.24f,-.62f*side,.83f);
            } else {
                target.Set(15.4f+3.45f*ripple,side*.6f,-2.1f+1.05f*ripple);
                dir.Set(.16f,-.24f*side,.98f);
            }
            idVec3 point;
            point.Lerp(P(c),P(a)+target,reach);
            Reach(a,b,c,point,idVec3(.2f,side*(salute?1.32f:.61f),salute?-.42f:-1.f),reach);
            int digit=Find(left?"Lindex1":"Rindex1");
            if(digit>=0){
                const idVec3 line=P(digit)-P(c);
                dir.Normalize();
                idVec3 lead;
                lead.Lerp(line,dir*line.Length(),reach);
                Turn(c,Swing(line,lead));
                if(!gift){
                    for(int i:{digit,Find(left?"Lfings1":"Rfings1")}) {
                        if(i<0)continue;
                        const int j=i==digit?Find(left?"Lindex2":"Rindex2"):Find(left?"Lfings2":"Rfings2");
                        if(j<0)continue;
                        idVec3 tip;tip.Lerp(P(j)-P(i),dir*(P(j)-P(i)).Length(),reach*.86f);
                        Turn(i,Swing(P(j)-P(i),tip));
                    }
                }
            }
        }
    }

	void Smash(int t) {
		enum Bone { BODY,WAIST,NECK,UP,LOW,FIST,TIP,LEFT,LU,LL,LA,RU,RL,RA,NUM };
		const char *const names[NUM]={"body","waist","neck","ruparm","rloarm","rhand","rmiddle1",
			"luparm","lupleg","lloleg","lankle","rupleg","rloleg","rankle"};
		int j[NUM];
		for ( int i=0;i<NUM;++i ) if ( (j[i]=Find(names[i]))<0 ) return;
		const float gather=Ramp(t,0,216)*(1-Ramp(t,211,488));
		const float raise=Ramp(t,102,633)*(1-Ramp(t,700,945));
		const float down=Ramp(t,680,952)*(1-Ramp(t,1130,1620));
		const float snap=Ramp(t,876,952)*(1-Ramp(t,952,1135));
		const float arc=Ramp(t,666,810)*(1-Ramp(t,810,949));
		const float open=Ramp(t,66,536)*(1-Ramp(t,1130,1620));
		if ( gather+open<.0001f ) return;
		const idVec3 feet[2]={P(j[LA]),P(j[RA])};
		const idMat3 ankles[2]={joint[j[LA]].ToMat3(),joint[j[RA]].ToMat3()};
		Turn(j[BODY],mat3_identity,idVec3(3*down-3*gather,1.8f*raise-1.6f*down,-5*gather-17*down-2*snap));
		for ( int i=0;i<2;++i ) {
			int a=j[i?RU:LU],b=j[i?RL:LL],c=j[i?RA:LA];
			const idVec3 bend=P(b)-P(a);
			Reach(a,b,c,feet[i],bend,0);
			Turn(c,joint[c].ToMat3().Transpose()*ankles[i]);
		}
		Turn(j[WAIST],idAngles(11*gather-15*raise+63*down+4*snap,17*down-19*raise,8*raise-11*down).ToMat3());
		Turn(j[NECK],idAngles(10*raise-33*down,13*raise-13*down,3*down).ToMat3());
		Turn(j[LEFT],idAngles(-27*raise-44*down,-18*raise-23*down,-22*down).ToMat3());
		const idVec3 shoulder=P(j[UP]);
		const idVec3 highest=shoulder+idVec3(4,-17,36);
		// Blend toward the floor before releasing the wrist. The back-swing
		// stays low instead of retracing the overhead arc.
		const float strike=Ramp(t,754,947);
		const idVec3 floor(43+1.5f*snap,-17.f,12.f-1.1f*snap);
		const float press=strike*(1-Ramp(t,1095,1565));
		const idVec3 goal=P(j[FIST])+(highest-P(j[FIST]))*(open*(1-strike))+
		                  (floor-P(j[FIST]))*press+idVec3(32,-3,-4)*arc;
		Reach(j[UP],j[LOW],j[FIST],goal,idVec3(-16,-32,7*down),open);
		const float close=Ramp(t,606,945)*(1-Ramp(t,1100,1500));
		if ( close>.001f ) {
			const idVec3 knuckle=P(j[TIP])-P(j[FIST]);
			Turn(j[FIST],Swing(knuckle,knuckle*(1-close)+idVec3(4,1,-9)*close));
		}
	}
	void Lift(int t) {
		const float lift=Ramp(t,0,628)*(1-Ramp(t,834,1020));
		const float land=Ramp(t,886,1010)*(1-Ramp(t,1020,1255));
		const float snap=Ramp(t,1080,1330)*(1-Ramp(t,1370,1565));
		Turn(Find("FrontLegs"),idAngles(-44*lift+3*land,0,0).ToMat3(),idVec3(0,0,6*lift));
		Turn(Find("FrontShoulders"),idAngles(-36*lift,0,0).ToMat3());
		Turn(Find("Waist"),idAngles(-11*lift+9*land+14*snap,9*lift-8*snap,0).ToMat3());
		for ( int i=0;i<2;++i ) {
			const float side=i?-1.f:1.f;
			Turn(Find(i?"Ruparm":"Luparm"),idAngles(-67*lift-64*snap,side*(15*lift-21*snap),-side*20*lift).ToMat3());
			Turn(Find(i?"Rloarm":"Lloarm"),idAngles(-22*lift-13*snap,0,0).ToMat3());
		}
	}
};
}
