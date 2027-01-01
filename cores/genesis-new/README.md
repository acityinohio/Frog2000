# A new core for Genesis, Master System and Game Gear (issue 40)

Written only from descriptions of the hardware, measurements and lists of tests, under the MIT licence. **Nothing here goes on the card yet.** The core on the card is `cores/picodrive/`. Whoever works here does not open its source, nor that of any other emulator; it may be run as a black box to compare.

This is the simple version in plain C. It is meant to be right and easy to read, not fast. Later its parts can be replaced by faster ones, one after the other, and each is checked against it.

| File | What it is |
|---|---|
| `md.h` | the whole state in one block without pointers, and what the parts ask of each other: begin here |
| `m68k.h`, `z80.h` | the two processors, one bus access after the other |
| `machine.c`, `pads.c` | the Genesis around them: addresses, whose turn it is, power and reset, controllers |
| `vdp.c`, `picture.c` | its picture chip: ports, DMA, counters, interrupts; and what a line looks like |
| `sms.c`, `vdp4.c`, `picture4.c` | the same for Master System and Game Gear |
| `cart.c` | what is in a file, bank registers, battery memory, EEPROM |
| `fm.c`, `fm.h`, `psg.c`, `sound.c` | the FM chip, the small sound chip, and both together |
| `libretro.c` | how the player starts a game, runs a picture, saves and loads |
| `run.c` | runs a game file on a computer: trace, sums of the memories, sound, pictures, states |
| `build.sh` | builds the archive for the console's processor, `build/out/cores/genesis-new.a`. Nothing calls it yet |
| `facts/` | what the documents say, each fact with a number, its source and how sure it is; each sheet ends with what is open |
| `test/` | a test for each part, mistakes that it must find (`*_mutants.txt`), and the comparison with the present core (`present*`) |

    sh test/run.sh [M68000 [680X0 [Z80]]]   # all parts; the clones of SingleStepTests are optional, see the top of the file
    sh test/mutants.sh [PART [WORD]]        # small mistakes in a copy: each has to be found
    sh test/present.sh [PART ...]           # beside the present core; needs qemu (tools/pr-qemu.sh)
    python3 test/present_games.py LIST --games DIR   # whole games of your own, see the top of the file

## The fast parts

Each one stands beside the simple version and is chosen with a word for `build.sh`; without it the simple one is built. Pictures, sound and states are the same in each mixture, byte for byte.

| Word | Instead of | Fast | Its test (the mistakes: `*_mutants.sh`) |
|---|---|---|---|
| `CPU=asm` | `m68k.h` | `cpu_mips.py`, `cpu_mips.h` | `test/cpu_mips.sh` (`test/cpu_mips.sh mutants`) |
| `Z80=asm` | `z80.h` | Genesis: `z80_mips.py`, `z80_mips.h`; small machines: `z80_small.py`, `z80_small.h` | `test/z80_mips.sh`, `test/z80_small.sh` |
| `PICTURE=fast` | `picture.c`, `picture4.c` | `painter.c`, `painter_mips.S`; `painter4.c`, `painter4_mips.S` | `test/painter.sh`, `test/vdp_painter.sh`; `test/painter4.sh` |
| `SOUND=fast` | `fm.c`, `psg.c`, `sound.c` | `sound_fast.c`, `sound_mips.S` | `test/sound_fast.sh` |

## Rules

- A number in a comment, as (10.21), is a fact in the sheet that the head of the file names. A change of behaviour needs a fact; if there is none, it is written down as open.
- What nobody knows, and how it is done here, stands in the head of each file and at the end of each sheet.
- The present core is no judge. Where the two differ, the `present_*.py` scripts name the fact that speaks for this one.
- The lists of SingleStepTests were made by programs, not measured at a chip. The manuals count more.
- What the console has and this core does not: `facts/machine.md`, "What the core leaves out".
- `STATE_VERSION` in `libretro.c` goes up with every change of `md_t` once the core is on a card.

## What a player would notice beside the present core

All other differences are in the `present_*.py` scripts, each with its reason.

- **Loudness.** Genesis games are about 1 dB louder. Games that play recorded sounds through the small sound chip are up to 5 dB louder there (After Burner II). Master System and Game Gear are 2 to 5 dB louder; that is a choice (`SMALL` in `sound.c`), and somebody should decide it by ear.
- **Instruments with tremolo while the chip's slow oscillator is off** are quieter (`facts/fm.md` 124, O10). Ecco the Dolphin has them. The sources disagree; a recording of a console would settle it.
- **A head that names Japan and Europe but not America** means 60 pictures a second here, 50 there. Golden Axe III runs 20 % faster so (`facts/cartridges.md` 3.7).
- **Sonic 2 with two players** shows both halves of its interlaced picture in turn, as the console does, and fine lines flicker. The present core shows one half only.
- **A file with a part missing** is refused with a reason; there the screen stays black.
- **The Master System picture** is always 256 dots wide. The present core cuts 8 off when a game hides them.
- **Save files** of the battery memory are the same byte for byte, in both directions. States are not: this core cannot read those of the present one yet.
- **The dots of a line** can differ for one line where a game changes colours or registers in the middle of a picture.
