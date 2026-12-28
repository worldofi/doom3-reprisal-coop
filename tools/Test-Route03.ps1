param([string]$Map='game/mars_city1',[int]$Seconds=132,[switch]$Stress,[int]$BasePort=30666,[switch]$FriendlyFire,[ValidateRange(1,200)][int]$MinHP=100)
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
  $info.Environment['COOP_TEST']='1'
  if($Stress){$info.Environment["COOP_STRESS"]="1"}
  $route=Join-Path $homeDir 'input.txt'
  Set-Content $route "0 0 0 0 0" -Encoding ascii
  $info.Environment['COOP_ROUTE']=$route
  $params=@{si_coopFriendlyFire=[int]$FriendlyFire.IsPresent;si_coopRespawnHealth=$MinHP;fs_basepath=(Resolve-Path runtime/integrated).Path;fs_savepath=$homeDir.FullName;fs_configpath=$homeDir.FullName;fs_game='Doom3Reprisal';net_ip='127.0.0.1';net_port=($BasePort+$children.Count);net_LANServer=1;net_clientDownload=0;net_serverDownload=0;g_clientsideDamage=0;net_clientSideMovement=0;logFile=2;g_spawnInCheckpoints=1;si_pure=0;si_maxPlayers=2;si_gameType='Coop';g_skill=1;si_map=$Map;r_fullscreen=0;r_mode=3;s_noSound=1;ui_name=$role}
  foreach($k in $params.Keys){foreach($a in '+set',$k,([string]$params[$k])){$info.ArgumentList.Add($a)}}
  if($role -eq 'server'){$info.ArgumentList.Add('+spawnServer')}else{$info.ArgumentList.Add('+connect');$info.ArgumentList.Add("127.0.0.1:$BasePort")}
  $children+=[Diagnostics.Process]::Start($info)
  Start-Sleep 3
 }
 if($Stress){
  $Seconds=[Math]::Max(1800,$Seconds)
  $timer=[Diagnostics.Stopwatch]::StartNew()
  $logs=@('server','one','two') | ForEach-Object {Join-Path $run "$_\dhewm3log.txt"}
  do{
   Start-Sleep 3
   if($timer.Elapsed.TotalSeconds -gt 150){throw 'Clients did not join'}
  }until(@($logs | Where-Object {(Test-Path $_) -and (Select-String -Path $_ -Pattern '^SAMPLE .*p=1 .*spec=0' -Quiet)}).Count -eq 3)
  $timer.Restart()
  do{
   $sizes=foreach($log in $logs){(Get-Item $log).Length}
   "$([datetime]::UtcNow.ToString('o')) $($timer.Elapsed.TotalSeconds) $sizes" | Add-Content (Join-Path $run 'monitor.txt')
   foreach($p in $children){if($p.HasExited){throw "Early exit $($p.ExitCode)"}}
   if($timer.Elapsed.TotalSeconds -ge $Seconds){break}
   Start-Sleep 15
  }while($true)
 }else{for($i=0;$i -lt $Seconds;$i++){if(Test-Path (Join-Path $run "stop")){break};Start-Sleep 1}}
 foreach($p in $children){if($p.HasExited){throw "Early exit $($p.ExitCode)"}}
}finally{
 foreach($p in $children){if(!$p.HasExited){$p.Kill();$null=$p.WaitForExit(5000)}}
}




