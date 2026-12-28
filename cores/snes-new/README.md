# A new Super NES core (issue 37)

Written only from descriptions of the hardware and from tests, under the MIT licence. **Nothing here goes on the card yet.** The present core is `cores/snes9x2005/`. Whoever works here does not open it; the rules are in issue 37.

This is step 2, the simple version in plain C. It is meant to be right and easy to read, not fast. Later it is what the assembly is checked against.

| File | What it is |
|---|---|
| `snes.h` | the whole state in one block without pointers: a save state will be a copy of it |
| `cpu.h` | the 65816, one bus access after the other |
| `machine.c` | time, the bus, interrupts, DMA and HDMA, the registers of the processor's chip |
| `cart.c` | what kind of cartridge a file is, and where its memory lies |
| `ppu_ports.c` | the ports of the picture chip. Nothing is drawn yet |
| `apu_none.c` | stands where the sound side will be, and answers like the SPC700's start-up program |
| `run.c` | runs a game file on a computer: trace, text on the screen, sums of the memories |
| `test/` | `run.sh` tests, `mutants.sh` shows that the tests find mistakes |
| `step1/` | the test pieces for the speed: a 65816 loop in assembly and a painter |

    bash test/run.sh PETERLEMON SINGLESTEP      # both are optional clones, see the top of the file
    bash test/mutants.sh

## Sources

- [Fullsnes](https://problemkaputt.de/fullsnes.htm)
- [Super Famicom Development Wiki](https://wiki.superfamicom.org): Timing, DMA and HDMA, Registers, Memory Mapping
- the instruction tables of the W65C816S data sheet
- [SingleStepTests/65816](https://github.com/SingleStepTests/65816) and the programs of [PeterLemon/SNES](https://github.com/PeterLemon/SNES), only to test with

Each file names what it was written from. Facts were taken, no text and no code.

## Where it differs from the present core, and why

| Program | What | Why |
|---|---|---|
| `horizontal-shooter` | 498 bytes of picture memory | The file has 109,824 bytes, no full number of banks. The present core reads zeros where the file still has data |

## What is not done, or a guess

- A byte is read or written at the end of its cycle. The descriptions do not say where in the cycle.
- The automatic reading of the controllers always begins at dot 74.5. On the console it moves with every picture.
- The two dots 153 at which the console misses an interrupt are not done.
- Picture memory is closed while a line is drawn, as described. The memory of the sprites and of the colours is not closed: the descriptions are vague there.
- No extra chips.
