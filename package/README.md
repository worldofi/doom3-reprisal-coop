# Doom 3 Reprisal COOP 0.6.0-dev

Two-player co-op for the Doom 3 Reprisal 2.1 campaign, Windows x64. Experimental: tested with two clients on one PC, not yet through the whole campaign or on two PCs. Czech manual: `README-CS.md`.

## Install
You need your own DOOM 3 (2004, version 1.3.1, not the BFG Edition), `Doom3Reprisal-2.1.0-Windows-x64.zip` and about 4 GB of free space. Both players need the same version (protocol 1.1059).

- **Installer:** run `Doom3ReprisalCoop-0.6.0-dev-Setup.exe` and choose your files.
- **ZIP:** unpack it into a new folder, run `Setup.cmd` and enter the two paths.

The original game is only read. The private copy is made in `.local/game`.

## Play
1. Run **Reprisal.exe**.
2. The host picks their own LAN or VPN address, a map and **HOST GAME**.
3. The other player enters the host's address and clicks **JOIN GAME**.

Play only on a trusted LAN or private VPN. The game uses UDP 27676, do not open it to the internet. `Host.cmd` and `Join.cmd` do the same from a console and show errors.

## Controls
Look at something usable and a hint shows the key and action.

| Key | Action |
|---|---|
| U | Use, pick up, sit, salute |
| Right mouse, item in hand | Eat, drink or throw it |
| Right mouse, weapon in hand | Second mode of the installed module; raise the shield |
| E | Draw or stow the shield |
| Shift + W + right mouse | Shield charge |
| Q | Kick |
| G / V | Grenade / second weapon |
| F / L | Flashlight / weapon light |
| X | Finisher (Hellraiser) |
| Z or wheel | Zoom |
| R / Tab | Reload / PDA |
| F5 / F9 | Save / load (host) |

The shield is on the workbench in the Mars City armory (`mars_city1` and `mars_city2`). Each player takes their own.

## Saves
F5 saves the whole world and both players, F9 loads it. Named saves are in the Esc menu. The launcher can start from any save, or continue from the last map transition. Saves are in `.local/profiles/host`. To move them to a new version, copy `.local/profiles` before the first start. Both players do this on their own PC.

## Hellraiser (optional)
Both players run `Hellraiser.cmd` with their own `hellraiser_addon_v1.rar` and tick **Hellraiser** in the launcher. A save works only with the setting it was made with.

## Problems
Logs and crash dumps are in `.local/profiles`. Dumps may contain private data, do not publish them. Never share `.local`, it contains your game data.

## Licence
GNU GPL version 3 with the additional id Software terms (`COPYING.txt`). Source code: `source.zip`. Third-party parts: `NOTICE.md`.
