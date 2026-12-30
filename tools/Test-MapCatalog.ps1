param([string]$GameRoot='dist/reprisal-coop-0.5.1-dev-win64/.local/game')
$ErrorActionPreference='Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$target=New-Item -ItemType Directory -Force 'build/map-catalog-test'
$checker=Join-Path $target.FullName 'Check.cs'
@(
 'using System; using System.Linq;',
 'internal static class Check {',
 'static int Main(string[] args) {',
 'var maps = MapCatalog.Scan(args[0]);',
 'foreach(var m in maps) Console.WriteLine(m); foreach(var group in maps.GroupBy(m => m.Category)) Console.WriteLine("{0}: {1}",group.Key,group.Count());',
 'var campaign=maps.Where(m=>m.Category=="Kampaň").Select(m=>m.Path).ToArray();',
 'var opening=new[]{"game/mars_city1","game/mc_underground","game/mars_city2"};',
 'return campaign.Length>=27 && campaign.Take(3).SequenceEqual(opening) && campaign.Contains("game/hellhole")',
 '&& !campaign.Any(p=>p.StartsWith("game/mp/")) && maps.Any(m=>m.Path=="game/reprisal_module_range" && m.Category=="Speciální a testovací")',
 '&& maps.All(m=>!m.Name.Contains("#str_"))',
 '&& maps.Take(campaign.Length).Select((m,i)=>m.Name.StartsWith((i+1).ToString("00")+". ")).All(ok=>ok) ? 0 : 1;',
 '}}'
) | Set-Content -LiteralPath $checker -Encoding utf8BOM
$compiler='C:/Windows/Microsoft.NET/Framework64/v4.0.30319/csc.exe'
$exe=Join-Path $target.FullName 'Check.exe'
& $compiler /nologo "/out:$exe" /reference:System.IO.Compression.dll /reference:System.IO.Compression.FileSystem.dll package\MapCatalog.cs $checker
if($LASTEXITCODE){throw 'Map catalog test compilation failed'}
& $exe (Resolve-Path -LiteralPath $GameRoot).Path
if($LASTEXITCODE){throw 'Installed map catalog test failed'}
