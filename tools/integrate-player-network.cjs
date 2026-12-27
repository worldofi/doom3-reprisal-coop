// Retain the complete paired network codec and prediction loop from LibreCoop.
// Reprisal's single-player snapshots do not contain the coop view/physics state.
const fs=require('node:fs'),path=require('node:path');
const {extract}=require('./restore-coop-functions.cjs');
const root=path.resolve(__dirname,'..');
const dst=path.join(root,'sources/reprisal-kit/Doom3Reprisal/source/neo/game/Player.cpp');
let text=fs.readFileSync(dst,'utf8').replace(/\r\n/g,'\n');
const source=fs.readFileSync(path.join(root,'sources/librecoop/game/Player.cpp'),'utf8').replace(/\r\n/g,'\n');
for(const name of ['ClientPredictionThink','WriteToSnapshot','ReadFromSnapshot','WritePlayerStateToSnapshot','ReadPlayerStateFromSnapshot','IsPhysicsFrameClientside','ClientsideMovementThink']){
 const key='idPlayer::'+name;
 const replacement=extract(source,key);
 try{text=text.replace(extract(text,key),replacement);}catch(error){if(error.message!==key)throw error;text+='\n'+replacement+'\n';}
}
fs.writeFileSync(dst,text);
