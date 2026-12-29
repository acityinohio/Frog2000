# QuickNES (NES) for Frog2000

Stream SMALL, docs/design.md §7 and §7.3. Pinned QuickNES_Core `7848e1ac`, the
frog2k frontend patch `0001-mips-alignment`, then `patches/*.patch` in name
order. Flags: `core_flags O2` plus `-DSF2000 -DNO_UNALIGNED_ACCESS
-DFRONTEND_SUPPORTS_RGB565`, as the shipped core and frogbench's `pic-O2`.

## What changed

| Patch | Define | Change |
|---|---|---|
| 0001 | none (always on) | Converts only the presented region to RGB565, 16 px per step with paired stores, from a per-frame 256-entry table. Bit-exact. |
| 0002 | `FROGOS_AUDIO_32K` (on) | 32000 Hz output, set in the wrapper and reported through av_info. |
| 0003 | none | A repeated 8-pixel group is converted once and its words are stored again. Bit-exact. |
| 0004 | none | Unchanged rows (compared exactly against a copy of the indexed pixels) are skipped. Changed rows are converted only over their changed span. Palette-change and busy frames convert everything. Bit-exact. About 61 KB bss. |
| 0005 | none | Skips the passes of 6502 idle loops: a one-load RAM-read branch loop, or `JMP *`. Advances `clock_count` by whole passes. Bit-exact. |
| 0006 | `FROGOS_AUDIO_32K` | At 32 kHz, matches the 44.1 kHz output: the same high-pass corner, the nonlinearizer delay kept at 44.1 kHz timing, and the kernel passband at 15 kHz. |
| 0007 | `FROGOS_STATES` (on) | Save states of cartridges with four screens load, and mapper 30 has its bank in the state. Picture and sound without a state are the same. See "States". |
| 0008 | none | Background tiles that begin at a multiple of four are written in whole words: one store instead of two. 0.56 % less time a frame, from the model, over 25 scenes. Bit-exact. |

With `DEFS=` (no `FROGOS_AUDIO_32K`), all patches are bit-exact against
base in video and audio (gated on 292 ROMs, before 0007).

`.info`: `core=quicknes abi=1 rate=32000 opt=-O2 patches=... name=QuickNES
version=1.0-WIP-7848e1a channels=mono-dup defs=-DFROGOS_AUDIO_32K,-DFROGOS_STATES notes=...`.

## States

A state is a row of tagged blocks. 0007 changes two of them, only where they were empty or wrong:

- `MAPR` of mapper 30 is the last value written to the board (one byte, was empty).
- `NTAB` with four screens and CHR RAM has the third and fourth screen (was the first 2 KiB of the patterns).

All other states are the same byte for byte. What happens to a state from an older card:

| Cartridge | Older state |
|---|---|
| two screens | loads as before (mapper 30: in bank 0, as before) |
| four screens, CHR ROM | was refused, loads now |
| four screens, CHR RAM | was refused, loads now, but the third and fourth screen are wrong until the game draws them |
| four screens, mapper 30 | stays refused: the bank is missing, the game would crash |

An older card takes the new states of the cartridges whose states it could load before.

QuickNES has 8 KiB of CHR RAM; boards with mapper 30 can have 32 KiB in four banks. The bank bits are in the state,
but all four banks are the same memory. In 4000 frames with random buttons neither Black Box Challenge nor Babel Blox
chose another bank than the first.

## Build

```
cd cores/quicknes
BASELINE=1 ./build.sh        # $OUT/cores/quicknes-base.a, frogbench-quicknes-base
./build.sh                   # $OUT/cores/quicknes.a/.info/.flags, frogbench-quicknes-frog2000
VARIANT=nodef DEFS= ./build.sh                    # all patches, 44.1 kHz
VARIANT=p3 PATCHES="0001 0002 0003" ./build.sh    # a prefix of the series
```

The frogbench binaries are linked by `bench/link-frogbench.sh`, which
runs `audit.sh` on the device binary. The build fails on a warning in Frog2000
code.

## Gates

The ROM list is the bench NES ROMs plus every `.nes` in
christopherpow/nes-test-roms @95d8f621. Clone it into
`build/ext/nes-test-roms`; ROMs are never copied into the repo.
`test/roms.sh` builds the list.

```
JOBS=4 FRAMES=1500 test/gate.sh quicknes-frog2000 quicknes-base              # video hash + audio corr >= 0.99
JOBS=4 FRAMES=1500 AUDIO=none VARS=quicknes_use_overscan_h=enabled \
    test/gate.sh quicknes-frog2000 quicknes-base                             # Frog2000 option set (256x224)
JOBS=4 FRAMES=1500 AUDIO=hash test/gate.sh quicknes-nodef quicknes-base    # bit-exact without 32K
```

After a change to states or mappers also:

```
test/states.sh --mutants                     # our own cartridges, against the core without 0007; about a minute
ROMS=$(test/roms.sh) test/states.sh          # and every ROM of the list; some minutes
```

Results go to `$OUT/small/quicknes/gate-*.txt`. `test/qnstress.c` adds
runtime option and palette changes, AV-enable gaps and savestates.

Known harness limits:
- `audiocorr.py` rounds the resampled length, which under-reports correlation
  by a little. This is conservative.
- gate.sh takes the rate from `.info` and does not cross-check av_info.

## Speed

Milliseconds for a frame, **from the model** (`tools/qbench.sh`, warmup 300,
600 frames, the core alone), base to Frog2000:

| ROM | Base | Frog2000 | Change |
|---|--:|--:|--:|
| thwaite | 3.44 | 1.76 | -49% |
| super_tilt_bro | 3.33 | 1.52 | -54% |

What each choice saves, from the model with loads and stores apart (docs/hardware.md):
17 free games, 32 scenes of 120 frames each, the mean of 16 places in the
cache. The error is that of the mean over the places.

| Build | Change of the time | From scene to scene |
|---|--:|--:|
| all of it, shipped | 2.87 ms | |
| without 0003 | +8.2 % (0.1) | +2 to +11 % |
| without 0004 | -0.5 % (0.1) | -7 to +5 % |
| without 0005 | +13.3 % (0.1) | -2 to +21 % |
| `-Os` for `-O2` | +1.1 % (0.1) | 0 to +5 % |
| `-O3` for `-O2` | -0.7 % (0.1) | -1.2 to +0.4 % |

Whether 0004 helps is open. It saves a sixth of the instructions and half of the
stores that miss, but adds half as many loads that miss. The model does not know well
what a store costs: with 28 cycles the core is 9 % faster without 0004, with 102
it is 7 % slower, and the three costs of `tools/costmodel.sh` say 18 % slower.
Only a measurement on a console can decide it.

There is no order file for this core: all its instruction misses together cost
about 0.2 ms a frame.
