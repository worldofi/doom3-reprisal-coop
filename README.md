# Doom 3 Reprisal COOP

Two players together in the [Doom 3 Reprisal](https://www.moddb.com/mods/doom-3-reprisal) 2.1 campaign. Based on the Reprisal engine (dhewm3) and the network code of [LibreCoop](https://github.com/Stradex/librecoop). Windows x64, version **0.6.1-dev**, experimental.

*Česky: neoficiální COOP pro dva hráče. Český návod je v [package/README-CS.md](package/README-CS.md).*

## Install
1. Get your own DOOM 3 from 2004 (not the BFG Edition) and `Doom3Reprisal-2.1.0-Windows-x64.zip` from the Reprisal authors. Hellraiser (`hellraiser_addon_v1.rar`) is optional.
2. Run `Doom3ReprisalCoop-0.6.1-dev-Setup.exe`. It prepares a private copy of the data, about 3.5 GB. The original game is only read.
3. Both players need the same version. Play only on a home network or a private VPN.

Controls, saves and problems: [package/README.md](package/README.md).

Changes in each version: [CHANGELOG.md](CHANGELOG.md).

## Not verified
Tests ran with two players on one computer. The whole campaign and play on two computers are not verified. Details (Czech): [docs/STATUS.md](docs/STATUS.md).

## Source code
The repository has two branches with separate histories:

| Branch | Content |
|---|---|
| `main` | launcher, data preparation, installer, packaging, documentation |
| `engine` | modified Reprisal engine and game code |

The scripts expect the engine in `sources/reprisal-kit` and the libraries in `sources/dhewm3-libs`:

```powershell
git clone -b engine <address of this repository> sources/reprisal-kit
git clone https://github.com/dhewm/dhewm3-libs sources/dhewm3-libs
./tools/Build.ps1 -BuildDirectory build/fps75   # Visual Studio 2022 C++, CMake
./tools/Publish-Local03.ps1                     # clean ZIP in dist
./tools/Build-Installer.ps1                     # installer, needs Inno Setup 7
```

Commit hashes in `SOURCES.json` for this project refer to the private development copy; the `engine` branch holds the same files. Upstream revisions and checksums are there too, the changes against the original kit in `patches/reprisal-coop-03.patch`. The `tools/*.cjs` scripts and older tests document the development and are not needed to build.

## Licence
GNU GPL version 3 with the additional id Software terms, see [COPYING.txt](COPYING.txt). Third-party authors and licences: [package/NOTICE.md](package/NOTICE.md). Game data, music, Reprisal data and Hellraiser are not here and must not be uploaded here.

Unofficial fan project, not affiliated with id Software, Bethesda or the Reprisal and LibreCoop authors.
