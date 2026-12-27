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
