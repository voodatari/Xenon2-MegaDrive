# State of the Mega Drive ROM (2026-12-30)

## What there is

The ROM boots, loads the levels and can be played from start to end with the original game code (68000) relocated in the
Mega Drive's memory. What touched the Amiga's hardware is done by our own driver (`md/port/`):

- **Background**: far layer on plane B and tile map on plane A, with hardware vertical scroll.
- **Scenery loaded by rows** (`graphics.py`, `mapa_escribir_fila`): the 8×8 cells of map rows that are never seen
  together share a place in VRAM and are uploaded when their row enters: 147-432 places instead of 345-752. What is
  gained goes to the sprite patterns: in the level 4 game 935 were being lost (pieces of the ship were missing) and now 0.
  Rows are compared word by word and only the tiles that change are written.
- **Two players** (`escena_cambia_mapa`): the map of the player who waits is kept as the list of tiles they changed, and
  the rest of those 12,000 bytes is the working area of the scenes. Checked on the bench; not in Genesis Plus GX.
- **Objects** (ship, enemies, shots, guardians): VDP sprites. The patterns are converted when the ROM is built
  (a catalogue per level, with every graphic in the game data) and are uploaded to VRAM by DMA in the vblank when needed.
  The tile blocks of large objects go to plane A.
- **Status panel**: window plane, cell by cell when it changes.
- **Beams and stars**: the body of the player's wide beams (`$64A0`), of the level 5 enemies' vertical beam (`$56A10`)
  and the one-pixel stars (`$233A`, only where the background is black) are recorded as objects, so they are
  interpolated. Compared with the Amiga (games `shop5`, `level5`, `level1_play`): in the frames that fall on a step
  change, same length and same stars. In the bench's Amiga mode there are also dotted lines next to the enemies' beam.
  They are leftovers of old stars that the copy of the screen the CPU reads never erases (the same bench defect as in the
  shop), not from the game.
- **Pace**: one logic step every 3 frames on PAL (16.67 a second, like the Amiga). On NTSC the game receives its VBL in
  5 of every 6 frames, so steps last 3 or 4 frames (16.6 a second).
- **Interpolation**: the position of each sprite and the scroll are interpolated between two steps, so the picture moves
  at 50 or 60 frames a second. The scene is prepared when the game starts waiting and is published at the screen swap,
  just as the Amiga shows it. How long the step lasts (3 or 4 frames on NTSC) is counted when it is shown, with the VBLs
  the game still needs (`imagenes_por_paso`). Before, it was assumed, and on NTSC it was wrong in 1 of every 4 steps (the
  jerks during play). Measured in Genesis Plus GX: 0 errors on NTSC and PAL.
  Since 038132b the fraction of the step comes from time (1/300 s, from the game's VBL counter and the NTSC 6-frame
  cycle), not from the frame number inside the step. So 3-frame and 4-frame steps advance at the same rate: the ship at
  3 px per step stays within 0.42 px of a straight line (0.58 before). The scroll was already as good as whole pixels
  allow: in level 1 it moves 1 pixel per step, every 3 or 4 frames.
- **Matching a step with the previous one** (2026-12-30, with the rules of the PC port): the pieces of the wide laser
  carry a fixed number (by drawing order they crossed when the lower end was released); an enemy that turns around (the
  graphic and the anchor change at once) moves as its corner; a jump of more than 12 pixels with another routine in the
  slot is another object, and above 48 nothing is interpolated; in multi-piece guardians, pieces with no equal partner
  follow the first one; the partner is searched among the next 16 objects (8 before, and when a group died the ones
  behind stood still for a step). Measured by comparing each sprite's displacement with the PC rules: laser 174 → 0, last
  guardian 579 → 3, level 3 187 → 11, level 5 113 → 7; the other seven guardians 0. It costs 650-2,700 cycles per step
  (~0.5 %) and in fixed mode some games lose up to 3 tenths more steps (level 4: 0.9 → 1.2 %). Not every fix of the PC
  port has been checked one by one yet.
- **Far background without breaks when it repeats** (`scene.c`, `lejana_presentar`): the 192-line image goes on the
  256-line plane B with a scroll that does not wrap with it, so when it moves only the row that enters is written.
  Before, when the image wrapped (on the first step of each level and every time it repeated) 24 rows were rewritten,
  which did not fit in the vblank: a frame came out with a grid from higher up. Measured in level 1: at most 38 plane B
  entries per frame during play.
- **NTSC only**: the ROM will be NTSC (user's decision, 2026-12-28). PAL still works, but is no longer tested.
- **Start-up notice** (`notice.c`): before the intro, in English, what the ROM is, its version (`md/VERSION`), the mapper
  it needs and that there will be bugs. Any button removes it (30 s at most). Test ROMs (`--sin-intro`) do not have it.
- **Pad**: fire, START = pause, A = space. The Amiga's ESC (quit to the menu) is not on the pad: it was pressed by
  accident.
- **Intro of disk 1** (`intro.c`, `intro_s.s`, generator `gen/intro.py`): the intro code (from the player's decrypted
  copy, `assets/intro.bin`) runs relocated in ROM; its drawing routines go to the driver. The text is 16×16 sprites, the
  picture at the top and the whole logos go on the planes, and the zooming logo is scaled on the fly to fractional sizes
  (nearest neighbour, 68000 code generated per row), drawn for the frame in which it is seen. So the zoom moves on every
  frame at 60 Hz, like the letters. The step rate is the original's (5 VBL, the 8520 reads 0 in bit 7 of CRA) and the
  first part runs at 1.185×, like the PC port with the MP3. Any button skips it; the title carries on the song without
  starting it again. Checked in Genesis Plus GX and Picodrive: same sequence as the PC port; the first part ends at
  21.1 s (21.0 on the PC); steps of 5 frames (6 now and then, because of the 1.185×) and of 1 in the letters; with a pure
  tone instead of the music: no skips during the whole intro or into the title.
- **Menus at 320×224** (`gen/menus.py`): text, logo, high scores and shop centred. The 16×22 letters and the logo have 16
  intermediate shades spread over palette lines 1-3.
- **No loading signs**: LOADING and RELOADING do not appear.
- **Title, menus, high scores and game over** (`menu.c`): logo, 16×22 letters, zoom and stars with planes and sprites.
  Planes, sprite table and cells exist twice in VRAM and the set is switched at the start of the next vblank, with
  everything uploaded. So zooms do not flicker: before, the vblank work ended inside the picture, as far as line 148 on
  NTSC. The star field is our own and moves on every frame, with the game's rules (`$854C`: 48 stars, 160 + 16x/z, colour
  by depth). In the credits, the whole title and the zoom-15 one came out mixed for one frame at a change of phase.
  According to the code (`$82AA`) the original does that; here only the reduced one is shown.
- **Text zoom** (`menu.c`, `zoom_imagen`): the game changes a line's zoom once per step (4-12 frames in the credits).
  Here the line goes, on every frame, from the zoom of the previous screen to this one's, over the time the step lasted,
  with one step of delay and a filter that never goes back. The letters are the game's at each whole zoom; their position
  is that of the fractional zoom. Lines are matched by their letters, so SELECT moves up while it grows. Measured in the
  credits (Genesis Plus GX): THE BITMAP BROTHERS grows 1-6 px on every frame and its zoom lasts 111 frames (112-117
  before, in jumps); with a pure tone instead of the music: no skips.
  - End of the zoom: the zoom shown runs one step behind, so when the game already puts the whole line it has not
    arrived yet; before, it jumped to full size (about 10 px). Now that line carries on in sprites along the same line
    (`continua`) until it gets there. The duration of the zoom is the average (3 to 1) of how long the steps last: the
    last one is usually shorter and accelerated. Measured in Genesis Plus GX (MP3): THE BITMAP BROTHERS grows 2-4 px per
    frame up to 296 px and stops, without a jump.
  - Height: menus move down 31 lines and the other screens 12. The SELECT title grows towards its final place (the move
    down goes with the zoom, `bajar`) and the positions of two consecutive screens are compared in real lines
    (`dy_dif`). Before, SELECT and HIGH SCORE jumped 17-19 lines at the end; now they move 2.2 per frame at most.
  - Plane rows are only rebuilt if their signature changes, which comes from a signature per line (before, the 40
    entries of each occupied row were built on every publication).
- **Cost of the vblank in the menus** (NTSC, lines): zoom per frame ~4; star table ~19 (in assembly; ~33 before); star
  movement up to line ~40 of the picture (reciprocal from a table; up to ~59 before). When a screen is published, the
  game's letters of the back set (2 KB in the large credits) are uploaded after the stars and fall outside the vblank:
  about 120 lines in which the VDP accepts 18 bytes per line and the CPU waits. If letters were already uploaded in that
  frame because of a zoom change, the new screen waits for the next one. Spreading that upload over several vblanks does
  not work: the game publishes every 4 frames and covers the one not yet uploaded. Copies measured in the vblank: CPU
  with `move.l (a0)+,(a1)` ~80 bytes per line; DMA in this emulator ~1 KB in 7 lines, with ~2 lines per command.
- **Options** (`options.s`, not in the original): fourth line OPTIONS in the main menu, with immunity (the `tst.w $CA4`
  of death `$5D00` and damage `$5D6E` answer as with the respawn shield), infinite money (`$C9A` = 9,999,999 on every
  frame) and a ship without inertia (on release, `$CDE` goes to 0 instead of going down by 1). Checked in play: no damage
  in 3000 frames, and the ship stops on the next step.
  Starting section (fifth line, `START LVL.1.1`; left and right, or fire): 17 sections, from LVL.1.1 to LVL.5.1.B. N.1 is
  the start of the level, N.2 what follows the shop (level 1) or the middle guardian (levels 2-4), and B the guardian.
  Each section starts at a checkpoint of the level (type 0 entries of list `$54E14`, those of `$3518`, where you reappear
  after losing a ship), with the game's respawn routine (`$6D22`, `$6D9C`). Those after the middle also leave done what
  happens there: the level 1 shop mark (`$D8C`) and, in levels 2-4, the dead guardian (without the scroll limit `$CE8`;
  level 2 `$D90`; level 4 `$CCC` and its blocks outside the map). The end guardians of levels 1 and 3 come from events
  above the last checkpoint, so you start at the one before. Checked in Genesis Plus GX (with immunity): all 17 load
  their level, the scroll goes on, and the middle guardians of levels 2, 3 and 4 and the end ones of levels 1, 2 and 4
  appear. With two players the section applies only to the first.
- **Recorded music** (`--mp3`, `music.c`, `music.s80`): the player's MP3 becomes 8-bit PCM at 26.4 kHz, which the Z80
  reads from ROM (8 MB, Sega mapper). The converter (`mp3_dac.c`) recognises the recording the way the PC port does (10 ms
  energy envelopes compared with `md/megablast.ref`, which holds no audio), shifts it if needed and refuses anything else;
  the loop points are in `build_rom.py`. Checked with copies cut by 2 s and lengthened by 3 s: they land within 1 ms of
  the original. The 68000 bus veto is removed right after the vblank DMAs (76c6c73: before, it lasted half a frame in the
  NTSC menus and the ring emptied during text zooms). A DMA outside the frame interrupt (the title while loading, some new
  pattern during play) removes the veto when it ends; before, it lasted until the next vblank, and a click could be heard
  going from the intro to the title.
- **Sound effects with recorded music** (`effects.c`, generator `gen/effects.py`): instead of Paula's samples, the FM of
  the YM2612 (AUD1 to channel 1, AUD2 to 2) and the PSG noise (the YM2612 has no noise), with a script per effect that
  imitates frame by frame what the game's driver would do. The 68000 leaves the FM writes in a queue in Z80 RAM
  (`FMCOLA`) within the same bus request of `musica_imagen`, and the Z80 does them between samples. Measured:
  - with the test ROM (`--efectos-prueba`, the 41 effects one after another) against the original: envelope correlation
    0.85-0.99 in almost all (0.57-0.74 in `$0A`, `$8D`, `$8F`), brightness (zero crossings) 0.7-1.2× except `$14` (1.75×)
    and `$8D` (1.6×), exact pitch in the tones. Even level between effects (±2 dB) except `$11`, 4-5 dB louder. Against
    the music, as in the PC port (MP3 at 0.75; a Paula channel at full, half scale);
  - in play (Genesis Plus GX, 2300 frames firing): 0 writes lost, no clipping (peak 9579 of 32767);
  - music with the queue: the Z80 bench (`z80_music.py --fm N`) gives 0.44 % displaced samples with 6 writes per frame
    and 0.62 % with 12 (0.02 % without effects). Latency of a write: median 5.6 ms, p90 15 ms.
  - In the shop, the voices and the door come out through the DAC and the other effects through FM.
- **Emulators**: it boots and sounds in BlastEm, Genesis Plus GX and Picodrive. Before, the last two stayed black: the
  Z80 program was copied with the Z80 in reset and those writes are lost (also on the real console). Now reset is
  released, the bus is requested, the program copied and the Z80 reset again.
- **Shop** (`shop.c`, generator `gen/shop.py`): the shop module runs unchanged; hooks watch what it draws. The fixed
  background goes to plane B and the mouths are patches of its map. Grid cells, noise, shutters, cursor and objects are
  sprites (those covered by something opaque are removed). Text and money go in their own cells. The shutters move on
  every frame. Compared with the Amiga in the `shop` game, it comes out the same. There are two differences that are not
  from the port:
  - The console reaches the shop 2 steps earlier (loading time). That is why the face matches with a 6-frame offset; the
    inside of the grid cells matches frame by frame.
  - In the bench's Amiga mode the sides of the grid come out black and both screens flicker when opening. It is a defect of
    the bench capture, not of the game: the copy the CPU reads does not get what the blitter draws.
  - The door hides above the frame with sprite masks (x = 1 and x = 0); the bench draws them now.
  - **Speed** (2026-12-30): each of the 20 grid cells has a fixed place in VRAM (16 patterns) and only the patterns that
    change are uploaded, one DMA per grid cell, writing the VDP registers directly. The other patterns use a ring cache in
    three VRAM zones; the shutters use the grid places (they never appear at the same time as the composite items).
    Level 5 shop with full stock, moving the cursor (GPGX, ROM with music): **3.60 frames per step** (4.85 before), the
    speed of the Amiga (3.6). Measure with `--traza-ram "8406:4:F" --traza-cuando 8408` in a ROM without MP3 of less than
    4 MB (`--sin-sonido`): the bench does not load the 8 MB one.
- **Pointers in data** (`gen/relocate.py`, `complete_tables`): the relocator only changed the pointers that some recorded
  game had read. The rest kept the Amiga address: buying in the shop hung the console (jump through table `$5573A`) and
  in the levels there were animations and hit boxes read from elsewhere. Now whole tables are followed from each
  confirmed pointer (about 400 more). What a game has read and never as a pointer is left alone: they are numbers (in
  level 4, coordinates 7, -17 = `$0007FFEF`).
- **End of the game** (shop module: farewell, empty screen with the dot, back to level 1): compared with the Amiga in the
  `ending` and `ending_natural` games, equal except for colour depth.
- **No Amiga music** (user's decision, 2026-12-30): the music is always the MP3 and `--mp3` is required. The emulated
  Paula of the 68000 and its mixer (`sonido.c`, `sonido_mezcla.s`, `dac.s80`) were removed, and the scores are not in the
  ROM (`MUSICA_AMIGA_DATOS`). Of the game's `music_init` only stopping its engine remains. `musica_imagen` (effects and
  music pages), which the mixer used to call, is now called from the frame interrupt. Checked in Genesis Plus GX: 17
  sections without exceptions and the same sound as before, level by level and second by second.

## How it is built and tested

- Build: `python -I md/build_rom.py --assets ../build/recompdata/assets --mp3 ../build/music/01-Megablast.mp3
  [--depurar] [--exacto] [--sin-sonido] [--contador] [--out DIR]`. The intro goes in if `assets/intro.bin` exists (not
  with `--exacto`). `--sin-sonido` makes a silent test ROM of less than 4 MB, the one the bench loads (it does not ask
  for the MP3). `--depurar` adds a port for the test bench (it charges the game the cycles the original code took that
  the driver does for it, and reports patterns converted on the fly). `--exacto` leaves all the game code as the original
  (to compare the logic) and has no sound.
- Test bench: `out/bench68k/bench.exe --consola ...` (Musashi; PAL by default, `--ntsc` for 60 Hz). With `--cobrar-drv`
  it simulates the real console (driver time counts); without it, driver time is given back and the game follows the
  Amiga game cycle by cycle.
- Regenerate the relocated code (`out/md/console`): `python -I md/gen/relocate.py --assets ../build/recompdata/assets
  --accesos measurements/output/accesses --consola --out out/md/console`. The access maps come from the recorded games
  (`bench.exe --accesos`) and are in `measurements/output/accesses` (not in git).
- The shop is always tested with `--ntsc`: in PAL the bench leaves its picture still. `--traza-ram FROM:LENGTH:FILE`
  saves a piece of console RAM on every frame (the zooms were measured with it).
- Compare the logic with the original: `tools/bench68k/compare.py --consola --rom out/md_exacto/x2md.bin todas`.
  Today it shows a difference of 3 bytes at `$433FD` (stack leftovers, just below the excluded area): seen in `level2`,
  `level3`, `level4`, `boss1` and `level4_boss`. It is not from the optimisations: phase 6 gives the same.
- Lost frames: `python -I measurements/measure.py --nombre X [--comparar Y] [--memoria] [--modo real]` (see
  [SMOOTHNESS-PLAN.md](SMOOTHNESS-PLAN.md)). With `build_rom.py --contador` the ROM counts them on screen, below the status
  panel (total and worst step).
- Compare frames with the Amiga: with the `--exacto` ROM (the normal and the debug ones drift from the Amiga in some
  games). The console shows each step one step later, moving between the two: compare the console frame at each step
  change with the Amiga's 3 frames earlier.
- Check of each optimisation: with the `--depurar` ROM, 56 captures of 4 games (levels 1, 3, 4 and 5) identical pixel by
  pixel to the previous ones, the same number of steps and the same game memory step by step.

## ROM builder (`tools/builder/`, preview 0.2.1)

`x2md-builder.exe`: window in English with the look of the PC port, drawn by the CPU (`ui2d/`, copied from the port) and
put with SDL3 on the window surface, without a 3D card. It imports the disks with the port's importer
(`tools/import/`), and with the embedded Python and SGDK's 68000 gcc that are in the package it runs `relocate.py`
and `build_rom.py` (with `accesses.zip`, the merged access maps: `pack_accesses.py`). `package.py` builds
`out/builder/x2md-builder-<version>-windows.zip` and refuses if a game data file gets in. Checked unzipped in a folder
with spaces and accented letters, with only the Windows PATH and from the LHA: the ROM comes out byte for byte identical
to the repository's; without the MP3 or with a file that is not a disk, a clear error.

## Speed (what is left so it never slows down)

What is current is in [SMOOTHNESS-PLAN.md](SMOOTHNESS-PLAN.md): phases 0-6 done. Lost frames in levels 1-5, between 0 and
0.9 %; in the guardians measured and the avalanches (except level 1's), between 0.4 and 2 %. What follows is the method
and the measurements before that plan.

How it is measured: debug ROM without intro (`build_rom.py --depurar --sin-intro`), the same Amiga game on the bench in
PAL mode without `--cobrar-drv` (the game follows the Amiga cycle by cycle and driver time is measured apart), `--pasos`
and `carga3.py` over every step: game + driver + VDP − what the driver charges the game. The driver starts where
`hooks.txt` says and its waiting (`eng_ocio_c`) does not count as work. `--perfil-drv` gives the driver's cycles per
instruction, and with `--perfil-juego` also the game's. A step fits in 3 frames if it does not exceed 3 × 488 × 313 =
458,000 cycles (on NTSC it comes out the same per step).

Steps that do not fit in 3 frames (levels 3-5, frames 1200-5500):

| Level | 3 | 4 | 5 |
|---|---|---|---|
| 56144cd | 70.5 % | 56.4 % | 63.9 % |
| Stars in assembly | 51.3 % | 39.8 % | 24.4 % |
| 83dc1a8 (scenery by rows) | 20.0 % | 27.6 % | 14.0 % |
| 77c9ed0 (objects inherit their sprite) | 13.7 % | 24.1 % | 12.2 % |
| Of them, more than 4 frames | 0.0 % | 4.8 % | 0.9 % |

The average is 344,000-357,000 cycles per step; the steps with most enemies fail. In the 310 heaviest of level 4: object
list 78,000 (103,000 before), boxes 80,000 and curves 44,000 (game logic made native; about 15,000 of those two are the
debug ROM's accounting, not in the normal one), the game's list `$3600` 30,000, interpolation 20,000, map 16,000, pattern
uploads 15,000.

Alternative rejected by the user: slowing the interpolation when a step arrives late.

- **Scene stack**: it had 512 bytes and up to 636 are used, so it trampled the DMA queue below (in `level4_flood` it
  wrecked the scenery). Now 768. The debug ROM fills it with `$5AA5` to measure what is used.
- **Animated tiles of plane A** (`mapa_marcar_dinamicas`): if a cached tile was uploaded again from another row or from an
  object, the row that still pointed at the old place stopped protecting it and the place went to a sprite: 16×16 blocks
  with patterns of another graphic (level 5 turrets). Now every presentation reads the plane A entry in VRAM and rewrites
  the row if it does not match. Measured on the bench, level 5: the 15 frames with broken blocks out of 423 come out
  right; level 3 identical.

## What is missing

- Steps that arrive late, with 120-150 objects or more: phase 7 of [SMOOTHNESS-PLAN.md](SMOOTHNESS-PLAN.md) remains (start the
  step earlier, at the cost of up to 1 more frame of pad delay). Waiting for the user's decision.
- 224-line playfield: evaluated, not done. The driver needs little; the long part is reviewing the 100-150 game constants
  that depend on line 191.
- Text zoom: share the letter cells between the two sets of planes (the new screen starts at the zoom the visible one has
  already uploaded), to remove the 2 KB upload outside the vblank on publication.
- Objects behind the scenery (`$1438`).
- Checking one by one the fixes of the PC port in this ROM.
- Tests on a real console (with a flash cartridge that supports the Sega mapper).
