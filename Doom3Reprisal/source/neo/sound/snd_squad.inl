// Separate cached copies for the possessed squad voices. Localized lines
// are resolved before the cache key is built. No files are generated on disk.
namespace {
bool IsSquadVoice(const idStr &name) {
	return !name.Icmpn("rp_vo/sound/vo/",15);
}
const char *RadioFile(const idStr &name) {
	return IsSquadVoice(name) ? name.c_str()+6 : name.c_str();
}

// Pitch shift by overlapping grains. Phase-align adjacent grains to retain
// the consonants and the timing of the call, including its radio squelch.
void RadioLayer(const float *dry,float *wet,int n,int hz,float ratio,float latency,float amount) {
	const int hop=int(.041f*hz), delay=int(hz*latency);
	const int search=int(hz*.0055f);
	const int skip=Max(1,hz/3800);
	auto at=[&](float t) {
		if ( t<0 || t>=n-1 ) return 0.f;
		const int i=int(t);
		return dry[i]+(dry[i+1]-dry[i])*(t-i);
	};
	int previous=0;
	for ( int cursor=-hop;cursor<n;cursor+=hop ) {
		const int middle=cursor+hop-delay;
		int anchor=middle;
		if ( cursor>=0 && middle>hop && middle<n-hop ) {
			float best=-2.f;
			for ( int offset=-search;offset<=search;offset+=skip ) {
				float a2=.00001f,b2=.00001f,cross=0;
				for ( int j=hop/4;j<hop*3/4;j+=skip ) {
					const float a=at(previous+j*ratio);
					const float b=at(middle+offset+(j-hop)*ratio);
					a2+=a*a; b2+=b*b; cross+=a*b;
				}
				const float score=cross/idMath::Sqrt(a2*b2)-.024f*idMath::Fabs(float(offset)/search);
				if ( score>best ) { best=score; anchor=middle+offset; }
			}
		}
		for ( int j=Max(0,-cursor);j<2*hop && cursor+j<n;++j ) {
			const float weight=.5f-.5f*idMath::Cos(idMath::PI*j/hop);
			wet[cursor+j]+=at(anchor+(j-hop)*ratio)*weight*amount;
		}
		previous=anchor;
	}
}

void RenderRadioVoice(idSoundSample &s) {
	const int hz=s.objectInfo.nSamplesPerSec;
	const int count=s.objectSize;
	// Retail barks are mono at 11025 Hz. Leave unrelated add-on music,
	// long replacement takes and unusual formats untouched.
	if ( s.objectInfo.nChannels!=1 || count<hz/12 || count>hz*5 || !s.nonCacheData ) return;
	const bool ogg=s.objectInfo.wFormatTag==WAVE_FORMAT_TAG_OGG;
	if ( !ogg && (s.objectInfo.wFormatTag!=WAVE_FORMAT_TAG_PCM || s.objectMemSize<count*int(sizeof(short))) ) return;
	idList<float> samples;
	samples.SetNum(count*3);
	float *dry=samples.Ptr(), *shift=dry+count, *result=shift+count;
	memset(shift,0,sizeof(float)*count*2);
	if ( ogg ) {
		idList<float> decoded;
		const int length=s.LengthIn44kHzSamples();
		decoded.SetNum(length+8);
		idSampleDecoder *decoder=idSampleDecoder::Alloc();
		if ( !decoder ) return;
		decoder->Decode(&s,0,length,decoded.Ptr());
		idSampleDecoder::Free(decoder);
		for ( int i=0;i<count;++i ) dry[i]=decoded[i*(44100/hz)]*(1.f/32768.f);
	} else {
		const short *pcm=reinterpret_cast<short*>(s.nonCacheData);
		for ( int i=0;i<count;++i ) dry[i]=pcm[i]*(1.f/32768.f);
	}
	float peak=0.f;
	for ( int i=0;i<count;++i ) peak=Max(peak,idMath::Fabs(dry[i]));
	if ( peak<.003f ) return;
	const float gain=Min(9.f,.92f/peak);
	for ( int i=0;i<count;++i ) dry[i]*=gain;
	// Stagger the low formants and the octave layer to keep the attack of
	// each consonant clear. The third buffer doubles as output storage.
	RadioLayer(dry,shift,count,hz,.826f,.010f,.77f);
	RadioLayer(dry,shift,count,hz,.621f,.036f,.65f);
	RadioLayer(dry,result,count,hz,.498f,.026f,.61f);
	float sub=0,air=0,baseline=0,chest=0;
	const float depth=1.f-idMath::Exp(-2.f*idMath::PI*642.f/hz);
	const float bass=1.f-idMath::Exp(-2.f*idMath::PI*1410.f/hz);
	const float high=1.f-idMath::Exp(-2.f*idMath::PI*96.f/hz);
	const float presence=1.f-idMath::Exp(-2.f*idMath::PI*975.f/hz);
	peak=0;
	for ( int i=0;i<count;++i ) {
		chest+=depth*(result[i]-chest);
		sub+=bass*(shift[i]-sub);
		baseline+=high*(sub-baseline);
		air+=presence*(dry[i]-air);
		const float t=float(i)/hz;
		const float grit=(sub-baseline+chest*1.22f)*(1.19f+.32f*idMath::Sin(2.f*idMath::PI*43.f*t));
		const float snarl=grit/(1.f+.96f*idMath::Fabs(grit));
		const float voice=.45f*dry[i]+.20f*(dry[i]-air)+snarl+chest*.61f;
		const float echo=i>hz/14?.133f*result[i-hz/14]:0.f;
		result[i]=(voice+echo)*Min(1.f,(count-i)*90.f/hz);
		peak=Max(peak,idMath::Fabs(result[i]));
	}
	if ( !(peak>.003f) ) return;
	short *pcm=reinterpret_cast<short*>(soundCacheAllocator.Alloc(count*sizeof(short)));
	const float scale=Min(2.5f,.87f/peak)*32767.f;
	for ( int i=0;i<count;++i ) pcm[i]=short(result[i]*scale);
	soundCacheAllocator.Free(s.nonCacheData);
	s.nonCacheData=reinterpret_cast<byte*>(pcm);
	s.objectMemSize=count*sizeof(short);
	s.objectInfo.wFormatTag=WAVE_FORMAT_TAG_PCM;
	s.objectInfo.nAvgBytesPerSec=hz*sizeof(short);
	s.objectInfo.nBlockAlign=sizeof(short);
}
}
