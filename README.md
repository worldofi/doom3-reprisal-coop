# Doom 3 Reprisal COOP — vývojová pracovní kopie

Skutečně sestavený experimentální Windows x64 port Reprisal 2.0 + LibreCoop. Původní GOG instalace v nadřazené složce se nepřepisuje. Verze 2.0 byla použita se souhlasem zadavatele: živé odkazy ModDB již nenabízely požadované 1.9.1/1.9.0.

Čistý ZIP: `dist/reprisal-coop-0.3-dev-win64.zip`. Návod: `package/README-CS.md`. Tento výsledek není dokončený mod se všemi funkcemi Reprisalu; přesné výsledky a překážky jsou v `docs/STATUS.md`.

Složky `downloads`, `sources`, `build`, `runtime`, `dist` a `logs` jsou záměrně mimo nadřazený Git. Zdrojový kit má vlastní Git repozitář: `sources/reprisal-kit`, původní větev `master`, záloha `backup-0.2-dev`, vývoj `development/0.3-dev`. Přesné revize a kontrolní součty jsou v `SOURCES.json`; změny oproti kitu jsou také v `patches/reprisal-coop-03.patch`. Binární balíček obsahuje odpovídající úplný zdrojový archiv enginu `source.zip`.

`tools/Build.ps1` sestaví klienta i server s MSVC. `tools/Package.ps1` zabalí pouze povolené soubory; `.local`, hra, savy a klíče se nezabalí ani po lokálním otestování distribuce. `tools/run-local-test.ps1` je vývojový loopback test. Analytické skripty `analyze-merge.cjs`, `stage-integration.cjs`, `restore-coop-functions.cjs`, `integrate-player-network.cjs` zachycují původní integrační postup. Neopakujte staging nad hotovou větví: přepsal by následné ruční opravy. Pro obnovení výsledku použijte Git větev, přiložený zdrojový archiv nebo patch na původní kit.

Distribuce neobsahuje komerční herní PK4, klíče ani soundtrack. Instalátor vytvoří soukromá data z hráčovy vlastní instalace a lokálního originálního archivu Reprisal. Síťové použití je omezeno spouštěčem na důvěryhodnou privátní LAN/VPN.


## Regrese 0.2-dev

V samostatné relaci PowerShell 7 z kořene projektu použijte následující příkazy. Kompilace s COOP_TEST mění vstupy a vynucuje herní události jen v testovacím adresáři s nastavenou proměnnou COOP_TEST. Nepoužívejte ji pro běžné hraní. Test využívá připravená lokální data runtime/integrated a DLL runtime/coop/bin.

```powershell
$env:CL='/DCOOP_TEST'
try { ./tools/Build.ps1 -BuildDirectory build/test02 } finally { Remove-Item Env:CL }
./tools/Test-Coop.ps1 -Seconds 132
$run=Get-ChildItem logs/run-* | Sort-Object Name | Select-Object -Last 1
node tools/check-coop.cjs $run.FullName
```

Dva klienti běží na stejném PC s vypnutým zvukem. Na pomalém stroji prodlužte dobu testu. Vyhodnocení je určeno pro výchozí mars_city2. Výsledky i omezení uvádí docs/STATUS.md.


