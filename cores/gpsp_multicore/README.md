# gpSP multicore for Frog2000 (stream GBA)

gpSP multicore (tzubertowski/gpsp_multicore @ `63dd94953c27bb2664872331bbc7f212a088db4b`,
frog2k's pin) for the Data Frog SF2000 (HC15xx: MIPS32r1 LE, 918 MHz,
soft-float, ext/ins but no seb/seh/wsbh/rdhwr/synci, rotr acts as srl;
16 KiB 2-way I/D caches with 16-byte lines; static-PIE userspace on NOMMU
Linux).  docs/design.md §7, §7.2 and §10 give the contract; this file says what
ships, why, and how to rebuild and re-verify it.

The bar is **bit-exactness against the core frog2k ships** (the "base":
frog2k's two patches only, byte-identical to frog2k's own archive): the
same video on every frame of every ROM we have and the same audio, except
where a change is meant to alter output (G1 drops the splash, so frames
come 360 earlier; G9 adds the silence the base failed to produce) or repairs a
fault of the base (0009, 0011, 0012) or of our own patches (0013).  No ROM
or firmware is in this directory; the Frog2000 gate ROMs are assembled from
`test/roms/*.S` into `$OUT/gba/roms`.

`$OUT` is `build/out` unless
`FROG2000_OUT` is set (`../common.sh`).

## Shipped configuration

| | |
|---|---|
| Archive | `$OUT/cores/gpsp_multicore.a` (+ `.info`, `.flags`) |
| Patches | frog2k's `gpsp-mips-validate`, `gpsp-mips-pic`, then `patches/0001`..`0013` in name order |
| Defines (`FROG2000_DEFS`) | `-DFROGOS_NO_SPLASH -DMIPS_HAS_EXT_INS -DFROGOS_IBCACHE -DFROGOS_INLINE_MEM -DFROGOS_SOUND_RING -DFROGOS_SMC_BLOCKS -DFROGOS_MERGE_RUNS -DFROGOS_BIOS_READ -DFROGOS_FADE_LINE -DFROGOS_CART_END -DFROGOS_DIRECT_SOUND -DFROGOS_EXTINS_SAFE` (G8 on , `G8=0` builds without it; `FROGOS_MERGE_RUNS` on since round 4 perf pass 4) |
| Base flags | frog2k's make line: core Makefile, `platform=unix STATIC_LINKING=1 HAVE_DYNAREC=1 CPU_ARCH=mips MMAP_JIT_CACHE=1 SF2000=1`, frog2k's `MUFROG_CORE_CFLAGS` + gpSP extra flags (`-DSF2000 ... -DSF2000_OPTIMIZATION_LEVEL=2`); the Makefile appends `-O3` to every file, but `video.o` gets `VIDEO_OPT` ("Slow scenes") |
| State ABI | `0x00010004` (`GBA_STATE_VERSION`, unchanged) |
| Sample rate | 22050 Hz |
| frogbench | `$OUT/bench/qemu/frogbench-gpsp_multicore-frog2000`, `$OUT/bench/device/frogbench-gpsp_multicore-frog2000` |

Build (G8 default; ccache, whose outputs equal `CCACHE=0`'s):

| File | Bytes | sha256 |
|---|---|---|
| `gpsp_multicore.a` | 1579258 | `535eb0a5d2eb47f7ee8f53d59a6070066d2a5518fc2d41ccac9032e9f1bcae32` (= the `gpsp_multicore-g8.a` of an earlier version) |
| `frogbench-gpsp_multicore-frog2000` (device) | 2360540 | `f31cf73fa387db7d671bf130dd3c6d5b4e71d98c2b41549fde1877e7ae1f42a2` (= the `frogbench-gpsp_multicore-g8` the SF2000 ran) |
| `frogbench-gpsp_multicore-frog2000` (qemu) | | `f038171c0d51a8aac27fd69c26c9e6e6b28eda28125d8a25de001f3695e86a89` |
| `gpsp_multicore-nog8.a` (`G8=0`) | 1573010 | `cbb3eb9a20eb088c0b7df26a711acbcf6dad203073c5293d59c4d0bb35ec8fd4` (= the earlier default) |
| `frogbench-gpsp_multicore-nog8` (device) | 2356148 | `84fc1a4bed719ab8d19c4e3ad1ac840c6859e1e6ad830ba6f0614be2cbd07d37` |
| `gpsp_multicore-base.a` (= frog2k's archive, all 17 objects) | 1567774 | `b746abe21c517d658d4557daddfd7cba6f1828cb6b4b9aed7eb0ae29a6badd44` |
| `gpsp_multicore-g9ref.a` (base + 0007) | 1567830 | `9897d480af54f9468615d9e85b49694af55d2117f9131f5077b313fde06a580f` |

The non-G8 build without `-DFROGOS_SOUND_RING` is byte-identical to the
G1-G6 archive gated before G9 (`029b4e9d...`); with it only `sound.o`
differs (also between base and g9ref).

## Patch series

gpSP is GPL-2.0-or-later and so are the patches; our scripts are MIT.  Every
patch header documents the change, its gate and its residual risks.
Patches with a define are inert without it; checked byte for byte for
0001 and 0003 (archive identical to the base), 0006 and 0007 (archive
identical to the build without the patch).

| Patch | Item | Define (default) | What |
|---|---|---|---|
| `0001-frog2000-no-splash` | G1 | `FROGOS_NO_SPLASH` (**on**) | No 360-frame splash.  The 360 slices of guest code that run during the splash are still run (invisibly), so the game reaches the same state: every frame equals the base's frame 360 later.  `FROGOS_NO_SPLASH_SLICES` (off) drops them as upstream gpSP does; not bit-exact. |
| `0002-frog2000-stats` | G2 | none (always) | `frogcore_stats()` counters: full RAM-TC flushes by reason, ROM flushes, DMA onto code, cacheflush calls and bytes, blocks translated.  Write-only; frogbench and the player print them as `core_stats`. |
| `0003-frog2000-hc15xx-extins` | G3 | `MIPS_HAS_EXT_INS` (**on**) | Splits `MIPS_HAS_R2_INSTS`: ext/ins in the emitter (insert/extract bits, double_byte, align, palette_convert) and in `mips_stub.S`'s flag collapse/extract; seb/seh/wsbh/rotr/synci stay off. |
| `0004-frog2000-ibcache` | G5 | `FROGOS_IBCACHE` (**on**) | Indirect branches probe a 1024-entry direct-mapped target cache in the stub before the C block lookup.  No return-address stack (it cannot cost fewer instructions than the probe; hit rates 96.7% / 99.3%). |
| `0005-frog2000-inline-mem` | G6 | `FROGOS_INLINE_MEM` (**on**) | Loads/stores whose region is predicted at translation time run that region's stub body inline (same masks, mirrors, alignment, SMC tag test, OAM_UPDATED, byte doubling), the unchanged stub call otherwise; ARM ROM literal loads folded (except the RTC GPIO words). |
| `0006-frog2000-smc-blocks` | G8 | `FROGOS_SMC_BLOCKS` (**on** , `G8=0` off) | SMC flushes keep translated code as generations and revive unchanged blocks.  Parked until the SF2000 benchmark showed it bit-exact on all 6 GBA ROMs and Golden Sun 112.6% -> 179.9% (others -0.7% to -5%).  See `G8-NOTES.md`. |
| `0007-frog2000-sound-ring` | G9 | `FROGOS_SOUND_RING` (**on**) | Fixes the missing audio of Voxelburg (and of every ROM that keeps sound off): see below. |
| `0008-frog2000-merge-runs` | P5.1 | `FROGOS_MERGE_RUNS` (**on**, round 4 perf pass 4) | `merge_blend` / `merge_brightness` store the previous pixel's output for a source word equal to the previous one (the output is a pure function of the word and of the call's constants). No sentinel: the kept word starts as the complement of the first. `FROGOS_MERGE_RUNS_SELFTEST` computes every pixel anyway and aborts on a difference. See "Round 4, performance pass 4". |
| `0009-frog2000-bios-read` | | `FROGOS_BIOS_READ` (**on**) | A program outside the BIOS that reads it gets the last word the BIOS fetched: one after the start, one in an interrupt handler, one after an interrupt, one after a SWI. The base sets the last two too early, so a SWI in an interrupt handler left the wrong one, and Super Mario Advance crashed when "Mario Bros." was chosen. Not bit-exact for a program that reads the BIOS; see "Gates". |
| `0010-frog2000-fade-line` | | `FROGOS_FADE_LINE` (**on**) | A fade (the picture gets brighter or darker) wrote the palette numbers of each line into the picture and read them back from there. The console brings no line into the data cache when it is written, so they came back from memory. Now they are in a line of their own that stays in the cache. Same pixels. |
| `0011-frog2000-cart-end` | | `FROGOS_CART_END` (**on**) | A read behind the end of the cartridge gives the address that is still on the bus, as on a GBA, not the start of the ROM again.  A 1 MiB ROM is still repeated (the NES Classics look for that).  Not bit-exact for a program that reads there; see "Behind the end of the cartridge". |
| `0012-frog2000-direct-sound` | | `FROGOS_DIRECT_SOUND` (**on**) | Sampled sound at its full level (a missing pair of brackets in the handheld fork shifted the sample itself away), and square and noise channels that start with volume 0 run.  Only sound changes; see "The level of the sound". |
| `0013-frog2000-extins-safe` | | `FROGOS_EXTINS_SAFE` (**on**) | Two places in which the console's processor could mix up a register behind an `ext` or `ins` of 0003: MSR CPSR could lose the carry, ADDS and CMN with RRX could give a wrong V flag.  See "Flags that the console's processor mixed up". |

Not done: **G4** (translator at `-O2 -fno-jump-tables`): bit-exact but not
faster under qemu (instructions up on every ROM, modelled cycles within
layout noise), so the translator stays `-O3` (`TRANSLATOR_OPT=` reproduces the
A/B).  **G7** (event scheduler): not attempted.

### G9: Voxelburg's zero audio

Device run 4 shows multicore giving Voxelburg `audio_frames=0` (job 17)
where gpSP 1.1 gives 822681 frames of silence (job 18; its audio hash is
the hash of 822681 all-zero frames).  Voxelburg is a silent game: it keeps
SOUNDCNT_X's master enable off.  Multicore has an SF2000-only early return
in `update_gbc_sound` (sound.c) for "master off and no channel active" that
also skipped advancing `gbc_sound_buffer_index`, the sample ring's write
position, which `sound_read_samples` uses as the number of samples ready.
So no samples at all came out while sound was off: a silent game delivered
no audio stream (a frontend that paces by audio has nothing to pace by),
and a game that switches sound off and on again lost the gap.  That is a
core bug, not the game: upstream (non-SF2000) multicore and gpSP keep the
ring running.  With `FROGOS_SOUND_RING` the early return is compiled out;
the full path then renders nothing (`sound_on` is 0 whenever the master bit
is clear) and only advances the ring.

Effect, base vs base+0007 (`test/g9check.sh`, hc15xx, every ROM):
video identical on every frame; Voxelburg 752863 frames of silence instead
of none (W600 N1800, the frogbench window); every jsmolka and gate ROM about
199098 frames of silence instead of none (900 frames); Tigermoth the same
stream plus 547 silent frames at frame ~77 after the splash, where the game
has sound off for about 1.5 video frames.  Voxelburg's samples are all zero
because the game plays nothing; "non-zero audio" here means a non-empty
stream at the output rate, which is what gpSP 1.1 produces.  Device
benchmark hashes change accordingly: audio hashes of Frog2000 jobs do not
match multicore baseline jobs (video hashes are only offset by G1).

## Gates

All gates run under the hc15xx qemu-user model (next section) through
`qemu-mipsel-gate`, which pins the guest wall clock to 0, steps the
monotonic clock and empties the environment, so every run is reproducible
to the instruction on any host and day.

`test/gate.sh NAME` (docs/design.md §7.2 (b)(c)(d) plus cache maintenance):

1. `test/hashes.sh NAME`: frogbench and the test driver `test/gbadrv` over
   22 ROMs on hc15xx and 24Kc (44 rows): the homebrew (tigermoth,
   voxelburg; W600 N1800), the 13 jsmolka gba-tests ROMs (900 frames; the
   driver reads the result screen) and the Frog2000 gate ROMs from
   `test/roms` (smc, smcstress, smcfill, staletag, drcfuzz-arm,
   drcfuzz-thumb, memib).  frogbench and gbadrv must agree.
2. Same ROM files as the recorded baseline (`test/baseline/*.roms.sha256`).
3. Output equal to the reference: rows equal to
   `test/baseline/gpsp_multicore-base.tsv`; for G1 builds
   `test/compare-splash.sh` (frames after the splash point and the whole
   audio stream); for G9 builds: (3a) `test/g9check.sh` base vs
   `gpsp_multicore-g9ref` (base + 0007 alone): video identical per frame,
   audio = the base's stream with only silence inserted, samples at the
   output rate; (3b) NAME vs g9ref with `AUDIO=strict compare-splash.sh`
   (identical audio streams); (3c) no completed run without audio.  Since
   0012 the sound is another one on purpose, so NAME is compared with
   `gpsp_multicore-dsref` (g9ref + 0012, `DSREF=1 build.sh`) in 3b, and 3b'
   says that dsref has every picture of g9ref and as much sound.
4. hc15xx rows equal 24Kc rows.
5. No forbidden opcode in the translation caches (`--tc-scan`, every
   frame) or in any cacheflushed range (icoh plugin), and in neither an
   `ext` or `ins` behind which the console's processor could mix up a register
   ("mixup"; it counts as forbidden).
6. No new class of JIT code executed without a cacheflush (icoh) compared
   with the base's known classes (init stubs, the in-place jal patcher).
7. `test/r2audit.sh` on the archive and the device frogbench (knows
   more instructions than `tools/audit.sh`).

Plus: `test/selftest.sh` (the tooling: baseline reproducible from an empty
cwd under another TZ/locale/environment, qemu hashes equal the SF2000's
hashes for the base core (device run 4 jobs 15 and 17), r2audit positive
control, qcost reproducible); `test/mutate.sh` (38 deliberate bugs in
`test/mutations/`, each must fail the gate, plus a no-op `control` build
that must pass it); `test/targeted.sh` (RTC GPIO
literal fold; nine reads of the BIOS, with five mutants; reads behind the
end of the cartridge, with four; the level of the sound, with six; the flags
that the console's processor mixed up, with five); `tools/audit.sh` on the device binary.

### Results (G8 default)

`TIMEOUT=3600 JOBS=2 test/gate.sh gpsp_multicore` on the G8 default:
**GATE PASS** (27 min; log copy
`$OUT/gba/gate-default.log`).

| Step | Result |
|---|---|
| 2 ROM set | same 22 ROM files |
| 3a g9ref vs base | 22 ROMs, 0 fail |
| 3b G8 default vs g9ref (splash-aware, `AUDIO=strict`) | 0 of 22 differ (video equal, audio streams identical, 885767-885768 frames); nes same-crash |
| 3c | 0 completed rows without audio |
| 4 hc15xx vs 24Kc | 22 ROMs, 0 differ |
| 5 forbidden opcodes | 0 rows |
| 6 icoh | 22 hc15xx rows, 0 new unflushed-code writers |
| 7 r2audit | archive insns=240071 ext=16 ins=16 bad=0; device frogbench insns=266602 bad=0 |

Against the old default (now `G8=0`): all 44
rows equal in args, video, audio, final frame, result, status and both
forbidden-opcode columns; only flush counters and icoh counts differ
(RAM flushes: smc 41401 -> 24, smcstress 110701 -> 44, memib 961 -> 3,
smcfill 13 -> 9, staletag 4 -> 3; revivals smc 102, smcstress 120797,
memib 36976).  Against the `G8=1` build of an earlier version (byte-identical
archive): every column equal except one icoh count (memib jit-patcher
10821620 vs 10821619: that run's frogbench path was 4 characters
shorter, `-g8` vs `-frog2000`, which moves the guest's memory layout).
`test/targeted.sh`: TARGETED PASS (rtcfold equal to the base,
g6-foldrtc caught; the mutant now built with G8).
`test/mutate.sh` now builds every g* mutant on the G8 default (before, only
g8-* had G8 and the g8-* mutants had last been gated before 0007 existed).
Rerun (`PAR=2/4 JOBS=1`): **MUTATE PASS**, 6 of 6 caught:
g8-revivebounds (staletag), g8-novbias (smcfill), g8-nocompare (memib, smc,
smcstress), g6-nosmc (4 ROMs), g9-overrun (21 ROMs, step 3b),
g5-noclearram-flush (4 ROMs + 1 icoh row).  The other 25 mutants were not
rerun on the G8 default.
Comparison of the default with `G8=0` ( hc15xx, 600 + 1800
frames, plain and `--frog2000`, tigermoth, voxelburg, smc, smcstress,
smcfill, staletag, drcfuzz-arm, drcfuzz-thumb): 16 of 16 pairs equal.

### Results (the `G8=0` build)

`TIMEOUT=3600 JOBS=2 test/gate.sh gpsp_multicore`: **GATE PASS** (44 min).

| Step | Result |
|---|---|
| 2 ROM set | same 22 ROM files |
| 3a g9ref vs base | 22 ROMs, 0 fail: video equal on every frame; Tigermoth = base + 547 silent frames (1 run); Voxelburg 752863 silent frames (base 0); every other completed ROM 199098-199099 silent frames (base 0); nes crashes identically |
| 3b final vs g9ref (splash-aware, `AUDIO=strict`) | 0 of 22 differ: video equal, audio streams identical (885767-885768 frames each); nes same-crash |
| 3c | 0 completed rows without audio |
| 4 hc15xx vs 24Kc | 22 ROMs, 0 differ |
| 5 forbidden opcodes | 0 rows |
| 6 icoh | 22 hc15xx rows, 0 new unflushed-code writers |
| 7 r2audit | archive insns=239120 ext=16 ins=16 bad=0; device frogbench insns=265651 bad=0 |

Flush counters differ from the base rows only because the window holds
360 more game frames without the splash (e.g. smc 41401 vs 24841 RAM
flushes in 900 frames).  `audit.sh`: ok, 0 rdhwr sites.  Final hashes
(frogbench, W600 N1800, hc15xx = 24Kc): Tigermoth video `612ff26899103547`
audio `b3dd3ab0c79d1217`; Voxelburg video `ccfa95f9d1d9f0ec` audio
`554aa19018e6f357` (885767 frames, all zero).

G9 mutations (`test/mutations/g9-*`): `g9-skip`, `g9-noise` are caught by
`g9check.sh` alone when built into g9ref (21 of 22 ROMs fail each);
`g9-overrun` (2 extra silent frames on Tigermoth) passes `g9check.sh`
(within its +-8 frame rate tolerance) and is caught only by 3b when it is
in the series.  `PAR=4 JOBS=1 test/mutate.sh g9-skip g9-overrun g9-noise
g6-nosmc`: **MUTATE PASS**, all four caught (g9-*: 21 of 22 ROMs differ at
3b, nes crashes either way; g6-nosmc: 4 ROMs, as before G9).

Earlier gates of G1-G6 (still valid: their code is unchanged and the
archive without G9 is byte-identical to the one they gated) were checked
with 33 more mutations: all caught except three G5/G6 test gaps listed
under open risks.

## Round 4, performance pass 4 (merge runs 0008, order retrained)

`-DFROGOS_MERGE_RUNS` (patch 0008) is now in the default `FROG2000_DEFS`
(appended last; without it the archive is still `535eb0a5`, checked).
Archive with it: 1579378 bytes, sha256 `faef8df38d36c7cb...`; device
frogbench 2490636 bytes `84777bf155c89f9e...`, qemu frogbench `88f2f6ef40d21f05...`.
The I-cache order was retrained on that archive; "Slow scenes" below has the
order and the archive of today.

Gates:
- `test/hashes.sh` table (44 rows, hc15xx and 24Kc): columns 1-8 and the flush
  counters identical to those of the version before;
  0 forbidden opcodes;
- frogbench hash and audio of two homebrew and four commercial games from
  power-on, 600 + 1800 frames: identical to the version before;
- self-test build (`FROGOS_MERGE_RUNS_SELFTEST`) on the same 6 jobs: no abort,
  hashes identical, repeats checked: Golden Sun 67.3 M, Aria of Sorrow 65.0 M,
  THPS2 28.0 M, MKSC 10.2 M, voxelburg 8.6 M, tigermoth 0;
- mutants, each changes at least one job's hash: kept word and output made
  `static` (stale across calls with new blend constants) in `merge_blend`
  (1 job) and in `merge_brightness` (3 jobs); kept word primed with the first
  word itself instead of its complement (2 jobs);
- player (qemu FROG_HOST build) bench hash equal to headless on voxelburg and
  Golden Sun; device player and frogbench: 0 rdhwr.
- known gap: no gate ROM puts two pixels
  with the same palette index but a different 0x200 flag (1st target or
  not) next to each other under a brightness effect, so a `merge_brightness`
  that compared only the low 9 bits survives (`v2-noflag`). A gate ROM for
  it (mode 0, BG0 1st target and BG1 not, the same colour in adjacent
  tiles, BLDCNT brighten, BLDY 8) needs a new row in the base table
  (`test/baseline/`).

Speed (4-term device model, ms per frame, device placement, 300 frames;
estimates, not device measurements; model error 7.7% rms per frame):

| Workload | pass 1 build | now | change |
|---|--:|--:|--:|
| Golden Sun | 8.27 | 7.87 | -4.8% |
| Aria of Sorrow | 6.75 | 6.44 | -4.5% |
| Mario Kart Super Circuit | 4.56 | 4.49 | -1.5% |
| THPS2 | 6.56 | 6.52 | -0.6% |
| voxelburg / tigermoth | 9.37 / 3.39 | 9.05 / 3.34 | -3.5% / -1.5% |

The instruction part (Golden Sun -141 K, Aria -121 K MIPS instructions per
frame) holds in any link, the player's too; the rest is the retrained order.
The player link is ordered but not pinned.

## Slow scenes: renderers with -O2, a new I-cache order

Issue 22.  45 games were run with random buttons for 7200 frames, and the two
busiest moments of each kept as states: 90 scenes.  14 of them took longer
than a frame (16.6 ms) by the model, most of it I-cache misses.  Two changes,
none in what the core computes:

- **`video.o` with `-O2 -ftree-partial-pre -fgcse-after-reload -fsplit-paths`**
  (`VIDEO_OPT` in `build.sh`; the rest stays `-O3`).  `-O3` makes copies of the
  renderers' loops, and they push the stubs and the translated code out of the
  16 KiB.  Alone, at random places of all functions (8 of them, 36 scenes):
  2.5 % less time, 5 % in the slow scenes.  `-Os` is slower, and so are `-O2`
  or `-Os` for the other files.
- **A new order** (`layout/gpsp_multicore.order`), from the 90 scenes, the slow
  ones with more weight.  The old one came from four games.
  `../snes9x2005/layout/icopt/train.sh` makes it: `lopt2.c` looks for an offset
  (address mod 8 KiB, one way of the cache) for each of the 110 functions that run.

`build.sh` installs the order as `$OUT/cores/gpsp_multicore.order`;
`bench/link-frogbench.sh` and `player/build.sh` pass it to ld as
`--section-ordering-file`.  It only moves input sections.  `ORDER=FILE sh
build.sh` uses another order, `ORDER=` none; BASELINE and VARIANT builds have
none unless ORDER is given.

**The offsets hold in every link.**  The old order reached them with the sizes
of the functions in between, so any change moved what came after: 72 bytes more
in the translator cost 3 to 4 % (model).  And the player had the core 6592
bytes away from where the order had been made for (frogbench).  Now a statement
before each function moves the location counter to its offset
(`../snes9x2005/layout/icopt/padorder.py`).  Functions that do not run fill the
gaps; 1936 bytes stay empty.  The translated code is at 0 mod 8 KiB (the
kernel gives whole powers of two).  `bench/layout/gpsp_multicore-frog2000.pins`
has the new offset of `update_gba`.

Speed (4-term device model, core alone, at the addresses of the player; ms per
frame, 20 frames of each scene.  Estimates: nothing here was measured on a
console, and the model's I-miss term is its least certain one):

| Scenes | number | before | now | change |
|---|--:|--:|--:|--:|
| the order was made from them, 12 ms and more | 31 | 16.3 | 13.6 | -16 % |
| the order was made from them, less | 59 | 8.0 | 7.8 | -3 % |
| new ones (other buttons), 12 ms and more | 16 | 15.6 | 13.2 | -15 % |
| new ones, less | 30 | 8.3 | 8.1 | -2 % |

| The slowest scenes | before | now |
|---|--:|--:|
| Puzzle Fighter 2 Turbo | 26.0 | 21.5 |
| Final Fantasy 6 Advance | 20.7 | 17.0 |
| Fire Emblem: The Sacred Stones | 19.6 | 14.9 |
| Fire Emblem | 18.2 | 15.3 |
| Final Fantasy 4 Advance | 18.0 | 13.5 |
| Tony Hawk's Pro Skater 3 | 17.7 | 16.0 |
| Final Fantasy 5 Advance | 17.3 | 13.5 |
| Tactics Ogre | 16.8 | 13.8 |
| Tony Hawk's Pro Skater 2 | 16.6 | 15.6 |

Scenes over 16.6 ms: 14 of 90 before, 4 now (Puzzle Fighter and Final Fantasy 6);
of the new ones 6 of 46 before, 2 now.

Not every scene gains: light ones lose up to 11 % (Pokemon Emerald, 6.0 to 6.6
ms) and Golden Sun lost 8 % in one scene (8.0 to 8.7 ms), because the slow ones
had more weight.  The free Tigermoth: 3.54 to 3.69 ms, Voxelburg: 3.60 to 3.60.

Archive: 1537318 bytes, sha256 `264098798e8d6ea1...`; device frogbench 2457932
bytes `b7524ff4d8f8b24f...`, qemu frogbench `76b38c2867005db6...`.  With
`VIDEO_OPT=` it is still `faef8df38d36c7cb...`.

Gates: `TIMEOUT=3600 JOBS=2 test/gate.sh gpsp_multicore`: **GATE PASS** (0 of 22
ROMs differ from the reference).  46 commercial games and the two free ones, 3000 frames from
power-on with random buttons: pictures, sound and memory equal to the archive
before in all 48 (Super Mario Advance only up to its crash in frame 448, issue
70, which is the same in both).

## Behind the end of the cartridge (0011)

`-DFROGOS_CART_END` (patch 0011) is in the default `FROG2000_DEFS`.  On a GBA
nothing answers behind the end of the ROM and the bus still holds the address:
every halfword is its own address halved (GBATEK, "GBA Unpredictable Things").
The base repeated the ROM there.  It was found with an incomplete copy of a
game, which looked for its missing half and stopped for good.  No whole game
is known that needs the patch.  libretro/gpsp had the
same fault until 2026-12-25 (6bf7f48a).  Region 0Dh is as before: gpSP answers
there as an EEPROM would.

`test/targeted.sh`: `cartend.S` (14 reads, 3 right with the old code; mutants
`cart-mirror`, `cart-page`, `cart-view`) and `cart1mib.S` (3 reads; mutant
`cart-1mib`).

## The level of the sound (0012)

`-DFROGOS_DIRECT_SOUND` (patch 0012) is in the default `FROG2000_DEFS`.  The
handheld fork changed two things in `sound.c` that lose sound:

- the line from one sample to the next lost a pair of brackets, so that the
  sample itself was shifted away and only the difference to the next one was
  left.  In 42 commercial games, 3000 frames each, the sound was 1.3 to 10
  times weaker than in libretro/gpsp (RMS; half of them 2.9 times or more);
- a square or noise channel was left alone while its volume was 0, and with it
  its clocks: a tone that fades in from 0 was never heard, and a tone with a
  length never ended for the game.

With the patch the level is that of libretro/gpsp: 15 times one second of a
game within about 1 %.  `test/targeted.sh`: `dsound.S` with
`test/soundlevel.py` (three answers of SOUNDCNT_X and eight parts of sound, 0
and 1 right with the old code; mutants `ds-brackets`, `ds-step`, `ds-right`,
`ds-square1`, `ds-square2`, `ds-noise`).

## Tests of 0011 and 0012

- 46 commercial games, 3000 frames from power-on with random buttons: the same
  pictures with 0012 as without it in all 46, and no still picture that stays.
- Cost, from the model: 600 frames of the same 46 games, mean 5.37 to 5.39 ms a
  frame (+0.4 %, the most +3.0 % in a game of 4.4 ms): the channels with volume
  0 are drawn now.
- `TIMEOUT=3600 JOBS=4 test/gate.sh gpsp_multicore`: **GATE PASS**
  (3b' and 3b: 0 of 22 ROMs differ).

## Flags that the console's processor mixed up (0013)

`-DFROGOS_EXTINS_SAFE` (patch 0013, issue 158) is in the default
`FROG2000_DEFS`.  The console's processor can give the instruction right behind
an `ext` or `ins` the result of that one in place of another register (issue
128; the rule is at the top of `tools/extins.py`).  The base has neither
instruction.  Patch 0003 brought them in, and in two places a flag of a program
could go wrong.  A GBA has no such fault, so both are repaired:

- **MSR CPSR** (`execute_store_cpsr`): a carry that was set came out clear.
  Measured on a console: these instructions alone were wrong in 187 of 240 runs, and
  the old core got the same 13 blocks of `flags.S` wrong as in the model.
  Two instructions change places, 16 bytes at four places.
- **ADDS and CMN with a second operand shifted by RRX** (code made while a game
  runs): with r14 as the first operand, written just before, V could be set by
  mistake when the two operands have different signs.  In the model it was; on a
  console the old core got both blocks of `flags.S` right in all 1,800 frames.  There
  r14 is a sum, and the `srl` between it and the `ins` writes the register that the
  `ins` changes: then the console is right (`docs/hardware.md`).  By the rule it can
  still go wrong where r14 was loaded just before, as behind a call of a C function
  that gives the registers back; nobody measured that.  RRX is now made with `sll`,
  `srl`, `or` in place of `srl`, `ins`: one instruction more.

No game is known in which either shows: 45 commercial games, 3,000 frames each
with buttons, give the same pictures and sound in the model with the fault and
without it, also with the core as it was before.  (The model makes the fault only
where no jump stands between, `tools/qemu-hc15xx/README.md`.)

One more pair looks like these and is safe: the `ext` and `ins` that turn a colour
of the palette round.  The `ins` also reads what the `ext` wrote, and then nothing
goes wrong: 0 of 240 runs on a console.

Three searches find no other place.  What each cannot see is in its header:

- `tools/extins.py`: the finished programs, all six players and the launcher.
  `tools/audit.sh` asks it about every program.
- Step 5 of the gate, kind "mixup": the code that gpSP makes while a ROM runs, also
  what never ran.  The icoh plugin reads what is flushed, at that moment;
  `--tc-scan` reads all that is there after each frame, also the stubs in front of
  the ROM cache, which are never flushed.  Both are stricter than the rule: they do
  not ask when the register was written.
- `tools/qemu-hc15xx/plugins/mixup.c`: what runs, in the order in which it runs, over
  jumps too; tried on `flags.S`.

Tests: the hc15xx model has the fault.  `test/targeted.sh`: `flags.S`, 29 blocks:
all 16 values with MSR CPSR, then MRS, a change of the mode, a return with SPSR,
an ADC, and CMN and ADDS with RRX.  Mutants, with the number of blocks that are
still right: `flags-order` (the old order, 16), `flags-odd` (16), `flags-swap`
(14), `flags-rrx` (the old RRX, 27), `flags-rrxbit` (27).  The gate's step 4 also
sees the old order (drcfuzz-arm), and the mutation `g3-palette`, an `ext` too
early in the code that turns a colour.
`TIMEOUT=3600 JOBS=4 test/gate.sh gpsp_multicore`: **GATE PASS**, 0 forbidden in the
made code of all its ROMs.

On a console (2026-12-31), `flags.S` in frogbench, `--warmup=0 --frames=1800`, one
run each: the repaired core gives `video_hash=66efd2b0183e1583`, all 29 blocks right.
The one from before gives `8baeb6b0e4e25d83`, which is what the mutant `flags-order`
gives in the model.  4.14 ms a frame before, 4.26 with the repair, in a ROM that does
nothing but write flags; the model sees no difference, and the reason was not looked
for.

## A fade does not read the picture back (0010)

`-DFROGOS_FADE_LINE` (patch 0010) is in the default `FROG2000_DEFS`.  Without
it the archive is byte for byte the one of before.  From the model with the
rule of the console for stores (`docs/hardware.md`), 136 scenes, the core
alone, ms per frame:

| | scenes | before | with 0010 |
|---|--:|--:|--:|
| with a fade (0.2 ms or more less) | 18 | 12.0 | 11.2 |
| the others | 118 | 9.99 | 9.97 |

The most is 1.5 ms (8.6 to 7.1), the worst loss 0.1 ms.  The order was not
trained again; its places hold.  Nothing measured on a console yet.

## What a read of the BIOS gives (0009)

`-DFROGOS_BIOS_READ` (patch 0009, issue 70) is in the default `FROG2000_DEFS`.
Archive with 0001 to 0009: 1537624 bytes, sha256 `b092cf5daad8268c...`; device frogbench
2457976 bytes `4ed082a3afdf85f1...`, qemu frogbench `fe606d5a9d29856a...`.
The order was trained again on it (420 s more), so that the new function has a
place of its own.  Cost against "Slow scenes", from the model: 45 scenes +0.1 %,
46 scenes that the order was not made from +0.8 % (0.05 ms).

It is the one change of the core that is meant to alter what a program
computes: a program outside the BIOS that loads from 0h-3FFFh can get another
word than with the base.  Which one is right is in GBATEK, "Reading from BIOS
Memory".  All other programs give the same pictures and sound.

Tests (hc15xx and 24Kc models, nothing on a console yet):

- jsmolka's `bios.gba`, written by somebody else, stopped at test 001 and now
  says "All tests passed".  `test/compare-splash.sh`, and so step 3b of
  `test/gate.sh`, asks for this from a build with the define.  Every other ROM
  of the gate stays equal; `memib.gba` reads the BIOS too, so there that one
  address is replaced for both cores.
- `test/targeted.sh` (`biosread.S`): nine reads, 9 of 9 right, 4 of 9 with the
  old code.  Five mutants (`test/targeted/bios-*.patch`) are caught here; three
  of them (start, irq, handler) also by `bios.gba`.
- 47 games and free programs, 3000 frames from power-on with random buttons:
  pictures and sound equal to the old core's in every one.  Super Mario
  Advance, the 48th, crashed after 448 frames and now runs all 3000.
- `TIMEOUT=3600 JOBS=2 test/gate.sh gpsp_multicore`: **GATE PASS**.

## Cost

`test/qcost.sh NAME` runs frogbench under the hc15xx model with qemu's
cache plugin, with the caches and the costs of `tools/costmodel.sh`.  Deterministic to the
instruction and the cache miss, under any `FROG2000_OUT` and wherever the
frogbench binary is. D-misses move with the lengths of two paths the guest
sees: its run directory and the binary's resolved path (voxelburg 5990 with the caches this tool had then,
against 5997 with a private OUT's run directory and 5988 with a private
OUT's binary, before this). So qcost runs in a 63-character run directory
(`QCOST_PATHLEN`) and copies the binary to a path as long as the default
`$OUT/bench/qemu/frogbench-NAME` under the default OUT (`QCOST_EXELEN`).
It is a model, not device timing.

The table is the shipped build (G8 on), **from the model**.  Window: W600
N1800 (homebrew) and W60 N600 (gate ROMs); the base at W+360, the same game
frames (its splash shows first).

| ROM | base insns/frame | ours insns/frame | change | base ms/frame | ours ms/frame | change |
|---|--:|--:|--:|--:|--:|--:|
| tigermoth | 883160 | 858813 | -2.8% | 3.47 | 3.36 | -3.3% |
| voxelburg | 1780522 | 1630377 | -8.4% | 5.83 | 5.16 | -11.5% |
| smc | 1255231 | 1198716 | -4.5% | 4.01 | 4.42 | +10.2% |
| memib | 2404048 | 1882277 | -21.7% | 12.84 | 9.25 | -28.0% |
| drcfuzz-arm | 935959 | 899335 | -3.9% | 4.97 | 4.73 | -4.9% |
| drcfuzz-thumb | 938804 | 907635 | -3.3% | 4.62 | 4.53 | -1.9% |
| smcstress | 1451199 | 1338176 | -7.8% | 5.59 | 5.32 | -4.9% |

smc writes over its own code all the time, and our build has more instruction
misses there (6628 against 3806 a frame), probably from G8.  On the console G8
brought Golden Sun +60%, and the other 5 GBA ROMs of that run lost 0.7% to 5%.

(The recorded baseline window, base W600 N1800: Tigermoth 882909 insns /
3.473 ms, Voxelburg 1807656 / 5.959 ms; that window still contains 360
frames of splash-era state for the base.)  G9's +10.7K instructions per
frame on silent ROMs is `sound_read_samples` copying ~369 stereo frames of
silence out per frame: what every ROM with sound (Tigermoth) already pays.
From the G5-G6 report: G5+G6 over G1-G3 are -7.24% instructions on Voxelburg
and -2.0% on Tigermoth.  G1's gain (six seconds of splash per boot and reset)
is outside these windows.

## Rebuild and re-verify

```sh
cd cores/gpsp_multicore
tools/qemu-hc15xx/build.sh test      # the CPU model (once; ~5 min)
CCACHE=0 BASELINE=1 ./build.sh              # base: checks all 17 objects == frog2k's archive
CCACHE=0 G9REF=1 ./build.sh                 # G9 reference: base + 0007 only
CCACHE=0 ./build.sh                         # shipped core (G8 on) + frogbench (qemu, device)
CCACHE=0 G8=0 ./build.sh                    # opt-out: gpsp_multicore-nog8 (== the former default)
TIMEOUT=3600 JOBS=2 test/gate.sh gpsp_multicore     # ~35 min; prints GATE PASS/FAIL
test/qcost.sh gpsp_multicore-base; test/qcost.sh gpsp_multicore
tools/audit.sh $OUT/bench/device/frogbench-gpsp_multicore-frog2000
test/selftest.sh                            # gate tooling (~12 min); "all" adds mutate.sh
```

Other modes: `VARIANT=name [DEFS=...] [PATCHES="0001 0003 0013"] [BASE_PATCHES=1]
[XPATCHES=...]` for experiments (0003 without 0013 needs `NOBENCH=1`, because
`tools/audit.sh` refuses the program), `G8=0` for the build without G8 (`gpsp_multicore-nog8`), `TRANSLATOR_OPT=`
for the G4 A/B, `NOBENCH=1` to skip the frogbench links; see the header of
`build.sh`.  Each `test/*.sh` documents itself in its header.

## The hc15xx qemu model

`tools/qemu-hc15xx` (see its README) builds a patched copy of the
workspace's qemu-user 10.2.2 with an `hc15xx` CPU: MIPS32 R1 plus ext/ins;
seb, seh, wsbh, rdhwr (user mode), synci and every other R2-only encoding
raise SIGILL; rotr/rotrv execute as srl/srlv.  Neither stock model can
validate HC15xx code (4Km traps ext/ins, 24Kc runs seb and real rotr), so
every gate runs on hc15xx and compares with 24Kc (a difference means code
that depends on an instruction the HC15xx lacks or decodes differently, or on
its fault behind `ext` and `ins`, which the model has too).
It also adds `-fixed-realtime` and `-step-clock` (determinism; the
`qemu-mipsel-gate` wrapper) and the `icoh` TCG plugin, which checks the
device's cache rule that JIT code must be cacheflushed after it is written
(qemu itself is coherent) and scans flushed ranges for forbidden opcodes and
for `ext` and `ins` with a mix-up behind them.
The `mixup` plugin names the places where that fault can happen, over jumps too.
`build.sh test` runs its probes (23 checks).  Limits: only the instruction
set and that fault are modelled, and the fault only where no jump stands
between; jr.hb/jalr.hb execute on it (r2audit flags them statically; none are
emitted).

## Open risks

- G8 is on.  What its tests do not reach: between 192 and 256 KiB of kept
  code, the nested-NULL revival path, cyclic revival.  `G8=0` builds the
  core without it.

- No commercial ROMs here.  The device's Golden Sun / MKSC numbers come
  from the benchmarks; the gates use homebrew, jsmolka and our own
  ROMs.  jsmolka arm/unsafe stop at test 001 and nes crashes on the
  base DRC itself, so they add little coverage.
- Known test gaps (mutants that survive): inline VRAM/OAM byte
  doubling and OAM_UPDATED from inline sites (memib reads back only
  stub-written values); the G5 dual-stub `(pc+2)&~3` key.
- Performance numbers are the qemu cache model, not device timing.
- G9 changes audio hashes on every ROM that ever has sound off (all of
  ours), so Frog2000 audio hashes are not comparable with multicore baseline
  jobs.  `test/g9check.sh` pins that only silence is inserted and the
  output rate to +-8 frames, not the exact length of each silent gap
  (mutant g9-overrun, 2 frames on Tigermoth, passes it; the series is
  still compared bit-exactly with g9ref in step 3b).
- Every G9 gate reruns step 3a (base vs g9ref, 4-8 min); parallel gates
  serialise on it.  Of the older mutants only g6-nosmc was rerun under the
  new G9 path of the gate (g5/g6/g8 mutants now go through 3b against
  g9ref instead of the base).  m* mutants were not unaffected: built with
  the default FROG2000_DEFS, their `.flags` carried `-DFROGOS_SOUND_RING`
  and `-DFROGOS_NO_SPLASH`, so gate.sh sent these base-core builds down
  the G9 path, which every one of them fails whether or not its bug does
  anything.  mutate.sh now builds m* (and `control`) with `DEFS=""` and
  refuses to gate one whose `.flags` holds a Frog2000 define.  Rerun (`PAR=3 JOBS=1 test/mutate.sh control m1-cond-gt
  m5-deadseb`, private `FROG2000_OUT`): **MUTATE PASS**.  `control` (archive
  byte-identical to `gpsp_multicore-base.a`) passes the gate (44 rows, 0
  differ).  m1-cond-gt is caught at step 3 (8 of 44 rows differ; steps
  4-7 clean).  m5-deadseb is caught at step 5 (42 rows with
  `tc_forbidden=10`, 0 rows differ).  The other six m* mutants were not
  rerun after this fix.
