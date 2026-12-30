# Plan so the game loses no frames (2026-12-29)

Goal: no game step arrives late, not even with the maximum number of objects. Without removing enemies, without slowing
the game down and without slowing the interpolation (rejected by the user). The game logic is not rewritten: every change
is checked against the original.

## What a lost frame is

A step lasts 3 game VBLs (`$410` = 5, the VBL adds 2 to `$41C`), which on NTSC are 3 or 4 frames. Each game VBL too many
is a lost frame (the counter of `build_rom.py --contador` and `measurements/measure.py` count this way). A 4-frame step may or
may not be late; that is why it is counted in VBLs and not in frames.

## How much has to be cut

- A short step has 383,000 cycles (3 NTSC frames), a long one 511,000.
- The game never goes beyond about 160 objects: `$6C60` shares them out in `$3F07E`, 158 + 1 of 98 bytes, free list `$42A`;
  if they run out, `$2418`-`$2436` recycles. So there is a known worst case.
- It costs about 100,000 fixed cycles and 3,500-4,000 per object: the 3 frames are used up with 70-90 objects. With 160 it
  has to cost half.

Breakdown with 130 objects or more (normal ROM, NTSC, cycles per step; games of levels 3 and 5):

| Part | Level 3 | Level 5 |
|---|---|---|
| Point collisions (`$30DE`) | 60K | 153K |
| Sprite list (`objetos_lista`) | 85K | 102K |
| Rest of the game | 88K | 97K |
| Curves (`$9740`-`$97DA`) | 45K | 30K |
| Amiga sound engine (silent in play) | 28K | 46K |
| Box of each object (`$34EA`) | 33K | 26K |
| Recording the drawn objects | 26K | 30K |
| Status panel, palette and pad | 29K | 26K |
| List loops | 27K | 27K |
| Interpolation, escena_imagen, map, box against list, pattern uploads | 96K | 103K |
| TOTAL | 574K | 681K |

## Starting point (measured with `measurements/measure.py`, 77c9ed0 + counter)

Percentage of lost frames. "Fixed": the Amiga game step by step (debug ROM) with calculated NTSC timing; it is the same
with any ROM, so it serves for comparing. "Real": the normal ROM at console speed; the game drifts and varies (level 5
gives between 20 and 29 % depending on the ROM).

| Game | level1 | level2 | level3 | level4 | level5 | boss1 | boss4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fixed | 0.0 | 1.5 | 7.0 | 10.9 | 6.6 | 8.6 | 7.6 | 45.2 (70 steps) | 3.6 | 5.6 |
| Real | 0.0 | 1.4 | 16.3 | 6.0 | 24.8 | 8.3 | 9.7 | 8.4 | 5.1 | 12.6 |

The on-screen counter costs ~500 cycles per step on average (up to 9,000 when it repaints).

## Results after phase 1

Same games and same two modes as the starting point.

| Game | level1 | level2 | level3 | level4 | level5 | boss1 | boss4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fixed | 0.0 | 1.1 | 4.6 | 9.0 | 4.4 | 6.8 | 5.3 | 44.5 (70 steps) | 2.9 | 4.0 |
| Real | 0.0 | 0.6 | 10.5 | 12.2 | 13.8 | 5.9 | 9.4 | 7.6 | 3.2 | 9.0 |

- Fixed: in the same game, between a sixth and a third fewer lost frames where there were any. The waiting and the music
  save 13-21K cycles per step; events and formations only 1-8K, less than estimated.
- Real: level 4 comes out worse (6.0 → 12.2) because the game drifts and reaches 160 objects instead of 130. These figures
  do not serve to compare one ROM with another.
- Checked: with native events and formations, the game memory is the same in 54 dumps of 6 games.

## Results after phase 2

| Game | level1 | level2 | level3 | level4 | level5 | boss1 | boss4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fixed | 0.0 | 0.9 | 3.9 | 6.0 | 2.9 | 7.2 | 3.8 | 44.5 (70 steps) | 2.9 | 3.6 |
| Real | 0.0 | 0.4 | 10.2 | 7.6 | 9.2 | 2.9 | 8.0 | 8.5 | 3.3 | 5.9 |

- Checked: the game memory is the same as without the index in the ten games (dumps every 100 frames).
- Against the starting point (fixed mode), levels 3, 4 and 5 go from 7.0 / 10.9 / 6.6 % to 3.9 / 6.0 / 2.9 %.
- The simulation expected 8 / 3 / 11 % in those levels (cautious 13 / 5 / 17); measured in "Real": 10 / 8 / 9 %.

## Results after phase 4

| Game | level1 | level2 | level3 | level4 | level5 | boss1 | boss4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fixed | 0.0 | 0.7 | 2.8 | 5.1 | 2.2 | 6.1 | 3.0 | 41.4 (70 steps) | 2.3 | 3.1 |
| Real | 0.0 | 0.0 | 5.1 | 6.9 | 1.6 | 6.6 | 8.6 | 3.8 | 2.8 | 4.4 |

- Average work per step against phase 3: 11-20K cycles less in levels 3, 4 and 5, the guardians and avalanche 1. With 130
  objects or more, 13-35K less (level 4: 521K → 501K): quite a bit less than expected of this phase.
- The "Fixed" figures vary by a few tenths between almost identical ROMs (level 4, from 4.8 to 5.7 in the test versions).
- Checked: identical game memory in the ten games; `--exacto`, same as before; in Genesis Plus GX (3.1, 4.1.B and 5.1,
  36 captures), 34 identical to those of phase 3 and 2 with differences only in some rows; no sprite lost for lack of room
  in VRAM. Not tested: two-player game and real console.

## Results after phase 6

| Game | level1 | level2 | level3 | level4 | level5 | boss1 | boss4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fixed | 0.0 | 0.4 | 1.9 | 3.9 | 0.7 | 5.1 | 2.4 | 40.0 (70 steps) | 1.9 | 2.6 |
| Real | 0.0 | 0.0 | 2.6 | 0.3 | 0.5 | 1.5 | 4.1 | 5.8 | 1.5 | 5.3 |

- It is what the simulation of cutting the three peaks gave. Average work per step against phase 4: 9-25K less.
- What is left is no longer peaks, it is sustained load with 130 objects or more (sprite list 110-130K, curves 70-115K,
  rest of the game 50-65K). Level loads (0.8-1.7M) stay the same: the screen is changing.
- Checked: identical game memory in the ten games; 1184 bench captures, 3 different (a score digit that changes one step
  earlier); `--exacto`, same as before in levels 3 and 5 and guardian 4; no instruction reads the reused bytes in 19 games.
- **Phase 4 crash, fixed** (c4e108c): on returning from an object's own routine (`dib_otro`) the stack was for one
  instruction at the top, above what was saved; if the vblank fell there, address error (red background). It came out in
  3.1 in Genesis Plus GX; the bench does not see it. With the fix, 18 sections of 60,000 frames without an exception.
- Not tested: two-player game in Genesis Plus GX and real console.

## Results after phase 5

| Game | level1 | level2 | level3 | level4 | level5 | boss1 | boss4 | aval.1 | aval.2 | aval.4 |
|---|---|---|---|---|---|---|---|---|---|---|
| Fixed | 0.0 | 0.4 | 0.2 | 0.9 | 0.0 | 2.0 | 0.6 | 35.5 (69 steps) | 0.4 | 0.5 |
| Real | 0.0 | 0.0 | 0.6 | 0.1 | 0.2 | 0.6 | 1.4 | 4.6 | 0.6 | 0.9 |

- Average work per step (fixed): 138K, 174K, 243K, 233K, 213K, 226K, 236K, 476K, 144K and 207K cycles; 3 frames are 383K.
  The steps that arrive late have 120-150 objects or more (sprite list 100-117K, moving the objects 80-125K). Cutting
  further there gives very little now.
- The `level*` and `boss*` games exaggerate: they carry test writes that make the scroll jump every 50 frames and release
  enemies all at once. The isolated map peaks (50-260K) come from those jumps; advancing normally, a new row costs ~10K
  more.
- `level1_flood` does not serve for comparing: the game itself enters an endless loop there (it stops at 69 steps).
- Checked: identical game memory in the ten games, chained from phase 6; identical captures in 8 games between the last
  two versions, and in 7 against phase 6; `--exacto` (level 2, level 4 and guardian 1), the same 3-byte stack difference
  as phase 6; 18 sections of 24,000 frames in Genesis Plus GX without exceptions and with the fault counters at 0.
- Not tested: two-player game and real console.

## Phases

Each one is checked before going on: same game memory step by step, identical captures, lost frames measured.

0. **Measure** (done): on-screen lost frame counter (`--contador`), `measurements/measure.py` and the avalanche games
   (`level*_flood`, which release all events at once and reach 160 objects) as the test with the maximum.
1. **Unnecessary work** (done):
   - Paula's busy wait (`$1B536`, ~5,000 cycles each time) out of the console ROM;
   - Amiga music, which is not heard: skipped (`$1A15C`). The effects engine keeps running, because `efectos_preparar`
     reads from it the active channel and `EF_DESPACHO` to know when each effect ends;
   - `$3554` (event tables) is not walked if the scroll has not moved (`eng_sucesos`);
   - formations `$362E`-`$3654`: a single pass through the enemy list for all the slots (`eng_formaciones`);
   - not done, because they give little: `$683C` computed only when needed (~3K), an index of the event tables (~8K when
     the scroll moves, 16 B of RAM) and status panel, palette and pad (~15K in total, little to cut).
2. **Collisions by zones** (done). `$30DE` walks the whole `$B4C` list for each point (missiles `$3A9A`, shots `$58AA`,
   cloud `$6218`/`$61E6`). From the second query of each step an index of 6 bands of 32 lines is made and only the enemies
   of the point's band are looked at, in list order (the hit is the same the walk gave). Details and odd cases (groups with
   header `$B8`, additions, removals), in `md/port/hooks.s`. It uses `$4FA`-`$9F9` of the game (1280 B of a pixel copy
   of the status panel the console does not use). A query costs ~1,000 cycles; making the index, ~25-30K. With 130 objects
   or more in level 4 collisions go from 155K to 48K per step; with few queries (guardian 1) they come out ~6K more
   expensive.
3. **Curves** (the version without tables done). On straight lines, one multiplication; on curves, two small steps per
   turn. Identical game memory in the ten games. It gains little: the curve zone drops 32 % in level 5 (almost all straight
   lines) and only 2-4 % in 3, 4 and guardian 1, where enemies accelerate. On average, 0.5-4K cycles per step. Not done:
   **trajectories in ROM** (user's idea). `$988E` sets an absolute state (angle, fraction 0, speed<<8, acceleration,
   count), so each stretch is a fixed polyline and the movement is P[k+D] − P[k]. It would save most of the ~1,100 cycles
   per call, but they are tables of ~0.5 MB (only the stretches seen) and in the fixed area of the cartridge ~88 KB remain
   and ~60 KB at the end. Ways out: put them in the gaps of Amiga-format graphics the catalogue no longer uses (the bench
   can prove that nobody reads them) or in a bank of the Sega mapper.
4. **From object to sprite in one pass** (done). The drawing loop (`$3606`) is done by the driver (`objects.s`,
   `eng_dibujo_c`): it walks the five lists and makes the sprite at once, without recording the object or calling its
   routine (95 % use `$128E`, `$E12`, which jumps there, or `$3130`/`$E48`, which draw nothing). The VDP list is linked
   backwards to keep the order and, if it fills, it wraps and the ones on top remain. About 430 cycles if the object keeps
   the same graphic; double if it changes (38 % in level 3), which is where the time stays now.
   Along the way, interpolation fails less: before, if more than 8 objects in a row disappeared, the rest did not find
   their partner and stood still for a step; now the cursor is repositioned at the start of each list.
   Tried and discarded: looking in the slots for the patterns that lose their place in the index (three keys in two
   positions); it costs what it saves.
5. **Polishing** (done):
   - objects move in a single pass (`movement.s`): lists, box, event tables, enemy count and collision with the ship;
   - the sprite table comes out of a loop unrolled 8 by 8, and is not rewritten if nothing has moved;
   - each single-band graphic carries a note in ROM (size, patterns, place in the catalogue) over its original pixels,
     which nobody reads: 847 graphics that no longer need to be looked up when the drawing changes;
   - patterns are uploaded by `hueco_subir_s` (assembly), and from the map only the rows different from those plane A
     already has are copied;
   - last guardian: its body is 128 tiles the game writes into the map (`$55C4A`) and they did not fit in the cache. Now
     they have a fixed place in VRAM. Before, it came out with black holes;
   - tried and discarded: preparing the next map row one step earlier; it comes out more expensive.
6. **Spreading the peaks** (done, before 5):
   - status panel: the pass every second converted again what was already right (up to 109K). Now the energy bar only
     redoes the cells that change, the digits are converted in ROM and one group is checked every 5 frames: 13K on average
     and 19K in almost all steps;
   - patterns: the peaks (up to 307K) were not finding VRAM, they were graphics not in the catalogue that were converted
     while playing. Now all those in the game data are catalogued (`catalogue.py`, `enumerar`), normal and flashing: 1334
     instead of the 838 of the recorded games. So that they fit, the patterns go where the original pixels were, the far
     layer and (with `--mp3`) Paula's samples, which nobody reads any more;
   - map: each row is built by `mapa_fila_s` (assembly) with a table per tile, and cached tiles are marked with a mask per
     row. Up to 15K less per step and the 130-150K peaks stay at about 45K;
   - left: 24 new patterns in a single step (level 3, ~90K) and the arrival of guardian 1 (~0.8M, the screen changes).
7. **Start the step up to 1 frame earlier** (only if needed): absorbs peaks at the cost of up to 17 ms more pad delay, a
   third sprite list (800 B) and keeping the patterns one more step.

## What is expected (simulation, not measured)

Percentage of lost frames in levels 3 / 4 / 5 (NTSC). "Cautious" = only 65 % of each saving is achieved.

| After phase | Expected | Cautious |
|---|---|---|
| Today | 18 / 8 / 26 | |
| 1 | 13 / 4 / 19 | 15 / 6 / 21 |
| 2 | 8 / 3 / 11 | 13 / 5 / 17 |
| 3 | 5 / 2 / 8 | 9 / 3 / 13 |
| 4 | 1 / 0 / 2 | 6 / 2 / 10 |
| 5 | 0 / 0 / 1 | 3 / 1 / 7 |
| 6 | 0 / 0 / 0 | 3 / 1 / 5 |
| 7 | 0 / 0 / 0 | 0 / 0 / 0.4 |

It already includes ~4 % of CPU for the music (the Z80 reading ROM, 9-11 cycles per access according to the SpritesMind
forum, estimate) and 2,000 cycles per frame for the effects.

## Risks and pending

- The driver's RAM is almost full (with `--contador`, 6 bytes free). ~35 KB remain before the music in ROM. Phase 7 asks
  for 800 B for the third sprite list: they have to be taken from somewhere else.
- The games are recorded at 50 Hz: at console speed the game drifts from the recording (what is measured is the load, not
  the same game).
- The bench does not emulate the cost of the Z80 reading the music; the real measurement is on a console, still pending.
- With Amiga cycles (bench, PAL) the level 4 game already has 36 steps of 4 frames and 18 of 5 out of 1414: the original
  also slows down in those places.
