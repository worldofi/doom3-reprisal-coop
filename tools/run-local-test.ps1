param([ValidateSet('host','client1','client2')][string]$Role='host',[string]$Map='game/mars_city1')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$profile=Join-Path $root "runtime\profiles\integrated-$Role"
New-Item -ItemType Directory -Force $profile | Out-Null
$exe=Join-Path $root ('runtime\coop\bin\'+$(if($Role -eq 'host'){'ReprisalCoopIntegratedServer.exe'}else{'ReprisalCoopIntegrated.exe'}))
$argsList=@('+set','fs_basepath',(Join-Path $root 'runtime\integrated'),'+set','fs_savepath',$profile,'+set','fs_configpath',$profile,'+set','fs_game','Doom3Reprisal','+set','net_LANServer','1','+set','g_clientsideDamage','0','+set','logFile','2')
if($Role -eq 'host'){
 $argsList+=@('+set','net_ip','127.0.0.1','+set','net_port','27666','+set','si_pure','0','+set','si_maxPlayers','2','+set','si_gameType','Coop','+set','g_skill','1','+set','si_map',$Map,'+spawnServer')
}else{
 $port=if($Role -eq 'client1'){'27667'}else{'27668'}
 $argsList+=@('+set','net_port',$port,'+set','r_fullscreen','0','+set','r_mode','3','+set','s_noSound','1','+set','ui_name',$Role,'+set','com_allowConsole','1','+set','net_clientSideMovement','0','+gfxInfo','+connect','127.0.0.1:27666')
}
$argsList+=@('+wait','900','+coopStatus','+wait','600','+coopStatus')
$start=[Diagnostics.ProcessStartInfo]::new($exe)
$start.UseShellExecute=$false
$start.WorkingDirectory=Split-Path $exe -Parent
$start.Environment['REPRISAL_COOP_HOME']=$profile
foreach($a in $argsList){$start.ArgumentList.Add($a)}
$process=[Diagnostics.Process]::Start($start)
$process.Id | Set-Content (Join-Path $root "logs\$Role.pid")
Write-Output "$Role PID $($process.Id)"
