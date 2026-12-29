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
| miniplanets_remix_rev04 | 8.41 | 7.34 | -13% |
| dragons_castle_witch | 7.59 | 6.67 | -12% |
| sgdk_cube3d | 6.78 | 6.14 | -10% |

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

## I-cache order (round 4, performance pass 4, lever P5.5)

`build.sh` installs `layout/picodrive.order` as `$OUT/cores/picodrive.order`;
`bench/link-frogbench.sh` and `player/build.sh` pass it to ld as
`--section-ordering-file`.  It only moves input sections: the archive is
unchanged.  (Patch 0004 came later. It changes one function and keeps its size: in
the device frogbench every other function has the address it had before.)  `ORDER=FILE ./build.sh` uses
another order, `ORDER=` none; BASELINE and VARIANT builds have none unless
ORDER is given.

Made with `../snes9x2005/layout/icopt/mkicorder.sh` (`CORE=picodrive
DEVBIN=<pinned device frogbench of the same archive>`, seed 12 of 11 12, 5000
iterations) on Vectorman, Sonic 2 and Ghouls'n Ghosts (10
windows of 6 frames in frames 601-2400, weight 1 each).  The offsets are
absolute: the first unit, `DrawLayer.constprop.0`, lands at 0x14e4 mod 8192
in the device link, which `bench/layout/picodrive-frog2000.pins` keeps (its
core `.text` anchor); any change to the code needs a new order and re-pin.

Gates: frogbench video and audio hash of every Genesis job of the perf job
list (3 homebrew, 3 commercial ROMs from power-on, 600 + 1800 frames) equal
to the card's; the qemu player's bench hash equal to headless (Vectorman,
Sonic 2); device frogbench and player: 0 rdhwr, r2scan clean (ins=6, the
0002 sites).

Speed (4-term device model, ms per frame, 300 frames; estimates, not device
measurements; model error 7.7% rms per frame, and the I-miss term is the least
certain one: on gpSP Aria of Sorrow the device realised about two thirds of a
predicted I-miss change):

| Workload | headless before -> after | in-player change (player link ordered, not pinned) |
|---|--:|--:|
| Vectorman | 9.78 -> 8.21 (-16.1%) | -1.45 ms |
| Ghouls'n Ghosts | 4.89 -> 4.38 (-10.4%) | -0.42 ms |
| Sonic 2 | 6.36 -> 6.06 (-4.7%) | -0.25 ms |
| homebrew (3 ROMs) | -0.5% to -5.7% | |

Nearly all of it is I-misses: Vectorman 16.3 K -> 5.6 K per frame (a fully
associative cache of the same size takes 5.3 K), Ghouls 5.6 K -> 2.1 K,
Sonic 2 6.0 K -> 3.8 K.
