// Stage a compilable integration candidate; unresolved semantic decisions remain recorded.
const fs=require('node:fs'),path=require('node:path');
const root=path.resolve(__dirname,'..');
const src=path.join(root,'sources/reprisal-kit/Doom3Reprisal/source/neo/game');
const analysis=JSON.parse(fs.readFileSync(path.join(root,'docs/merge-analysis.json'),'utf8'));
const decisions=[];
for(const row of analysis.rows){
  if(row.status==='no-sdk-base') continue;
  const dst=path.join(src,row.file); fs.mkdirSync(path.dirname(dst),{recursive:true});
  if(row.status==='coop-only'){
    fs.copyFileSync(path.join(root,'sources/librecoop/game',row.file),dst); continue;
  }
  let text=fs.readFileSync(path.join(root,'build/merge-analysis',row.file),'utf8');
  let index=0;
  text=text.replace(/^<<<<<<< Reprisal\n([\s\S]*?)^=======\n([\s\S]*?)^>>>>>>> LibreCoop\n/gm,(_,ours,theirs)=>{
    decisions.push({file:row.file,index:++index,reprisal:ours,librecoop:theirs,resolution:'Reprisal retained provisionally; requires semantic review'});
    return ours;
  });
  if(/^<<<<<<< /m.test(text)) throw new Error('Unparsed conflict in '+row.file);
  fs.writeFileSync(dst,text);
}
fs.writeFileSync(path.join(root,'docs/integration-decisions.json'),JSON.stringify(decisions,null,2)+'\n');
console.log(`Staged ${analysis.files} changed files; ${decisions.length} provisional decisions, not a validated port.`);
