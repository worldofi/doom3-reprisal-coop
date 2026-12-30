# Doom 3 Reprisal COOP 0.6.0-dev — Windows x64

Experimentální integrační build Reprisal 2.1 + LibreCoop. Cílené testy se dvěma klienty na jednom PC prošly, souvislý průchod kampaní a hra na dvou počítačích zatím ověřené nejsou.

Každý hráč potřebuje vlastní Doom 3 (2004) 1.3.1 a archiv `Doom3Reprisal-2.1.0-Windows-x64.zip`. BFG Edition nenahrazuje klasickou hru. Použijte stejný vývojový balíček na obou počítačích..

**Nejjednodušší je instalátor** `Doom3ReprisalCoop-0.6.0-dev-Setup.exe`: najde Doom 3, zeptá se na archivy a připraví data. Pak pokračujte bodem 3. Postup se ZIPem:

1. Rozbalte balíček do samostatné zapisovatelné složky.
2. Spusťte `Setup.cmd` a zadejte cestu k vlastní instalaci Doom 3 a k archivu Reprisal 2.1. Původní instalace se pouze čte. Soukromá kopie dat vznikne v `.local/game`; příprava potřebuje přibližně 4 GB volného místa.
3. Spusťte **Reprisal.exe**. Zvolte rozlišení (výchozí 1920 × 1080), případně okno. Pro založení vyberte vlastní LAN/VPN adresu a klikněte na **HOST GAME**. Druhý hráč vyplní stejnou adresu a klikne na **JOIN GAME**. Pro lokální test lze zvolit 127.0.0.1.
4. Alternativně hostitel spustí `Host.cmd`, vybere mapu, přátelskou palbu a minimum HP po smrti. Pak zadá svou IPv4 adresu privátní LAN/VPN. Prázdný vstup znamená `127.0.0.1`, tedy test na jednom počítači. Otevře se dedikovaný server a klient hostitele.
5. Při použití dávkových souborů druhý hráč spustí `Join.cmd` a zadá stejnou adresu hostitele. Hra používá UDP 27676. Pokud Windows požaduje síťové oprávnění, povolujte pouze potřebné privátní rozhraní a důvěryhodné účastníky; tento balíček pravidla firewallu nemění.

Pro test dvou hráčů na jednom počítači spusťte Host.cmd s prázdnou adresou a potom:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\Launch.ps1 -Mode Join -Address 127.0.0.1 -ClientPort 27668 -ProfileName player2
```

Start na jiné mapě nebo obtížnosti:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\Launch.ps1 -Mode Host -Address 192.168.0.10 -Map game/mc_underground -Skill 1
```

Výchozí mapa `game/mars_city2` slouží k bojovému testu. Pro úvod kampaně použijte `game/mars_city1`; úvodní scény nejsou plně otestované. Profil hostitele je `.local/profiles/host`, hráčů `.local/profiles/player1` a `player2`. Diagnostika je v `dhewm3log.txt` a `stderr.txt`. Konzolový příkaz `coopStatus` vypíše hráče, jejich souřadnice, zdraví a počty AI. Pro přeskočení na jinou mapu v konzoli serveru nastavte `si_map game/nazev` a spusťte `serverMapRestart`; to je administrativní test, nikoli ověřený přechod kampaní.


## Nastavení 0.6.0-dev

Oba hráči musí mít verzi 0.6.0-dev s protokolem 1.1059. Rozbalujte vždy do nové složky. Pro začátek kampaně zadejte v nabídce hostitele 1. Enter zvolí bojovou mapu mars_city2. Výchozí přátelská palba je vypnutá a minimum při návratu po smrti je 100 HP. Volby serveru jsou si_coopFriendlyFire (0 nebo 1) a si_coopRespawnHealth (1 až 200). Volba minimálního zdraví nenahrazuje počáteční zdraví při vstupu do mapy. Příkaz checkpoint add ukládá pozici živého hráče na zemi pro aktuální mapu.

Pouze pro důvěryhodnou privátní síť LAN/VPN. Nezpřístupňujte UDP 27676 na internetu. Síťový kód Doom 3 má známá rizika. Předchozí verzi si ponechte, dokud novou nevyzkoušíte. Při chybě najdete logy a případné minidumpy v .local/profiles/host nebo .local/profiles/player1 či player2. Výpisy paměti mohou obsahovat soukromá data, nezveřejňujte je.

## Omezení

Celá kampaň, bossové a hra na dvou počítačích nejsou ověřené. Testy probíhaly bez zvuku. Balík neobsahuje herní data ani hudbu. Při distribuci přenášejte pouze původní čistý ZIP nebo instalátor, nikdy složku .local.

## Licence

Program je pod GNU GPL verze 3 s dodatky id Software (COPYING.txt), úplné zdrojové kódy jsou v source.zip. Autoři a licence cizích částí: NOTICE.md.

## Sestavení

Visual Studio 2022 C++, Windows SDK a CMake. Rozbalte source.zip a použijte oficiální x64 knihovny z revize uvedené v SOURCES.json.

```powershell
cmake -S source/Doom3Reprisal/source/neo -B build -G "Visual Studio 17 2022" -A x64 -DDHEWM3LIBS=C:/dev/dhewm3-libs/x86_64-w64-mingw32 -DHARDLINK_GAME=ON -DD3XP=OFF -DDEDICATED=ON
cmake --build build --config Release --target dhewm3 dhewm3ded --parallel 8
```


Společná nabídka je samostatný spouštěč před startem enginu. Dávkové soubory volí 1080p na celou obrazovku. Krátká zkouška v okně prokázala střelbu z obou pistolí, kryt, časové okno parry, příznak modulu pistole a úroveň vylepšení. Výbava byla přidělena testem. Nejde o ověření všech způsobů získání výbavy v kampani.


## Menu ve hře a ověření 0.6.0-dev

Esc otevírá nabídku Reprisalu. Je-li otevřené PDA, první Esc ho zavře. V nastavení obrazu vyberte 1920 × 1080 nebo jiné rozlišení. Při dalším spuštění má přednost volba ve spouštěči. Původní síťové menu je dostupné podržením Tab a stisknutím Esc. Hra na serveru během nastavení pokračuje.

Krátké testy proběhly na jedné stanici se dvěma klienty. Ověřené jsou stavy v síti a seznam rozlišení, ruční kontrola vzhledu animací a nabídek zbývá. Používejte pouze soukromou LAN nebo VPN. Protokol 1.1059 není kompatibilní se staršími buildy.

0.6.0-dev: Setup načte místní D3HDP z base/zzz_pak004–006.pk4, pokud jsou přítomny. Obrazová data zůstanou v .local. Limity serveru g_coopCorpseLimit 32 a g_coopPieceLimit 96. Pro úvod bez pistole zvolte mars_city1. Oba hráči potřebují protokol 1.1059.

## Pokračování kampaně
Hostitel má dvě střídající se pozice uložené při přechodu kampaně na další mapu. V launcheru zvolte New game, Continue last game nebo přímo jednu ze dvou pozic a stiskněte HOST GAME. Z příkazové řádky lze použít Launch.ps1 -Mode Host -ResumeSlot -2 pro nejnovější pozici nebo hodnotu 0 či 1 pro konkrétní slot.
Pokračování začíná na začátku cílové mapy. Ponechte si adresář .local/profiles. Obsahuje identitu hráče i serverové pozice. Hráči se mohou připojit v opačném pořadí.

## Přenos pozic z 0.5.x
Po Setup.cmd a před prvním spuštěním zkopírujte složku .local/profiles ze staré verze do nové. Totéž udělá na svém PC i druhý hráč, jinak se mu jeho výbava nepřiřadí. Starou složku ponechte jako zálohu. Pak v launcheru zvolte Continue last game.

## Ovládání
Namíříte-li na věc, kterou lze použít, objeví se u zaměřovače klávesa a akce (např. U TAKE CAN). Nápovědu vypíná příkaz konzole coop_useHints 0.

| Klávesa | Co dělá |
|---|---|
| U | Použít: automat na pití a jídlo, vzít plechovku, tyčinku nebo kávu, kávovar, mikrovlnka, umyvadlo, mýdlo, vysoušeč, zrcadlo, lampa, zásuvky, židle (sednout a vstát), zasalutovat, zvednout a pustit drobnou věc |
| Pravé tlačítko myši (s věcí v ruce) | Napít se nebo sníst, co držíte; hodit zvednutou věc |
| X | Dorážka omráčeného nepřítele (Hellraiser) |
| Q | Kop do nepřítele, věcí i automatu |
| Shift + W + pravé tlačítko | Nárazový běh se štítem |
| Pravé tlačítko se zbraní | Druhý režim podle modulu: zámek raket, paprsek BFG, granátomet na reaperu, silný úder sekerou |
| G / E / V | Granát / štít / druhá zbraň |
| F / L | Baterka / svítilna na zbrani (až najdete její modul) |
| Z nebo kolečko | Přiblížení |
| R | Přebít |
| Tab | PDA |
| Mezerník / C / Shift | Skok / dřep / sprint |
| F5 / F9 | Uložit / načíst (hostitel) |

Na počítače a panely se kliká zaměřovačem a levým tlačítkem jako v původní hře.

## Helma a výstroj
V Mars City nosí hráči jen triko, bez helmy a bez HUD. Helmu a brnění dostane každý hráč zvlášť ve zbrojnici v Mars City Underground. Od dalších map je výstroj samozřejmá. Podzemí uložené starší verzí nechává hráčům výstroj, kterou už měli.
Balistický štít leží na pracovním stole ve zbrojnici v Mars City (mars_city1 i mars_city2). Každý hráč si bere svůj. E ho vytáhne nebo schová, pravé tlačítko ho zvedne.

## Ukládání kdekoli v mapě
F5 uloží a F9 načte rychlou pozici. Pojmenované pozice najdete v nabídce Esc. Ukládá a načítá hostitel, druhý hráč se po načtení připojí zpět sám. Uloží se celý svět i oba hráči: pozice, výbava, dveře, panely, nepřátelé a úkoly.
V launcheru lze uloženou pozici vybrat i při založení hry. Z příkazové řádky slouží Launch.ps1 -Mode Host -WorldSave QuickSave. Soubory jsou v .local/profiles/host ve složce coop/saves. Předchozí uložení stejného jména zůstává s příponou .save.previous.

## Hellraiser (volitelné)
1. Oba hráči spustí Hellraiser.cmd a zadají cestu k vlastnímu archivu hellraiser_addon_v1.rar.
2. V launcheru oba zaškrtnou Hellraiser. Když addon chybí, launcher nabídne jeho instalaci.
Bez shodné volby se hráč nepřipojí. Uloženou hru lze načíst jen se stejnou volbou, s jakou vznikla. Vytvořený soubor zz_coop_hellraiser.pk4 nikomu neposílejte.
