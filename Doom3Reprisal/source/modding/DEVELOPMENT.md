# Developing Doom 3 Reprisal

The Doom 3 Reprisal team modified dhewm3 1.5.5 for version 2.0.0 on 27 December 2026. The engine is based on DOOM 3 by id Software and is distributed under GNU GPL version 3 with the additional id Software terms in [COPYING.txt](../COPYING.txt). This kit contains the matching source and the build instructions below. The unmodified upstream source for the bundled OpenAL Soft library is in [third_party/openal-soft-1.23.1.tar.bz2](../third_party/openal-soft-1.23.1.tar.bz2).

For data-only add-ons, start with MODDING.md. These instructions are for rebuilding the project.

## Workshop source

From `Doom3Reprisal/source`, use `python -B modding/build_workshop.py` to update the standalone offline HTML from the matching `../reprisal.pk4`. Edit the form in `modding/workshop.template.html`, styling in `workshop.css`, UI in `workshop.js` and archive code in `package.js`. The catalog in `controls.py` reads Reprisal values from the data pack. Compare the numeric references for local imports against `reprisalInspect` before updating them. Add a quick example in one source folder and register it in `build_workshop.py` under `SAMPLES`.

Run `python -B -m unittest discover -s tests -p test_workshop.py` to check the catalog and examples. With Node installed, run `node modding/test_package.cjs` to test the PK4 round trip, parser and limits. End users need only a browser. To export both creator kits, pass `--modding-kit Modding-Kit.zip --addon-kit Addon-Workshop.zip` to the release command below.

## Full build

Extract the Modding Kit into a separate development directory. Extract the matching Windows release there too if you are rebuilding the launcher or the release archives. The resulting directory contains Doom3Reprisal/source, Doom3Reprisal/reprisal.pk4, Doom 3 Reprisal.exe and Reprisal.exe. The data builder reads pak000.pk4 through pak008.pk4 from your own DOOM 3 (2004) base directory. Use --game-base to point it at that directory from a separate checkout.

From the development root, run these commands.

    python Doom3Reprisal/source/build_assets.py --game-base "C:/Games/Doom 3/base"
    python Doom3Reprisal/source/launcher/build_launcher.py
    python Doom3Reprisal/source/release_windows.py Reprisal-Windows-x64.zip --modding-kit Reprisal-Modding-Kit.zip

Python 3.11 or newer supports the packaging script. Build both native Windows entry points in an x64 Visual Studio developer shell with MSVC, the Windows SDK and Pillow. Reprisal.exe uses the same local game data preparation, saved preferences and startup checks as Doom 3 Reprisal.exe. The REPRISAL_DIRECT build omits the launcher dialog and its banner. The builder compiles the Win32 interface, setup and miniz archive reader as C++17 and C with the static runtime. It embeds the matching release artwork, manifest and miniz license in the EXE. The Windows importer is built from D3HDP-Import.spec with PyInstaller on Windows x64, with Pillow available. From Doom3Reprisal/source, run "pyinstaller --clean D3HDP-Import.spec" and copy dist/D3HDP-Import.exe into ../runtime before packaging. The Windows ZIP includes runtime/import-data.pk4 with the data recipes it reads. Players can use the packaged EXE and importer directly.

For the C++ engine build, use CMake, Visual C++ and the x64 dhewm3 development libraries. Configure the flags shown below and point DHEWM3LIBS at the extracted library directory. From Doom3Reprisal, build the Release target and copy the resulting executable to runtime/Doom3Reprisal.exe. Keep the corresponding kit with the same version of the binary. GPL and third-party notices accompany the code and the game.

## Původ podkladů a sestavení


V autorské pracovní kopii s rozbalenými zdrojovými texturami sestaví příkaz `python source/build_assets.py` oba herní balíčky. V distribuční verzi vytváří místní obsah přibalený importér. Seznam vstupů určuje `source/asset_manifest.json`. Novou vlastní položku přidej do seznamu až po zaznamenání jejího původu.

- `reprisal.pk4` obsahuje vlastní geometrii štítu, ruky a nohy, materiály, animace, efekty a skript střelby modu. Materiál kůže hra načítá z původní instalace. Lokální balík obsahuje také světlo na brnění, jeho model a kužel z instalace BFG Edition.
- Rány a odrazy štítu vytváří `source/art/generate_shield_hits.py` z nahrávek CC0 a syntézy kovu. Výstupem je 14 mono stop PCM 44,1 kHz.
- Dva zdrojové vektory a autorův licenční soubor jsou v `source/art/kenney-ui`. Rozhraní z nich vygeneruje `source/art/generate_hd_ui.cjs` s Node.js a knihovnou `sharp`. Výsledné herní textury jsou v `reprisal.pk4`.
- Hvězdnou oblohu vytvořil OpenAI ImageGen. Zdrojový obraz je v `source/art/menu_starfield.png`. Skript `source/art/generate_menu_starfield.cjs` obsahuje původní zadání a pomocí Node.js a knihovny sharp z něj připraví herní texturu 4096 × 2048. Původní model Marsu se vykresluje v samostatné vrstvě.
- Podklady pro povrch Marsu a titul vytvořil OpenAI ImageGen. Jsou v `source/art/menu_mars.png`, `menu_mars_detail.png` a `menu_title.png` ve stejné složce. Přesná zadání obsahuje `menu_art_prompts.json`. Skript `generate_menu_planet.cjs` s knihovnou sharp sestaví ze dvou měřítek terénu barevnou a výškovou mapu 4096 × 2048 a z průhledného loga herní titul 2048 × 1024. Převodník `source/menu_planet.py` přizpůsobí souřadnice povrchu ve hráčově místní kopii modelu. Původní geometrie a pohyblivá vrstva prachu se načítají z jeho instalace.
- `reprisal_local.pk4` se sestavuje z hráčových originálních archivů. Obsahuje upravené rozhraní, zdravotní stanice, definice zbraní a výchozí ovládání. Levá ruka pro granát a její animace se v tomto balíčku vytvářejí z originálního modelu v hráčově instalaci. Pro distribuci slouží předpisy v `source/retail_patches` a jejich převodníky.
- HD grafiku hlavního menu sestaví `source/menu_detail.py` z původních textur a korekcí v `source/retail_patches/menu_detail`. Podklady pro jejich vytvoření zpracovává `source/art/generate_menu_detail.py`.
- Materiály zásahů a řezných ploch v `reprisal.pk4` odkazují na původní krvavou texturu v hráčově instalaci. Generátor `source/corpse_meshes.py` vytvoří dělitelné modely a zachová pro každou část vazbu na původní trojúhelníky v místním `reprisal_local.pk4`.
- Pokud je DOOM 3 BFG Edition ve stejné knihovně Steam, sestavení automaticky načte pět výstřelů brokovnice z jejího `base/_sound_pc.resources`. Převodník `source/bfg_shotgun.py` je přidá do místního `reprisal_local.pk4`. Pro jinou knihovnu použij například `python source/build_assets.py --bfg-base "D:\SteamLibrary\steamapps\common\DOOM 3 BFG Edition\base"`. S původním Doomem 3 samotným se použije jeho zvuk brokovnice.

- Pro Doomstick načtou `source/roe_shotgun.py` a `source/roe_models.py` modely, animace, textury a zvuky z kampaně Resurrection of Evil v hráčově BFG Edition. Převod využívá místní archivy `_common.resources`, `maps/erebus3.resources` a `_sound_pc.resources`. Názvy pro sebrání a výběr v HUDu určují klíče `inv_name` a `display_name` v `def/weapon_shotgun_double.def`. Převedená data patří do `reprisal_local.pk4`. Do distribučního balíčku patří převodníky.

Engine a herní kód jsou v `source/neo`. Pro Windows x64 použij CMake, kompilátor C++ a 64bitové sestavovací knihovny projektu dhewm3. [Knihovny pro Windows](https://github.com/dhewm/dhewm3-libs)

```powershell
cmake -S source/neo -B build -A x64 -DDHEWM3LIBS=C:/dev/dhewm3-libs/x86_64-w64-mingw32 -DHARDLINK_GAME=ON -DBASE=ON -DD3XP=OFF -DSDL2=ON -DTOOLS=OFF
cmake --build build --config Release --target dhewm3
```

Výsledný `dhewm3.exe` patří do `runtime` pod názvem `Doom3Reprisal.exe`. Ve stejné složce jsou SDL2, OpenAL, libcurl a ovladače Mesa pro Windows. [Distribuce Mesa pro Windows](https://github.com/pal1000/mesa-dist-win/releases/tag/26.3.1)


## Workshop and load order

Run `python Doom3Reprisal/source/modding/build_workshop.py` after rebuilding the main PK4 to refresh the offline catalog. The Windows packaging script does this automatically. Use its optional `--addon-kit` argument to export a small Workshop ZIP with editable examples. Shared ordering is in `neo/framework/ReprisalOrder.h`, per-field changes in `neo/framework/ReprisalPatches.inl` and the editor dialog in `launcher/mod_loader.inl`.

## Combat upgrades and HUD

Credit costs and cumulative allowances are in `assets/def/healthstation_upgrades.def`. Keep the purchase bits in `neo/game/Player.cpp` stable when adding perks. The range grants practice abilities independently of saved ownership. Edit the new station in `assets/guis/remake_station_combat.gui` and the badge row in `assets/guis/reprisal_combat_feedback.gui`. The badges use the same local frame materials as the boss HUD.

The four TGA masks are included. To redraw them after editing the paths, run `node Doom3Reprisal/source/art/generate_combat_icons.cjs` with the sharp package installed, then rebuild the PK4. The campaign HUD keeps retail save layouts and adjusts the stock media indicators at draw time in `neo/ui/Window.cpp`. A custom HUD can use its own positions by placing these windows outside the stock rectangles.

## Regression tests

From `Doom3Reprisal/source`, set `DOOM3_BASE` to your DOOM 3 (2004) `base` directory and run `python -B -m unittest discover -s tests -v`. Python checks the encounter catalogs, positions and six difficulty budgets. When the original game data is available it also checks the level links and reinforcement lanes against the retail maps, and both flame surfaces on the burning zombie through all four cuts. For a live placement check, see [Check campaign encounters](MODDING.md#check-campaign-encounters).
