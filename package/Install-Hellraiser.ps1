param([string]$Archive,[string]$GameRoot)
# Builds a private COOP edition of Reprisal Hellraiser 1.0 from the player's own archive.
# Nothing from the addon is shipped with this package; the result stays in .local.
$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.IO.Compression,System.IO.Compression.FileSystem
if(!$Archive){$Archive=Read-Host 'Path to hellraiser_addon_v1.rar'}
$Archive=(Resolve-Path -LiteralPath $Archive.Trim('"')).Path
if(!$GameRoot){$GameRoot=Join-Path $PSScriptRoot '.local\game'}
$mod=Join-Path $GameRoot 'Doom3Reprisal'
if(!(Test-Path -LiteralPath (Join-Path $mod 'reprisal_local.pk4'))){throw 'Run Setup.cmd first'}
if((Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash -ne 'F306374E345AE2BFF77E7BBAB0A2A72EAEBCBC5F9DA0BC3132C61FFF106844B9'){throw 'This is not the supported Reprisal Hellraiser 1.0 archive.'}
$addons=Join-Path $mod 'addons'
$target=Join-Path $addons 'zz_coop_hellraiser.pk4'
$work=Join-Path $mod ('hellraiser-'+[guid]::NewGuid().ToString('N'))
$null=New-Item -ItemType Directory $work,$addons -Force
$latin=[Text.Encoding]::GetEncoding(28591)
$inv=[StringComparer]::OrdinalIgnoreCase
$packs=@(); $zip=$null; $stream=$null; $source=$null
function Read-Entry($entry){$r=[IO.StreamReader]::new($entry.Open(),$latin);try{$r.ReadToEnd()}finally{$r.Dispose()}}
function Edit([string]$text,[string]$old,[string]$new,[int]$count=1){
 $n=($text.Length-$text.Replace($old,'').Length)/$old.Length
 if($n -ne $count){throw "Unexpected addon text ($n of $count): $old"}
 $text.Replace($old,$new)
}
# Start and end of one brace-delimited declaration, or $null.
function Find-Block([string]$text,[string]$pattern){
 $m=[regex]::Match($text,$pattern+'\s*\{','IgnoreCase,Multiline'); if(!$m.Success){return $null}
 $i=$m.Index+$m.Length;$depth=1
 while($depth -and $i -lt $text.Length){$c=$text[$i];if($c -eq '{'){$depth++}elseif($c -eq '}'){$depth--};$i++}
 [pscustomobject]@{Start=$m.Index;Open=$m.Index+$m.Length;End=$i;Text=$text.Substring($m.Index,$i-$m.Index)}
}
try{
 & (Join-Path ([Environment]::SystemDirectory) 'tar.exe') -xf $Archive -C $work
 if($LASTEXITCODE){throw 'Could not unpack the addon archive'}
 $source=[IO.Compression.ZipFile]::OpenRead((Join-Path $work 'Doom3Reprisal\addons\zz_reprisal_hellraiser.pk4'))
 $addon=[Collections.Generic.Dictionary[string,object]]::new($inv)
 foreach($e in $source.Entries){if($e.Name){$addon[$e.FullName]=$e}}
 # The installed game, later packs override earlier ones.
 $installed=[Collections.Generic.Dictionary[string,object]]::new($inv)
 $files=@(0..8 | ForEach-Object {Join-Path $GameRoot ('base\pak{0:000}.pk4' -f $_)})+@('reprisal.pk4','reprisal_local.pk4' | ForEach-Object {Join-Path $mod $_})
 foreach($file in $files){$p=[IO.Compression.ZipFile]::OpenRead($file);$packs+=$p;foreach($e in $p.Entries){if($e.FullName -match '^(def|guis|materials)/[^/]+\.(def|gui|mtr)$'){$installed[$e.FullName]=$e}}}
 $defs=@{};foreach($k in $installed.Keys){if($k -like 'def/*'){$defs[$k]=Read-Entry $installed[$k]}}
 function Installed-Block([string]$pattern){foreach($t in $defs.Values){$b=Find-Block $t $pattern;if($b){return $b.Text}};throw "Not found in the installed game: $pattern"}

 $stream=[IO.File]::Open("$target.new",[IO.FileMode]::Create)
 $zip=[IO.Compression.ZipArchive]::new($stream,[IO.Compression.ZipArchiveMode]::Create)
 function Add-Text([string]$name,[string]$text){$s=$zip.CreateEntry($name).Open();$b=$latin.GetBytes($text);$s.Write($b,0,$b.Length);$s.Dispose()}
 function Add-Copy([string]$name){$in=$addon[$name].Open();$out=$zip.CreateEntry($name,[IO.Compression.CompressionLevel]::Fastest).Open();$in.CopyTo($out);$out.Dispose();$in.Dispose()}

 # 1. Local media and the scripts that only add to the installed ones.
 $copy='^(particles/|sound/|textures/decals/|models/glory/hold/|guis/assets/hud_concept/|models/characters/player/arm2|models/(weapons|items)/.*_hr_bloody\.|materials/(zzz_footprints|zzzz_glory|zzzz_glory_hands)\.mtr$|def/(monster_zombie_bernie|zzzz_glory|zzzz_glory_soulcube)\.def$|script/(ai_monster_zombie_base|ai_monster_zombie_bernie|remake_weapon_cadence|reprisal_chaingun_fire|reprisal_fist_reflex|weapon_(bfg|chaingun|fists|machinegun|pistol|plasmagun|rocketlauncher|shotgun))\.script$)'
 foreach($k in $addon.Keys){if($k -match $copy){Add-Copy $k}}
 # A new file name keeps the 2.1 materials that this addon predates.
 Add-Text 'materials/zz_hellraiser_gore.mtr' (Read-Entry $addon['materials/remake_gore.mtr'])
 # Skip bloody variants of materials that Reprisal 2.1 itself redefines.
 $own=($installed.Keys | Where-Object {$_ -like 'materials/*'} | ForEach-Object {if($installed[$_].Archive -in $packs[-2..-1]){Read-Entry $installed[$_]}}) -join "`n"
 $weapons=Read-Entry $addon['materials/zzzz_glory_weapons.mtr'];$kept='';$at=0
 while($at -lt $weapons.Length){
  $b=Find-Block $weapons.Substring($at) '^[ \t]*[a-z][\w/]+[ \t\r]*(//[^\n]*)?';if(!$b){break}
  $name=([regex]::Match($b.Text,'[\w/]+')).Value;$at+=$b.End
  if($own -notmatch ('(?im)^[ \t]*(material[ \t]+)?'+[regex]::Escape($name)+'[ \t\r]*(\{|$)')){$kept+=$b.Text+"`n"}
 }
 Add-Text 'materials/zzzz_glory_weapons.mtr' $kept

 # 2. Definitions derived from the installed 2.1 ones instead of the 1.5 copies.
 $zoom=''
 foreach($pair in @(@('rocketlauncher','60'),@('chaingun','90'))){$b=Installed-Block ('^\s*entityDef\s+weapon_'+$pair[0]);$zoom+=$b.Substring(0,$b.Length-1)+"`t`"zoomFov`" `"$($pair[1])`"`n}`n"}
 $b=Installed-Block '^\s*entityDef\s+weapon_fists';$zoom+=$b.Substring(0,$b.Length-1)+"`t`"def_projectile`" `"projectile_glory_headsplat`"`n`t`"zoomFov`" `"85`"`n}`n"
 Add-Text 'def/zz_coop_hr_weapons.def' $zoom
 $hold='';$text=Read-Entry $addon['def/zzzz_glory_hold.def'];$models=0
 foreach($m in [regex]::Matches($text,'(?m)^model\s+(\w+)')){
  $name=$m.Groups[1].Value;$line=[regex]::Match((Find-Block $text ('^model\s+'+$name)).Text,'(?m)^\s*anim\s+glory_hold\s.*$').Value
  if(!$line -or $name -eq 'monster_zombie_bernie'){continue}
  $b=Installed-Block ('^\s*model\s+'+$name);$hold+=$b.Substring(0,$b.Length-1)+$line.TrimEnd()+"`n}`n";$models++
 }
 Add-Text 'def/zz_coop_hr_hold.def' $hold
 # The Doomstick pellet is not part of the classic data.
 Add-Text 'def/zzzz_glory_headsplat.def' (Edit (Read-Entry $addon['def/zzzz_glory_headsplat.def']) 'projectile_bullet_shotgun_double' 'projectile_bullet_shotgun')
 Add-Text 'def/zzz_footprints.def' ((Read-Entry $addon['def/zzz_footprints.def']).Replace('"start_off"',"`"networkSync`" `"1`"`r`n`t`"start_off`""))
 # Clients create replicated entities from their definition alone.
 Add-Text 'def/zz_coop_hr_lights.def' @'
entityDef coop_glory_glow {
	"inherit" "light"
	"networkSync" "1"
	"coop_live" "1"
	"texture" "lights/glory_glow"
	"noshadows" "1"
	"light_radius" "110 110 110"
	"_color" "1 0.5 0.1"
}
entityDef coop_glory_scan {
	"inherit" "light"
	"networkSync" "1"
	"coop_live" "1"
	"texture" "lights/glory_scan"
	"noshadows" "1"
	"light_radius" "46 46 3"
	"_color" "1 0.45 0.06"
}
'@

 # 3. Glory kills: any player may finish, and the server shows the result to both.
 $t=(Read-Entry $addon['script/ai_monster_base.script']).Replace("`r`n","`n")
 $t=Edit $t "`tgk_player = sys.getEntity( `"player1`" );" "`tgk_player = sys.getClosestPlayer( getOrigin() );"
 $t=Edit $t "gk_gwp = sys.getEntity( `"player1`" );" 'gk_gwp = sys.getClosestPlayer( gk_gwpos );'
 $t=Edit $t "`tentity`tgk_player, gk_glow, gk_scan;" "`tentity`tgk_player, gk_near, gk_glow, gk_scan;"
 $t=Edit $t "`t`tgk_tt = gk_t * 1000;`n" "`t`tgk_tt = gk_t * 1000;`n`t`tgk_near = sys.getClosestPlayer( getOrigin() );`n`t`tif ( gk_near ) {`n`t`t`tif ( gk_near != gk_player ) {`n`t`t`t`tgk_player = gk_near;`n`t`t`t`tgk_released = 0;`n`t`t`t}`n`t`t}`n"
 # Health is a 16 bit value in snapshots.
 $t=Edit $t 'setHealth( 100000 )' 'setHealth( 30000 )'
 $t=Edit $t 'getHealth() < 50000' 'getHealth() < 25000'
 foreach($light in 'glow','scan'){
  $t=[regex]::Replace($t,"(?s)\tsys\.setSpawnArg\( `"texture`", `"lights/glory_$light`" \);.*?gk_$light = sys\.spawn\( `"light`" \);","`tgk_$light = sys.spawn( `"coop_glory_$light`" );")
  if(!$t.Contains("sys.spawn( `"coop_glory_$light`" )")){throw "Unexpected addon text: $light"}
 }
 $t=Edit $t '.setShaderParm( 11,' '.setNetShaderParm( 11,' 3
 # Each player's hands keep their own blood.
 $t=Edit $t "`tglory_blood_running = 1;" "`tgk_player.setKey( `"glory_blood`", `"1`" );"
 $t=Edit $t "`tglory_blood_running = 0;" "`tgk_player.setKey( `"glory_blood`", `"0`" );"
 $t=Edit $t 'if ( !glory_blood_running )' 'if ( gk_player.getKey( "glory_blood" ) != "1" )'
 # Freezing every other demon would also stop the teammate's fight, so it is opt-in here.
 $t=Edit $t 'hr_cvf( "hr_glory_freeze", 1 )' 'hr_cvf( "hr_glory_freeze", 0 )'
 # The engine shows its own replicated first-person kick.
 $leg=[regex]::new('(?s)\t\t\tif \( !gk_leg \) \{\n\t\t\t\tglory_kickArgs\( gk_legModel, gk_legAnim \);\n.*?\n\t\t\t\}\n')
 if($leg.Matches($t).Count -ne 1){throw 'Unexpected addon text: kick'}
 $t=$leg.Replace($t,"`t`t`tgk_player.setKey( `"glory_leg`", gk_legModel );`n`t`t`tgk_kickAt = -1;`n")
 Add-Text 'script/ai_monster_base.script' $t
 Add-Copy 'script/ai_monster_zombie.script'

 # 4. The installed main script, including the COOP declarations. Map scripts are left alone.
 Add-Text 'script/doom_main.script' ([IO.File]::ReadAllText((Join-Path $mod 'script\doom_main.script'),$latin))

 # 5. The helmet visor on top of every 2.1 HUD.
 $hud=(Read-Entry $addon['guis/hud.gui']).Replace("`r`n","`n");$visor=''
 foreach($w in 'choiceDef\s+ConceptVisorSwitch','windowDef\s+ConceptVisor','windowDef\s+ConceptVisorBL','windowDef\s+ConceptVisorBR'){$visor+="`t"+(Find-Block $hud $w).Text+"`n"}
 $huds=0
 foreach($k in @($installed.Keys)){
  if($k -notmatch '^guis/(hud|remake_\w*hud|reprisal_\w*hud)\.gui$'){continue}
  $g=Read-Entry $installed[$k];$i=$g.IndexOf('windowDef ViewComments');$d=[regex]::Match($g,'(?i)windowDef\s+Desktop\s*\{')
  if($i -lt 0 -or !$d.Success){continue}
  $g=$g.Insert($i,$visor.TrimStart()+"`n`t").Insert($d.Index+$d.Length,"`n`tnoclip 1`n")
  Add-Text $k $g;$huds++
 }
 $zip.Dispose();$zip=$null;$stream.Dispose();$stream=$null
 Move-Item -LiteralPath "$target.new" -Destination $target -Force
 Write-Output "Hellraiser COOP edition ready: $models demons, $huds HUDs. Both players need it; enable Hellraiser in the launcher."
}finally{
 if($zip){$zip.Dispose()};if($stream){$stream.Dispose()};if($source){$source.Dispose()};foreach($p in $packs){$p.Dispose()}
 Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
 Remove-Item -LiteralPath "$target.new" -Force -ErrorAction SilentlyContinue
}
