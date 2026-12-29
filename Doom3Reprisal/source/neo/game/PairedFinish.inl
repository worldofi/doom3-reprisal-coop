// Reprisal paired finishers. Tracks use milliseconds on the same clock as
// the monster's pose. The camera, hands, and particles are presentation only.
namespace {
MeleePoseKey CableStrike( float phase, int pull ) {
	// All curves meet the original view at both ends. The major contact
	// is phase 450 irrespective of each actor's separate anticipation time.
	if ( pull==idAI::PULL_IMP ) {
		static const MeleePoseKey press[] = {
			{0,idVec3(0,0,0),idVec3(0,0,0),idVec3(12,-5,-6)},
			{72,idVec3(-1,-1,-1),idVec3(6,-4,7),idVec3(10,-6,-6)},
			{141,idVec3(-2,-2,.1f),idVec3(2,-12,16),idVec3(8,-8,-4)},
			{212,idVec3(-3,-2,2),idVec3(-14,-12,26),idVec3(6,-9,-1)},
			{302,idVec3(-2,-1,4),idVec3(-27,3,33),idVec3(9,-7,4)},
			{354,idVec3(-1,1,5),idVec3(-25,17,36),idVec3(12,-3,6)},
			{408,idVec3(3,3,3),idVec3(-10,34,41),idVec3(19,2,4)},
			{451,idVec3(6,4,.5f),idVec3(7,49,39),idVec3(24,5,-2)},
			{485,idVec3(6,4,-1),idVec3(15,52,36),idVec3(24,5,-5)},
			{541,idVec3(5,3,-3),idVec3(24,46,29),idVec3(22,3,-8)},
			{618,idVec3(4,2,-4),idVec3(28,32,23),idVec3(18,1,-9)},
			{740,idVec3(1,0,-3),idVec3(16,15,12),idVec3(13,-3,-9)},
			{855,idVec3(-.4f,0,-1),idVec3(4,3,4),idVec3(11,-5,-7)},
			{992,idVec3(0,0,0),idVec3(0,0,0),idVec3(12,-5,-6)} };
		return SampleMeleeTrack(press,phase);
	}
	if ( pull==idAI::PULL_GUARD ) {
		static const MeleePoseKey sweep[] = {
			{0,idVec3(0,0,0),idVec3(0,0,0),idVec3(12,-5,-6)},
			{76,idVec3(-1,-1,0),idVec3(3,-3,-8),idVec3(10,-6,-6)},
			{166,idVec3(-2,-2,1),idVec3(4,-14,-18),idVec3(8,-9,-5)},
			{259,idVec3(-3,-3,2),idVec3(1,-26,-33),idVec3(6,-11,-3)},
			{320,idVec3(-3,-3,2.4f),idVec3(-3,-25,-42),idVec3(6,-11,-2)},
			{386,idVec3(1,-1,3),idVec3(-8,-2,-52),idVec3(14,-6,0)},
			{427,idVec3(5,1.8f,3.8f),idVec3(-6,32,-62),idVec3(21,-1,2)},
			{451,idVec3(6,4,4),idVec3(-3,52,-66),idVec3(23,5,3)},
			{480,idVec3(6,5,4),idVec3(0,58,-68),idVec3(23,6,2)},
			{542,idVec3(5,6,3),idVec3(4,65,-64),idVec3(20,8,.5f)},
			{610,idVec3(3,5,2),idVec3(7,58,-47),idVec3(17,6,-2)},
			{700,idVec3(.6f,2,-1),idVec3(10,36,-26),idVec3(14,0,-6)},
			{820,idVec3(-1,-.4f,-1),idVec3(6,11,-7),idVec3(11,-5,-7)},
			{936,idVec3(0,0,0),idVec3(0,1,0),idVec3(12,-5,-6)},
			{992,idVec3(0,0,0),idVec3(0,0,0),idVec3(12,-5,-6)} };
		return SampleMeleeTrack(sweep,phase);
	}
	if ( pull==idAI::PULL_TWINS ) {
		static const MeleePoseKey reverse[] = {
			{0,idVec3(0,0,0),idVec3(0,0,0),idVec3(12,-5,-6)},
			{100,idVec3(-2,0,-1),idVec3(7,6,-9),idVec3(9,-5,-7)},
			{203,idVec3(-3,-1,-2),idVec3(16,15,-26),idVec3(7,-6,-8)},
			{299,idVec3(-3,-2,-1),idVec3(9,22,-39),idVec3(8,-7,-5)},
			{362,idVec3(-1,-2,.2f),idVec3(2,30,-49),idVec3(13,-6,-3)},
			{407,idVec3(3,0,2),idVec3(-2,44,-59),idVec3(17,-3,0)},
			{450,idVec3(5,3,3),idVec3(-4,56,-61),idVec3(21,4,2)},
			{488,idVec3(5,4,3),idVec3(-5,58,-59),idVec3(21,5,2)},
			{532,idVec3(3,2,3.4f),idVec3(-8,43,-42),idVec3(18,2,3)},
			{583,idVec3(6,-1,2.6f),idVec3(-4,13,-23),idVec3(23,-4,2)},
			{628,idVec3(5,-2,.8f),idVec3(5,-4,-15),idVec3(20,-6,-2)},
			{712,idVec3(2,-2,-1),idVec3(11,-8,-10),idVec3(15,-8,-6)},
			{856,idVec3(-1,0,-1),idVec3(6,0,-3),idVec3(11,-5,-7)},
			{992,idVec3(0,0,0),idVec3(0,0,0),idVec3(12,-5,-6)} };
		return SampleMeleeTrack(reverse,phase);
	}
	// Dip the barrels as the line comes taut, then drive across and up with
	// the stock. The end of the pull carries through into the recoil.
	static const MeleePoseKey keys[] = {
		{0,   idVec3(0,0,0),           idVec3(0,0,0),       idVec3(12,-5,-6)},
		{80,  idVec3(-1,-1,-1),       idVec3(5,3,-7),      idVec3(10,-6,-6)},
		{185, idVec3(-2,-2,-2),       idVec3(12,9,-19),    idVec3(7,-7,-7)},
		{281, idVec3(-3,-3,-2.3f),    idVec3(18,16,-32),   idVec3(6,-8,-8)},
		{348, idVec3(-2,-2,-1.8f),    idVec3(17,23,-40),   idVec3(8,-7,-7)},
		{400, idVec3(1,-.5f,.5f),     idVec3(8,33,-47),    idVec3(14,-4,-4)},
		{450, idVec3(6,2.4f,4.2f),    idVec3(-5,47,-52),   idVec3(22,2,3)},
		{479, idVec3(6.6f,3.8f,5.6f), idVec3(-12,52,-54),  idVec3(22,4,6)},
		{514, idVec3(6.2f,4.3f,6),    idVec3(-15,54,-54),  idVec3(21,5,7)},
		{584, idVec3(4.5f,4.4f,5.2f), idVec3(-13,50,-51),  idVec3(19,5,6)},
		{680, idVec3(1,2.5f,2),       idVec3(-6,35,-38),   idVec3(16,3,2)},
		{777, idVec3(-1,1,-1.5f),     idVec3(5,17,-20),    idVec3(12,-1,-4)},
		{878, idVec3(-1,0,-.8f),      idVec3(3,5,-5),      idVec3(11,-4,-6)},
		{992, idVec3(0,0,0),          idVec3(0,0,0),       idVec3(12,-5,-6)}
	};
	return SampleMeleeTrack(keys,phase);
}

void PairedCamera( renderView_t &view, const idDict &args, float age ) {
	const int kind=args.GetInt(gloryStyle);
	const bool twins=kind==idAI::GLORY_MAGGOT, cable=kind==idAI::GLORY_IMPALER;
	const int pull=args.GetInt("reprisal_pull_motion");
	const int beat=GloryImpact(kind,false,pull);
	const float gain=idMath::ClampFloat(0,1.35f,g_kickAmplitude.GetFloat()*10000);
	const float hit=args.GetBool("remake_kick_contact") ? KickCameraPulse(age,beat,beat+33,beat+123)*gain : 0;
	idVec3 target=args.GetVector(stompPoint);
	if ( args.GetInt("rp_close_move")==CLOSE_PLUG && args.FindKey("rp_plug_muzzle") ) {
		const float engage=KickRamp(age,41,302)*(1-KickRamp(age,beat+59,beat+316));
		target+=(args.GetVector("rp_plug_muzzle")-target)*engage;
	}
	const float gap=(target-view.vieworg).ToVec2().Length();
	const float room=KickRamp(gap,11.f,36.f);
	const int finish=FinishLength(kind);
	const float lock=KickRamp(age,0,Grapple(kind)?295.f:kind==idAI::GLORY_EYE?300.f:beat*.68f)*(1-KickRamp(age,beat+107,finish));
	// Independent shoulder, eye and recovery beats: a double compression,
	// an off-axis catch, or an upward swing. Never modify the input angles.
	const float entry=KickRamp(age,0,beat*.58f)*(1-KickRamp(age,beat-168,beat+10));
	const float push=KickRamp(age,beat-165,beat)*(1-KickRamp(age,beat+56,STOMP_END-90));
	const float drag=KickCameraPulse(age,beat-24,beat+89,beat+299);
	const float settle=KickCameraPulse(age,beat+130,beat+265,finish);
	idVec3 offset;
	idAngles tilt;
	const int close=args.GetInt("rp_close_move");
	if ( close==CLOSE_JAW ) {
		const float catchUp=KickCameraPulse(age,50,264,438), sink=KickCameraPulse(age,202,401,591);
		const float rise=KickRamp(age,405,614)*(1-KickRamp(age,638,879));
		offset.Set(4*catchUp+5*sink+4*rise-3*hit,-1.8f*sink+1.6f*rise,-7*catchUp-14*sink-4*rise+2*hit);
		tilt.Set(5*catchUp+9*sink-6*hit+3*drag,2*sink-2*rise,-5*sink+6*rise+2*hit-2*settle);
	} else if ( close==CLOSE_PLUG ) {
		const float side=args.GetInt("rp_plug_port")==2?-1.f:1.f;
		const float seal=KickRamp(age,145,406)*(1-KickRamp(age,beat,857));
		const float surge=KickCameraPulse(age,380,652,711);
		const float shake=surge*idMath::Sin(age*.104f);
		offset.Set(5*seal+2*surge-5*drag,side*(17*seal+2*entry),-5*seal+surge+.19f*shake+1.9f*hit);
		tilt.Set(-3*seal-5*hit+2*settle+.27f*shake,side*(3*seal-3*hit),side*(6*entry-3*surge+5*hit-1.6f*settle));
	} else if ( close==CLOSE_BACK ) {
		const float side=args.GetInt("reprisal_glory_tube")?-1.f:1.f;
		const float seize=KickCameraPulse(age,20,225,465), twist=KickCameraPulse(age,265,497,691);
		offset.Set(4*seize+6*twist-3*hit-4*drag,side*(3*seize-2*twist),-2*seize+1.6f*twist-3*drag);
		tilt.Set(-4*seize+2*twist-6*hit+1.7f*settle,side*(4*seize-3*twist+2*hit),side*(6*seize-6*twist+4*hit));
	} else if ( kind==idAI::GLORY_RIP && close==CLOSE_TURN ) {
		const float catchUp=KickCameraPulse(age,0,257,452), lever=KickCameraPulse(age,244,541,808);
		const float thrust=KickCameraPulse(age,599,794,1054), brace=KickCameraPulse(age,225,279,364);
		offset.Set(-1.3f*catchUp-3.1f*lever+2.9f*thrust-2*hit,2.1f*catchUp-3.1f*lever+1.3f*thrust,-1.7f*catchUp+lever-2*thrust);
		tilt.Set(3*catchUp-2*brace-3*lever+3*thrust-5*hit,5*catchUp-7*lever+4*thrust,-4*catchUp+8*lever-6*thrust+3*hit);
	} else if ( kind==idAI::GLORY_RIP ) {
		const float catchUp=KickCameraPulse(age,16,268,450);
		const float tear=KickCameraPulse(age,277,432,612);
		const float wind=KickCameraPulse(age,372,592,784);
		const float cross=KickCameraPulse(age,589,833,finish);
		const float shock=KickCameraPulse(age,385,414,503)*gain;
		offset.Set(5*catchUp-5*tear+5*cross-2*hit,4*catchUp-3*wind-4*cross,-3*catchUp+3*wind-2*cross+1.5f*shock);
		tilt.Set(2*catchUp-4*shock-4*wind+2*cross-4*hit,3*catchUp+9*wind-7*cross+3*hit,-5*catchUp+8*wind-9*cross+2*settle);
	} else if ( kind==idAI::GLORY_CLASH ) {
		const float hook=KickCameraPulse(age,47,287,535), spread=KickCameraPulse(age,276,512,670);
		const float squeeze=KickRamp(age,526,677)*(1-KickRamp(age,763,finish));
		offset.Set(5*hook-3*spread+7*squeeze-4*hit,1.8f*hook-.9f*spread,-13*lock-4*hook+2*spread-3*squeeze+1.6f*hit);
		tilt.Set(3*hook-3*spread+3*squeeze-7*hit+1.8f*settle,-2*hook+2*spread,4*hook-3*spread+2*squeeze);
	} else if ( kind==idAI::GLORY_GUT ) {
		const float wind=KickCameraPulse(age,0,305,470), jab=KickRamp(age,296,465)*(1-KickRamp(age,656,838));
		const float plant=KickCameraPulse(age,445,484,568)*gain, rip=KickCameraPulse(age,637,764,finish);
		offset.Set(4*lock-3*wind+11*jab-3*plant-5*rip,3*wind-4*jab+2*rip,-8*lock-3*wind+3*jab+2*rip);
		tilt.Set(4*wind-5*plant+5*rip-5*hit,4*wind-4*jab+5*rip,6*wind-9*jab+9*rip-3*hit);
	} else if ( kind==idAI::GLORY_NECK ) {
		const float grab=KickRamp(age,67,259)*(1-KickRamp(age,674,938));
		const float brace=KickCameraPulse(age,246,491,614);
		const float turn=KickCameraPulse(age,501,634,990);
		offset.Set(7*grab-1.6f*brace-3*hit,1.5f*brace-2.8f*turn,-2.5f*grab+1.6f*turn);
		tilt.Set(2.f*grab-3*hit,-5*brace+8*turn-2*hit,4*brace-7*turn+1.6f*settle);
	} else if ( kind==idAI::GLORY_SNAP ) {
		const float crouch=KickCameraPulse(age,0,146,304);
		const float rise=KickRamp(age,135,438)*(1-KickRamp(age,825,1106));
		const float catchUp=KickCameraPulse(age,384,491,646);
		const float wind=KickCameraPulse(age,469,694,817);
		const float roll=KickCameraPulse(age,687,855,1195);
		const float land=KickCameraPulse(age,1033,1118,finish);
		offset.Set(13*rise+3*catchUp+3*wind-6*hit,-4*wind+5*roll,-5*crouch+34*rise-3*catchUp-6*roll-4*land);
		tilt.Set(4*crouch+3*rise+2*catchUp-4*hit+9*land,-4*wind+7*roll-3*hit,4*rise-9*wind+12*roll-3*land);
	} else if ( kind==idAI::GLORY_EYE ) {
		const float load=KickCameraPulse(age,0,205,340);
		const float drill=KickRamp(age,228,352)*(1-KickRamp(age,657,853));
		const float strike=KickCameraPulse(age,343,374,480)*gain;
		const float turn=KickRamp(age,422,628)*(1-KickRamp(age,648,888));
		const float tear=KickCameraPulse(age,670,748,992);
		offset.Set(-2.6f*load+7.6f*drill-2.7f*strike-4.3f*tear,2.1f*load-1.6f*drill+1.6f*turn,-5*lock-.8f*load+1.6f*drill+.7f*strike-2*tear);
		tilt.Set(2.5f*load-4.7f*strike+2.7f*tear,-3.3f*load+1.9f*strike-2*hit,4*load-4.8f*drill+3*turn+3.1f*tear);
	} else if ( kind==idAI::GLORY_PINKY ) {
		const float brace=KickCameraPulse(age,92,357,593), wrench=KickRamp(age,397,608)*(1-KickRamp(age,645,944));
		offset.Set(7*brace+2*wrench-4*hit,-3*brace+3*wrench,-17*lock-4*brace+4*wrench);
		tilt.Set(3*brace-5*hit+2*drag,2*brace-3*wrench,-6*brace+7*wrench-2*hit);
	} else if ( kind==idAI::GLORY_KNEE ) {
		const float catchUp=KickCameraPulse(age,44,260,478);
		const float dragDown=KickRamp(age,274,554)*(1-KickRamp(age,648,962));
		const float lift=KickCameraPulse(age,543,631,872);
		const float lean=KickCameraPulse(age,176,422,785);
		// Lean from the planted leg. Hold the sight line for the impact, then recoil.
		offset.Set(4.2f*catchUp-2.7f*dragDown-2.5f*hit,3.8f*lean-2.1f*lift,-1.7f*catchUp-5.8f*dragDown+2.35f*lift+1.6f*hit);
		tilt.Set(-3*catchUp+8*dragDown-4.1f*hit-2.2f*lift+2*settle,1.9f*lean-3.1f*lift,-4.7f*lean+6.6f*dragDown-3*lift-1.6f*hit);
	} else if ( kind==idAI::GLORY_REVENANT ) {
		const float sign=args.GetInt("reprisal_glory_tube")?1.f:-1.f;
		const float lever=KickRamp(age,165,437)*(1-KickRamp(age,558,821));
		offset.Set(6*lever-7*hit-3*drag,sign*(3*entry+1.4f*lever),1.2f*lever-2*drag);
		tilt.Set(-3*lever-7*hit+2*settle,sign*(6*entry-2*push+3*hit),sign*(6*lever-5*hit));
	} else if ( kind==idAI::GLORY_CHAIN ) {
		const float saw=KickRamp(age,114,264)*(1-KickRamp(age,625,850));
		const float cut=.55f*KickRamp(age,210,433)+.12f*KickRamp(age,413,600)+.33f*KickRamp(age,580,732);
		const float motor=saw*idMath::Sin(age*.139f);
		offset.Set(5.5f*saw-3*hit,(cut*5-2.5f)*saw,-9*saw+.22f*motor);
		tilt.Set(25*saw+.42f*motor-3*hit,(cut*11-6)*saw,(6-13*cut)*saw);
	} else if ( twins ) {
		const float catchWeight=KickCameraPulse(age,58,292,470);
		offset.Set(1.75f*catchWeight+4.9f*push-2.4f*hit, .8f*entry-.8f*push,-4*catchWeight-7*push+hit+.7f*settle-13*lock);
		tilt.Set(-3*entry+4*push+4.8f*hit-2*settle,1.3f*entry-1.6f*hit,1.9f*entry-2.5f*push+1.2f*settle);
	} else if ( cable && pull==idAI::PULL_IMP ) {
		const float slip=KickCameraPulse(age,25,196,beat+18);
		const float fall=KickCameraPulse(age,beat-25,beat+182,STOMP_END);
		offset.Set(-3*slip+7*push-2*hit,5*slip-2*push,2*slip-5*fall);
		tilt.Set(-7*slip+4*hit+18*fall,5*slip-3*push,7*slip-5*push+3*drag);
	} else if ( cable && pull==idAI::PULL_GUARD ) {
		const float twist=KickCameraPulse(age,beat-50,beat+92,beat+380);
		offset.Set(-3*entry+8*push-3*hit,-3*entry+4*twist,-1.7f*entry+hit);
		tilt.Set(2*entry-3*hit+4*drag,-6*entry+9*twist-2*settle,-6*entry+7*twist-2*settle);
	} else if ( cable && pull==idAI::PULL_TWINS ) {
		const float second=KickCameraPulse(age,beat+70,beat+152,beat+248);
		const float right=KickCameraPulse(age,beat+41,beat+184,beat+380);
		offset.Set(1.7f*push-1.6f*hit-2*second,-2*entry+3*push-4*right,-15*lock-3*entry-2*second);
		tilt.Set(4*entry-4*hit+3*second+6*drag,4*push-8*right,4*entry-4*push+7*right);
	} else if ( cable ) {
		offset.Set(-2.2f*entry+9*push-2.1f*hit,-2.5f*entry+3.1f*push,-3.3f*entry+2*push-1.4f*settle);
		const float low=KickRamp(view.vieworg.z-target.z,12,30)*lock;
		offset.x-=6.f*low;
		offset.z-=14.f*low;
		tilt.Set(5*entry-4*push-5.3f*hit-3*drag+2.3f*settle,-4*entry+5*push+3*drag-1.6f*settle,5*entry-6*push+2*settle);
	} else {
		offset.Set(2.2f*entry+7.5f*push-4.9f*hit-3.1f*drag,2.1f*entry-1.4f*push,1.8f*entry-1.9f*push+1.3f*hit);
		tilt.Set(-2.1f*entry+2.3f*push-5.9f*hit-2.1f*drag+2*settle,4*entry-2.4f*push-2*hit+1.5f*settle,-4*entry+4*push+1.8f*hit-1.3f*settle);
	}
	const idMat3 yaw=idAngles(0,view.viewaxis[0].ToYaw(),0).ToMat3();
	if ( Grapple(kind) ) {
		trace_t check;
		const idVec3 move=offset*room*yaw;
		gameLocal.clip.TracePoint(check,view.vieworg,view.vieworg+move,MASK_SOLID,gameLocal.GetLocalPlayer());
		view.vieworg+=move*(check.fraction==1.f?1.f:Max(0.f,check.fraction-2.f/Max(2.f,move.Length())));
	} else view.vieworg+=offset*room*yaw;
	idAngles look=((target-view.vieworg)*view.viewaxis.Transpose()).ToAngles().Normalize180();
	look.pitch=idMath::ClampFloat(-28,42,look.pitch)*lock + tilt.pitch*gain;
	const float swivel=close==CLOSE_PLUG ? 61.f : 26.f;
	look.yaw=idMath::ClampFloat(-swivel,swivel,look.yaw)*lock + tilt.yaw*gain;
	look.roll=tilt.roll*gain;
	view.viewaxis=look.ToMat3()*view.viewaxis;
}

// Grip and forearm roll in camera space. The left hand checks the imp's
// casting wrist. The right arrives a beat later to drive the palm back.
// Hands follow the projected animated contact, not a fixed spot in the HUD.
// At the eye the knuckles stop, rotate under load, then withdraw along the entry line.
static idVec3 HeavyGrip( int kind, bool right, int tube, float t, float &roll, float &curl ) {
	const float s=right?-1.f:1.f;
	const float lag=right?35.f:0.f;
	const float prep=KickRamp(t,22+lag,210+lag);
	const float catchUp=KickRamp(t,139+lag,320+lag);
	const float leave=KickRamp(t,704,968);
	const float w=prep*(1-leave);
	idVec3 goal;
	if ( kind==idAI::GLORY_EYE ) {
		const float seat=KickRamp(t,223,352);
		const float pry=KickRamp(t,437,606);
		const float snap=KickRamp(t,662,765);
		const float crush=KickCameraPulse(t,339,371,469);
		if ( right ) {
			goal.Set(5+11.7f*seat+.44f*crush+.48f*pry-10.6f*snap,-8+7.1f*seat-.34f*pry-4.3f*snap,
			         -3.1f+2.95f*seat-.35f*pry+2.3f*snap);
			roll=-16-45*seat-46*pry+74*snap;
			curl=0;
		} else {
			goal.Set(7+7.5f*catchUp-5.8f*snap,8.6f-.6f*catchUp+3*snap,-.5f+.7f*catchUp-3*snap);
			roll=25+46*catchUp-29*snap;
			curl=.43f+.56f*KickCameraPulse(t,23,172,323)+.32f*snap;
		}
	} else if ( kind==idAI::GLORY_KNEE ) {
		const float clamp=KickRamp(t,131+lag*.45f,258+lag*.45f);
		const float pull=KickRamp(t,275,557);
		const float release=KickRamp(t,604+lag*.4f,757+lag*.4f);
		const float resist=KickCameraPulse(t,254,315,394);
		const float stop=KickCameraPulse(t,536,569,623);
		goal.Set(7+8.8f*clamp-2.6f*pull+.54f*resist-3.8f*release,
		         s*(8.1f-2.65f*clamp+.32f*pull+4.4f*release),
		         -3.2f+3.8f*clamp+.84f*resist-.52f*pull+.74f*stop+2.8f*release);
		roll=s*(-13-34*clamp+15*pull+29*release);
		curl=.86f+.14f*KickCameraPulse(t,58,162,291)+.08f*release;
	} else if ( kind==idAI::GLORY_PINKY ) {
		const float strain=KickRamp(t,362,496);
		const float snap=KickRamp(t,477,609);
		const float whip=KickCameraPulse(t,575,654,810);
		goal.Set(6+8*catchUp+1.3f*strain-4.5f*snap, s*(7-3.8f*catchUp+.1f*strain+2.6f*whip)+.35f*catchUp,
		         s*(1.3f+.3f*catchUp+.35f*strain+3.7f*snap+2*whip)-.5f*catchUp);
		roll=s*(26+52*catchUp+30*snap);
		curl=.33f+.64f*KickCameraPulse(t,29,181,347)+.54f*KickRamp(t,621,762);
	} else {
		const bool seize=tube<0?right:right==(tube==0);
		const float lever=KickRamp(t,292,531);
		const float blast=KickRamp(t,568,673);
		const float lagBack=KickCameraPulse(t,569,679,971);
		goal.Set(6+9*catchUp-5*lagBack, s*(8.4f+(seize?2.45f:-2.8f)*catchUp-(seize?2.f:.15f)*lever+4.5f*blast),
		         (seize?-.6f:-4.f)+(seize?-1.35f:2.6f)*lever-2.1f*blast);
		roll=s*(18+54*catchUp-(seize?92.f:22.f)*lever+22*blast);
		curl=.29f+.68f*KickCameraPulse(t,63,183,321)+.66f*blast;
	}
	idVec3 result;
	result.Lerp(idVec3(3,s*8,-18),goal,w);
	return result;
}

// Independent grip tracks. First contact, loading, break and follow-through
// share the victim's clock. Finger extension is eased separately from wrist roll.
static idVec3 GrappleWrist( int kind, bool reversal, bool right, float t, float &roll, float &curl ) {
	const float s=right?-1.f:1.f, lag=right?29.f:0.f;
	const float end=FinishLength(kind);
	const float exit=KickRamp(t,end-264+lag,end-17+lag*.45f);
	const float start=KickRamp(t,22+lag,235+lag);
	const float grab=KickRamp(t,114+lag,255+lag);
	const float fingers=KickCameraPulse(t,32+lag,172+lag,298+lag);
	idVec3 goal;
	if ( kind==idAI::GLORY_RIP && reversal ) {
		const float lock=KickRamp(t,142+lag,271+lag), crank=KickRamp(t,286,527);
		const float load=KickCameraPulse(t,411,572,705), drive=KickRamp(t,594,787);
		const float stop=KickCameraPulse(t,781,825,910), leave=KickRamp(t,844+lag,1077+lag);
		goal.Set(6+11*lock-4*crank-1.6f*load+7*drive-1.2f*stop-10*leave,
			8*s+lock*(6-5.8f*s)-4*crank-2.3f*drive+5*s*leave,
			-5+2.6f*lock+(3.f+s)*crank+2*load+1.7f*drive-1.5f*stop-7*leave);
		roll=-s*17+lock*(s*42-14)+crank*(43-13*s)-23*drive-26*leave;
		curl=.16f+lock*.84f-.72f*leave;
	} else if ( kind==idAI::GLORY_RIP ) {
		const float brace=KickCameraPulse(t,243,326,407);
		const float pry=KickRamp(t,310,466), tension=KickCameraPulse(t,428,589,748);
		const float swing=KickRamp(t,608,787), follow=KickRamp(t,784,932);
		const float recoil=KickCameraPulse(t,778,812,892);
		if ( right ) {
			// Check the collar on the opposite side to the captured wrist.
			goal.Set(7+9*grab+.8f*brace-4*pry-4*swing,-9+4*grab-3*pry-2*swing,-2+1.6f*grab-2*pry-4*swing);
			roll=25+23*grab-14*pry-26*swing;
		} else {
			goal.Set(6+9*grab+brace-5*pry-1*tension+6*swing-5*follow,9-3*grab+4*pry+2*tension-10*swing-7*follow,
				-4+2*grab+2.8f*pry+3*tension+1.1f*recoil-2*swing-2*follow);
			roll=14-39*grab-43*pry+69*swing+38*follow;
		}
		curl=.16f+.84f*fingers+.73f*(right?pry:follow);
	} else if ( kind==idAI::GLORY_NECK ) {
		// One palm at the occiput and one hand below the jaw. Load the
		// shoulders in opposition, then release the lower hand first.
		const float brace=KickCameraPulse(t,248,492,610);
		const float twist=KickRamp(t,505,612);
		const float peel=KickRamp(t,665+lag,868+lag);
		goal.Set(6+10.5f*grab+s*(2.1f*brace-4.25f*twist)-5.f*peel,
		         s*(8.4f-4.1f*grab+3.4f*peel)+1.2f*brace-1.8f*twist,
		         -3.2f+5.25f*grab+s*(1.9f*grab-3.16f*twist)-5.f*peel);
		roll=s*(-12-42*grab+18*brace-31*twist+48*peel);
		curl=.63f+.34f*fingers+.24f*peel;
	} else if ( kind==idAI::GLORY_CLASH ) {
		const float spread=KickRamp(t,287+lag,511), slam=KickRamp(t,537+lag*.33f,675);
		const float press=KickCameraPulse(t,653,698,806), peel=KickRamp(t,727+lag,929+lag);
		goal.Set(6+9.2f*grab-2*spread+2.3f*slam-4*peel, s*(9-1.4f*grab+1.9f*spread-4.1f*slam-.4f*press+4.3f*peel),
		         -3+3*grab+1.7f*spread-1.5f*slam-2.8f*peel+s*.7f*spread);
		roll=s*(-12-33*grab+17*spread-23*slam+32*peel);
		curl=.69f+.30f*fingers+.30f*peel;
	} else if ( kind==idAI::GLORY_GUT ) {
		const float brace=KickRamp(t,183,337);
		const float jab=KickRamp(t,312,464);
		const float seat=KickCameraPulse(t,444,478,521);
		const float twist=KickRamp(t,491,654);
		const float tug=KickRamp(t,651,790);
		const float drop=KickRamp(t,765,978);
		if ( right ) {
			goal.Set(6-1.9f*brace+14.2f*jab+.6f*seat-10*tug,-9-1.6f*brace+9.9f*jab+.45f*twist-6*tug,
			         -4.8f+.9f*brace+3.4f*jab+.35f*seat-.53f*twist+4*tug-4*drop);
			roll=-21-53*jab-58*twist+94*tug;
			curl=.22f*twist+.48f*drop;
		} else {
			goal.Set(6+10.5f*grab-1.2f*jab-6*drop,8-1.4f*grab+1.6f*twist+2*drop,1+2*grab-1*jab-3*tug);
			roll=-14-32*brace+27*tug;
			curl=.73f+.26f*fingers;
		}
	} else {
		const float leap=KickRamp(t,123,338), close=KickRamp(t,279+lag,436+lag);
		const float catchUp=KickCameraPulse(t,414,477,580);
		const float resist=KickRamp(t,492,685), crank=KickRamp(t,704,815);
		const float stop=KickCameraPulse(t,793,836,934);
		const float peel=KickRamp(t,869+lag,1040+lag);
		goal.Set(6+3*leap+7.5f*close-1.1f*catchUp+s*(1.55f*resist-3.1f*crank)-5.8f*peel,
		         s*(9.6f-1.75f*close-.5f*resist-.8f*crank+3.7f*peel)+1.2f*resist-3.5f*crank,
		         -3+7*leap-4.5f*close-.8f*catchUp+s*(2.2f*resist-4.2f*crank-.87f*stop)+1.1f*peel);
		roll=s*(-7-41*close+29*peel)-14*resist+57*crank;
		curl=.75f+.25f*KickCameraPulse(t,178,327,513)+.23f*peel;
	}
	idVec3 out;
	out.Lerp(idVec3(3,s*8,-18),goal,start*(1-exit));
	return out;
}

static idVec3 PairWrist( bool twins, bool right, float ms, float &roll, float &curl ) {
	const float side=right?-1.f:1.f;
	const float lag=twins ? (right?16.f:0.f) : (right?65.f:0.f);
	const float t=ms-lag*(1.f-KickRamp(ms,315,463));
	const float advance=KickRamp(t,75,twins?295:310);
	const float open=KickRamp(t,181,twins?401:353);
	const float drive=KickRamp(t,twins?432:373,twins?562:535);
	const float after=KickRamp(t,twins?562:535,twins?618:596);
	const float away=KickRamp(t,twins?624:593,925);
	const float recoil=KickCameraPulse(t,twins?564:535,twins?661:645,844);
	const float z=-17.f+15.2f*advance+2.2f*open-.9f*drive-1.4f*after-15*away;
	idVec3 grip;
	if ( twins ) {
		grip.Set(4+7.3f*advance+.7f*open+1.6f*drive-1.6f*recoil-7*away,
		         side*(8.4f-1.6f*advance+1.2f*open-4.0f*drive+1.45f*after+4.4f*away),z-.95f-.5f*recoil);
		roll=side*(15+42*open-17*drive-20*away);
	} else {
		grip.Set(4+6.7f*advance-.5f*open+3.2f*drive-4*recoil-7*away,
		         right ? -8+3.1f*advance+1.8f*open+.5f*drive-2.8f*after-6*away :
		                  8-1.6f*advance+.36f*open-2.6f*drive+2.3f*after+6*away,
		         z+(right?-3.6f:-2.7f)+1.4f*drive+(right?-2.5f:-1.f)*recoil);
		roll=side*(8+26*advance+24*drive-30*recoil-18*away);
	}
	curl=KickRamp(t,106,237)*(1-KickRamp(t,twins?361:344,twins?518:471))+.42f*recoil;
	return grip;
}
}

bool idPlayer::PresentFinishHands( const renderView_t &view, float age, bool press ) {
    const float clock=age;
    const int action=press?abs(fixtureKind):0;
    const int refresh=action==Station::Can ? spawnArgs.GetInt("rp_refresh") : 0;
    const bool candy=refresh==Station::Chocolate || action==Station::Snack;
    const bool snackHand=candy && clock<1390;
    const bool openHand=action==Station::DryPalms || action==Station::Salute || action==Station::Stretch || action==Station::Lean;
    if(press)age=Washroom::Phase(action,clock);
	if(!meleeAnimator.ModelHandle() || !meleeAnimator.ModelDef())return false;
    const bool articulated=press && !idStr::Icmp(meleeAnimator.ModelDef()->GetName(),"viewmodel_grenade");
    if(!articulated && idStr::Icmp(meleeAnimator.ModelDef()->GetName(),"viewmodel_fists"))return false;
	const int kind=spawnArgs.GetInt(gloryStyle);
	const bool heavy=kind==idAI::GLORY_EYE || kind==idAI::GLORY_REVENANT || kind==idAI::GLORY_PINKY || kind==idAI::GLORY_KNEE;
	const bool twins=kind==idAI::GLORY_MAGGOT;
	const bool push=!press && spawnArgs.GetInt(gloryMove)==FINISH_SHOVE;
	const bool fist=!press && LowFist(spawnArgs);
	renderEntity_t hand={};
	hand.hModel=meleeAnimator.ModelHandle();
	meleeAnimator.CreateFrame(130,true);
	meleeAnimator.GetJoints(&hand.numJoints,&hand.joints);
	const idMD5Joint *rig=hand.hModel->GetJoints();
	if ( !hand.joints || !rig || hand.numJoints<7 || hand.numJoints>256 ) return false;
	CopyViewJoints(hand,finishHands,finishHandCount,(kind==idAI::GLORY_KNEE || spawnArgs.GetInt("rp_close_move")==CLOSE_JAW) ? 6 : 0);
	const bool port=spawnArgs.GetInt("rp_close_move")==CLOSE_PLUG && spawnArgs.FindKey("rp_plug_muzzle");
	const idVec3 center=(spawnArgs.GetVector(port?"rp_plug_muzzle":stompPoint)-view.vieworg)*view.viewaxis.Transpose();
	const float beat=GloryImpact(kind,false);
	// The boot and hand have separate contact times. Reuse the right hook
	// curve in view and in mirrors, with the wrist tracking the moving face.
	float phase=0, follow=0;
	MeleePoseKey punch={};
	if ( fist ) {
		const GloryCurve k(spawnArgs,age);
		phase=k.phase;
		punch=GloryHookPose(k);
		follow=KickRamp(phase,272,447)*(1.f-KickRamp(phase,466,724));
	}
	const float track=fist ? follow : KickRamp(age,31,264)*(1-KickRamp(age,beat,Grapple(kind)?beat+190:764));
    idVec3 seal=vec3_origin;
    idMat3 foilAxis=mat3_identity;
	for ( int i=0; i<2; ++i ) {
		const bool right=i!=0;
		const float side=right?-1.f:1.f;
		auto bone=[&](const char *name){return int(hand.hModel->GetJointHandle(va("%c%s",right?'R':'L',name)));};
		const int arm=bone("uparm"), fore=bone("loarm"), palm=bone("hand");
		// Original fists group the last three fingers. Reanimated separates
		// each finger and puts the forearm twist on a wrist joint.
		const bool separate=bone("fings1")<0;
		const int twist=bone(separate?"wrist":"forearm");
		const int finger=bone(separate?"middle1":"fings1"), mid=bone(separate?"middle2":"fings2");
		const int distalJoint=bone(separate?"middle3":"fings3"), thumb=bone("thumb1");
		if ( arm<0 || fore<0 || palm<0 || finger<0 ) return false;
		idJointMat *m=hand.joints;
		const idVec3 a=m[arm].ToVec3(), b=m[fore].ToVec3(), c=m[palm].ToVec3();
		const idVec3 index=m[finger].ToVec3(), base=index-c;
		const float u=(b-a).Length(), v=(c-b).Length();
		if ( u<1.f || v<1.f ) return false;
		float roll,curl;
		idVec3 goal=Grapple(kind) ? GrappleWrist(kind,spawnArgs.GetInt("rp_close_move")==CLOSE_TURN,right,age,roll,curl) : heavy ? HeavyGrip(kind,right,spawnArgs.GetInt("reprisal_glory_tube"),age,roll,curl) :
			PairWrist(twins,right,age,roll,curl);
		const int close=spawnArgs.GetInt("rp_close_move");
		if ( close==CLOSE_JAW ) {
			const float reach=KickRamp(age,right?48:18,right?271:232)*(1-KickRamp(age,610,856));
			const float pull=KickRamp(age,264,521)*(1-KickRamp(age,584,702));
			const float loose=KickCameraPulse(age,562,653,814);
			goal.Set(6+15*reach-5*pull,side*(10-4*reach+5*loose),-22+18*reach-3*pull+6*loose);
			roll=side*(44*reach-32*pull);
			curl=KickRamp(age,213,322)*(1-KickRamp(age,581,658));
		} else if ( close==CLOSE_PLUG ) {
			const bool cap=right==(spawnArgs.GetInt("rp_plug_port")==2);
			const float reach=KickRamp(age,cap?98:26,cap?379:241)*(1-KickRamp(age,692,892));
			const float brace=KickRamp(age,333,477)*(1-KickRamp(age,695,771));
			const float kick=KickCameraPulse(age,692,752,906);
			goal.Set(6+16*reach-7*kick,side*(11-6*reach-2*brace+6*kick),-21+(cap?19:17)*reach+2*brace+7*kick);
			roll=side*((cap?64:7)*reach-28*kick);
			curl=brace*(cap?.12f:.91f);
		} else if ( close==CLOSE_BACK ) {
			const float wrench=KickCameraPulse(age,269,436,545);
			goal+=idVec3(-3.1f*wrench,-side*1.6f*wrench,1.9f*wrench);
			roll+=side*18*wrench;
		}
		if ( fist ) {
			goal.Set(2,11,-30);
			curl=roll=0.f;
			if ( right ) {
				const float lift=KickRamp(age,LOW_HAND_SWITCH,LOW_HAND_SWITCH+139)*(1.f-KickRamp(phase,653,882));
				// Bring the knuckles in from the right and carry them past
				// the cheek before letting the equipped weapon return.
				goal.Lerp(idVec3(3,-11,-27),punch.grip+idVec3(3+5*follow,1.3f*follow,-1.2f),lift);
				roll=punch.tilt.z*lift;
			}
		} else if ( push ) {
			// Drop the weapon, unfold the palm and extend from a bent elbow.
			// The right hand stays below the lens while the left checks the chest.
			const float open=KickRamp(age,48,184)*(1-KickRamp(age,321,439));
			const float reach=KickRamp(age,111,SHOVE_AT)*(1-KickRamp(age,313,437));
			const float out=KickRamp(age,22,146)*(1-KickRamp(age,343,SHOVE_SWITCH-4));
			const float stop=KickCameraPulse(age,SHOVE_AT,285,348);
			const float pull=KickCameraPulse(age,18,116,SHOVE_AT);
			goal.Set(6+6*out+12*reach-1.6f*stop-2.5f*pull,
			         side*(9-6.7f*reach+1.5f*pull),-25+20*out+2*reach+1.4f*pull);
			if ( right ) goal.Set(2,-11,-30);
			roll=right?0.f:-17.f*open;
			curl=right?0.f:open;
		}
        const bool taking=!right && (action==Station::Can || action==Station::Snack || action==Station::Coffee);
        const float freeGrip=refresh==Station::Giving ? KickRamp(clock,1298,1470) :
            (action==Station::Can && refresh==Station::Soda?KickRamp(clock,2690,2810):0);
        const idVec3 offsetTin=articulated?idVec3(1.50f,-2.67f,.06f):idVec3(2.31f,-2.31f,.42f);
        idMat3 tinAxis=mat3_identity;
		if(press) {
			// Shoulder leads, wrist follows, then the hand returns to the grip.
			const idVec3 spot=(fixturePoint-view.vieworg)*view.viewaxis.Transpose();
			const float lift=KickRamp(age,75,252)*(1.f-KickRamp(age,416,603));
			const float out=KickRamp(age,116,Washroom::Contact)*(1.f-KickRamp(age,361,569));
			const float tap=KickCameraPulse(age,264,Washroom::Contact,380);
			const float aim=out*18.f/Max(16.f,spot.x);
			goal.Set(5.f+4.f*lift+10.2f*out+.63f*tap,
				9.f-3.1f*lift-4.9f*out+aim*idMath::ClampFloat(-4.f,4.f,spot.y),
				-21.f+16.f*lift+4.25f*out+aim*idMath::ClampFloat(-4.f,4.f,spot.z));
			roll= -9.f*lift-5.f*out;
			curl=KickRamp(age,98,261)*(1.f-KickRamp(age,372,544));
			if(action==Station::DryPalms) {
                // Reach under the vent in sequence, cup the palms and
                // alternate the leading hand so the wrists don't intersect.
                const float t=clock-(right?52.f:0.f);
                const float place=KickRamp(t,68,470)*(1-KickRamp(t,2310,2750));
                const float fan=KickRamp(t,480,750)*(1-KickRamp(t,2110,2350));
                const float pass=idMath::Sin((clock-516)*.0069f)*fan;
                const float cup=KickCameraPulse(t,684,1052,1468)+.93f*KickCameraPulse(t,1546,1834,2201);
                const float depth=Max(14.f,spot.x);
                const float x=idMath::ClampFloat(9.f,11.74f,depth-6.2f);
                const float aimY=idMath::ClampFloat(-4.3f,4.3f,spot.y*Min(1.f,(x+5.f)/depth));
                const float aimZ=idMath::ClampFloat(-7.4f,1.9f,spot.z*Min(1.f,(x+5.f)/depth));
                idVec3 stream(x+side*pass*1.12f,aimY+side*(3.83f-.16f*cup),
                              aimZ-2.46f+.32f*side*pass-.10f*cup);
                goal.Lerp(idVec3(3.2f,side*8.46f,-20.4f),stream,place);
                curl=place*(.995f-.045f*cup-.025f*side*pass);
                // The forearm leads into supination. Rotate back toward a
                // neutral grip before lowering the hands out of the frame.
                const float open=KickRamp(t,152,556)*(1-KickRamp(t,2240,2650));
                roll=side*(3.f+3.4f*cup+2.6f*pass-46.f*(1-open));
            } else if(taking) {
                // Reach from below, draw the can in, rock the ring toward the
                // thumb, then raise the rim. Separate beats for the two sips.
                const float rest=KickRamp(clock,450,Washroom::CanRest)*(1-KickRamp(clock,Washroom::CanRest,1133));
                const float breath=idMath::Sin(gameLocal.time*.0022f);
                const float grab=KickRamp(clock,65,410);
                const float draw=KickRamp(clock,421,825);
                const float pop=KickCameraPulse(clock,759,903,1083);
                const float raise=KickRamp(clock,1058,1518);
                const float sip=KickCameraPulse(clock,1432,1591,1764)+.86f*KickCameraPulse(clock,1759,1927,2104);
                const float down=KickRamp(clock,2068,2458);
                const float away=KickRamp(clock,2394,2783);
                const float mouth=raise*(1-down);
                const float twist=KickCameraPulse(clock,556,912,1242);
                tinAxis=idAngles(-9.f*draw-17.f*pop-92.f*mouth-8.f*sip+20.f*down+(7.f+.75f*breath)*rest,
                    14.f-18.f*draw-9.f*twist-9.f*mouth+26.f*down,
                    -7.f*draw+7.f*mouth+12.f*down).ToMat3();
                idVec3 centerTin(18.9f-3.1f*draw-.42f*pop-6.15f*mouth-1.6f*down,
                    1.75f+2.28f*draw-.34f*twist-3.25f*mouth+.45f*down,
                    -.54f-1.49f*draw+.31f*pop-3.25f*mouth+.40f*sip-1.95f*down);
                centerTin+=idVec3(.64f,2.38f+.09f*breath,-1.85f+.14f*breath)*rest;
                centerTin.z+=.88f*KickCameraPulse(clock,1070,1263,1568);
                if(refresh==Station::Giving) {
                    const float offer=KickRamp(clock,788,1310), released=KickRamp(clock,1301,1480);
                    const float retract=KickRamp(clock,1514,2228);
                    tinAxis=idAngles(-1.f-6.f*offer,-4+12.f*offer,-7+8*offer).ToMat3();
                    centerTin.Set(16.7f+6.6f*offer-11.4f*retract,
                        6.46f-5.06f*offer+3.6f*released+5.9f*retract,
                        -3.64f+3.22f*offer+1.12f*KickCameraPulse(clock,798,1061,1347)-16.8f*retract);
                    // Match the projected handoff to the receiver's left
                    // palm even when the player approaches at an angle.
                    if(offer>0 && released<1) {
                        auto *npc=Station::Ref(spawnArgs,"rp_offer");
                        if(npc && npc->IsType(idAI::Type) && npc->GetAnimator()) {
                            const auto joint=npc->GetAnimator()->GetJointHandle("Lhand");
                            idVec3 org;idMat3 xyz;
                            if(joint!=INVALID_JOINT && static_cast<idAI*>(npc)->GetJointWorldTransform(joint,gameLocal.time,org,xyz)) {
                                org+=idVec3(1.71f,-3.18f,.31f)*npc->GetRenderEntity()->axis;
                                const idVec3 target=(org-view.vieworg)*view.viewaxis.Transpose();
                                if(target.x>5.f){
                                    const float align=offer*(1-released);
                                    centerTin.y+=align*idMath::ClampFloat(-6,6,target.y*centerTin.x/target.x-centerTin.y);
                                    centerTin.z+=align*idMath::ClampFloat(-5,5,target.z*centerTin.x/target.x-centerTin.z);
                                }
                            }
                        }
                    }
                } else if(refresh==Station::Soda && clock>2072) {
                    const float squeeze=KickCameraPulse(clock,2208,2406,2574);
                    const float load=KickCameraPulse(clock,2334,2552,2742);
                    const float send=KickRamp(clock,2550,2750);
                    const float finish=KickRamp(clock,2750,3074);
                    centerTin+=idVec3(-3.7f*load+7.6f*send-13.f*finish,2.23f*load-2.f*send+6.4f*finish,
                        1.65f*squeeze-2.0f*load+5.48f*send-20.f*finish);
                    tinAxis=idAngles(-4.f*squeeze+28.f*load-39.f*send,21.f*load-47.f*send,13.f*squeeze).ToMat3()*tinAxis;
                } else if(refresh==Station::Java) {
                    const float ready=KickRamp(clock,338,Washroom::CanRest);
                    const float lift=KickRamp(clock,800,1415)*(1-KickRamp(clock,1644,2210));
                    const float gulp=KickCameraPulse(clock,1308,1500,1784);
                    const float tip=KickCameraPulse(clock,1210,1565,1945);
                    const float settle=KickCameraPulse(clock,1840,2120,2243);
                    const float restCup=ready*(1-lift);
                    tinAxis=idAngles(-5.f-82.f*lift-8.f*tip,8.f-9.f*lift,-5.f+5.f*lift).ToMat3();
                    centerTin.Set(17.8f-1.42f*ready-8.34f*lift-5.f*away,
                        3.2f+3.06f*ready-5.82f*lift+6.f*away+.08f*breath*restCup,
                        -2.35f-1.67f*ready-.94f*lift+.52f*gulp-.19f*settle-17.f*away+.14f*breath*restCup);
                } else if(refresh==Station::Chocolate){
                    const float strip=KickCameraPulse(clock,538,836,1157);
                    const float mouth=KickRamp(clock,1112,1501)*(1-KickRamp(clock,2027,2397));
                    const float away=KickRamp(clock,2325,2840);
                    tinAxis=idAngles(-5.f-51.f*mouth-6.f*sip,8.f+3.f*strip-7.f*mouth,
                        -5+6.f*strip+4.f*mouth).ToMat3();
                    centerTin.Set(17.8f-2.4f*strip-8.5f*mouth-5.f*away,3.f+.8f*strip-2.55f*mouth+6*away,
                        -2.35f+1.6f*strip-2.65f*mouth+.45f*sip-17.f*away);
                    const float held=KickRamp(clock,270,Washroom::SnackRest)*(1-KickRamp(clock,Washroom::SnackRest,827));
                    centerTin+=idVec3(-1.3f,3.55f+.08f*breath,-2.37f+.13f*breath)*held;
                }
                idVec3 carry=centerTin-offsetTin*tinAxis;
                goal.Lerp(idVec3(4,8,-20),carry,grab);
                goal.y+=1.38f*KickCameraPulse(clock,65,261,405);
                if(refresh!=Station::Soda)goal+=idVec3(-1.f,1.f,-3.f)*away;
                roll=0;
                curl=Max(freeGrip,(.94f-.66f*KickRamp(clock,313,468))*(1-away));
            } else if(action==Station::Wipe) {
                const float sweep=idMath::Sin((clock-318)*.016f);
                goal.y-=6.9f*sweep*out;goal.z+=1.75f*out*idMath::Sin((clock-275)*.024f);
                roll-=sweep*19.f;
            } else if(action==Station::Salute) {
                const float wind=KickRamp(clock,297,658)*(1-KickRamp(clock,955,1298));
                goal.Lerp(idVec3(4,side*8,-23),idVec3(6.34f,side*6.86f,3.55f),wind);
                goal.x+=3.8f*KickCameraPulse(clock,39,281,493);
                goal.z+=6.7f*KickCameraPulse(clock,82,321,455);
                roll=side*(78.f*wind);
                curl=.96f;
            } else if(action==Station::Punch) {
                const float wind=KickCameraPulse(clock,33,168,315);
                const float jab=KickCameraPulse(clock,163,315,497);
                const float follow=KickCameraPulse(clock,305,424,753);
                goal.Set(6.f+3.f*wind+12.6f*jab+4.4f*follow,side*(8.9f+wind-8.6f*jab-3.1f*follow),
                    -18.f+12.f*wind+17.6f*jab+8.8f*follow);
                roll=side*(29.f*jab-7.f*wind);curl=0;
            } else if(action==Station::Stretch) {
                const float t=clock-(right?190.f:0);
                const float lift=KickRamp(t,10,587)*(1-KickRamp(t,1974,2575));
                const float flip=KickRamp(t,316,876)*(1-KickRamp(t,1587,2192));
                const float flex=KickCameraPulse(t,829,1111,1424)+.74f*KickCameraPulse(t,1402,1626,1865);
                goal.Set(5+7.82f*lift+1.23f*flex,side*(9.f-4.f*lift+.78f*flip),-21+16.45f*lift+.7f*flip+.65f*flex);
                roll=side*(-65+76*flip+7*flex);
                curl=.39f+.6f*flip-.69f*flex;
            } else if(action==Station::Lean){
                const float t=clock-(right?77.f:0.f);
                const float drop=KickRamp(t,36,554)*(1-KickRamp(t,1290,1810));
                const float plant=KickRamp(t,326,537)*(1-KickRamp(t,1325,1457));
                // Use the physical rail frame for both wrists. Pitching the
                // camera must not rotate the hands around the bar.
                const auto rail=idAngles(0,spawnArgs.GetFloat("rp_lean_yaw"),0).ToMat3();
                const idVec3 seat=fixturePoint+idVec3(-2.87f,side*8.f,1.34f)*rail;
                idVec3 local=(seat-view.vieworg)*view.viewaxis.Transpose();
                local.x=idMath::ClampFloat(4.5f,21.5f,local.x);
                goal.Lerp(idVec3(4,side*8.6f,-23),local,drop);
                goal.z+=3.7f*KickCameraPulse(t,113,317,548);
                roll=side*(-119.f-54.f*plant);
                curl=.88f-.57f*plant;
            } else if(action==Station::Extinguisher || action==Station::Hatch || action==Station::Oven){
                const float pull=KickRamp(clock,304,689)*(1-KickRamp(clock,737,961));
                goal.x-=(action==Station::Hatch?7.f:2.35f)*pull;
                goal.y+=3.5f*pull;
                goal.z+=1.13f*pull;
                curl*=1-.8f*pull;
                roll-=23.f*pull;
            } else if(action==Station::Window || action==Station::Tank) {
                // The elbow follows through later than the knuckles on each
                // impact. Keep the two contacts on the same spot on the glass.
                const float wind=KickRamp(clock,58,237)*(1-KickRamp(clock,737,1153));
                const float once=KickCameraPulse(clock,201,308,427);
                const float twice=KickCameraPulse(clock,416,537,692);
                const float recoil=KickCameraPulse(clock,312,395,509)+KickCameraPulse(clock,546,668,835);
                const float knock=once+.96f*twice;
                const float drift=KickRamp(clock,338,497);
                goal.Set(4.2f+7.86f*wind+4.14f*knock-.62f*recoil,
                    8.6f-4.65f*wind-1.49f*knock+.2f*drift+.4f*recoil,
                    -19.2f+17.15f*wind-.47f*knock+.38f*recoil-.18f*drift);
                roll=-49.f*wind+8.f*knock-4.f*recoil;
                curl=.23f*KickCameraPulse(clock,54,151,257)+.38f*KickCameraPulse(clock,666,835,1066);
            } else if(action==Station::Drawers) {
                goal.x-=5.f*KickRamp(clock,297,511)*lift;
                curl*=1.f-.8f*KickRamp(clock,248,350);
            }
            if(right && snackHand) {
                const float grab=KickRamp(clock,Washroom::SnackRest,754)*(1-KickRamp(clock,1046,1250));
                const float tug=KickCameraPulse(clock,703,879,1200);
                goal.Lerp(idVec3(6,-11,-20.4f),seal+idVec3(-2.01f,-3.25f,-1.98f),grab);
                curl=.98f-.72f*tug;roll=-87.f*grab;
            } else if((right && !openHand && action!=Station::Punch) || (!right && (action==Station::Salute || action==Station::Punch))) {
                goal.Set(-1,side*12,-29); curl=roll=0.f;
            }
		}
		const float depth=Max(12.f,center.x);
		goal.y+=(press?0.f:track)*idMath::ClampFloat(-3.2f,3.2f,center.y*goal.x/depth);
		goal.z+=(press?0.f:track)*idMath::ClampFloat(-3.5f,3.5f,center.z*goal.x/depth);
		const float extend=press ? KickRamp(age,117,302)*(1-KickRamp(age,370,575)) : fist ? follow : push ? KickCameraPulse(age,90,SHOVE_AT,438) : KickRamp(age,150,505)*(1.f-KickRamp(age,Grapple(kind)?beat:627.f,Grapple(kind)?beat+198:864.f));
		const idVec3 start=press ? idVec3(-2.f+3.8f*extend,side*7.9f,-10.7f+1.4f*extend) : separate ? idVec3(-5.4f+1.4f*extend,side*7.9f,-10.1f+1.4f*extend)
		                            : idVec3(-1.5f+3.4f*extend,side*6.2f,-8.2f+1.7f*extend);
		idVec3 reach=goal-start, bend;
		const float distance=reach.Normalize();
		if ( distance<.1f ) return false;
		goal=start+reach*idMath::ClampFloat(idMath::Fabs(u-v)+.04f,u+v-.04f,distance);
		if ( !walkIK.SolveTwoBones(start,goal,idVec3(-.15f,side,-.86f),u,v,bend) ) return false;
		const idMat3 shoulderTurn=OffhandBoneRotation(b-a,bend-start);
		const idMat3 elbowTurn=OffhandBoneRotation(c-b,goal-bend);
		const idVec3 axis=(goal-bend)/v;
		idVec3 fingers=axis*.55f+idVec3(.88f,-side*.51f,.46f);
		if ( kind==idAI::GLORY_KNEE ) fingers.Set(1,-side*.58f,.33f);
		if ( Grapple(kind) ) {
			fingers.Set(1,-side*(kind==idAI::GLORY_SNAP?.72f:.54f),.24f);
			if (kind==idAI::GLORY_GUT && right) fingers.Set(1,.08f,.1f);
			if (kind==idAI::GLORY_RIP && !right) fingers.Set(1,-.28f-.44f*KickRamp(age,614,806),.32f);
		}
		if ( fist && right ) fingers=axis*.75f+idVec3(.85f,1.12f*follow,.12f);
		if ( push && !right ) fingers.Set(.24f,-.21f,1.f);
		if ( press && !right ) fingers.Set(.98f,-.335f,.36f);
        if(action==Station::DryPalms)fingers.Set(1.f,-side*.28f,.42f+.04f*side*idMath::Sin(clock*.0069f));
        if(action==Station::Salute)fingers.Set(.56f,.76f,.31f);
        if(action==Station::Punch)fingers.Set(1.f,.08f,.24f);
        if(action==Station::Stretch)fingers.Set(.59f,-side*.22f,.77f);
        if(action==Station::Lean)fingers=idAngles(13.f,spawnArgs.GetFloat("rp_lean_yaw")-side*7.f,0).ToForward()*view.viewaxis.Transpose();
        if(right && snackHand)fingers.Set(.68f,.70f,.33f);
        if(taking)fingers=(articulated?idVec3(.83f,-.558f,0):idVec3(.89f,-.456f,0))*tinAxis;
        if(!right && (action==Station::Window || action==Station::Tank)){
            const float beat=KickCameraPulse(clock,201,308,427)+KickCameraPulse(clock,416,537,692);
            fingers.Set(.56f+.23f*beat,-.63f+.08f*beat,.81f-.24f*beat);
        }
		if ( close==CLOSE_PLUG && right==(spawnArgs.GetInt("rp_plug_port")==2) ) fingers.Set(.18f,-side*.1f,1);
		if ( kind==idAI::GLORY_EYE && right ) fingers.Set(1,.12f,.09f);
		fingers.Normalize();
		idMat3 wristTurn=OffhandBoneRotation(base,fingers)*idRotation(vec3_origin,fingers,roll).ToMat3();
        if(!articulated && action==Station::DryPalms && mid>=0) {
            // Recover the inward bend of the resting fist. Unlike thumb
            // placement this is a reliable palm normal on both hand rigs.
            idVec3 x=base;x.Normalize();
            idVec3 z=m[mid].ToVec3()-index;z-=x*(z*x);
            idVec3 out(0,0,1);out-=fingers*(fingers*out);
            if(z.Normalize()>.01f && out.Normalize()>.01f)
                wristTurn=idMat3(x,z.Cross(x),z).Transpose()*idMat3(fingers,out.Cross(fingers),out)*idRotation(vec3_origin,fingers,roll).ToMat3();
        }
        if(taking) {
            // Recover the palm frame from the actual rig. Both split and
            // grouped fingers have a thumb anchor towards the top of the grip.
            if(!articulated && thumb>=0) {
                idVec3 x=base; x.Normalize();
                idVec3 z=m[thumb].ToVec3()-c; z-=x*(z*x);
                if(z.Normalize()>.01f) {
                    const idVec3 top=tinAxis[2];
                    wristTurn=idMat3(x,z.Cross(x),z).Transpose()*idMat3(fingers,top.Cross(fingers),top);
                }
            }
            if(candy && snackHand) {
                // Both hands track one crimped corner. The tab follows
                // the right fingers once the seam gives way.
                const float tear=KickRamp(clock,866,1033);
                const float pull=KickRamp(clock,944,1270);
                seal=goal+(offsetTin+idVec3(0,-.87f,3.11f))*tinAxis+
                     idVec3(-.72f*tear-1.6f*pull,-2.61f*tear-7.4f*pull,1.1f*tear-19.71f*pull);
                foilAxis=idAngles(36*pull,18*tear,-47*tear).ToMat3()*tinAxis;
            }
            if(fixtureKind==-Station::Can && clock<(refresh==Station::Giving?1318.f:refresh==Station::Soda?2742.f:2790.f)) {
                renderEntity_t can={};
                can.axis=tinAxis*view.viewaxis;
                can.origin=view.vieworg+(goal+offsetTin*tinAxis)*view.viewaxis;
                can.allowSurfaceInViewID=entityNumber+1;
                can.weaponDepthHack=WEAPON_DEPTH_FOREGROUND;
                can.noShadow=can.noSelfShadow=true;
                for(int i=0;i<4;i++)can.shaderParms[i]=1;
                const int left=refresh==Station::Java ? spawnArgs.GetInt("rp_coffee_left","3") : 3;
                const char *cup=left==2?"mocha2":left==1?"mocha1":left==0?"mocha0":"mocha";
                const int offer=refresh==Station::Giving?spawnArgs.GetInt("rp_gift"):0;
                const char *prop=offer==Station::Chocolate?"idbar":offer==Station::Java?"mocha":refresh==Station::Java?cup:candy?(clock<892?"idbar":"bite"):
                    refresh==Station::Soda && clock>=2410?"dent2":refresh==Station::Soda && clock>=2335?"dent1":"drink";
                can.hModel=renderModelManager->FindModel(Station::Prop(prop));
                can.bounds=can.hModel->Bounds(&can);
                SubmitHeldModel(can,drinkModelHandle);
                if(refresh==Station::Soda && clock<2335) {
                can.origin+=can.axis[2]*2.144f;
                can.axis=idAngles(-49.f*KickCameraPulse(clock,809,904,1056),0,0).ToMat3()*can.axis;
                can.hModel=renderModelManager->FindModel("models/reprisal/station/pull.ase");
                can.bounds=can.hModel->Bounds(&can);
                SubmitHeldModel(can,drinkTabHandle);
                } else if(candy && clock>=892 && clock<1236){
                    can.origin=view.vieworg+(seal+foilAxis[1]*.83f)*view.viewaxis;
                    can.axis=foilAxis*view.viewaxis;
                    can.hModel=renderModelManager->FindModel(Station::Prop("tab"));
                    can.bounds=can.hModel->Bounds(&can);
                    SubmitHeldModel(can,drinkTabHandle);
                } else if(drinkTabHandle>=0){
                    gameRenderWorld->FreeEntityDef(drinkTabHandle);drinkTabHandle=-1;
                }
            } else if(clock>=1318)FreeDrinkModels();
        }
		// The knuckles open before the grip and close together through contact.
		idMat3 uncurl=mat3_identity;
		if ( !articulated && mid>=0 && curl>.001f ) {
			const idVec3 distal=m[mid].ToVec3()-index;
			idVec3 line=base; line.Normalize();
			idVec3 to; to.Lerp(distal,line*distal.Length(),curl*(press?.93f:.78f));
			uncurl=OffhandBoneRotation(distal,to);
		}
		// Extend each phalanx independently. The thumb opposes the curled
		// fingers rather than being carried rigidly through the caught surface.
		idMat3 tips=uncurl*wristTurn, thumbTurn=wristTurn;
		idVec3 middle=vec3_origin, thumbBase=vec3_origin;
		const bool spread=!articulated && (press || push || Grapple(kind)) && mid>=0 && distalJoint>=0 && thumb>=0 && curl>.001f;
		if ( spread ) {
			middle=m[mid].ToVec3();
			thumbBase=m[thumb].ToVec3();
			const idVec3 last=m[distalJoint].ToVec3()-middle;
			idVec3 straight=middle-index; straight.Normalize();
			idVec3 line; line.Lerp(last,straight*last.Length(),Min(1.f,curl*1.18f));
			tips=OffhandBoneRotation(last,line)*tips;
			thumbTurn*=idRotation(vec3_origin,idVec3(0,0,1),side*curl*(press?-9.f:25.f)).ToMat3();

		}
		// Lock the proximal and middle phalanges around the cylinder.
        // Preserve the rig's segment lengths, including on split finger rigs.
        const int thumbMid=bone("thumb2"),thumbEnd=bone("thumb3");
        const bool fitThumb=spread && (taking || action==Station::DryPalms) &&
            thumbMid>=0 && thumbEnd>=0;
        idVec3 thumbHinge=vec3_origin,thumbDest=vec3_origin;
        idMat3 thumbTip=thumbTurn;
        if(taking && spread) {
            const float clamp=KickRamp(clock,295,467);
            const idVec3 proximal=middle-index, distal=m[distalJoint].ToVec3()-middle;
            const idVec3 axis1=idVec3(-.14f,-.986f,.065f)*tinAxis;
            const idVec3 axis2=idVec3(-.84f,-.538f,.055f)*tinAxis;
            idVec3 first,second;
            first.Lerp(fingers,axis1,clamp);
            second.Lerp(fingers,axis2,clamp);
            uncurl=OffhandBoneRotation(proximal,first*wristTurn.Transpose());
            tips=uncurl*wristTurn;
            tips*=OffhandBoneRotation(distal*tips,second);
        }
        if(fitThumb) {
            // The pad rests on the near wall. Lift it to the ring only for
            // the pull and settle it back before the drinking motion.
            thumbHinge=m[thumbMid].ToVec3();
            const idVec3 first=thumbHinge-thumbBase,second=m[thumbEnd].ToVec3()-thumbHinge;
            idVec3 lead,tip;
            if(taking) {
                const float pinch=KickRamp(clock,584,812)*(1-KickRamp(clock,978,1182));
                const float hook=KickCameraPulse(clock,801,910,1030);
                lead.Lerp(idVec3(-.09f,-1.7f,.44f),idVec3(.64f,-.86f,1.44f),pinch);
                tip.Lerp(idVec3(.46f,-1.25f,.03f),idVec3(1.13f,-.8f,.10f+.39f*hook),pinch);
                lead*=tinAxis;tip*=tinAxis;
            } else {
                const idVec3 lateral=(thumbBase-c)*wristTurn;
                lead=fingers+.58f*lateral;
                tip=fingers+.21f*lateral;
            }
            thumbTurn=wristTurn*OffhandBoneRotation(first*wristTurn,lead);
            thumbTip=thumbTurn*OffhandBoneRotation(second*thumbTurn,tip);
            thumbDest=goal+(thumbBase-c)*wristTurn+first*thumbTurn;
        }
        // Per-digit grips on the articulated rig. Compute against the rest
        // palette before the shoulder and elbow solver updates any parents.
        struct DigitPose { int joint; idVec3 point; idMat3 axis; };
        DigitPose digit[15];
        int digitCount=0;
        if(articulated && (taking || openHand || (snackHand && right))) {
            const int indexBase=bone("index1"), littleBase=bone("pinky1");
            idVec3 thumbSide=m[indexBase].ToVec3()-m[littleBase].ToVec3();
            idVec3 forward=base;forward.Normalize();
            thumbSide-=forward*(thumbSide*forward);thumbSide.Normalize();
            idVec3 out;
            if(taking)out=tinAxis[2];
            else if(right && snackHand) {
                out.Set(0,0,1);out-=fingers*(out*fingers);out.Normalize();
            } else {
                out.Set(0,side,0);out-=fingers*(out*fingers);out.Normalize();
                out*=idRotation(vec3_origin,fingers,roll).ToMat3();
            }
            wristTurn=idMat3(forward,thumbSide,forward.Cross(thumbSide)).Transpose()*
                idMat3(fingers,out,fingers.Cross(out));
            const idVec3 palmNormal=side*fingers.Cross(out);
            const float grasp=KickRamp(clock,295,462)*(1-freeGrip);
            const float pinch=refresh==Station::Soda && action==Station::Can?KickRamp(clock,642,826)*(1-KickRamp(clock,965,1187)):0;
            const float hook=KickCameraPulse(clock,801,910,1030);
            const float handTime=clock-(right?52.f:0.f);
            const float gather=action==Station::Stretch || (snackHand && right) || action==Station::Lean?1.88f*(1-curl): action==Station::DryPalms ? KickCameraPulse(handTime,669,1054,1483)
                +.86f*KickCameraPulse(handTime,1534,1870,2240) : 0.f;
            const char *names[]={"index","middle","ring","pinky","thumb"};
            for(int f=0;f<5;f++){
                const int root=bone(va("%s1",names[f])),hinge=bone(va("%s2",names[f]));
                int nail=bone(va("%s3",names[f]));
                if(f==2 && nail<0)nail=bone("rring3"); // Name on the retail rig.
                if(root<0 || hinge<0 || nail<0)continue;
                const idVec3 first=m[hinge].ToVec3()-m[root].ToVec3();
                const idVec3 second=m[nail].ToVec3()-m[hinge].ToVec3();
                idVec3 local=(m[root].ToVec3()-c)*wristTurn;
                idVec3 target,tip,end;
                if(taking) {
                    idVec3 pad=local*tinAxis.Transpose()-offsetTin;
                    if(f<4) {
                        // Set the knuckle against the shoulder of the can,
                        // then curl each segment around its own tangent.
                        const float radii[]={1.43f,1.44f,1.41f,1.36f};
                        const float r=pad.ToVec2().Length();
                        if(r>.1f && r<radii[f]){
                            const float fit=1+grasp*(radii[f]/r-1);
                            pad.x*=fit;pad.y*=fit;
                            local=(pad+offsetTin)*tinAxis;
                        }
                        const float squeeze=refresh==Station::Soda?KickRamp(clock,2294,2434):0;
                        idVec3 nearSide(candy?.956f:1.264f-.14f*squeeze,-.79f,pad.z+.07f);
                        target.Lerp(fingers,(nearSide-pad)*tinAxis,grasp);
                        tip.Lerp(fingers,idVec3(-.72f-.22f*squeeze,candy?-.44f:-.69f,.03f)*tinAxis,grasp);
                        end.Lerp(fingers,idVec3(-.99f,.035f,-.02f)*tinAxis,grasp);
                    } else {
                        idVec3 firstTarget,secondTarget;
                        firstTarget.Lerp(idVec3(-1.57f,.24f,.89f),idVec3(-.82f,.86f,2.13f),pinch);
                        secondTarget.Lerp(idVec3(-1.09f,-1.06f,.99f),idVec3(.17f,.25f,2.22f+.44f*hook),pinch);
                        if(candy){firstTarget.z+=.48f;secondTarget.z+=.49f;}
                        target=(firstTarget-pad)*tinAxis;
                        tip=(secondTarget-firstTarget)*tinAxis;
                        end=idVec3(.89f,-.42f,-.07f-.53f*pinch)*tinAxis;
                    }
                } else {
                    // Relaxed, gently cupped open hands. The outer digits
                    // splay a little more and follow the palm with a delay.
                    const float t=handTime-16.f*f;
                    const float open=KickRamp(t,164,534)*(1-KickRamp(t,2196,2610));
                    const float loose=1.f-open;
                    const float drift=.026f*idMath::Sin(t*.007f+.54f*f+side);
                    const float fan[]={.106f,.021f,-.055f,-.131f,0.f};
                    const float bend=.061f+.032f*f+drift+.067f*gather;
                    const float splay=fan[f]*(.52f+.48f*open-.19f*gather)*(action==Station::Salute?.16f:1.f);
                    target=fingers+out*splay+palmNormal*(bend+.32f*loose);
                    tip=fingers+out*splay*.84f+palmNormal*(bend+.074f+.69f*loose);
                    end=fingers+out*splay*.61f+palmNormal*(bend+.17f+1.01f*loose);
                    if(action==Station::Lean && f!=4) {
                        // Wrap each finger just over the edge of the rail.
                        tip+=palmNormal*.58f;
                        end+=palmNormal*1.35f;
                    }
                    if(right && snackHand && f<4) {
                        const float tug=KickCameraPulse(clock,614,806,1148);
                        target+=palmNormal*tug*(f<2?.11f:.68f);
                        tip+=palmNormal*tug*(f<2?.51f:1.75f);
                        end+=palmNormal*tug*(f<2?1.f:3.52f);
                    }
                    // Only the two mobile metacarpals follow the cup. Keep
                    // the radial side stable and oppose the thumb gently.
                    if(f==2 || f==3)
                        local+=(palmNormal+.28f*out)*((f-1)*(.034f+.04f*gather+.059f*loose));
                    if(f==4){
                        target=fingers*.84f+out*(.64f-.31f*loose)+palmNormal*(.125f+.24f*loose);
                        tip=fingers+out*(.41f-.32f*loose)+palmNormal*(.19f+.095f*gather+.31f*loose);
                        end=fingers+out*(.09f-.24f*loose)+palmNormal*(.30f+.32f*loose);
                    }
                    if(right && snackHand && (f==0 || f==4)) {
                        const float touch=KickRamp(clock,561,748)*(1-KickRamp(clock,1110,1255));
                        const idVec3 pad=seal+foilAxis[0]*(f==0?.23f:-.23f);
                        idVec3 aim=pad-goal-local;
                        if(aim.Normalize()>.01f) {
                            const idVec3 oppose=foilAxis[0]*(f==0?1.f:-1.f);
                            target.Lerp(target,aim+oppose*.48f,touch);
                            tip.Lerp(tip,aim-oppose*.21f,touch);
                            end.Lerp(end,aim-oppose*.81f,touch);
                        }
                    }
                }
                idMat3 one=wristTurn*OffhandBoneRotation(first*wristTurn,target);
                idMat3 two=one*OffhandBoneRotation(second*one,tip);
                idMat3 three=two*OffhandBoneRotation(tip,end);
                const idVec3 q=goal+local,w=q+first*one;
                digit[digitCount++]={root,q,m[root].ToMat3()*one};
                digit[digitCount++]={hinge,w,m[hinge].ToMat3()*two};
                digit[digitCount++]={nail,w+second*two,m[nail].ToMat3()*three};
            }
        }
        // Transfer forearm roll through the sleeve. A fixed amount of twist
        // pinched the wrist when turning a palm upwards or tipping the can.
        idMat3 lowerTurn=elbowTurn,cuffTurn=elbowTurn;
        if(taking || openHand || (snackHand && right)) {
            idVec3 witness=axis.ToMat3()[1];
            idVec3 to=witness*elbowTurn.Transpose()*wristTurn;
            to-=axis*(axis*to);
            if(to.Normalize()>.01f) {
                const float phi=RAD2DEG(idMath::ATan(axis*(witness.Cross(to)),witness*to));
                lowerTurn*=idRotation(vec3_origin,axis,-phi*.24f).ToMat3();
                cuffTurn*=idRotation(vec3_origin,axis,-phi*.79f).ToMat3();
            }
        }
        // Cache before modifying any joint. On split rigs the index, ring
		// and little finger need their own pivots to stay attached to the palm.
		const int extra[3]={bone("index1"),bone("ring1"),bone("pinky1")};
		idVec3 pivotBase[3];
		for ( int f=0; f<3; ++f ) if ( extra[f]>=0 ) pivotBase[f]=m[extra[f]].ToVec3();
		// Read both pivots before altering the joint palette.
		idMat3 indexTurn=uncurl*wristTurn;
		if(!articulated && press && (!right || action==Station::DryPalms) && extra[0]>=0) {
			const int next=bone("index2");
			if(next>=0 && next<hand.numJoints) {
				const idVec3 delta=m[next].ToVec3()-pivotBase[0];
				idVec3 straight;
				straight.Lerp(delta,base*(delta.Length()/Max(.001f,base.Length())),curl);
				indexTurn=OffhandBoneRotation(delta,straight)*wristTurn;
			}
		}
		for ( int j=0; j<hand.numJoints; ++j ) {
			const idVec3 old=m[j].ToVec3();
			for ( const idMD5Joint *parent=&rig[j];parent;parent=parent->parent ) {
				bool moved=false;
				if ( !articulated && curl>.001f ) for ( int f=0; f<3; ++f ) {
					if ( extra[f]<0 || parent!=&rig[extra[f]] ) continue;
					const idMat3 rotate=f==0?indexTurn:uncurl*wristTurn;
					m[j].SetTranslation(goal+(pivotBase[f]-c)*wristTurn+(old-pivotBase[f])*rotate);
					m[j].SetRotation(m[j].ToMat3()*rotate);
					moved=true;
					break;
				}
				if ( moved ) break;
				if(fitThumb && parent==&rig[thumbMid]) {
                    m[j].SetTranslation(thumbDest+(old-thumbHinge)*thumbTip);
                    m[j].SetRotation(m[j].ToMat3()*thumbTip);
                    break;
                }
                if ( spread && (parent==&rig[mid] || parent==&rig[thumb]) ) {
					const bool tip=parent==&rig[mid];
					const idMat3 &rot=tip?tips:thumbTurn;
					const idVec3 pivot=tip?middle:thumbBase;
					const idVec3 dest=goal+(tip?base*wristTurn+(middle-index)*uncurl*wristTurn:(thumbBase-c)*wristTurn);
					m[j].SetTranslation(dest+(old-pivot)*rot);
					m[j].SetRotation(m[j].ToMat3()*rot);
					break;
				}
				const bool knuckle=parent==&rig[finger], grasp=parent==&rig[palm], elbow=parent==&rig[fore];
				if ( !knuckle && !grasp && !elbow && parent!=&rig[arm] ) continue;
				const bool custom=(taking || action==Station::DryPalms);
                const idMat3 turn=knuckle ? uncurl*wristTurn : grasp ? wristTurn :
                    elbow ? ((custom && j==twist)?cuffTurn:lowerTurn) : shoulderTurn;
				const idVec3 pivot=knuckle ? index : grasp ? c : elbow ? b : a;
				const idVec3 dest=knuckle ? goal+base*wristTurn : grasp ? goal : elbow ? bend : start;
				m[j].SetTranslation(dest+(old-pivot)*turn);
				m[j].SetRotation(m[j].ToMat3()*(j==twist && !custom ? turn*idRotation(vec3_origin,axis,roll*.45f).ToMat3() : turn));
				break;
			}
		}
        for(int d=0;d<digitCount;d++) {
            idJointMat &p=m[digit[d].joint];
            p.SetTranslation(digit[d].point);
            p.SetRotation(digit[d].axis);
        }
	}
	hand.origin=view.vieworg;
	hand.axis=view.viewaxis;
	hand.bounds=idBounds(idVec3(-26,-32,-36),idVec3(36,32,28));
	hand.allowSurfaceInViewID=entityNumber+1;
	hand.weaponDepthHack=WEAPON_DEPTH_FOREGROUND;
	hand.handSkin=ArmourGloves();
	hand.noShadow=hand.noSelfShadow=true;
	for ( int i=0;i<4;i++ ) hand.shaderParms[i]=1;
	if(articulated)hand.customSkin=declManager->FindSkin("skins/reprisal/station/palms");
    else if ( PowerUpActive(INVISIBILITY) ) hand.customSkin=declManager->FindSkin("skins/fists_invis");
	const bool blood=g_bloodEffects.GetBool() && g_decals.GetBool() && g_goreExtras.GetBool() &&
		spawnArgs.GetInt("reprisal_hand_stains")>0;
	hand.shaderParms[9]=blood?corpseGore::GearMoisture(*this,"reprisal_hand_stains"):-1;
	SubmitHeldModel(hand,kickModelHandle);
    if(press) {
        // The narrow outlet shades the palms from the ceiling light. Give
        // them a little diffuse bounce from the pale front of the dryer.
        // Only one close-up can own the view light at a time.
        // The cafeteria and bench lights only reach the backs of the
        // fingers. Use the same short, view-only fill under the overhang.
        const bool atSeat=action==Station::Can && Sitting::Active(*this) && Station::City();
        const float bounce=action==Station::DryPalms ?
            KickRamp(clock,270,500)*(1-KickRamp(clock,2230,2540)) :
            atSeat ? 2.45f*Sitting::Stow(*this,gameLocal.time)*(1-KickRamp(clock,2400,2740)) : 0.f;
        if(finishOrb>=0 || (finishLight>=0 && bounce==0.f))FreeFinishEffects();
        if(bounce>0.f) {
            // idVec3 has an empty default constructor. An undefined lightCenter
            // can turn lighting away from both the hand and cup.
            renderLight_t fill;
            memset(&fill,0,sizeof(fill));
            fill.allowLightInViewID=entityNumber+1;
            fill.axis=view.viewaxis;
            fill.pointLight=fill.noShadows=fill.noSpecular=true;
            const idVec3 local=(fixturePoint-view.vieworg)*view.viewaxis.Transpose();
            const float scale=Min(1.f,16.f/Max(14.f,local.x));
            fill.origin=view.vieworg+idVec3(10.f,idMath::ClampFloat(-4,4,local.y*scale),
                4.f+idMath::ClampFloat(-7,2,local.z*scale))*view.viewaxis;
            if(atSeat) {
                fill.origin=view.vieworg+idVec3(10.f,3.f,-1.f)*view.viewaxis;
                fill.lightRadius.Set(18,18,18);
            } else fill.lightRadius.Set(12,13,14);
            fill.shaderParms[SHADERPARM_RED]=.165f*bounce;
            fill.shaderParms[SHADERPARM_GREEN]=.156f*bounce;
            fill.shaderParms[SHADERPARM_BLUE]=.144f*bounce;
            fill.shaderParms[SHADERPARM_ALPHA]=1;
            if(finishLight<0)finishLight=gameRenderWorld->AddLightDef(&fill);
            else gameRenderWorld->UpdateLightDef(finishLight,&fill);
        }
    }
	if ( !press && blood && kickModelHandle>=0 && !spawnArgs.GetBool("reprisal_grip_print") && age>224 ) {
		// The close-up hand rig is independent of the regular fist weapon.
		for ( int i=0;i<2;++i ) {
			int bone=hand.hModel->GetJointHandle(i?"Lfings1":"Rfings1");
			if ( bone<0 ) bone=hand.hModel->GetJointHandle(i?"Lmiddle1":"Rmiddle1");
			if ( bone<0 || bone>=hand.numJoints ) continue;
			idPlane planes[2];
			const idVec3 center=hand.joints[bone].ToVec3();
			planes[0]=idVec3(.042f,.083f,.024f);
			planes[1]=idVec3(.072f,-.044f,.058f);
			for ( int k=0;k<2;++k ) planes[k][3]=.5f-planes[k].Normal()*center;
			gameRenderWorld->ProjectOverlay(kickModelHandle,planes,declManager->FindMaterial("models/reprisal/trace/drying"));
		}
		spawnArgs.SetBool("reprisal_grip_print",true);
	}
	return true;
}

// The knee is a second view model. An unknown hand rig must never
// cancel the leg or replace a committed knee with a weapon swing.
void idPlayer::PresentFinishKnee( float age ) {
	const bool brace=spawnArgs.GetInt("rp_close_move")==CLOSE_AXE;
	// Use a second six-joint palette after the hands. The two view models
	// coexist for the whole strike and neither touches the weapon animator.
	const idDeclModelDef *def=static_cast<const idDeclModelDef*>(declManager->FindType(DECL_MODELDEF,KICK_VIEW_MODEL,false));
	if ( age<(brace?297:212) || age>(brace?933:910) || !def || !def->ModelHandle() || def->ModelHandle()->NumJoints()!=6 ) {
		FreeFinishEffects();
	} else {
		renderEntity_t leg={};
		leg.hModel=def->ModelHandle();
		leg.numJoints=6;
		if ( finishHandCount<6 ) {
			if ( finishHands ) Mem_Free16(finishHands);
			finishHandCount=6;
			finishHands=static_cast<idJointMat*>(Mem_Alloc16(6*sizeof(idJointMat)));
		}
		leg.joints=finishHands+finishHandCount-6;
		leg.origin=physicsObj.GetOrigin();
		const idVec3 ray=spawnArgs.GetVector(stompPoint)-leg.origin;
		leg.axis=idAngles(0,ray.ToYaw(),0).ToMat3();
		const idVec3 target=ray*leg.axis.Transpose();
		const float load=KickCameraPulse(age,222,347,535);
		const float lift=KickRamp(age,321,551)*(1-KickRamp(age,692,898));
		const float snap=KickCameraPulse(age,509,565,650);
		const float tuck=KickRamp(age,279,510)*(1-KickRamp(age,658,890));
		const idVec3 upper(-1.17928f,-3.28820f,-20.36357f), lower(-1.04497f,-2.92037f,-18.08476f);
		const idVec3 hip(-1.f+3.8f*lift,-6.8f+2.35f*lift,38.5f-3*load+3.1f*lift);
		idVec3 aim=target-idVec3(1,.65f,1.8f)-hip;
		aim.x=Max(7.f,aim.x);
		aim.z=idMath::ClampFloat(spawnArgs.GetInt("rp_close_move")==CLOSE_JAW?-2.f:6.5f,17.f,aim.z)+1.4f*snap;
		// Bring the outside of the kneepad into the sight line at full lift.
		aim.y+=1.3f*lift;
		aim.Normalize();
		const idVec3 rest(.18f+.15f*load,-.07f,-1);
		idVec3 line; line.Lerp(rest,aim,lift); line.Normalize();
		idVec3 knee=hip+line*upper.Length();
		idVec3 calf(-.3f-.36f*tuck,-.18f*tuck,-1); calf.Normalize();
		idVec3 ankle=knee+calf*lower.Length();
		idMat3 boot=idAngles(6+39*tuck,-5-12*tuck,8*lift).ToMat3();
		if ( brace ) {
			// Foot plants below the impact. Bend the knee toward the outside
			// of the axe handle and preserve the rig's segment lengths.
			const bool extract=spawnArgs.GetInt(gloryApproach)==GLORY_FRONT;
			const float ready=KickRamp(age,extract?380:297,extract?518:459)*(1-KickRamp(age,711,933));
			const float press=KickRamp(age,extract?466:381,extract?586:532)*(1-KickRamp(age,706,905));
			const float tug=KickCameraPulse(age,590,714,863);
			idVec3 contact(idMath::ClampFloat(15,29,target.x-5)+4*tug,6.6f,
				idMath::ClampFloat(35,51,target.z-12)-3*tug);
			if (extract && spawnArgs.GetBool("rp_axe_seated")) {
				const idVec3 cut=(spawnArgs.GetVector("rp_axe_chest")-leg.origin)*leg.axis.Transpose();
				contact.Set(idMath::ClampFloat(14,32,cut.x-5)+2*tug,cut.y-5.3f,
					idMath::ClampFloat(25,41,cut.z-9)-1.4f*tug);
			}
			idVec3 first=hip+idVec3(10,-2,-18);
			ankle.Lerp(idVec3(-3,-8,6),first,ready);
			ankle.Lerp(ankle,contact,press);
			idVec3 dir=ankle-hip;
			const float d=idMath::ClampFloat(9.f,upper.Length()+lower.Length()-.5f,dir.Normalize());
			ankle=hip+dir*d;
			const float along=(d*d+upper.LengthSqr()-lower.LengthSqr())/(2*d);
			idVec3 pole(.5f,-.41f,-.85f); pole-=dir*(dir*pole); pole.Normalize();
			knee=hip+dir*along+pole*idMath::Sqrt(Max(0.f,upper.LengthSqr()-along*along));
			boot=idAngles(-68*press+9*tug,-6-7*press,7*press).ToMat3();
		}
		auto bone=[&](int i,const idVec3 &p,const idMat3 &m){
			leg.joints[i].SetTranslation(p); leg.joints[i].SetRotation(m);
		};
		bone(0,vec3_origin,mat3_identity);
		bone(1,hip,OffhandBoneRotation(upper,knee-hip));
		bone(2,knee,OffhandBoneRotation(lower,ankle-knee));
		bone(3,ankle,boot);
		bone(4,ankle+idVec3(3.24512f,-.33116f,-3.93639f)*boot,boot);
		bone(5,vec3_origin,mat3_identity);
		leg.bounds=idBounds(idVec3(-38,-26,-12),idVec3(45,28,77));
		leg.allowSurfaceInViewID=entityNumber+1;
		leg.weaponDepthHack=true;
		leg.noShadow=leg.noSelfShadow=true;
		for ( int i=0;i<4;i++ ) leg.shaderParms[i]=1;
		SubmitHeldModel(leg,finishOrb);
	}
}

void idPlayer::FreeFinishEffects() {
	FreeHeldModelHandle(finishOrb);
	if ( finishLight>=0 ) {
		gameRenderWorld->FreeLightDef(finishLight);
		finishLight=-1;
	}
}

void idPlayer::PresentFinishEffects( float age ) {
	const int impact=GloryImpact(idAI::GLORY_BACKFIRE,false);
	const bool burst=spawnArgs.GetBool("remake_kick_contact");
	if ( age<128 || age>impact+385 || !spawnArgs.FindKey("reprisal_finish_orb") ||
	     (spawnArgs.GetBool("reprisal_stomp_done") && !burst) ) { FreeFinishEffects(); return; }
	renderEntity_t fire={};
	fire.hModel=renderModelManager->FindModel(burst?"reprisal_backfire_burst.prt":"reprisal_backfire_core.prt");
	if ( !fire.hModel || fire.hModel->IsDefaultModel() ) { FreeFinishEffects(); return; }
	fire.origin=spawnArgs.GetVector("reprisal_finish_orb");
	fire.axis=mat3_identity;
	fire.bounds=fire.hModel->Bounds();
	fire.noShadow=fire.noSelfShadow=true;
	for ( int i=0;i<4;i++ ) fire.shaderParms[i]=1;
	fire.shaderParms[SHADERPARM_TIMEOFFSET]=-MS2SEC(meleeStartTime+(burst?impact:128));
	SubmitHeldModel(fire,finishOrb);
	const float glow=burst?1.75f*(1.f-KickRamp(age,impact+21,impact+312)):KickRamp(age,128,298)*(1.05f+.12f*idMath::Sin(age*.064f));
	renderLight_t light={};
	light.axis=mat3_identity;
	light.origin=fire.origin+(GetEyePosition()-fire.origin)*.17f;
	light.pointLight=light.noShadows=light.noSpecular=true;
	light.lightRadius.Set(88,88,84);
	light.shaderParms[SHADERPARM_RED]=glow;
	light.shaderParms[SHADERPARM_GREEN]=glow*.32f;
	light.shaderParms[SHADERPARM_BLUE]=glow*.075f;
	light.shaderParms[SHADERPARM_ALPHA]=1;
	if ( finishLight<0 ) finishLight=gameRenderWorld->AddLightDef(&light);
	else gameRenderWorld->UpdateLightDef(finishLight,&light);
}
