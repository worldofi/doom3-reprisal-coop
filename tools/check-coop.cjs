const fs=require('fs'), path=require('path');
const root=process.argv[2];
const dist=(a,b)=>Math.hypot(...a.map((v,i)=>v-b[i]));
const check=(ok,name)=>{console.log(ok?'PASS':'FAIL',name);if(!ok)process.exitCode=1};

for(const role of ['server','one','two']){
 const log=fs.readFileSync(path.join(root,role,'dhewm3log.txt'),'latin1');
 const [first,admin='']=log.split('TEST_MAP maps/game/admin.map');
 check(!/overflowed|Reliable messages overflow|outside world bounds/.test(log),'transition diagnostics');
 check([0,1].every(i=>new RegExp('SAMPLE t=[1-9]\\d{3,} p='+i+' hp=[1-9]\\d* spec=0').test(admin)),'both alive in admin');
 check(/name=monster_zsec_pistol_2 hp=[1-9]\d* target=[01]/.test(first)&&first.includes('name=monster_zsec_pistol_2 hp=-999 target=-1'),'AI death and target release');
 check([0,1].every(i=>new RegExp('p='+i+' .*hidden=1').test(admin)&&new RegExp('p='+i+' .*model=[0-9]+ hidden=0 body=1').test(admin.slice(admin.lastIndexOf('hidden=1')))),'models restored after scene');
 console.log('AI targets seen', [...new Set([...first.matchAll(/name=monster_zsec_pistol_2 hp=\d+ target=([01])/g)].map(m=>m[1]))]);
 check(first.includes('name=func_door_240 open=0 pos=-224 ')&&first.includes('name=func_door_240 open=1 pos=-266 '),'door travel');
 const samples=[...first.matchAll(/^SAMPLE t=(\d+) p=(\d) hp=(-?\d+) spec=0 pos=(.+?) model=(-?\d+) hidden=(\d) body=(\d) legs=(\d+) ammo=(-?\d+) attack=(\d)/gm)].map(([,t,p,h,pos,m,hidden,b,l,a,f])=>({t:+t,p:+p,h:+h,x:pos.split(' ').map(Number),model:+m>=0&&hidden=='0'&&b=='1',l:+l,a:+a,f:+f}));
 console.log(role,samples.length);
 check(!log.includes('idClipModel::Handle')&&!log.includes('ERROR:'),'diagnostics');
 const players=[0,1].map(i=>samples.filter(s=>s.p===i));
 const start=players.map(p=>p.find(s=>s.t>1500&&s.t<5000));
 check(start.every(Boolean)&&dist(start[0].x,start[1].x)>=32,'separation');
 if(!start.every(Boolean))continue;
 for(const [i,p] of players.entries()){
  check(p.some(s=>s.model&&s.h>0&&s.t>6000&&dist(s.x,start[i].x)>40&&s.l!==start[i].l),'movement & animation '+i);
  check(p.some(s=>s.a===15)&&(role==='server'?p.some(s=>s.f):first.includes('NET_FIRE p='+i))&&p.some(s=>s.a>0&&s.a<15&&s.t>8500),'fire '+i);
 }
 const [a,b]=players;
 const cp={x:fs.readFileSync(path.join(root,'server','dhewm3log.txt'),'latin1').match(/TEST_CP (.+)/)?.[1].trim().split(' ').map(Number)||[]},death=a.find(s=>s.h<=0&&s.t>10000),resp=a.find(s=>s.t>death?.t+500&&s.h===100&&s.model&&Math.abs(s.x[2]-cp.x[2])<3);
 check(b.some(s=>s.h<100&&s.t>8000),'damage');
 console.log('checkpoint / death / respawn',cp?.x,death?.x,resp?.x);
 const nearby=resp&&b.find(s=>Math.abs(s.t-resp.t)<300&&s.h>0&&Math.abs(s.x[0]-cp.x[0])<32&&Math.abs(s.x[1]-cp.x[1])<32);
 const adjacent=nearby&&Math.abs(dist(resp.x,cp.x)-44)<1&&dist(resp.x,nearby.x)>=32;
 check(resp&&cp.x.length===3&&dist(cp.x,start[0].x)>40&&dist(cp.x,death.x)>30&&(dist(cp.x,resp.x)<3||adjacent),'checkpoint respawn');

}


require('./check-pairs.cjs');
