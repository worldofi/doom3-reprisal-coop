// Model space: X toward the target, Y toward the throwing arm, Z up.
// The left wrist is measured from the moving shoulder. Keep the rifle
// parented to the right hand and clear its muzzle before bringing the frag up.
namespace guardPitch {
struct key_t {
	int ms;
	idVec3 wrist, elbow, body, rifle;
};
static const key_t keys[] = {
	//      wrist            elbow pole          torso P/Y/R         gun down / out / cant
	{    0, idVec3(10,-6,-15),    idVec3(-.65f,1,-1),       idVec3( 0, 0, 0),          idVec3( 0,  0, 0) },
	{  105, idVec3(10,-3,-15),    idVec3(-.62f,1,-.8f),     idVec3( 2, 1, 1),          idVec3( 6, -6,-3) },
	{  218, idVec3( 6, 1,-18),    idVec3(-.6f,1,-.5f),      idVec3( 6, 4, 3),          idVec3(17,-12,-6) },
	{  300, idVec3( 8, 2,-16),    idVec3(-.72f,1,-.5f),     idVec3( 5, 6, 2),          idVec3(22,-16,-7) },
	{  420, idVec3(12, 3, -8),    idVec3(-.9f,1,-.65f),     idVec3( 1, 9, 1),          idVec3(27,-18,-7) },
	{  535, idVec3(12, 4,  1),    idVec3(-.8f,1,-1),        idVec3(-1,14, 0),          idVec3(31,-21,-8) },
	{  660, idVec3( 6, 7,  8),    idVec3(-.35f,1,-.74f),    idVec3(-4,21,-4),          idVec3(33,-22,-9) },
	{  758, idVec3(-3, 8, 11),    idVec3( .28f,1,-.32f),    idVec3(-6,26,-6),          idVec3(32,-22,-8) },
	{  810, idVec3(-7, 7, 12),    idVec3( .45f,1,-.12f),    idVec3(-5,24,-6),          idVec3(31,-23,-7) },
	{  858, idVec3(-5, 6, 14),    idVec3( .75f,1,-.16f),    idVec3(-2,16,-4),          idVec3(30,-24,-6) },
	{  907, idVec3( 7, 5, 16),    idVec3( .57f,1,-.32f),    idVec3( 4, 1, 0),          idVec3(30,-25,-6) },
	{ releaseMS,idVec3(18,4,10),  idVec3( .25f,1,-.62f),    idVec3( 9,-12,4),          idVec3(31,-24,-6) },
	{  986, idVec3(20, 1,  0),    idVec3(-.32f,1,-.92f),    idVec3(12,-19,6),          idVec3(29,-23,-6) },
	{ 1040, idVec3(16,-4, -9),    idVec3(-.7f,1,-1),        idVec3(14,-21,6),          idVec3(26,-20,-6) },
	{ 1115, idVec3(10,-6,-14),    idVec3(-.98f,1,-.78f),    idVec3(10,-15,4),          idVec3(21,-15,-5) },
	{ 1205, idVec3( 9,-5,-16),    idVec3(-.84f,1,-.7f),     idVec3( 4, -6,2),          idVec3(12, -9,-3) },
	{ 1300, idVec3(10,-6,-15),    idVec3(-.7f,1,-.9f),      idVec3( 0,  1,0),          idVec3( 2, -2,-1) },
	{ durationMS,idVec3(10,-6,-15),idVec3(-.65f,1,-1),      idVec3( 0,  0,0),          idVec3( 0,  0, 0) }
};

// C1 interpolation on unevenly spaced keys. Stop at local extrema so a
// fast release cannot pull the elbow past the reach limit or snap it back.
static idVec3 sample( int i, float t, idVec3 key_t::*field ) {
	const int last = sizeof(keys)/sizeof(*keys)-1;
	const key_t &a=keys[Max(0,i-1)], &b=keys[i], &c=keys[i+1], &d=keys[Min(last,i+2)];
	const float span=float(c.ms-b.ms);
	const idVec3 u=(b.*field-a.*field)/float(Max(1,b.ms-a.ms));
	const idVec3 v=(c.*field-b.*field)/span;
	const idVec3 w=(d.*field-c.*field)/float(Max(1,d.ms-c.ms));
	auto tangent=[](float x,float y) { return x*y<=0.f ? 0.f : 2.f*x*y/(x+y); };
	idVec3 result=b.*field+(c.*field-b.*field)*(t*t*(3-2*t));
	for (int k=0;k<3;++k)
		result[k]+=span*t*(1-t)*((1-t)*tangent(u[k],v[k])-t*tangent(v[k],w[k]));
	return result;
}

static void Pose( const idDict &args, const idDeclModelDef &rig, int now, idJointQuat *pose ) {
	const bool follow=args.FindKey("reprisal_frag_follow")!=NULL;
	const int ms=follow ? releaseMS+now-args.GetInt("reprisal_frag_follow") :
	                      Min(releaseMS,now-args.GetInt("reprisal_frag_start"));
	if ( ms<=0 || ms>=durationMS ) return;
	const int count=rig.Joints().Num();
	if (count<2 || count>256) return;
	int k=0;
	while (keys[k+1].ms<ms) ++k;
	const float t=float(ms-keys[k].ms)/(keys[k+1].ms-keys[k].ms);
	auto index=[&](const char *name) { const jointInfo_t *j=rig.FindJoint(name); return j ? int(j->num) : -1; };
	const int arm=index("Luparm"),elbow=index("Lloarm"),hand=index("Lhand");
	if (arm<1 || elbow<1 || hand<1) return;
	idJointMat *m=(idJointMat *)_alloca16(count*sizeof(*m));
	RiseMatrices(rig,pose,m);
	const int *parents=rig.JointParents();
	auto tilt=[&](const char *name,const idVec3 &p) {
		const int i=index(name);
		if (i<1 || parents[i]<0) return;
		const idMat3 delta=idAngles(p.x,p.y,p.z).ToMat3();
		pose[i].q=(m[i].ToMat3()*delta*m[parents[i]].ToMat3().Transpose()).ToQuat();
	};
	const idVec3 body=sample(k,t,&key_t::body), gun=sample(k,t,&key_t::rifle);
	tilt("Waist",body*.42f);
	tilt("Chest",body*.58f);
	tilt("headcontrol",body*-.78f);
	// The rifle's yaw lags the shoulder turn. Use the existing weapon
	// joint hierarchy for the SMG and its plasma rifle attachment.
	const idVec3 cradle(gun.x-.45f*body.x,gun.y-.69f*body.y,gun.z);
	tilt("Ruparm",cradle*.26f);
	tilt("Rloarm",cradle*.57f);
	tilt("Rhand",cradle*.17f);
	RiseMatrices(rig,pose,m);
	const float reach=(m[elbow].ToVec3()-m[arm].ToVec3()).Length()+
	                  (m[hand].ToVec3()-m[elbow].ToVec3()).Length();
	const idVec3 wrist=m[arm].ToVec3()+sample(k,t,&key_t::wrist)*idMath::ClampFloat(.8f,1.22f,reach/21.55f);
	const idVec3 pole=sample(k,t,&key_t::elbow);
	const float grip=RiseEase(ms/210.f)*(1.f-RiseEase((ms-1100)/245.f));
	const float snap=RiseEase((ms-904)/74.f)*(1-RiseEase((ms-990)/96.f));
	ReachHand(rig,pose,m,false,wrist,pole,idVec3(.05f,0,-.36f)*snap,grip,true);
	// Uncurl at release. The fingers close again as the palm meets the fore-end.
	const float open=RiseEase((ms-928)/49.f)*(1.f-RiseEase((ms-1030)/161.f));
	for (const char *name : {"Lindex2","Lfings2","Lthumb2"}) {
		const int i=index(name);
		if (i>0) pose[i].q=(idAngles(0,-18.f*open,0).ToMat3()*pose[i].q.ToMat3()).ToQuat();
	}
}
} // namespace guardPitch
