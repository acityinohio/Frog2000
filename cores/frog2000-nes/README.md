# frog2000-nes: our own NES core

Written only from descriptions of the hardware and from test programs that were made on real consoles, under the MIT licence. **It is not on the card yet.** The core on the card is `cores/quicknes/`. Whoever works here does not open its source, nor that of any other emulator; it may be run as a black box to compare.

**Two versions.** The simple one is plain C: right and easy to read, not fast. It stays, and it is the judge for the fast one, which gets other parts for the processor, the picture and the sound, mostly in MIPS assembly. Pictures, sound and states are the same in each mixture, to the byte. `build.sh` chooses each of them: `CPU=asm`, `PICTURE=fast`, `SOUND=fast`.

**Begin with** `nes.h`: the whole state, how time is counted, and what the parts ask of each other. The head of each file says what it is made from, how it works, and what nobody knows. `facts/` has what the documents say about the hardware, each fact with a number; the code names these numbers.

| File | What it is |
|---|---|
| `nes.h` | the state in one block without pointers (a save state is a copy of it), and what the parts ask of each other |
| `cpu.h`, `machine.c` | the processor, one access to the bus after the other; addresses, pads, DMA, interrupts, power and reset, one picture |
| `ppu.c`, `colours.c` | the picture chip, dot by dot; its colours as RGB565 |
| `lines.c`, `lines.h` | the fast version of `ppu.c` without drawing (it takes `ppu.c` in for what has no short way): what a picture is made of goes as runs of lines to a painter. `test/painter_plain.c` is the simplest one |
| `apu.c` | the sound: five channels and what makes 32,000 samples a second of them |
| `sound_fast.c`, `sound_mips.S` | the fast sound, with `apu.c` in it; `sound_mips.py` writes `sound_mips.h`, which says where the assembly finds what C has |
| `cart.c`, `boards.h`, `boards.c`, `cartsound.c` | what is in a file, and the common boards; what a board gives; the others; sound chips in cartridges |
| `libretro.c`, `pads.h` | how the player starts a game, runs a picture, saves and loads |
| `run.c` | runs a game on a computer and writes down what it does, shows and plays |
| `facts/` | the hardware, from documents |
| `test/` | tests, and small mistakes that they must find |

## Build and test

```sh
VARIANT=try sh cores/frog2000-nes/build.sh                    # build/out/cores/nes-try.a for the console
PLAYER_OUT=DIR PLAYER_QEMU_ONLY=1 sh player/build.sh quicknes build/out/cores/nes-try.a      # a player with it, for a computer
sh cores/frog2000-nes/test/run.sh                             # all tests; the head says which files it takes from elsewhere
sh cores/frog2000-nes/test/run.sh ppu                         # one part
sh cores/frog2000-nes/test/mutants.sh [PART]                  # small mistakes that the tests must find
```

`test/run.sh` builds `build/frog2000-nes/run`, which has its options in the head of `run.c`. To see what a program shows and says:

```sh
build/frog2000-nes/run GAME.nes -n 300 -p 299:last.ppm --text
```

**The test programs.** `test/programs.txt` names every program of the collection nes-test-roms, and AccuracyCoin, with what a real console gives; `test/programs.py` runs them and says which fail. Some only show a picture: those that nobody has compared with a description are counted as "to look at", and `programs.py --look=DIR` puts their pictures together.

**Before `nes` is copied** or compared between two pictures, `nes_saving()` has to be called; after other bytes came into it, `nes_loaded()`. The fast parts keep things outside of it.

**States.** A state is a short head, the block `nes` and the memory in the cartridge. Whoever changes `nes_t` counts up `STATE_VERSION` in `libretro.c`; it is also the `abi` in the `.info` file (1000 more, so that a state of the core before this one is never taken for one of this).
