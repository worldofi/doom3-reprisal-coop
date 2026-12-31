param(
 [ValidateSet('Host','Join')][string]$Mode='Host',
 [string]$Address,
 [ValidateRange(1024,65535)][int]$Port=27676,
 [ValidateRange(1024,65535)][int]$ClientPort=27677,
 [ValidatePattern('^[a-zA-Z0-9_-]{1,24}$')][string]$ProfileName='player1',
 [ValidatePattern('^(?:[a-zA-Z0-9_][a-zA-Z0-9_-]*/)+[a-zA-Z0-9_][a-zA-Z0-9_-]*$')][string]$Map='game/mars_city2',
 [ValidateRange(0,5)][int]$Skill=1,
 [switch]$FriendlyFire,[ValidateRange(1,200)][int]$RespawnHealth=100,[switch]$Menu,[ValidateSet(9,13,15,20)][int]$VideoMode=15,[switch]$Windowed,[switch]$Muted,[ValidateRange(-2,1)][int]$ResumeSlot=-1,[ValidatePattern('^[a-zA-Z0-9_]{1,64}$')][string]$WorldSave,[switch]$Hellraiser
)
$ErrorActionPreference='Stop'
if(-not [Environment]::Is64BitOperatingSystem){throw 'Windows x64 is required'}
if($Menu -and $Mode -eq 'Host'){
 Write-Host "Doom 3 Reprisal COOP 0.6.1-dev | Host | UDP $Port"
 [Net.Dns]::GetHostAddresses([Net.Dns]::GetHostName()) | Where-Object { $_.AddressFamily -eq 'InterNetwork' -and $_.IPAddressToString -match '^(10\.|192\.168\.|172\.(1[6-9]|2[0-9]|3[01])\.|100\.(6[4-9]|[7-9][0-9]|1[01][0-9]|12[0-7])\.)' } | ForEach-Object {Write-Host "LAN/VPN: $($_.IPAddressToString)"}
 if((Read-Host 'Map: Enter = mars_city2, 1 = start of the campaign') -eq '1'){$Map='game/mars_city1'}
 $FriendlyFire=(Read-Host 'Friendly fire? Enter = off, Y = on') -eq 'Y'
 $hp=Read-Host 'Minimum HP after death (1-200, Enter = 100)'
 if($hp){if($hp -notmatch '^[0-9]{1,3}$' -or [int]$hp -lt 1 -or [int]$hp -gt 200){throw 'Enter 1 to 200'};$RespawnHealth=[int]$hp}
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
if((Get-Item -LiteralPath (Join-Path $game 'Doom3Reprisal\reprisal.pk4')).Length -ne 114830808){throw 'The game data does not come from Reprisal 2.1.0. Run Setup.cmd to prepare it again.'}
# An installation set up by an earlier package lacks the newer COOP looks.
$looks=Join-Path $PSScriptRoot 'coop-assets\skins'
if(Test-Path -LiteralPath $looks){
 New-Item -ItemType Directory -Force (Join-Path $game 'Doom3Reprisal\skins') | Out-Null
 Copy-Item -Path (Join-Path $looks '*') -Destination (Join-Path $game 'Doom3Reprisal\skins') -Force
}
$addon=if($Hellraiser){'hellraiser-1.0-coop1'}else{''}
if($Hellraiser -and -not(Test-Path -LiteralPath (Join-Path $game 'Doom3Reprisal\addons\zz_coop_hellraiser.pk4'))){throw 'Run Hellraiser.cmd first'}
$hostData=Join-Path $PSScriptRoot '.local\profiles\host\Doom3Reprisal'
if($WorldSave){
 if($Mode -ne 'Host' -or $ResumeSlot -ne -1){throw 'WorldSave is for the host and cannot be combined with ResumeSlot'}
 if(!(Test-Path -LiteralPath (Join-Path $hostData "coop\saves\$WorldSave.save"))){throw "Cooperative save $WorldSave not found"}
 $note=Join-Path $hostData "coop\saves\$WorldSave.txt"
 if(Test-Path -LiteralPath $note){
  $tokens=[regex]::Matches([IO.File]::ReadAllText($note),'"([^"]*)"')
  if($tokens.Count -ge 4 -and $tokens[3].Groups[1].Value -ne $addon){throw "Save $WorldSave needs the same Hellraiser setting it was made with"}
 }
}
if($Mode -eq 'Host' -and $ResumeSlot -ne -1){
 $saves=@(foreach($slot in 0,1){
  $file=Join-Path $PSScriptRoot ('.local\profiles\host\Doom3Reprisal\coop\transition'+$slot+'.dat')
  if(!(Test-Path -LiteralPath $file)){continue}
  try{
   $reader=[IO.BinaryReader]::new([IO.File]::OpenRead($file))
   try{
    if($reader.BaseStream.Length -lt 36 -or $reader.BaseStream.Length -gt 1MB){continue}
    if($reader.ReadInt32() -ne 0x43525031){continue}
    $generation=$reader.ReadInt32();$len=$reader.ReadInt32()
    if($len -lt 6 -or $len -gt 96){continue}
    $savedMap=[Text.Encoding]::ASCII.GetString($reader.ReadBytes($len))
    $savedSkill=$reader.ReadInt32();$savedFire=$reader.ReadInt32();$savedHP=$reader.ReadInt32()
    $reader.BaseStream.Position=$reader.BaseStream.Length-4
    if($reader.ReadInt32() -ne 0x43525031 -or $savedMap -notmatch '^(?:[a-zA-Z0-9_][a-zA-Z0-9_-]*/)+[a-zA-Z0-9_][a-zA-Z0-9_-]*$' -or
       $savedSkill -lt 0 -or $savedSkill -gt 5 -or $savedHP -lt 1 -or $savedHP -gt 200){continue}
    [pscustomobject]@{Slot=$slot;Generation=$generation;Map=$savedMap;Skill=$savedSkill;Fire=$savedFire;HP=$savedHP}
   }finally{$reader.Dispose()}
  }catch{Write-Warning "Unreadable cooperative save slot $slot"}
 })
 $chosen=$saves|Where-Object {$ResumeSlot -eq -2 -or $_.Slot -eq $ResumeSlot}|Sort-Object Generation -Descending|Select-Object -First 1
 if(!$chosen){throw 'No complete cooperative transition save in the selected slot'}
 $ResumeSlot=$chosen.Slot;$Map=$chosen.Map;$Skill=$chosen.Skill;$FriendlyFire=($chosen.Fire -ne 0);$RespawnHealth=$chosen.HP
}
$addonArgs=@('+set','fs_remakeAddons',([int]$Hellraiser.IsPresent).ToString(),'+set','coop_addon',$addon,'+set','si_coopAddon',$addon)
if($Hellraiser){$addonArgs+=@('+set','g_helmetVisor','1','+set','g_gloryKills','1')}
function Start-Engine([string]$Executable,[string]$Role,[string[]]$Extra){
 $profilePath=Join-Path $PSScriptRoot ('.local\profiles\'+$Role)
 New-Item -ItemType Directory -Force $profilePath | Out-Null
 if($Role -ne 'host'){
  $idFile=Join-Path $profilePath 'coop-profile.txt'
  if(!(Test-Path -LiteralPath $idFile)){[IO.File]::WriteAllText($idFile,[Guid]::NewGuid().ToString('N'))}
  $identity=[IO.File]::ReadAllText($idFile).Trim()
  if($identity -notmatch '^[0-9a-f]{32}$'){throw "Invalid cooperative profile ID in $idFile"}
  $Extra=@('+set','ui_coopProfile',$identity,'+bind','TAB','_impulse19')+$Extra
  $config=Join-Path $profilePath 'Doom3Reprisal\dhewm.cfg'
  # X is the addon's default finisher key; a key the player chose stays.
  if($Hellraiser -and -not((Test-Path -LiteralPath $config) -and (Select-String -LiteralPath $config -SimpleMatch '_button5' -Quiet))){$Extra=@('+bind','x','_button5')+$Extra}
 }
 $oldHome=$env:REPRISAL_COOP_HOME
 $env:REPRISAL_COOP_HOME=$profilePath
 try{
  $list=@('+set','fs_basepath',$game,'+set','fs_savepath',$profilePath,'+set','fs_configpath',$profilePath,'+set','fs_game','Doom3Reprisal','+set','net_LANServer','1','+set','net_serverSnapshotDelay','16','+set','net_serverMaxClientRate','512000','+set','net_clientMaxRate','512000','+set','net_clientDownload','0','+set','net_serverDownload','0','+set','g_clientsideDamage','0','+set','g_spawnInCheckpoints','1','+set','net_clientSideMovement','0','+set','logFile','2','+set','com_allowConsole','1')+$addonArgs+$Extra
  # Windows paths cannot contain double quotes; all other free input is validated above.
  $line=($list | ForEach-Object {'"'+$_+'"'}) -join ' '
  $exe=Join-Path $PSScriptRoot ('bin\'+$Executable)
  $p=Start-Process -FilePath $exe -ArgumentList $line -WorkingDirectory (Split-Path $exe -Parent) -PassThru
  Write-Output "$Role PID $($p.Id); log: $profilePath\dhewm3log.txt"
 }finally{$env:REPRISAL_COOP_HOME=$oldHome}
}
if($Mode -eq 'Host'){
 # One-session password: only the host's own client may save, load or administer the server.
 $hostKey=[Guid]::NewGuid().ToString('N')
 $start=if($WorldSave){@('+coop_load',$WorldSave)}else{@('+spawnServer')}
 Start-Engine 'ReprisalCoopServer.exe' 'host' (@('+set','net_ip',$Address,'+set','net_port',"$Port",'+set','si_coopFriendlyFire',([int]$FriendlyFire.IsPresent).ToString(),'+set','si_coopRespawnHealth',$RespawnHealth.ToString(),'+set','si_pure','0','+set','si_maxPlayers','2','+set','si_name','Reprisal COOP private dev','+set','si_gameType','Coop','+set','g_skill',"$Skill",'+set','si_map',$Map,'+set','g_coopResumeSlot',"$ResumeSlot",'+set','net_serverRemoteConsolePassword',$hostKey)+$start)
}
$client=@('+set','image_downSize','0','+set','image_downSizeBump','0','+set','image_downSizeSpecular','0','+set','image_forceDownSize','0','+set','image_anisotropy','16','+set','net_port',"$ClientPort",'+set','ui_name',$ProfileName,'+set','r_fullscreen',([int](!$Windowed)).ToString(),'+set','r_fullscreenDesktop','0','+set','r_mode',$VideoMode.ToString())
if($Mode -eq 'Host'){$client+=@('+set','net_clientRemoteConsolePassword',$hostKey,'+set','coop_hostData',$hostData)}
if($Muted){$client+=@('+set','s_noSound','1')}
Start-Engine 'ReprisalCoop.exe' $ProfileName ($client+@('+connect',($Address+':'+$Port)))




