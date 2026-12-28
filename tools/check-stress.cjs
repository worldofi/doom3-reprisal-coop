const fs=require('fs'),path=require('path');
const dir=process.argv[2],min=+(process.argv[3]||100);
const read=f=>fs.readFileSync(path.join(dir,f),'latin1');
const points=read('monitor.txt').trim().split(/\r?\n/).map(s=>s.split(' ').slice(1).map(v=>Number(v.replace(',','.'))));
const duration=points.at(-1)[0]-points[0][0];
const ok=(v,label)=>{if(!v){console.log('FAIL',label);process.exitCode=1}};
console.log({duration,intervals:points.length-1,min});
ok(duration>=1800,'runtime');
ok(points.every((p,i)=>!i||p.slice(1).every((v,k)=>v>points[i-1][k+1])),'all logs growing');
for(const role of ['server','one','two']){
 const log=read(role+'/dhewm3log.txt');
 ok(!/overflowed|Reliable messages overflow|message too large|ERROR:|idClipModel::Handle/.test(log),role+' diagnostics');
 for(const id of [0,1]){
  const rows=[...log.matchAll(/^SAMPLE t=(\d+) p=(\d) hp=(-?\d+) spec=0 pos=(.+?) model=.*?legs=(\d+) ammo=(-?\d+) attack=(\d)/gm)].filter(x=>+x[2]===id);
  const returns=rows.filter((x,i)=>i&&+rows[i-1][3]<=0&&+x[3]>0).map(x=>+x[3]);
  const gap=Math.max(...rows.slice(1).map((x,i)=>x[1]-rows[i][1]));
  const positions=new Set(rows.map(x=>x[4])).size;
  console.log(role,id,rows.length,'gap',gap,'positions',positions,'respawn',returns.join(','));
  ok(rows.length>1000&&positions>20&&gap<5000&&returns.length>=3,role+id+' continuity');
  ok(returns.every(h=>h>=min),role+id+' minimum HP');
 }
}
