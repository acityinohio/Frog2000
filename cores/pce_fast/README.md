# Beetle PCE Fast (PC Engine, TurboGrafx-16): a candidate

Not on the card yet: no player, launcher or list of cores names it. This directory builds the core and measures it.

Pinned beetle-pce-fast-libretro `2e08e70f` (GPL-2.0-or-later), then `patches/*.patch` in name order. Flags: `core_flags O2`.
It is plain C, with floating point only while it starts. Only card games (HuCards) are meant.

## What changed

| Patch | Define | Change |
|---|---|---|
| 0001 | `FROGOS_LAZY_TILES` (on) | A write to video memory only marks a line of a character; its pixels are made when it is drawn. Bit-exact. |
| 0002 | `FROGOS_MIX_RUNS` (on) | Background and sprites are mixed four pixels at a time where no sprite is. Bit-exact. |

Without the defines (`BASELINE=1`) `vdc.o` is the same byte for byte as from the untouched source.

## Speed

Milliseconds for a frame, **from the model** (docs/hardware.md; 150 frames, mean of 16 places in the cache). **Nothing here was
measured on a console.** It is the core alone: picture, sound and card need the rest of the 16.6 ms, so the aim is less than 12.

| Program | What it asks for | Before: mean / worst | Now: mean / worst |
|---|---|---|---|
| tutorial7 | scrolling map, one sprite | 7.3 / 7.3 | 6.8 / 6.8 |
| promotion | scrolling, a few sprites | 8.0 / 8.0 | 7.4 / 7.5 |
| shmup | background, some sprites | 8.8 / 9.2 | 8.3 / 8.6 |
| sample3 | polygons, drawn by the program | 12.4 / 16.2 | 10.0 / 12.4 |
| sample2 | polygons | 14.0 / 17.7 | 11.8 / 13.9 |
| sample | polygons | 15.3 / 17.8 | 12.6 / 14.5 |
| busy | our own: 64 large sprites, six voices, a full background | 14.0 / 14.2 | 14.1 / 14.3 |

- The first three have no sound, so a real game costs more than they do. `busy` has it; its six voices are about 0.4 of 3.9
  million instructions.
- `-O3` and `-Os` did not help enough: `busy` 13.7 and 13.9, `sample` 15.3 and 18.2 (before the patches).
- Where the instructions of `busy` went before the patches: processor 35 %, sprites 24 %, putting a line together 22 %, sound about 9 %,
  background 5 %. The cache misses cost about half of its time.

What could come next: the sprites (`DrawSprites`), memory access of the processor without a call for RAM and card, and the
order of the functions in the cache, as the other cores have it.

**The other core that was tried:** PCE-Go (retro-go `4ced1206`, GPL-2.0), with a small wrapper that is not in the
repository. `busy` 9.9, `shmup` 7.3, `sample` 8.5 ms (at frame 200, so only roughly comparable). It has 256 fixed colours
instead of 512, and its source says itself that sprites behind others are wrong and that sampled sound is a guess. It does not
meet the goal "the same picture and sound".

## Build and measure

```
tools/pr-qemu.sh                                     # once
sh cores/pce_fast/build.sh                           # build/out/cores/pce_fast.a, frogbench-pce_fast-frog2000
BASELINE=1 sh cores/pce_fast/build.sh                # build/out/cores/pce_fast-base.a
python3 cores/pce_fast/test/core.py cost build/out/cores/pce_fast.a ROM...
python3 cores/pce_fast/test/core.py same build/out/cores/pce_fast-base.a build/out/cores/pce_fast.a ROM...
```

`same` compares 1500 frames with each of two scripts of buttons: pictures, sound, memory, states, and a state of the old core in
both. The two patches passed it on 14 programs. It is a tool and not a gate yet: it has no mutants.

## Programs

None of them is in the repository.

| Program | From | Licence |
|---|---|---|
| sample, sample2, sample3 | github.com/yhzmr442/P.C.Engine `353d8856`, the `.pce` files | GPL-3.0 |
| shmup, promotion | github.com/pce-devel/huc `0230c172`, `examples/huc` | examples of the HuC kit, see its LICENSE |
| tutorial7, multiblk, scroll | the same, `examples/hucc` | the same |
| bg_*, sprite, cr_byr_bxr_latching_test, loading_screen | github.com/rgalland/PCEngine_TestRoms `1b2d56c2` | none named: only for looking |
| busy | `test/busy.c` here | MIT |

HuC builds with `mkdir bin; make -C src`. For `busy.pce` copy `busy.c` into `examples/huc/shmup` and run there:

```
PCE_INCLUDE=../../../include/huc PCE_PCEAS=../../../bin/pceas ../../../bin/huc -fsigned-char -msmall -fno-recursive busy.c
```
