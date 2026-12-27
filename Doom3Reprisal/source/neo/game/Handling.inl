// Distances use the view pivot, not the projectile muzzle. These profiles
// never change firing vectors, player bounds, rate of fire, or weapon spread.
namespace carryMotion {
struct Profile { float reach,inward,drop,pitch,yaw,cant,sway; };
static const Profile profile[MAX_WEAPONS]={
	{0, .28f,.74f, 4,  1, -6,1.3f}, // unarmed
	{19,.82f,1.35f,13, 6,-18,1.27f},
	{32,1.12f,1.42f,7, 12,-14,.88f},
	{28,.84f,1.07f,8, 10,-13,1.09f},
	{35,1.21f,1.68f,6,6,-9,.71f},
	{14,.56f,1.31f,8, 1, -6,1.21f},
	{31,1.05f,1.24f,6,9,-11,.92f},
	{37,1.34f,1.46f,5,7,-8,.70f},
	{38,1.43f,1.85f,6,5,-6,.62f},
	{13,.36f,.91f,5,2,-5,.81f},
	{35,1.46f,1.07f,4,10,-16,.84f},
	{18,.67f,1.22f,12,4,-12,1.05f},
	{0,0,0,0,0,0,0},
	{32,1.16f,1.51f,9,10,-19,.87f},
	{25,.92f,1.62f,4,9,-21,1.07f},
	{36,1.36f,1.23f,6,14,-15,.93f}
};
}
// Sample in view coordinates. The wrist column keeps the world shield and
// forearm together, including in mirrors. None of these poses turns the aim.
static MeleePoseKey BreakMotion( int age, float side ) {
	if ( age < 0 || age >= 525 ) return {0,vec3_origin,vec3_origin,vec3_origin};
	static const MeleePoseKey track[] = {
		{0,   vec3_origin, vec3_origin, vec3_origin},
		{32,  idVec3(-.72f,.22f,.16f), idVec3(-2,2,2), idVec3(-.6f,.2f,.25f)},
		{82,  idVec3(-1.6f,2.7f,.5f), idVec3(-10,16,13), idVec3(-2.6f,1.8f,.55f)},
		{138, idVec3(-1.2f,4.7f,-1.7f), idVec3(-3,24,21), idVec3(-3,3.8f,-1)},
		{215, idVec3(-.3f,3.2f,-3.3f), idVec3(10,15,12), idVec3(-2.1f,2,-2.5f)},
		{308, idVec3(.2f,.9f,-1.3f), idVec3(5,3,-2), idVec3(-.5f,.5f,-1.1f)},
		{393, idVec3(.12f,-.21f,.28f), idVec3(-1,-2,-2), idVec3(.2f,-.15f,.2f)},
		{486, vec3_origin,vec3_origin,vec3_origin},
		{525, vec3_origin,vec3_origin,vec3_origin}
	};
	MeleePoseKey key=SampleMeleeTrack(track,float(age));
	key.grip.y *= 1.f+.25f*side;
	key.tilt.z *= 1.f+.37f*side;
	key.wrist.y *= 1.f+.25f*side;
	return key;
}

void idPlayer::ApplyHandling( idVec3 &position, idMat3 &orientation, bool left ) {
	const int now=gameLocal.time;
	handling_t &h=handling;
	const auto &style=carryMotion::profile[idMath::ClampInt(0,MAX_WEAPONS-1,currentWeapon)];
	idWeapon *gun=weapon.GetEntity();
	if ( !gun || health<=0 || spectating || privateCameraView || gameLocal.inCinematic || hiddenWeapon || objectiveSystemOpen ) {
		h.look=-1;
		h.run=h.velocity=h.obstruction=h.desired=0; h.nextTrace=0;
		return;
	}
	const bool busy=now<meleeEndTime || quickStart>=0 || gun->IsReloading() || gun->IsInspecting() ||
	                currentWeapon!=idealWeapon || shieldGuard || gun->AxeSwingActive() || weaponGone;
	const bool action=busy || now-h.fired<210 || (usercmd.buttons&(BUTTON_ATTACK|BUTTON_6|BUTTON_ZOOM));
	const bool running=AI_RUN && xyspeed>90 && physicsObj.HasGroundContacts() && !physicsObj.OnLadder();
	// Advance a damped grip once per tick, including when both hands draw.
	if ( h.tick!=now ) {
		const float dt=idMath::ClampFloat(0,.067f,MS2SEC(now-h.tick));
		h.tick=now;
		const bool clear=busy || h.look>=0 || ActiveGui() || !style.reach || noclip || pm_thirdPerson.GetBool();
		if (h.carrySlot!=currentWeapon) { h.carrySlot=currentWeapon; h.nextTrace=0; h.desired=0; }
		const idVec3 aim=firstPersonViewAxis[0];
		if(clear) {h.desired=0; h.nextTrace=0;}
		else if(now>=h.nextTrace || aim*h.lastAim<.962f) {
			// One small forward hull shared by both hands. Never trace bodies.
			trace_t tr; const idVec3 eye=GetEyePosition();
			const idBounds probe(idVec3(-2,-2,-3),idVec3(2,2,1));
			const float range=style.reach+7;
			gameLocal.clip.TraceBounds(tr,eye,eye+aim*range,probe,CONTENTS_SOLID|CONTENTS_MOVEABLECLIP,this);
			h.desired=tr.fraction>=1?0:PoseEase((1-tr.fraction)*range/(style.reach*.64f));
			h.nextTrace=now+(h.desired>.01f || xyspeed>70?37:80); h.lastAim=aim;
		}
		h.obstruction+=(h.desired-h.obstruction)*(1-idMath::Exp(-dt*(clear?32.f:h.desired>h.obstruction?24.f:14.f)));

		const float target=running && !action ? idMath::ClampFloat(0.f,1.f,(xyspeed-90.f)/130.f) : 0.f;
		const float spring=action?44.f:21.f;
		const float d=h.run-target;
		const float v=h.velocity+spring*d;
		const float decay=idMath::Exp(-spring*dt);
		h.run=target+(d+v*dt)*decay;
		h.velocity=(h.velocity-spring*v*dt)*decay;
		if ( h.look>=0 && h.leave<0 && (action || running || h.slot!=currentWeapon || ActiveGui()) ) h.leave=now;
		if ( h.look>=0 && (now-h.look>=2360 || (h.leave>=0 && now-h.leave>=135)) ) h.look=-1;
	}
	const float sign=left?-1.f:1.f;
	const float two=dualSlot>=0?.58f:1.f;
	const float clearance=HasSecurityShieldEquipped() || SoulCubeOffhandPresented()?.58f:1.f;
	idVec3 shift=vec3_origin, tilt=vec3_origin;
	if ( h.run>.001f ) {
		// Inertia lags the foot plant. The outside hand leads for a half-step,
		// with a small recovery after the heel touches the floor.
		const float phase=(bobCycle&255)*(idMath::TWO_PI/256.f);
		const float stride=idMath::Sin(phase-.37f)*(left?-1.f:1.f);
		const float dip=idMath::Cos(phase*2-.55f),heel=idMath::Sin(phase*4-.44f);
		const float travel=style.sway*(.71f+.29f*h.run);
		const float blend=h.run*(1-.63f*h.obstruction);
		const float paired=dualSlot>=0?.51f:1.f;
		shift+=idVec3(-style.inward+(.24f*stride-.11f*dip)*travel,
		              paired*(.74f-.54f*stride*travel),-style.drop+(.25f*dip-.08f*heel+.22f*stride)*travel)*blend;
		tilt+=idVec3(style.pitch+travel*(.87f*dip+.47f*stride),style.yaw*paired+1.94f*stride*travel,
		              style.cant+travel*(2.2f*stride-.81f*dip))*blend;
	}
	if(h.obstruction>.002f) {
		const float f=h.obstruction, longGun=style.reach>=26?1.f:.62f;
		const float tuck=(dualSlot>=0 || HasSecurityShieldEquipped())?.46f:1.f;
		shift+=idVec3(-2.87f*longGun,.48f*tuck,-.32f*longGun)*f;
		tilt+=idVec3(-12.2f,15.f*tuck,-12.5f)*longGun*f;
	}
	const float draw=float(now-h.drawn);
	if ( draw>=0 && draw<510 ) {
		const float lift=PoseEase(draw/147.f)*(1.f-PoseEase((draw-142)/197.f));
		const float settle=PoseEase((draw-244)/102.f)*(1.f-PoseEase((draw-348)/162.f));
		shift+=idVec3(-.86f,.49f*h.side,-.91f)*lift+idVec3(.25f,-.15f*h.side,.29f)*settle;
		tilt+=idVec3(3.2f,3.f*h.side,-6.1f*h.side)*(lift-.29f*settle);
	}
	const float relax=float(now-h.finish);
	if ( relax>=0 && relax<460 && now>=meleeEndTime ) {
		const float settle=PoseEase(relax/98.f)*(1.f-PoseEase((relax-98.f)/280.f));
		const float lift=PoseEase((relax-245)/118.f)*(1.f-PoseEase((relax-363)/97.f));
		shift+=idVec3(-.61f,1.24f*h.finishSide,-.84f)*(settle-.2f*lift);
		tilt+=idVec3(3.7f,-2.6f*h.finishSide,6.3f*h.finishSide)*(settle-.31f*lift);
	}
	const int kick=now-meleeEndTime;
	if ( kick>=0 && kick<252 && meleeStartTime>=0 ) {
		const float rest=PoseEase(kick/78.f)*(1.f-PoseEase((kick-78)/174.f));
		shift+=idVec3(.21f,-.28f,.42f)*rest;
		tilt+=idVec3(-1.73f,.47f,2.2f)*rest;
	}
	if ( now>=h.broken && now-h.broken<525 ) {
		const MeleePoseKey impact=BreakMotion(now-h.broken,h.breakSide);
		shift+=idVec3(.31f*impact.grip.x,-.19f*impact.grip.y,.25f*impact.grip.z);
		tilt+=idVec3(.24f*impact.tilt.x,-.14f*impact.tilt.y,-.32f*impact.tilt.z);
	}
	if (!left && gun->IsReloading() && !DualWielding()) {
		const int stop=gun->spawnArgs.GetInt("rp_last_end");
		const int start=gun->spawnArgs.GetInt("rp_last_begin");
		if ( now>=start && now<stop && stop>start ) {
			// A look down at the empty mag and an extra palm check at lock-up.
			// Use playback time, so neither the ammo event nor the sound needs retiming.
			const float t=float(now-start)/float(stop-start);
			const float turn=PoseEase(t/.24f)*(1.f-PoseEase((t-.36f)/.22f));
			const float seat=PoseEase((t-.62f)/.085f)*(1.f-PoseEase((t-.705f)/.115f));
			const float check=PoseEase((t-.76f)/.085f)*(1.f-PoseEase((t-.845f)/.155f));
			shift+=idVec3(-.44f,.67f,.06f)*turn+idVec3(.29f,.08f,.52f)*(seat-.39f*check);
			tilt+=idVec3(3.2f,4.7f,9.3f)*turn+idVec3(-2.f,-.62f,-2.f)*(seat-.61f*check);
		}
	}
	if ( h.look>=0 ) {
		// Lower, lift to the eye line, turn the near side into the light,
		// hesitate, roll across the grip, then settle back on the sights.
		static const MeleePoseKey track[] = {
			{0,vec3_origin,vec3_origin,vec3_origin},
			{90,idVec3(.3f,0,-.55f),idVec3(2,-1,-3),vec3_origin},
			{255,idVec3(-.54f,1,1.21f),idVec3(-6,8,7),vec3_origin},
			{480,idVec3(-1.7f,2.1f,2.6f),idVec3(-12,23,31),vec3_origin},
			{654,idVec3(-1.55f,1.95f,2.42f),idVec3(-11,21,28),vec3_origin},
			{982,idVec3(-1.42f,1.75f,2.37f),idVec3(-9,18,25),vec3_origin},
			{1170,idVec3(-.76f,1.42f,1.62f),idVec3(-3,9,7),vec3_origin},
			{1420,idVec3(-1.24f,2.55f,2.11f),idVec3(-9,-12,-29),vec3_origin},
			{1600,idVec3(-1.62f,2.84f,2.42f),idVec3(-12,-14,-32),vec3_origin},
			{1810,idVec3(-1.39f,2.7f,2.37f),idVec3(-11,-12,-29),vec3_origin},
			{2030,idVec3(-.55f,1.4f,.42f),idVec3(-2,-3,-9),vec3_origin},
			{2180,idVec3(.22f,-.11f,-.27f),idVec3(1,1,2),vec3_origin},
			{2320,vec3_origin,vec3_origin,vec3_origin},
			{2360,vec3_origin,vec3_origin,vec3_origin}
		};
		const MeleePoseKey pose=SampleMeleeTrack(track,float(now-h.look));
		const float scale=(h.leave<0?1.f:1.f-PoseEase((now-h.leave)/135.f))*(currentWeapon==FIRE_AXE_SLOT?.62f:1.f);
		shift+=pose.grip*scale;
		tilt+=pose.tilt*scale;
		if ( currentWeapon==REAPER_SLOT && HasWeaponModule("reprisal_reaper_launcher_owned") ) {
			// Roll the breech towards the camera on the first pass.
			float f=PoseEase((now-h.look-224)/310.f)*(1.f-PoseEase((now-h.look-920)/270.f))*scale;
			shift+=idVec3(.4f,.55f,.94f)*f;
			tilt+=idVec3(-2.f,8.f,9.f)*f;
		}
	}
	if ( shift.LengthSqr()+tilt.LengthSqr()<.000001f ) return;
	shift.y*=sign*two*clearance;
	tilt.y*=sign*two*clearance;
	tilt.z*=sign*(.5f+.5f*two)*clearance;
	const idVec3 pivot(currentWeapon==shieldPistolSlot?11.f:14.f,-4.7f*sign,-6.6f);
	const idMat3 next=idAngles(tilt.x,tilt.y,tilt.z).ToMat3()*orientation;
	position+=shift*firstPersonViewAxis+pivot*(orientation-next);
	orientation=next;
}
