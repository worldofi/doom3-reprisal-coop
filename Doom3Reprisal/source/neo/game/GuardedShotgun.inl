// Guarded first-person actions. Work in the final view rig's local space,
// after the native clip (including a replacement model's own animation and
// offsets). All modules, lights and effects read these same transformed bones.
// No controller state or savegame fields: the clip clock is authoritative.
namespace {
struct GuardKey {
	float frame, dx, dy, dz, pitch, yaw, roll, reach, wrist;
};

float GuardRamp( float u ) {
	u=idMath::ClampFloat(0,1,u);
	return u*u*(3.f-2.f*u);
}

// Cubic Hermite with clamped tangents. Stop at local extrema, but carry
// velocity through the approach, the hand-off, and the catch.
template< int N >
GuardKey GuardSample( const GuardKey (&track)[N], float t ) {
	if ( t<=track[0].frame ) return track[0];
	if ( t>=track[N-1].frame ) return track[N-1];
	int i=1;
	while ( i<N-1 && t>track[i].frame ) ++i;
	const GuardKey &a=track[i-1], &b=track[i], &p=track[Max(0,i-2)], &q=track[Min(N-1,i+1)];
	const float span=b.frame-a.frame, u=(t-a.frame)/span;
	auto blend=[&](float GuardKey::*field) {
		const float d=b.*field-a.*field;
		const float lo=(a.*field-p.*field)*d<=0 ? 0 : (b.*field-p.*field)*span/(b.frame-p.frame);
		const float hi=(q.*field-b.*field)*d<=0 ? 0 : (q.*field-a.*field)*span/(q.frame-a.frame);
		return a.*field+d*GuardRamp(u)+u*(1-u)*((1-u)*lo-u*hi);
	};
	return GuardKey{t,blend(&GuardKey::dx),blend(&GuardKey::dy),blend(&GuardKey::dz),
		blend(&GuardKey::pitch),blend(&GuardKey::yaw),blend(&GuardKey::roll),
		blend(&GuardKey::reach),blend(&GuardKey::wrist)};
}

// Hold close to the right cheek. Transfer the weight to the pump,
// snap through two short strokes, then let the stock settle.
// The report, slide sound and spent shell stay on the original clip clock.
const GuardKey verticalCycle[]={
	{ 3,  12,-5,-4,-12,-5,0,0,0},
	{ 4,12.25f,-5.1f,-4.25f,-6,-5,2,.02f,2},
	{ 5,12.53f,-5.3f,-4.65f,-2,-6,4,.09f,6},
	{ 6,12.88f,-5.6f,-5.1f, 1,-6,5,.24f,13},
	{ 7,13.07f,-5.9f,-5.44f,-1,-7,3,.48f,20},
	{ 8,12.95f,-6.02f,-5.55f,-5,-8,0,.76f,26},
	{ 9,12.64f,-5.84f,-5.3f,-11,-9,-5,.94f,31},
	{10,12.14f,-5.47f,-4.65f,-21,-10,-11,1,33},
	{11,11.54f,-4.96f,-3.36f,-37,-10,-16,1,29},
	{12,11.06f,-4.51f,-1.59f,-57,-8,-21,1,23},
	{13,10.68f,-4.16f,.10f,-73,-6,-26,1,17},
	{13.8f,10.47f,-3.98f,1.08f,-81,-4,-29,1,13},
	{14.6f,10.34f,-3.89f,1.64f,-85,-3,-31,1,10},
	{15.3f,10.29f,-3.85f,1.88f,-86,-2,-32,1,9},
	{15.8f,10.32f,-3.85f,1.79f,-86,-2,-32,1,8},
	{16.3f,10.42f,-3.89f,1.27f,-87,-1,-33,1,7},
	{16.8f,10.58f,-3.94f,-.21f,-88,-1,-34,1,6},
	{17.25f,10.79f,-4.03f,-2.61f,-88,0,-34,1,6},
	{17.7f,11.02f,-4.16f,-4.56f,-87,0,-33,1,7},
	{18.15f,11.16f,-4.22f,-5.39f,-86,0,-32,1,8},
	{18.5f,11.19f,-4.23f,-5.51f,-85,-1,-32,1,10},
	{19.1f,11.08f,-4.17f,-5.18f,-84,-2,-32,1,11},
	{19.55f,10.93f,-4.05f,-4.32f,-84,-2,-33,1,10},
	{20,10.81f,-3.95f,-2.41f,-85,-1,-33,1,9},
	{20.5f,10.79f,-3.9f,-.38f,-86,-1,-32,1,10},
	{21.05f,10.93f,-3.94f,.84f,-84,-2,-31,1,12},
	{21.6f,11.2f,-4.06f,1.13f,-80,-4,-29,1,15},
	{22.2f,11.63f,-4.28f,.89f,-73,-6,-27,1,19},
	{22.85f,12.22f,-4.59f,.16f,-61,-8,-24,1,24},
	{23.45f,12.87f,-4.98f,-.94f,-46,-9,-20,.99f,26},
	{24.1f,13.59f,-5.36f,-2.58f,-29,-8,-16,.93f,25},
	{24.83f,14.18f,-5.52f,-4.35f,-16,-7,-12,.74f,22},
	{25.53f,14.63f,-5.45f,-5.65f,-7,-6,-7,.45f,17},
	{26.2f,15.05f,-5.23f,-6.47f,-2,-5,-3,.18f,9},
	{26.9f,15.51f,-5.07f,-6.85f,1,-5,0,.04f,3},
	{27.65f,16,-5,-6.8f,1,-5,1,0,0}
};

// Offsets relative to the stock on the 52-frame clip. Two separate
// settling beats, followed by a wrist recovery and a short closing snap.
const GuardKey twinCradle[]={
	{0,0,0,0,0,0,0,0,0},
	{2,.3f,-.1f,.14f,1,-1,1,0,0},
	{4,.8f,-.5f,0,2,-3,4,0,1},
	{6,1.8f,-1.1f,-.42f,5,-4,8,.01f,4},
	{9,3.8f,-1.8f,0,4,-3,14,.14f,12},
	{12,5.3f,-2.3f,.6f,1,-3,17,.51f,21},
	{13.6f,5.88f,-2.59f,.88f,-2,-3.6f,16.9f,.77f,27},
	{15,6.1f,-2.8f,1.08f,-3,-4,16,.91f,31},
	{16.55f,6.16f,-2.97f,1.34f,-4.5f,-4.1f,15.5f,.98f,35},
	{18,6,-3.1f,1.58f,-5,-4,15,1,37},
	{19.4f,5.72f,-3.19f,1.93f,-5.6f,-4.2f,14.4f,1,38},
	{20.25f,5.6f,-3.2f,2.04f,-5.1f,-4.5f,14,1,39},
	{21,5.67f,-3.27f,1.77f,-3.6f,-5,13,1,39},
	{21.95f,5.75f,-3.41f,1.46f,-2.1f,-5.2f,12,1,38},
	{23,5.5f,-3.6f,1.6f,-3,-5,11,1,37},
	{25,5.5f,-3.9f,1.7f,-3,-6,9,1,35},
	{27.5f,5.9f,-4.1f,1.9f,-2,-6,8,1,32},
	{29.6f,6.1f,-4,1.82f,-1,-5,9,1,26},
	{30.8f,6.35f,-3.9f,1.47f,1,-5,11,1,20},
	{32.3f,6.17f,-3.6f,1.65f,0,-4,12,1,23},
	{34.4f,6.16f,-3.17f,1.81f,-1,-3,15,1,19},
	{35.55f,6.37f,-2.92f,1.55f,1,-3,16,1,14},
	{36.7f,5.91f,-2.65f,1.75f,-2,-2,14,.98f,13},
	{38,5.35f,-2.45f,1.55f,-2,-1,12,.85f,11},
	{39.5f,4.52f,-2.27f,1.27f,-1,-1,9,.53f,8},
	{41,3.5f,-2.1f,.8f,0,-1,7,.14f,4},
	{42.5f,2.52f,-1.64f,.29f,2,-1,5,0,0},
	{44.7f,1.84f,-1.2f,-.59f,5,0,3,0,0},
	{46,1.24f,-.83f,.32f,-2.6f,0,1,0,0},
	{47.5f,.63f,-.39f,.08f,-.8f,0,-1.5f,0,0},
	{49,.25f,-.14f,-.09f,.53f,0,-.5f,0,0},
	{51,0,0,0,0,0,0,0,0}
};
}

void idWeapon::GuardedShotgunPose( const idDeclModelDef &rig, idJointMat *m, int now, const idAnimBlend *clip ) const {
	if ( lastArmWithdrawal<=0 || !clip || !SoulCubeChamberKey() ) return;
	const bool twin=!idStr::Icmp(weaponDef->GetName(),"weapon_shotgun_double");
	const int n=rig.Joints().Num();
	if ( n<4 || n>256 ) return;
	const int *parents=rig.JointParents();
	auto joint=[&](const char *name) {
		const jointInfo_t *j=rig.FindJoint(name);
		return j ? (int)j->num : -1;
	};
	const bool splitWrist=!twin && joint("Rwrist")>0 && joint("Rmiddle1")>0;
	const int left=supportArmJoint, right=joint("Rhand"), forearm=joint("Rloarm");
	const int upper=joint("Ruparm");
	const int gun=joint(twin?"gunbody":"body"), slide=joint("toob");
	const int shell=joint(twin?"shell1":"shell"), other=joint(twin?"shell2":"shelltwo");
	if ( left<1 || left>=n ) return;
	// Never traverse the bone tree for every vertex, or assume two models
	// use identical joint numbering. Split just the short view hierarchy.
	enum { FIXED, SUPPORT, HAND, ARM, WEAPON, SHELL };
	unsigned char part[256]={};
	for ( int i=1;i<n;++i ) {
		part[i]=parents[i]>=0?part[parents[i]]:FIXED;
		if ( i==left ) part[i]=SUPPORT;
		else if ( i==right ) part[i]=HAND;
		else if ( i==forearm || i==upper ) part[i]=ARM;
		else if ( i==gun ) part[i]=WEAPON;
		else if ( i==shell || i==other ) part[i]=SHELL;
	}
	const float w=GuardRamp(lastArmWithdrawal);
	const float reach=w*(1-w)*4;
	const idVec3 drop(-5*w-80*GuardRamp((w-.56f)/.44f),6*w+1.6f*reach,-18*w);
	for ( int i=1;i<n;++i ) if ( part[i]==SUPPORT ) m[i].SetTranslation(m[i].ToVec3()+drop);
	if ( gun<1 || right<1 || forearm<1 || clip->Length()<=0 ) return;

	const char *name=clip->AnimFullName();
	const float u=idMath::ClampFloat(0,1,clip->AnimTime(now)/float(clip->Length()));
	const bool firing=!idStr::Icmpn(name,"fire",4);
	const bool start=!idStr::Icmp(name,"reload_start");
	const bool cycle=!twin && slide>0 && firing;
	// A tube reload uses the unmodified two-hand clip with the shield stowed.
	// Only the post-shot cycle and the Doomstick cradle need a custom pose.
	if ( !cycle && !(twin && start) ) return;
	const float f=cycle ? 31*u : 51*u;
	const GuardKey key=cycle ? GuardSample(verticalCycle,f) : GuardSample(twinCradle,f);
	const idVec3 hub=m[cycle?slide:gun].ToVec3();
	idVec3 shift(key.dx,key.dy,key.dz);
	idMat3 action;
	if ( cycle ) {
		const float follow=w*GuardRamp((f-3)/6)*(1-GuardRamp((f-23.1f)/4.5f));
		if ( follow<=0 ) return;
		const idMat3 rest(0,-1,0, 0,0,1, -1,0,0);
		const idMat3 target=rest*idAngles(key.pitch,key.yaw,key.roll).ToMat3();
		idQuat delta;
		delta.Slerp(mat3_identity.ToQuat(),(m[slide].ToMat3().Transpose()*target).ToQuat(),follow);
		action=delta.ToMat3();
		// Follow the right rail at the top instead of crossing the visor.
		shift.y-=.81f*GuardRamp((f-9)/5)*(1-GuardRamp((f-22)/4));
		// These coordinates are already in view space. A replacement rig
		// may carry a large MD5 authoring offset (already applied by the animator).
		shift=(shift-hub)*follow;
	} else {
		shift*=w;
		action=idAngles(key.pitch*w,key.yaw*w,key.roll*w).ToMat3();
	}
	auto warped=[&](const idVec3 &p) {return hub+shift+(p-hub)*action;};
	const idVec3 grip=m[right].ToVec3();
	idVec3 palm=warped(grip);
	const float release=key.reach*w;
	// Plant the palm first. The three pump takes animate the wrist at
	// different angles to the forearm, even at their contact frame.
	idVec3 fore=grip-m[forearm].ToVec3();
	if ( fore.Normalize()<.01f ) return;
	const idMat3 restAxis=fore.ToMat3();
	const float lift=GuardRamp((-key.pitch-16)/42);
	const idMat3 foregrip=idAngles(twin?-9.f:-23.f-9*lift,twin?43.f:21.f+6*lift,key.wrist*.72f).ToMat3();
	idQuat turn;
	turn.Slerp(action.ToQuat(),(restAxis.Transpose()*foregrip).ToQuat(),release);
	idMat3 armTurn=turn.ToMat3();
	idMat3 hand=armTurn;
	const idMat3 carried=cycle ? m[slide].ToMat3()*action : mat3_identity;
	const idMat3 rail=idMat3(0,-1,0, 0,0,1, -1,0,0).Transpose()*carried;
	if ( cycle ) {
		// Transfer weight from the stock to the cupped palm. Keep its axis
		// in fore-end space through the reversal, independent of sleeve IK.
		const idMat3 bind=idQuat(-.604303f,-.530358f,.274233f,.527575f).ToMat3();
		const idMat3 support=idAngles(68,-5,0).ToMat3()*idAngles(0,0,splitWrist?8.f:22.f).ToMat3()*rail;
		// A split wrist uses a different bind pose. Keep its native
		// hand-to-stock orientation instead of assuming the retail glove.
		const idMat3 fromStock=m[gun].ToMat3().Transpose()*idMat3(0,-1,0, 0,0,1, -1,0,0);
		const idMat3 cradle=(splitWrist ? m[right].ToMat3()*fromStock : bind)*support;
		turn.Slerp(action.ToQuat(),(m[right].ToMat3().Transpose()*cradle).ToQuat(),release);
		hand=turn.ToMat3();
		// Follow the hand roll from the model's rest frame, then swing
		// the forearm back toward the elbow without twisting the wrist.
		const idMat3 bindArm=idQuat(.5247764f,.5635455f,.3549961f,.530098f).ToMat3();
		const idMat3 aim=splitWrist ? fromStock*support : bind.Transpose()*cradle;
		idVec3 natural=(splitWrist ? fore : idVec3(.9724f,.2076f,-.1084f))*aim;
		natural.Normalize();
		const idVec3 forward=foregrip[0];
		const idVec3 cross=forward.Cross(natural);
		const float dot=idMath::ClampFloat(-1.f,1.f,natural*forward);
		const float div=idMath::Sqrt(2.f+2.f*dot);
		const idMat3 swing=dot<-.9999f ? natural.ToMat3().Transpose()*forward.ToMat3() : idQuat(cross.x/div,cross.y/div,cross.z/div,div*.5f).ToMat3();
		const idMat3 drawn=(splitWrist ? aim : m[forearm].ToMat3().Transpose()*bindArm*aim)*swing;
		turn.Slerp(action.ToQuat(),drawn.ToQuat(),release);
		armTurn=turn.ToMat3();
	}
	const int thumb=joint("Rthumb3"), tip=joint((twin || splitWrist)?"Rmiddle2":"Rfings2");
	const idVec3 pinch=tip>0 && thumb>0 ? ((m[tip].ToVec3()+m[thumb].ToVec3())*.5f-grip)*hand : idVec3(2,1,.4f);
	// Shell positions and orientations are solved in the same frame as the
	// loading hand. Their joints are reused by the source clip for the next pair.
	idVec3 shells[2], goal=palm;
	idMat3 shellAxes[2];
	const int hinge=twin ? joint("gunbarrel") : -1;
	const bool carry=hinge>0 && shell>0 && other>0 && release>0;
	if ( cycle ) {
		// Seat the pad between the first two knuckles against the
		// lower edge. This also accounts for variations between fire takes.
		const int pad=joint(splitWrist?"Rmiddle1":"Rfings1");
		const idVec3 contact=pad>0 && tip>0 ? ((m[pad].ToVec3()+m[tip].ToVec3())*.5f-grip)*hand : pinch;
		const idVec3 seat=splitWrist ? idVec3(-1.06f,-1.55f,-2.04f) : idVec3(-.92f,-1.35f,-2.05f);
		goal=hub+shift+seat*rail-contact;
	} else if ( carry ) {
		const idVec3 low=hub+shift+idVec3(6,-6,-3.5f);
		const idMat3 axis=m[hinge].ToMat3()*action;
		const idVec3 breech=warped(m[hinge].ToVec3());
		// Coordinates in the native hinge frame at rest.
		const idMat3 seated(.115925f,.984601f,.130849f,-.056256f,.138034f,-.988829f,-.991664f,.107269f,.071392f);
		const idVec3 sockets[2]={idVec3(-.746f,2.070f,.933f), idVec3(.833f,2.081f,.870f)};
		const float raise=GuardRamp((f-24.5f)/5.1f);
		const float pull=GuardRamp((f-35.9f)/4.6f);
		const idMat3 tilt=idAngles(-21*(1-raise),18*(1-raise),14*(1-raise)).ToMat3();
		idVec3 inHand[2];
		for ( int i=0;i<2;++i ) {
			const int j=i ? other : shell;
			const float press=i ? GuardRamp((f-32)/3.6f) : GuardRamp((f-29)/1.82f);
			const idVec3 seat=breech+sockets[i]*axis;
			const idVec3 lead=seat+idVec3(0,.35f,-2.6f)*(1-press)*axis;
			const idVec3 carryStart=low+idVec3(sockets[i].x,0,0)*axis*tilt;
			inHand[i]=carryStart+(lead-carryStart)*raise+idVec3(1,-2.2f,1.6f)*(4*raise*(1-raise));
			const idVec3 source=warped(m[j].ToVec3());
			const idMat3 orientation=m[j].ToMat3()*action;
			if ( f<24.5f ) {
				// A short lift and two staggered parabolic arcs, kept clear
				// of the replacement pair during the hand-off.
				const float flight=GuardRamp((f-20.04f-.23f*i)/(4.02f-.23f*i));
				const float toss=w*flight;
				shells[i]=source+idVec3(-4.f-i,10.f+1.6f*i,1.f+i+6.6f*(1-flight))*toss;
				shellAxes[i]=orientation*idAngles((i?78.f:-56.f)*toss,18*toss,24*toss).ToMat3();
			} else {
				const float k=w*(1-GuardRamp((f-36)/2));
				shells[i]=source+(inHand[i]-source)*k;
				idQuat q;
				q.Slerp(orientation.ToQuat(),(seated*axis*tilt).ToQuat(),k);
				shellAxes[i]=q.ToMat3();
			}
		}
		const float cross=.5f-.25f*GuardRamp((f-28)/2)+.68f*GuardRamp((f-30.5f)/2.2f);
		const idVec3 pair=inHand[0]+(inHand[1]-inHand[0])*cross;
		// Roll the wrist clear of the receiver without losing thumb contact.
		const float settle=GuardRamp((f-27.4f)/2.3f);
		goal=pair+idVec3(-.74f,-.23f,-.14f)+idVec3(.38f,-.28f,.61f)*settle-pinch
			+idVec3(-1,-3.6f,-.7f)*pull;
	}
	palm+=(goal-palm)*release;
	if ( cycle ) palm+=idVec3(0,-2.1f,-1.5f)*(4*release*(1-release));
	// The original pump view mesh ends halfway down the sleeve. Extend
	// only its open end along the forearm, leaving the wrist and hand
	// fixed at their contact point even on a wide field of view.
	idMat3 sleeve=armTurn;
	if ( !twin && release>0 && (upper<0 || splitWrist) ) {
		idMat3 length=restAxis;
		length[0]*=1.f+(splitWrist?.22f:.76f)*release;
		sleeve=restAxis.Transpose()*length*armTurn;
	}
	for ( int i=1;i<n;++i ) {
		if ( part[i]==FIXED || part[i]==SUPPORT ) continue;
		// The guarded cycle ejects one physical shell by event. Hide the
		// two shell props of the independent reload hand during this cycle.
		if ( cycle && splitWrist && (i==shell || i==other) ) {
			m[i].SetTranslation(m[i].ToVec3()+idVec3(-90,0,-80)*w);
			continue;
		}
		if ( carry && (i==shell || i==other) ) {
			const int index=i==shell?0:1;
			m[i].SetTranslation(shells[index]);
			m[i].SetRotation(shellAxes[index]);
			continue;
		}
		const idVec3 p=m[i].ToVec3();
		const bool arm=part[i]==HAND || part[i]==ARM;
		const idMat3 &frame=part[i]==ARM?sleeve:part[i]==HAND?hand:action;
		const idVec3 pos=arm ? palm+(p-grip)*frame : warped(p);
		m[i].SetTranslation(pos);
		m[i].SetRotation(m[i].ToMat3()*frame);
	}

	// Flex only the digit chains, around their own knuckles. The thumb
	// trails the other fingers as the load settles, then opens on release.
	if ( release<=0 ) return;
	const idMat3 local=cycle ? foregrip : restAxis*armTurn;
	auto curl=[&](const char *base, float pitch, float yaw, float roll) {
		const int root=joint(base);
		if ( root<1 || part[root]!=HAND ) return;
		const idVec3 pivot=m[root].ToVec3();
		const idMat3 bend=local.Transpose()*idAngles(pitch,yaw,roll).ToMat3()*local;
		for ( int i=root;i<n;++i ) {
			if ( i!=root && (parents[i]<root || part[i]!=HAND) ) break;
			m[i].SetTranslation(pivot+(m[i].ToVec3()-pivot)*bend);
			m[i].SetRotation(m[i].ToMat3()*bend);
		}
	};
	if ( cycle ) {
		const float close=release*GuardRamp((f-7)/3.6f)*(1-GuardRamp((f-23.35f)/2.3f));
		const float open=release*(1-close);
		curl("Rfings1",0,-13*open,0);
		curl("Rfings2",0,-14*open,0);
		curl("Rindex",5*close,25*close,0);
		curl("Rindex1",0,17*close,0);
		curl("Rthumb1",6*close,-7*close,0);
	} else if ( carry ) {
		const float close=release*GuardRamp((f-20)/4.5f)*(1-GuardRamp((f-34.7f)/3));
		const float loose=close*(1-.76f*GuardRamp((f-27)/2.3f));
		const float press=release*GuardRamp((f-21)/5)*(1-GuardRamp((f-35.8f)/2.5f));
		if ( close>0 ) {
			curl("Rindex1",4*close,17*close,0);
			curl("Rindex2",0,16*close,0);
			curl("Rmiddle1",0,34*loose,0);
			curl("Rmiddle2",0,26*loose,0);
			curl("Rring1",-3*loose,42*loose,0);
			curl("Rring2",0,27*loose,0);
			curl("Rpinky1",-6*loose,48*loose,0);
			curl("Rpinky2",0,29*loose,0);
		}
		if ( press>0 ) curl("Rthumb1",17*press,-14*press,-4*press);
	}
}

// The marine's stock torso track reloads both shotguns like the tube gun.
// Drive the mirror from the same clock as the view rig, including partial
// shield raises and interrupted actions. Dimensions here are in body space.
void idWeapon::ShieldShotgunWorldPose( idVec3 &wrist, idAngles &tilt, idVec3 &slide ) {
	const bool twin = CanReloadBehindShield();
	const idAnimBlend *clip = animator.CurrentAnim( ANIMCHANNEL_ALL );
	if ( !clip || clip->Length() <= 0 ) return;
	const float u = idMath::ClampFloat( 0, 1, clip->AnimTime(gameLocal.time) / float(clip->Length()) );
	const bool firing = !idStr::Icmpn( clip->AnimFullName(), "fire", 4 );
	if ( firing ) {
		const float kick = GuardRamp( u * (twin ? 6.f : 18.f) ) *
		                   ( 1 - GuardRamp( u * (twin ? 1.3f : 5.f) - .28f ) );
		wrist += idVec3( -2.35f, -.55f, 1.5f ) * kick;
		tilt.pitch -= 12 * kick;
	}
	if ( !twin && firing ) {
		const float f = 31 * u;
		const GuardKey k = GuardSample( verticalCycle, f );
		const float follow = GuardRamp( (f-3)/6 ) * (1-GuardRamp( (f-23.1f)/4.5f ));
		// Move the glove up the fore-end, follow the slide through the
		// catch, and return to the grip before the clip blends out.
		const float up = follow * (k.pitch / -88.f);
		wrist += idVec3( 3.8f * k.reach - 2*up, -1.05f*k.reach, (k.dz+5)*follow + 2.4f*up );
		tilt.pitch += k.pitch * follow;
		tilt.yaw += k.yaw * .45f * follow;
		tilt.roll += k.roll * .36f * follow;
		// Lead with the elbow before crossing the rear grip on either pass.
		const float outside = GuardRamp( (f-2)/4 ) * (1-GuardRamp( (f-25.3f)/2.4f ));
		slide.Set( -3.2f*outside, -.85f*k.reach, 12.f*k.reach );
	} else if ( twin && !idStr::Icmp(clip->AnimFullName(), "reload_start") ) {
		const GuardKey k = GuardSample( twinCradle, 51*u );
		// Brace the stock outside the elbow. Both inserts are keyed to
		// the break action of the world mesh, not a second torso loop.
		wrist += idVec3( .63f*k.dx, .53f*k.dy, 1.35f*k.dz + 1.7f*k.reach );
		tilt.pitch += k.pitch * 1.45f;
		tilt.yaw += k.yaw * .55f;
		tilt.roll += k.roll * .72f;
		slide.Set( -1.5f*k.reach, -2.5f*k.reach, 5.7f*k.reach );
	}
	if ( twin ) slide.x -= 1.4f;
	if ( twin && worldModel.GetEntity() ) {
		// The imported clip changes the bind angle of the *rear* half.
		// Remove only that lateral step, keeping the hinge free to open.
		idAnimator *model = worldModel.GetEntity()->GetAnimator();
		const jointHandle_t body = model->GetJointHandle( "body" );
		idVec3 p;
		idMat3 axis;
		if ( body != INVALID_JOINT && model->GetJointTransform( body, gameLocal.time, p, axis ) && axis[0].z > .9f )
			tilt.yaw += 1.54f - RAD2DEG( idMath::ATan(axis[0].x,axis[0].z) );
	}
}
