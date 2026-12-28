param([switch]$LateJoin,[string]$VerifyGame,[ValidateSet(0,2,4,8,16)][int]$Limb=0,[string]$Map='game/mars_city2',[ValidateRange(15,45)][int]$Seconds=25,[int]$BasePort=31666,[switch]$FriendlyFire,[ValidateRange(1,200)][int]$MinHP=100)
$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$bin=Resolve-Path build/route03/Release
foreach($dll in 'SDL2.dll','OpenAL32.dll','libcurl-4.dll'){Copy-Item "runtime/coop/bin/$dll" $bin -Force}
$run=New-Item -ItemType Directory "logs/run-$(Get-Date -Format yyyyMMdd-HHmmss)"
$run.FullName
$children=@()
try{
 foreach($role in 'server','one','two'){
  $homeDir=New-Item -ItemType Directory (Join-Path $run $role)
  $exe=if($role -eq 'server'){'dhewm3ded.exe'}else{'dhewm3.exe'}
  $info=[Diagnostics.ProcessStartInfo]::new((Join-Path $bin $exe))
  $info.UseShellExecute=$false
  $info.WorkingDirectory=$bin.Path
  $info.Environment['REPRISAL_COOP_HOME']=$homeDir.FullName
  $info.Environment["COOP_TEST"]="1"
  $info.Environment["COOP_GEAR"]="1"; if($VerifyGame){$info.Environment["COOP_VERIFY"]="1"}else{$info.Environment["COOP_FOCUS"]="1"};if($Limb){$info.Environment["COOP_LIMB"]="$Limb"}
  $params=@{si_coopFriendlyFire=[int]$FriendlyFire.IsPresent;si_coopRespawnHealth=$MinHP;fs_basepath=(Resolve-Path runtime/integrated).Path;fs_savepath=$homeDir.FullName;fs_configpath=$homeDir.FullName;fs_game='Doom3Reprisal';net_ip='127.0.0.1';net_port=($BasePort+$children.Count);net_LANServer=1;net_clientDownload=0;net_serverDownload=0;g_clientsideDamage=0;net_clientSideMovement=0;logFile=2;g_spawnInCheckpoints=1;si_pure=0;si_maxPlayers=2;si_gameType='Coop';g_skill=1;si_map=$Map;r_fullscreen=0;r_mode=15;s_noSound=1;ui_name=$role}
  if($VerifyGame){$params.fs_basepath=(Resolve-Path $VerifyGame).Path;$params.image_anisotropy=16;$params.image_downSize=0;$params.image_downSizeBump=0;$params.image_downSizeSpecular=0;$params.image_forceDownSize=0}
  foreach($k in $params.Keys){foreach($a in '+set',$k,([string]$params[$k])){$info.ArgumentList.Add($a)}}
  if($role -eq 'server'){$info.ArgumentList.Add('+spawnServer')}else{$info.ArgumentList.Add('+connect');$info.ArgumentList.Add("127.0.0.1:$BasePort")}
  $children+=[Diagnostics.Process]::Start($info)
  if($LateJoin -and $role -eq 'one'){Start-Sleep 10}else{Start-Sleep 3}
 }
 Start-Sleep $Seconds
 foreach($p in $children){if($p.HasExited){throw "Early exit $($p.ExitCode)"}}
}finally{
 foreach($p in $children){if(!$p.HasExited){$p.Kill();$null=$p.WaitForExit(5000)}}
}







