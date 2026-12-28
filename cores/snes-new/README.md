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
| `spc.h` | the SPC700, one bus access after the other |
| `apu.c` | the sound side around it: ports, timers, a start-up program of our own, and how it keeps pace with the 65816 |
| `dsp.c` | the chip that makes the sound: eight voices, envelopes, noise, echo. 32,000 samples a second |
| `run.c` | runs a game file on a computer: trace, text on the screen, sums of the memories, the sound as a WAV file |
| `test/` | `run.sh` tests, `mutants.sh` shows that the tests find mistakes |
| `step1/` | the test pieces for the speed: a 65816 loop in assembly and a painter |

    bash test/run.sh PETERLEMON SINGLESTEP SINGLESTEP-SPC   # optional clones, see the top of the file
    bash test/mutants.sh

## Sources

- [Fullsnes](https://problemkaputt.de/fullsnes.htm)
- [Super Famicom Development Wiki](https://wiki.superfamicom.org): Timing, DMA and HDMA, Registers, Memory Mapping
- the instruction tables of the W65C816S data sheet
- [SingleStepTests/65816](https://github.com/SingleStepTests/65816), [SingleStepTests/spc700](https://github.com/SingleStepTests/spc700) and the programs of [PeterLemon/SNES](https://github.com/PeterLemon/SNES), only to test with. One thing was taken from the lists of the SPC700 tests: in which order an instruction uses the bus

Each file names what it was written from. Facts were taken, no text and no code.

## Where it differs from the present core, and why

| Program | What | Why |
|---|---|---|
| `horizontal-shooter` | 498 bytes of picture memory | The file has 109,824 bytes, no full number of banks. The present core reads zeros where the file still has data |

| `astrohawk` | 19 KB of picture memory stay empty | The program copies them while the picture is on. The descriptions say that the console refuses that; the present core takes them |

The sound cannot be compared bit by bit: the present core makes 0.8% more samples for the same note. With that taken out (and the order of the echo filter turned round, see below), the sound of `PlayBRRSample` of PeterLemon/SNES is the same but for the loudness: correlation 0.9999 in the middle of 96 pieces, also with other settings of envelope and echo. What is left follows the description in the new core:

| What | New | Present core |
|---|---|---|
| The 8 numbers of the echo filter | the first belongs to the oldest sample, so an echo with only this number comes 7 samples later | the other way round |
| Slow fading ("exponential") | below 1/8 of the full level it goes down evenly and ends | goes on fading, about one and a half times as long |
| Noise | as loud as a full sample | about half as loud |
| Loudness of a voice | volume / 128 | up to 2% louder |
| `nwarpdaisakusen` | the music plays | each piece of music stops after about 1/8 second |

These are comparisons on a computer. None of them was checked on a console.

## What is not done, or a guess

- The DSP does a voice in one go, when the chip reads its volume, not spread over several cycles. A program that changes a register in the few cycles between can hear a difference of one sample.
- Which four samples a voice mixes first after it starts is not in the description. Here they are the first four.
- All rates of the envelopes are counted from one counter, and all begin at the same moment. The description leaves that open.
- The test register of the SPC700 (F0) does nothing.
- What happens when both processors use the same port in the same cycle is not done.

- A byte is read or written at the end of its cycle. The descriptions do not say where in the cycle.
- The automatic reading of the controllers always begins at dot 74.5. On the console it moves with every picture.
- The two dots 153 at which the console misses an interrupt are not done.
- Picture memory is closed while a line is drawn, as described. The memory of the sprites and of the colours is not closed: the descriptions are vague there.
- No extra chips.
