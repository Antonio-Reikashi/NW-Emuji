# NW-Emuji

> [!WARNING]
> **Legal notice — please read before using this software.**
>
> - NW-Emuji contains **no games, BIOS or firmware**, and does not help you obtain them. Use only copies of games you
>   own, made in line with the law of your country.
> - The code written for NW-Emuji contains **no console keys and no decryption code**. PS Vita, Nintendo 3DS, Wii, Wii U,
>   Nintendo Switch and Xbox 360 games must be **unencrypted copies**: the app does not decrypt them.
> - NW-Emuji is **not affiliated with, endorsed or sponsored by** Sony, Nintendo, Microsoft, Sega or any other console
>   maker. Console and game names are trademarks of their owners and are used only to describe compatibility.
> - The software is provided **"as is", without any warranty**, as stated in the GNU General Public License. Compatibility
>   and speed vary from game to game.
>
> **Rights holders:** if you believe something in this repository or in the app infringes your rights, please write to
> **legal@nihongowayfinder.com**. We review every request promptly and remove infringing material.

**NW-Emuji** is a game player for iPhone, iPad and Apple silicon Macs, with a Windows version on the way. It runs games
from many consoles, from the classic ones to PlayStation, Nintendo and Xbox systems, and has an in-game Japanese study
companion. This repository holds the source of the iPhone, iPad and Mac app. Its emulation cores
are based on the open-source emulators listed below and modified for NW-Emuji.

Copyright (C) 2026 Antonio Ciccarelli (Nihon-go Wayfinder) (the app and the NW-Emuji components below; the engine cores
and the other third-party components belong to their authors)

## What it is

- Many consoles in one app. Each runs on a core based on an existing open-source emulator, modified by
  Antonio Ciccarelli (Nihon-go Wayfinder) for NW-Emuji.
- Written for NW-Emuji by Antonio Ciccarelli (Nihon-go Wayfinder):
  - the app itself: library, per-console settings, touch controls and controller layouts, saves and save states,
    fast forward, turbo buttons, diagnostics;
  - **Emuji BIOS**, an original PlayStation 2 BIOS replacement, so PS2 games can start without a console BIOS;
  - **Firmware Emuji**, replacement PS Vita system modules, so PS Vita games can start without console firmware
    (its font code keeps portions of PPSSPP);
  - **Emuji-Upscale** and **Emuji-FrameGen**, the picture enlargement and in-between frame features shared by the
    engines;
  - the **Amstrad CPC** and **ZX Spectrum** engines;
  - the changes to the engine cores, listed in `MODIFICATIONS.txt`.
- An in-game study companion: pause, tap the compass, and the Japanese text on screen is recognised on the
  device and explained by Nihon-go Wayfinder.

You can load your own games or use the included original demos.

## Engine cores

Each core is based on the project named below, modified by Antonio Ciccarelli (Nihon-go Wayfinder) for NW-Emuji.

| Console | Core | Based on | Upstream authors | Licence |
|---|---|---|---|---|
| PlayStation 2 | PS2Emuji-Core | ARMSX2, derived from PCSX2 | ARMSX2 contributors; PCSX2 Dev Team | GPL-3.0-or-later |
| PlayStation Portable | PSPEmuji-Core | PPSSPP | PPSSPP Project | GPL-2.0-or-later |
| PlayStation Vita | PSVEmuji-Core | Vita3K | Vita3K team | GPL-2.0-or-later |
| Nintendo 3DS | 3DSEmuji-Core | Azahar, from the Citra lineage | Citra Emulator Project; Azahar Emulator Project | GPL-3.0-or-later |
| Nintendo GameCube, Wii | GCWiiEmuji-Core | Dolphin | Dolphin Emulator Project | GPL-2.0-or-later |
| Nintendo Switch | NXEmuji-Core | Eden | Eden Emulator Project and contributors | GPL-3.0-or-later |
| Wii U | WiiUEmuji-Core | Cemu | Cemu Project | MPL-2.0 |
| Xbox 360 | X360Emuji-Core | Xenia Edge, from Xenia | Xenia project (Ben Vanik and contributors); Xenia Edge contributors | BSD-3-Clause |
| Xbox | XboxEmuji-Core | hakuX-lr | hakuX-lr contributors; hakuX and xemu authors (espes, Jannik Vogel, Matt Borgerson and contributors) | GPL-3.0-or-later |
| Game Boy, Game Boy Color | RetroEmuji-Core | SameBoy | Lior Halphon | MIT |
| Game Boy Advance, Nintendo DS | RetroEmuji-Core | SkyEmu | Skyler Saleh | MIT |
| SNES, NES, Nintendo 64, Master System, Game Gear, Mega Drive, PC Engine, SuperGrafx, WonderSwan, MSX, Atari 2600, SG-1000, PlayStation | RetroEmuji-Core | ares | ares team, Near et al. | ISC |
| Commodore 64 | C64Emuji-Core | VICE | VICE team | GPL-2.0-or-later |
| Amiga | AmigaEmuji-Core | vAmiga | Dirk W. Hoffmann | MPL-2.0, Moira MIT |

System software included with the retro cores, none of it written by us:

| For | Component | Authors | Licence |
|---|---|---|---|
| PlayStation | OpenBIOS | PCSX-Redux authors | MIT |
| MSX, MSX2 | C-BIOS | C-BIOS authors (BouKiCHi, Reikan, Maarten ter Huurne and others) | BSD-2-Clause |
| SNES | romdev SPC700 IPL | Luis Montes | MIT |
| Game Boy, Game Boy Color | SameBoy boot ROMs | Lior Halphon | MIT |
| Game Boy Advance | Cult-of-GBA replacement BIOS | DenSinH and fleroviux | MIT |
| Nintendo DS | freebios replacement BIOS | Gilead Kutnick | BSD-2-Clause |

These projects belong to their authors and keep their licences. Every third-party component the app ships is
listed, with its complete licence text, in `OpenPS2/Resources/Licenses/` (also shown in the app under
*Information and licences*). `MODIFICATIONS.txt` lists the third-party files changed for NW-Emuji.

## Changes

`CHANGELOG.md` lists what each version brought.

## Sideload edition

The sideload IPA is the same app built with `OpenPS2/Tools/build.py device --decrypted-only on --sideload-jit on`. It can
use JIT when the user turns it on with a debugging tool, and has an optional Ko-fi link in place of the in-app
contributions.

| Uses JIT when it is on | Always uses interpreters |
|---|---|
| PlayStation 2, PSP, PS Vita, Nintendo 3DS, GameCube, Wii, Wii U, Nintendo Switch, Xbox 360 | Xbox, the classic consoles, the home computers |

The App Store edition never uses JIT.

## Licence

NW-Emuji is free software under the **GNU General Public License, version 3 or (at your option) any later
version** (`COPYING`), with the additional terms of section 7 in `ADDITIONAL-TERMS.txt` for the material written
by Antonio Ciccarelli (Nihon-go Wayfinder). Third-party components keep their own copyright notices and licences.

The names NW-Emuji, Emuji, Emuji BIOS and Nihon-go Wayfinder, and the related logos, are not licensed under the
GPL. A modified version must use its own name and must not be presented as the original NW-Emuji.

## Not included

The following are not part of this repository and not covered by the GPL. The app builds and works without them.

- The boot intro emblem, jingle and lettering.
- The Nihon-go Wayfinder boot shell, artwork and jingle added to the OpenBIOS image in the official app (the OpenBIOS
  itself is the MIT-licensed one of PCSX-Redux); PlayStation discs boot with the included `openbios-unbranded.bin`
  instead.
- The home computer system files of the official app (MEGA65 Open ROMs, AROS and the ZX Spectrum ROMs that Amstrad allows
  to redistribute): `Licenses/components.json` and its texts name their sources and terms.
- The lounge music (original recordings, all rights reserved).
- The optional donations module of the official app.
- Nihon-go Wayfinder online services, study data and accounts.
- Commercial games, original console BIOS and firmware.

## Links

- Nihon-go Wayfinder: https://www.nihongowayfinder.com
