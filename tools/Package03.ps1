param([string]$BundleDirectory,[string]$ArchivePath)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root=Split-Path $PSScriptRoot -Parent
if(-not $BundleDirectory){$BundleDirectory=Join-Path $root 'dist\reprisal-coop-0.6.1-dev-win64'}
if(-not $ArchivePath){$ArchivePath=Join-Path $root 'dist\reprisal-coop-0.6.1-dev-win64.zip'}
$bundle=(Resolve-Path -LiteralPath $BundleDirectory).Path
# Explicit allowlist: installing/running the bundle must never put .local in a distributable.
$allowed=@('Reprisal.exe','Reprisal.cs','MapCatalog.cs','bin','licenses','coop-assets','source.zip','COPYING.txt','NOTICE.md','SOURCES.json','CHANGELOG.md','README.md','README-CS.md','Import-HD.ps1','Install-LocalData.ps1','Launch.ps1','Install-Hellraiser.ps1','Hellraiser.cmd','Setup.cmd','Host.cmd','Join.cmd','.gitignore')
$stream=[IO.File]::Open($ArchivePath,[IO.FileMode]::Create,[IO.FileAccess]::Write)
$zip=[IO.Compression.ZipArchive]::new($stream,[IO.Compression.ZipArchiveMode]::Create)
try{
 foreach($name in $allowed){
  $path=Join-Path $bundle $name
  if(-not(Test-Path -LiteralPath $path)){throw "Missing package input $name"}
  $item=Get-Item -LiteralPath $path -Force
  $files=if($item.PSIsContainer){Get-ChildItem -LiteralPath $path -File -Recurse -Force}else{@($item)}
  foreach($file in $files){
   $relative=$file.FullName.Substring($bundle.Length+1).Replace('\','/')
   if($relative -match '^licenses/' -and -not(Test-Path -LiteralPath (Join-Path $root "package\$relative"))){continue}
   if($relative -match '^bin/' -and $relative -notmatch '^bin/(ReprisalCoop|ReprisalCoopServer)\.exe$|^bin/(libcurl-4|OpenAL32|SDL2)\.dll$'){continue}
   if($relative -match '(^|/)(\.local|pak\d+\.pk4|reprisal_local\.pk4|reprisal\.pk4|doomkey|xpkey)(/|$)'){throw "Private data in package input $relative"}
   $null=[IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip,$file.FullName,('reprisal-coop-0.6.1-dev-win64/'+$relative),[IO.Compression.CompressionLevel]::Optimal)
  }
 }
}finally{$zip.Dispose();$stream.Dispose()}
$zip=[IO.Compression.ZipFile]::OpenRead($ArchivePath)
try{
 if($zip.Entries | Where-Object FullName -Match '(^|/)(\.local|pak\d+\.pk4|reprisal_local\.pk4|reprisal\.pk4|doomkey|xpkey)(/|$)'){throw 'Private data in final ZIP'}
 Write-Output "Verified clean distribution: $($zip.Entries.Count) entries"
}finally{$zip.Dispose()}
Get-FileHash -LiteralPath $ArchivePath -Algorithm SHA256




