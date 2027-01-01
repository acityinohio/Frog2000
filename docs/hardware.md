# The hardware of the Data Frog SF2000, as Frog2000 uses it

Plain facts for people who work on the code. Marks: **[DEV]** measured on a
console, **[ORG]** how the original system sets the hardware up, **[SRC]**
from the open sources of frog2k-linux, **[DS]** from a public data sheet,
**[MODEL]** from the simulator, **[INF]** inferred, not proven. One console
type was measured; other batches may differ.

What is marked [ORG] is a fact about the hardware: which value a register holds when
the console works. No code, text, table or picture of the original system was copied.

## Overview

| Part | |
|---|---|
| SoC | HiChip HC15xx family ("B210"), one MIPS32 core, little-endian, no FPU, no usable MMU for programs |
| Clock | 594 MHz from the boot loader; frog2k's loader sets 918 MHz [SRC]. The CP0 Count register runs at half of it, 459 MHz, and wraps every 9.36 s |
| Caches | 16 KiB instructions and 16 KiB data, each 2-way, 16-byte lines [DEV]; CP0 Config1 reads `0x00d96c9e` |
| Memory | 128 MiB DDR2. Reserved: 1 MiB from `0x00f00000` for the picture (below) |
| Screen | 320 x 240, 2.8 inch, ST7789V controller |
| Sound | one mono speaker behind a switched amplifier; AV output |
| Storage | micro SD card; FAT32. Nothing in the console itself is ever written |
| Input | 12 buttons, a stick, a wireless second pad |
| Power | 18650 cell; a slide switch that cuts the power; USB-C charges |

## Processor

- The base set is MIPS32 release 1. Release-2 instructions trap or, worse,
  do something else. Programs are built with `-march=mips32 -msoft-float`,
  and `tools/audit.sh` rejects a program that has one of those the compiler or our
  generators could make: `seb seh wsbh rotr rotrv synci`.
  `tools/qemu-hc15xx/` is a QEMU user-mode CPU model that traps on exactly
  what the console traps on; its `probe/` directory has the test programs.
- **`ins` and `ext` are not safe** [DEV]. The processor knows these two instructions of
  release 2, but at times it gives the instruction right behind one of them a wrong
  value. T is the register that the `ins` or `ext` writes (bits 16 to 20), M the number
  in its bits 11 to 15: for `ins` the last bit of the field, for `ext` the length less
  one. In most instructions the name of the register that is written stands there. The
  processor mixes the two: X = (M & 30) | (T & 1). When the next instruction reads
  register X, it can get the result of the `ins` or `ext` instead. For example
  `ins $2,$3,1,8` (M is 8, T is 2, so X is 8), then `addu $4,$8,$5`.
  - It happens when X was written a moment before: by one of the two instructions before
    the `ins` or `ext`, or by a load whose value was still on its way, however far before.
  - It hits all kinds of readers: calculations, shifts, multiplications, branches, the
    value that a store writes, another `ins` or `ext`. The address of a load or store
    was never wrong, and the second instruction behind never. No wrong one was seen when
    the next instruction reads T, too.
  - An `ext` whose field does not begin at bit 0 goes wrong the same way: 231 to 238 of
    240 runs behind a sum, 119 of 240 behind a load, 0 when the next instruction reads T.
  - Never wrong: an `ins` right behind an instruction that writes T, if X was written two
    instructions before the `ins`, and not by a load (0 of 504 runs, 21 combinations; and a
    test of the Game Boy Advance core, #158). If X was loaded, that does not help. The model
    and the searches do not know this exception: they are stricter.
  - No interrupt or trap tells of it, and QEMU does not do it. It needs the instructions
    right behind each other, so a program can seem right for a long time.

  Found in December 2026, because our own Super NES core stopped on the console and drew
  wrong dots there, and nowhere else. Two tests ran on the console: 25,920 combinations of
  what stands before, behind and between, of which 1,136 went wrong, and 344,000 random
  pieces of code, 13 million runs, of which 32,000 went wrong. Eighty-one wrong pieces were
  written down with their registers, and the rule explains each. So do not use `ins` in new
  code, and `ext` only where the next instruction does not read X;
  `tools/extins.py FILE...` finds the places in finished programs, and
  `cores/frog2000-snes/check_ins.py FILE...` in the objects of that core.
- No MMU for programs: Linux is built without one. No `fork`, only
  `vfork` + `execve`; one large block of memory needs that much contiguous
  memory; a wild pointer can hit anything. Programs are static position
  independent executables. Kernel patches 0002-0004, 0006 and 0015 make
  signals, faults, interrupt returns and system calls safe in this set-up.
- The boot loader's `ebase` write may be ignored by the CPU; frog2k's loader
  places the vectors itself [SRC].

### What code costs

The model used for every speed decision that cannot be measured on a console
at once:

    cycles = 2.00 x instructions + 53.36 x data misses + 158.51 x instruction misses

It was fitted to 18 benchmark rows from a console (nine workloads, two
builds) with misses counted by QEMU's cache plugin for the same programs and
frames: 2.8 % rms error, 5.9 % at most [DEV + MODEL]. The other cache
geometries tried (32-byte lines, 32 KiB) do not fit.

**A store brings no line into the data cache.** `cores/frog2000-snes/step1/cache.c`
measured it on a console, ns for a line of 16 bytes: loading it takes 132,
writing it 32, and loading it after it was written 165, so writing did not
bring it in [DEV]. QEMU's cache plugin, and so the model above, does bring it
in. That is wrong most for code that writes a buffer and reads it back: such
scenes took up to 61 % longer than an older model said. **Do not read back
from memory what was just written**, unless it was in the cache before.

`tools/pr-cost.c` counts as the console does, and this goes with it:

    cycles = 1.65 x instructions + 171 x instruction misses + 108 x load misses
           + 41 x lines stored past the cache + 141 x lines written back

"Lines stored past the cache" are stores that miss; stores one after the other
into the same line count once, as the write buffer puts them together. "Lines
written back" are lines that were changed in the cache and go to memory when a
load needs their place. The costs are fitted to 846 times from one console
[DEV + MODEL]:

| rms error | rows | the older costs and rule | these |
|---|--:|--:|--:|
| test pieces for pictures (`cores/frog2000-snes/step1`) | 440 | 17.2 % | 10.3 % |
| test pieces for the 65816 | 400 | 12.0 % | 7.0 % |
| six Super NES games in snes9x2005, the core up to release 1.0, alone | 6 | 5.1 % | 3.8 % |

One frame can be wrong by a third, a sum over scenes was within 6 %. The
costs were fitted to these same rows, each group with the same weight. The
last two are the least certain (36 to 49 and 82 to 195 when scenes are left
out). The older rule had 1.71 per instruction, 137.2 per instruction miss, 181 per
load miss and 63.7 per store miss; numbers from before issue 84 and the
scripts in `cores/snes9x2005/layout/` use it. Do not compare them with new ones.

The caches and the three costs at the top stand in `tools/costmodel.sh`, for
`tools/qbench.sh` and the scripts of the cores. For six Super NES games whose
time per frame in snes9x2005 is known from a console, `tools/qbench.sh` gives 6 % too
little to 3 % too much [DEV + MODEL]; these games were also in the fit, so this
checks the tool, not the model. At first the scripts had 2.6, 147 and
25 on 32 KiB caches with 32-byte lines: too cheap for instruction misses by
six times. Do not compare their old results with new ones.

Both forms of the model describe snes9x2005 well, which they were
fitted on. They can differ for a program that misses mostly in the data cache: for
QuickNES the older costs give 1.9 and 2.9 ms for the same frames. Nobody has measured
that core on a console yet. For frog2000-snes the console took 0.87 of the time that
the second form gives, in the mean of 15 played scenes, and 0.51 to 1.28 in single
ones [DEV + MODEL]. frog2000-genesis was never measured on a console. <!-- NUMBERS: the same for frog2000-genesis, when a console has run it -->

A frame at 60 Hz has 15.3 million cycles. What follows:

- An instruction miss costs as much as 80 to 100 instructions. The working set of an
  emulated Super NES frame is larger than the cache, so *where* functions
  stand decides more than how many instructions they have. That is why the
  Super NES core has a trained order for its pieces of code
  (`cores/frog2000-snes/layout/places.txt`), the Genesis core one for code and data
  (`cores/frog2000-genesis/layout/places.txt`), and why the finished players are checked
  for it (`test/layout-gate.sh`).
- Uncached device registers are slow and are not in the model. Hot paths
  read as few as possible.
- An interrupt or system call costs 1,000 to 2,000 instructions and pushes
  about 200 lines out of the caches [MODEL]. The kernel runs at 100 Hz with
  high-resolution timers; nothing polls while a game runs.

## Start

- The console's own loader reads one file, `/bios/BISRV.ASD`, from the
  first FAT partition (any letter case). It must be smaller than
  `0xf00001` bytes; Frog2000 keeps it under 15,728,128 bytes. The header is
  512 bytes: `LCFG`, length and a CRC-32/MPEG-2. The payload is put at
  `0x80000200` and started there. `tools/asdpack.c` of frog2k-linux writes
  the format [SRC], `tools/asdvariant.py check` checks it.
- **The rule of four:** on many consoles the loader fails to find the file
  when the directory `/bios` holds a multiple of four entries (counting
  `.` and `..`). So `/bios` holds one file and nothing else: three entries.
  `tools/mksd.sh` and `tools/bundlecheck.py` check it. The community's
  loader fix for the console's flash chip removes the fault; Frog2000 does
  not need it and never touches the flash chip.
- From the switch to the picture take about 5 s [DEV]: about 2.2 s are Linux
  and the panel's start, the rest is the loader reading the file.
- A watchdog resets the console when nobody serves it. "Power off" by
  software does not exist: only the slide switch does it.

## Picture

- The SoC reads 320 x 240 pixels (RGB565) from memory and sends them as a
  stream of 444 x 304 clocks at 6.6 MHz: 48.898 Hz [DEV]. 60 Hz games
  cannot be even at that rate.
- The panel's controller takes the stream as writes into its own memory and
  shows that memory with its own clock at 58 to 59.3 Hz [DEV]. The console
  has the panel turned by 90 degrees: the stream writes rows, the glass is
  refreshed in columns (gate = 319 - x). A picture that changes while it is
  shown therefore has a *slanted* seam.
- GPIO L08 is the SoC's own vertical sync, low for 36 lines [DEV]; it is not
  a signal from the panel. The panel's scan line can be read (command 0x45),
  also while the stream runs at 9 MHz.
- What the player does: stream at 9 MHz with a total that gives the game's
  own rate; full pictures are changed only between two stream frames; and
  the picture is put together so that the seam falls between two equal
  halves ("Follow"). See [design.md](design.md) 6.11 and `lib/src/frog_screen.c`,
  `frog_follow.c`, `frog_gscan.c`, `frog_panel.c`.
- Memory of the picture: the reserved MiB at `0x00f00000`. `/dev/fb0` is the
  page `0x00f10000`; the player adds pages at `0x00f40000`, `0x00f70000` and
  `0x00fa0000`. Descriptors of `0x280` bytes stand from `0x00f00800`.
- A new descriptor address takes effect at the next stream frame, so page
  flips never tear on the SoC's side.
- The GE is a 2D engine: copies and stretches RGB565 with bilinear filtering
  from lists in memory (frog2k-linux `ge/`, `/dev/ge`). It can stop in the
  middle of a list, about once in 80 long lists [DEV], cause unknown. The
  player waits 40 ms at most, resets it, and draws with the CPU if that does
  not help. Lists are kept under 60 copies.

## Sound

- One playback engine (SND0) with a ring in memory of 16-byte units and
  16-bit positions, a DAC, and an amplifier switched by GPIO R07 (low = on).
  GPIO T07 must be high or the speaker is silent [DEV].
- `SND0+0x34` bit 24 clears the engine's A/V synchronisation when it is set.
  With the bit clear the engine reloads its own position, leaves the ring or
  stops [DEV].
- When the queue runs empty the engine repeats old sound. The driver
  therefore always has zeros behind the last sample and fades the last 8 ms.
- The driver (kernel patch 0007) checks the engine's position against the
  clock every 10 ms, repairs it, and switches the amplifier on only after a
  start that was checked. The amplifier's own hiss is gone when it is off:
  after 3 s of digital silence.
- The one set-up in use was chosen by listening on a console: mono into
  both DAC channels, digital volume 0x20. The volume wheel is analogue and is
  behind all this.

## Buttons

The keys come in series over two pins, GPIO L23 (data and load) and L24
(clock) [SRC]. `lib/src/frog_pad.c` reads them once a frame, from the program
that needs them: no daemon, no input device. The stick and the wireless pad
are not used.

## Battery

- An 8-bit converter at `0xb8818400`, about 20 mV a step: 200 is 4.0 V
  (scale from the community, not checked with a meter) [INF].
- The original system's steps are 191, 183, 175, 169 and 161 [ORG].
  `lib/include/frog_batt.h` has ours.
- After the converter is switched on, the first values are wrong for up to
  some hundred milliseconds [DEV]; `frog_batt_init()` waits until they agree.
- Whether the charger is connected cannot be told: GPIO L25, which would say
  it, drives the status light in this system [SRC].

## SD card

- The controller has DMA. While a card programs a block it can be busy for
  hundreds of milliseconds [DEV]. The driver of frog2k-linux waited in a loop on
  the only CPU; kernel patch 0014 sleeps instead.
- The power can go at any moment. Saves are written as two halves with a
  checksum each, one after the other (`lib/src/frog_ab.c`), and
  `test/qemu/s06_durability.py` and `s12_powercut.py` cut the power at every
  write.

## Measuring

- `tools/build-card.sh --dev` makes a card with the benchmark (`bench/`):
  every frame of a game timed without the pacer, with checksums of picture and
  sound.
- `tools/plugins/` has the cache and coverage plugins for QEMU. How to compare
  two builds is in [AGENTS.md](../AGENTS.md), "Measuring speed".
- `tools/qemu-sf2000/` patches frog2k-qemu's board so that it has the
  console's stream rate, panel, sound engine, slow card and engine faults.
  What the model cannot show: how a picture or a sound *is*. Such changes need
  a console.
