# Notices for Doom 3 Reprisal COOP

Unofficial fan project. Not affiliated with or endorsed by id Software, Bethesda, ZeniMax, the Doom 3 Reprisal team or the LibreCoop authors. DOOM is a trademark of its owner; the name only says which game this works with.

## Licence of this project
GNU General Public License version 3 with the additional id Software terms, see `COPYING.txt`. No warranty. The complete corresponding engine source is in `source.zip` next to the program (branch `engine` of the project repository).

## This is a modified version
The engine is not the original DOOM 3, dhewm3, LibreCoop or Doom 3 Reprisal program. It was changed for two-player cooperative play between 27 and 30 December 2026. Problems with it belong to this project, not to the authors below.

| Part | Authors | Licence |
|---|---|---|
| DOOM 3 GPL source code | id Software LLC, a ZeniMax Media company | GPLv3 + additional terms |
| dhewm3 | dhewm3 contributors | GPLv3 + additional terms |
| Doom 3 Reprisal 2.1.0 engine source | the Doom 3 Reprisal team | GPLv3 + additional terms, as stated in its Modding Kit |
| LibreCoop, including OpenCoop events | Stradex, Nicemice and contributors | GPLv3 + additional terms, as stated in its repository |
| `coop-assets/def`, `coop-assets/script` | LibreCoop, unmodified | published in the LibreCoop repository, see the note below |
| OpenAL Soft 1.23.1 (`OpenAL32.dll`) | OpenAL Soft contributors | LGPL 2 or later; source archive in `licenses` |
| SDL 2.32.6 (`SDL2.dll`) | Sam Lantinga and contributors | zlib |
| libcurl 8.9.1 (`libcurl-4.dll`) with LibreSSL, zlib and others | see `licenses/libcurl-components.txt` | curl licence and the listed ones |
| miniaudio, Dear ImGui, stb, miniz, minizip | see `licenses` | permissive |

Exact revisions and checksums are in `SOURCES.json`.

Note: a few LibreCoop definition files (`coop-maps.def`, `coop.def`) follow the format and values of the original game's definitions. id Software's GPL release covers the source code, not the game data.

## Not included, and not to be redistributed
- DOOM 3 game data. Every player needs their own copy of DOOM 3 (2004).
- Doom 3 Reprisal data (`reprisal.pk4`), its importer, music and sounds. Some of its sounds are under non-commercial licences. Download the original archive from its authors.
- The Reprisal Hellraiser addon. It states no licence; use your own archive.
- Everything setup creates in `.local`. It is made from the files above and is for the player's private use only.

Setup copies the Microsoft Visual C++ runtime files from the player's own Reprisal archive.
