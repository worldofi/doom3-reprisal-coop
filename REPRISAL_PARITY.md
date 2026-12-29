# Parita Reprisal COOP

Výchozí stav je Reprisal 2.0 a COOP 0.5.1-dev. Na větvi 0.6 je sloučen zdrojový kód Reprisalu 2.1.0. Úplná funkční parita zatím nebyla ověřena.

| Oblast | Stav | Ověření nebo omezení |
|---|---|---|
| Připojení dvou klientů | Funkční v cílených testech | Krátké testy dedikovaného serveru a dvou klientů. |
| 60Hz simulace a nezávislé vykreslování | Funkční v cílených testech | Předchozí testy naměřily 60 a 75 FPS klientů. |
| Výběr map ve vývojovém launcheru | Funkční katalog | Místní data 0.5.1 poskytla 27 map kampaně v pořadí daném deklaracemi, 5 speciálních a 5 multiplayerových. Přímý průchod všemi mapami nebyl testován. |
| Security Checkpoint | Částečně ověřeno | Odklad zamčení při průchodu dvou hráčů byl testován v připravené scéně. Ostatní brány a celá kampaň zůstávají neověřené. |
| Sběr výbavy, svítilna a PDA | Částečně ověřeno | Ověřen TAB a individuální sběr v dílčích testech. Vizuální paprsek obou svítilen a obnova celé výbavy vyžadují další test. |
| PDA média, Download a klávesnice | Neověřené v 0.5.1 | Test připojení dvou klientů neprokázal dokončení uvedených interakcí. |
| Zbraně, alternativní režimy, dual wielding, štít a parry | Částečně funkční | Kód a dosavadní síťové úpravy jsou zachovány. Hráč nahlásil chyby držení modelů a hasáků. |
| Glory Kills, boj zblízka, moduly a upgrady | Částečně ověřeno | Dílčí testy z předchozích verzí nepokrývají všechny kombinace a fáze kampaně. |
| Gore a trvalé ragdolly | Částečně ověřeno | Ověřen vznik ragdollu na obou klientech. Přetrvávají hlášení o levitujících předmětech. |
| Animace NPC a viewmodelu | Částečně funkční | Vzorkování při 60 a 75 FPS bylo měřeno. Třes hlav a vizuální regrese vyžadují ruční kontrolu. |
| Bossové, hordy, skriptované souboje | Neověřené v celé kampani | Zachovány stávající implementace. |
| Dynamická hudba a HD data | Částečně ověřeno | Místní HD balíky se načítaly. Úplná synchronizace hudebních stavů není ověřená. |
| Přechodové pozice kampaně | Částečně ověřeno | Existující formát 0.5.x zůstává zachován. Předchozí test načetl dva záznamy a doložil obnovu jednoho profilu. |
| Ruční uložení uvnitř mapy | Částečně funkční | Vývojový server zapíše archiv světa se dvěma hráči a rotující zálohu. Obnova a herní menu čekají na dokončení. |
| Novinky Reprisalu 2.1 | Částečně ověřené | Klient a server jsou sestavené a proběhlo připojení dvou klientů. Jednotlivé nové mechaniky čekají na ověření. |
| Hellraiser 1.0 | Odložené | Místní archiv má kolize se skripty, definicemi a HUD. Viz docs/HELLRAISER_COMPAT.md. |
