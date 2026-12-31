$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$dst='dist/reprisal-coop-0.6.1-dev-win64'
$null=New-Item -ItemType Directory -Force "$dst/bin","$dst/licenses","$dst/coop-assets"
$rev=git -C sources/reprisal-kit rev-parse HEAD
if(!$rev -or (git -C sources/reprisal-kit status --porcelain -uno)){throw 'Commit source changes first'}
$meta=Get-Content SOURCES.json -Raw | ConvertFrom-Json
$meta.reprisal.integrationCommit=$rev
$meta.protocol="1.1060"
$meta.created=Get-Date -Format o
$meta | ConvertTo-Json -Depth 10 | Set-Content SOURCES.json
& C:/Windows/Microsoft.NET/Framework64/v4.0.30319/csc.exe /nologo /target:winexe /platform:x64 /out:build\Reprisal.exe /reference:System.IO.Compression.dll /reference:System.IO.Compression.FileSystem.dll package\Reprisal.cs package\MapCatalog.cs
if($LASTEXITCODE){throw 'Launcher compilation failed'}
Copy-Item build/Reprisal.exe $dst -Force
Copy-Item SOURCES.json $dst -Force
Copy-Item COPYING.txt,CHANGELOG.md $dst -Force
Copy-Item package/licenses/* "$dst/licenses" -Force
foreach($dll in "libcurl-4.dll","OpenAL32.dll","SDL2.dll"){Copy-Item "sources/dhewm3-libs/x86_64-w64-mingw32/bin/$dll" "$dst/bin" -Force}
Get-ChildItem package -File -Force | Copy-Item -Destination $dst -Force
Copy-Item package/coop-assets/* "$dst/coop-assets" -Recurse -Force
Copy-Item build/fps75/Release/dhewm3.exe "$dst/bin/ReprisalCoop.exe" -Force
Copy-Item build/fps75/Release/dhewm3ded.exe "$dst/bin/ReprisalCoopServer.exe" -Force
foreach($file in Get-ChildItem "$dst/bin/*.exe"){
 if([Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($file.FullName)) -match 'SAMPLE t=|TEST_CP|PAIR map=|coop_test_state|coop_test_pda|COOP_ARCHIVE_RESTORE_PROBE|COOP_JITTER'){throw 'Test build detected'}
}
git -C sources/reprisal-kit archive --format=zip --prefix=source/ -o "$PWD/$dst/source.zip" HEAD
if($LASTEXITCODE){throw 'Source archive failed'}
git -C sources/reprisal-kit diff --output="$PWD/patches/reprisal-coop-03.patch" 1e7d0e1 HEAD
if($LASTEXITCODE){throw 'Patch failed'}
./tools/Package03.ps1



