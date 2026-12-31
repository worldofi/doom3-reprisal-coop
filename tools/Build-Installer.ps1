# Wraps the clean ZIP made by Package03.ps1 into a per-user Windows installer.
param([string]$Compiler)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root=Split-Path $PSScriptRoot -Parent
if(-not $Compiler){$Compiler=Join-Path $root 'build\tools\inno\ISCC.exe'}
if(-not(Test-Path -LiteralPath $Compiler)){throw 'Install Inno Setup 7 and pass -Compiler <path to ISCC.exe>'}
$name='reprisal-coop-0.6.1-dev-win64'
$work=Join-Path $root ('build\installer-'+[guid]::NewGuid().ToString('N'))
try{
 [IO.Compression.ZipFile]::ExtractToDirectory((Join-Path $root "dist\$name.zip"),$work)
 $bad=Get-ChildItem -LiteralPath $work -Recurse -Force | Where-Object {$_.Name -match '^(\.local|.*\.pk4|doomkey|xpkey)$'}
 if($bad){throw "Private data in installer input: $($bad[0].FullName)"}
 & $Compiler /Qp "/DStage=$work\$name" "/DOut=$root\dist" (Join-Path $root 'installer\ReprisalCoop.iss')
 if($LASTEXITCODE){throw 'Installer compilation failed'}
}finally{if(Test-Path -LiteralPath $work){Remove-Item -LiteralPath $work -Recurse -Force}}
Get-FileHash -LiteralPath (Join-Path $root 'dist\Doom3ReprisalCoop-0.6.1-dev-Setup.exe') -Algorithm SHA256
