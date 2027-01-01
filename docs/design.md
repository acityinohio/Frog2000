# Design of Frog2000

How the system works now, and why it is built that way. The section numbers are fixed: comments in the code
point to them ("docs/design.md 6.11"). If this text and a header in `lib/include` differ, the header is right.

Names: C identifiers `frog_`/`FROG_` and, inside the core patches, `FROGOS_` macros and section and file names are from the time when the project was called FrogOS. They stay: players never see them, and patches, order files and tests name them.

Marks: **[DEV]** measured on a console, **[MODEL]** from the simulator, **[INF]** inferred, not proven. Words such as
"round 5" in comments of the code number the steps in which the system was built; they have no other meaning.

- [1. Architecture](#1-architecture)
- [2. SD card layout](#2-sd-card-layout)
- [3. OS image](#3-os-image)
- [4. libfrog](#4-libfrog)
- [5. Launcher](#5-launcher)
- [6. Player](#6-player)
- [7. Cores](#7-cores)
- [8. Benchmark](#8-benchmark)
- [9. Testing](#9-testing)
- [10. Rules](#10-rules)
- [11. Deferred](#11-deferred)

## 1. Architecture

```
console's loader -> /bios/BISRV.ASD: loader, Linux 7.1.4 without an MMU, device tree, initramfs
  frog2000-init      first program: panel, card, then the launcher; starts it again when it ends
    frog2000-launcher  the menu; stays in memory
      frog2000-<core>  one player with one emulator linked in; ends, and the menu is back
```

One program at a time owns the screen, the buttons and the sound. Programs talk by arguments, exit codes and a few
files. There are no daemons, no sockets and no shell: with one small CPU, everything that wakes up takes time from the
game.

## 2. SD card layout

`lib/include/frog_sys.h` is the contract.

```
/bios/BISRV.ASD                boot image; the only file in /bios (hardware.md, "The rule of four")
/rom/<system>/                 games; /roms works too, in any letter case
/rom/<system>/art/<key>.png    own picture of a game (.jpg too); <key> is the file name without its ending
/save/<system>/<key>.sav       battery save
                    .sta .st2 .st3 .st4   save states of slots 1 to 4
                    .pic .pi2 .pi3 .pi4   their small pictures; may be deleted
                    .slt                  the slot used last; may be deleted
/system/cores/frog2000-<core>  players
/system/titles/<system>.db     game names by checksum and file name
/system/art/<system>.pak       optional art pack
/system/cache/<system>.ids     which file is which game; made by the launcher, may be deleted
/system/ui/ui.dat              cursor memory, alone in its folder
/system/bios/gba_bios.bin      optional Game Boy Advance BIOS
/system/fallback/BISRV.ASD     the same system with a more cautious kernel
/system/licenses/              licences
/system/frog2000-log.txt       notes on sound, picture and speed of each game (6.5 "Health log")
/system/frog2000-boot.log      boot log, 8 KB, rewritten in place only with frog2000-debug
/system/frog2000-debug         a file you make: boot log and more messages on the serial port
/bench/                        development card only
```

**What the package holds.** The zip is unpacked over cards in use. So it holds Frog2000's own files and nothing else: no
`/rom`, no `/save`, nothing that the launcher, a player or the art pack writes, and no entries for folders. A file
manager that replaces folders would otherwise delete what is in them. `tools/bundlecheck.py` has the list of
allowed files. Programs make the folders they need. An update deletes nothing: a card that had release 1.0 keeps
`/system/cores/frog2000-snes9x2005`, `/system/cores/frog2000-picodrive` and, if a Super FX game ever crashed on it, `/system/frog2000-superfx-off`. Nothing reads them any more.

**Systems.** Folder names are compared without case, spaces, `-` and `_`.

| id | folder names | game files | core |
|---|---|---|---|
| gb | gb, gameboy | .gb | gambatte |
| gbc | gbc, gameboycolor, gameboycolour | .gbc .gb .cgb | gambatte |
| gba | gba, gameboyadvance | .gba | gpsp_multicore |
| nes | nes, famicom, fc, nintendo | .nes | quicknes |
| snes | snes, supernintendo, sfc, superfamicom | .sfc .smc | snes |
| genesis | genesis, segagenesis, md, megadrive | .gen .md .bin .smd | genesis |
| sms | sms, mastersystem, segamastersystem, markiii, segamarkiii | .sms | genesis |
| gg | gg, gamegear, segagamegear | .gg .sms | genesis |
| pce | pce, pcengine, tg16, turbografx16, turbografx | .pce | pce_fast |

The cores `snes` and `genesis` are our own, frog2000-snes and frog2000-genesis: a core that we wrote is called frog2000-ID, and here stands its ID ([AGENTS.md](../AGENTS.md), "Cores of our own").

A `.zip` works in every folder; one for Game Boy may hold any of the three Game Boy types. The core `genesis` chooses between Master System and
Game Gear by the ending: the few Game Gear cartridges that hold a Master System game are called `.sms`, so the folder `gg` takes them too.

The numbers of the systems (`frog_sys_t`, in this order from 0) are written in saves and must never change. A new system goes to the end.

**Large ROMs and memory** (`player/content.h`, `lib/include/frog_zip.h`). Without an MMU every allocation is one
block of memory in one piece, rounded up to a power of two, and nothing moves pages together again. A 4 MiB game that needs an
8 MiB copy can fail while 60 MiB are free. The rules:

- One copy of the game in memory. A zip is unpacked straight into a buffer of the exact size, from small reads.
  Cores that copy the game themselves get the buffer, and it is freed right after. gpSP reads a file: in RAM when
  there is room for two copies and 16 MiB more, else on the card.
- What was read from the card is dropped from the page cache as it goes (`POSIX_FADV_DONTNEED`), because cached pages break up
  the large free blocks.
- Before a core starts, the player drops the page cache if no large block is free.
- A game that does not fit ends with exit code 5 and a message, also when an allocation inside a core fails before the first
  frame.
- A program itself needs one block for its image (4 MiB, QuickNES 2 MiB). The launcher checks for it before it starts
  one.
- The kernel's exception return used to write into memory that was not reserved; kernel patch 0006 moves that. Its
  system calls could do the same when an interrupt came at the wrong moment; patch 0015 removes that.

**Names.** The key of a game, for its saves and art, is the file name without the ending. The shown name drops tags in
brackets and moves a trailing ", The" to the front. Lists are sorted without case, numbers by value.

## 3. OS image

`os/build.sh` makes the images, [os/README.md](../os/README.md) describes them.

### 3.1 Kernel

Linux 7.1.4 as frog2k-linux cuts it down and patches it, plus `os/patches`, with `os/kernel.fragment` over its configuration:

- 100 Hz with high-resolution timers. Never fewer ticks without them: the pacer sleeps with `clock_nanosleep`.
- FAT only, `loglevel=4` (a serial console at 115200 baud would slow the start).
- The card is polled only until it has answered once (patch 0001).
- Signals, memory faults and exception returns that work for programs without an MMU (0002 to 0004, 0006), and system calls that write
  only where they should (0015).
- A rename on FAT that a power cut cannot turn into two files with the same clusters (0005).
- The sound driver (0007), a drawing engine that is not disturbed while it works (0013), a card driver that sleeps while the
  card writes (0014).

The **fallback image** has frog2k's own kernel configuration (250 Hz, no high-resolution timers), the bug fixes, and neither 0001 nor
0014. It is for consoles or cards on which the main image does not start. Games run in the plain screen mode there.

### 3.2 frog2000-init

`init/frog2000-init.c`, the first program:

1. Mounts `/proc` and starts `sf2000-screen`, which brings up the panel, shows the start picture and then turns on the
   backlight. Init keeps the watchdog quiet meanwhile.
2. Mounts the card in parallel: `vfat`, `noatime`, `lazytime`, `dirsync`, names in UTF-8. It tries every 20 ms and gives up one second after a card was
   seen without a usable file system, or after 10 s without a card. Then the launcher shows "SD card not readable".
3. Stops the screen program and disarms the watchdog, before and after, so that no way of ending can leave it armed.
4. Starts the launcher and waits. When it ends it is started again; after five ends within ten seconds init shows an error
   screen and stops.

The start picture stays for two seconds from the moment it was lit. Only what the launcher's own start does not fill is
waited for. Coming back from a game never waits.

There is no shut-down: the slide switch cuts the power, and everything is built for that.

### 3.3 initramfs

`os/initramfs.list`: init, the panel program, the launcher, device nodes, empty folders. The release image has no trace of the
benchmark: the launcher shows its entry only when the image has `/etc/frog2000-dev`, which `os/build.sh --dev` puts in.

### 3.4 QEMU board model (test only)

`tools/qemu-sf2000` patches frog2k's board; see [testing.md](testing.md).

## 4. libfrog

`lib/include/*.h` are the contract, `lib/src` the code.

| Module | What |
|---|---|
| `frog_hw`, `frog_fb`, `frog_panel`, `frog_screen`, `frog_follow`, `frog_gscan` | time, backlight, pages, screen modes |
| `frog_pad` | buttons, read by the program that needs them; repeat |
| `frog_batt` | battery steps |
| `frog_ab` | safe files (below), CRC-32 |
| `frog_sys`, `frog_zip`, `frog_title`, `frog_image` | names, folders, zips, game names, art |
| `frog_draw` | text and shapes for the menus |
| `frog_snd`, `frog_resample`, `frog_tick`, `frog_log` | sound set-up, rate, menu tick, the log |
| `frog_coreopts` | the one fixed table of core options |

**A/B container** (`frog_ab.h`). A file with two halves, each with a header, a sequence number and checksums. A write goes into the
older half: data, flush, header, flush. A cut leaves the newer half as it was. A new or larger file is written as `<name>.new`,
flushed and renamed; a reader that finds the file missing or empty looks for a complete `.new`. The header also
names what is inside: kind (1 battery save, 2 state, 3 cursor memory, 4 identity cache, 5 picture, 6 slot), system, core, version of the core's
state format, and size and checksum of the game. A state of another game or core is refused.

The core's name in these headers is `save_core` of the table in `lib/src/frog_sys.c`, not the core that runs. It never changes: for the
Super NES it is `snes9x2005`, for Genesis, Master System and Game Gear `picodrive`, which were on the first cards. So a battery save, whose bytes do not depend on the core, loads on older and
newer cards alike. The states of an old and a new core have the same name and other versions: 3 and 1 for those two, and 1000 + the version of our own core.
So each core refuses the states of the other: the slot shows as empty, and the file stays until somebody saves there.

## 5. Launcher

`launcher/main.c` begins with an outline. It draws only when something changes. While a button is held, art is read or a
second after the last press it runs at 60 loops a second; otherwise it wakes 20 times a second to look at the buttons.

### 5.1 Screens

- **Systems:** the systems that have games, in a fixed order, with the number of games. Seven rows fit; when
  there are more the list scrolls and the header shows the place ("3/9"). After power-on the cursor is on the one used last. Without games: "No games yet." and how to make the folders.
- **Games:** 11 rows, names of up to 20 characters, longer ones scroll after half a second; at the right a box of 144 x 192 for the
  art. Up/Down repeat and wrap, L/R jump 12 rows.
- **While a list opens** its folder, the title databases (the first time after a change of the card they are read whole) and the first picture come from the
  card, on a slow one for a second or more. The buttons are read between all these steps (`menu_look()`), and once the list is on the screen the presses count one
  after the other. Two things do not: repeats of a button that is held, and an A before any other button, because that is somebody who saw nothing happen
  and pressed the A for the list again. It must not start a game.
- **Messages:** what the player's exit code means (6.3), for two seconds.
- The bottom line names the buttons that do something.

**Menu tick** (`frog_tick.c`). When the highlight moves, a tick of 20 ms plays through the same path and at the same level as games, so
that the wheel can be set before a game starts. Ticks are never queued. The device stays open while the menu is there, but the
amplifier is on only until two seconds after the last tick. No tick at low battery.

### 5.2 Box art

The player's own picture in `/rom/<system>/art` wins, else the art pack. 48 decoded pictures are kept in one block of memory. A picture of the
pack is decoded in the frame in which the cursor arrives, an own picture after the cursor has rested for 120 ms; neighbours are
decoded ahead while nothing is pressed.

### 5.3 Launch protocol

1. Draw "Loading" over the list, write `ui.dat` (not when the battery is nearly empty), close the screen and leave the light on.
2. `vfork` and `execve` the player with the arguments of 6.3.
3. Wait. Then clean up `/tmp`, open the screen, read the buttons once (what is held does not count), draw the list with the cursor on the
   same game, and say what the exit code means.

The first start after power-on also watches the battery converter until its values are steady: they start wrong. A value that looks nearly
empty is shown as "?" until it is confirmed.

### 5.4 Titles, art packs and button hints

`launcher/ident.c`, `lib/include/frog_title.h`; formats in [tools/artpack/README.md](../tools/artpack/README.md).

What a file is, in this order: its name equals a known name; the identity cache knows it (path, size, date); its zip directory has the
checksum; else the file is read in the background and its checksum computed, without the headers that some file types have. Reading gets at most
64 KiB of attention a frame, never in a frame with a button, and starts with the game under the cursor. Until then a
name that is close to exactly one known title gives a guess, which the checksum confirms or corrects.

A Game Boy Advance game whose name says nothing is looked up by the four letters in its header, before the list is drawn (32 files, the
others right behind it): these ROMs are up to 32 MiB, and the card gives about 2 MiB a second. This too is a guess. A changed game has the
letters of the original, so when no database knows its checksum it goes back to its file name, without a picture.

The identity cache is written by a child, like the battery saves of a game (§6.6): on a slow, nearly full card the first write takes
seconds, and the menu must see every button meanwhile. While it runs no file is identified, pictures in `rom/<system>/art` wait (FAT
looks up no name while it makes a folder), and a game that is started waits for it. Another list opens meanwhile; only when the write has to make the
folder `/system/cache` first does it wait for the end of the write.

Two entries with the same title get their region, file type or file name added. Unknown games keep their file name.

## 6. Player

`player/player.c`, begun as `src/main.c` of frog2k-linux-frontend. One source for all cores; the core is linked in.

### 6.1 Kept

From the frontend: the picture path through the drawing engine, sound with a rate that follows the queue, the pacer, the linking recipe
for programs without an MMU, the fault handler.

### 6.2 Removed

Its menus, options, daemons, metrics, fast-forward, frame skip settings and state slots. `player/test/diffcheck.py` compares the two sources
function by function.

### 6.3 Arguments and exit codes

`--system --rom --key --name --batt`, and for tests `--bench=FRAMES,WARMUP`, `--bench-state`, `--bench-pad`, `--live=SECONDS[,PAUSE]`, `--tear-check`.

| Code | Meaning | What the menu says |
|---|---|---|
| 0 | quit | |
| 2 | the game cannot be read or the core refuses it | Could not load this game |
| 3 | core, screen or sound did not start | Emulator failed to start |
| 4 | no frame for five seconds | The game stopped responding |
| 5 | not enough memory | Not enough memory to load this game |
| 127 | the player's file is missing | Emulator missing |
| 128 + n | ended by signal n | The emulator crashed |

### 6.4 Input

The buttons are read once a frame, just before the core runs; a change is read twice to filter bouncing contacts. The core gets them through
a fixed table per system.

**Start + Select** opens the menu and must not reach the game. The first of the two is held back for three frames. If the other one follows, the menu
opens and the game sees neither. If not, the press is delivered late and in full length. After the menu every held button counts as
released until it is let go.

### 6.5 Pause menu

`player/pausemenu.[ch]`. The game's last picture stays, darkened. On the left Save State, Load State, Quit Game; on the right the picture of
the chosen slot with one line under it. Rows that cannot work are grey and skipped. No question before quitting: the battery
save is written first, and it is a menu, not a trap.

**Slots.** Four per game. Left and Right change the slot on Save State and Load State; both rows share one number. Slot 1 has the file names there were before
there were slots. A new number is drawn before anything is read from the card. Until the slot's headers and picture are read, the
frame is empty: it never shows the picture of another slot. A press acts on the slot that is on the screen. The menu opens on the slot used last, which `.slt`
keeps; it is written only when it changes. Loading an empty slot does nothing.

When a row goes off under the cursor (empty battery, or the only state turns out damaged) the menu moves the cursor, and A does nothing
for one second: that press was meant for the row before.

**Preview** (`player/statepic.[ch]`). The frame shows the state that Load State would load. The picture is a file of its own (128 x 96 pixels, 56 KiB) that names its state by
sequence number, length and checksum; a picture that does not fit is not shown. A newest state that turns out damaged is
skipped in favour of the one before it, in the frame and in Load State alike. Save State takes the picture from the last frame,
reads the state back from the card, and then says "State saved"; the menu stays open. A state without a picture gets one a moment after it is
loaded. On a full card pictures are deleted to make room for a save.

**Buttons while the menu opens.** Opening takes up to half a second: the screen changes its mode, the battery save and the log are written. The buttons are read
between these steps and kept in order. The state's checksum is read in pieces of 32 KiB without the kernel's read-ahead, which would make one piece take as long as four. A and B do nothing until the menu can be seen. When a press may have been missed, A does not replace a state
for 400 ms; arrows pressed in quick succession right after it carry that on, because a sequence without its first press means something else.

**Audio** (`player.c`, `frog_snd.c`, `frog_resample.c`, kernel patch 0007).

- *One set-up.* The settings of the sound hardware were found by listening on a console. They are in the driver, nothing can change them from
  outside; only `safe=1` (L and R held at power-on) chooses an older, simpler behaviour.
- *Signal.* The core's sound is folded to mono, `(L + R) / 2`, freed of its constant part, resampled to 44.1 kHz, held at -6 dBFS by a
  limiter with look-ahead, and queued. A core that gives 32 kHz (NES, Super NES) is resampled with a table of weights, eight
  inputs for each output (`frog_tone.c`, made by `lib/tools/tone.py`): all tones up to 10 kHz stay as loud as they are. The other rates are joined by straight
  lines, which take 3 dB from a tone of 10 kHz at 32 kHz, and 1 dB at the 53,267 Hz of our Genesis core. The core's own samples are never changed, so tests can compare them.
- *The player queue.* The stream is written once a frame. Its target is 176 ms. A slow controller keeps it there: within 15 ms of the target the pitch is
  exact; beyond, it moves by at most half a percent; only a core that cannot keep up makes it use up to 5 %. When sound runs out in spite of that, the last
  samples fade out and the next ones fade in.
- *Driver.* It always keeps zeros behind the last sample, because the hardware repeats old sound when the queue is empty. Every 10 ms it compares the engine's position with the clock and
  repairs an engine that stands still, jumps or leaves its memory. If nothing helps, the game goes on without sound. The amplifier goes on only after a
  checked start, and off after three seconds of silence.
- *Pause* fades out and stops the stream; *resume* starts it after the first new picture.

**Health log** (`frog_log.c`, `/system/frog2000-log.txt`). Lines are written only when the game stands still: at the start, when the menu opens, at the end. Games are named by
checksum only (`rom=`). Over 256 KiB the file becomes `frog2000-log.old.txt` at the next start.

| Line | When | What |
|---|---|---|
| `B1`.. `P1`.. | once per power-on | sound registers as found |
| `G` | game start | core, checksum, sound set-up |
| `S`, `H`, `H2` | pause, quit | sound: `repairs`, `gaps50` (gaps over 50 ms), `gap_ms`, `sv=` (automatic saves), driver counters |
| `display` | pause, quit | screen mode, period, `commits`, `late`, `skips`, `over`, `work_p50/95/99_us`, `ge=` (engine faults), `follow=` and its counters |
| `V` | when state pictures were written | written and failed, time |
| `N` | a core does not take a game | its reason (`says=`); the menu only shows its own short message |

Lines of one game count upwards: take the last one, never the sum. Logs of release 1.0 and before have two more for Super NES games:
`R`, how many frames were slow and why, and `superfx`. Only the core of that time (7.1) wrote them.

### 6.6 Battery saves

`player/saves.c`.

- The game's battery memory and clock are compared every 15 frames. A save is written one second after the last change, or after ten seconds of
  changes without a pause, at most four in quick succession and then one in ten seconds. It is also written when the menu opens, at quit, and when the battery
  gets low.
- A small child process writes, so the game goes on. Nothing in the game loop waits for the card.
- What a power cut can cost: about 1.25 s of play and the time of the write; 11 s for a game that writes all the time.
- Without a save of ours the player imports, in this order: `.srm` in the same folder, frog2k's `/saves/<name>.srm`, and for the Game Boy Advance frog2k's
  `/saves/<name>.sav`. The old file is not changed.
- Cores never get a path in `/save`. gpSP is told to keep its save in memory.
- Star Fox, Doom, Vortex and a few more have no battery, but the Super NES core reports the work memory of their Super FX or SA-1 chip as one.
  The player knows these cartridges by their CRC-32 (`no_battery` in `saves.c`) and writes no save for them; one that an older card wrote is still loaded and
  stays as it is. A game that is not on the list is saved, whatever its header says: headers can be wrong, and a needless save is better than a missing one.
  Only a cartridge whose board is known to have no battery belongs on the list.

### 6.7 Battery

`frog_batt.h` has the steps. LOW: the badge blinks, with text for three seconds. CRITICAL: it stays. CUTOFF: one last save into an existing file, then nothing is
written any more, and Save State is grey.

### 6.8 Speed policy

The game never runs faster to catch up. When a frame ends more than a quarter frame late, the next one is computed and heard but not drawn, at most
two in a row. A pacer that is late starts a new count; it does not run after the lost time.

### 6.9 Geometry

| System | Picture | On the 320 x 240 screen |
|---|---|---|
| Game Boy, Color | 160 x 144 | 266 x 240, black left and right |
| Game Boy Advance | 240 x 160 | 320 x 213, black above and below |
| NES | 256 x 224 | full |
| Super NES, Genesis | as the game sets it | full |
| Master System | 256 x 192, 224 or 240 | full |
| Game Gear | 160 x 144 | full |
| PC Engine | 256, 352 or 512 wide as the game sets it, always 240 high | full |

The full screen has the shape of the television these consoles were made for. The drawing engine scales with smooth filtering. No frame is copied by the CPU.

The fixed core options are one table, `lib/src/frog_coreopts.c`, used by the player and the benchmark.

### 6.10 Bench mode

`--bench` runs the same path without pacing, input, saves and sound output, and prints times and checksums. The checksums equal those of the core alone
(`bench/frogbench.c`) for the same frames.

### 6.11 Scanout page flips (tearing)

Two different faults look like tearing on this console.

**The horizontal one** came from drawing into the page that is being sent to the screen. The player has four pages in the reserved
megabyte. It draws into one that is neither shown nor waiting; the video unit takes a new page only between two of its frames. If it stops taking them, the player
goes back to one page. Pause, exit and every fault handler bring the first page back, with the newest picture in it.

**The slanted one** comes from the screen. The console sends rows into the panel's memory, while the panel shows this memory column by column with its own clock, about 59.1 times a second
[DEV]. Where the two cross, half of one picture and half of the next are seen, along a slanted line.

**Screen modes** (`frog_screen.c`).

| | Stock | Smooth |
|---|---|---|
| Stream | 6.6 MHz, 48.898 Hz | 9 MHz, the game's own rate |
| Used by | menus, 50 Hz games, benchmark, fallback image, after L + R | games of 58 to 62 Hz |
| A new page | as soon as it is ready | one per stream frame |

The change to Smooth and back takes 0.4 to 0.9 s [DEV], which is why it happens only at the start, in the menu and at the end. No panel setting is stored
anywhere: a restart begins from zero.

**Guard.** Before the first change the player checks that the video timing is the known one and the period is right. After a change it measures the period again. Any doubt leads back to Stock.
A stream that never comes back leaves a marker, and every game until power-off stays in Stock.

**Follow** (`frog_follow.c`, `frog_gscan.c`) hides the slanted line. The player knows the panel's scan line: it measures it at the game's start (128 pairs of reads) and reads it
again every few frames. So it knows which part of the glass will show the old page and which the new one. Each page is then put together from the last two or three game pictures in strips of 8 rows, so
that one refresh of the panel shows the same game picture on both sides of the line.

- The stream has the game's own rate from a table of five (`frog_screen_follow_total()`): 59.73, 59.83, 59.92, 60.00 and 60.10 Hz. The game follows the stream, so its speed can
  differ from what its core says by at most 150 millionths. Only the PC Engine comes near that, with 142: its core says 59.82, the machine has 59.826, the stream 59.8285. A 60 Hz game with any other rate gets
  plain Smooth, with the line (`follow=rate` in the log).
- The game keeps its own speed. The panel is 1 to 1.6 % slower, so one picture every one or two seconds is not shown.
- The stream's edge is measured every fourth frame, because on the console the stream sometimes slips by some lines [DEV], cause unknown. The player finds the edge again within some refreshes.
- A page is drawn with two lists for the engine, first the picture, then the strips: long single lists can lose copies [MODEL].
- A few pixels of some pages are read back and compared. If strips do not arrive, or the scan line cannot be read, or the engine fails, Follow goes off until the next game, and pages are whole
  pictures. The log says why (`follow=`).
- A picture that is larger than the screen needs a step of its own to become smaller and leaves no room for the strips. Its page is drawn whole, with the line. PC Engine games with
  352 or 512 points in a line are the ones where it matters.

**Tear check** (`player/tearcheck.h`): a test picture with 13 positions of the seam, for finding the right position from a film of the screen (`test/tools/tearfilm.py`). On the measured console
the computed position was right.

**Drawing engine.** No wait for it is longer than 40 ms, or 50 ms when it stops just as it gets a list. After a timeout it is reset; if that does not help, the CPU draws, in Stock. Lists have at most about 56 copies and are never sent while it
works.

**Render line** (`player/render_log.h`): the `R` line of the log. How many pieces the picture was drawn in, which lines were slow to draw and why. A core has to count that,
and no core on the card does: only a player with `cores/snes9x2005` writes the line.

**Cost.** Page flips cost about 9 us a frame, mostly instruction misses [MODEL].

**Cache layout.** The caches repeat every 8 KiB, and a Super NES picture needs several times that. So its speed depends on where the pieces of the core lie.
`cores/frog2000-snes/layout/places.txt` has a place for each piece of code; the core's `build.sh` writes the linker's order from it, and every link takes it. The state of the machine and
the tables lie at round addresses. The Genesis core does the same with its code and its data (`cores/frog2000-genesis/layout/`). The size of `main()`'s stack frame is fixed at 1072 bytes in all players, because the core's stack follows it. `test/layout-gate.sh` checks
the stack of all players and the order of these two cores.

## 7. Cores

`cores/<core>/README.md` has the pinned commit, every patch and every gate. For a core of our own it is `cores/frog2000-<core>/README.md`.

- `cores/<core>/build.sh` copies the pinned source, applies frog2k's patch and ours, and makes `cores/<core>.a` and `.info`. The player and the benchmark link the same archive.
- A patch is behind a define. Without it the build is the old one.
- A patch ships when its gate shows the same picture in every frame and the same sound, on every program the gate has.
- A core of our own is source, not patches; its `build.sh` makes the same files. Its judge is a simple version in C that is part of it.
- An order file next to the archive, if there is one, arranges functions for the instruction cache. It changes no output.
- A core may export `frogcore_stats()`, one line of counters.

### 7.1 Super NES: frog2000-snes

Our own core, MIT, written only from descriptions of the hardware and from tests. The hardest one: a Super NES frame touches more code and data than the caches hold.
[Its README](../cores/frog2000-snes/README.md) has the sources, the tests and the numbers.

- A simple version in plain C is meant to be right, not fast. The fast version must give the same pictures, sound, memories and states; random programs and games compare the two.
- The state of the machine is one block without pointers: a save state is a copy of it.
- The 65816 is MIPS assembly written by `cpu_mips.py`. It runs in long stretches; events between the lines, HDMA above all, are worked out in advance.
- The painter notes what changes between the lines and draws the whole picture afterwards, in blocks of up to 8 lines, tile by tile in finished colours. What is as it was in the picture before is not drawn again.
- The sound processor runs ahead of the 65816 in long stretches, and the sound chip comes behind, up to 128 samples at once.
- Loops that only wait are passed over in one step.
- The special chips are one file each in `chips/`: Super FX, SA-1, DSP-1, Cx4, OBC1, S-RTC, S-DD1 and SPC7110. The last four were never tried with a game. A cartridge with another
  chip is refused (exit code 2). The programs of the Super FX and the Cx4 become MIPS code while they run.
- Wanted differences from a console: the chip of Star Fox works eight times as fast, and the sound draws a straight line between two samples.

The core up to release 1.0 was Snes9x 2005 with our patches. `cores/snes9x2005` is still there to compare with; it is on no card and is built only by name. A player with it
(`player/build.sh snes ARCHIVE`) also has `player/superfx.c`: after a crash of a Super FX game it writes `/system/frog2000-superfx-off`, which switches the
translator of that core off.

### 7.2 gpSP multicore

A recompiler. Our changes: `ext` and `ins` in the made code; a small table for jump targets; memory accesses made in line; code that a game writes over is checked block by block in place of throwing everything away; no
splash; the sound clock runs on in silence; sampled sound at its full level; the open bus behind the end of the cartridge. A processor model without the forbidden instructions checks what the recompiler makes.

### 7.3 Gambatte, QuickNES

Mono sound (Gambatte), 32 kHz (QuickNES), cheaper conversion of pixels, no drawing of frames that are not shown, skipped waiting loops (QuickNES).

### 7.4 Beetle PCE Fast

PC Engine games on cards. The core has the code for CD games too, but the launcher does not take their files.

- A tile is decoded when it is drawn, not when a byte of it is written; background and sprites are mixed four pixels at a time where only one of them is there; a line looks only at
  its own sprites; the processor reads ROM and RAM without a call.
- Frames that are not shown are not drawn.
- The two buttons of the console are A and B. The core has turbo fire on X and Y; it is off. The card of Street Fighter II gets the pad with six buttons, which no other game expects.
- Every game has the 2 KiB of a memory unit, in a file of its own; Populous has the 32 KiB of its card. A game that writes nothing there leaves no file.

### 7.5 Genesis, Master System, Game Gear: frog2000-genesis

Our own core, MIT, written only from descriptions of the hardware and from tests, in the same way as 7.1.
[Its README](../cores/frog2000-genesis/README.md) has the sources, the tests and the numbers, and says how a picture runs.

- A simple version in plain C is the judge. The fast version must give the same pictures, sound, memories and states; random programs and games compare the two.
- The state of the machine is one block without pointers: a save state is a copy of it.
- The 68000 and the Z80 are MIPS assembly written by scripts. One processor leads for as long as nobody else can notice; what concerns the others waits, each thing with its clock.
- The painters note what changes between the lines and draw the whole picture at its end, and only what is different from the last one. Sound is made for a whole picture at once, at the chip's own 53,267 Hz.
- Loops that only wait are passed over in one step.
- The pad: Y, B and A are A, B and C. A game that knows the pad with six buttons (its header says so, or is from 1993 or later) gets one, with X, Y and Z on L, X and R.
- Not there: the processor of Virtua Racing and the 32X (such a file is refused, exit code 2), CD, the FM unit of the Master System, pads 3 and 4, mouse, light guns, paddles. The whole list is in
  [facts/machine.md](../cores/frog2000-genesis/facts/machine.md#what-the-core-leaves-out).

The core before was PicoDrive with our patches. `cores/picodrive` is still there to compare with; it is on no card and is built only by name.
`player/build.sh genesis ARCHIVE` makes a player with it, with the core options that it needs.

## 8. Benchmark

On development cards only. [bench/README-bench.txt](../bench/README-bench.txt) has the format of the lists and results.

- `frogbench-<core>-frog2000` runs a core alone; `player:<core>` runs the real player in bench mode.
- **Live jobs** (`live:<core>`) run a game exactly as the menu does, at normal speed, with sound, picture and Follow, driven by a script of button presses, and report gaps, lost
  speed and engine faults. Their battery saves go to `/tmp`.
- Results are written line by line. A power cut loses at most the running job.

## 9. Testing

[testing.md](testing.md) explains the levels, [test/README.md](../test/README.md) has every item.

1. Host tests of the library, the launcher and the player's parts.
2. Pictures of every menu state (`launcher/test/shots.py`, `player/test/tools.c`).
3. Gates of the cores (7).
4. System tests on the simulated console, `test/qemu/`. See 9.4.

### 9.4 Scenarios

| | |
|---|---|
| 1 | Start to the list of systems; how long it takes |
| 2 | Every system's list, with and without art |
| 3 | Each core: start, first frame, menu, save, load, resume, quit, back on the same game |
| 4 | A zipped game |
| 5 | Low battery: badge, no writes at the end |
| 6 | Power cuts after a save state and during battery saves |
| 7 | Start + Select does not reach the game |
| 8 | The benchmark entry runs a list and writes results |
| 9 | Every exit code gives its message |
| 10 | The watchdog stays quiet when the panel program does not end |
| 11 | The list of all systems and Benchmark: seven rows fit, the others scroll |
| 12 | Power cuts during the start and the launcher's writes |
| 13 | The art pack |

Later scenarios (14 and up) each belong to one subject: large games, sound, the screen modes, recovery with L + R, Follow, live jobs, a card with 1500 games, the menu tick, saves
on a slow card, state pictures, quick presses.

## 10. Rules

Our code is C11 and builds without warnings. No instructions of MIPS32 release 2 but `ext`, and that only where the next instruction cannot be hit; `ins` does not go into new code ([hardware.md](hardware.md), "Processor"). Every program passes `tools/audit.sh`. Nothing is written outside `/save`, `/system` and, on development cards, `/bench`. A new format of a
save needs a reader for the old one. [AGENTS.md](../AGENTS.md) has all rules.

## 11. Deferred

What we know is missing or could be better is in the issues.
