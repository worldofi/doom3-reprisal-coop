param(
 [ValidateSet('Host','Join')][string]$Mode='Host',
 [string]$Address,
 [ValidateRange(1024,65535)][int]$Port=27676,
 [ValidateRange(1024,65535)][int]$ClientPort=27677,
 [ValidatePattern('^[a-zA-Z0-9_-]{1,24}$')][string]$ProfileName='player1',
 [ValidatePattern('^game/[a-zA-Z0-9_]+$')][string]$Map='game/mars_city2',
 [ValidateRange(0,5)][int]$Skill=1,
 [switch]$FriendlyFire,[ValidateRange(1,200)][int]$RespawnHealth=100,[switch]$Menu,[ValidateSet(9,13,15,20)][int]$VideoMode=15,[switch]$Windowed,[switch]$Muted
)
$ErrorActionPreference='Stop'
if(-not [Environment]::Is64BitOperatingSystem){throw 'Windows x64 is required'}
if($Menu -and $Mode -eq 'Host'){
 Write-Host "Doom 3 Reprisal COOP 0.3.7-dev | Host | UDP $Port"
 [Net.Dns]::GetHostAddresses([Net.Dns]::GetHostName()) | Where-Object { $_.AddressFamily -eq 'InterNetwork' -and $_.IPAddressToString -match '^(10\.|192\.168\.|172\.(1[6-9]|2[0-9]|3[01])\.|100\.(6[4-9]|[7-9][0-9]|1[01][0-9]|12[0-7])\.)' } | ForEach-Object {Write-Host "LAN/VPN: $($_.IPAddressToString)"}
 if((Read-Host 'Mapa: Enter = mars_city2, 1 = zacatek kampane') -eq '1'){$Map='game/mars_city1'}
 $FriendlyFire=(Read-Host 'Poskozeni spoluhrace? Enter = vypnuto, A = zapnuto') -eq 'A'
 $hp=Read-Host 'Minimum HP po smrti (1-200, Enter = 100)'
 if($hp){if($hp -notmatch '^[0-9]{1,3}$' -or [int]$hp -lt 1 -or [int]$hp -gt 200){throw 'Zadejte 1 az 200'};$RespawnHealth=[int]$hp}
}
if(-not $Address){
 if($Mode -eq 'Host'){$Address=Read-Host 'Host LAN/VPN IPv4 (Enter = local test 127.0.0.1)';if(-not $Address){$Address='127.0.0.1'}}
 else{$Address=Read-Host 'Trusted host LAN/VPN IPv4'}
}
$ip=$null
if(-not [Net.IPAddress]::TryParse($Address,[ref]$ip) -or $ip.AddressFamily -ne [Net.Sockets.AddressFamily]::InterNetwork){throw 'Enter a private IPv4 address, not a hostname'}
$b=$ip.GetAddressBytes()
$private=($b[0] -eq 10) -or ($b[0] -eq 127) -or ($b[0] -eq 172 -and $b[1] -ge 16 -and $b[1] -le 31) -or ($b[0] -eq 192 -and $b[1] -eq 168) -or ($b[0] -eq 100 -and $b[1] -ge 64 -and $b[1] -le 127)
if(-not $private){throw 'This build is limited to loopback, private LAN and private VPN IPv4 addresses'}
if($Port -eq $ClientPort){throw 'Server and local client must use different ports'}
$game=Join-Path $PSScriptRoot '.local\game'
if(-not(Test-Path -LiteralPath (Join-Path $game 'Doom3Reprisal\reprisal_local.pk4'))){throw 'Run Setup.cmd first'}
function Start-Engine([string]$Executable,[string]$Role,[string[]]$Extra){
 $profilePath=Join-Path $PSScriptRoot ('.local\profiles\'+$Role)
 New-Item -ItemType Directory -Force $profilePath | Out-Null
 $oldHome=$env:REPRISAL_COOP_HOME
 $env:REPRISAL_COOP_HOME=$profilePath
 try{
  $list=@('+set','fs_basepath',$game,'+set','fs_savepath',$profilePath,'+set','fs_configpath',$profilePath,'+set','fs_game','Doom3Reprisal','+set','net_LANServer','1','+set','net_serverSnapshotDelay','16','+set','net_serverMaxClientRate','512000','+set','net_clientMaxRate','512000','+set','net_clientDownload','0','+set','net_serverDownload','0','+set','g_clientsideDamage','0','+set','g_spawnInCheckpoints','1','+set','net_clientSideMovement','0','+set','logFile','2','+set','com_allowConsole','1')+$Extra
  # Windows paths cannot contain double quotes; all other free input is validated above.
  $line=($list | ForEach-Object {'"'+$_+'"'}) -join ' '
  $exe=Join-Path $PSScriptRoot ('bin\'+$Executable)
  $p=Start-Process -FilePath $exe -ArgumentList $line -WorkingDirectory (Split-Path $exe -Parent) -PassThru
  Write-Output "$Role PID $($p.Id); log: $profilePath\dhewm3log.txt"
 }finally{$env:REPRISAL_COOP_HOME=$oldHome}
}
if($Mode -eq 'Host'){
 Start-Engine 'ReprisalCoopServer.exe' 'host' @('+set','net_ip',$Address,'+set','net_port',"$Port",'+set','si_coopFriendlyFire',([int]$FriendlyFire.IsPresent).ToString(),'+set','si_coopRespawnHealth',$RespawnHealth.ToString(),'+set','si_pure','0','+set','si_maxPlayers','2','+set','si_name','Reprisal COOP private dev','+set','si_gameType','Coop','+set','g_skill',"$Skill",'+set','si_map',$Map,'+spawnServer')
}
$client=@('+set','image_downSize','0','+set','image_downSizeBump','0','+set','image_downSizeSpecular','0','+set','image_forceDownSize','0','+set','image_anisotropy','16','+set','net_port',"$ClientPort",'+set','ui_name',$ProfileName,'+set','r_fullscreen',([int](!$Windowed)).ToString(),'+set','r_fullscreenDesktop','0','+set','r_mode',$VideoMode.ToString())
if($Muted){$client+=@('+set','s_noSound','1')}
Start-Engine 'ReprisalCoop.exe' $ProfileName ($client+@('+connect',($Address+':'+$Port)))




