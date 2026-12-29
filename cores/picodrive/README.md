# PicoDrive (Genesis / Mega Drive, Master System, Game Gear) for Frog2000

Stream SMALL, docs/design.md §7 and §7.3. Pinned picodrive `f0d4a011` with its
submodules, the frog2k frontend patch `picodrive-no-chd.patch`, then
`patches/*.patch` in name order. Flags are exactly the frontend's mufrog
build (effective `-O3`, `-DUSE_TREMOR -DEMU_F68K -D_USE_CZ80 -DDRC_SH2`,
`NO_CD_MEDIA=1`). `BASELINE=1 CHECK_SHIPPED=1` checks that the base archive
matches the frontend's shipped `picodrive.a`.

## What changed

Every change is behind its own define. With every define off
(`VARIANT=nodefs DEFS=`), the archive is identical to base.

| Patch | Define | Default | Change |
|---|---|---|---|
| 0001 | `FROGOS_MONO_FM` | on | `POPT_EN_STEREO` cleared: FM, DAC and PSG are mixed mono (pan bits folded in as (L+R)/2) and duplicated to L=R. |
| 0002 | `FROGOS_FAST_FINAL` | on | `FinalizeLine555` converts 4 pixels per step. Groups repeated from the previous one are re-stored; new ones use `ins` into a 512-byte-aligned HighPal. Falls back to `h_copy` if not aligned. Bit-exact. |
| 0003 | `FROGOS_AV_ENABLE` | on | Honours `GET_AUDIO_VIDEO_ENABLE` bit 0. A hidden frame is emulated and its sound produced, but only the pixels a later frame can show are drawn: x 256..319 of H40 lines, rows 223..239 of V30 frames, and DrawLayer's VSRAM scratch store. Every drawn frame and every savestate is identical to an every-frame run. |
| 0004 | `FROGOS_MONO_PSG` | on | Game Gear: the mono mix of the four tones is (L+R)/2 of the stereo output. Upstream's mono plays every tone at full level, whatever side the game chose. Genesis and Master System: no change. The function keeps its size (filler), so no other function moves. |

`FROGOS_AV_SELFTEST` is for test builds only (`test/selftest.sh`).

Tried and not kept, because they were below the 3% bar: an opaque-tile fast
path in DrawTile (-2.1%) and a register-cached YM2612 `chan_render` (-0.3%).

`ins` is MIPS32r2. The HC15xx implements it, but the other r2 instructions
trap. `build.sh` runs `test/r2scan.sh` on the device frogbench, and the gates
run on the hc15xx qemu model.

`.info`: `core=picodrive abi=1 rate=32000 opt=-O3 patches=... name=PicoDrive
version=2.05-sf2000 channels=mono-dup defs=... notes=...`. The rate comes from
the player's `picodrive_sound_rate=32000` (docs/design.md §6.9).

## Master System and Game Gear

The core chooses the machine by the ending of the file: `.sms` or `.gg`. (No-Intro
names the Game Gear cartridges that hold a Master System game `.sms`, and that is
how the core has to run them.)

- **Picture:** Master System 256 x 192, 224 or 240, and 248 wide when the game
  hides the left column; Game Gear 160 x 144. The player stretches all of them
  to the whole screen.
- **Buttons:** B is button 1, A is button 2, Start is Pause or Start. Nothing else
  reaches the core.
- **Saves:** 32 KiB of battery memory, written when the game has used it.
- **Region** is export, 60 Hz, FM sound (a Japanese add-on) is off: PicoDrive's
  own defaults.

What this PicoDrive cannot do, and we have not changed: the serial EEPROM of a few
Game Gear baseball games (they do not keep their own saves; save states work), light
gun, paddle and 3D glasses, two Game Gears with a cable. The sides of the Game Gear's
tones are not in its save state: after a load the balance between tones may be off
until the game sets the sides again.

Hidden frames are drawn and not shown on these two systems (0003 is for the
Genesis), which costs time and never changes a picture.

Speed: 1.5 to 3.3 ms of the 16.7 ms a frame has (`tools/pr-speed.py faster`, six free
games and the two battery cartridges; from the model, the core alone). Measured on a
console, one Game Gear game, 2596 frames, player and core together: half of the frames took at
most 3.6 ms, 99 % at most 4.9 ms, one was late (issue #22).

## Build

```
cd cores/picodrive
JOBS=2 BASELINE=1 CHECK_SHIPPED=1 ./build.sh   # $OUT/cores/picodrive-base.a, frogbench-picodrive-base
JOBS=2 ./build.sh                              # $OUT/cores/picodrive.a/.info/.flags, frogbench-picodrive-frog2000
JOBS=2 NOBENCH=1 CHECK_SHIPPED=1 VARIANT=nodefs DEFS= ./build.sh
```

A tree is reused when its stamp (pin, patch bytes and flags) matches.
`FORCE=1` rebuilds it. `EXTRA_PATCHES=` adds scratch patches, for mutation
checks only. The frogbench binaries are linked by
`bench/link-frogbench.sh` (with `audit.sh`), followed by
`test/r2scan.sh`.

## Gates

`test/gate.sh` runs on every ROM it finds (bench, SGDK samples in
`build/ext/md/roms`, the free Master System games of `tools/pr-roms.tsv`, and generated
cartridges from `test/mk*.py`, two of them for the Master System and the Game
Gear), 1500 frames each:

- **V**: per-frame video hash identical to base.
- **A**: output is L=R and correlates ≥0.99 with base's (L+R)/2, over the
  whole run and in the worst 1 s window, with RMS gain within 5%.
- **N**: without an AV answer, output is identical to render-all.
- **E**: with skip patterns, rendered frames, audio and per-frame savestates
  are identical to render-all.

`test/fbcheck.sh` runs the video gate with the real frogbench binaries, with
`--opt picodrive_sound_rate=32000` and with `--frog2000`.

```
JOBS=2 test/gate.sh picodrive picodrive-base     # V/A/N/E, "GATES PASS"
JOBS=2 test/fbcheck.sh                           # frogbench video_hash, both option sets
JOBS=2 test/selftest.sh                          # no-draw renderer vs full renderer
JOBS=2 test/mutate.sh panblind ggpan avright avrows avclip avvsram
ROMS="..." test/speed.sh picodrive-frog2000 picodrive-base
```

## Speed

Milliseconds for a frame, **from the model** (`test/speed.sh`, warmup 300,
1200 frames, the core alone), base to Frog2000:

| ROM | Base | Frog2000 | Change |
|---|--:|--:|--:|
| miniplanets_remix_rev04 | 8.41 | 7.38 | -12% |
| dragons_castle_witch | 7.59 | 6.89 | -9% |
| sgdk_cube3d | 6.78 | 6.14 | -9% |

With the order before issue 22 the second was 6.67 and the first 7.34: light scenes had less weight.

A frame that the frontend hides costs 24 to 33 % less (`test/avcost.sh`, warmup 300, 600 frames).

What each choice saves, from the model with loads and stores apart (docs/hardware.md):
21 free games, 120 frames each, the mean of 8 places in the cache, without the
section order. The error is that of the mean over the places.

| Build | Change of the time | From game to game |
|---|--:|--:|
| all of it, shipped | 6.39 ms | |
| without `FROGOS_FAST_FINAL` | +7.2 % (0.7) | +3 to +14 % |
| `-O2` for `-O3` | +1.8 % (0.8) | -8 to +9 % |
| `-Os` for `-O3` | +8.0 % (1.4) | -4 to +19 % |

The two changes that were tried and not kept (above) were judged with the old,
wrong cache sizes and were not measured again.

## Slow scenes: an order for the functions and the data

Issue 22.  39 games were run with random buttons for 7200 frames, and the two
busiest moments of each kept as states: 78 scenes, 13 of them with 12 ms and more
per frame by the model.  The code is the same; what changed is where things lie
in the two caches of 16 KiB:

- **The functions.**  The old order came from three games, and its offsets held
  only in frogbench, not in the player.
- **The data in `.bss`.**  It had no order.  In four scenes that were looked at,
  8000 to 10000 of the 9000 to 21000 loads per frame that miss would hit in a
  cache of the same size with 16 ways: they miss because three or more busy lines
  share a place.  The chips' registers (`Pico`, `PicoCpuFM68k`, `CZ80`,
  `ym2612`), the line being drawn (`DefHighCol`) and the tables now keep out of
  each other's way.

`../snes9x2005/layout/icopt/train.sh picodrive SCENES ORDER` with `DATA=1` makes
`layout/picodrive.order` from 76 of the 78 scenes (not After Burner 32X, which needs
three to four times the time of a frame), the slow ones with more weight.
`lopt2.c` looks for the offsets of the functions, `dopt.c` for those of the data
(`dtrace.c` writes down every load and store of two frames of each scene).  A
statement before each function and each section moves it to its offset mod 8 KiB,
one way of the cache, so the offsets hold in every link, the player's too.  Where
the stack, the heap and the GOT lie on the console is not known exactly: each
scene had them at another distance, so that the order does not hang on it.

`build.sh` installs the order as `$OUT/cores/picodrive.order`;
`bench/link-frogbench.sh` and `player/build.sh` pass it to ld as
`--section-ordering-file`.  `ORDER=FILE ./build.sh` uses another order, `ORDER=`
none; BASELINE and VARIANT builds have none unless ORDER is given.
`bench/layout/picodrive-frog2000.pins` has the offsets of `DrawLayer.constprop.0`
and `CZ80`.

Speed (4-term device model, core alone, at the addresses of the player; ms per
frame, 10 frames of each scene, the mean of four places of the stack.  Estimates,
with the older rule for stores of `docs/hardware.md`):

| Scenes | number | before | now | change |
|---|--:|--:|--:|--:|
| the order was made from them, 12 ms and more | 13 | 13.8 | 11.4 | -18 % |
| the order was made from them, less | 63 | 9.6 | 8.7 | -9 % |
| new ones (other buttons), 12 ms and more | 7 | 14.3 | 11.8 | -17 % |
| new ones (other buttons), less | 31 | 9.6 | 8.8 | -9 % |

| The slowest scenes | before | now |
|---|--:|--:|
| Sonic Spinball | 17.3 | 15.4 |
| Mortal Kombat | 16.7 | 13.5 |
| Mortal Kombat II | 15.3 | 12.2 |
| Mortal Kombat 3 | 14.9 | 12.2 |
| Shadowrun | 14.6 | 11.1 |
| After Burner II | 13.5 | 10.8 |

Every one of the 114 scenes gains, the least 4 %.  Frames over 16.6 ms: 15 of 760
before, 4 now; in the new scenes 10 of 380 before, 1 now.  The
functions alone gave 7 to 10 % in the mean of all scenes, the data about 4 % more.

Measured on a console, player and core together: a fight in Mortal Kombat with
the build before (6823 frames) and with this order (5130 frames).  Two different
fights, so not an exact comparison:

| | before | now |
|---|--:|--:|
| half of the frames take at most | 12.1 ms | 10.1 ms |
| 95 % | 17.4 ms | 14.1 ms |
| 99 % | 19.1 ms | 16.4 ms |
| frames that took longer than a picture | 7.6 % | 0.8 % |

Tried and not kept:

- `cz80.o` with `-Os` (its one big function is 24.7 KB instead of 29.5): with an order of its
  own (functions only) 1 % less time on average than `-O3` with its own, but
  Burning Force got 3 to 4 % slower than before, which no game does with `-O3`.
- Sorting the sprites only when something changed them, and no call for a write
  to a line that is drawn already: bit-exact, but only 9 black frames of NBA Jam
  between title and game gain (24 to 18 ms), 0.1 % in the mean of 19 scenes.  It is
  on the branch `claude/genesis-fast-sync`.

Memory: 8 KiB more for the player, for the gaps in `.bss`.

Gates: `test/gate.sh`: **GATES PASS**, 17 cartridges.  39 commercial games, 3000
frames from power-on with random buttons: pictures and sound equal to the core
before in all of them.  Device frogbench: 0 rdhwr, r2scan clean (ins=6, the 0002
sites).  The archive did not change (sha256 `ec38cb8858fc94ed...`); device
frogbench 3067384 bytes `c9f40f29811e302f...`, qemu frogbench `c6ecd29ed9bea693...`.
