const fs=require('fs');
const decisions=require('../docs/integration-decisions.json');
const norm=s=>s.replace(/\/\/[^\n]*/g,'').replace(/\s+/g,'');
const rows=decisions.map(({file,index,reprisal,librecoop})=>{
 const t=norm(fs.readFileSync('sources/reprisal-kit/Doom3Reprisal/source/neo/game/'+file.replaceAll('\\','/'),'latin1'));
 const match=s=>norm(s).length>0?t.includes(norm(s)):null;
 return {file,index,reprisal:match(reprisal),librecoop:match(librecoop),review:'manual review needed'};
});
fs.writeFileSync('docs/conflict-scan.json',JSON.stringify(rows,null,2));
console.log(rows.length,rows.filter(r=>r.librecoop===false).length);
