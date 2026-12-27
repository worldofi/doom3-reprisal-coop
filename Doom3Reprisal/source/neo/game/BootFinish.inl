// Contact kicks. Simulation, the reflected marine and the view leg all use
// the same timeline. No actor, input angle or collision hull is teleported.
namespace {
struct BootMotion {
	int set;
	bool seated, rail, glass, corner, steps, low, crate, trip;
	bool fist;
	idVec3 shin;
	float shove;
	float side, load, lift, drive, press, shock, settle, retract, land, focus, dip, travel, stop;
	BootMotion( const idDict &args, float age ) {
		set=args.GetInt(gloryBackdrop);
		seated=args.GetInt(gloryStyle)==idAI::GLORY_SEATED;
		rail=set==idAI::BACK_RAIL;
		glass=set==idAI::BACK_PANE || set==idAI::BACK_CASE;
		steps=set==idAI::BACK_STAIRS;
		corner=set==idAI::BACK_CORNER;
		crate=set==idAI::BACK_CRATE;
		low=set==idAI::BACK_TABLE;
		side=corner ? args.GetFloat("reprisal_corner_side","1") : 1;
		trip=LowStrike(args);
		fist=LowFist(args);
		if ( fist ) shin=args.GetVector("reprisal_boot_shin");
		const bool palm=args.GetInt(gloryMove)==FINISH_SHOVE;
		shove=palm ? KickCameraPulse(age,46,SHOVE_AT,455) : 0.f;
		dip=FreeHandBlend(args,age);
		if ( trip ) {
			// A short check just under the knee. Plant the foot before the
			// follow-up strike. A fist finisher lowers the weapon first.
			load=KickCameraPulse(age,0,124,LOW_AT+12);
			lift=KickRamp(age,4,162)*(1-KickRamp(age,339,529));
			drive=KickRamp(age,118,LOW_AT)*(1-KickRamp(age,335,462));
			retract=KickCameraPulse(age,314,418,510);
			land=KickCameraPulse(age,445,504,564);
			press=KickCameraPulse(age,210,293,384);
			shock=KickCameraPulse(age,LOW_AT,296,367);
			settle=KickCameraPulse(age,306,380,472);
			focus=travel=stop=0;
			if ( !fist ) dip=0;
			return;
		}
		const int lead=palm ? SHOVE_LEAD : 0;
		const float hit=BootBeat(args)-lead;
		age=Max(0.f,age-lead);
		const float t=age-hit;
		const float hold=seated?174.f:glass?128.f:rail?143.f:147.f;
		load=KickCameraPulse(age,0,hit-155,hit+9);
		lift=KickRamp(age,31,hit-99)*(1-KickRamp(t,hold+53,BOOT_RECOVERY-32));
		drive=KickRamp(t,steps?-187.f:-215.f,6)*(1-KickRamp(t,hold,hold+202));
		retract=KickCameraPulse(t,hold-18,hold+167,BOOT_RECOVERY-42);
		focus=KickRamp(age,0,hit-95)*(1-KickRamp(t,hold+14,BOOT_RECOVERY));
		land=KickCameraPulse(t,335,462,BOOT_RECOVERY);
		const bool connected=args.GetBool("remake_kick_contact");
		const float since=age+lead-(args.GetInt("reprisal_kick_contact_time")-args.GetInt("melee_start_time"));
		shock=connected ? KickCameraPulse(since,0,35,111) : 0;
		settle=connected ? KickCameraPulse(since,49,116,245) : 0;
		press=KickRamp(t,0,seated?71.f:58.f)*(1-KickRamp(t,hold,hold+155));
		travel=seated?14.f:glass?10.3f:rail?8.6f:corner?4.7f:steps?8.f:6.f;
		if ( !connected && t>14 ) travel*=1-.76f*KickRamp(t,14,78);
		// Stop the outsole just short of solid masonry. Glass is penetrable
		// only once the real pane has been broken on the impact tick.
		stop=1000.f;
		if ( set && !rail && !steps && !low && !crate && !(glass && args.GetBool("reprisal_boot_shatter")) ) {
			const idVec3 normal=args.GetVector("reprisal_boot_normal");
			stop=Max(0.f,(args.GetVector(stompPoint)-args.GetVector("reprisal_glory_contact"))*normal-2.2f);
		}
	}
};

// The boot mesh is oriented toe-forward with the sole six units below
// the ankle. Draw the knee first, bring the heel through the face, then
// pull the heel back before dropping the knee. The toe lags on release.
struct BootPath {
	idVec3 ankle;
	float pitch, tilt;
	BootPath( const BootMotion &k, float reach, float height ) {
		if ( k.trip ) {
			const float legHeight=idMath::ClampFloat(12.f,20.f,k.fist ? k.shin.z : height*.27f);
			const float depth=idMath::ClampFloat(7.f,37.f,(k.fist ? k.shin.x : reach)-6.5f);
			const float across=k.fist ? idMath::ClampFloat(-12.f,6.f,k.shin.y) : -4.f;
			idVec3 tuck(6-3*k.retract,-9,16-3*k.retract);
			ankle.Lerp(idVec3(-5,-8,6.1f),tuck,k.lift);
			ankle.Lerp(ankle,idVec3(depth,across,legHeight),k.drive);
			ankle.z+=2.6f*k.drive*(1-k.drive)-.72f*k.shock;
			ankle.x+=1.3f*k.press;
			pitch=(7*k.lift+5*k.retract)*(1-k.drive)-54*k.drive;
			tilt=.14f*k.lift;
			return;
		}
		const float high=idMath::ClampFloat(0,1,(height-29.f)/30.f);
		const float out=k.corner ? 1.6f*k.side : k.glass ? .75f : 0.f;
		const float extra=Min(k.stop,k.travel)*k.press;
		const float rise=k.rail ? 8.3f : k.steps ? -7.6f : k.crate ? 5.3f : k.low ? 2.4f : k.seated ? -1.9f : 0.f;
		const float tuck=(k.seated?19.f:21.5f)+high*5.5f+(k.steps?2.f:0.f);
		idVec3 chamber(6.f+2*high-1.6f*k.retract,-9.f-out-1.5f*k.retract,tuck-3*k.retract);
		idVec3 rest(-5.f,-8.f,6.1f);
		ankle.Lerp(rest,chamber,k.lift);
		// Head coordinates are inside the model. Contact the front of the
		// face first, then follow through as the victim falls away.
		const float skin=(k.seated?3.8f:5.4f)*(1.f-k.press);
		const idVec3 goal(Max(3.f,reach-6.1f-skin),-1.1f,height-(k.steps?3.5f:2.15f));
		ankle.Lerp(ankle,goal,k.drive);
		const float arc=k.drive*(1-k.drive)*4.f;
		ankle.x+=extra-.95f*k.shock;
		ankle.y+=arc*(k.corner?-2.4f*k.side:-.85f)+extra*(k.corner?.21f*k.side:.025f);
		ankle.z+=rise*k.press+(k.steps?5.f:k.rail?-3.2f:-2.f)*arc+.55f*k.shock;
		const float toe=k.seated?-81.f:k.rail?-78.f:k.steps?-64.f:-83.f;
		tilt=.23f*k.lift*(1-k.drive);
		pitch=(9*k.lift+5*k.retract)*(1-k.drive)+toe*k.drive-1.7f*k.shock+k.settle;
	}
};

void BootCamera( renderView_t &view, const idDict &args, float age ) {
	const BootMotion k(args,age);
	const float gain=idMath::ClampFloat(0,1.4f,g_kickAmplitude.GetFloat()*10000.f);
	const idVec3 target=args.GetVector(stompPoint);
	const idVec3 dir=target-view.vieworg;
	const idMat3 yaw=idAngles(0,dir.ToYaw(),0).ToMat3();
	const float close=KickRamp(dir.ToVec2().Length(),9,34);
	if ( k.trip ) {
		GloryCamera(view,args,age,k.fist);
		const float glance=KickRamp(age,0,LOW_AT-12)*(1-KickRamp(age,LOW_AT+35,560));
		const float sink=KickCameraPulse(age,4,191,491);
		view.vieworg+=yaw[2]*((-4.4f*sink-.8f*k.land)*gain);
		const idAngles look((36.f*glance-2.1f*k.shock+2.f*k.land)*gain, -2.6f*glance*gain,(3.4f*sink-2*k.shock)*gain);
		view.viewaxis=look.ToMat3()*view.viewaxis;
		return;
	}
	const float side=k.corner?k.side:1.f;
	const float follow=k.rail?6.f:k.steps?-4.f:k.crate?4.f:k.seated?-1.8f:0;
	// Transfer weight onto the left leg, counter-rotate the shoulders, and
	// catch the returning right foot. Only a confirmed hit gets a recoil.
	const float weight=k.seated?5.5f:k.rail?4.5f:3.f;
	// Keep the lens behind the knee even when the target is very close.
	idVec3 delta(-3.2f*k.load+(k.seated?3.f:-.6f)*k.drive-2.15f*k.shock+1.1f*k.settle,
	              3.4f*k.lift+side*(1.6f*k.load-3.1f*k.drive+1.2f*k.shock),
	              -weight*k.load+2.6f*k.lift+(k.seated?-6.5f:1.55f)*k.drive+.42f*follow*k.press-1.6f*k.land);
	delta+=idVec3(5.3f,-1.7f,-2.f)*k.shove;
	delta.x-=6.f*(1.f-close)*k.drive;
	delta=(delta*yaw)*Max(close,.72f*k.drive)*gain;
	if ( delta.LengthSqr()>.001f ) {
		trace_t clip;
		gameLocal.clip.TracePoint(clip,view.vieworg,view.vieworg+delta,MASK_SOLID,gameLocal.GetLocalPlayer());
		view.vieworg+=delta*(clip.fraction>=1 ? 1.f : Max(0.f,clip.fraction-2.f/Max(delta.Length(),2.f)));
	}
	idAngles look=((target-view.vieworg)*view.viewaxis.Transpose()).ToAngles().Normalize180();
	look.pitch=idMath::ClampFloat(-33,34,look.pitch)*k.focus+
		gain*(4.4f*k.load+9*k.lift-5.8f*k.drive-3.8f*k.shock+2.1f*k.settle-follow*k.press+2.65f*k.land);
	look.yaw=idMath::ClampFloat(-32,32,look.yaw)*k.focus+
		side*gain*(3*k.load-2.6f*k.drive+1.4f*k.shock+.8f*k.retract);
	look.roll=gain*(3.25f*k.lift+side*(2.9f*k.load-(k.corner?10.f:7.7f)*k.drive-1.8f*k.shock+1.3f*k.settle)-1.4f*k.land);
	look.pitch+=k.shove*(10.f+idMath::ClampFloat(-8.f,16.f,idMath::AngleNormalize180(dir.ToPitch())))*gain;
	look.yaw-=4.f*k.shove*gain;
	look.roll+=4.5f*k.shove*gain;
	view.viewaxis=look.ToMat3()*view.viewaxis;
}

bool FinishBootLeg( idAnimator &rig, const idDict &args, const idVec3 &feet, const idMat3 &basis,
                    float age, renderEntity_t &leg ) {
	rig.GetJoints(&leg.numJoints,&leg.joints);
	if ( !leg.joints || leg.numJoints!=6 ) return false;
	const BootMotion k(args,age);
	const idVec3 spot=(args.GetVector(stompPoint)-feet)*basis.Transpose();
	const BootPath path(k,spot.x,spot.z);
	const idVec3 upper(-1.17928f,-3.28820f,-20.36357f), lower(-1.04497f,-2.92037f,-18.08476f);
	const idVec3 toe(3.24512f,-.33116f,-3.93639f);
	const float a=upper.Length(), b=lower.Length();
	idVec3 hip(-7.f+3.4f*k.lift+6.f*k.drive,-7.2f+1.2f*k.drive,37.5f-3*k.load+3*k.drive-1.3f*k.land);
	idVec3 line=path.ankle-hip;
	float d=line.Normalize();
	if ( d<1.f ) return false;
	// Solve at anatomical length with a little flex left at full extension.
	d=idMath::ClampFloat(20.f+(a+b-20.8f)*k.drive,a+b-.42f,d);
	hip=path.ankle-line*d;
	idMat3 thigh,shin,sole;
	if ( !idIK_Walk::SolveFinishKick(line*d,upper,lower,path.tilt,path.pitch,thigh,shin,sole) ) return false;
	const idVec3 knee=hip+upper*thigh;
	auto bone=[&](int i,const idVec3 &p,const idMat3 &m) {
		leg.joints[i].SetTranslation(p);
		leg.joints[i].SetRotation(m);
	};
	idMat3 foot = sole;
	if ( !k.trip || k.fist ) {
		// Perspective correction on the first-person mesh only. Reduce
		// cross sections about the bone axes. Preserve the joint centres.
		auto trim=[]( const idVec3 &axis, idMat3 &basis, float width ) {
			idVec3 along=axis;
			along.Normalize();
			const idVec3 segment=along*basis;
			for ( int i=0; i<3; ++i ) basis[i]=basis[i]*width+segment*((1.f-width)*along[i]);
		};
		trim(upper,thigh,.79f);
		trim(lower,shin,.8f);
		// With the lens pulled back a long reach can expose the open top
		// of the view pants. Continue the fabric below the camera pivot,
		// tapering the offset to zero at the solved knee.
		if ( hip.x > -5.f ) {
			const idVec3 tail=idVec3(-1.6f,0,-.58f)*(hip.x+5.f);
			hip+=tail;
			for ( int i=0; i<3; ++i ) thigh[i]-=tail*(upper[i]/upper.LengthSqr());
		}
		foot[0]*=.9f;
		foot[1]*=.81f;
		foot[2]*=.89f;
	}
	bone(0,vec3_origin,mat3_identity);
	bone(1,hip,thigh);
	bone(2,knee,shin);
	bone(3,path.ankle,foot);
	bone(4,path.ankle+toe*foot,idAngles(-6*k.retract+3*k.shock,0,0).ToMat3()*foot);
	if ( k.fist ) bone(5,idVec3(-4,-5,-34)*k.dip,mat3_identity);
	else bone(5,idVec3(-4*k.dip,-4.5f*k.dip,-24.f*k.dip-3.f*k.load),idAngles(14*k.dip,-6*k.dip,-5*k.lift).ToMat3());
	leg.bounds=idBounds(idVec3(-42,-52,-12),idVec3(96,44,114));
	rig.ForceUpdate();
	return true;
}
}
