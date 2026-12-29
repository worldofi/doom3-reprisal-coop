// Author the rung cycle directly on the marine skeleton, before mapping
// the local player pose to the two guard rigs. The leading hand and the
// opposite boot trade support on alternating half-cycles. Keep the two
// segment lengths and solve elbows and knees towards their own poles.
static void EscortRungs(idJointQuat *pose,const jointAnimInfo_t *info,int frame,int gun) {
	const float phase=frame/40.f;
	const float wave=phase*2.f*idMath::PI;
	idVec3 pos[75];idMat3 axis[75];
	const auto sample=[&](int j) {
		const int up=info[j].parentNum;
		axis[j]=pose[j].q.ToMat3();
		pos[j]=pose[j].t;
		if(up>=0){axis[j]*=axis[up];pos[j]=pos[up]+pos[j]*axis[up];}
	};
	const auto turn=[&](int j,const idMat3 &rot) {
		pose[j].q=(rot*axis[info[j].parentNum].Transpose()).ToQuat();
		sample(j);
	};
	const auto swing=[](idVec3 start,idVec3 end) {
		start.Normalize();end.Normalize();
		const idVec3 c=end.Cross(start);
		idQuat q(c.x,c.y,c.z,1.f+idMath::ClampFloat(-.9999f,1.f,start*end));
		q.Normalize();return q.ToMat3();
	};
	for(int j=0;j<75;j++)sample(j);
	pose[1].t+=idVec3(-5.f-.5f*idMath::Cos(2*wave),1.25f*idMath::Sin(wave),-5.8f+.38f*idMath::Cos(2*wave));
	sample(1);sample(2);
	for(int j=3;j<75;j++)sample(j);
	turn(17,axis[17]*idAngles(14,3.f*idMath::Sin(wave),2.f*idMath::Cos(wave)).ToMat3());
	for(int j=18;j<75;j++)sample(j);
	const auto reach=[&](int a,int b,int c,idVec3 goal,idVec3 pole) {
		const idVec3 root=pos[a],first=pos[b]-root,second=pos[c]-pos[b];
		const float u=first.Length(),v=second.Length();
		idVec3 dir=goal-root;
		const float len=idMath::ClampFloat(idMath::Fabs(u-v)+.1f,u+v-.08f,dir.Normalize());
		const float proj=(len*len+u*u-v*v)/(2.f*len);
		pole-=dir*(dir*pole);pole.Normalize();
		const idVec3 elbow=root+dir*proj+pole*idMath::Sqrt(Max(0.f,u*u-proj*proj));
		const idMat3 endAxis=axis[c];
		turn(a,axis[a]*swing(first,elbow-root));
		turn(b,axis[b]*swing(second,root+dir*len-elbow));
		turn(c,endAxis);
	};
	for(int side=0;side<2;side++) {
		const float sign=side?-1.f:1.f;
		for(int hand=0;hand<=1;hand++) {
			float at=phase+((side^hand)?.5f:0.f);
			at-=idMath::Floor(at);
			const float k=idMath::ClampFloat(0,1,(at-.5f)*2.f);
			// A planted contact stays at the same world height while the
			// hips advance. Only the free limb lifts clear of the rung.
			const float advance=40.f*(k*k*(3.f-2.f*k)-at);
			const float lift=idMath::Sin(idMath::PI*k);
			if(hand)reach(side?41:25,side?42:26,side?43:27,
				idVec3(12.6f-4.f*lift,sign*8.8f,68.f+advance),idVec3(-.6f,sign*.95f,-.7f));
			else reach(side?10:4,side?11:5,side?12:6,
				idVec3(9.f-5.2f*lift,sign*7.7f,25.f+advance),idVec3(1.f,sign*1.35f,.2f));
		}
	}
	// The gun is integral to the guard mesh. Sling it across the shoulder
	// blades while both palms are working, retaining all barrel children.
	for(int j=1;j<75;j++)sample(j);
	const int parent=info[gun].parentNum;
	const idVec3 socket=pos[22]+idVec3(-10.f,-4.f,-8.f);
	pose[gun].t=(socket-pos[parent])*axis[parent].Transpose();
	pose[gun].q=(idAngles(-46.f,90.f,0.f).ToMat3()*axis[parent].Transpose()).ToQuat();
}
