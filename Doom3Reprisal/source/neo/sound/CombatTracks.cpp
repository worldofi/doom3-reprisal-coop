// Reprisal custom combat music. GPL-2.0-or-later.
// Decode and analyse files off the render and mixer threads. Only short
// prepared sections survive. No user audio is copied into archives or saves.
#include "CombatTracks.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <locale>
#include <mutex>
#include <sstream>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.h"
#define MA_NO_DEVICE_IO
#define MA_NO_ENCODING
#define MA_NO_ENGINE
#define MA_NO_GENERATION
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_THREADING
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

namespace CombatTracks {
namespace {
constexpr int rate = 44100;
constexpr int grain = rate / 100;
constexpr int maxSeconds = 1200;
constexpr int nCues = 4;
const char *const labels[nCues] = { "build", "drive", "riff", "ending" };
const float targetDB[nCues] = { -17.5f, -15.0f, -13.6f, -14.4f };

std::string Lower(std::string s) {
    for (char &c : s) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return s;
}
#ifdef _WIN32
std::wstring Wide(const std::string &text) {
    const int n = (int)text.size();
    UINT cp = CP_UTF8;
    int count = MultiByteToWideChar(cp,MB_ERR_INVALID_CHARS,text.data(),n,nullptr,0);
    if (!count) { cp = CP_ACP; count = MultiByteToWideChar(cp,0,text.data(),n,nullptr,0); }
    std::wstring out(count,L' ');
    if (count) MultiByteToWideChar(cp,0,text.data(),n,&out[0],count);
    return out;
}
std::string Utf8(const wchar_t *ws) {
    int n = (int)wcslen(ws);
    int count = WideCharToMultiByte(CP_UTF8,0,ws,n,nullptr,0,nullptr,nullptr);
    std::string out(count,' ');
    if (count) WideCharToMultiByte(CP_UTF8,0,ws,n,&out[0],count,nullptr,nullptr);
    return out;
}
#endif

struct File {
    std::string path, title;
    int id;
};
std::vector<File> List(const std::string &root, bool profiles) {
    std::vector<File> result;
    if (root.empty()) return result;
    const std::string dir = root+"/Doom3Reprisal/Music/"+(profiles ? "Profiles/" : "Combat/");
    auto add = [&](const std::string &file) {
        size_t dot = file.rfind('.');
        if (!dot || dot == std::string::npos) return;
        const std::string ext = Lower(file.substr(dot+1));
        if (profiles ? ext!="score" : (ext!="mp3" && ext!="wav" && ext!="flac" && ext!="ogg")) return;
        unsigned key = 2166136261U;
        for (unsigned char c : Lower(file)) key = (key ^ c) * 16777619U;
        result.push_back({dir+file,file,int((key & 0x7ffffffeU)+1)});
    };
#ifdef _WIN32
    WIN32_FIND_DATAW entry;
    HANDLE h = FindFirstFileW(Wide(dir+"*").c_str(), &entry);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(entry.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))
                add(Utf8(entry.cFileName));
        } while (FindNextFileW(h, &entry));
        FindClose(h);
    }
#else
    if (DIR *d=opendir(dir.c_str())) {
        while (dirent *entry=readdir(d)) {
            struct stat st;
            if (lstat((dir+entry->d_name).c_str(),&st)==0 && S_ISREG(st.st_mode)) add(entry->d_name);
        }
        closedir(d);
    }
#endif
    std::sort(result.begin(),result.end(),[](const File &a,const File &b){return Lower(a.title)<Lower(b.title);});
    return result;
}

struct Section {
    double start = 0, duration = 0, lead = 0;
    Section() {}
    Section(double s,double d,double l=0) : start(s), duration(d), lead(l) {}
};
struct Plan {
    Section cue[nCues];
    std::string title = "Auto";
};
struct Profile {
    Plan plan;
    double duration = 0;
    std::vector<int> markers;
};

bool ReadProfile(const File &file,Profile &p) {
#ifdef _WIN32
    FILE *f = _wfopen(Wide(file.path).c_str(),L"rb");
#else
    FILE *f = fopen(file.path.c_str(),"rb");
#endif
    if (!f) return false;
    char data[8192];
    size_t bytes = fread(data,1,sizeof(data),f);
    fclose(f);
    if (!bytes || bytes == sizeof(data)) return false;
    size_t skip = bytes>=3 && !memcmp(data,"\xef\xbb\xbf",3) ? 3 : 0;
    std::istringstream lines(std::string(data+skip,bytes-skip));
    std::string line, key;
    double bpm = 0;
    while (std::getline(lines,line)) {
        std::istringstream s(line.substr(0,line.find('#')));
        s.imbue(std::locale::classic());
        if (!(s>>key)) continue;
        double t;
        if (!(s>>t) || !(t>=0 && t<=maxSeconds)) return false;
        if (key=="duration") p.duration=t;
        else if (key=="bpm") bpm=t;
        else if (key=="rise" || key=="fall") {
            if (t<.1 || p.markers.size()>=16) return false;
            p.markers.push_back(int(std::lround(100*t))*(key=="rise" ? 1 : -1));
        } else {
            int k=0;
            while (k<nCues && key!=labels[k]) ++k;
            double len,lead=0;
            if (k==nCues || !(s>>len) || (k!=3 && !(s>>lead)) || !(lead>=0 && lead<=4)) return false;
            p.plan.cue[k]=Section(t,len,lead);
        }
        if (s>>key) return false;
    }
    if (p.markers.size()<2 || !(bpm>=50 && bpm<=280)) return false;
    for (int k=0;k<nCues;k++) {
        Section &c=p.plan.cue[k];
        if (k<3) c.duration*=240./bpm;
        if (!(c.duration>=(k==3?.5:2.) && c.duration<=(k==3?8.:64.)) ||
            c.start<c.lead || c.start+c.duration+.2>p.duration) return false;
    }
    p.plan.title=file.title;
    return true;
}

// Mono/stereo inputs and different rates are converted in bounded blocks.
// Decode a second sequential pass instead of retaining a full-length album
// track or relying on approximate seeks inside a VBR MP3.
struct Reader {
    ma_decoder decoder{};
    bool open=false;
    explicit Reader(const File &f) {
        ma_decoder_config cfg=ma_decoder_config_init(ma_format_f32,2,rate);
#ifdef _WIN32
        open = ma_decoder_init_file_w(Wide(f.path).c_str(),&cfg,&decoder)==MA_SUCCESS;
#else
        open = ma_decoder_init_file(f.path.c_str(),&cfg,&decoder)==MA_SUCCESS;
#endif
    }
    ~Reader() { if (open) ma_decoder_uninit(&decoder); }
    int Read(float *out,int count) {
        ma_uint64 n=0;
        if (!open) return 0;
        ma_result rc=ma_decoder_read_pcm_frames(&decoder,out,count,&n);
        if (rc!=MA_SUCCESS && rc!=MA_AT_END) return -1;
        return int(n);
    }
};
struct Envelope {
    std::vector<float> rms, accent, density;
    int frames=0;
    float peak=0;
    void Block(const float *stereo,int n) {
        float power=0,edge=0;
        for (int i=0;i<2*n;i+=2) {
            const float a=stereo[i],b=stereo[i+1];
            power+=a*a+b*b;
            if (i) edge+=std::abs(a-stereo[i-2])+std::abs(b-stereo[i-1]);
        }
        float e=std::sqrt(power/(2*n));
        if (!(e>=0 && e<100)) e=0;
        float d=e+std::min(e,edge/(2*n)*2);
        peak=std::max(peak,e);
        accent.push_back(std::max(0.f,d-(density.empty()?d:density.back())));
        rms.push_back(e);
        density.push_back(d);
        frames+=n;
    }
};
// Match a common timing offset at several transitions. A title alone
// cannot tell an album recording from a remix or an extended intro.
bool Match(const Envelope &env,const Profile &p,Plan &out) {
    if (std::abs(p.duration-env.frames/double(rate))>9.) return false;
    int best=0;
    float bestValue=0;
    const int count=(int)env.rms.size();
    for (int off=-650;off<=650;off++) {
        float value=0;
        size_t hits=0;
        for (int mark:p.markers) {
            const int pos=std::abs(mark)+off;
            if (pos<10 || pos+10>=count) continue;
            float a=.0003f,b=.0003f;
            for (int i=0;i<8;i++) {a+=env.rms[pos-i-1]; b+=env.rms[pos+i];}
            if (mark<0) std::swap(a,b);
            if (b>1.8f*a && b>env.peak*.22f) {
                ++hits;
                value+=1.f+std::min(3.f,std::log(b/a));
            }
        }
        if (hits*4>=3*p.markers.size() && value>bestValue) { bestValue=value; best=off; }
    }
    if (!bestValue) return false;
    out=p.plan;
    for (Section &c : out.cue) c.start+=best*.01;
    return true;
}

struct Candidate { int start; float energy; };
Plan Automatic(const Envelope &env) {
    Plan out;
    int m=(int)env.rms.size(),lo=0,hi=m;
    while (lo<hi && env.rms[lo]<env.peak*.04f) ++lo;
    while (hi>lo && env.rms[hi-1]<env.peak*.04f) --hi;
    if (hi-lo<450) return out;
    // Estimate a beat from repeated percussive transients. For music with
    // no clear pulse, favour long even loops with a soft seam.
    int stride=1+(hi-lo)/18000;
    double best=0,period=0.5;
    for (int lag=30;lag<=86;lag++) {
        double dot=0,energy=1e-10;
        for (int i=lo+lag;i<hi;i+=stride) {
            float a=env.accent[i],b=env.accent[i-lag];
            dot+=a*b;
            energy+=a*a+b*b;
        }
        double v=dot/energy;
        if (v>best) { best=v; period=lag*.01; }
    }
    double lag=period*100;
    double top=-1;
    for (int n=int(lag*8)-5;n<=int(lag*8)+5;n++) {
        double dot=0;
        for (int i=lo+n;i<hi;i+=stride) dot+=env.accent[i]*env.accent[i-n];
        if (dot>top && dot>0) { top=dot; period=n/800.; }
    }
    const double bar=4*period;
    const int span=hi-lo;
    double bars=std::floor(std::min(26.,span*.00315)/bar);
    int window=std::min(span-45,int(std::lround(100.*(bars>=1 ? bars*bar : span*.006))));
    const int space=std::max(1,std::min(window,span/4));
    std::vector<Candidate> options;
    // Score whole phrases rather than loud individual shots.
    for (int i=lo;i+window+25<hi;i+=std::max(5,window/14)) {
        float energy=0;
        for (int j=i;j<i+window;j++) energy+=env.density[j];
        options.push_back({i,energy/window});
    }
    if (options.empty()) return out;
    std::sort(options.begin(),options.end(),[](const Candidate &a,const Candidate &b){return a.energy<b.energy;});
    const float maxE=options.back().energy;
    int chosen[3]={};
    for (int k=2;k>=0;k--) {
        float score=-1e9f;
        const float quantile=k==2?.96f:k==1?.60f:.25f;
        const float ideal=std::max(options[size_t(quantile*(options.size()-1))].energy,maxE*(.44f+.2f*k));
        int pos=lo;
        for (auto &cand:options) {
            float v=-std::abs(cand.energy-ideal)/std::max(.000001f,maxE);
            for (int h=k+1;h<3;h++) v-=.95f*std::max(0.f,1.f-std::abs(cand.start-chosen[h])/float(space));
            if (v>score) {score=v;pos=cand.start;}
        }
        chosen[k]=pos;
        int hit=pos;
        for (int j=std::max(lo,pos-35);j<=std::min(hi-window-22,pos+35);j++)
            if (env.accent[j]>env.accent[hit]) hit=j;
        out.cue[k]=Section(hit*.01,window*.01,std::min(.10,hit*.01));
    }
    // A real percussive accent followed by an envelope, not a cut to the
    // stock theme's drum ending.
    int tail=lo;
    for (int j=std::max(lo,hi-2200);j<hi-215;j++)
        if (j==std::max(lo,hi-2200) || env.accent[j]>env.accent[tail]) tail=j;
    out.cue[3]=Section(std::max(0,tail-2)*.01,2.1);
    return out;
}

struct Piece {
    int begin=0,end=0,loop=0;
    std::vector<float> samples;
    bool SetRange(const Section &s,int k,int available) {
        begin=int(std::lround((s.start-s.lead)*rate));
        loop=k==3 ? 0 : int(std::lround((s.lead+.180)*rate));
        end=begin+loop+int(std::lround(s.duration*rate));
        return s.duration>=.45 && begin>=0 && end<=available && end-begin<=69*rate;
    }
    Audio Render(int k) {
        const int n=end-begin;
        if ((int)samples.size()!=n*2) return {};
        double power=0;
        for (float f:samples) {
            if (!std::isfinite(f) || std::abs(f)>32.f) return {};
            power+=double(f)*f;
        }
        double rms=std::sqrt(power/samples.size());
        if (rms<.00005) return {};
        const float gain=float(std::min(12.,std::pow(10.,targetDB[k]/20.)/rms));
        auto clip=std::make_shared<Clip>();
        clip->pcm.resize(samples.size());
        clip->loopStart=loop;
        const int fade=loop ? rate*55/1000 : std::min(n/3,int(rate*.51));
        for (int i=0;i<n;i++) {
            float mix=std::max(0.f,(i-(n-fade))/float(fade-1));
            mix=mix*mix*(3.f-2.f*mix);
            const float g=gain*std::min(1.f,i/220.f);
            for (int c=0;c<2;c++) {
                float v=samples[i*2+c]*(1.f-mix);
                if (loop && mix>0) v+=samples[(loop+i-n)*2+c]*mix;
                v*=g;
                // Keep transients below 0 dBFS without flattening the riff.
                if (std::abs(v)>.83f) v=std::copysign(.83f+.16f*std::tanh((std::abs(v)-.83f)/.16f),v);
                clip->pcm[i*2+c]=short(std::lround(v*32767.f));
            }
        }
        return clip;
    }
};
struct Track {
    File file;
    Plan plan;
    Audio clips[nCues];
};
using Song=std::shared_ptr<Track>;
Song Prepare(const File &file,const std::vector<Profile> &profiles,const std::atomic<bool> &stop) {
    Envelope env;
    constexpr int block=grain*16;
    std::vector<float> buf(block*2);
    {
        Reader in(file);
        if (!in.open) return {};
        while (!stop.load()) {
            int n=in.Read(buf.data(),block);
            if (n<0 || env.frames+n>maxSeconds*rate) return {};
            if (!n) break;
            for (int i=0;i<n;i+=grain) env.Block(buf.data()+2*i,std::min(grain,n-i));
        }
    }
    if (stop || env.peak<.0001f || env.frames<rate*5) return {};
    auto track=std::make_shared<Track>();
    track->file=file;
    for (const Profile &p:profiles) {
        Plan matched;
        if (!Match(env,p,matched)) continue;
        Piece range;
        int k=0;
        for (;k<nCues;k++) if (!range.SetRange(matched.cue[k],k,env.frames)) break;
        if (k==nCues) {track->plan=matched;break;}
    }
    if (track->plan.title=="Auto") track->plan=Automatic(env);
    std::array<Piece,nCues> clips;
    int last=0;
    for (int k=0;k<nCues;k++) {
        auto &piece=clips[k];
        if (!piece.SetRange(track->plan.cue[k],k,env.frames)) return {};
        last=std::max(piece.end,last);
        piece.samples.reserve(2*(piece.end-piece.begin));
    }
    Reader in(file);
    if (!in.open) return {};
    for (int pos=0;pos<last && !stop;) {
        int n=in.Read(buf.data(),block);
        if (n<=0) return {};
        for (Piece &piece:clips) {
            int a=std::max(piece.begin,pos), b=std::min(pos+n,piece.end);
            if (a<b) piece.samples.insert(piece.samples.end(),buf.data()+2*(a-pos),buf.data()+2*(b-pos));
        }
        pos+=n;
    }
    for (int k=0;k<nCues;k++) {
        if (stop || !(track->clips[k]=clips[k].Render(k))) return {};
        std::vector<float>().swap(clips[k].samples);
    }
    return track;
}
// Bound the working set to two songs. Prefetch both before the first
// fight, then retain the active track and its successor. With just two
// files they swap without decoding either one again. Channel references
// keep the retiring PCM alive until the fade completes.
struct Playlist {
    std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    std::atomic<bool> stop{false};
    std::vector<File> files;
    std::vector<Profile> profiles;
    std::vector<std::string> skipped;
    Song current,ready,second;
    bool working=false;
    void Close() {
        {
            std::lock_guard<std::mutex> guard(mutex);
            stop=true;
        }
        wake.notify_all();
        if (worker.joinable()) worker.join();
        std::lock_guard<std::mutex> guard(mutex);
        files.clear();profiles.clear();skipped.clear();
        current.reset();ready.reset();second.reset();
        working=false;
    }
    ~Playlist() {Close();}
    void Run() {
#ifdef _WIN32
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
#endif
        size_t next=0;
        std::unique_lock<std::mutex> guard(mutex);
        while (!stop && !files.empty()) {
            if ((ready && (current || second)) || ((ready || current) && files.size()==1)) {
                working=false;
                wake.wait(guard);
                continue;
            }
            if (next>=files.size()) next=0;
            working=true;
            guard.unlock();
            Song result;
            try {result=Prepare(files[next],profiles,stop);}
            catch (...) { result.reset(); }
            guard.lock();
            if (stop) break;
            if (!result) {
                skipped.push_back(files[next].title);
                files.erase(files.begin()+next);
            } else {
                if (ready) second=std::move(result);
                else ready=std::move(result);
                next++;
            }
        }
        working=false;
    }
};
Playlist &Library() {static Playlist library;return library;}
}

void Start(const char *gameRoot,const char *profileRoot) {
    auto &list=Library();
    list.Close();
    try {
        for (const char *base : {gameRoot,profileRoot}) {
            if (!base || !*base) continue;
            for (const auto &f:List(base,true)) {
                Profile p;
                if (ReadProfile(f,p)) list.profiles.push_back(std::move(p));
            }
            for (const auto &f:List(base,false)) {
                auto same=[&](const File &a){return a.id==f.id;};
                if (std::none_of(list.files.begin(),list.files.end(),same)) list.files.push_back(f);
            }
        }
        if (list.files.empty()) return;
        list.stop=false; list.working=true;
        list.worker=std::thread([&list]{ list.Run(); });
    } catch (...) { list.Close(); }
}
void Shutdown() {Library().Close();}
std::string Status() {
    auto &list=Library();
    std::lock_guard<std::mutex> guard(list.mutex);
    std::ostringstream txt;
    txt.imbue(std::locale::classic());
    txt<<"Combat music | "<<list.files.size()<<" track(s) | "<<list.profiles.size()<<" profile(s)";
    if (list.working) txt<<" | preparing";
    if (list.files.empty()) txt<<" | original score";
    txt<<"\n";
    for (const File &f:list.files) {
        Song s;
        const char *tag="queued";
        if (list.current && list.current->file.id==f.id) {s=list.current;tag="active";}
        if (list.ready && list.ready->file.id==f.id) {s=list.ready;tag="ready";}
        if (list.second && list.second->file.id==f.id) {s=list.second;tag="ready";}
        txt<<"  "<<tag<<" | "<<f.title;
        if (s) {
            txt<<" | "<<s->plan.title;
            for (int k=0;k<nCues;k++) txt<<" | "<<labels[k]<<" "<<s->plan.cue[k].start<<"s";
        }
        txt<<"\n";
    }
    for (const auto &name:list.skipped) txt<<"  skipped | "<<name<<"\n";
    return txt.str();
}
int BeginFight(int savedId) {
    auto &list=Library();
    std::lock_guard<std::mutex> guard(list.mutex);
    if (savedId && list.current && list.current->file.id==savedId) return savedId;
    if (savedId && list.second && list.second->file.id==savedId) std::swap(list.ready,list.second);
    if (list.ready) {
        if (list.current && list.files.size()==2) std::swap(list.current,list.ready);
        else {
            list.current=std::move(list.ready);
            list.ready=std::move(list.second);
        }
        list.wake.notify_one();
    }
    return list.current ? list.current->file.id : 0;
}
Audio ForShader(const char *shader) {
    if (!shader) return {};
    int k;
    if (!std::strcmp(shader,"reprisal_score_build")) k=0;
    else if (!std::strcmp(shader,"reprisal_score_drive")) k=1;
    else if (!std::strcmp(shader,"reprisal_score_riff") || !std::strcmp(shader,"reprisal_score_finale")) k=2;
    else if (!std::strcmp(shader,"reprisal_score_ending")) k=3;
    else return {};
    auto &list=Library();
    std::lock_guard<std::mutex> guard(list.mutex);
    return list.current ? list.current->clips[k] : Audio();
}
void Clip::Gather(int offset,int count,float *out,bool loop) const {
    const int size=int(pcm.size()), first=loopStart*2;
    while (count>0) {
        if (offset>=size) {
            if (!loop || first>=size) {std::fill_n(out,count,0.f);return;}
            offset=first+(offset-first)%(size-first);
        }
        int n=std::min(count,size-offset);
        for (int i=0;i<n;++i) out[i]=float(pcm[offset+i]);
        offset+=n;out+=n;count-=n;
    }
}
}
