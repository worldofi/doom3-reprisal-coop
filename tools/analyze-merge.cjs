// Compare the two game implementations against the upstream SDK without modifying either.
const fs = require('node:fs');
const path = require('node:path');
const cp = require('node:child_process');
const root = path.resolve(__dirname, '..');
const reprisal = path.join(root, 'sources/reprisal-kit/Doom3Reprisal/source/neo/game');
const coop = path.join(root, 'sources/librecoop/game');
const sdk = path.join(root, 'sources/dhewm3-sdk/game');
const target = path.join(root, 'build/merge-analysis');
fs.mkdirSync(target, {recursive:true});
fs.mkdirSync(path.join(root,'docs'), {recursive:true});
const scratch=path.join(target,'normalized'); fs.mkdirSync(scratch,{recursive:true});
function walk(dir, prefix='') {
  return fs.readdirSync(dir, {withFileTypes:true}).flatMap(e => {
    const rel = path.join(prefix, e.name);
    return e.isDirectory() ? walk(path.join(dir,e.name),rel) : [rel];
  });
}
const read = p => fs.readFileSync(p,'utf8').replace(/\r\n/g,'\n');
const rows=[];
for (const rel of walk(coop).filter(p=>/\.(cpp|h|inl)$/.test(p))) {
  const c=path.join(coop,rel), r=path.join(reprisal,rel), b=path.join(sdk,rel);
  if (!fs.existsSync(r) || !fs.existsSync(b)) {
    rows.push({file:rel,status:!fs.existsSync(r)?'coop-only':'no-sdk-base'}); continue;
  }
  if(read(c)===read(b)) continue;
  if(read(c)===read(r)) continue;
  for (const [label,p] of [['reprisal',r],['base',b],['coop',c]]) fs.writeFileSync(path.join(scratch,label),read(p));
  const merged=cp.spawnSync('git',['merge-file','-p','-L','Reprisal','-L','SDK','-L','LibreCoop',path.join(scratch,'reprisal'),path.join(scratch,'base'),path.join(scratch,'coop')],{encoding:'utf8',maxBuffer:32*1024*1024});
  if(merged.error || merged.status<0 || merged.status===null) throw merged.error||new Error(rel);
  const conflicts=(merged.stdout.match(/^<<<<<<< /gm)||[]).length;
  rows.push({file:rel,status:conflicts?'conflict':'automatic',conflicts});
  const out=path.join(target,rel); fs.mkdirSync(path.dirname(out),{recursive:true});
  fs.writeFileSync(out,merged.stdout);
}
fs.writeFileSync(path.join(root,'docs/merge-analysis.json'),JSON.stringify({
  base:'dhewm3-sdk HEAD (comparison reference; not asserted to be the original common ancestor)',
  files:rows.length, conflictingFiles:rows.filter(r=>r.status==='conflict').length,
  conflictHunks:rows.reduce((s,r)=>s+(r.conflicts||0),0), rows
},null,2)+'\n');
console.log(JSON.stringify({files:rows.length,conflictingFiles:rows.filter(r=>r.status==='conflict').length,conflictHunks:rows.reduce((s,r)=>s+(r.conflicts||0),0)}));
