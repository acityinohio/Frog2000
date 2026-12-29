# Gambatte (GB/GBC) for Frog2000

Stream SMALL, docs/design.md §7 and §7.3. Pinned gambatte-libretro `9b3b5e3c`, the
frog2k frontend patch `0001-single-gb-instance-accessor`, then
`patches/*.patch` in name order. Flags: `core_flags O2` (common.sh), as the
shipped core and frogbench's `pic-O2`.

## What changed

Every change is behind its own define. With every define off, the patched tree
builds an archive byte-identical to `gambatte-base.a`.

| Patch | Define | Default | Change |
|---|---|---|---|
| 0001 | `FROGOS_MONO_AUDIO` | on | One sinc blipper fed with (L+R)>>1, output duplicated to L=R. Exact because every channel level is a multiple of 64. |
| 0002 | `FROGOS_FAST_AUDIO` | on | PSG delta buffer pushed straight into the blipper (no prefix sum and rescan). Needs MONO_AUDIO (`#error` otherwise). |
| 0003 | `FROGOS_CC_MEMO` | on | Memoised `gbcToRgb32` for the accurate GBC colour correction (64 KiB + 4 KiB bss). |
| 0004 | `FROGOS_SPARSE_AUDIO` | on | Dirty bitmap over the PSG buffer: no per-frame 35k-word memset and zero scan. Needs FAST_AUDIO. |
| 0005 | `FROGOS_PPU_COPY` | on | Aligned word copies in the DMG/CGB BG tile fast paths. |
| 0006 | `FROGOS_LAZY_BGEXP` | **off** | BG palette expansion rebuilt once before use. Bit-exact, but below the 3% bar (-0.4%, see "Speed"). |
| 0007 | `FROGOS_CC_GAMMA_TAB` | on | 32-entry table for the per-channel gamma expansion of the colour correction. |
| 0008 | `FROGOS_CLEAR_STATE` | on | The structure behind a save state begins as zeros. Without it a state holds a few bytes that nobody set (`dmgpal`, `huc3ram` and others, by type of cartridge), and a HuC3 game starts with its chip at random. |

`.info`: `core=gambatte abi=1 rate=32768 opt=-O2 patches=... name=Gambatte
version=v0.5.0-9b3b5e3 channels=mono-dup defs=... notes=...`. The rate is
2097152 Hz / 64. The `gambatte_audio_resampler=cc` path stays stereo.

## Build

```
cd cores/gambatte
BASELINE=1 ./build.sh        # $OUT/cores/gambatte-base.a, frogbench-gambatte-base
./build.sh                   # $OUT/cores/gambatte.a/.info/.flags, frogbench-gambatte-frog2000
VARIANT=name [DEFS="-D..."] [PATCHES="0001 0003"] [BASE_PATCHES=1] [NOBENCH=1] ./build.sh
```

The frogbench binaries are linked by `bench/link-frogbench.sh`
(`$OUT/bench/{qemu,device}/frogbench-gambatte-{frog2000,base}`), which runs
`audit.sh` on the device binary. The build fails on any compiler warning.

## Gates

`test/gates.sh NEW REF MODE` checks two things, with option sets "none" and
the docs/design.md §6.9 Frog2000 options:

- The frogbench video hash is identical (warmup 300 + 1200 frames).
- The mono gate: NEW's audio equals (L+R)/2 of the base stereo within ±1 LSB,
  with L=R and the same length (gbdump + monocmp over 1500 frames).

Results go to `$OUT/small/gates-NEW-vs-REF[-TAG].txt`.

```
R=build/roms
E=build/ext
ROMS="$(ls $R/gb/* $R/gbc/*)" TAG=bench test/gates.sh gambatte gambatte-base mono
ROMS="$(ls $R/gb/* $R/gbc/*)" TAG=cc OPTSETS=cc test/gates.sh gambatte gambatte-base mono
ROMS="$(ls $E/acid/*.gb* $E/mealybug-roms/*.gb)" TAG=video FB=0 test/gates.sh gambatte gambatte-base mono
ROMS="$(find $E/gb-test-roms \( -iname '*.gb' -o -iname '*.gbc' \) | sort)" TAG=blargg FB=0 test/gates.sh gambatte gambatte-base mono
test/wcheck.sh gambatte gambatte-base     # -Wall -Wextra: no new warnings
test/xgates.sh gambatte gambatte-base     # savestates, long runs, stress ROMs (test/mksnd.py)
test/stgate.sh gambatte gambatte-base     # every byte of a state is set; old and new states load both ways
test/stmut.sh                             # the mistakes that stgate.sh must catch (test/mutations)
```

Test ROMs are fetched into `build/ext` (gb-test-roms,
mealybug-tearoom-tests, acid). They are never copied into the repo. Games
that read the wall clock through the MBC3 RTC give a different hash on every
run, base included. For those, run with `LD_PRELOAD` of `test/fixedtime.c`
built for the host.

## I-cache order

Round 4, performance pass 1 (lever P1.6).  `build.sh` installs
`layout/gambatte.order` as `$OUT/cores/gambatte.order`;
`bench/link-frogbench.sh` and `player/build.sh` pass it to ld as
`--section-ordering-file`.  It only moves input sections: the archive is
byte-identical to the round-3 card's (`74b7247`).  `ORDER=FILE sh
build.sh` uses another order, `ORDER=` none; BASELINE and VARIANT builds
have none unless ORDER is given.

Made with `../snes9x2005/layout/icopt/mkicorder.sh` (`CORE=gambatte
FIRST=CPU::process DEVBIN=<device frogbench>`, seed 11 of 11 12, 5000
iterations) on Shantae, Pokemon Red and Link's Awakening DX, weight 1.
The offsets are absolute: `CPU::process` lands at 0x1f9c mod 8192 in the
device link, which `bench/layout/gambatte-frog2000.pins` keeps.

Gates: the qemu twin and the device link hash as the card on every
homebrew and user ROM job from power-on (7/7); the player bench hash
equals the headless one (tobu).

Speed (4-term device model, ms per frame, device placement; estimates,
model error 7.7% rms):

| Workload | headless card -> ordered | in-player card -> ordered |
|---|--:|--:|
| Shantae | 11.27 -> 9.04 | 10.78 -> 9.18 |
| Pokemon Red | 2.48 -> 2.07 | 2.50 -> 2.08 |
| Link's Awakening DX | 2.47 -> 2.04 | 2.43 -> 2.06 |

## Speed

Milliseconds for a frame, **from the model** (`tools/qbench.sh`, warmup 300,
600 frames, the core alone), base to Frog2000:

| ROM | Base | Frog2000 | Change |
|---|--:|--:|--:|
| ucity | 3.94 | 1.47 | -63% |
| tobu | 4.06 | 1.60 | -61% |
| tobudx | 4.35 | 1.93 | -56% |
| libbet | 4.76 | 2.27 | -52% |

What each choice saves, from the model with loads and stores apart (docs/hardware.md):
16 free games, two scenes of 120 frames each, the mean of 16 places in the
cache, without the section order. The error is that of the mean over the places.

| Build | Change of the time | From scene to scene |
|---|--:|--:|
| all of it, shipped | 3.14 ms | |
| without `FROGOS_CC_MEMO` | +2.6 % (0.1) | -0.3 to +41 % |
| without `FROGOS_SPARSE_AUDIO` | +11.7 % (0.6) | +3.9 to +17 % |
| without `FROGOS_PPU_COPY` | +4.6 % (1.5) | +0.7 to +11 % |
| without `FROGOS_CC_GAMMA_TAB` | +0.4 % (0.1) | -0.3 to +7 % |
| with `FROGOS_LAZY_BGEXP` | -0.4 % (0.8) | -2.3 to +1.0 % |
| `-Os` for `-O2` | +10.7 % (2.4) | +4 to +30 % |
| `-O3` for `-O2` | -3.4 % (2.4) | -8 to +1.7 % |
