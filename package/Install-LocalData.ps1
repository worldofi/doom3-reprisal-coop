param([string]$Doom3Path,[string]$ReprisalArchive)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
if(-not $Doom3Path){$Doom3Path=Read-Host 'Path to your original Doom 3 installation'}
if(-not $ReprisalArchive){$ReprisalArchive=Read-Host 'Path to Doom3Reprisal-2.1.0-Windows-x64.zip'}
$Doom3Path=(Resolve-Path -LiteralPath $Doom3Path).Path
$ReprisalArchive=(Resolve-Path -LiteralPath $ReprisalArchive).Path
$expected='2575B772F287B60D69340AC528746327954C195113362E30AA3D6B1ED19A491E'
if((Get-FileHash -LiteralPath $ReprisalArchive -Algorithm SHA256).Hash -ne $expected){throw 'Archive does not match the pinned official Reprisal 2.1.0 release. See SOURCES.json.'}
foreach($i in 0..8){$name='pak{0:000}.pk4' -f $i; if(-not(Test-Path -LiteralPath (Join-Path $Doom3Path "base\$name"))){throw "Missing base\$name; original Doom 3 1.3.1 is required."}}
$local=Join-Path $PSScriptRoot '.local'
$game=Join-Path $local 'game'
# Data made from an older Reprisal lacks models that this engine needs.
$outdated=$false
if(Test-Path -LiteralPath $game){
 $pack=Get-Item -LiteralPath (Join-Path $game 'Doom3Reprisal\reprisal.pk4') -ErrorAction SilentlyContinue
 $outdated=(-not $pack) -or $pack.Length -ne 114830808
 if(-not $outdated){throw 'Local game data already exists and is up to date.'}
 Write-Output 'Existing game data does not come from Reprisal 2.1.0. Preparing it again.'
}
New-Item -ItemType Directory -Force $local | Out-Null
# Leftovers of an earlier failed run of this script.
Get-ChildItem -LiteralPath $local -Directory -Force | Where-Object Name -Match '^setup-[0-9a-f]{32}$' | Remove-Item -Recurse -Force
$stage=Join-Path $local ('setup-'+[guid]::NewGuid().ToString('N'))
$stageGame=Join-Path $stage 'game'
$mod=Join-Path $stageGame 'Doom3Reprisal'
$base=Join-Path $stageGame 'base'
$recipes=Join-Path $stage 'recipes'
New-Item -ItemType Directory -Force $mod,$base,$recipes | Out-Null
foreach($i in 0..8){$name='pak{0:000}.pk4' -f $i; Copy-Item -LiteralPath (Join-Path $Doom3Path "base\$name") -Destination $base}
function Extract-Selected($Zip,$EntryName,$Destination){
 $entry=$Zip.GetEntry($EntryName)
 if(-not $entry){throw "Release is missing $EntryName"}
 [IO.Compression.ZipFileExtensions]::ExtractToFile($entry,$Destination,$false)
}
$zip=[IO.Compression.ZipFile]::OpenRead($ReprisalArchive)
try{
 Extract-Selected $zip 'Doom3Reprisal/reprisal.pk4' (Join-Path $mod 'reprisal.pk4')
 Extract-Selected $zip 'Doom3Reprisal/runtime/D3HDP-Import.exe' (Join-Path $stage 'D3HDP-Import.exe')
 Extract-Selected $zip 'Doom3Reprisal/runtime/import-data.pk4' (Join-Path $stage 'import-data.pk4')
 # The engine needs the Visual C++ runtime; the release carries a matching one.
 foreach($dll in 'msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll'){
  $to=Join-Path $PSScriptRoot "bin\$dll"
  if(-not(Test-Path -LiteralPath $to)){Extract-Selected $zip "Doom3Reprisal/runtime/$dll" $to}
 }
}finally{$zip.Dispose()}
[IO.Compression.ZipFile]::ExtractToDirectory((Join-Path $stage 'import-data.pk4'),$recipes)
Write-Output 'Generating private local data. Original installation is read only.'
& (Join-Path $stage 'D3HDP-Import.exe') --core $stageGame $recipes $mod
if($LASTEXITCODE -ne 0){throw "Reprisal importer failed ($LASTEXITCODE); staging files were retained in $stage"}
if(-not(Test-Path -LiteralPath (Join-Path $mod 'reprisal_local.pk4'))){throw 'Importer did not produce reprisal_local.pk4'}
Copy-Item -Path (Join-Path $PSScriptRoot 'coop-assets\*') -Destination $mod -Recurse
$main=$null
foreach($i in 0..8){
 $zip=[IO.Compression.ZipFile]::OpenRead((Join-Path $base ('pak{0:000}.pk4' -f $i)))
 try{
  $entry=$zip.Entries | Where-Object FullName -IEQ 'script/doom_main.script' | Select-Object -First 1
  if($entry){$reader=[IO.StreamReader]::new($entry.Open());try{$main=$reader.ReadToEnd()}finally{$reader.Dispose()}}
 }finally{$zip.Dispose()}
}
# Prefer the importer's current script over the stock script whenever it exists.
foreach($pack in 'reprisal.pk4','reprisal_local.pk4'){
 $zip=[IO.Compression.ZipFile]::OpenRead((Join-Path $mod $pack))
 try{
  $entry=$zip.GetEntry('script/doom_main.script')
  if($entry){$reader=[IO.StreamReader]::new($entry.Open());try{$main=$reader.ReadToEnd()}finally{$reader.Dispose()}}
 }finally{$zip.Dispose()}
}
if(-not $main){throw 'Original doom_main.script not found'}
$marker='#include "script/ai_base.script"'
if(-not $main.Contains($marker)){throw 'Unexpected original doom_main.script format'}
$main=$main.Replace($marker,$marker+"`r`n"+'#include "script/opencoop_events.script"'+"`r`n"+'#include "script/opencoop_util.script"')
[IO.File]::WriteAllText((Join-Path $mod 'script\doom_main.script'),$main,[Text.Encoding]::ASCII)
# Both targets are explicit children of this package's local staging area.
$resolvedStage=(Resolve-Path -LiteralPath $stageGame).Path
$resolvedLocal=(Resolve-Path -LiteralPath $local).Path
if(-not $resolvedStage.StartsWith($resolvedLocal+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Invalid staging boundary'}
& (Join-Path $PSScriptRoot 'Import-HD.ps1') $Doom3Path $mod
if($outdated){
 $old=Join-Path $local 'game-old'
 if(Test-Path -LiteralPath $old){$old+='-'+(Get-Date -Format yyyyMMddHHmmss)}
 Move-Item -LiteralPath $game -Destination $old
 Write-Output "The outdated data is in $old and can be deleted. Saved games are untouched. Install Hellraiser again if you use it."
}
Move-Item -LiteralPath $resolvedStage -Destination $game
Remove-Item -LiteralPath $stage -Recurse -Force
@{version='0.6.1-dev';reprisal='2.1.0';archiveSHA256=$expected;created=(Get-Date).ToString('o')} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $local 'installed.json') -Encoding UTF8
Write-Output "Ready: $game"
Write-Output 'Do not distribute .local: it contains your proprietary game data and personal profiles.'
