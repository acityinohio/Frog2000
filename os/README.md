<!-- SPDX-License-Identifier: MIT -->
# Frog2000 boot images (`os`)

This directory builds the Frog2000 boot images (`bisrv.asd`) for the Data Frog
SF2000, as described in `docs/design.md` §3. Each image holds:

- frog2k's stage-2 loader;
- a NOMMU Linux 7.1.4 kernel (stripped);
- the device tree;
- a gzip initramfs with `frog2000-init` (PID 1), `sf2000-screen` (frog2k's
  panel bring-up with the Frog2000 boot splash, `screen/`) and
  `frog2000-launcher`.

Throughout, `$OUT` is the build output directory. The scripts default to
it; set it in your shell at the top of the repository before running the
commands below:

```sh
OUT=build/out
```

## The images

| Image | Path | Kernel | Used for |
|---|---|---|---|
| main | `$OUT/os/bisrv.asd` | HZ 100 + hrtimers + NO_HZ_IDLE, exFAT off, all patches below | `/bios/bisrv.asd` on the card |
| fallback | `$OUT/os/fallback/bisrv.asd` | frog2k's exact `.config` (HZ 250, no hrtimers, exFAT on), the patches below but 0001 and 0014 | `/system/fallback/bisrv.asd`; copy it over `/bios/bisrv.asd` if the main image does not boot |
| test | `$OUT/os/test/NAME/bisrv.asd` | as main or fallback, optionally without one patch | QEMU tests and kernel mutants only |

- Both production images carry the same userspace: `frog2000-init`, Frog2000's
  `sf2000-screen` (`screen/build.sh`) and the real launcher
  (`$OUT/launcher/frog2000-launcher`).
- If the real launcher has not been built, the placeholder launcher from
  `test/placeholder` takes its place.
- A `manifest.txt` sits next to every ASD. It records the size, sha256, the
  `asdpack --check` result, the patches, the key config symbols, the command
  line, the initramfs size and file list, and the hash and size of each
  program in the initramfs.
- `System.map` also sits next to every ASD. It is used for debugging and by
  the kfault check.

### Kernel patches (`patches/`, GPL-2.0)

Each patch names the images it belongs to in a `Frog2000-Images:` header line.

| Patch | Images | What it does |
|---|---|---|
| 0001-mmc-hc15-poll-only-until-card-attached | main | Keeps `MMC_CAP_NEEDS_POLL` only until a card has attached. This stops the 1 Hz CMD13 card poll during play, but a slow first card init is still retried. |
| 0002-mips-sf2000-signals-for-low-loaded-programs | main, fallback | entry.S tells user frames from kernel frames by PC, using kernel text ranges. Programs loaded below 64 MiB then get signals (SIGKILL included) and are preempted. |
| 0003-mips-sf2000-nommu-tlb-exceptions-signal-or-oops | main, fallback | TLB refill, TLBL, TLBS and Mod go to `do_page_fault`. A user program gets SIGSEGV; kernel code gets its uaccess fixup or an oops. Without it, a NULL access freezes the console. |
| 0004-mips-sf2000-keep-exl-in-the-exec-frame | main, fallback | The exec frame keeps Status.EXL set, so interrupts stay masked until the final `eret`. Without it, an interrupt in the return path of an exec could leave the CPU stuck on the `eret`, a freeze. |
| 0005-fat-vfat-rename-remove-source-entry-first | main, fallback | A vfat rename deletes the source directory entry before it writes the target entry. Upstream writes the target first, so a power cut between the two (dirsync: two synchronous sector writes) left two entries sharing one cluster chain; deleting or truncating either later frees clusters the other still uses (card remounted read-only, data overwritten). Now such a cut leaves the old target and some lost clusters. Every `frog_ab` container create (identity cache, `ui.dat`, saves) renames. Found by `test/qemu/s12_powercut.py` (midwrite). |
| 0006-mips-sf2000-exception-return-breadcrumbs-in-the-reserved-page | main, fallback | frog2k's exception return (`restore_partial`) wrote three breadcrumb words to KSEG1 0xa13f0014..1f, physical page 0x013f0000, which is not reserved: whatever the allocator put there (page cache of a ROM, zip or save, tmpfs, user memory) had bytes 0x14..0x1f overwritten on every exception return. Now they go to 0xa7a10014, the breadcrumb page inside the reserved progress area (0x07a00000 + 64 KiB), which the syscall breadcrumbs already use. Found by `test/qemu/s14_bigrom.py`: zipped 32 MiB GBA ROMs failed their CRC every time (docs/design.md §2 "Large ROMs and memory"). |
| 0007-alsa-sf2000-pcm-sound-driver | main, fallback | The sound driver. The engine has its own ring, starts on silence and is checked against the clock before the amplifier goes on. A 10 ms supervisor repairs a consumer that stands still, jumps or leaves the ring (at most one re-initialisation a second); if nothing helps, sound goes to a null sink and the game runs on. A stop fades out and leaves silence in the ring; when the queue runs low the last 8 ms fade to zero instead of repeating. The amplifier is on only while there is sound. Read-only `health` (one line of counters). Tests: `os/test/topup.py`, `test/qemu/s15_audio.py`, `s16_soundpick.py`, `s18_sndmodel.py`, `s19_sndsurvive.py`, `s20_sndlog.py`; docs/hardware.md "Sound", docs/design.md §6.5. |
| 0014-mmc-hc15-sleep-while-a-write-runs | main | The SD driver sleeps (100-200 us between two looks) in the data phase of a DMA write instead of spinning on the only CPU, so a game runs on while a battery save is written, also when the card stops for a while; and it waits 1000 ms instead of 200 before it resets the controller. Reads, commands and the PIO path are unchanged. `test/qemu/s26_autosave.py` |
| 0015-mips-sf2000-no-breadcrumbs-in-the-syscall-path | main, fallback | frog2k's system call entry (`handle_sys`) wrote breadcrumbs to the same page through `k0`, with interrupts open. An interrupt in between leaves another address in `k0` (0x80401000), so the rest went to physical page 0x00401000, bytes 0x14..0x1f and 0x80..0xa7: whatever the allocator had put there, a file in memory, a program, a save. Found on a console (12 wrong bytes in a file, issue 83). Nothing reads them, so they are gone; that also saves 15 uncached writes in every system call. `test/qemu/os_gates.py stray` |

### Boot splash (`screen/`)

`screen/build.sh` builds the `sf2000-screen` both images carry:

1. frog2k's `userspace/sf2000-screen.c` compiled with frog2k's exact recipe
   must rebuild `build/rootfs-full/usr/sbin/sf2000-screen` byte for byte
   (the patch base is the source of the binary Frog2000 shipped before);
2. `screen/patches/0001-frog2000-boot-splash.patch` (MIT, everything under
   `FROG2000_SPLASH`) is applied and `screen/mksplash.py` generates
   `frog2000-splash.h`: an original 320x240 pixel-art picture (the frog beside
   the word "Frog2000", the six systems in a row at the bottom), 31 colours,
   3,299 runs, 6,598 bytes of RLE;
3. compiled with `-DFROG2000_SPLASH`, stripped (122 KB instead of frog2k's
   178 KB with debug info; the gzip initramfs is 4.8 KB smaller) and
   audited.  `$OUT/os/screen/splash.png` is the picture as the panel shows
   it (after the RGB565 round trip); `$OUT/os/screen/sf2000-screen.frog2k`
   is the identity build, the timing reference of `os_gates.py splash`.

What the patch changes, only on the browser boot path frog2000 uses
(`SF2000_BOOT_VISUAL=browser` on the command line):

- the backlight stays off from the screen's start through the ~1.9 s
  panel init and the RGB hand-off (frog2k lit it at start: about 2 s of
  lit black, then the board's magenta VPO background and frog2k's kmsg
  console, then a backlight blink when the screen stopped);
- the frame the panel is initialised with, the hand-off's conditioning
  frame and every later present are the splash (decoding it takes about
  1.4 ms); the kmsg console is never drawn;
- the backlight goes on once the RGB scanout shows the splash ("frog2000
  splash lit" in the kernel log) and stays on: the screen no longer
  switches it off when frog2000-init stops it, and the launcher's first
  frame replaces the splash;
- at that moment the screen writes the time (CLOCK_MONOTONIC
  microseconds) to `/run/frog2000-splash-lit`, before its ready flag.

Panel-init delays are unchanged.  The splash is held for 2 s once per
boot (with 500 ms it was over too soon after about 5 s of dark start-up),
in the launcher
(`launcher/main.c` "Boot splash", `L_SPLASH_HOLD_US`):

- frog2000-init writes `/run/frog2000-boot` (its stage times as `key=value`
  lines) just before it starts the launcher for the first time; a
  launcher that finds it is the boot's first start.  A return from a game
  is not a launcher start (20-40 ms from the player's exit to the list),
  and a launcher frog2000-init restarts finds no record (first frame 25-42
  ms after its start; `os_gates.py relaunch`): neither shows or waits for
  the splash.
- right after opening the framebuffer, the first start presents the same
  splash itself (`launcher/frog2000-splash.h`, generated by the same
  `screen/mksplash.py`; `screen/build.sh` fails if the two headers differ)
  and switches the backlight on.  If the screen lit it, nothing visible
  changes; if the device's scanout changed when the framebuffer was
  opened, the splash is back on it before anything else.
- it waits until the splash has been lit for 2 s, counted from the
  screen's `/run/frog2000-splash-lit` time.  Without that flag (the screen
  failed, or lit nothing) the launcher's own present is the lit time, and
  it writes the flag (`<us> launcher`) for init's error screen: the hold
  is never a dark one, and never more than 2 s from now.
- if the screen never handed the display over (no lit flag, and init's
  record does not say `screen=ready`: the screen died or hung before the
  RGB scanout ran), nothing the launcher presents reaches the panel, so
  it shows no splash and does not hold: the menu comes at once, as before
  the splash existed (`os_gates.py nolit`, case noscreen: first frame
  25-75 ms after the launcher start, its own start-up work, no 2 s of lit
  black).
- then it draws the systems screen (or "SD card not readable" / "No games
  found": they wait the same way) and removes the flag and the record.

The wait covers only what launcher start-up did not (about 55 ms after the
screen's ready flag, plus the SD scan and the first frame's drawing): QEMU
main image, lit at t_ms 2,186, launcher started 2,243, waited 1,916 ms,
first frame 4,186 (2,686 with the 500 ms hold).  frog2000-init's
launcher-failure screen also waits for lit + 2 s when no launcher got as
far as its first frame.  `os_gates.py splash` measures the splash as seen
(sampled every 10 ms) and checks it against frog2k's screen;
`os_gates.py nolit` checks the launcher's own splash when the screen
leaves no flag (flag missing, splash unlit) and the no-hold path when
there was no hand-off at all.

### Boot log (`/system/frog2000-boot.log`, debug cards only)

With `/system/frog2000-debug` on the card (an empty file; it also turns on
the `frog2000:` markers), the launcher writes `/system/frog2000-boot.log`
10 s after its first frame, or just before it starts a game if that is
sooner.  One write per boot, `pwrite` of 8,192 bytes (text, then spaces
and one final newline) at offset 0, then
`fdatasync`.  The shipped placeholder (`os/frog2000-boot.log`) is padded the
same way after its note.

The launcher never creates, extends, truncates or renames the file.  The
card ships it pre-allocated: `os/frog2000-boot.log` (8,192 bytes of
placeholder text) goes to `/system/frog2000-boot.log` in every card zip
(`tools/mksd.sh`), so the PC that unpacks the zip allocates it.  If the
file is missing or not exactly 8,192 bytes the launcher writes no log
(marker `bootlog: skipped (...)`).  The reason: creating a file on vfat
is not power-cut safe.  The first version created it with `O_CREAT`, and
a cut after the 5th block write of that creation (QEMU, blkdebug) left a
directory entry (8,192 bytes, start cluster) pointing at clusters still
free in the FAT; every later boot's write into it hit `fat_get_cluster:
invalid cluster chain` and the kernel set the whole card read-only for
the session (saves, SRAM, `ui.dat` failing silently).  Rewriting an
existing file in place changes only its data sectors: no FAT, directory
or size update (the new mtime stays in memory under `lazytime`).  A cut
can leave the old log, the new one, or a mix of the two.  `os_gates.py
bootlog` checks it:

- no flag: the placeholder is unchanged, and the boot's only write is
  the FAT dirty flag;
- flag but no file: nothing is created, and the only write is again the
  dirty flag;
- flag and file: the log is written with the same clusters as shipped,
  and every write except the dirty flag's lands in the log's data
  sectors;
- a second boot changes only those sectors;
- a power cut after each block-layer write of the log's boot (the s12
  blkdebug method), until a run in which no write was dropped: the card
  holds the old or the new log, whole; fsck is clean after every cut, and
  the next boot mounts read-write and writes the log again.  QEMU's card
  model hands the log's 16-sector write to the block layer as one
  request, so there are two cut points (before it, after it); a tear
  inside it, possible on a real card, can only mix two boots' text in the
  log's own sectors.

The log is not written at battery CUTOFF, the launcher's rule for all of
its card writes (`ui.dat`, the identity cache).  It waits, looking again
once a second, and goes out once the reading has left CUTOFF, so a bogus
start-up reading still gets logged, with `deferred_ms=`.  The log buffer
(8 KB) and the journal table are allocated only when the log is written,
on debug cards: they cost nothing while a game runs.  Without the flag
file nothing is written.  Sections:

- `[frog2000-init]`: init's record: `init_start_ms`, `screen_spawn_ms`,
  `sd=<device>|failed [why=] sd_ms`, `screen=ready|exit|timeout|spawn-failed
  [status=] screen_ms`, `lit_us_at_screen_stop=<us>|missing`,
  `launcher_spawn_ms`;
- `[launcher]`: `launcher_start_ms`, `splash_lit_ms` and `lit_by`
  (sf2000-screen or launcher), `splash_present_ms`, `hold_start_ms`,
  `hold_end_ms`, `waited_ms`, `first_frame_ms` and the screen shown,
  `splash_seen_ms`, `fallback=` (none, or which path was taken);
- `[battery]`: the start-up reading (`seed`) and the reading when the log
  is written (`now`), read only from `frog_batt` (plus its cold-start
  fields where the battery module has them);
- `[clock]`: CP0 Count read at the splash present and the hold end: its
  rate (`cp0_hz`; 459 MHz after frog2k's PLL switch) and
  `pre_linux_ms_lower_bound`, the time before Linux started if Count ran
  from 0 at power-on (boot ROM, stock loader reading BISRV.ASD, frog2k's
  loader; QEMU: 114 ms).  It assumes that no loader reset Count and that
  Count did not wrap before the splash (32 bits wrap every 9.36 s at
  459 MHz).  A negative value proves one of these happened, but a
  positive one does not prove neither did: a loader that reset Count
  shortly before Linux leaves a small positive value, so the figure is a
  lower bound only if Count really ran from power-on;
- `[journal]`: frog2k's progress journal (KSEG1 0xa7a00000): the screen's
  performance marks (`screen-panel-init-us`, `screen-rgb-ready-us`, ...)
  and any abort or failure mark;
- `--- end ---`.

### Where the dark start-up goes

On the console about 5 s pass from the power switch to the splash [DEV].  In QEMU (guest time from Linux's start) the parts after Linux
starts are:

| stage | QEMU | device |
|---|---|---|
| boot ROM + stock loader reading BISRV.ASD (4.37 MB) + frog2k's loader | 114 ms (CP0) | unknown: the boot log's `pre_linux_ms_lower_bound` |
| kernel to frog2000-init | 152 ms | expected similar (same CPU clock) |
| sf2000-screen panel init (`screen-panel-init-us`) | 1,913 ms | fixed delays in frog2k's panel sequence, the same |
| hand-off to RGB scanout (`screen-rgb-ready-us`) | +120 ms, lit at 2,186 ms | similar |

So about 2.2 s of the dark time is Linux + the panel init, and the
remaining ~2.5-3 s on the device is most likely the stock bootloader
reading the 4.37 MB BISRV.ASD from the card (a slow SPI/SD-mode read
before Linux; QEMU loads it instantly).  The boot log measures it.
Options, none applied (they need a device measurement first):

- a smaller BISRV.ASD: the stripped vmlinux is 4.35 MB uncompressed.  A
  self-decompressing kernel (zboot; size not measured, gzip typically
  halves a kernel) or a trimmed config would cut the loader's read
  roughly in proportion, at the cost of decompression time (not measured)
  and of a boot path never tried on the device; worth it only if the
  read is slow, which the boot log will show.
- the panel init's ~1.9 s are frog2k's fixed delays: not changed (they
  are what makes the panel come up reliably), and the backlight must not
  go on before the splash is on the RGB scanout (it would show lit black
  and magenta, as frog2k did).
- `SF2000_BOOT_HOLD_MS=750` on the command line is read by nothing in
  the image (no hidden 750 ms wait); the stage-2 loader's own delays are
  microseconds.

### Kernel configuration

- The base is frog2k's `build/linux-sf2000-full/.config`.
- `kernel.fragment` (main) or `kernel-fallback.fragment` is merged on top
  with `merge_config.sh`, then `olddefconfig` runs.
- `build.sh` fails if any fragment line did not survive.
- The command line is the same on both images: `console=ttyS0,115200
  loglevel=4 init=/init initramfs_async=0`, plus frog2k's `SF2000_BOOT_*`
  screen words (`SF2000_BOOT_VISUAL=browser` also selects the splash),
  with no `earlycon`.

### initramfs (`initramfs.list`, gen_init_cpio format)

- `/init` (frog2000-init), `/usr/sbin/sf2000-screen`, `/usr/bin/frog2000-launcher`.
- Directories `/proc /run /tmp /mnt/sd /usr/bin /usr/sbin`.
- Static device nodes: `console null kmsg ttyS0 mmcblk0 mmcblk0p1 mmcblk0p2
  ge fb0 snd/pcmC0D0p`.

It is compressed with `gzip -9 -n`. `INITRAMFS_PAD` zero bytes (default
32768) follow the stream:

- the kernel's unpacker skips them;
- `tools/asdvariant.py` uses them, so test variants can carry larger
  files than the original.

## Prerequisites (all read-only)

- frog2k-linux built at `$WORK/frog2k-linux`. `build.sh` needs these files
  from it:
  - `build/linux-sf2000-full/.config`;
  - `build/sf2000.dtb`;
  - `build/linux-loader-full*.o` (if they are missing, they are compiled
    from `boot/` with frog2k's LOADER_CFLAGS);
  - `tools/asdpack.c`;
  - `build/rootfs-full/usr/sbin/sf2000-screen`.
- The shared kernel tree `build/in/linux-7.1.4`. It is copied
  to `$OUT/kernel-src*` before any patch is applied and is never written.
- The toolchain
  `build/in/toolchain/mipsel-unknown-linux-uclibc`.
- `ccache` (cache in `$OUT/kernel-ccache`).
- `tools/audit.sh`. Every program put in the
  initramfs must pass it.

## Building

Run these from `frog2000/`:

```sh
os/build.sh                      # main image    -> $OUT/os/bisrv.asd
os/build.sh --fallback           # fallback image -> $OUT/os/fallback/bisrv.asd
os/build.sh --clean              # main image, kernel rebuilt from a fresh source copy
os/build.sh --fallback --clean
os/build.sh --dev                # development image -> $OUT/os/dev/bisrv.asd
os/build.sh --help               # all options
```

The steps are incremental:

- the kernel source copy is redone when a patch or the shared tree changes;
- the config is redone when a fragment changes;
- vmlinux is rebuilt when the config or the initramfs changes.

The last line printed is `ASD=<path>`.

- **Time:** a `--clean` build took 131 s (main) and 157 s (fallback) with a
  warm ccache on the shared 4-core host, and about 5-10 min each with a cold
  one.
- **Parallelism:** use `JOBS=3` (the default is 2). Only one kernel build
  runs per kernel directory at a time (flock).
- **Reproducing the card's images byte for byte:** build with ccache on (the
  default) and at the same absolute `$OUT` path the card was built at.
  - ccache's base-dir rewriting is what puts the relative
    `../kernel-src/...` `__FILE__` strings into vmlinux; with
    `CCACHE_DISABLE=1` those strings are absolute and vmlinux comes out
    about 8 KiB smaller.
  - `arch/mips/vdso/vdso.so.dbg` embeds the absolute kernel build directory,
    so at another `$OUT` the vDSO and vmlinux build-ids differ (44 bytes of
    the ASD).
  - The cache may be cold. To rebuild into a private directory and still
    compare, bind-mount it over the original `$OUT` path in a private mount
    namespace (`unshare -m` plus `mount --bind`). 

Options:

| Option | Meaning |
|---|---|
| `--launcher=PATH` | put another audited static PIE in as `/usr/bin/frog2000-launcher` |
| `--placeholder` | use the placeholder launcher (`test/placeholder`) |
| `--screen=PATH`, `--init=PATH` | replace `sf2000-screen` or `/init` (test images only) |
| `--debug-initramfs` | add `/etc/frog2000-debug`, so markers are on from boot (test images only) |
| `--name=NAME` / `--out=FILE` | write a test image to `$OUT/os/test/NAME/bisrv.asd` or FILE |
| `--without-patch=NNNN` | leave out one patch (test images only); builds in `$OUT/kernel-src-VARIANT-without-NNNN` and `$OUT/kernel-VARIANT-without-NNNN`, never in the production kernel directories |
| `--extra-patch=FILE` | apply one more patch after the others: a fault made on purpose (test images only); directories of its own in the same way, `...-with-NAME` |
| `--kernel-only` | stop after vmlinux |

A custom init or screen, `--debug-initramfs`, `--without-patch` and `--extra-patch` cannot
overwrite a production path; they need `--name` or `--out`.

Check an image:

```sh
$OUT/os/tools/asdpack --check $OUT/os/bisrv.asd       # LCFG size + CRC
python3 tools/asdvariant.py info $OUT/os/bisrv.asd    # initramfs listing and slot
python3 tools/asdvariant.py selftest $OUT/os/bisrv.asd
cat $OUT/os/manifest.txt
```

## SD card

`tools/mksd.sh` assembles the card tree (`$OUT/sd`) and `$OUT/Frog2000-sdcard.zip`:

- `/bios/BISRV.ASD`: the main image;
- `/system/fallback/BISRV.ASD`: the fallback image;
- the players and licences, and `/bench` on the development card.

It also checks both ASDs and the bootloader's `/bios` entry-count quirk.

```sh
tools/mksd.sh --asd $OUT/os/bisrv.asd --fallback $OUT/os/fallback/bisrv.asd \
              --players $OUT/player --bench-bin $OUT/bench/device
```

The usual way is `tools/build-card.sh`, which builds everything and then
runs `mksd.sh`; `--dev` makes the development card (the benchmark in the
launcher and `/bench` on the card).

mksd also collects the licences: Frog2000's MIT `LICENSE`, each shipped
core's licence from its pinned source tree (Gambatte GPL-2.0, QuickNES
GPL-2.0 plus the LGPL-2.1 text of blargg's Nes_Emu files, PicoDrive's
non-commercial licence, gpSP GPL-2.0, Beetle PCE Fast GPL-2.0-or-later),
libretro-common's MIT notice, libfrog's third-party code, the kernel,
uClibc-ng and frog2k. Our own Super NES core comes with Frog2000's
`LICENSE`, as `core-snes-LICENSE.txt`.
A shipped player without a core licence fails the card.

## frog2000-init (`init`)

`init/frog2000-init.c` is built by `init/build-init.sh` (static
PIE, about 22 KB). It implements docs/design.md §3.2:

1. mount `/proc`;
2. start `sf2000-screen` and pet WDT0 every 100 ms;
3. mount the SD;
4. raise the console level if `/mnt/sd/system/frog2000-debug` exists;
5. wait for the screen's ready flag, with a 30 s deadline;
6. stop the screen with WDT0 disarmed on every path;
7. start the launcher at nice -20 and relaunch it when it exits; after 5
   exits within 10 s, show the error screen (once the boot splash has
   been lit for 2 s, if no launcher got as far as its first frame); just
   before the first start it writes `/run/frog2000-boot`, its stage times,
   which marks the launcher's start as the boot's first (splash, hold,
   boot log);
8. never call `reboot()`.

The SD mount in step 3:

- devices: `/dev/mmcblk0p1`, then `/dev/mmcblk0`, every 20 ms, each one
  only once `/proc/partitions` lists it;
- it gives up 1 s after the card's disk (`mmcblk0`) appears in
  `/proc/partitions` if neither mounts (a card that is there but has no
  usable FAT: blank, no partition, exFAT/NTFS, damaged boot sector, read
  errors), or after 10 s if no disk ever appears (no card, or a card whose
  initialisation keeps failing: the MMC core retries every second and may
  spend up to 2 s in ACMD41 for a slow card, see the comment at
  `SD_DEADLINE_MS`); the error line says `why=unreadable` or
  `why=no-card` and `disk_listed_ms`.  The 1 s wait runs during the
  screen's ~2 s panel init, so on a blank or damaged card the launcher's
  "SD card not readable" screen comes when the systems screen would have
  (QEMU: init gives up at t_ms 1,160, the error screen is lit at about
  4.2 s of guest time after the 2 s splash hold, 2.7 s with the earlier
  500 ms hold, 2.2 s before any hold; before the 1 s grace, 10.2 s and
  10.3 s);
- type `vfat`;
- flags `noatime,lazytime,dirsync`;
- options `utf8=1,shortname=mixed`.

Markers have the form `frog2000: init <step> t_ms=<CLOCK_MONOTONIC ms> ...`.
They reach the UART only when the card has `/system/frog2000-debug`.
Errors (`frog2000: init error ...`) always reach it.

## The power switch

The SF2000 has no shutdown: it is switched off with its slide switch, at
any moment.  What Frog2000 does about it:

- **Boot writes nothing but one bit.**  Linux sets the FAT "dirty"
  flag (bit 0 of byte 0x41 of the partition's boot sector, one sector
  write) when it mounts the card read-write and clears it only at an
  unmount, which Frog2000 never does; once set, it is never written again
  (the kernel only notes it).  So a card's first boot writes that sector
  (QEMU: about 0.27 s after power-on) and every later boot writes nothing
  at all, including 40 s idle on the systems screen
  (`s12_powercut.py`, phase writes: the card image is byte-identical
  before and after).  The stage-2 loader writes only into an existing
  `/log.txt` (frog2k's boot log; Frog2000 cards have none).  A PC may offer
  to "scan and fix" the card because of the flag: harmless, and the fix
  does not need to be accepted.  If it is accepted, the PC clears the
  flag and the next Frog2000 boot writes that one sector again (same as a
  first boot).  The flag is not pre-set by `mksd.sh`: a card that is
  already "dirty" when it leaves the PC makes the PC ask about it at once.
- **The menus write only what changed.**  Idling or browsing writes
  nothing.  Opening a game list after ROMs were added or removed writes
  that system's identity cache (`/SYSTEM/cache/<sys>.ids`, a frog_ab
  container, synced; `s12_powercut.py` phase midwrite cuts it at every
  write), and starting a game writes `ui.dat` (the cursor positions to
  come back to) the same way.  Games write their saves and states.
- **Mount options:** `noatime` (reads never write), `lazytime`, `dirsync`
  (directory changes are written before the call returns),
  `errors=remount-ro` (the default).  `flush` is not used: it adds a
  100 ms sleep to every close of a written file and makes no write safer
  than the explicit `fsync` Frog2000's writers already do.  The kernel's
  writeback timers stay at their defaults: every Frog2000 writer syncs
  explicitly (frog_ab containers: saves, `ui.dat`, the identity cache;
  bench results), so a shorter writeback interval would only move the
  FSInfo free-count update closer to a switch-off.
- **Renames:** kernel patch 0005 (above).
- **What a cut can leave** (QEMU, `s12_powercut.py`, fsck.vfat -n after
  every cut): the dirty flag, a stale FSInfo free count, FAT copy 2
  lagging FAT copy 1, and lost clusters (space allocated to a file that
  was being written; a PC's check gives it back).  None of them changes a
  file.  A save or setting being written at the moment of the cut is
  either the old or the new version (frog_ab's two halves, `s06`); the
  identity cache is rebuilt.

What cannot be tested in QEMU: what the card's own controller does with a
sector it was programming when the power went (QEMU completes every write
command).  SD cards are designed for sudden power loss at the sector
level; the risk that remains is the card's, not the file system's.

## Testing

See `test/README.md`. In short:

```sh
bash test/run-all.sh -j 3                    # everything, main and fallback images
python3 test/qemu/os_gates.py boot           # one OS check on the main image
python3 test/qemu/os_gates.py splash         # the boot picture, sampled every 10 ms
python3 test/qemu/os_gates.py relaunch       # the splash hold only once: game quit, relaunch
python3 test/qemu/os_gates.py nolit          # no lit flag: the launcher lights and holds the splash
python3 test/qemu/os_gates.py bootlog        # /system/frog2000-boot.log only with /system/frog2000-debug
python3 test/qemu/os_gates.py sdcorrupt --card exfat   # an unusable card
python3 test/qemu/os_gates.py sdlate         # a card attaching after 3 s (init test build)
python3 test/qemu/os_gates.py sdnocard       # a card that never attaches: the 10 s deadline
python3 test/qemu/s12_powercut.py            # power cuts at boot and mid-write
FROG2000_ASD=$OUT/os/fallback/bisrv.asd FROG2000_NAME_SUFFIX=-fallback \
    python3 test/qemu/os_gates.py idle       # the same on the fallback image
sh test/mutations.sh                         # mutants of init, the initramfs and the kernel
```

## Reference numbers

Guest time in QEMU (`-icount shift=1,sleep=on`), main image [MODEL]. Only
the console shows the real start time, power draw and card behaviour.

| | |
|---|---|
| splash lit | about 2.2 s after Linux starts (1.9 s of it are the panel's fixed delays) |
| splash seen | 2.0 s, in one piece |
| first list | about 4.2 s |
| game quit to the list | 20 ms (fallback image 40 ms) |
| relaunched launcher to its first frame | 25 ms (fallback 42 ms) |
| "SD card not readable" lit | 4.1-4.2 s |
| no card at all: init gives up | 10 s |
| idle on the systems screen | about 40 context switches and 40 timer interrupts a second, no card access |
| card writes, first start / later starts | one sector (the FAT's dirty flag) / none |

The only interrupt line that moves at idle is the timer. The launcher scans
the pad at 60 Hz while a button is held, art is decoded or within 1 s of the
last input, and otherwise every 50 ms (`launcher/main.c` "Pacing"); the
extra latency of a first press out of idle is about 50 ms at most.
