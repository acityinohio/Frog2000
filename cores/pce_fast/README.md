# Beetle PCE Fast (PC Engine, TurboGrafx-16): a candidate

Not on the card yet: no player, launcher or list of cores names it. This directory builds the core and measures it.

Pinned beetle-pce-fast-libretro `2e08e70f` (GPL-2.0-or-later), then `patches/*.patch` in name order. Flags: `core_flags O2`, the
processor (`huc6280.c`) with `-Os`: its main function is then 20 KB instead of 42, and the instruction cache has 16.
It is plain C, with floating point only while it starts. Only card games (HuCards) are meant.

## What changed

| Patch | Define | Change |
|---|---|---|
| 0001 | `FROGOS_LAZY_TILES` (on) | A write to video memory only marks a line of a character; its pixels are made when it is drawn. Bit-exact. |
| 0002 | `FROGOS_MIX_RUNS` (on) | Background and sprites are mixed four pixels at a time where no sprite is or where all are in front. Bit-exact. |
| 0003 | `FROGOS_DIRECT_MEM` (on) | The processor reads and writes ROM and RAM without a call through a table. Bit-exact. |
| 0004 | `FROGOS_SPRITES` (on) | A line looks only at the sprites that are on it, and draws them four pixels at a time. Bit-exact. |

With `BASELINE=1` (no defines, `-O2` for all) `vdc.o`, `huc6280.o` and `libretro.o` are the same byte for byte as from the
untouched source.

## Speed

Milliseconds for a frame, **from the model** (docs/hardware.md; 150 frames, mean of 16 places in the cache). **Nothing here was
measured on a console.** It is the core alone: picture, sound and card need the rest of the 16.6 ms, so the aim is less than 12.

| Program | What it asks for | Before: mean / worst | Now: mean / worst |
|---|---|---|---|
| tutorial7 | scrolling map, one sprite | 7.3 / 7.3 | 6.4 / 6.4 |
| promotion | scrolling, a few sprites | 8.0 / 8.0 | 7.0 / 7.0 |
| shmup | background, some sprites | 8.8 / 9.2 | 7.7 / 7.9 |
| sample3 | polygons, drawn by the program | 12.4 / 16.2 | 9.1 / 11.3 |
| sample2 | polygons | 14.0 / 17.7 | 10.8 / 13.3 |
| sample | polygons | 15.3 / 17.8 | 11.8 / 13.6 |
| busy | our own: 64 large sprites, six voices, a full background | 14.0 / 14.2 | 12.7 / 12.9 |

- The first three have no sound, so a real game costs more than they do. `busy` has it: about a tenth of its instructions.
- Its tiles are random numbers, which is harder for the sprites and the mixing than real pictures are.
- Cache misses are about 40 % of the time of `busy`.
- Tried without a gain: `-O3` and `-Os` for everything, `-O1` for the processor, and two sprite pixels in one store.

What could come next: the order of the functions in the cache, as the other cores have it (only useful with the player's own
link), and the work that the processor does around every instruction (`FixPC_PC`, the delays of interrupts).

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
both. The four patches passed it on 14 programs.

## The gate

```
sh cores/pce_fast/test/gate.sh                       # builds both cores and compares them, 40 seconds
sh cores/pce_fast/test/gate.sh --mutants             # also 18 mistakes made on purpose, 4 minutes
ROMS="a.pce b.pce" sh cores/pce_fast/test/gate.sh    # with games too
```

The free programs miss mistakes: of four made on purpose they showed two. So `test/carts.py` makes five programs of our own, which
do at random what the patches could get wrong, 1500 frames each. What they read, the flags of the processor and the interrupts
decide what they do next, so a first difference spreads to everything.

| Program | What it does | Patch |
|---|---|---|
| tiles | single words, blocks and copies inside VRAM to tiles that are on the screen; colours; scrolling; ten shapes of the picture | 0001 |
| sprites | 64 sprites of all sizes anew in every frame: turned, behind, over the edges, more than 16 on a line, sprite 0 on others, line 256 | 0002, 0004 |
| banks | all kinds of banks with all ways to read and write memory, block moves, over the end of a page and past `0xffff` | 0003 |
| populous | the same with the 32 KiB of memory of Populous | 0003 |
| sf2 | the same with 2.5 MiB and the switch of Street Fighter II | 0003 |

`test/mutations` has the 18 mistakes, at least three for each patch. All are caught, each by the program meant for it. The programs
say nothing about whether the core is like a real PC Engine: they only compare it with itself before our patches.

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
