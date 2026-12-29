# Hellraiser 1.0 a Reprisal 2.1 COOP

Prověřen místní archiv hellraiser_addon_v1.rar se SHA-256 F306374E345AE2BFF77E7BBAB0A2A72EAEBCBC5F9DA0BC3132C61FFF106844B9. Oficiální stránka uvádí původní cíl Reprisal 1.5 a proprietární licenci. README vyžaduje Reprisal s HD a reanimovanými modely. Pro Doomstick uvádí místní data BFG Edition.

PK4 obsahuje 185 položek. Porovnání s místními balíky Reprisalu 2.1 našlo 34 shodných cest. Samostatnou kolizi představuje script/doom_main.script, který dodává také COOP jako volný soubor s vlastními deklaracemi síťových událostí.

| Oblast | Riziko při přímém zapnutí |
|---|---|
| Hlavní a příběhové skripty | Addon dodává vlastní doom_main.script, ai_player.script a skripty Mars City a podzemí. Plošné překrytí může ztratit síťové deklarace, nové skriptové události a opravy postupových triggerů. |
| Glory Kills | Vlastní poškození, projektily a změny AI. Pravidla pro zahájení, dokončení a poškození potřebují přenést na autoritativní COOP cestu a ověřit ve dvou. |
| Zbraně | Addon předefinuje chaingun, motorovou pilu, pěsti, raketomet a dvouhlavňovou brokovnici. Shodné skripty zahrnují kadenci zbraní, brokovnici a chaingun. Rozdělení nábojů a střelba jednotlivých hlavní patří do serverového vyhodnocení. |
| HUD a krev | Překrývá hlavní menu, HUD, ovládání a zobrazení druhé ruky. Krev a části HUD lze portovat odděleně jako místní efekty s kontrolou kolizí a bez přenosu po síti. |
| Modely a upgrady | Obsahuje definice helmy, přepsané modely a závislost volitelného Doomsticku. Je třeba ověřit modelové spoje s 2.1 a dostupnost lokálních dat. |

Kompatibilita je odložená do samostatné etapy. PK4 se automaticky nemontuje a nebude přibalen do distribuce. Budoucí opt-in musí použít konkrétní slučovací úpravy a ověřit na serveru stejný soubor herních změn u obou hráčů.
