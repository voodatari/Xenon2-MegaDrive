# Phase 0: feasibility (first report, 2026-12-23)

Measurements made with the data extracted from the user's copy (`../build/recompdata/assets`) and with the 12 recorded
games of the PC port. No game data leaves `measurements/output/` or the temporary folder.

## 1. RAM: it fits (this was the number one risk)

**How:** a test copy of the PC port (in the temporary folder, without touching its repository) with a hook at the only
point every CPU write goes through (`Machine::write8/16`, variable `X2_WRITEMAP`). Each byte of the map says in which
level (`$E04`) that address was written. The picture hashes of `level1_play` come out identical to the recorded ones: the
hook does not change the game. Script: `measurements/f0_ram.py`.

| Game | Bytes written (without screens) |
|---|---|
| One player, any level 1-5 | 28.5-33.8 KB |
| Two players / 2P menu | 44-45 KB |

Where it comes from:

| Block | Size | What it is |
|---|---|---|
| `$7D120-$7FFFF` (or `$7CFB8` in level 2) | 12,000-12,360 B | **Tile map in use.** `level_start` copies it to the top of RAM because the game modifies it. 300 rows × 20 columns × 2 B. |
| `$3BCAC-$3EB8B` | 12,000 B | Backup copy of the map: `$6F94` makes it when the level starts and `$6E70-$6EBE` swaps it with the map in use when two players change turns (together with `$A76`, 808 B, and `$A08`, 98 B, which go to `$3ECF4`/`$3F01C`). |
| `$3F2xx-$41xxx` | 1-10 KB | Object records (varies with the game). |
| `$404-$DB5` | 2.5 KB | Game variables. |
| `$42D5C-$430FB` | 0.9 KB | Star table (`$42FDC`) and neighbours. |
| sound engine | 0.6 KB | Player state (to be replaced). |
| `$44000-$54DFF` | 64 KB | Screens and track buffer: **they do not exist on the Mega Drive** (the VDP draws). |
| `$8-$3FF` | 1 KB | Amiga vectors: not needed (the ROM has its own). |

Conclusion: about 30 KB with one player and about 45 KB in the worst two-player case, against the console's 64 KB.
There is room left for the sprite table, the interpolation snapshots (~2 KB) and the stack. With one player the backup
copy of the map (12 KB) could be left unallocated.

**Accesses with a fixed address** (`measurements/f0_accesses.py`, same code discovery as the recompiler): the resident code is
32 KB (8,336 instructions) and each level module 4.6-7.2 KB. They write with an absolute address to about 286 addresses
of Amiga memory: almost all in `$400-$E08`, about 40 loose ones among the code (`$1FEE`, `$208C`, `$700E`, `$8F94`...)
and few in the modules. There is no self-modifying code (`ghidra-code-map.md` already said so).

## 2. Test bench and skeleton: they work

- Tools (outside the repository, in `../deps-md/`): **SGDK 2.11** (only its gcc 13.2 for the 68000 and gdb; not its
  library) and **BlastEm 1.0.0**. BlastEm's text debugger does not read commands through a pipe on Windows, but its `-D`
  mode opens a gdb port (1234) and SGDK's gdb is driven by script: `md/bench.py`.
- Skeleton (`md/`): own boot code, VDP in H40 (V30 on PAL), 24 VDP sprites and plane B with hardware vertical scroll.
  The test "logic" runs like the game's (one step every 60 ms, whole pixels) and the vblank places sprites and scroll
  between the previous and the current step (one frame of delay, triple buffer of snapshots). Measured in BlastEm:

| Region | Frames | Logic steps | Held frames | Object at 9 px/step |
|---|---|---|---|---|
| NTSC 60 Hz | 299 | 84 (83 expected) | 0 | new position in 295 of 299 frames (≈2.5 px per frame) |
| PAL 50 Hz | 299 | 100 (one every 3) | 0 | 3 px per frame, 297 of 299 |

## 3. Graphics: they fit with a tile cache in level 4

**How:** `measurements/f0_graphics.py` with a RAM dump at the last frame of each game (when it is already in its level) and
the per-step draw log of the test copy (`X2_STEP_LOG`, with the active level marked). Tile format (`$18B6`): the number
in the map is an offset/2 inside `[$54E08]`; positive = opaque 16x16 tile in 4 planes (128 B), negative = tile with mask
(each row: mask + 4 planes, 160 B). The far layer is a **fixed** 320x192 image in 2 planes at `[$54E00]` of the module
that repeats in a loop (`$436` = first row), not a ring that gets refilled.

Distinct 8x8 cells (with H/V flip, as the VDP allows; empty ones not counted):

| Level | 16x16 map tiles | Foreground cells | Cells with opaque colour 0 | Far layer cells | Total |
|---|---|---|---|---|---|
| 1 | 184 | 662 | 91 | 671 | 1333 |
| 2 | 212 | 654 | 122 | 731 | 1385 |
| 3 | 182 | 572 | 76 | 531 | 1103 |
| 4 | 351 | 1028 | 222 | 639 | **1667** |
| 5 | 161 | 574 | 35 | 580 | 1154 |

VRAM leaves ~1,700 cells for patterns (64 KB minus planes and tables). Everything fits except level 4 together with the
sprites. A solution without software drawing: the foreground moves down 1 line per step and there are ~13 tile rows on
screen, so a **tile cache** loaded by DMA in the vblank as each new row enters is enough (≤ 2.5 KB every 16 steps).

Objects drawn as bobs (`$128E/$1368/$1438`), turned into VDP sprites (32x32 each at most):

| Level | Sprites per frame (median / p99 / max) | Per line (max) | Sprite px per line (max) | Steps over some limit |
|---|---|---|---|---|
| 1 | 17 / 24 / 24 | 5 | 96 | 0 |
| 2 | 15 / 30 / 33 | 13 | 368 | 8 steps > 320 px per line (objects 320-336 px wide and 1-16 high) |
| 3 | 20 / 41 / 43 | 17 | 304 | 0 |
| 4 | 15 / 40 / 43 | 11 | 336 | 1 step > 320 px |
| 5 | 2 / 21 / 23 | 9 | 272 | 0 |

VDP limits in H40: 80 sprites per frame, 20 per line, 320 px per line. The **level 1 guardian** (96x128 and 96x144) is
made with the tile routine and always on the 16 px grid in x (0 blits off it): it goes to plane A as tiles, not as
sprites. The `boss1` game shows up to 134 sprites (≈100 enemies of 16x16, update `$96B6`), but that game pushes the
scroll forward in jumps with pokes (`-$40` every 25 frames) and piles up whole waves: it is not normal play. Guardians
2-5 and the waves have to be measured with games without pokes.

Still to be designed:
- **Opaque colour 0** in masked tiles (35-222 cells per level): needs a separate palette entry (another palette line with
  that colour in an index the cell does not use).
- **Stars**: on the Amiga they are painted where all 4 planes are 0, also over the black of opaque tiles. With
  low-priority sprites behind the planes they show where both planes are transparent; the black of opaque tiles would
  hide them unless treated separately.
- Objects 320-336 px wide in level 2: find out what they are (beams?); perhaps better on plane A.

## 4. Pending

- **Colours and fades per level** (mid-screen palette changes).
- **Reassembly (started).** `md/gen/reassemble.py` turns the resident image and the 6 modules into GNU as source with
  the exact bytes of each instruction and each address field as a symbol (`A_xxxxxx` for abs.w/abs.l, `P_xxxxxx` for
  long immediates that could be pointers), defined in `map_<module>.inc`. With the identity map, **all 7 images come out
  identical byte for byte**. Fields: resident 1,060 abs.w, 827 abs.l, 332 immediates; each module 165-249 abs.w, 63-214
  abs.l, 28-107 immediates; 16-133 PC-relative accesses per image.
  Map plan (without changing the size of any instruction):
  - the resident code stays at `$400` of the ROM (its code addresses do not change);
  - the low variables (`$404-$E0B` and the loose ones below `$8000`) go, packed in blocks, to `$FF8000-$FF8FFF`: with
    abs.w (`$8xxx.w`) they reach it without making the instruction longer;
  - what is accessed with abs.l (objects and tables `$3BCAC-$435FC`, map in use, sound) goes to the rest of RAM;
  - PC-relative reads of variables become abs.w (same size);
  - each module goes to its place in ROM; the resident's references to the header (`$54E04`, `$54E08`, `jsr $54E24`...)
    go to a copy of the header in RAM with `jmp` jumps to the active module.
- **Pointers in the module data.** This is what is missing to relocate them: counting every even position there are
  1,049-1,746 "longs" per module that fall inside the module, almost all false (graphics and maps). It has to be measured
  at run time: mark which data longwords the game reads and then uses as an address (with the 68000 interpreter of the
  test copy), and check the result by running the relocated game against the original.
