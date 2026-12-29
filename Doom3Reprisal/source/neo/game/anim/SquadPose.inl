// Part of GroundCast::Rig. Pose only the current frame. The hand, glove,
// carried equipment and the helmet continue to use their normal bind joints.
void EscortPose(const idDict &s,int now,int hp) {
	const int root=Find("Body2"),hip=Find("Waist"),chest=Find("Chest"),neck=Find("neckcontrol"),head=Find("headcontrol");
	const int l=Find("Lupleg"),r=Find("Rupleg");
	if(root<0 || l<0 || r<0 || chest<0 || head<0)return;
	auto age=[&](const char *k){return now-s.GetInt(k,"-90000");};
	auto wave=[](int t,int in,int hold,int end){return Ramp(t,0,in)*(1.f-Ramp(t,hold,end));};
	auto arm=[&](bool left,const idVec3 &target,float f,float curl) {
		const int a=Find(left?"Luparm":"Ruparm"),b=Find(left?"Lloarm":"Rloarm"),c=Find(left?"Lhand":"Rhand");
		if(a<0 || b<0 || c<0 || f<.001f)return;
		idVec3 to;to.Lerp(P(c),target,f);
		const idMat3 was=joint[c].ToMat3();
		Reach(a,b,c,to,idVec3(-.72f,left?.95f:-.95f,-.53f),f);
		idQuat roll;roll.Slerp(mat3_identity.ToQuat(),(joint[c].ToMat3().Transpose()*was).ToQuat(),f*.8f);
		Turn(c,roll.ToMat3()*idAngles(curl*f,0.f,0.f).ToMat3());
	};
	auto foot=[&](bool left,idVec3 where,float factor) {
		const int a=left?l:r,b=Find(left?"Lloleg":"Rloleg"),c=Find(left?"Lankle_r":"Rankle_r");
		if(b<0 || c<0 || factor<=0)return;
		const idMat3 base=joint[c].ToMat3();
		Reach(a,b,c,where,idVec3(1.f,left?.19f:-.19f,.21f),factor);
		Turn(c,joint[c].ToMat3().Transpose()*base);
	};
	if(s.FindKey("rp_bleed_until")) {
		const float fall=Ramp(age("rp_down_start"),0,448),breath=idMath::Sin(now*.0042f);
		const float side=s.GetInt("rp_wound_side","1");
		Turn(hip,idAngles((24+breath*2)*fall,0,side*7.f*fall).ToMat3());
		Turn(head,idAngles(21*fall,side*8*fall,3*fall).ToMat3());
		const idVec3 wound=s.GetInt("rp_wound_zone")==1?P(side>0?l:r)+idVec3(6,0,-3):P(chest)+idVec3(6,-1,-2);
		arm(true,wound,fall,12);
		return;
	}
	if(s.GetBool("rp_on_ladder") || s.GetBool("rp_gap_air"))return;
	const bool busy=now<s.GetInt("rp_mag_due") || now<s.GetInt("rp_react_lock");
	const bool walking=s.GetBool("rp_walking");
	const float yaw=s.GetFloat("rp_head_yaw"),pitch=s.GetFloat("rp_head_pitch");
	if(!busy) {
		Turn(neck,idAngles(pitch*.35f,yaw*.38f,0).ToMat3());
		Turn(head,idAngles(pitch*.65f,yaw*.62f,0).ToMat3());
	}
	if(s.FindKey("rp_seated") && !s.FindKey("rp_passage")) {
		const int t=s.FindKey("rp_get_up")?Max(0,s.GetInt("rp_seat_age")-age("rp_get_up")*3/2):age("rp_seated");
		const float sink=Ramp(t,85,833),lead=wave(t,404,420,968);
		idVec3 seat=s.GetVector("rp_seat_local");seat.z+=4.5f;
		const idVec3 hips=.5f*(P(l)+P(r));
		Turn(root,mat3_identity,(seat-hips)*sink);
		Turn(hip,idAngles(14*lead+6*sink,0,0).ToMat3());
		for(int sign:{1,-1}) {
			const int a=Find(sign==1?"Lankle_r":"Rankle_r");
			if(a<0)continue;
			const idVec3 end=seat+idVec3(sign==1?21.f:18.f,sign*8.6f,3.8f-seat.z);
			idVec3 pos;pos.Lerp(P(a)-(seat-hips)*sink,end,sink);
			pos.z+=2.9f*lead;
			foot(sign==1,pos,sink);
		}
		arm(false,seat+idVec3(8,-10,5),sink*.78f,15);
		const float sip=wave(age("rp_sip_at")-260,492,1120,1780);
		idVec3 palm; palm.Lerp(seat+idVec3(12,9,5),P(head)+idVec3(6,2,-3.3f),sip);
		arm(true,palm,sink,7-33*sip);
		Turn(head,idAngles(-12*sip,0,0).ToMat3());
		return;
	}
	const int flinch=age("rp_wound_at");
	if(flinch<565) {
		const float f=wave(flinch,91,127,565)*s.GetFloat("rp_hit_force");
		const float sign=s.GetInt("rp_wound_side","1");
		switch(s.GetInt("rp_wound_zone")) {
			case 1:Turn(hip,idAngles(12*f,0,-sign*12*f).ToMat3());break;
			case 2:Turn(Find(sign>0?"Luparm":"Ruparm"),idAngles(-18*f,sign*14*f,0).ToMat3());break;
			case 3:Turn(head,idAngles(-18*f,sign*16*f,8*f).ToMat3());break;
			default:Turn(chest,idAngles(12*f,-sign*13*f,sign*7*f).ToMat3());break;
		}
	}
	if(hp<=31 && !s.GetBool("rp_squad_brace")) {
		const float side=s.GetInt("rp_bad_leg","1"),w=walking?.5f+.5f*idMath::Sin(now*.0086f):.29f;
		Turn(hip,idAngles(5+3*w,0,side*(3+7*w)).ToMat3());
		Turn(chest,idAngles(0,-side*3*w,-side*2*w).ToMat3());
		if(!busy && !s.GetInt("reprisal_escort_target"))arm(true,P(chest)+idVec3(5,-1,-4),.62f,9);
	}
	if(walking && age("rp_high_step")<515) {
		const int a=Find("Lankle_r"),b=Find("Rankle_r");
		if(a>=0 && b>=0) {
			const bool left=P(a).x>P(b).x;
			const float amount=wave(age("rp_high_step"),124,232,515);
			foot(left,P(left?a:b)+idVec3(1,0,s.GetFloat("rp_sole_lift")*amount),amount);
		}
	}
	if(s.GetBool("rp_squad_brace") || now<s.GetInt("rp_kneel")) {
		Turn(hip,idAngles(10,0,0).ToMat3());
		Turn(head,idAngles(now<s.GetInt("rp_study") || now<s.GetInt("rp_kneel")?24.f:4.f,0,0).ToMat3());
	}
	const float jolt=wave(age("rp_glass_start"),85,126,559);
	const float dark=wave(age("rp_dark_start"),158,275,1168);
	Turn(head,idAngles(-8*jolt-13*dark,14*dark,-4*jolt).ToMat3());
	if(age("rp_shield_face")<960) {
		const float f=wave(age("rp_shield_face"),130,400,960);
		Turn(chest,idAngles(13*f,0,-8*f).ToMat3());
		Turn(head,idAngles(14*f,-17*f,0).ToMat3());
		arm(true,P(head)+idVec3(6,-1.7f,3),f,-25);
		return;
	}
	if(busy)return;
	if(age("rp_signal")<1120) {
		const float signal=wave(age("rp_signal"),260,649,1120);
		const float side=s.GetInt("rp_sign_kind")==2?-1.f:1.f;
		arm(true,P(chest)+idVec3(13+3*signal,7+side*7*signal,7+6*signal),signal,-51);
		Turn(Find("Lindex1"),idAngles(-39*signal,0,0).ToMat3());
		return;
	}
	if(!s.FindKey("rp_resting") || walking)return;
	const int t=age("rp_idle_since");
	const float inspect=wave(t,472,1450,2110);
	const float lean=s.GetFloat("rp_wall_side")*wave(age("rp_wall_since"),777,3570,5000);
	if(lean!=0) {
		Turn(hip,idAngles(1,0,-10*lean).ToMat3(),idVec3(0,lean*2,0));
		Turn(chest,idAngles(0,0,-4*lean).ToMat3());Turn(head,idAngles(0,0,9*lean).ToMat3());
	}
	if(inspect<=0)return;
	switch(s.GetInt("rp_idle_action")) {
		case 1:case 2: {
			const bool mag=s.GetInt("rp_idle_action")==1;
			const float rotate=wave(t-411,256,638,1295);
			Turn(head,idAngles(29*inspect,(mag?9:-9)*inspect,0).ToMat3());
			Turn(Find("Ruparm"),idAngles(-30*inspect,8*inspect,5*rotate).ToMat3());
			Turn(Find("Rloarm"),idAngles(-13*inspect,0,-21*rotate).ToMat3());
			const int right=Find("Rhand");
			if(right>=0)arm(true,P(right)+idVec3(mag?1.f:5.f,1,mag?-2-4*rotate:2),inspect,mag?8:-11);
			break;
		}
		case 3: {
			const float wipe=Ramp(t,520,1375);
			Turn(head,idAngles(9*inspect,-12*inspect+21*wipe*inspect,0).ToMat3());
			arm(true,P(head)+idVec3(5.1f,-4.f+wipe*9,4.7f),inspect,-35);
			break;
		}
	}
}
