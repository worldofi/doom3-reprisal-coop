param([string]$SourceRoot,[string]$Libraries,[string]$BuildDirectory)
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
if(-not $SourceRoot){$SourceRoot=Join-Path $root 'sources\reprisal-kit\Doom3Reprisal\source\neo'}
if(-not $Libraries){$Libraries=Join-Path $root 'sources\dhewm3-libs\x86_64-w64-mingw32'}
if(-not $BuildDirectory){$BuildDirectory=Join-Path $root 'build\reprisal-integrated'}
$cmakeCommand=Get-Command cmake.exe -ErrorAction SilentlyContinue
if($cmakeCommand){$cmake=$cmakeCommand.Source}else{
 $cmake='C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
 if(-not(Test-Path -LiteralPath $cmake)){throw 'Install CMake and Visual Studio 2022 C++ Build Tools, or add cmake.exe to PATH'}
}
& $cmake -S $SourceRoot -B $BuildDirectory -G 'Visual Studio 17 2022' -A x64 "-DDHEWM3LIBS=$Libraries" -DD3XP=OFF -DHARDLINK_GAME=ON -DDEDICATED=ON
if($LASTEXITCODE -ne 0){throw 'CMake configuration failed'}
& $cmake --build $BuildDirectory --config Release --target dhewm3 dhewm3ded --parallel 8
if($LASTEXITCODE -ne 0){throw 'C++ build failed'}
