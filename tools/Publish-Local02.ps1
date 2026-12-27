$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$dst='dist/reprisal-coop-0.2-dev-win64'
$rev=git -C sources/reprisal-kit rev-parse HEAD
if(!$rev -or (git -C sources/reprisal-kit status --porcelain -uno)){throw 'Commit source changes first'}
$meta=Get-Content SOURCES.json -Raw | ConvertFrom-Json
$meta.reprisal.integrationCommit=$rev
$meta.created=Get-Date -Format o
$meta | ConvertTo-Json -Depth 10 | Set-Content SOURCES.json
Copy-Item SOURCES.json $dst -Force
Get-ChildItem package -File -Force | Copy-Item -Destination $dst -Force
Copy-Item build/reprisal-integrated/Release/dhewm3.exe "$dst/bin/ReprisalCoop.exe" -Force
Copy-Item build/reprisal-integrated/Release/dhewm3ded.exe "$dst/bin/ReprisalCoopServer.exe" -Force
foreach($file in Get-ChildItem "$dst/bin/*.exe"){
 if([Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($file.FullName)) -match 'SAMPLE t=|TEST_CP|PAIR map='){throw 'Test build detected'}
}
git -C sources/reprisal-kit archive --format=zip --prefix=source/ -o "$PWD/$dst/source.zip" HEAD
if($LASTEXITCODE){throw 'Source archive failed'}
git -C sources/reprisal-kit diff --output="$PWD/patches/reprisal-coop-02.patch" 888c73a HEAD
if($LASTEXITCODE){throw 'Patch failed'}
./tools/Package.ps1
