# Doom 3 Reprisal COOP 0.3-dev

Aktuální výsledky jsou na konci v oddílu 0.3.6-dev. Verze je experimentální.

## Archiv 0.1-dev

Tento záznam popisuje experimentální build 0.1-dev, nikoli dokončení všech požadavků. Integrovaný herní kód se sestavuje přímo do x64 EXE. Samostatná LibreCoop DLL byla z testů vyřazena po pádu; hotový balíček ji nepoužívá.

## Zjištěné podklady

- GOG Doom 3 je v `E:\DOOM 3`. Binární text původního `Doom3.exe` obsahuje `DOOM 1.3.1`; přítomny jsou GOG metadata, CHANGES pro 1.3.1 a všech devět retail PK4. Windows metadata EXE mají obecné `1,0,0,1`, proto samotná vlastnost FileVersion nebyla použita jako důkaz verze.
- Živé ModDB odkazy obsahovaly Reprisal 2.0.0 a odpovídající kit 2.0.0. Zadavatel jejich použití výslovně schválil. Oba stažené archivy odpovídaly MD5 zveřejněnému na ModDB; SHA256 a revize jsou v SOURCES.json.
- Reprisal 2.0 je odvozen z dhewm3 1.5.5. Engine a herní C++ kód mají GPLv3 s dodatky id Software. Licence herních médií tím nejsou nahrazeny; distribuční ZIP herní média neobsahuje.
- LibreCoop mění správu entit, kooperativní ID, síťové zprávy, snapshoty, predikci, mapové skripty, spawn a checkpointy. Není to pouze konfigurace pro původní deathmatch.
- Referenční třícestné porovnání proti současnému dhewm3-sdk našlo po normalizaci řádků 73 změněných souborů a 138 konfliktních úseků v 21 souborech. SDK HEAD je srovnávací reference, nikoli doložený původní společný předek. `integration-decisions.json` zachycuje počáteční provizorní volby; následné opravy jsou v Git historii a patchi. Všechny sémantické konflikty dosud nebyly úplně revidovány.

## Provedené změny

- Přenesení kooperativní evidence entit, snapshotů, zpráv, AI a podpůrných tříd z LibreCoop do herního kódu Reprisalu.
- Opravy kolizí deklarací a chybějících metod. Náhrada původního snapshot formátu hráče úplným párem čtení/zápisu z LibreCoop a jeho predikcí.
- Oprava registrace entit: oddělené přidělování běžných a klientských indexů, zachování počtu Reprisal entit, ochrana obsazených indexů a povolení rezervovaného worldspawn slotu.
- Oddělený protokol 1.1043 a název vývojového modu, aby původní Reprisal/LibreCoop nečetly jiný formát snapshotů.
- Hostitelská obtížnost v serverinfo/networksync. Serverové vyhodnocování poškození je výchozí; experimentální clientside damage a clientside movement jsou ve spouštěči vypnuté.
- `REPRISAL_COOP_HOME` umožňuje oddělit časné Windows logy ještě před zpracováním `fs_savepath`. Hostitel a každý klient mají vlastní profil.
- `coopStatus` poskytuje místní diagnostiku. Server ji vypíše také po spawnu připojeného hráče.
- Původní CampaignMusic je v kooperaci zpřístupněna a volána také na klientovi; používá jeho lokální média a replikovaný stav střetu. Zvuk a časová shoda u více hráčů zatím nebyly ověřeny.
- Příprava soukromých dat ze správného originálního `doom_main.script`, lokálního importéru a přídavných coop definic; žádné herní skripty extrahované z retail PK4 se nedistribuují.
- Instalační skript a spouštěče host/join fungují i ve Windows PowerShell 5.1. Spouštěč kontroluje privátní IPv4, používá LAN režim a zakazuje síťové stahování balíčků. Firewall, router a původní hra se nemění.

## Ověření a jeho meze

| Oblast | Důkaz / výsledek |
|---|---|
| Nezměněný LibreCoop | Release x64 DLL sestavena MSVC; nevyužívá se ve výsledné distribuci. |
| Nezměněný dhewm3 | Klient, server a base DLL sestaveny pro x64. |
| Nezměněný Reprisal | HARDLINK_GAME Release x64 sestaven; načten a vizuálně zkontrolován úvod Mars City. Log zaznamenal dokončení načítání mapy. |
| Integrovaný build | Klient i dedikovaný server prošly MSVC kompilací a linkováním. PE hlavičky obou EXE mají AMD64 (0x8664). Přetrvávají varování překladače o nepoužitých proměnných. |
| Dva hráči | Testy se třemi procesy na jednom PC: dedikovaný loopback server + dva klienti. Server zaznamenal vstup obou hráčů; oba klienti načetli `game/mars_city2`, vykreslili pistoli a HUD. |
| AI | Na všech stranách byla načtena stejná bojová mapa a desítky živých AI. To nedokládá korektní boj všech nepřátel, bossů ani celý průchod. |
| Checkpoint | Server zaznamenal vytvoření počátečního checkpointu pro hráče 0 a 1. Obnovení po smrti a po restartu není ověřeno. |
| Grafika | Klientský gfxInfo: NVIDIA GeForce RTX 3070/PCIe/SSE2, OpenGL 4.6.0 NVIDIA 617.42. Mesa není přibalena do vývojové distribuce. Testovací rozlišení bylo nízké, nikoli měření výkonu ve 1440p/4K. |
| Windows | Testovací systém Windows 10 10.0.19045, SDK 10.0.26100.0, MSVC 19.44. Windows 11 nebyl k dispozici. |
| Instalátor | Čistý distribuční instalátor byl skutečně spuštěn přes Windows PowerShell; z vlastních retail dat vytvořil `.local/game` a `reprisal_local.pk4`. |
| Síťové omezení | Ve spouštěči ověřeno odmítnutí veřejné IPv4 a konfliktu portů před spuštěním procesu. Nejde o bezpečnostní audit Doom 3. |
| Distribuce | Kontrolována absence retail PK4, lokálních PK4, `.local`, klíčů a hudby. Odpovídající engine source a licence jsou součástí. |

Původní první odhady počtu hráčů v diagnostice byly opraveny: upstream `GetClientByNum` pro index mimo `numClients` vrací hráče 0. Aktuální diagnostika iteruje pouze `numClients`.

## Konkrétní nedokončené části

1. `DualWield.cpp` stále odmítá multiplayer v mapování spouští a při tasení druhé zbraně. Nestačí odstranit podmínku: je třeba synchronizovat druhou weapon entitu, oba zásobníky, reload fáze a vlastnictví modifikací.
2. Štít, parry, Glory Kills, sekání a gore Reprisalu přidávají stav, který původní snapshoty LibreCoop neznají. Část kódu je omezena na singleplayer. Chybí dokončený protokol, autoritativní rezervace oběti Glory Killu a klientská prezentace výsledku.
3. Upgrady, vlastnictví modulů a persistující data v `spawnArgs` vyžadují samostatný návrh replikace a testování při připojení uprostřed mapy, respawnu a změně mapy. Zachování všech existujících polí v C++ samo o sobě takovou podporu nedokládá.
4. Bossové a hordy Reprisalu často používají lokálního hráče nebo singleplayer podmínky. Neproběhl test všech fází a cílů pro dva hráče.
5. Kampaní se neprošlo od začátku do konce; přechody, úvodní scény, společné cíle a save/load zatím nejsou ověřené. Staré savy mohou mít nekompatibilní rozložení.
6. Existují runtime varování o kolizním modelu vzdáleného hráče a `sound_lightsout_shutter`. Při startu bez coop spawnů se hráči mohou překrývat. Tyto problémy zůstávají otevřené.
7. Neproběhl fyzický LAN/VPN test mezi dvěma PC, měření latence, dlouhý zátěžový test ani ověření Windows 11. V tomto prostředí byl k dispozici jen jeden Windows 10 počítač s RTX 3070.
8. Hudba není v distribučním balíčku. Přidaná kooperativní cesta nebyla ověřena poslechem; při automatických grafických testech byl zvuk vypnutý.

Je tedy doložen skutečný sestavený a spuštěný základ kooperace, nikoli požadovaný hotový funkčně úplný Reprisal COOP. Žádné tvrzení o průchodu celé kampaně, kompletní synchronizaci schopností či odstranění síťových zranitelností se tímto výsledkem nedělá.

## 0.2-dev / první test mars_city2

Záloha 0.1-dev je v dist a v tagu backup-0.1-dev. Větev development/0.2-dev používá protokol 1.1044. Test run-20261228-001640 na loopbacku měřil skutečný stav po 250 ms. Všude byly pozice (-224,-2236,16.25) a (-224,-2192,16.25), fyzická těla, modely bez hidden, změny animace nohou a pohyb o více než 90 jednotek. Žádné varování idClipModel::Handle. Jde o kontrolu modelů, nikoli viditelnosti pixelů. Pokud se nenajde volné místo na startu ani kolem něj, zůstává původní fallback.
Oba klienti i server zaznamenali pokles munice, u hráče 1 pokles zdraví ze 100 na 34 a hráče 0 po vynucené smrti z -999 na 100. Zdroj každého zásahu neurčen. Checkpoint na startu ještě neprokazuje správnou volbu místa.

### AI, dveře a návrat po smrti

V run-20261228-001840 přešel monster_zsec_pistol_2 z cíle 0 na 1. Server a klienti viděli změnu cíle i smrt z 37 na -999 po testovacím poškození od serveru. func_door_240 změnily otevření z 0 na 1 a X z -224 na -266. Checkpoint uložený serverem v 8192 ms měl Y -2239.22 a oběma klientům se hráč vrátil na Y -2239.22. Byl ale blízko startu. První automatická kontrola neprošla, protože odhadla checkpoint z jiného snímku, požadovala větší dráhu a kontrolovala i vstup vzdáleného hráče. ClientPredictionThink záměrně maže jeho BUTTON_ATTACK. Pro další test sledujeme přímo stav zbraně.

### Přechod do Administration

V run-20261228-002025 oba klienti přijali NET_FIRE pro hráče 0 i 1. Test spustil skutečný idTarget_EndLevel mapy přes EV_Activate. Server i oba klienti načetli game/admin, ale přenesli zdraví -999 u mrtvého hráče. Ragdoll se rozcházel mezi klienty. Tento test přechodu selhal. Změny pro další běh omezují čekání po animaci smrti na 1,5 s v GAME_COOP a ukládají mrtvému hráči pro další mapu 100 HP. Nový checkpoint vyžaduje živého hráče na zemi.

### Opakování přechodu a kontroly stavu

Run-20261228-002241 na revizi cff5767 dokončil server i oba klienti bez pádu. Dřívější běh 002025 skončil po Reliable messages overflow pádem dedikovaného serveru s 0xC0000005. Výpis Windows nemá odpovídající symboly z tehdejší Release kompilace. Oprava přenosu zdraví odstranila pozorovanou chybu stavu. Příčina samotného pádu zůstává nepotvrzená.

Hráč 0 uložil checkpoint (-224,-2055.03,16.25). Při návratu hráč 1 blokoval místo a všechny tři procesy změřily (-268,-2055.03,16.34). Kontrola akceptuje osový posun o 44 jednotek pouze při obsazení původního místa. Po druhé smrti těsně před koncem mapy oba hráči vstoupili živí do game/admin. Po scéně se obnovily oba modely a shodovalo se zdraví 92 a 14. Test aktivoval existující cíl konce mapy, neprocházel k němu celou úroveň. Testovací server přidal checkpoint stejnou metodou jako obsluha příkazu. Cesta přes konzoli nebyla ověřena.

Výpis docs/run-002241.txt zachycuje kontrolu. Nová kontrola původních 138 konfliktních úseků vyhledává normalizované bloky v kódu. U 102 chybí přesná varianta LibreCoop. To není počet chyb. Zvláště 87 úseků v Player.cpp vyžaduje ruční rozbor. Test navíc odhalil zastaralý cíl mrtvého vojáka na obou klientech, který původní kontrola zdraví nezachytila.

### Zrušení cíle AI

Run-20261228-002621 po opravě 42049a8 potvrdil mrtvému vojákovi hp=-999 a target=-1 na serveru i u obou klientů. Po smrti hráče na jiné pozici se všechny procesy shodly po dosednutí na (-232.46,-1969.44,16.34), checkpoint měl Z 16.25. Při porovnání v lokálním čase 10,5 s byly rozdíly v pozici i zdraví. Měřicí body neměly společný počátek a nemohly prokázat shodu ve stejném snímku. Výstup se dvěma selháními je v run-002621.txt. Revize 25f7268 místo lokálních hodin páruje každou desátou zprávu podle mapy, klienta, pořadí a hráče. Ověřuje přenos pozic živých hráčů a zdraví včetně mrtvých. Nekontroluje pohyb ragdollu ani vizuální interpolaci.


### 0.2-dev / revize 25f7268 / run-20261228-002835

Test trval 132 s po spuštění klientů. Všechny procesy zůstaly živé do řízeného ukončení. Kontrola tools/check-coop.cjs skončila kódem 0. V docs/run-002835.txt je 916 spárovaných záznamů zdraví hráče (458 snímků na obou spojeních dohromady). Všechny souhlasily. U 880 záznamů živých hráčů souhlasily i pozice v přesnosti výpisu. Po scéně se obnovily oba modely. Na game/admin server zaznamenal zabití spoluhráče a následný návrat s pouhými 14 HP z počátku mapy. Friendly fire je tedy reálné riziko. Checkpoint v tomto běhu ležel blízko místa smrti v rovině XY. Návrat z větší vzdálenosti doložil předchozí běh 002621.

Build pro hraní nemá COOP_TEST. Hraní bylo testováno v instrumentované kompilaci stejné revize na Windows 10 přes loopback. Distribuční ZIP prošel kontrolou obsahu (30 položek), samotný nový ZIP nebyl znovu instalován na druhém PC. SHA256 C001DAF2382429349091AC26B4DB17A3E18F87C03FEF51891BE8C67EAD4E5A01.

Otevřené problémy zahrnují příčinu dřívějšího pádu po přetečení fronty, interakce se skutečnými výtahy, PDA a terminály, zbývající skripty, bossy, dual wielding, štít, Glory Kills, gore, upgrady, ukládání a další mapy. Chybí úplná ruční revize konfliktů. Zkouška replikace neprokazuje plynulost vykreslení, shodu pixelů ani stabilitu při ztrátě paketů. Pouze pro důvěryhodnou privátní síť.

## 0.3-dev / diagnostika a první dvě zkoušky

Oba repozitáře mají tag backup-0.2-dev. Ověřen SHA256 původního ZIPu C001DAF2382429349091AC26B4DB17A3E18F87C03FEF51891BE8C67EAD4E5A01. Nová větev development/0.3-dev používá protokol 1.1045. Záloha se nepřepisuje.

Před pádem 002025 server třikrát odmítl odeslat 16470, 16962 a 17909 bajtů při limitu 16384. Zprávy čekající na potvrzení se dříve připojovaly všechny najednou, takže odmítnutí brzdilo i další doručování. Oprava omezuje dávku na celé záznamy, zachovává pořadí a čekání na ACK. Od 8 KiB čekajících dat odesílá server přednostně frontu bez nového snapshotu. Konečný limit fronty je 64 KiB, limit zprávy zůstal 16 KiB. Přetrvávající přetížení vyvolá odložené odpojení při kontrole klientů. Dříve se hráč mohl odstranit přímo uvnitř herní funkce při odesílání události.

Původní Windows dump 40648 obsahuje čtení 0xffffffffffffffff na RVA 0x359104 v dhewm3ded.exe. Chybí PDB. Přibližná rekonstrukce starého sestavení s mapou linkeru naznačuje idEntity::GetRenderView, ale okolní strojový kód nemá totožné rozložení. Nejde o potvrzený zásobník ani důkaz přesné příčiny 0xC0000005. Nová sestavení používají /Zi /DEBUG:FULL a lokální zachycení minidumpu při neošetřené výjimce. PDB a dumpy jsou mimo distribuční ZIP.

Testy běží odděleně na loopbacku. 003838 má odložené odpojení, friendly fire vypnuté a 100 HP. 004129 má navíc dávkování fronty, friendly fire zapnuté a 125 HP. Test fronty ve všech třech procesech druhého běhu zkontroloval 120 záznamů, rozdělení a přetočení kruhového bufferu. Jde o syntetickou zátěž na mars_city2, bez automatického konce mapy.
## 0.3-dev / výsledný build 85636f1

Aktuální protokol je 1.1047. Oba hráči musí použít stejný balíček. Host.cmd nabízí volbu mapy, friendly fire (výchozí OFF) a minima po smrti (100 HP, povolené 1 až 200). Join.cmd očekává privátní IPv4 hostitele. Na tomto PC jsou data v rozbalené kopii připravená. ZIP má 30 položek bez lokálních dat, SHA256 4E4F6E6F69A80E9F076C80BFDB5039A327F90F5F4350BC6C6FFB75E063A3FCF5. Symboly odpovídající kompilaci a mapy linkeru jsou v build/release03/Release. Zdrojový kód je v source.zip a změny v patches/reprisal-coop-03.patch.

### Měření a opravy

- Dřívější pracovní sestavení 003838 a 004129 dosáhla 1185,9 a 1170,9 sekundy měření. V obou případech nejméně jeden proces skončil předčasně s kódem 0. Řídicí skript proto ukončil zbývající procesy. Příčina předčasného ukončení není doložena. Nepřetržitých 30 minut nebylo ověřeno. V žádném logu těchto běhů není přetečení, příliš velká zpráva ani ERROR. Bez reprodukce nelze uzavřít původní 0xC0000005. Výsledky v docs/stress-*.txt.
- Server obnovoval 100 a 125 HP. Ve druhém běhu mohli klienti krátce zobrazit 100 místo 125 kvůli Init při obnově ze snapshotu. Po měření opraveno uložením a vrácením serverového zdraví kolem Init. Bez opakovaného zátěžového testu. Příznak friendly fire blokuje přímé poškození od jiného hráče, neověřeny všechny nepřímé zdroje.
- V 004746 po skutečné úvodní scéně zůstal druhý hráč mimo hangár. První došel vstupy hráče ke skeneru, neprošel druhými dveřmi. Upraven výhradně závěrečný přesun úvodní scény Mars City. V 005239 oba přistáli na podlaze v hangáru na X 1229,33 a 1311. Žádné vynucení konce mapy. Další automatický postup byl zastaven na přání uživatele.
- Krátká kontrola 005828 release kompilace bez COOP_TEST zaznamenala oba hráče připojené na mars_city2, procesy vydržely do konce 30s kontroly. Bez ověření fyzické LAN, průchodu, boje nebo výkonu. Dlouhé testy se týkají starších sestavení.
- Ručně posouzeny skupiny všech 87 hunků Player.cpp v Player-review-03.md. Není dokončen řádkový audit všech změn.

### Experimentální implementace pro osobní test

Serverové zvednutí štítu a duplikátů zbraní, stav druhé ruky a časování tažení, vstupní příznaky, štít a okno parry, HUD dvojice, nákup vylepšení u zdravotní stanice, počítání zabití, 21 příznaků modulů a část přenosu do další mapy. Výběr cíle Glory Kill na serveru zohledňuje živé hráče, odmítá obsazený hlavní cíl a replikuje časování, styl, omráčení a některé masky zranění. GUI předává stisk a uvolnění pozorovateli, lokální PDA používá impulse 19. Tyto cesty prošly kompilací. Není potvrzen úplný průběh animací, udělení všech upgradů, sekundární cíle, fyzické oddělování končetin, vizuální efekty, pozdní připojení ani všechny podmínky původně určené pro singleplayer. Výtahy, terminály, PDA a zbytek kampaně čekají na osobní test. Neprováděny změny rendereru ani hudebních dat.


## Balíček 0.3.1-dev / engine 0.3-dev 92fc31f / protokol 1.1047

Nový adresář a ZIP jsou dist/reprisal-coop-0.3.1-dev-win64. Společný Reprisal.exe je samostatná grafická nabídka před startem klienta. Klient i server se sestavily x64. Ověřeno vytvoření formuláře a jeho položek, bez spuštění hry přes tlačítka. Původní balíček měl spuštěný server, jeho soubory přepsané během neúspěšného nasazení byly vráceny ze zálohy. Server nebyl ukončen.

Test 011731 odhalil vynechanou inicializaci slotu pistole v multiplayeru. Po opravě 011828 a 012003 byly obě okna 1920 × 1080. Test v režimu COOP_TEST přidělil vybavení, použil ToggleDualWield, InstallMedUpgrade a vstupy střelby a krytu. V 012003 oba klienti a server naměřili pravý zásobník 15 → 9 a levý 13 → 8, guard=1, parry=17284, glory=1, module=1, med=1. Oba klienti otevřeli a zavřeli osobní PDA přidělené lokálně. Neprokazuje vizuální správnost zbraní, zásah odraženým projektilem, provedení Glory Kill, nákup přes panel, sdílení PDA, gore ani ostatní moduly. Fullscreen je výchozí volba launcheru, měření bylo v oknech. Bez dalšího průchodu kampaní.

## 0.3.2-dev
Zdroj 94b97d9, protokol 1.1047. Release x64 sestaven, ZIP ověřen bez lokálních dat. Starší 0.3.1-dev ponechán.
Čtyři krátké pokusy tools/Focus03.ps1 -Seconds 22 na mars_city2, server a dva klienti COOP_TEST. Logy logs/run-20261228-012814, 012916, 013030 a 013124 (poslední společný výsledek).

- Server COOP nově povoluje parry impa. Klient 1 kryl skriptovanou střelu, vlastník se změnil na 1, rychlost vpřed 497,976. Imp 130 → 94 HP na všech třech instancích.
- Opravená reakce AI dovolila omráčení typu 3. Z 80 jednotek bez dorážky, z 50 po testovacím přiblížení a zamíření StartGloryStomp dokončil zabití. Server a oba klienti 94 → −1 HP, maska hlavy 0 → 1. Test vyvolal omráčení a akci přímo. Přirozený vstup, animace, úlomky a jiné končetiny neověřeny.
- Zdravotní stanice func_static_53017 přes Weapon_GUI s přednastaveným fokusem a kliknutím. Zásoba serveru 100 → 90, hráč nastaven na 50 HP, výsledných 60 na všech instancích. Přirozený fokus, zobrazení zásoby na dálku a další panely neověřeny.

## 0.3.3-dev
Zdroj 2f47682, Release x64, protokol 1.1047. Čtyři testy Focus03.ps1 na mars_city2, 18–21 s, server a dva klienti. Logy run-20261228:

- 013518 (-Limb 2) cílené Damage s pistolovým projektilem do Lshldr impa 2618. Po smrti maska i parametr rendereru 2 na všech instancích.
- 013518 výtah po kliknutí vyjel pouze na serveru. Po zahrnutí výtahů mimo viditelnou oblast do COOP snapshotů 013641, 013738 a 013834 dosáhl func_elevator_1 všude z=232 z výchozích −172.
- 013738 kód 347 na func_static_2027 odemkl všech pět předmětů na serveru i obou klientech. Testy Weapon_GUI s přednastaveným fokusem. Bez ověření animace a sběru.
- 013834 (-Limb 8) přímý zásah Lupleg impa 2618 ihned po spawnu zaznamenal jen server. U druhého AI 442 na všech instancích HP 55 → −29, maska i renderer 0 → 8. Později rozdílná záporná HP mrtvoly. Prověřit vznik mrtvoly před prvním snapshotem.
- Implementovány masky hlavních končetin při smrtelném zásahu střelou. Oddělené fyzické kusy, živá zranění, pravé končetiny, vizuální výsledek a další terminály včetně dveří zůstávají neověřené.

## 0.3.4-dev
Zdroj a9fddb3, Windows Release x64, privátní protokol 1.1048. Oba počítače potřebují novou verzi. Původní 0.3.3-dev zůstává samostatně.
Krátké testy Focus03.ps1 v sestavení COOP_TEST, dva klienti a dedikovaný server na jednom PC, game/mars_city2, 16–21 s. Žádné automatické procházení kampaně. Logy logs/run-20261228-*.

- Esc po zavření PDA používá ESC_MAIN. Tab+Esc nebo Ctrl+Esc zachová síťovou nabídku. 014711 seznam OS2Primary v mainmenu.gui obsahuje 1920x1080. 014908 a další běhy posílaly Esc do obou klientů a potvrdily aktivní guis/mainmenu.gui. Soubor obsahuje AdvancedOptionsWin. Ruční kliknutí v pokročilém nastavení a jeho vzhled neověřeny. Spouštěč dál nastavuje rozlišení při startu.
- První snímek mrtvé AI obsahuje polohu, aplikovanou před CSKilled. 014908 a 015216 shodné HP 130 → −10 a počáteční poloha impa 2618 na obou klientech. Nejde o záruku pro všechny mapy nebo pozdní připojení.
- 015148 levá paže zaživa, oba klienti damage 56, HP 74, fyzika podle serveru. 014908 pravá paže, 015216 pravá noha. 015322 zásah levé nohy při spawnu, pak čtyři volání FatalContact na konkrétní klouby mrtvoly. Maska a renderer na obou klientech 8 → 10 → 14 → 30 → 31. Shodné vzorky polohy všech pěti oddělených částí. Přenáší se také rotace. Vznik kusů místně před korekcí se může lišit. Životnost 6 sekund. Neověřen vzhled, přirozený výběr kloubu střelbou ani všechny modely. Čítače pro obě ruce a nohy, zaživa nový řez jen na jedné paži impa, nohy až po smrtelném zásahu. Bez synchronizace drobných částic.
- 015115 po testovacím omráčení a zamíření na impa oba klienti obdrželi cíl 1405300, styl 6, kontakt 0 → 1 a ukončení. HP −1, maska hlavy 1. Neověřeny všechny styly ani vizuální souhra animací. Testovací kód není součástí spustitelného Release.

## 0.3.5-dev
Windows x64, protokol 1.1049. Testy 022903 a 023109 na mars_city1 se dvěma klienty. HD vrstva 006 > 005 > 004 před Reprisalem, pouze obrázky bez kolizí s jeho cestami. 6786 unikátních názvů, HDREAD JPG i TGA z hd004, AF 16, down 0/0/0. Oba hráči bez pistole. Předání v mc_underground a dual nezkoušeno.
První běh odhalil propad těla na klientech. Po opravě shodná poloha impa, část těla přes 10 s, probuzení přímým impulzem. Během úvodu se po impulzu poloha nezměnila. Detailní synchronizace do 16 těles AF. Limity 32/96, vyřazování při překročení ani jednotlivé zbraně neotestovány.

## 0.3.6-dev
14dce22, Windows x64, protokol 1.1050, UDP 27676. HD vrstva ponechána. COOP_TEST na mars_city2, server a dva klienti, bez průchodu kampaní. Běh 093128 s HD vyčerpal čas načítáním. Další krátké testy bez HD. Neplatné umístění NPC v 093400 a 093534 opraveno v testu.
- 093227 a 093706. Server bez automatického uspávání těl a částí, klient přebírá transformace. Tělo impa i paže rest=0, poslední poloha těla na obou klientech shodná. Limity 32/96 trvají. Samostatná hlava ani dlouhodobý výkon neověřeny.
- Proti 888c73a zachovány příznaky poškození a přidána ochrana postav character proti hráčům s výjimkou explicitního povolení skriptem. Test char_betruger 1 → 1 HP. V 093706 NPC vzniklo před příchodem druhého klienta za zády hráče. Oba klienti přehráli vynucené animace 9/11/15 (idle, chůze, gesto). Vizuální shoda všech NPC a filmových scén neověřena.
- Pistole imp 130 → 74 → −94 HP, maska 0 i po zásahu mrtvoly. Přímý test silnějšího zásahu oddělil paži. Krvácení, sekera a pila vizuálně neověřeny.

## 0.3.8-dev (1.1051)
Server posílá příznaky inv_name a pdaSecurity při změně. Klient obnoví i otevřený panel. Autorizační pravidla beze změny. NPC používají pozici ze snapshotu přímo pro kolizní model bez druhé simulace chůze. Omezeny duplicitní výpočty ragdollů.
Check038, mars_city1, 2 klienti 1080p D3HDP, 36 s. Oba přijali prázdnou sadu oprávnění, 56 shodných kombinací NPC, pozic a animací. Neověřen skutečný průchod kartou, chůze po trase, vizuální T-pose a ragdolly v boji.
Závěr měření 59–61 FPS (16,4–16,9 ms), Windows 74 Hz, VSync 0. Session.cpp vypíná nezávislé vykreslování v síťové hře. Změna odložena.

## 0.4.0-dev (1.1052)
Klient interpoluje kameru a pózy první osoby podle fáze predikce. Prezentační časování používá přesné čekání. Serverový tick zůstává na 60 Hz.
Běžné zásoby mají serverový záznam o sebrání pro každého hráče. Příběhové předměty, karty a skriptované předání úvodní pistole používají společná pravidla. Výbavu po smrti server umísťuje podle dosavadních pravidel. Pro hráče vyhledá schůdné místo u bodu smrti a při neúspěchu použije původní checkpoint nebo start.

Test mars_city2, dva klienti (VSync 0 a 1) a dedikovaný server. Oba klienti v ustálených vzorcích dosáhli přibližně 75 FPS (13,3 ms). Testovací server přidělil 25 HP zvlášť oběma hráčům ze stejné lékárničky a zamítl opakované sebrání prvním hráčem. Po vynucení smrti server provedl respawn za 12,4 jednotky od bodu smrti se 100 HP. Záznam je v logs/run-20261228-144011. Test proběhl řízeným vyvoláním herních metod. Vizuální ověření rukou a zbraní v boji, použití karet a sběr všech druhů vybavení během kampaně jsou otevřené. Kód testovacího scénáře v distribučních binárkách není.

## 0.4.1-dev (1.1053)
První osoba interpoluje pozici a rotaci zbraně vůči kameře mezi simulačními ticky a vzorkuje skelet přebíjení do oddělené paměti pro vykreslení. Server řídí orientaci a pohyb AI. Klienti přebírají aktivní animační kanály, začátek a fázi animace bez opakované simulace pohybu. Po smrti klient ukončí živou animaci, útok a zvukové smyčky. Ragdoll zůstává aktivní.

Krátký test na mars_city2, logs/run-20261228-163406. Klienti dosáhli 60 FPS (16,7 ms) a 75 FPS (13,3 ms). Oba po testovacím zabití impa zaznamenali aktivní ragdoll a prázdný hlavní animační kanál. Vizuální třes při přebíjení, poslech smyček, přesnost útoků v kampani a 120 FPS samostatně neověřeny.

## 0.4.2-dev (1.1054)
Lokální zbraň ukládá pózu jen při novém predikovaném ticku a na každém vykreslení vzorkuje vlastní skelet. Obrazový čas nevrací zpět korekce predikce. Příznak svítilny ve snapshotu už v COOP nespouští přebíjení. Singleplayer dál používá původní časování. Srovnání singleplayeru bylo provedeno v kódu.

Klient nepřehrává fyzikální a útočné příkazy z animačních rámců AI. Pozemní zásah běžnou kulkou nedostane svislý impuls vzhůru. Snapshot přenáší i pevné animační snímky. Střelba a bolest AI používají serverovou zvukovou událost ve snapshotu. COOP nepřehrává umělý zvuk potvrzení zásahu. Individuální pickup posílá příjemci zvuk a HUD oznámení. První zbraň se automaticky vybaví a podporované zbraně odemknou duální držení při prvním sebrání. Duplikát doplňuje pouze střelivo. Příběhové předměty používají původní společná pravidla.

Krátký scénář se dvěma klienty na mars_city2, logs/run-20261229-113430. Automatické povely posílaly pohyb, střelbu a přebíjení. Diagnostika zaznamenala přibližně 60 a 75 vzorků i různých stavů kostry za sekundu. Oba hráči získali stejný světový pickup nezávisle a opakovaný pokus prvního hráče server zamítl. Poslech zvuků, přirozený boj s více různými monstry a dlouhodobá vizuální plynulost nebyly ověřeny.

## 0.4.3-dev (1.1054)
Živá NPC klient kreslí se zpožděním přibližně dvou snapshotů. Při vykreslení interpoluje pozici a natočení, vzorkuje skelet ve stejném čase a odvozuje polohu připojených modelů z vizuálních kloubů. Autoritativní fyzika a ragdolly se nemění. Čas viewmodelu koriguje fázi postupně. Kamera vychází z nových predikovaných ticků.
Displej samopalu má vlastní GUI pro každou zbraň. Při opakované predikci se nepřepisuje a starší snapshot nevrací zpět predikovaný počet nábojů. Vykreslovací posun displeje míří k pozorovateli. V kontrolovaných variantách modelu je jedna plocha pro GUI.
Krátký test na mars_city2, logs/run-20261229-161239. Dva klienti při 60 a 75 FPS zaznamenali mezilehlé fáze NPC, vlastní GUI samopalu a během animace až 60 a 75 různých póz zbraně za sekundu. Přetrvávající problikávání při ručním hraní zatím nebylo vizuálně ověřeno. Dodaný klip zachycuje převážně načítání a na konci pistoli.

## 0.5.0-dev (1.1055)
Security Checkpoint v mc_underground odkládá konkrétní zámek do průchodu aktivní skupiny. Původní příběhový trigger zůstává jednorázový a po uzavření existuje bod na průchozí straně pro pozdní připojení. Výdej běžné skriptované výbavy používá individuální nároky. Proti duplicitě se eviduje aktuální entita hráče i trvalý identifikátor profilu.
TAB otevírá místní PDA v COOP. Klienti dostávají seznam příběhových záznamů, e-mailů, videí a příznaků přístupu. Svítilna se získává existujícím skriptem, její vlastnictví a stav server přenáší oběma hráčům. Připojené hlavy se vzorkují společně s tělem a chybějící vazba modelu zbraně se obnoví po doručení modelu. Prázdný tip neotevře HUD rámeček.
Host ukládá při přechodu kampaně dvě rotující pozice. Launcher nabízí novou hru, pokračování a výběr pozice. Obnovení začíná na začátku cílové mapy. Ruční uložení uvnitř mapy a obnova jejího rozehraného stavu nejsou součástí tohoto vydání.

Cílené testy s dvěma klienty na loopbacku. Simulované stisky TAB doručené do obou oken otevřely a zavřely PDA. Po nastavení výchozích pozic u Security Checkpointu proběhlo čekání na druhého hráče a následné zamčení při průchodu. Stejnou munici získali oba. Test zároveň odhalil opakovaný nárok při změně uživatelských údajů během připojování. Oprava používá i ID entity a opakovaný herní sběr na konečném buildu nebyl samostatně otestován.
Zkušební přechodový soubor obsahoval dvě identity. Po novém spuštění hostitele test potvrdil čtení obou záznamů a obnovu profilu prvního připojeného hráče při obráceném pořadí. Kompletní obnovení obou hráčů, funkci svítilny po obnovení, poslech médií PDA a skutečný průchod kampaní zbývá ověřit. Původní pickup animace nejsou v tomto vydání obnovené. Úplná vizuální kontrola cutscén, druhé zbraně, HUD a displeje samopalu zbývá.

## 0.5.1-dev (1.1056)
COOP zpracovává kliknutí do PDA nezávisle na dostupnosti modelu zbraně. Otevřené vzdálené PDA blokuje kliknutí do světa. Server použije vlastní zaměření panelu, páruje stisk a uvolnění na stejném panelu a pošle klientům odezvu. Kurzor při aktualizaci zaměření už nepřeskakuje do rohu.
V krátkém testu se připojili dva klienti. Dokončení úvodní hlášky, Download a platný kód skříňky 001 nebyly ve zkušebním okně potvrzeny. Návaznost všech původních skriptů, zvuků a vizuálních stavů zůstává k ověření.

## 0.6.0-dev rozpracováno
Zálohy backup/0.5.1-dev a vývojové větve development/0.6-dev existují ve workspace i v repozitáři enginu. Dosavadní distribuce a profily nebyly upraveny.

Snímek uživatele potvrzuje vydání Reprisalu 2.1 i kitu na ModDB. Oficiální seznam v indexu vyhledávače stále ukazoval 2.0, živý HTTP přístup narazil na ověření Cloudflare a obě rozhraní pro ovládání prohlížeče selhala při zápisu souborů jádra. Archivy 2.1 a Hellraiser nebyly nalezeny v kontrolovaných místních adresářích. Pro migraci je potřeba skutečný kit 2.1 a pro kompatibilitu místní archiv Hellraiseru. Výchozí upstream pro třícestné porovnání je 888c73a, COOP základ d173660. Hellraiser 1.0 je podle svého ModDB záznamu proprietární addon pro Reprisal 1.5.

Vývojový launcher čte seznam map a jejich názvy z instalovaných PK4 a volných souborů. Kampaň řadí podle základní deklarace a odděluje speciální a multiplayerové mapy. Přímý výběr mapy se při načítání pozice nepředává. Test tools/Test-MapCatalog.ps1 a kompilace C# prošly. Test našel 27 map kampaně, 5 speciálních a testovacích a 5 multiplayerových. Rozběhnutí všech map v COOP není ověřeno.

Ruční COOP uložení zatím chybí. Session::SaveGame výslovně blokuje síťovou hru a dedikovaný server. GameLocal::SaveGame již ukládá objekty a skripty, ale InitFromSaveGame neobnovuje registr COOP entit, síťové vazby nově připojených klientů ani nároky pickupů. Před zpřístupněním ručního uložení je potřeba otestovat serverový obnovovací postup a pořadí připojení. Transition0.dat a transition1.dat se nemění. Žádný nový distribuční balíček nebyl vytvořen.

### Migrace na Reprisal 2.1
Dodané archivy byly ověřeny a zpracovány místně. Čistý kit vytvořil větev upstream/reprisal-2.1 (1e7d0e1) nad čistým Reprisalem 2.0 (888c73a). Třícestné sloučení s COOP 0.5.1 (d173660) po ignorování rozdílů na konci řádků vyžadovalo ruční řešení v šesti souborech. Merge 64f2623 zachoval protokol 1.1056. Inkrementální klient i dedikovaný server prošly kompilací.
Instalátor čte ověřený ZIP 2.1 a doplňuje COOP deklarace do skriptu z aktuálního importu. Lokální data v runtime/setup21/.local/game jsou oddělená od vydání 0.5.1. Import dokončil včetně D3HDP. Test launcheru pomocí tools/Test-MapCatalog.ps1 -GameRoot runtime/setup21/.local/game našel 27 map kampaně, 5 speciálních a 5 multiplayerových.
Krátký test na mars_city2, logs/run-20261229-231125. Připojili se dva klienti, oba přijali aktualizace příznaků panelu a dosažené FPS odpovídalo nastaveným 60 a 75. Test nepotvrzuje průchod kampaní ani úplnou paritu novinek. Další spuštění obdobného smoke testu má smysl po změně síťového formátu nebo importu herních dat.
Hellraiser je prověřený z dodaného lokálního archivu. Přímé zapnutí je odložené kvůli kolizím skriptů, definic a HUD. Viz docs/HELLRAISER_COMPAT.md. Žádné cizí balíky se nepřidaly do distribuce.
Ruční uložení uvnitř mapy, plná obnova dvou klientů podle identity a dříve hlášené vizuální a interakční regrese zůstávají otevřené. Proběhlo jen vývojové sestavení. Balíček 0.6.0-dev nebyl vydán.


### Vývojový archiv rozehrané mapy
Commit enginu fb1d817 přidal serverový příkaz coop_archive. Ukládá stav GameLocal včetně identit hráčů, registru síťových entit a individuálních nároků na pickupy. Soubor coop/world.dat se nahrazuje atomicky a předchozí generace zůstává v coop/world.previous.dat. Formát přechodových save souborů a síťový protokol 1.1056 jsou beze změny.

Inkrementální kompilace klienta a dedikovaného serveru prošla. Test na mars_city2 se dvěma připojenými klienty ověřil vznik aktuálního archivu i rotující zálohy. Oba archivy obsahovaly dvě různé identity a koncovou značku. Výstupy jsou v logs/run-20261229-232154.

Izolovaná zkouška obnovy přečetla hlavičku formátu 13 a došla k načítání mapy. Příprava obnoveného světa nedoběhla do 45 sekund a nebyla zaznamenána závěrečná kontrola stavu hráčů. Viz logs/restore060-20261229-232322. Další krok je rozlišit precache mapy od obnovy objektů a skriptů v InitFromSaveGame. Pak zbývá obnovit síťové sloty podle identity při opačném pořadí připojení a přidat obsluhu v ESC menu. Příkaz je určený pro vývoj. Opravy interakcí a animací i integrace Hellraiseru čekají. Balíček 0.6.0-dev nebyl vydán.


### Diagnostika obnovy rozehrané mapy
Commit enginu 5bdfeee obnovuje režim COOP před deserializací a ošetřuje chybějící kurzor u hráčů na dedikovaném serveru. Instrumentace odlišila dokončené načtení HD mapy od chyb při čtení objektů. Zkušební volání InitFromSaveGame navíc muselo po dobu obnovy nastavit Session::savegameVersion na SAVEGAME_VERSION (18). S implicitní nulou čte zvukový subsystém starší formát, přeskočí šest uložených bajtů a posune čtení kolizí a následných objektů.

Izolovaná zkouška nad existujícím archivem mars_city2 dokončila obnovu světa a vrátila u obou uložených hráčů 100 HP a 4103 v bitové masce zbraní. Log je v logs/restore060-20261229-233450. Volání s nastavením verze je zachyceno v logs/Restore060-SessionProbe.patch. Diagnostické spuštění nebylo zapojeno do čistého buildu. Pro běžné načtení zbývá přidat obsluhu v Session a síťovou rezervaci slotů podle uložených identit. Opětovné připojení klientů ani ESC/F5/F9 zatím nebyly ověřeny. GUI, animace a Hellraiser čekají. Balíček 0.6.0-dev nebyl vydán.

## 0.6.0-dev dokončení (30. 12. 2026)
Tento oddíl nahrazuje starší poznámky výše, podle kterých ruční ukládání a Hellraiser chybí.

### Hotové a ověřené se dvěma klienty na jednom PC
- Ruční ukládání celého světa: F5/F9, launcher a příkazy coop_save a coop_load. Soubory jsou v coop/saves, předchozí generace zůstává jako .save.previous. Po načtení souhlasí pozice, zdraví, brnění, zbraně, dvojice pistolí, štít, moduly, PDA, přístupy, dveře, mrtvola a panel. Jediný rozdíl jsou tři dobíhající skriptová vlákna (world060-Live).
- Starý vývojový archiv world.dat z 29. 12. se stále načte.
- 37 z 37 map se načte, uloží a obnoví na serveru bez hráčů (maps060-20261230-012121). Nejde o průchod kampaní.
- Uložený svět nově nese i archiv událostí pro klienty: skryté stěny, rozbitá světla, otevřené skříňky, parametry obrazovek. Po načtení byla skříňka 017 u obou klientů otevřená a panel odemčený (panels060-20261230-011912-33900).
- Nástěnné panely skutečným kliknutím: skříňky 001 a 017, výtah v mars_city2, stroj, bezpečnostní panel a přechodová komora v mc_underground. Kliknutí vidí i spoluhráč.
- PDA: úvodní hláška, záznamy, e-maily, tlačítko přehrání zvuku, video, hlavní a dílčí úkoly, stav po načtení. Klik v PDA už nestřílí ze zbraně, zásah PDA zavře.
- HUD při sebrání: pulzy zdraví, brnění a munice a hologram nové zbraně. Reprisal 2.1 žádnou animaci ruky při sebrání nemá.
- Držení deseti zbraní a obě svítilny ze strany spoluhráče (pose060). Displej samopalu svítil ve 24 snímcích střelby za sebou.
- Hellraiser jako volitelný režim, viz HELLRAISER_COMPAT.md.

- Vydaný ZIP: Setup z originálních archivů, Host a Join, F5 a F9 v okně hostitele, návrat obou hráčů na místo.
- Přechodová pozice z 0.5.0 (slot 1, game/alphalabs1) se v kopii profilu načetla a hostitel dostal svou výbavu. Druhý záznam patří profilu z jiného PC, jeho obnova tedy ověřená není.

### Neověřené nebo známá omezení
- Souvislý průchod kampaní, bossové a hordy.
- Hra na dvou počítačích po síti. Všechny testy běžely na jednom PC.
- Uložení a načtení klikáním v nabídce Esc. Příkazy pod ním jsou ověřené.
- Poslech zvuku. Testy běžely bez zvuku, u zvukových záznamů je ověřené jen tlačítko a stav v HUD.
- Třes hlav v cutscénách a škubání NPC. Nasnímané úvodní záběry byly plynulé, ale hlavy zblízka v nich nebyly.
- Security Checkpoint nebyl v této etapě znovu projitý. Jeho kód se nezměnil a poslední test je z 0.5.0.
- Panel ve mc_underground func_static_5260 se nepodařilo v testu zaměřit.


## 0.6.0-dev, oprava podle videa (30. 12. 2026)
Tento oddíl nahrazuje body výše o třesu hlav. Protokol je nově 1.1057, oba hráči potřebují stejný balíček.

### Hotové a ověřené snímky ze hry (jeden PC)
- Obraz klienta v COOPu má jeden plynulý čas pro kamery, postavy, hlavy, lodě a pohyblivé části. Trhání o 48–50 ms v měření úvodu zmizelo. Pózy ve scénách se kreslí ze zaznamenaných taktů, takže postavy neskáčou u střihů a věci v rukou drží. Třes proti kameře: 99 % snímků pod 1 px (dříve 6–10 px), loď při přeletu 0,8 px (dříve 7 px).
- Klávesy v COOPu: kop (Q, dříve omylem hlasoval), rychlý granát (G) a svítilna na zbrani (L) jdou přes server a hráč je vidí. Na mapách bez zbraní granát záměrně nejde.
- Bez helmy a brnění až do zbrojnice: žádný rám, HUD ani pancíř, postava má triko a vlastní hlavu (zrcadlo). Po vydání výstroje proběhne nasazení helmy a objeví se rám Hellraiseru a HUD.
- Prostředí přes server: automat, plechovka (vzít, napít se), umyvadlo s vodou, vysoušeč, automat na jídlo, židle, salutování, zvednutí a hození věci. Nápověda klávesy u zaměřovače.
- Gore v COOPu: krev na stěnách, zemi a stropě, úlomky, rány na hlavě a hrudi, odtržené končetiny, raketa roztrhá tělo. Se zapnutým Hellraiserem i bez něj.

### Neověřené nebo známá omezení
- Mýdlo, kávovar, mikrovlnka, zásuvky a přepínání lampy používají stejnou cestu, samostatně odzkoušené nejsou.
- Klávesa I (prohlédnout zbraň) nemá v Reprisalu 2.1 žádný viditelný účinek, kód pózu nikde nečte.
- Nárazový běh se štítem a většina modulů zbraní zůstává jen v singlu.
- Hlasování ano/ne na F1 v COOPu nefunguje, jeho kód sdílí kop.
- Test ve dvou počítačích přes síť neproběhl.
- Spoluhráč vidí pohyb ruky, ne model plechovky v ní.
- Hráč, který se připojí později, nevidí starší krvavé skvrny.
- Jen v singlu zůstává: ohoření od plazmy, kostra z popela, odštípnuté vesty, dělení těla v rovině řezu a plazící se nepřátelé bez nohou.

## 0.6.0-dev, moduly, ohoření a plazení v COOPu (30. 12. 2026)
Tento oddíl nahrazuje body výše o funkcích jen pro singl. Protokol je nově 1.1058, oba hráči potřebují stejný balíček.

### Hotové a ověřené krátkými testy (jeden PC, server a jeden nebo dva klienti)
- Prostředí v Mars City: mýdlo, kávovar (uvařit, vzít, napít se), mikrovlnka (otevřít, ohřát), zásuvky, lampa (zhasnout, rozsvítit).
- Plechovka i kelímek jsou vidět v ruce spoluhráče, i když pije.
- Ohoření od plazmy, kostra z popela, rozseknutí těla sekerou (i s Hellraiserem) a nepřátelé, kteří se po ztrátě nohy plazí.
- Náraz se štítem: server zásah započítal a ubral výdrž.
- Moduly: zámek a dávka raket, paprsek BFG (vidí ho i spoluhráč), nabitý výstřel Gauss, granátomet na reaperu.
- Moduly, reaper a sekera leží na mapách i v COOPu (klient je vidí až od 1.1059). Každý hráč si bere svůj kus.
- Opraveno: reaper (slot 15) se nevešel do síťového stavu zbraní.

### Neověřené nebo známá omezení
- Hák potřebuje dvouhlavňovou brokovnici z datadisku Resurrection of Evil. Ta v instalaci není, takže hák nejde získat ani odzkoušet.
- Zbývající moduly a štít ověřuje následující oddíl.
- Přísavný granát letěl a vybuchl, samotné přilnutí potvrzené není. Lano háku na straně spoluhráče nebylo kontrolováno.
- Uložená pozice z předchozího sestavení obnovila svět, návrat hráče na původní místo v ní nebyl potvrzen.
- Test ve dvou počítačích přes síť neproběhl. Dlouhé regresní testy všech map po této změně neběžely.
- Jen v singlu zůstává: odštípnuté vesty, kombinace úderů a zásobník kulometu po přerušeném přebití.

## 0.6.0-dev, štít ve zbrojnici a zbývající moduly (30. 12. 2026)
Protokol je nově 1.1059, oba hráči potřebují stejný balíček. Tento oddíl opravuje předchozí tvrzení: moduly, reaper a sekera sice na mapách ležely na serveru, ale klient je neviděl.

### Opraveno
- Předměty umístěné až za běhu mapy (štít, moduly, reaper, sekera) se posílají klientům. Po sebrání zmizí tomu, kdo je sebral.
- Štít leží ve zbrojnici v Mars City (mapy mars_city1 a mars_city2). V Mars City Underground podle návrhu Reprisalu není. V COOPu má větší dosah, protože v cestě ke stolu stojí židle.
- Klient nepočítal polohu štítu, takže nebyl vidět v ruce, i když na serveru blokoval. Teď ho vidí majitel i spoluhráč, včetně nabité cívky. Klientům se posílají také údery, výboj a zvuky.
- Vlastní stín hráče už nepadá v ostrých klínech přes štít před očima.

### Ověřeno krátkými testy (jeden PC)
- Štít: vidět na stole, sebrání při chůzi na obou mapách, sklopený i zvednutý, blokování úderu, i s Hellraiserem.
- Cívka štítu: blokovaný úder zraní útočníka za 25.
- Kulomet: motor (roztočení bez střelby, pak hned palba), dvojitá hlaveň.
- Brokovnice: jednotná střela a optika na zbrani. Modul reprisal_shotgun_piercing je zúžení hlavně, ne průstřel. Kód rozptyl zužuje, měření na pohyblivém cíli ale rozdíl průkazně neukázalo.
- Odrazové plazmové střely, rozptyl BFG, silný úder sekerou, dvojitý řetěz pily (600 místo 50 zranění při stejně dlouhém řezu), zásobník SMG na 80 ran.
- Přísavný granát zůstal přilepený na zdi.

### Neověřené nebo známá omezení
- Hák a průrazná střela patří dvouhlavňové brokovnici z Resurrection of Evil. Ta v instalaci není.
- Zvuky štítu nebyly poslechnuty, testy běží bez zvuku. Jiskry při zásahu nebyly zachyceny na snímku.
- Moduly ve skříňkách nebyly prohlédnuty na každé mapě, zkouška použila moduly položené na zem.
- Test na dvou počítačích, průchod kampaní a dlouhé regresní testy map neproběhly.

## Licence, instalátor a angličtina (30. 12. 2026)

- Instalátor `Doom3ReprisalCoop-0.6.0-dev-Setup.exe` (Inno Setup 7, bez práv správce) balí jen čistý ZIP. Najde Doom 3 z GOG nebo Steamu, ověří součty archivů Reprisal 2.1.0 a Hellraiser 1.0 a spustí přípravu dat. Není digitálně podepsaný.
- Spouštěč, dávkové soubory a instalátor jsou v angličtině, přibyl anglický návod `package/README.md`.
- Přehled autorů a licencí je v `package/NOTICE.md`. Definice a skripty LibreCoopu a licence knihoven jsou nově i v Gitu, dřív byly jen v `dist`.
- Běhové knihovny Visual C++ si příprava dat bere z hráčova archivu Reprisalu.
- Ověřeno na jednom PC: čistá instalace s Hellraiserem i bez něj, odmítnutí špatného archivu a složky původní hry, přeinstalace se zachováním dat a uložených her, odinstalace, Host + Join + F5 + F9 z nainstalované kopie. Soubory původní hry se nezměnily (velikosti a časy v `base`).
- Neověřeno: jiný počítač, Windows 11, Steam verze hry a chování SmartScreenu u staženého instalátoru.

## 0.6.1-dev (31. 12. 2026)

- Hráčova složka 0.6.0 obsahovala data z Reprisalu 2.0 (reprisal.pk4 111 075 336 B), engine byl 2.1. Chybělo 39 modelů `models/reprisal/station` a další materiály a částice, proto černé krychle a čtverečky. Dosavadní testy běžely na datech 2.1 z `runtime/setup21`, takže to neodhalily. Spouštěč, příprava dat a instalátor teď kontrolují velikost balíku 2.1.0 (114 830 808 B).
- Výtahy: části připevněné k pohyblivému tělesu přebírají na klientovi polohu vůči němu, ne absolutní polohu z poslední zprávy. V `oldcommele` klesla odchylka dveří z -14 až +12 jednotek na 0. Kabina mezi fázemi pohybu pokračuje v rychlosti, dokud nepřijde zpráva serveru; pohled hráče se vůči ní hne nejvýš o 0,06 jednotky (dřív až 5) a ve `func_elevator_1` o 0,6.
- Helma se klade na zobrazenou hlavu (`CoopPresentation::Shown`), ne na polohu z ticku.
- Protokol 1.1060.
- Uložená hra si při načtení znovu dohledá definice podle jména třídy (dosud jen v jednom hráči), jinak po změně dat klient skončil chybou. Ověřeno na kopii hráčovy pozice `test` z 0.6.0.
