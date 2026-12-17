# Notices

NFS5 VR is free software under the GNU General Public License, version 3 (see [LICENSE](LICENSE)). It comes without any
warranty.

This project is not endorsed by or affiliated with EA, Porsche or their licensors. "Need for Speed" and "Porsche" are
named only to say which game the program is for; all trademarks belong to their owners.

## What it is based on

**NFS5 Enhanced by iArtorias** (<https://github.com/iArtorias/nfs5_enhanced>, GPL-3.0). These parts are modified versions
of its code, as it was in October 2026:

| Here | There | Changed since 2026-10-21 |
|---|---|---|
| `backend/driver` | `drivers/dx11` (the Direct3D 11 render driver) | drawing into both eyes, mirrors, reflections, dials, hands, fog, render thread, and more |
| `desktop_hud` | its HUD scaling (which places in the game to change, and how) | new code for another version of the game, mouse cursor of the race menus |

**OpenXR headers** (`backend/sdk/include/openxr`), Copyright 2017-2026 The Khronos Group Inc., Apache-2.0 OR MIT, unchanged.
Licence text: [licenses/OpenXR-MIT.txt](licenses/OpenXR-MIT.txt).

## What is not in here

No file of the game, and no car, track, texture, sound, picture or program code taken from it. The tables the code needs
about the cars are read on the builder's own computer from the builder's own copy of the game (`tools/prepare_game.py`).
They, and the programs built with them, are not to be published; `.gitignore` keeps them out.

The sources name addresses in the game's program and compare a few bytes there, to make sure they only ever touch the
version they were written for, and some tests check a few single measured values.
