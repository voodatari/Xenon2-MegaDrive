# Xenon 2 Megablast for Mega Drive

A port of the Amiga game **Xenon 2 Megablast** (The Bitmap Brothers, 1989) to the Sega Mega Drive. The game's own 68000
code runs on the console's 68000, and everything that used the Amiga's chips is done by a new driver for the Mega Drive:
scroll planes, hardware sprites and DMA on the VDP, the Z80 and the YM2612 for sound. It is not a software frame buffer
turned into tiles.

**Preview version 0.2.** It needs **your own copy of the Amiga disks** and the *Megablast* MP3. This repository contains no
data of the game, and no ready-made ROM exists: the ROM builder makes it on your PC.

**[Download the ROM builder](https://github.com/voodatari/Xenon2-MegaDrive/releases/download/v0.2.0-preview/x2md-builder-0.2-windows.zip)** (Windows, 64-bit, 30 MB) ·
[All releases](https://github.com/voodatari/Xenon2-MegaDrive/releases/latest)

## See it running

Click a picture to get the 40 second video **at 60 fps with sound** (MP4, about 9 MB).

| Level 1 | Level 3 |
|---|---|
| [![Level 1 running on the Mega Drive port](docs/images/gameplay-level1.webp)](https://github.com/voodatari/Xenon2-MegaDrive/releases/download/v0.2.0-preview/gameplay-level1-60fps.mp4) | [![Level 3 running on the Mega Drive port](docs/images/gameplay-level3.webp)](https://github.com/voodatari/Xenon2-MegaDrive/releases/download/v0.2.0-preview/gameplay-level3-60fps.mp4) |
| [Video of level 1](https://github.com/voodatari/Xenon2-MegaDrive/releases/download/v0.2.0-preview/gameplay-level1-60fps.mp4) | [Video of level 3](https://github.com/voodatari/Xenon2-MegaDrive/releases/download/v0.2.0-preview/gameplay-level3-60fps.mp4) |

Recorded in the Genesis Plus GX emulator with immunity on; a script flies the ship.

## The ROM builder

<p align="center"><img src="docs/images/builder.png" alt="The ROM builder: choose your game disks and the Megablast MP3, then press Build ROM"></p>

## Make your ROM

1. Download `x2md-builder-0.2-windows.zip` from the releases of this repository and unzip the whole of it into a folder
   you can write to.
2. Run `x2md-builder.exe` (Windows, 64-bit). No 3D card is needed and nothing has to be installed.
3. Choose your disks (or drop them on the window) and your `01-Megablast.mp3`.
4. Press **Build ROM**. It takes about half a minute. The ROM is `output\Xenon2-MegaDrive.bin`.

What you need:

- **The Amiga PAL original two-disk release** (SPS 0297), for example the usual WHDLoad `Xenon 2.lha`. ADF, LHA, DMS
  or IPF: what matters is the release, not the format.
- **The Megablast MP3** (Bomb the Bass), `01-Megablast.mp3`, the same file that
  [Xenon 2 Megablast: Enhanced Recomp](https://github.com/voodatari/Xenon2-Enhanced-Recomp) uses. It is required and it
  is not included. The builder checks that it is that recording (the same way the PC port does) and lines it
  up if it is shifted; the start and loop points are built in.

The ROM contains data of the game: it is for you only, do not share it.

## What it does

- **60 pictures a second** on NTSC. The game's logic keeps its own speed (about 16.7 steps a second, as on the Amiga);
  the positions of the sprites and the scroll are interpolated between two steps.
- **The VDP does the drawing**: the far background and the level map on the two scroll planes, ship, enemies and shots as
  hardware sprites, the status panel on the window plane. Graphics are converted when the ROM is built and reach the
  video memory by DMA.
- **The whole game**: the intro of disk 1, title and menus, the five levels with their guardians, the shop and the
  ending, on a 320 x 224 screen with the menus centred again.
- **Megablast** streamed from the cartridge as 8-bit sound at 26.4 kHz, with its loop points.
- **Sound effects** remade with the FM channels of the YM2612 and the noise of the PSG, after the Amiga originals; the
  shopkeeper's voices are played as samples.
- **An Options menu** the original does not have: immunity, infinite money, ship without inertia and a choice of
  starting section (17, from level 1 to the last guardian).

## Frame rate compared with the official Mega Drive version

Both games measured in the Genesis Plus GX emulator, frame by frame, at the start of level 1 with the same pad movements
(about 15 seconds each). The official *Xenon 2 Megablast* (Europe) only runs on PAL consoles: on NTSC it shows a warning
and stops.

Real time, start of level 1, official game on the left and this port on the right (the two games are not in step):

![Official Mega Drive version and this port side by side, real time](docs/images/comparison-realtime.webp)

The first second and a half again, four times slower:

![The same comparison at a quarter of the speed](docs/images/comparison-slow.webp)

| | Official (PAL) | This port (NTSC) |
|---|---|---|
| Video frames a second | 50 | 60 |
| Ship, enemies and shots move | 16.6 times a second (one frame in 3) | 60 times a second (every frame) |
| Frames that differ from the one before | 33 a second | 58 to 60 a second |
| Level scroll | 16.4 pixels a second | 16.7 pixels a second |
| Level scroll steps | 1 pixel every 3 frames, even | 1 pixel every 3 or 4 frames |

When the sprites get a new position, over 12 frames:

    frame      1  2  3  4  5  6  7  8  9 10 11 12
    official   #  .  .  #  .  .  #  .  .  #  .  .
    this port  #  #  #  #  #  #  #  #  #  #  #  #

The level scrolls one whole pixel at each step of the game, so there is nothing to interpolate there, and as 60 does not
divide by 16.6 its cadence is less even than on PAL. This compares a quiet part of level 1: with very many objects on
screen some steps of this port arrive late (see the limits below).

## What the ROM needs

- An **NTSC** console or emulator. PAL has not been tested.
- **8 MB with the Sega (SSF2) mapper**: the emulator or flash cartridge has to support it.
- Tested in the Genesis Plus GX emulator; earlier builds also ran in BlastEm and Picodrive. **Not tested on real
  hardware yet.**

## Known limits

- With many objects on screen (about 120 or more) some steps of the game arrive late.
- Two players take turns, as on the Amiga; this has been checked on the test bench only, not in an emulator.

## Building from source

The tools are expected next to the repository: `../deps` (Zig, SDL3, an embeddable Python) and `../deps-md/sgdk`
(SGDK 2.11, only its compiler). The builder package:

    python -I tools/builder/package.py

The ROM by hand, once the game data has been imported (a folder with `game_0400.bin`, `disc2.bin` and `intro.bin`):

    python -I -c "import zipfile; zipfile.ZipFile('tools/builder/accesses.zip').extractall('out/accesses')"
    python -I md/gen/relocate.py --assets ASSETS --accesos out/accesses --consola --out out/md/console
    python -I md/build_rom.py --assets ASSETS --mp3 01-Megablast.mp3

The ROM is `out/md/x2md.bin`.

## Repository

The documentation and the messages are in English; the comments in the source code are in Spanish.

| Folder | What is in it |
|---|---|
| `md/port/` | The Mega Drive driver: video, scenes, menus, shop, intro, music and effects |
| `md/gen/` | What is generated when the ROM is built: relocated code, graphics, effects |
| `md/STATUS.md`, `md/SMOOTHNESS-PLAN.md` | State of the port and the plan and measurements on speed |
| `tools/builder/` | The ROM builder window and its packaging |
| `tools/import/`, `tools/recomp/` | Disk importer and 68000 translator from Enhanced Recomp |
| `tools/bench68k/`, `measurements/` | Test bench and measurement scripts |
| `knowledge/` | Notes on the original game |

`tools/builder/accesses.zip` records which addresses of the game were read, written or run in the test games.
It holds no bytes of the game.

## Credit

This project comes from [Xenon 2 Megablast: Enhanced Recomp](https://github.com/voodatari/Xenon2-Enhanced-Recomp),
which starts from [xenon2-recomp](https://github.com/RetroRejuvenation/xenon2-recomp) by RetroRejuvenation and its
contributors: the importer of the disk formats, the way the game's code is located and the research notes are theirs
and are used here under the same licence. The builder's window uses the drawing code of Enhanced Recomp and the Noto
Sans fonts (SIL Open Font License).

## Legal

No game files are in this repository or its releases: no disks, code, graphics or music of Xenon 2 Megablast, and no
ROM. The builder works only from disk images you own. The pictures and videos show the game running, with its graphics
and with *Megablast*; those belong to their owners. Xenon 2 Megablast belongs to its authors and publishers; this
project is not affiliated with them.

Free software under the **GNU General Public License, version 3 or later** ([`LICENSE`](LICENSE)). Third-party
components keep their own licences.
