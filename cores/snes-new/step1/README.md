# Test pieces for a new Super NES core (issue 37, step 1)

Two small programs that answer one question: can a new core be faster than the present one, and by how much? They are no emulator, nothing here is built into the card. Nothing here has run on a console yet.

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
| `console.py` | puts them on a card, and sets the measured times beside the model |
| `cost-by-function.c` | the qemu plugin that counts by function (GPL, as qemu's plugin interface; a tool, no part of a core) |

## Running it

    tools/fetch.sh && tools/pr-qemu.sh                      # toolchain and qemu
    bash cores/snes9x2005/layout/free/fetch.sh              # the free programs
    python3 cores/snes-new/step1/speed.py RECORDS build/ext/snes-free

`RECORDS` holds 13 scenes of ten frames in the format that is described in issue 37. They contain memory of games, so they are not in the repository.

    sst.py V1-FOLDER OUT; gcc -O2 sst.c -o sst; ./sst OUT/*.bin        # on any computer
    qemu-mipsel -cpu 24Kc build/snes-step1/fuzz 40 77                  # cases for each opcode and mode, seed

## On a console

The numbers above are from a model that was fitted to other programs. Whether it holds for this code, only a console can say.

    python3 cores/snes-new/step1/console.py card RECORDS build/ext/snes-free CARD

writes into `CARD/bench`: the two programs, twelve scenes with their free programs, and the list `New-core.fbench`. Copy `bench`
onto a development card (`tools/build-card.sh --dev`), choose Benchmark, then New-core, and wait for "Finished". Do not publish that folder: the
scenes hold memory of games. Each of the 21 jobs plays its scene six times, three times with warm caches and three times with both emptied before every
frame, and looks each time whether the end is the recorded one. Then, with the file from `/bench/results`:

    python3 cores/snes-new/step1/console.py compare RECORDS build/ext/snes-free New-core-001.txt

prints measured and modelled times for each scene, and says if a result differs from the one on a computer. Not in these times: sound, registers,
copying by DMA, and showing the picture.

## Where it comes from

- The 65816: the instruction tables of the W65C816S data sheet, checked with SingleStepTests/65816 (MIT).
- The painter: the list of the PPU's registers in `LIB/SNES.INC` of [PeterLemon/SNES](https://github.com/PeterLemon/SNES), general knowledge of the hardware, and the recorded pictures to compare with.
- The costs: `docs/hardware.md`.

No source of an emulator was opened, nor the closed parts of `cores/snes9x2005/`. The present core was only run.

## What is missing

- 65816: 16-bit accesses that straddle memory and registers, or two pages of different speed. DMA, HDMA, the events of a line and the registers themselves are not part of it: registers answer from the record.
- Painter: modes 2, 4, 5 and 6 (one scene in mode 5 is left out), mosaic, the limits of sprites on a line, writes to picture memory while the picture is drawn. Changed tiles are unpacked inside the counted time, but finding them is not counted.
- `jet-fly` differs from the recorded picture by one step of a colour in 4 % of the points, all on lines with lowered brightness: the exact rounding is not known. `quest-play` differs in 44 points a frame, reason not known.
- Mode 7: the descriptions say that the hardware drops the 6 lowest bits of some products. The recorded pictures only match without that. To be settled with a hardware test in step 2.
