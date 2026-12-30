# Parita Reprisal COOP

Výchozí stav je Reprisal 2.0 a COOP 0.5.1-dev. Na větvi 0.6 je sloučen zdrojový kód Reprisalu 2.1.0. Úplná funkční parita zatím nebyla ověřena.

| Oblast | Stav | Ověření nebo omezení |
|---|---|---|
| Připojení dvou klientů | Funkční v cílených testech | Krátké testy dedikovaného serveru a dvou klientů. |
| 60Hz simulace a nezávislé vykreslování | Funkční v cílených testech | Předchozí testy naměřily 60 a 75 FPS klientů. |
| Mapy | Funkční načtení | 37 z 37 map se načte, uloží a obnoví na serveru bez hráčů. Průchod kampaní nebyl testován. |
| Security Checkpoint | Částečně ověřeno | Odklad zamčení při průchodu dvou hráčů byl testován v připravené scéně. Ostatní brány a celá kampaň zůstávají neověřené. |
| Sběr výbavy, svítilna a PDA | Funkční v cílených testech | Individuální sběr, odezva HUD, paprsky obou svítilen, záznamy, e-maily, úkoly. |
| PDA média a panely | Funkční v cílených testech | Video se přehraje. Skříňky, výtah, bezpečnostní panel a přechodová komora reagují na skutečné kliknutí. Zvuk nebyl poslechnut. |
| Zbraně, alternativní režimy, dual wielding, štít a parry | Částečně ověřeno | Držení deseti zbraní zkontrolováno ze strany spoluhráče. Všechny alternativní režimy ne. |
| Glory Kills, boj zblízka, moduly a upgrady | Částečně ověřeno | Naváděné rakety, dávka raket, paprsek BFG, Gauss, granátomet reaperu, sekera, náraz štítem, cívka štítu, moduly kulometu, brokovnice, SMG, plazmy, BFG, pily a přísavný granát odzkoušeny po síti na jednom PC. Hák vyžaduje dvouhlavňovou brokovnici z datadisku, ta v balíčku není. |
| Gore a trvalé ragdolly | Částečně ověřeno | Ověřen vznik ragdollu na obou klientech. Přetrvávají hlášení o levitujících předmětech. |
| Animace NPC a viewmodelu | Částečně funkční | Vzorkování při 60 a 75 FPS bylo měřeno. Třes hlav a vizuální regrese vyžadují ruční kontrolu. |
| Bossové, hordy, skriptované souboje | Neověřené v celé kampani | Zachovány stávající implementace. |
| Dynamická hudba a HD data | Částečně ověřeno | Místní HD balíky se načítaly. Úplná synchronizace hudebních stavů není ověřená. |
| Přechodové pozice kampaně | Částečně ověřeno | Existující formát 0.5.x zůstává zachován. Předchozí test načetl dva záznamy a doložil obnovu jednoho profilu. |
| Ruční uložení uvnitř mapy | Funkční v cílených testech | F5/F9, Esc a launcher. Obnova dvou hráčů, světa, panelů a úkolů. |
| Novinky Reprisalu 2.1 | Částečně ověřené | Klient a server jsou sestavené a proběhlo připojení dvou klientů. Jednotlivé nové mechaniky čekají na ověření. |
| Hellraiser 1.0 | Volitelný, funkční v cílených testech | Portovaná část, viz docs/HELLRAISER_COMPAT.md. |
