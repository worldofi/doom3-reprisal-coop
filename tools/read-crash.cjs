const fs=require('fs');
const b=fs.readFileSync(process.argv[2]),u=i=>b.readUInt32LE(i),q=i=>b.readBigUInt64LE(i);
if(b.toString('ascii',0,4)!=='MDMP')throw Error('not a Windows dump');
const streams={};
for(let i=0;i<u(8);i++){const d=u(12)+i*12;streams[u(d)]=u(d+8)}
const e=streams[6],m=streams[4];
if(!e||!m)throw Error('missing exception or module list');
const pc=q(e+24);
for(let i=0;i<u(m);i++){
 const a=m+4+108*i,base=q(a),name=u(a+20),cv=u(a+80);
 if(pc>=base&&pc<base+BigInt(u(a+8))){
  console.log({module:b.toString('utf16le',name+4,name+4+u(name)).split('\\').pop(),timestamp:u(a+16),rva:'0x'+(pc-base).toString(16),exception:u(e+8).toString(16),operation:Number(q(e+40)),address:q(e+48).toString(16),pdb:cv&&b.toString('ascii',cv,cv+4)==='RSDS'?b.subarray(cv+4,cv+24).toString('hex'):'none'});
 }
}
console.log('streams',Object.keys(streams));
const md=streams[5];if(md)console.log('ranges',u(md));
const full=streams[9];if(full)console.log('full ranges',q(full));
console.log('module size',u(m+12));
const exe=fs.readFileSync(process.argv[3]),pe=exe.readUInt32LE(60);
console.log('map image size',exe.readUInt32LE(pe+80));
const base=q(m+4),rsp=q(u(e+164)+152);
const names=fs.readFileSync(process.argv[3].replace(/exe$/,'map'),'utf8').split(/\r?\n/).map(x=>x.match(/(\S+)\s+0000000140([0-9a-f]{6}) f /)).filter(Boolean).map(a=>[parseInt(a[2],16),a[1].split('@@')[0]]).sort((a,b)=>a[0]-b[0]);
function fn(v){const r=Number(v-base);if(r<4096||r>0x900000)return;const n=names.findLast(a=>a[0]<=r);if(n)console.log(n[1].slice(0,65),r-n[0]);}
fn(pc);
for(let i=0;i<u(md);i++){
 const a=md+4+i*16,start=q(a),end=start+BigInt(u(a+8));
 if(start<=pc&&pc<end){
 const pos=u(a+12)+Number(pc-start),ofs=Number(pc-base)-4096+exe.readUInt32LE(pe+24+exe.readUInt16LE(pe+20)+20);
 for(const shift of [-96,-64,-32,-16,0,16,32,64,96]){const chunk=b.subarray(pos+shift,pos+shift+16),idx=exe.indexOf(chunk);if(idx>=0&&exe.indexOf(chunk,idx+1)<0){console.log('delta',idx-ofs-shift);fn(pc+BigInt(idx-ofs-shift))}}console.log('instruction window match',b.subarray(pos-32,pos+32).equals(exe.subarray(ofs-32,ofs+32)));
 }
 if(start<=rsp&&rsp<end)for(let v=rsp;v<end&&v<rsp+8192n;v+=8n)fn(q(u(a+12)+Number(v-start)));
}

