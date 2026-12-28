const fs=require('fs');
const map=process.argv[2]||'mars_city1';
const entities=fs.readFileSync('logs/'+map+'.map','utf8').split(/\/\/ entity \d+/).map(s=>Object.fromEntries([...s.split('// primitive')[0].matchAll(/^"([^"]+)" "([^"]*)"/gm)].map(([,k,v])=>[k,v]))).filter(e=>e.classname);
const coords=process.argv.slice(3,6).map(Number);
const pattern=new RegExp(process.argv[6]||'info_player|func_door|elevator|trigger_once|monster_npc|item_pda','i');
const dist=e=>Math.round(Math.hypot(...(e.origin||'0 0 0').split(' ').map((v,i)=>v-coords[i])));
for(const e of entities.filter(e=>pattern.test(e.classname+' '+e.name)).sort((a,b)=>dist(a)-dist(b)).slice(0,20))console.log(e.name,e.origin,e.angle||'',e.call||e.target||e.gui||'');
