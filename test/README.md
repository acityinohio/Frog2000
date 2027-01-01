<!-- SPDX-License-Identifier: MIT -->
# Frog2000 tests (`test`)

These are system tests of the Frog2000 boot images, launcher and players.
They run on the SF2000 QEMU board model, plus a few host unit tests. The
design is in `docs/design.md`.

Every command below runs from the top of the repository. `$OUT` is the
build output directory; the scripts default to it (override with
`FROG2000_OUT`). Set it in your shell first:

```sh
OUT=build/out
```

## Layout

| Path | What |
|---|---|
| `run-all.sh` | Runs the short list (about 25 minutes), or with `--all` the whole battery, and prints one line per item. Start here. |
| `mutations.sh` | Breaks one component at a time (test stand-ins, frog2000-init, the initramfs, the kernel). Each check that should catch the break must FAIL. |
| `qemu/frogqemu.py` | Drives QEMU: QMP, guest-time key presses, screendumps, the guest clock, log waits and diagnosis. |
| `qemu/common.py` | Scenario plumbing: the result line, SD trees and overlays, boot-image variants, launcher navigation. |
| `qemu/sNN_*.py` | Scenarios 1-11 of docs/design.md §9.4. |
| `qemu/os_gates.py` | OS checks of a boot image (docs/design.md §3): boot, idle, noready, sdfail, exit5, kfault, stray. |
| `qemu/probe_*.py` | Kernel and file-system probes: mounts, fatnames, signals, bootloop. |
| `qemu/selftest.py`, `qemu/gate_qemu.py` | Harness self-test on stock frog2k; QEMU battery-raw patch gates. |
| `guest/` | Guest test programs (static PIE, audited), built into `$OUT/test/bin` by `guest/build.sh`. That includes the placeholder launcher, the screen stand-ins and kfault. |
| `placeholder/` | The placeholder launcher. It draws colour bars and reports mounts, case lookups, MMC messages and idle rates. When `/usr/bin/frog2000-launcher.real` exists it is only a wrapper: it runs that program and samples the idle rates while it runs. |
| `abcheck.py`, `abcheck_test.py`, `abhost.c` | Offline validator for the A/B save container, with host unit tests against libfrog's `frog_ab.c`. |

## Prerequisites

- **The patched QEMU** `build/in/qemu-system/qemu-10.2.2/build/qemu-system-mipsel`,
  which has the `battery-raw` property, with the original kept as `.orig`.
  Check it with `sh tools/qemu-sf2000/build.sh status`.
- **Host packages:** Python 3 with Pillow and numpy, mtools, dosfstools
  (`mkfs.fat`, `fsck.fat`) and gzip. libpng must be there when QEMU is
  built, else it cannot take screenshots. `run-all.sh` runs
  `tools/setup-pylib.sh`, which installs the optional `zopfli` module into
  `$OUT/test/pylib`.
- **A boot image:** `os/build.sh` and `os/build.sh --fallback` (see
  `os/README.md`).
- **For the launcher scenarios:** the real launcher, the players and the
  bench binaries (UI lane outputs), and a card tree in `$OUT/sd` from
  `tools/mksd.sh`.
- **Test ROMs:** homebrew test ROMs in
  `build/roms`, from `tools/fetch.sh --tests`.
  They are never copied into the repo.

### Inputs (environment)

| Variable | Default | |
|---|---|---|
| `FROG2000_ASD` | `$OUT/os/dev/bisrv.asd`, without it `$OUT/os/bisrv.asd` | boot image under test. The development image (`os/build.sh --dev`) differs from the released one by one empty file, which lets the menu show Benchmark; some scenarios need that |
| `FROG2000_FALLBACK_ASD` | `$OUT/os/dev/fallback/bisrv.asd`, without it `$OUT/os/fallback/bisrv.asd` | used by run-all's `*-fallback` items |
| `FROG2000_LAUNCHER` | `$OUT/launcher/frog2000-launcher` | "real launcher" means the ASD carries these exact bytes |
| `FROG2000_PLAYER_DIR` | `$OUT/player` | `frog2000-<core>` players |
| `FROG2000_BENCH_DIR` | `$OUT/bench/device` | `frogbench-run`, `frogbench-*-frog2000` (the scenarios' bench overlay; the GBA one has G8 , and the card carries no separate G8 build) |
| `FROG2000_QEMU` | the patched build | |
| `FROG2000_ICOUNT` | `shift=1,sleep=on,align=off` | `off` disables icount |
| `FROG2000_NAME_SUFFIX` | empty | appended to every scenario name, e.g. `-fallback` |
| `FROG2000_SD_BASE` | `$OUT/sd`, without it `$OUT/sd-dev` | card tree (mksd.sh) the scenarios' base card is copied from, without players and `/bench` |
| `FROG2000_BOOT_TIMEOUT`, `FROG2000_STEP_TIMEOUT` | 120, 60 | host seconds |

To test fixed bytes, snapshot them and point the variables at
the copies:

```sh
S=$OUT/test/integ-snap
mkdir -p $S/launcher $S/player $S/bench
cp $OUT/launcher/frog2000-launcher $S/launcher/
cp $OUT/player/frog2000-gambatte $OUT/player/frog2000-gpsp_multicore $OUT/player/frog2000-quicknes \
   $OUT/player/frog2000-snes $OUT/player/frog2000-genesis $OUT/player/frog2000-pce_fast $S/player/
cp $OUT/bench/device/frogbench-run $OUT/bench/device/frogbench-*-frog2000 $S/bench/
export FROG2000_LAUNCHER=$S/launcher/frog2000-launcher FROG2000_PLAYER_DIR=$S/player FROG2000_BENCH_DIR=$S/bench
```

The boot image must carry the same launcher bytes; `os/build.sh` takes
`$OUT/launcher/frog2000-launcher`.

## Running everything

```sh
bash test/run-all.sh                 # the short list: after a change to player, library, launcher or card
bash test/run-all.sh --all           # every item, about two hours: after a change to kernel, boot, sound driver, file writes, memory use
bash test/run-all.sh s01 os-boot     # items whose names start with s01 or os-boot
bash test/run-all.sh =s17 s17-cost   # "=" for exactly that name: s17 without s17-cost, s17-screen
# every item on one image, one QEMU at a time on a shared host:
FROG2000_QEMU_LOCK=build/qemu-system.lock bash test/run-all.sh --all --no-fallback-items
FROG2000_ASD=$OUT/os/fallback/bisrv.asd FROG2000_NAME_SUFFIX=-fallback \
    FROG2000_QEMU_LOCK=build/qemu-system.lock bash test/run-all.sh --no-fallback-items \
    s0 s10 s11 s12 s13 s14 s15 s16 =s17 =s17-cost =s17-screen s18 s19 s20 s21 probe os-
```

- **Options:** without `--all` (or `FROG2000_RUNALL_ALL=1`) and without a
  name only the items of `SHORT` in the script run; a name selects from all
  items. `--no-fallback-items` leaves out the `*-fallback` items, for
  a full run on one image (the second command above runs every
  image-dependent item on the fallback image). `FROG2000_QEMU_LOCK=FILE` runs each item under `flock FILE`, so
  other users of the lock can interleave between items, and makes
  `probe-bootloop` boot one guest at a time: no item ever runs two
  `qemu-system-mipsel` at once. `FROG2000_RUNALL_LOGDIR=DIR` writes the
  summary, logs and `.rc` files there instead of `$OUT/test`.
  `FROG2000_RUNALL_RESUME=1` skips the items that passed in an earlier run
  with the same images, programs and scripts (the key in their `.rc`
  files; a scenario script counts for the items that run it only, so a
  corrected scenario repeats itself and nothing else;
  `FROG2000_RUNALL_KEYS=1` prints the keys), so an interrupted run can go on. An unknown option is refused
  before anything is deleted.

- **Results:** one line per item in `$OUT/test/run-all.txt`, in a fixed
  order whatever `-j` is. Each item's log is `$OUT/test/run-all-<item>.log`;
  its artefacts are in `$OUT/test/<scenario>/` (`qemu.log`, `timeline.txt`,
  screenshots, `result.txt`).
- **Exit status:** 0 when nothing FAILed. SKIP is allowed: a scenario SKIPs
  when its inputs (real launcher, players, bench) are missing, and says
  which.
- **Timing:** every wait and key press is timed in guest time (icount), so
  a loaded host only makes the run slower. With `--all`, s14, s19 and s12
  take the longest (25, 25 and 9 minutes).

The player's own tests (`player/test/run.py`) have `benchstate`: a state
saved through the pause menu is loaded with `--bench-state` and played with
a `--bench-pad` script, and the in-player hash must equal the headless
`frogbench-<core>-frog2000 --state --pad` hash, on all five cores.

Not in run-all (run by hand):

- `qemu/batt_coldboot.py`: the launcher's battery icon from its first frame
  after a cold power-on, with the QEMU cold-ADC knob
  (`tools/qemu-sf2000/0002-battery-cold.patch`: `battery-cold-raw`,
  `-reads`, `-ms`). `--expect fixed` (never red, the true bars from the
  first frame), `recover=`, `late=`, `low=`, `device` (the fault
  of an old launcher). The launcher measures
  the battery during the 2 s splash hold and forces a cold start-up on
  its first start of a boot (`frog_batt_init_boot`); a value at LOW or
  worse is shown as "?" until the start-up confirms it, 5 s after the
  launcher start (`low=` expects red by +5 s after the first frame).
  Every expectation but `device` also checks the first-frame marker's
  `hdr=`/`batt=`: the presented header shows the battery's state at that
  present (the screenshots come after the marker).
- `qemu/batt_handover.py`: the icon across launcher -> player ->
  launcher (`--batt=` hand-over), `--expect same`: no flicker after the
  return.
- Host side: `lib/test/t_batt.c` (start-up, cold/warm, noise, ramps of
  4-7 s settling, jump correction) and `lib/test/batt_mutations.sh`
  (21 mutations); the launcher's `t_splash` cases `splash-batt-cold`
  and `splash-batt-cold-norec`.

Items, in run order:

| Item | Script | Checks |
|---|---|---|
| `unit` | `abcheck_test.py` | A/B container validator (seq wrap, CRCs, identity), cross-checked against libfrog's C code |
| `self` | `qemu/selftest.py` | harness on the stock frog2k image: boot, DOWN changes the screen, UP restores it pixel for pixel |
| `gate-identity` | `qemu/gate_qemu.py identity` | patched QEMU behaves exactly like `.orig` (same screendumps) |
| `gate-battery` | `qemu/gate_qemu.py battery` | guest reads `battery-raw` (200 default, 180 at boot, 175 after `qom-set`; 300 refused) |
| `s01` | `qemu/s01_boot.py` | boot to SYSTEMS; boot time (`boot-time.txt`: launcher first frame t_ms); backlight on; no reset, panic or init error for 10 s |
| `s02` | `qemu/s02_lists.py` | every system's game list, with art loaded (user art) and art missing (a file whose name is not a known title is CRC-checked against the title databases first: art=pending, then art=missing) |
| `s03` | `qemu/s03_cores.py [--only gb,nes]` | for each of the 6 cores: launch, first frame, pause, save, load, resume, quit, back on the same game |
| `s04` | `qemu/s04_zip.py` | a zip ROM (QuickNES, extracted in process) |
| `s05` | `qemu/s05_lowbatt.py` | low-battery badge and pause icon via `battery-raw`; at CUTOFF the pause menu opens with Save State greyed out (and Load State without a state) on Quit Game, A quits, no state is saved and ui.dat is not written (`cutoff-menu.png`) |
| `s06` | `qemu/s06_durability.py` | power cuts (QMP quit, no settle) after a Save State (A), after an SRAM change inside the 1 s autosave window (B), when an in-place SRAM write starts (C1/C2) and 30/80 ms after Save State (D1/D2): every container validates offline (`abcheck.py`) on the newest complete half, fsck.vfat -n shows only the dirty bit, no stray `.new` |
| `s07` | `qemu/s07_chord.py` | Start+Select on Gothicvania's title opens the pause menu without leaking Start |
| `s08` | `qemu/s08_bench.py` | the Benchmark entry runs a 3-job file (two headless frogbench jobs and a `player:gambatte` job on the gambatte job's ROM and frames) and writes `/bench/results/test2-001.txt` with real results (`bench/test/check_results.py`: summary ok=3 failed=0, a hash and frame_us line per job, player hash == headless hash) |
| `s09` | `qemu/s09_exitcodes.py` | player exit codes 2/3/4/129/139, SIGKILL and a missing player (127) give the `frog_sys.h` toasts (real launcher) |
| `s10` | `qemu/s10_watchdog.py` | screen stand-ins that ignore SIGTERM (`ignore`) or re-arm WDT0 on SIGTERM (`termpet`): no reset for 35 s after the hand-off, exactly one boot |
| `s11` | `qemu/s11_systems_fit.py` | 7 rows of the list of systems fit above the button-hint footer (rows of 28 px from y=22), the others scroll in |
| `s12` | `qemu/s12_powercut.py [--phase writes\|boot\|midwrite\|all]` | the power switch at any moment: a boot writes only the FAT dirty flag, idling writes nothing; cuts at 21 points of a boot; block-write-count cuts inside the launcher's identity-cache writes; `fsck.vfat -n` after each, and the cache is there after the restart. One more state is allowed only there: the long part of a new name without its short entry, and only where the two lie in different directory sectors, which Linux writes one after the other (the card ships no `/system/cache`, so the launcher makes it); every system skips such a slot (the fallback item runs the writes phase) |
| `s13` | `qemu/s13_artpack.py` | the shipped card without and with the real art packs (`$FROG2000_ARTPACK_DIR`, default `$OUT/artpack`), test ROMs stored under No-Intro file names: proper titles on both boots, art=missing without the packs, art=loaded on the first frame of all six lists with them (never art=pending), each system its own picture, a game launched and quit, back with its art |
| `s14` | `qemu/s14_bigrom.py [--phase bench\|ui\|tap\|nomem\|exec\|hold\|two12\|cut\|headless\|late\|superfx]` | large ROMs (synthetic, `qemu/bigroms.py`: 4/8 MiB GBC, 32 MiB GBA, 4/6 MiB SNES, 4/5 MiB Genesis, 1 MiB NES, plain and zipped) on the 128 MiB board: every bench job ok and player hash == headless hash, fresh boot and late in a long session; launcher -> player -> launcher for each zipped big ROM and ten GBA/GBC cycles; a game that cannot fit ends with exit 5 and "Not enough memory to load this game" on every core, never the crash toast; power cuts in zip extraction cleaned up. `tap`: a 60 ms tap on a button while the launcher inflates a zipped `.smd` for its checksum counts, and the game is identified afterwards. `two12` records whether its two-16-MiB layout was reached at player start (it depends on this boot's pageblock types) and requires that the ROM read leaves no page cache (whether the second 16 MiB block is still whole is recorded: `retro_init`'s and the ROM buffer's anonymous allocations may split it); the game runs, or ends with exit 5 and the toast when those or Gambatte's own small allocations split that last block (docs/design.md §2; seen for the plain 8 MiB ROM on the card's main image). Baseline bench binaries come from `FROG2000_BENCH_DIR`, else the card tree's `bench/bin`. The ROMs are built on first use into `$FROG2000_BIGROMS` (default `$OUT/test/bigroms`) |
| (part of `s14`) | `qemu/s14_bigrom.py --phase superfx` | a Super FX game on a fresh boot and again after the biggest ROMs of every system: headless and player hash alike, and no allocation failed; the 4 and 6 MiB SNES ROMs still load |
| `s15` | `qemu/s15_audio.py` | no stale audio (docs/design.md §6.5 "Audio"; an early build looped the last 0.25-0.5 s of game audio): Gothicvania (SNES) with the board model's audio capture; during play the DMA ring behind the consumer is silence (ALSA silence top-up); at each Start+Select (pause, Save, Load, Quit) the player's `audio stop rc=0`, at most 336 frames left ahead of the consumer (kernel patch 0007: 2 ms guard + 8 ms fade), the whole ring zero 0.5 s into the menu, during Save, after Load and in the launcher; in the capture one fade-out (a run of exact zeros >= 2 ms; the music has none of 0.5 ms) and under 0.2 s of played zeros per resumed pause and a ramp-in at each resume, and under 0.2 s of trailing zeros at the quit (the capture ends with the amplifier, anywhere in the quit's fade). The ring snapshots come after the 30-40 ms the fade plays (harness latency), so they do not show what the stop writes into the ring; the capture does. Runs on both images (0007 is in both). Since kernel 0009 also the set-up while the player plays: the stock-equivalent default (2-channel DMA word 0x0a11xxxx with bit 24 clear, SND0+0x50 bits 5:4 = 1 (48fs), PLL bits 22:10 as at boot with the bit-clock divider 8 x the MCLK divider, FADE step 0x20 and volume 0xdb, SYS+0x154 family 0 with bit 14, SYS+0x14c byte 1 0x30, Frog2000's start: SND0+0x50 bit 29, none of +0x04 bits 1/2/9/10/17/18, no +0x08 bit 4, +0x214 and engine 2's base 0) and no `audio setup flag` marker; `FROG2000_S15_AUDIO_FLAG=r3` (or `r2`) puts the opt-in flag file `/system/frog2000-audio-r3` on the card and checks the player's `audio setup flag profile=r3 ... rc=0` marker, the mono word 0x0910xxxx, PLL 0x0c000120 and volume 0x0c (0xcb), the rest unchanged (artefacts `s15-audio-r3`); `FROG2000_S15_AUDIO_FLAG=start` puts `/system/frog2000-audio-start` there and checks `profile=- ... opt=0x2000` and the stock firmware's start while the game plays (no +0x50 bit 29, +0x04 bits 1/2/4/9/10/17/18, +0x08 bit 4, +0x0c bits 4/16, +0x214 0x2100000b, engine 2 on engine 0's ring, SYS+0x14c 0x30 in bytes 1-3; without the flag none of these) with the pause, resume and quit checks unchanged (QEMU patch 0007 runs SND0 on +0x04 bits 1/2/9/10 as on bit 29). The ring counts are in frames for either layout (QEMU patch 0006's `audio-dma` `channels=`). `FROG2000_PLAYER_DIR` for the Super NES player |
| `s16` | `qemu/s16_soundpick.py` | no sound settings (docs/design.md §6.5): a card with the leftovers of an old one (`bench/sound-picker.fbench`, `bench/bin/soundpick`, a choice file and its `.tmp`) loses them at boot; a game plays the fixed set-up whatever the old choice said; the pause menu has no Sound row; the driver's health lines say cfg=speaker level=3. |
| `s17` | `qemu/s17_display.py` | scanout page flips (docs/design.md §6.11). Runs with the board model's GMA oracle (`-machine gma-oracle=on`, patch 0003) for each of the five cores: no GE write lands in the scanned page or in a committed page, with immediate latching and with a 50 Hz (and 20 Hz) vblank latch; pages rotate; pause, quit, bench exit and SIGKILLed bench jobs leave the home page scanned (at pause, quit and bench exit with the newest frame written into it first: `gma-home-page` oracle, unwritten 0; at least one pause goes through frog_flip_home's copy, `gma-home-copies`); a 2 Hz latch turns flips off; `system/frog2000-noflip` gives the old path. Env: `S17_SYSTEMS`, `S17_PAUSES`, `S17_PAUSES_IMM`, `S17_STALL`, `S17_BENCH`, `S17_KILLED`, `S17_LEGACY`. |
| `unit-display` | `display-host.sh` | the screen code's host tests (`lib/test/t_screen.c`, 4 seeds): count calibration, the guard's and Enter's period verdicts, the scan-line fit on synthetic panels and on the six surveys the console logged (`t_gscan_dev.inc`), a card with an earlier round's files |
| `unit-follow` | `follow-host.sh` | Follow on the host (`lib/test/t_follow.c`): a stream for the rate of each system and none for a rate in between (mutants `m37` to `m40`); the real entry and frame hooks against a simulated stream and panel, every pixel of the refreshes from one frame, drift both ways, wakes 100 to 3000 us late (the phase and the schedule stay), a stream that slips by 3 to 170 lines, once or on two or three frames in a row (mutant `m33`), runs 90 ppm slow or has no edge, the trim's sign, bad reads, an engine that stops once, Star Fox's frame times |
| `unit-tearcheck` | `tools/tearcheck_test.py` | the tear check's picture (`player/tearcheck.c`), its steps and codes are what `tools/tearfilm.py` expects; with `film` also four made-up films (`tools/tearsim.py`: 60 and 240 pictures a second; an upright phone in a dark room, slowed down, the right edge outside the film; a fifth of the screen outside) whose hidden offsets the tool must find within 2 lines (about 6 minutes; needs numpy and ffmpeg) |
| `bundle` | `../tools/bundlecheck.py` | the card tree under test (`$FROG2000_SD_BASE`) holds Frog2000's own files only: nothing of the user's or the art pack's, no empty folder; `/bench` only with `--dev` |
| `unzip` | `tools/unziptest.py` | the lines of README-Frog2000.txt "Updating your card" on a FAT32 card with about 1500 games, saves, states, art, settings and results, run by a real Linux FAT driver in an x86 QEMU: every file of the user's is byte for byte the same, `/bios` stays safe (needs `FROG2000_CARD_ZIP` and `FROG2000_X86_VM`, a kernel and busybox unpacked from Debian packages; else SKIP; not a Mac) |
| `s17-cost` | `qemu/s17_cost.py` | bench mode of the five cores with and without flips under -icount: per-frame time and present time differences, identical video/audio hashes; the bench `player_flip` counters (avoided >= 90% of frames, syncs 0, clock_reads 0, gma_reads <= commits + 2 x commits/64 + 2; `S17C_FLIPCHECK=0` skips them). `S17C_PLUGIN=<libcache.so>` (QEMU contrib cache plugin, 16 KiB 2-way 16 B lines) adds the device cost model: frames N and 0, with and without flips, per-frame insns / D-misses / I-misses and modelled us. |
| `s17-screen` | `qemu/s17_screen.py` | Smooth on the MCU-mode panel model (docs/design.md §6.11 "Screen modes"; qemu-sf2000/0009, `panel-mcu=on`, `panel-oracle=on`). Phases (`S17S_PHASES`): `auto` (a card with an old version's screen files: the first game comes up in Smooth directly, no survey, no probe, the files gone; pause in Stock, resume in Smooth, a second game, Quit), `kill` (the player killed in Smooth: the launcher restores Stock, the next game is in Smooth), `recover` (L+R: this power-on in Stock, the next in Smooth), `switches` (`frog2000-screen-off`, `frog2000-noflip`), `clock` (the guard with the panel clock off by some per cent), `dead` (a stream that stops), `wedge` (the drawing engine stops answering: the game goes on with the CPU renderer in Stock, the next one is normal), `trace` (every display register write and panel command of Enter, pause, resume and Quit equal to the round-4 player's). On the fallback image: always Stock |
| `gate-layout` | `layout-gate.sh` (`layout-player.sh`) | the players' place in the caches: `main`'s stack frame on all six, and the functions of the Super NES core and the functions and data of the Genesis core where the order beside the archive wants them, modulo 8 KiB (`layout/placed.py` of each) |
| `s23` | `qemu/s23_omni.py` | Omni-Bench on the same panel model with one press of A: live jobs of four systems (at least 97 % of the frames, whole pages read back, one with a pause, one from a state), a hung game, a missing one, a bench job; the results file has it all and nothing else on the card changes but the log. The tear check (not on the card since the round-9 job list) is no longer part of it: its picture is `unit-tearcheck`'s, its job line the bench tests' |
| `s24` | `qemu/s24_bigcard.py` | the card exactly as the zip makes it, without rom or save folder: it says where games go, and a first game makes its save folder; then 1501 made-up games (501 Super NES, long and non-ASCII names, zips): start, opening, scrolling during the first naming run, the name cache, a second start, the last game, back at its line |
| `s25` | `qemu/s25_menutick.py` | the menu tick (docs/design.md §5) in a capture of what the speaker gets: its delay after a key, 50 quick presses, a held key, every sound in the menus is one of the three ticks (`menutick.py`), amplifier on around it and off 2 s after it, a launch in the middle of one, the pause menu and the resumes. `FROG2000_TICK_BASE=1` measures the start of a game with a launcher without ticks |
| `s26` | `qemu/s26_autosave.py` | automatic battery saves never hold up a game (docs/design.md §6.6): a 30 GB card, nearly full and without the title databases (else the launcher's cache write looks for the free space before the game does), behind the slow card model (qemu-sf2000/0013), a made-up game (`sramrom.py`) that writes its battery memory; no save file, an import from frog2k, a normal container, one that is too small, and a card that stops for 900 ms in a write, in place and while the file is made, also with the battery falling to CRITICAL meanwhile. No gap over 60 ms, no sound missing, no save in the game loop, by the S line (`sv=`). `FROG2000_SAVE_REPORT=1` only measures (older players and kernels), `FROG2000_SAVE_CASES` picks |
| `s27` | `qemu/s27_savecut.py` | the power switch while an automatic save makes a file (the first save; a larger container): every sector QEMU's card writes is logged, the card rebuilt sector by sector and checked after each one of the file system's own: `fsck.vfat` clean (the log may have one cluster more than its size needs; such a card is started again and its log must go on growing; half a new name as in `s12`), the save the old one or the new one |
| `s28` | `qemu/s28_statepic.py` | the power switch while a save state's picture is written (first save, second save, a picture made after loading a state without one, two saves after the newest state was found damaged, two saves to slot 3 beside slot 1): the card rebuilt sector by sector and checked; at every point the state is as good as without the picture, and the picture shown is that state's own or none; a cut while slot 3 is saved never changes a byte of slot 1; three of the cut cards are started again: kernel quiet, next save and its picture fine |
| `s29` | `qemu/s29_pausekeys.py` | a quick "Down, A" in the pause menu (docs/design.md §6.5 "Buttons while the menu opens"), timed from the menu's first picture and from Start+Select, on the panel model with a normal and a slow card (qemu-sf2000/0009, 0011, 0013): the state is loaded or nothing happens, it is never saved over; A alone saves from half a second on, and at once while there is no state; a quick "Right, A" saves to the next slot or not at all, also when the Right is lost because the battery save is being written (mutant `m50`); `read`: after a new start, while the states of two slots are read from the card, the buttons are looked at every 40 ms at least (`FROG2000_PAUSEKEYS_ONLY=read`: this alone; mutant `m46`) |
| `s30` | `qemu/s30_menukeys.py` | buttons while the menu writes which file is which game (docs/design.md §5.4), on the 30 GB card and the slow card model of `s26`, where the first write looks for free space for more than a second: every quick tap (70 ms) on Down moves the cursor, with no pause between; Down, B, Up are answered before the file is written and A opens the other list; both files whole at the next start; `open`: quick taps while a list opens for the first time after a change of the card, and while another one waits for the first write, all count, and the buttons are looked at every 50 ms at least (mutant `m45`). `FROG2000_MENUKEYS_REPORT=1` only measures (older launchers), `FROG2000_MENUKEYS_CASES` picks; mutant `m43` |
| `s18` | `qemu/s18_sndmodel.py` | the sound driver against a model of the sound block that has the faults measured on the console: a kernel with an old fault put back on purpose (the sync image: `os/build.sh --without-patch=0007 --extra-patch=test/qemu/snd_syncmode.patch --placeholder --name=snd-sync`) shows all four of them (a first stream out of the ring, a start storm, a loss at the counter wrap, frozen starts), the image under test plays 10 s cleanly. `gm1` to `gm7`: the speaker pin T07, the level ladder, the limiter, faded gaps, the silence gate, and every register write of three streams against `qemu/s18_writes.txt`. Its own mutants: `--mutant rule5off`, `t07ideal`, `noceil` must FAIL; driver mutant `m41`. Without the sync image the rest runs and the item says SKIP |
| `s19` | `qemu/s19_sndsurvive.py` | gates G2-G4 and T-EQUIV: the sound driver (`os/patches/0007`) against the model, plain and under every hostile variant (groups ftp, plain, fault, last, quiet, regs, late, readout, equiv: the test set-up "earlier" and the GB300 leave the same registers as frog2k-linux's own driver, which needs the sync image of `s18`, driver mutant `m42`; xrun, stop, and r4: a clock 70 % slow never verified, a consumer that turns odd 150 ms into every start re-initialised at most once a second, a readout in 128-unit steps verified, an interrupt storm capped with `irqoff=1`). `--only GROUP|CASE...`. |
| `s20` | `qemu/s20_sndlog.py` | the passive health log `/system/frog2000-log.txt`: rotation by frog2000-init over 256 KiB, a damaged choice file (Standard level 3, file left alone), the B/G/S/H line order and format, and no `R` line, which no core on the card writes. |
| `s21` | `qemu/s21_recover.py` | L+R held at power-on (README-Frog2000 "If the screen or sound goes wrong"): `/run/frog2000-safe`, the game in Stock, the sound driver in `safe=1`; not held, or held across a game's quit (a relaunch): nothing. |
| `s22` | `qemu/s22_follow.py` | Follow (docs/design.md §6.11) on the panel model with qemu-sf2000/0011: refreshes of a GB, an NES and a PC Engine test ROM whose shade changes every frame show one frame (also after a pause); `frog2000-tear-off` shows the mix; garbage from the scan-line reads ends in whole frames without a mode switch; `slip`: single stream frames made 3, 12 and 30 lines longer and 12 shorter through the gdb stub (`S22_SLIPS`), the refreshes whole again 0.5 s later and Follow still on (the round-7 player: `follow=edge`); an engine that does not answer for 1.5 s costs no pause over 100 ms (round 6: 1.5 s and more) and Follow is off after it; one that stays away ends in the CPU renderer; `submit`: one that stops just when it gets a list (a breakpoint in the kernel's driver) costs no more (1.06 s once, by the library's own wait; mutants `m35`, `m36`). `engine` (needs qemu-sf2000/0012, skipped without): the drawing engine loses the pieces behind a scaling node in two ways, ignores source positions, or loses all pieces; the refreshes stay whole, or Follow ends with `follow=strips`; the log must show that a drawing was given up because most of at least 32 points looked at were missing pieces (`strips2`; mutants `m31`, `m32`) (`S22_ENGINE=1`: the first two only, which the round-7 player fails with half of the picture torn). Needs kernel patch 0013 only for the interrupt count. |
| `s09-driver` | `qemu/s09_exitcodes.py --driver` | the same exit-code table through the launcher stand-in under the image's init and kernel |
| `probe-mounts` | `qemu/probe_mounts.py` | `/mnt/sd` is vfat from mmcblk0p1 with noatime, lazytime, dirsync, utf8 and shortname=mixed; 3/3 case-insensitive opens |
| `probe-fatnames` | `qemu/probe_fatnames.py` | Linux vfat writes `BISRV.ASD` as 3 bios/ slots and `bisrv.asd` as 4 (mksd's model) |
| `probe-signals` | `qemu/probe_signals.py` | signals (SIGALRM, SIGKILL) reach static-PIE programs wherever they are loaded (patch 0002) |
| `probe-crash` | `qemu/s09_exitcodes.py --crash` | a player storing to address 0 dies with SIGSEGV, gets the crash toast, and the system stays up (patch 0003) |
| `probe-bootloop` | `qemu/probe_bootloop.py -n 24 --screen screen-standin-termpet` | 24 boots all reach the launcher; a hang is diagnosed (patch 0004: eret livelock) |
| `os-boot` | `qemu/os_gates.py boot` | placeholder first frame (boot time), backlight on, mount flags, 3/3 case lookups, hc15_mmc "card poll stopped" exactly when patch 0001 is in, no "Can't open blockdev" |
| `os-idle` | `qemu/os_gates.py idle` | 180 s idle: ctxt/s, timer IRQ/s and intr/s (`rates.json`); CMD13 count (0 with patch 0001, about 1/s without); no reset |
| `os-idle-launcher` | `qemu/os_gates.py idle --launcher real --name os-idle-launcher` | the same with the image's own launcher idling on the systems screen (the placeholder wraps it as `/usr/bin/frog2000-launcher`; the clock starts at "frog2000: launcher first-frame"; the paced launcher measures about 40 ctxt/s and 40 timer IRQ/s on the main image, the old fixed 60 Hz loop about 120, see `os/README.md`); SKIP when the image carries the placeholder |
| `os-noready` | `qemu/os_gates.py noready` | screen exits after 1 s with WDT0 armed and no ready: init disarms, the launcher starts within 5 s, no reset for 30 s |
| `os-sdfail` | `qemu/os_gates.py sdfail` | card with no partition or FS: init error line, `/run/frog2000-sd-failed`, the launcher sees sd=FAILED |
| `os-sdlate` | `qemu/os_gates.py sdlate` | frog2000-init's test build (`-DFROG2000_TEST_SD_HIDE_MS=3000u`; the same source without it must equal the image's `/init`): a card listed only after 3 s is mounted then, no SD error |
| `os-sdnocard` | `qemu/os_gates.py sdnocard` | the same test build with the card never listed: init gives up 10 s after its start, `why=no-card`, sd=FAILED |
| `os-splash` | `qemu/os_gates.py splash` | the boot as the user sees it, the panel sampled every 10 ms: the Frog2000 splash, no console text, no lit black or magenta frame, the splash lit in one piece for 2000-2150 ms (the launcher's hold: splash-hold marker `lit_by=screen`, first frame at lit + 2000 .. + 2040 ms), the launcher's first frame at most 5 ms later than with frog2k's screen (where the launcher lights its own splash and holds it 2 s) |
| `os-nolit` | `qemu/os_gates.py nolit` | no lit flag from the screen (flag path renamed; also unlit): the launcher presents and lights the same splash itself, `lit_by=launcher`, holds 2000 ms from its own present (seen 2000-2400 ms), the boot log names the fallback; no hand-off at all (screen-noready: no flag, init's record not `screen=ready`): no splash, no hold, first frame within 300 ms of the launcher start, the boot log says why |
| `os-bootlog` | `qemu/os_gates.py bootlog` | the card's pre-allocated `/system/frog2000-boot.log` (`os/frog2000-boot.log`, 8192 bytes, shipped by `tools/mksd.sh`): no `/system/frog2000-debug`: unchanged, one SD write; flag but no file: not created, one SD write; flag and file: written 10 s after the first frame, values equal to the markers, same clusters, every write but the dirty flag in the log's sectors; second boot writes only the log's sectors, fsck clean; power cut after each block-layer write of the log's boot (blkdebug, until a run with no write dropped): the old or the new log, fsck clean, the next boot mounts read-write and writes the log |
| `os-relaunch` | `qemu/os_gates.py relaunch` | the hold is once per boot: with the stand-in player (`launcher/test/standin.c`) a game quit is back on the list within 250 ms, and when the player kills the launcher (`crashlauncher`), the launcher frog2000-init starts next shows its first frame within 300 ms of its start, with no hold |
| `os-sdcorrupt-bootsector`, `-exfat`, `-blank` | `qemu/os_gates.py sdcorrupt --card ...` | unusable cards with the image's own launcher: the error within 1 s of the disk's listing, the splash (lit 2000-2150 ms), then "SD card not readable" by 4.5 s |
| `os-exit5` | `qemu/os_gates.py exit5` | launcher exits 5 times before its first frame: red error screen, backlight on, no relaunch |
| `os-exit5-ownscreen` | `qemu/os_gates.py exit5 --screen own` | the same with the image's own screen: init's error screen comes at least 2000 ms after the splash was lit |
| `os-kfault` | `qemu/os_gates.py kfault` | 8 fault cases: user faults give SIGSEGV, uaccess gives EFAULT, a kernel strlen(NULL) oopses and kills only its caller; no freeze |
| `os-stray` | `qemu/os_gates.py stray` | a program owns nearly all free memory (100 MiB, with the page 0x00401000), makes system calls for 2 s while QEMU takes interrupts between any two instructions, and finds every word as it left it (kernel patch 0015) |
| `s01-fallback`, `s10-fallback`, `probe-crash-fallback`, `probe-signals-fallback`, `probe-bootloop-fallback` (12 boots), `os-boot-fallback`, `os-idle-fallback`, `os-kfault-fallback`, `os-splash-fallback`, `os-sdfail-fallback`, `os-sdlate-fallback`, `os-sdnocard-fallback`, `os-relaunch-fallback`, `os-nolit-fallback`, `os-bootlog-fallback`, `os-stray-fallback`, `s12-fallback` (writes phase), `os-idle-launcher-fallback` | same scripts with `FROG2000_ASD=$FROG2000_FALLBACK_ASD FROG2000_NAME_SUFFIX=-fallback` | the fallback image (HZ 250, no hrtimers, MMC poll kept) |

## Running one scenario

Each script prints exactly one line, `SCENARIO <name>: PASS|FAIL|SKIP
<detail>`, and exits 0, 1 or 77. Examples:

```sh
python3 test/qemu/s01_boot.py
python3 test/qemu/s03_cores.py --only gb,nes
python3 test/qemu/s10_watchdog.py --case termpet
python3 test/qemu/os_gates.py idle --idle-s 60
python3 test/qemu/probe_bootloop.py -n 8 --screen screen-standin-termpet
FROG2000_ASD=$OUT/os/fallback/bisrv.asd FROG2000_NAME_SUFFIX=-fallback python3 test/qemu/s01_boot.py
```

- **Artefacts:** they go to `$OUT/test/<name>/`. A SKIP keeps the previous
  run's artefacts and writes `last-skip.txt` next to them.
- **Failures:** a FAIL or timeout adds a diagnosis line for each machine
  still running: how far the guest clock moved in 1 s of host time, the PC,
  CP0 Status, Cause and EPC, and "ERET LIVELOCK" when the CPU is stuck on
  an `eret`.

### How the scenarios build their inputs

- **Card:** `$OUT/sd` without `system/cores/*` and `bench/` (copied once to
  `$OUT/test/sd-base-<hash>`). Each scenario then adds overlays: the
  `/system/frog2000-debug` flag (markers on the UART), test ROMs, players,
  `/bench`, `/test/*` control files for the placeholder. `tools/mkimg.sh`
  writes the result as an MBR+FAT32 image.
- **Boot image:** the image under test, or a copy of it made with
  `tools/asdvariant.py` in which only the program the check needs is
  replaced: the placeholder or kfault as `/usr/bin/frog2000-launcher` (for
  `os-idle-launcher`, the placeholder plus the image's own launcher moved
  to `/usr/bin/frog2000-launcher.real`), a screen stand-in as
  `/usr/sbin/sf2000-screen`, an init mutant as `/init`.
  The kernel, device nodes and everything else stay the image's own.
- **QEMU command:** `-M sf2000 -cpu 24Kc -kernel ASD -drive if=none,id=sd0
  -icount shift=1,sleep=on,align=off -no-reboot -d guest_errors,unimp -D
  qemu.log`. QMP is on an abstract socket. The UART lines appear in
  `qemu.log` as `sf2000: uart: ...`. A watchdog reset ends QEMU and shows
  as `sf2000: watchdog timeout reset`.

## Mutations

```sh
sh test/mutations.sh                 # all, results in $OUT/test/mutations.txt
sh test/mutations.sh m11 m14         # by name prefix
FROG2000_SKIP_KERNEL_MUTANTS=1 sh test/mutations.sh   # all but the kernel builds
                                     # (m14/m15/m19/m41/m42/m44 then count as NOT-RUN, so it exits 1)
```

| Mutant | Broken | Caught by |
|---|---|---|
| m1 | screen stand-in re-arms WDT0 after the hand-off | s10 (reset) |
| m2 | launcher stand-in without the 127 row | s09 --mutant |
| m3 | the original QEMU (no battery-raw) | gate-battery |
| m4-m6 | abcheck.py: seq wrap, payload CRC, header CRC | abcheck_test |
| m7 | init without the WDT0 disarm after the reap | s10 termpet |
| m8 | init without its three stop-screen disarms | s10 ignore |
| m9 | init mounts without MS_LAZYTIME | probe-mounts |
| m10 | /dev/fb0 removed from the initramfs | s01 |
| m11 | init ignores the screen's early exit | os-noready |
| m12 | error screen without backlight_on() | os-exit5 (frog2k's screen, which leaves the backlight off) |
| m13 | no /run/frog2000-sd-failed | os-sdfail |
| m14 | kernel without patch 0001 | os-idle (CMD13 about 1/s) |
| m15 | kernel without patch 0003 | os-kfault (freeze) |
| m44 | kernel without patch 0015 | os-stray (words changed in page 0x00401000) |
| m16 | init waits 10 s, not 1 s, after the disk is listed | os-sdfail |
| m17 | frog2k's unpatched screen | os-splash (console frame) |
| m18 | Frog2000 screen lit from its start | os-splash (lit black) |
| m19 | kernel without patch 0005 | s12 midwrite (shared clusters) |
| m20 | 1 s grace also before any disk is listed (test build: card after 3 s) | os-sdlate |
| m21 | no-card deadline 3 s, not 10 s (test build: card never listed) | os-sdnocard |
| m22 | launcher without the splash hold (`launcher/build.sh` `FROG2000_LAUNCHER_SED`) | os-splash (splash lit about 80 ms) |
| m23 | launcher waits 2 s on every start, also without a boot record | os-relaunch (relaunched first frame late) |
| m24 | init's launcher-failure screen without the splash hold | os-exit5 --screen own |
| m25 | launcher without its own lit fallback (no lit flag: no 2 s hold) | os-nolit |
| m26 | init writes no boot record (`/run/frog2000-boot`) | os-splash (no hold) |
| m27 | boot log written without `/system/frog2000-debug` | os-bootlog |
| m28 | boot log opened with `O_CREAT` (created when the card has none) | os-bootlog [nofile] |
| m29 | splash shown and held also with no hand-off from the screen | os-nolit [noscreen] |
| m45 | the launcher reads no button while a list opens | s30 open (quick taps are lost) |
| m46 | the player reads a state in pieces of 128 KiB | s29 read (too long without a look at the buttons) |
| m47 | the Super NES player linked without the order of its core | layout-gate (the core does not begin at a multiple of 8 KiB) |
| m48 | one function of that order 32 bytes further on | layout-gate (1 function lies elsewhere) |
| m49 | abcheck: a core's name that only begins like the expected one counts for it | abcheck_test (one name case) |
| m50 | A saves over a state although a press before it may have been missed | s29 (the state is saved over) |
| m51 | m48 with the Genesis player | layout-gate (1 name lies elsewhere) |
| m41 | the sound driver sends 0x84 to DAC byte 2 at every wake, 0 right after it | s18 gm7 (not the recorded writes) |
| m42 | the sound driver's test set-up "earlier" sets SND0+0x58 bit 16 | s19 equiv (not frog2k-linux's registers) |
| m43 | launcher waits until its cache is written | s30 (quick taps are lost) |

- **Control:** `init/frog2000-init.c` must rebuild the image's `/init`
  byte for byte, so each init mutant differs from the shipped init by one
  line.
- **Kernel mutants:** they are built with `os/build.sh
  --without-patch=NNNN --placeholder --name=mut-...` in their own kernel
  directories; `m41` and `m42` with `--extra-patch=` and a patch that
  `mutations.sh` makes from the driver.
- **Exit status:** 0 when every mutant that ran was CAUGHT, the control
  holds and every required mutant ran.

## Other tools used by the tests

- `tools/mkimg.sh -o IMG [-s 256M] [--layout mbr|superfloppy] TREE [OVERLAY...]`:
  FAT32 card images.
- `tools/asdvariant.py info|check|extract|variant|selftest`: inspect boot
  images and swap initramfs files without rebuilding the kernel. A missing
  parent directory is created by `--put`.
- `tools/mksd.sh`: the release card tree and zip (see `os/README.md`).
- `tools/qemu-sf2000/build.sh build|revert|status`: the board model,
  QEMU patches 0001-0010 applied in order (battery-raw ... 0008 SND0
  audio model, 0009 MCU-mode panel, 0010 audio pins); it finds the applied stack by
  reverse-applying from the top and refuses a tree whose stack does not
  reverse cleanly; `status` prints `patched (0001..000N)` or
  `INCONSISTENT`.
- `test/fingerprint.py --fbench F --device RESULTS [--device OLDER] --rom-map MAP --roms DIR --bin-dir DIR --player-dir DIR --out DIR`:
  runs a job file's headless and in-player jobs under qemu-user (qemu twins
  of the card's binaries) and compares every video/audio hash with a device
  results file (ROM names to files and sha256 in a map of your own). A job with no row in the
  first device file counts as a failure; the per-job cache
  (`runs/NN.json`) is keyed on the argv and the sha256 of the binary and
  ROM it names. `--cost PLUGIN` adds the L1 cache cost model (per-core
  factors and the global refit), `--board` the board model's
  instructions per frame. Exit 1 on any difference or failure.
- `test/qemu/fp_sysbench.py --card DIR --roms DIR --rom-map MAP --fbench F --lines N,... --device RESULTS`:
  runs chosen job-file lines with the card's own device binaries on the
  board model, from the launcher's Benchmark row as on the console, and
  compares with a device results file; `--plugin` adds the cache plugin at
  the binaries' real addresses (the check to run on an old and a new card
  before shipping a relinked headless binary). ROMs are checked against
  the map's sha256. Run it under `flock` of the QEMU lock; it deletes its
  disk image and ROM overlay unless `--keep`.
