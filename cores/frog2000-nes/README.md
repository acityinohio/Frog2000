# frog2000-nes: our own NES core (issue 173)

Written only from descriptions of the hardware and from test programs that were made on real consoles, under the MIT licence. **It is not on the card yet.** The core on the card is `cores/quicknes/`. Whoever works here does not open its source, nor that of any other emulator; it may be run as a black box to compare.

**Two versions.** The simple one is plain C: right and easy to read, not fast. It stays, and it is the judge for the fast one, which has other parts for the processor, the picture and the sound, mostly in MIPS assembly, and whose code has an order in memory. Pictures, sound and states are the same in each mixture, to the byte. `build.sh` chooses each part.

**Begin with** `nes.h`: the whole state, how time is counted, and what the parts ask of each other. Then "How a picture runs" below. The head of each file says what it is made from, how it works, and what nobody knows. `facts/` has what the documents say about the hardware, each fact with a number; the code names these numbers.

| File | What it is |
|---|---|
| `nes.h` | the state in one block without pointers (a save state is a copy of it), and what the parts ask of each other |
| `cpu.h`, `machine.c` | the processor, one access to the bus after the other; addresses, pads, DMA, interrupts, power and reset, one picture |
| `ppu.c`, `colours.c` | the picture chip, dot by dot; its colours as RGB565 |
| `apu.c` | the sound: five channels and what makes 32,000 samples a second of them |
| `cart.c`, `boards.h`, `boards.c`, `cartsound.c` | what is in a file, and the common boards; what a board gives; the others; sound chips in cartridges |
| `cpu_mips.py`, `cpu_mips.h` | the fast processor: the first writes it in assembly, the second puts it into the machine |
| `lines.c`, `lines.h` | the fast picture chip, without drawing: what a picture is made of goes as runs of lines to the painter |
| `painter.c`, `painter_mips.S` | the painter, and its inner loops in assembly. `test/painter_plain.c` is the simplest one that is right |
| `sound_fast.c`, `sound_mips.S` | the fast sound; `sound_mips.py` writes `sound_mips.h`, which says where the assembly finds what C has |
| `libretro.c`, `pads.h` | how the player starts a game, runs a picture, saves and loads |
| `run.c` | runs a game on a computer in the simple version and writes down what it does, shows and plays |
| `build.sh` | builds the archive for the console's processor, `build/out/cores/nes.a` |
| `layout/` | where the code and the data lie in memory, see "The order in memory" |
| `facts/` | the hardware, from documents; each sheet ends with what is open |
| `test/` | the tests, and small mistakes that they must find |

`machine.c`, `cart.c`, `boards.c`, `cartsound.c`, `colours.c` and `libretro.c` are there once and serve both versions, and the fast parts take the simple ones in for what is rare. All is under the MIT licence but `layout/trace.c`, which is under the GPL (2 or later) like the plugin interface of qemu that it uses; it only runs on a computer and is in no core.

## Build

```sh
VARIANT=simple sh cores/frog2000-nes/build.sh                                     # build/out/cores/nes-simple.a
CPU=asm PICTURE=fast SOUND=fast sh cores/frog2000-nes/build.sh                    # build/out/cores/nes.a, with its order in memory
PLAYER_OUT=DIR PLAYER_QEMU_ONLY=1 sh player/build.sh quicknes build/out/cores/nes.a      # a player with it, for a computer
```

It needs the toolchain (`tools/fetch.sh`) and python3.

| Word | Instead of | Fast | Its test | Mistakes that it must find |
|---|---|---|---|---|
| `CPU=asm` | `cpu.h` | `cpu_mips.py`, `cpu_mips.h` | `test/cpu_mips.sh`, `test/cpu_time.sh` | `test/cpu_mips_mutants.txt`, `test/cpu_time_mutants.txt` |
| `PICTURE=fast` | `ppu.c` | `lines.c`; `painter.c`, `painter_mips.S` | `test/lines.sh`, `test/painter.sh` | `test/lines_mutants.txt`, `test/painter_mutants.txt` |
| `SOUND=fast` | `apu.c` | `sound_fast.c`, `sound_mips.S` | `test/sound_fast.sh` | `test/sound_fast_mutants.txt` |

## How a picture runs

The console's processor has small caches, and to bring code into them costs more than to run it. So the fast version changes from one part to another as seldom as it can: one part works for as long as nobody else can notice, and what concerns the others waits, each thing with its clock.

1. **The processor leads.** Before it starts, `cpu_mips.h` asks each part when something can happen next that a program would notice without asking: an interrupt, a byte for a sample, the end of the picture. Until then the assembly runs by itself and looks for nothing.
2. **It touches a chip or a register of the cartridge.** `cpu_in()` and `cpu_out()` know the exact clock of the access. If it can move the next stop, the plan is made anew.
3. **It waits for something.** Loops that ask memory or the picture chip again and again are recognised, and all their rounds are done at once.
4. **Something rare comes.** The assembly stops in front of that instruction, and `cpu.h` does it, clock by clock.

Meanwhile the others stay behind:

| Who | What waits | Who ends the waiting |
|---|---|---|
| The picture chip, `lines.c` | the lines that are over. Nothing is drawn: as long as nobody changes anything, they are one run with its registers, banks and colours. Hits of sprite 0, the lines that a board counts and the status are found by arithmetic | a change, or the end of the picture |
| The painter | the runs, mostly one to three in a picture | the end of the picture, or a change of something that a noted line still needs: `painter_draw()` draws only what is not there already |
| The sound | all writes, in a list with their clocks | the end of the picture: `sound_late()` makes all samples in one go, from one edge of a wave to the next |

**What the parts promise each other** is written down in `nes.h`, `lines.h` and `boards.h`. In short: between two pictures everything is in `nes`, once `nes_saving()` was called; what a fast part keeps beside it only saves time, and `nes_loaded()` throws it away. Whoever changes something that is seen tells the picture chip before the change.

## How fast it is

SPEED

## Tests

```sh
sh test/run.sh [PART...]            # all tests of the simple and of the fast parts; its head says which files it takes from elsewhere
sh test/gate.sh [GAME...]           # whole games with buttons, both versions: pictures, sound, memory, states
sh test/layout.sh [GAME...]         # the order in memory
sh test/life.sh [LIVES [STEPS]]     # the whole core as the player uses it, in long random lives (run.sh does a few)
sh test/mutants.sh [PART [WORD]]    # small mistakes in a copy of the core: each has to be found
sh test/life_mutants.sh [WORD]      # the same for life.sh, and test/gate_mutants.sh for gate.sh
```

`test/run.sh` builds `build/frog2000-nes/run`, which has its options in the head of `run.c`. To see what a program shows and says:

```sh
build/frog2000-nes/run GAME.nes -n 300 -p 299:last.ppm --text
```

**The test programs.** `test/programs.txt` names every program of the collection nes-test-roms, and AccuracyCoin, with what a real console gives; `test/programs.py` runs them and says which fail. Some only show a picture: those that nobody has compared with a description are counted as "to look at", and `programs.py --look=DIR` puts their pictures together.

**The fast parts** each have a program that runs them beside the simple one on random work and compares everything: registers, clocks, memory, pictures, samples. What is C runs on this computer, what is assembly in qemu with the toolchain of the console; without qemu it is skipped, and the test says so. `test/life.sh` looks for what the fast parts forgot to throw away: whoever keeps something outside of `nes` adds the mistake of not throwing it away to `test/life_mutants.txt`.

GitHub runs none of these tests yet: run them here.

## The order in memory

The console's two caches have 16 KiB each, and how often pieces of code push each other out of them depends only on where they lie, modulo 8 KiB. So with all three fast parts `build.sh` cuts the functions into pieces and writes `nes.order`, which tells the linker where each one goes; `player/build.sh` takes that file by itself. Not one value changes. Most of the work is done by `cores/frog2000-snes/layout/` (its README, "The order in memory"); `layout/` here has what is different, and is a copy of the one of our Genesis core but for some names.

| File | What it does |
|---|---|
| `places.txt` | the places, made by `train.sh`. A piece that is not in it fills a gap: after a change of the code it is still right, only slower |
| `train.sh` | looks for better places with a list of scenes: one command, see the top of the file |
| `worst.py` | for `train.sh`: finds the rare pictures in which the places are bad, and makes scenes of them |
| `shared.py` | runs a script of `frog2000-snes/layout` with the names of this core |
| `cc.sh` | compiles a file; `cpu_mips.py` puts the pieces of the processor where `places.txt` wants them by itself |
| `data.py` | the same for tables, buffers and variables |
| `trace.c`, `pack.py` | for `train.sh`: what ran, and which pieces are needed together and so share a line of the cache |
| `placed.py` | looks whether a finished program has everything at its place |

`test/layout.sh` is the test. `test/same_code.py` in it follows each function as the compiler wrote it and as the scripts left it, in symbols, and says where the two do something else. The order itself can be lost without a wrong picture, so `placed.py` looks at the finished programs, the player for the console among them.

## Rules

- A number in a comment, as (F12) or (M4.17), is a fact in `facts/`. A change of behaviour needs a fact; if there is none, it is written down as open.
- Before `nes` is copied or compared between two pictures, `nes_saving()` has to be called; after other bytes came into it, `nes_loaded()`.
- A state is a short head, the block `nes` and the memory in the cartridge. Whoever changes `nes_t` counts up `STATE_VERSION` in `libretro.c`; it is also the `abi` in the `.info` file (1000 more, so that a state of the core before this one is never taken for one of this).
- On the console each address has its topmost bit, so no code may take that bit for a mark of its own. The tests that run on the console's processor are linked there, too.
- What one version does the other one has to do, too, to the byte.

## What a player would notice beside the present core

- **Save files** of the battery memory are the same, in both directions. Save states are not: this core cannot read those of the present one, and the other way round. The player shows such a slot as empty and leaves the file alone until somebody saves there.
- **Shinobi and other games on rarer boards** play. The present core does not start the boards it does not know; the heads of `boards.c` and `cart.c` name those that this one knows.
- **The colours and the loudness** are the same but for a hair.
- **Where a program does something at the edge of a line**, as a split of the picture into parts that scroll on their own, a line can look different. This core goes by what the chip does dot by dot, and the lists of tests in `test/programs.txt` say where it was compared with a console.

Not there: the Famicom Disk System, light guns, paddles, pads 3 and 4.

**What the fast processor does otherwise than the simple one:** a program that runs over the end of a bank into the next one without a jump, where the two do not lie one behind the other in the file, and an instruction that writes over its own last byte. No game that we know does either.
