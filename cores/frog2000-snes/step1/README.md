# Test pieces from before frog2000-snes (issue 37, step 1)

Two small programs that answered one question before the core was written: can a new core be faster than the former one, `cores/snes9x2005/`, and by how much? They are no emulator, nothing here is built into the card.

| File | What it is |
|---|---|
| `../cpu.h` | the 65816 in plain C, every bus access included. The reference |
| `gen65816.py`, `glue.h` | writes the 65816 loop in MIPS assembly; the C side of it |
| `play.c` | plays the recorded work of a scene through either of the two, and compares the end |
| `fuzz.c` | random single instructions, assembly against reference |
| `sst.py`, `sst.c` | runs the reference over the tests of [SingleStepTests/65816](https://github.com/SingleStepTests/65816) |
| `painter.h`, `painter_asm.S` | draws a picture from picture memory and the list of register writes |
| `paint.c` | draws the recorded frames and compares them with the recorded pictures |
| `speed.py` | builds all, checks all scenes and prints both tables |
| `console.sh`, `console.h` | the same two pieces as programs for a console, with a clock instead of the counting |
| `cache.c` | a third program for the console: does memory that is only written come into the data cache? |
| `console.py` | puts them on a card, and sets the measured times beside the model |
| `cost-by-function.c` | the qemu plugin that counts by function (GPL, as qemu's plugin interface; a tool, no part of a core) |

## Running it

    tools/fetch.sh && tools/pr-qemu.sh                      # toolchain and qemu
    bash cores/snes9x2005/layout/free/fetch.sh              # the free programs
    python3 cores/frog2000-snes/step1/speed.py RECORDS build/ext/snes-free

`RECORDS` holds 13 scenes of ten frames in the format that is described in issue 37. They contain memory of games, so they are not in the repository.

    sst.py V1-FOLDER OUT; gcc -O2 sst.c -o sst; ./sst OUT/*.bin        # on any computer
    qemu-mipsel -cpu 24Kc build/snes-step1/fuzz 40 77                  # cases for each opcode and mode, seed

## On a console

The numbers above are from a model that was fitted to other programs. Whether it holds for this code, only a console can say.

    python3 cores/frog2000-snes/step1/console.py card RECORDS build/ext/snes-free CARD

writes into `CARD/bench`: the three programs, twelve scenes with their free programs, and the list `New-core.fbench`. Copy `bench`
onto a development card (`tools/build-card.sh --dev`), choose Benchmark, then New-core, and wait for "Finished". Do not publish that folder: the
scenes hold memory of games. Each of the first 21 jobs plays its scene six times, three times with warm caches and three times with both emptied before every
frame, and looks each time whether the end is the recorded one. Then, with the file from `/bench/results`:

    python3 cores/frog2000-snes/step1/console.py compare RECORDS build/ext/snes-free New-core-001.txt

prints measured and modelled times for each scene, and says if a result differs from the one on a computer. Not in these times: sound, registers,
copying by DMA, and showing the picture.

### What two runs showed

One console, the same scenes both times. Sums in ms a frame, both caches emptied before every frame; the model is the one that `docs/hardware.md` had then:

| | first run | model | second run | model |
|---|--:|--:|--:|--:|
| 65816, ten scenes, reads of registers included | 11.34 | 12.42 | 11.12 | 12.10 |
| picture, eleven scenes | 40.10 | 34.29 | 32.73 | 35.00 |

The model of now has the right rule (#84) and its costs were fitted to these runs, among others. It says 11.60 and 37.96 for the first run, 11.21 and 32.59 for the second; `bb-water` in the first
run, late by 61 %, is now 4 % off. `compare` and `speed.py` use it. What is said below is from the older one.

**The 65816** is about 8 % faster than the older model says.

**The picture** was 17 % slower in the first run. Three scenes that mix two screens were late: `bb-water` by 61 %, `nd-math` by 56 %, `jet-fly` by 21 %. The painter drew a
screen into the picture and read it back for the mixing. That model brought a line of memory into the data cache when it is written; the console does not. `cache.c` measured on
the console, for a line of 16 bytes: loading it takes 132 ns, and 165 ns when it was written just before. (It takes differences of long runs: good to some tens of ns.)

For the second run both screens are drawn into buffers that stay in the cache, and only the sum goes into the picture. A fit to the first run with the right rule said 33.0 ms for that. `nd-math` went from 6.21
to 3.33 ms, `bb-water` from 4.77 to 2.48, `jet-fly` from 7.64 to 5.91, with the same pictures. **Do not read back what was just written** is a rule for the real core.

Beside the former core, whose 50.9 ms for the same pictures are from the model and not measured, that is 1.55 times as fast.

In `furry-m7` 6 points were wrong in both runs. The painter is not to blame: something had overwritten 12 bytes of the file with the right picture while it lay in memory (#83).
`compare` says NOT THE SAME there and names the file.

## Where it comes from

- The 65816: the instruction tables of the W65C816S data sheet, checked with SingleStepTests/65816 (MIT).
- The painter: the list of the PPU's registers in `LIB/SNES.INC` of [PeterLemon/SNES](https://github.com/PeterLemon/SNES), general knowledge of the hardware, and the recorded pictures to compare with.
- The costs: `docs/hardware.md`.

No source of an emulator was opened, nor the closed parts of `cores/snes9x2005/`. The former core was only run.

## What is missing

- 65816: 16-bit accesses that straddle memory and registers, or two pages of different speed. DMA, HDMA, the events of a line and the registers themselves are not part of it: registers answer from the record.
- Painter: modes 2, 4, 5 and 6 (one scene in mode 5 is left out), mosaic, the limits of sprites on a line, writes to picture memory while the picture is drawn. Changed tiles are unpacked inside the counted time, but finding them is not counted.
- `jet-fly` differs from the recorded picture by one step of a colour in 4 % of the points, all on lines with lowered brightness: the exact rounding is not known. `quest-play` differs in 44 points a frame, reason not known.
- Mode 7: the descriptions say that the hardware drops the 6 lowest bits of some products. The recorded pictures only match without that. To be settled with a hardware test in step 2.
