# Ruční revize Player.cpp pro 0.3-dev

Číslování vychází z integration-decisions.json. Porovnal jsem význam kolidujících bloků s nynějšími cestami kódu. Jeden hunk často staví vedle sebe zcela jiné metody, protože Reprisal přidal velké úseky mezi původní funkce. Volba pro každou skupinu níže je rozhodnutí o integraci. Neznamená úplný řádkový audit, ověření všech větví nebo přijetí všech úprav LibreCoop.

| Úseky | Rozhodnutí a zbývající ověření |
|---|---|
| 1–3 | Zachovat pózu granátu, signaturu inventáře s rozšířenými parametry a společnou baterii svítilen. Zpoždění lokálního zdraví neaktivovat, poškození určuje server. |
| 4–6 | Zachovat cache příslušenství a ApplyCampaignVitals. Obnovu na klientovi řídit snapshotem. Nová dolní mez HP platí po Init mrtvého hráče. Neaplikovat dynamickou ochranu SP plošně v síti. |
| 7–8 | Hlášky cílů vyžadují lokální HUD. Uložení na klientovi nepoužívat jako autoritu. Sdílení cílů při pozdním připojení zůstává otevřené. |
| 9–13 | Ponechat laboratoř a zkoušky zakončení. Přenášet jen odpovídající logiku do UpdateFocus. Zrušit zákaz zaměření mluvící postavy v kooperaci, zachovat kontrolu útoku a filmové scény. |
| 14–17 | Zachovat tréninkovou mapu a FieldLab. V reálném GuiTrace uložit panel a souřadnice, na vzdáleném klientovi přehrát stisk i uvolnění. Příkazy světa spouští server. Ověřit více panelů na jednom objektu. |
| 18–20 | Nezaměnit kód Resurrection Range za CrashLand. Ponechat výpočet pádu Reprisal a autoritu DamageWithOrigin. Mezní výšky pádů nebyly porovnány. |
| 21–25 | Zachovat archiv modulů, video a Collide. Nekopírovat výpočty kroků do obsluhy GUI. Při vypnutém net_clientSideMovement používat serverovou fyziku. Odlišný čas bobbingu u diváka zůstává k ověření. |
| 26–27 | Ponechat detekci dopadu a vakua v jejich funkcích. Přenášet airTics ve snapshotu. Přechod mezi vakuem a atmosférou nebyl ověřen. |
| 28–30 | Zachovat úhly pohledu. PDA otevřít pro lokálního hráče přes impulse 19, nenechat vzdálený příznak přepsat lokální okno. Samostatně ověřit účet PDA u druhého hráče. |
| 31–34 | Zachovat tep a vzduch. Pro spectate použít existující EVENT_SPECTATE. Impulsy posílat spolehlivě, příznak sekvence neposílat druhou cestou. Impulse 21 nezavádět jako další klávesu. |
| 35–37 | Nezaměnit smrt a ClearPowerUps za pohyb. Ponechat CONTENTS_BODY, hledání volného spawnu a normální kolize. Průchod spoluhráčem g_unblockPlayers nezapínat. |
| 38–40 | Zachovat FOV a vykreslování. Ukazatel jména zaměřeného spojence, nečinnost a dynamická obtížnost jsou samostatné funkce. Nepřenášet změny ochrany ze SP na všechny hráče. |
| 41–45 | Zachovat kameru a feedback Reprisalu. Nulové zdroje řeší DamageWithOrigin, včetně výpočtu štítu a zbroje. Nepřidávat druhý výpočet škody. |
| 46–50 | Friendly fire odmítat před odrazem, zbrojí i impulsem v DamageWithOrigin. Neomezovat vlastní zásah, AI a prostředí. Zachovat spouštění Soul Cube, kredity a serverovou signaturu Damage. |
| 51–55 | Zachovat offhand Soul Cube. Nevracet klientské přičítání škody, druhé násobení obtížnosti nebo dvojí ragdoll. Ověřit pravidla statistik za zabití. |
| 56–60 | Ponechat eventy teleportu a aktuální predikci, nesměšovat bobbing, animace, interpolaci a zápis snapshotu. Ruční teleport při vypnutém pohybu klienta vyžaduje další ověření. |
| 61–66 | Zachovat současné dvojice ServerReceiveEvent a ClientReceiveEvent. Vliv, ikony, otevření PDA a teleport mají samostatné cesty. Nezapínat příjem libovolné klientské fyziky. |
| 67–71 | Použít stávající ClientPredictionThink s IsPhysicsFrameClientside a animacemi. Zachovat handoff a pózu štítu. Do snapshotu přidat kryt, stav odložení, čas parry a polohu zdvihu. |
| 72–77 | Zachovat Handling, GloryShieldPose a rychlý hod. Ponechat ClientsideMovementThink bez aktivace v launcheru. Vizuální vyhlazování nelze odvodit ze shody poloh snapshotu. |
| 78–83 | Zachovat kreslení granátu, osvětlení štítu a kop. Rozšíření formátu zapisovat a číst ve stejném pořadí pouze v coop větvi, včetně vlastnictví druhé zbraně a vylepšení. Ověřit změnu ideální zbraně a obnovení po smrti. |
| 84 | Zachovat klouby ruky. Použít EVENT_IMPULSE pro akce, ponechat klientské poškození a pohyb vypnuté. |
| 85 | Zachovat animaci úchopu. GUI přehrávat podle coop indexu, rozsahu panelu a souřadnic bez spuštění vráceného příkazu u pozorovatele. |
| 86 | Zachovat StartKick, doplnit ochranu ShowTip pro chybějící HUD na serveru. |
| 87 | Ponechat již přenesené CS_Give, CS_GiveItem, CS_GivePDA, CS_GiveEmail a CS_GiveSecurity. Samotné metody nedokládají kompletní přenos inventáře. |
