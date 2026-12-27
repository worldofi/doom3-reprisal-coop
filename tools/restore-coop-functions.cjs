const fs=require('node:fs'),path=require('node:path');
const root=path.resolve(__dirname,'..');
const jobs={
 'ai/AI.cpp':['idAI::Init_CoopScriptFix'],
 'Player.cpp':['idInventory::CS_Give','idPlayer::CS_Give','idPlayer::CS_SavePersistantInfo','idPlayer::CS_GiveItem','idPlayer::CS_GivePDA','idPlayer::GetViewAngles','idPlayer::Event_EnableFallDamage','idPlayer::Event_EnableReadClientPhysics','idPlayer::CS_GiveEmail','idPlayer::CS_GiveSecurity','idPlayer::DisableClientsideMovement','idPlayer::GetFocusCharacter','idPlayer::CanHaveClientsideMovement'],
 'WorldSpawn.cpp':['idWorldspawn::InitializateMapScript'],
 'script/Script_Thread.cpp':['idThread::Event_GetSkill','idThread::Event_NumPlayers','idThread::Event_GetClosestPlayer','idThread::Event_KillEntities']
};
function extract(s,name,filter=()=>true){
 const re=new RegExp('^.*\\b'+name+'\\s*\\([^;]*?\\)\\s*(?:const\\s*)?\\{','gm');
 const match=[...s.matchAll(re)].find(m=>filter(m[0])); if(!match) throw new Error(name);
 const start=match.index,open=start+match[0].length-1;
 const mask=s.slice(open).replace(/\/\*[\s\S]*?\*\/|\/\/[^\n]*|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'/g,m=>m.replace(/[^\n]/g,' '));
 let depth=0; for(let i=0;i<mask.length;i++) {if(mask[i]==='{')depth++; if(mask[i]==='}'&&--depth===0)return s.slice(start,open+i+1);}
 throw new Error('Unbalanced '+name);
}
for(const [file,names] of Object.entries(jobs)){
 const original=fs.readFileSync(path.join(root,'sources/librecoop/game',file),'utf8').replace(/\r\n/g,'\n');
 const dst=path.join(root,'sources/reprisal-kit/Doom3Reprisal/source/neo/game',file);
 let text=fs.readFileSync(dst,'utf8');
 for(const name of names){if(new RegExp('^.*\\b'+name+'\\s*\\([^;]*?\\)\\s*\\{','m').test(text)) continue;text+='\n\n'+extract(original,name)+'\n';}
 if(file==='Player.cpp'){
   const teleport=extract(original,'idPlayer::Teleport',s=>!s.includes('destination'));
   const first=text.indexOf(teleport);
   if(first<0) text+='\n'+teleport+'\n';
   else {let duplicate;while((duplicate=text.indexOf(teleport,first+teleport.length))>=0)text=text.slice(0,duplicate)+text.slice(duplicate+teleport.length);}
 }
 fs.writeFileSync(dst,text);
}
module.exports={extract};
