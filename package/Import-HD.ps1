param([string]$Doom3Path,[string]$Mod)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$seen=@{}
foreach($file in Get-ChildItem -LiteralPath $Mod -Filter *.pk4){
 $zip=[IO.Compression.ZipFile]::OpenRead($file.FullName)
 try{foreach($e in $zip.Entries){if($e.FullName -match '\.(jpg|tga|dds)$'){$seen[($e.FullName -replace '^dds/','' -replace '\.[^.]+$','')]=$true}}}finally{$zip.Dispose()}
}
$dir=Join-Path $Mod 'coop-hd'
foreach($id in '004','005','006'){
 $path=Join-Path $Doom3Path "base/zzz_pak$id.pk4"
 if(!(Test-Path -LiteralPath $path)){continue}
 [void][IO.Directory]::CreateDirectory($dir)
 $dst=Join-Path $dir "hd$id.pk4"
 $src=[IO.Compression.ZipFile]::OpenRead($path)
 try{
  $out=[IO.Compression.ZipFile]::Open($dst,[IO.Compression.ZipArchiveMode]::Create)
  $count=0
  try{
   foreach($e in $src.Entries){
    $name=$e.FullName
    if($name -notmatch '^(textures|models|env|lights)/[\w/ .+()\-]+\.(jpg|tga)$' -or $name.Contains('..')){continue}
    if($seen[($name -replace '\.[^.]+$','')]){continue}
    $copy=$out.CreateEntry($name,[IO.Compression.CompressionLevel]::Fastest)
    $copy.LastWriteTime=$e.LastWriteTime
    $s=$e.Open();$t=$copy.Open()
    try{$s.CopyTo($t)}finally{$t.Dispose();$s.Dispose()}
    $count++
   }
  }finally{$out.Dispose()}
  Write-Output "D3HDP $id -> $count images"
 }finally{$src.Dispose()}
}
