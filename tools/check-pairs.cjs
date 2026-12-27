const fs=require('fs'),path=require('path');
function read(role){
 const text=fs.readFileSync(path.join(process.argv[2],role,'dhewm3log.txt'),'latin1');
 const rows=new Map();
 for(const [,map,c,seq,p,hp,pos] of text.matchAll(/^PAIR map=(\S+) c=(\d+) seq=(\d+) p=(\d+) hp=(-?\d+) pos=([-0-9. ]+)\r?\n/gm)){
  rows.set([map,c,seq,p].join(':'),{map,c,seq,p,hp:+hp,x:pos.split(' ').map(Number)});
 }
 return rows;
}
const server=read('server');
for(const role of ['one','two']){
 const rows=read(role);
 for(const map of ['mars_city2','admin'])for(const p of ['0','1']){
  let n=0,h=0,max=0,bad=0,dead=0,missing=0;
  let example;
  for(const [k,v] of rows){
   if(v.p!==p||v.map!=='maps/game/'+map+'.map')continue;
   const s=server.get(k);
   if(!s){missing++;continue}
   n++;
   if(s.hp!==v.hp)h++;
   if(s.hp<=0){dead++;continue}
   const d=Math.hypot(...s.x.map((x,i)=>x-v.x[i]));
   if(d>1)bad++;
   if(d>max){max=d;example=[k,s.x,v.x]}
  }
  console.log(role,map,p,{n,h,dead,missing,bad,max});
  if(n<10||bad||h||missing){process.exitCode=1;if(example)console.log(example)}
 }
}
