# Doom 3 Reprisal COOP 0.2-dev — Windows x64

Experimentální integrační build Reprisal 2.0 + LibreCoop. Není to dokončený kooperativní Reprisal. Dva místní klienti se připojili k serveru a vykreslili Mars City. Celou kampaň a speciální schopnosti zatím nelze považovat za funkční.

Každý hráč potřebuje vlastní Doom 3 (2004) 1.3.1 a archiv `Doom3Reprisal-2.0.0-Windows-x64.zip`. BFG Edition nenahrazuje klasickou hru. Použijte stejný vývojový balíček na obou počítačích. Vyžadován je Microsoft Visual C++ 2015–2022 Redistributable x64.

1. Rozbalte balíček do samostatné zapisovatelné složky.
2. Spusťte `Setup.cmd` a zadejte cestu k vlastní instalaci Doom 3 a k archivu Reprisal 2.0. Původní instalace se pouze čte. Soukromá kopie dat vznikne v `.local/game`; příprava potřebuje přibližně 2 GB volného místa.
3. Hostitel spustí `Host.cmd` a zadá svou IPv4 adresu privátní LAN/VPN. Prázdný vstup znamená `127.0.0.1`, tedy test na jednom počítači. Otevře se dedikovaný server a klient hostitele.
4. Druhý hráč spustí `Join.cmd` a zadá stejnou adresu hostitele. Hra používá UDP 27666. Pokud Windows požaduje síťové oprávnění, povolujte pouze potřebné privátní rozhraní a důvěryhodné účastníky; tento balíček pravidla firewallu nemění.

Pro test dvou hráčů na jednom počítači spusťte Host.cmd s prázdnou adresou a potom:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\Launch.ps1 -Mode Join -Address 127.0.0.1 -ClientPort 27668 -ProfileName player2
```

Start na jiné mapě nebo obtížnosti:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\Launch.ps1 -Mode Host -Address 192.168.0.10 -Map game/mc_underground -Skill 1
```

Výchozí mapa `game/mars_city2` slouží k bojovému testu. Pro úvod kampaně použijte `game/mars_city1`; úvodní scény nejsou plně otestované. Profil hostitele je `.local/profiles/host`, hráčů `.local/profiles/player1` a `player2`. Diagnostika je v `dhewm3log.txt` a `stderr.txt`. Konzolový příkaz `coopStatus` vypíše hráče, jejich souřadnice, zdraví a počty AI. Pro přeskočení na jinou mapu v konzoli serveru nastavte `si_map game/nazev` a spusťte `serverMapRestart`; to je administrativní test, nikoli ověřený přechod kampaní.

Potvrzeno: x64 kompilace, nezměněný Reprisal v Mars City, dvě místní připojení, načtení bojové mapy, vykreslení pistole a HUDu, automatický počáteční checkpoint a nativní OpenGL na RTX 3070. Windows 10 byl použit při testu; Windows 11 a druhý fyzický počítač zatím testovány nebyly.

Známá omezení: původní kód stále blokuje dual wielding a řadu funkcí štítu v multiplayeru; jejich úplná síťová integrace chybí. Glory Kills, sekání těl, upgrady, všichni bossové, obnovování checkpointů, ukládání a přechody celé kampaně nejsou schválené testem. Zůstává chybějící definice zvukového objektu. Ve stísněných místech nemusí existovat volný sousední spawn. Staré savy z Reprisalu ani z LibreCoop nepřenášejte. Dynamická hudba má doplněnou kooperativní větev, ale její poslech a shodný průběh u hráčů nebyly ověřeny; balíček žádnou hudbu neobsahuje.

Síťový kód Doom 3 má známé závažné bezpečnostní problémy. Používejte pouze důvěryhodnou privátní LAN/VPN. Nesdílejte port na internetu ani nevytvářejte přesměrování na routeru. Spouštěč odmítá veřejné IPv4 adresy, zapíná `net_LANServer 1` a vypíná síťové stahování balíčků. To neopravuje všechny zranitelnosti. Shodný vlastní protokol `1.1044` odmítá běžné nekompatibilní klienty. `si_pure 0` je zatím nutné pro testovací překryvy; oba hráči musí použít stejné soubory.

Distribuovat lze tento čistý balíček a odpovídající zdroje, nikoli `.local`, původní PK4, `reprisal_local.pk4`, klíče, osobní savy či hudbu. Přiložený zdrojový archiv a GPLv3 s dodatky id Software odpovídají upravenému EXE. Původní Reprisal obsah a importér si instalační skript vezme z hráčova místního archivu; nejsou součástí tohoto ZIPu. Licence podpůrných knihoven jsou v `licenses`.

Sestavení zdrojů: Visual Studio 2022 s C++, Windows SDK, CMake a x64 knihovny z oficiálního dhewm3-libs. Ze zdrojového archivu:

```powershell
cmake -S source/Doom3Reprisal/source/neo -B build -G "Visual Studio 17 2022" -A x64 -DDHEWM3LIBS=C:/dev/dhewm3-libs/x86_64-w64-mingw32 -DHARDLINK_GAME=ON -DD3XP=OFF -DDEDICATED=ON
cmake --build build --config Release --target dhewm3 dhewm3ded --parallel 8
```

`dhewm3.exe` je klient; `dhewm3ded.exe` je server. Údaje o původu a přesných revizích jsou v `SOURCES.json`.


## Testovací verze 0.2-dev

Oba počítače potřebují verzi 0.2-dev. Rozbalte do nové složky a spusťte Setup.cmd. Zálohu 0.1-dev ponechte zvlášť. Pro první test použijte výchozí game/mars_city2. Konzoli otevřete pomocí Shift+Esc. Na volné podlaze zadejte příkaz `checkpoint add` a po smrti počkejte na automatický návrat. Checkpoint je pro aktuální mapu a není uložená hra. Pokud na něm stojí spoluhráč, server hledá volné místo vedle něj.

Testovací kompilace ověřila pohyb, střelbu, úbytek zdraví, návrat poblíž obsazeného checkpointu a aktivaci přechodu do Administration. Jedna dřívější zkouška skončila pádem serveru po přetečení fronty zpráv. Po opravě přenosu zdraví se to v jednom opakování nestalo. Příčina pádu není potvrzena. Verze je experimentální.
