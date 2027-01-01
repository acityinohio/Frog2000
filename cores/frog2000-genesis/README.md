# frog2000-genesis: our own core for Genesis, Master System and Game Gear (issue 40)

Written only from descriptions of the hardware, measurements and lists of tests, under the MIT licence. The core of these three machines on the card, and its id is `genesis`: `tools/build-card.sh` builds it, and `player/build.sh genesis` makes the program of the card from it, `system/cores/frog2000-genesis`. Whoever works here does not open the source of any emulator, nor the files of `cores/picodrive/`. That is the core before this one; it is on no card, and it may be run as a black box to compare.

**Two versions.** The simple one is plain C. It is meant to be right and easy to read, not fast, and it is the judge for the fast one. That has other parts for the two processors, the picture and the sound, mostly in MIPS assembly, and its code has an order in memory. `build.sh` chooses for each part. Pictures, sound and states are the same in each mixture, byte for byte.

**Begin with** `md.h`: the state, and what the parts ask of each other. Then "How a picture runs" below. The head of each file says what it is made from, how it works, and what nobody knows.

| File | What it is |
|---|---|
| `md.h` | the whole state in one block without pointers (a save state is a copy of it), and what the parts ask of each other |
| `m68k.h`, `z80.h` | the two processors, one bus access after the other |
| `machine.c`, `pads.c` | the Genesis around them: addresses, whose turn it is, power and reset, controllers |
| `vdp.c`, `picture.c` | its picture chip: ports, DMA, counters, interrupts; and what a line looks like |
| `sms.c`, `vdp4.c`, `picture4.c` | the same for Master System and Game Gear |
| `cart.c` | what is in a file, bank registers, battery memory, EEPROM |
| `fm.c`, `fm.h`, `psg.c`, `sound.c` | the FM chip, the small sound chip, and both together |
| `cpu_mips.py`, `cpu_mips.h` | the fast 68000: the first writes it in assembly, the second puts it into the machine |
| `z80_mips.py`, `z80_mips.h` | the fast Z80 of the Genesis, in the same way |
| `z80_small.py`, `z80_small.h` | the fast Z80 of Master System and Game Gear: `z80_mips.py` with another memory and other ports |
| `painter.c`, `painter_mips.S` | the fast picture of the Genesis, and its inner loops in assembly |
| `painter4.c`, `painter4_mips.S` | the fast picture of Master System and Game Gear |
| `sound_fast.c`, `sound_mips.S` | the fast sound: both chips and their sum |
| `libretro.c` | how the player starts a game, runs a picture, saves and loads |
| `run.c` | runs a game file on a computer in the simple version: trace, sums of the memories, sound, pictures, states |
| `build.sh` | builds the archive for the console's processor, `build/out/cores/genesis.a` |
| `layout/` | where the code and the data lie in memory, see "The order in memory" |
| `facts/` | what the documents say, each fact with a number, its source and how sure it is; each sheet ends with what is open |
| `test/` | the tests, see "Tests" |

`vdp.c`, `vdp4.c`, `machine.c`, `sms.c` and `cart.c` are there once and serve both versions. All is under the MIT licence but `layout/trace.c`, which is under the GPL (2 or later) like the plugin interface of qemu that it uses; it only runs on a computer and is in no core.

## Build

    sh cores/frog2000-genesis/build.sh                                       # the core of the card: fast, with its order in memory
    VARIANT=simple CPU=c Z80=c PICTURE=c SOUND=c sh cores/frog2000-genesis/build.sh     # the simple version, as genesis-simple.a
    sh player/build.sh genesis                                               # the program of the card, and one for qemu

It needs the toolchain (`tools/fetch.sh`) and python3.

## The fast parts

Each one stands beside the simple version and is built if nothing else is said; `build.sh` takes a word for the simple one. An archive with a simple part needs a name of its own, `VARIANT=NAME`.

| Word for the simple one | It is in | Fast | Its test (the mistakes: `*_mutants.sh`) |
|---|---|---|---|
| `CPU=c` | `m68k.h` | `cpu_mips.py`, `cpu_mips.h` | `test/cpu_mips.sh` (`test/cpu_mips.sh mutants`) |
| `Z80=c` | `z80.h` | Genesis: `z80_mips.py`, `z80_mips.h`; small machines: `z80_small.py`, `z80_small.h` | `test/z80_mips.sh`, `test/z80_small.sh` |
| `PICTURE=c` | `picture.c`, `picture4.c` | `painter.c`, `painter_mips.S`; `painter4.c`, `painter4_mips.S` | `test/painter.sh`, `test/vdp_painter.sh`; `test/painter4.sh` |
| `SOUND=c` | `fm.c`, `psg.c`, `sound.c` | `sound_fast.c`, `sound_mips.S` | `test/sound_fast.sh` |

`m68k.h` and `z80.h` are in the fast version, too: they do what is rare.

## How a picture runs

The console's processor has small caches, and to bring code into them costs more than to run it. So the fast version changes from one part to another as seldom as it can: one part works for as long as nobody else can notice, and what concerns the others waits, each thing with its clock. The simple version has the same order of work with shorter steps.

**Genesis.** `genesis_frame()` in `machine.c` runs one picture.

1. **The 68000 leads.** Before it starts, `vdp_stop()` says until when nothing can happen that a processor would notice without asking: an interrupt, or the end of the picture. Until then the assembly runs by itself. It counts the starts of the lines, where the 68000 loses a few clocks.
2. **It touches a chip.** `cpu_in()` and `cpu_out()` know the exact clock of the access. The picture chip is brought up to it, `vdp_to()`, often many lines at once. If a write has moved the next stop, the plan is made anew.
3. **It waits for something.** Loops that ask the memory or a chip again and again are recognised, and all their rounds are done at once, up to the clock at which the answer changes (`cpu_wait()`, `cpu_poll()`).
4. **Something rare comes**, as an exception or an odd address. The assembly stops in front of that instruction, and `m68k.h` does it.

Meanwhile the others stay behind:

| Who | What waits | Who ends the waiting |
|---|---|---|
| The Z80 | what the 68000 writes to its memory, its bus and its reset, the FM chip and the PSG, in a list of 64 (`z80_later()`). While the 68000 has the bus the Z80 stands: once the list is empty, a byte for its memory goes there at once, and a new program for it is soon copied | `z80_up()`: the 68000 reads something on that side or exchanges pieces of the cartridge, the list is full, or the picture is over. A Z80 that reaches for the work memory or the picture chip may not stay behind that far: `facts/machine.md`, "What the core does in its own way" |
| The sound chips | all writes, in lists with their time. What a read gives (timers, busy) is known without a sample | the end of the picture: `sound_to()` makes all samples, one channel after the other |
| The painter | the lines that are due, and a log of what changed between them: registers, colours, scroll, video memory | the end of the picture: `painter_finish()` paints it as a whole, and only what is different from the last one. If the status is read, the painter finds out about the sprites up to there and paints nothing |

At the end of the picture come in this order: the Z80, the sound, the painter. Last, what the Z80 took from the 68000 is spread over the lines of the next picture.

**Master System and Game Gear.** `sms_frame()` in `sms.c`. Here the Z80 leads. `z80_small_run()` runs it up to `vdp4_stop()`. What programs ask all the time, the status and the line counter, and bytes for the video memory are done in the assembly, all other ports in C. Sound and painter wait as above.

**What the parts promise each other** is written down in `md.h`. In short:

- Between two pictures everything is in `md`. What a fast part keeps beside it, such as patterns in another form or what the last picture showed, only saves time: after a state was loaded it is thrown away or made anew (`md_loaded()`, which calls `vdp_loaded()` and `painter_loaded()`), and with another game or the button, too.
- Each access says its clock, and nobody asks for a time that is over.
- `vdp.c` and `vdp4.c` tell the painter about each change before they make it. Nobody else may write to the picture memory, its colours or `md_picture`.
- `vdp_stop()` stays true until `vdp_news` is set; `vdp_same()`, `vdp4_quiet()` and `sound_fm_same()` say how long an answer stays the same.
- `md_picture` has plain steps of red, green and blue in the simple version, and the colours of the screen in the fast one (`md_rgb`).

## How fast it is

These numbers come from a model, not from a console. qemu counts the instructions, what is missing in the two caches, and what is written back; what each of these costs was measured on a console ([docs/hardware.md](../../docs/hardware.md), "Processor"). For our Super NES core the console took 0.87 of what the model says in the mean, and 0.51 to 1.28 in single scenes. **This core was never run on a console.** <!-- NUMBERS: times from a console go here, as in the README of frog2000-snes -->

81 scenes of play from 40 games, 60 pictures of each, the core alone without the player. From one picture to the next there are 16.7 ms. PicoDrive is the build that was on the card before.

| For a picture | PicoDrive | This core |
|---|--:|--:|
| Mean of all scenes | 8.3 ms | 3.3 ms |
| Slowest scene | 11.9 ms | 5.4 ms |
| Slowest single picture | 16.0 ms | 7.8 ms |
| Instructions | 2.9 million | 0.9 million |
| Lines that come into the instruction cache | 9,100 | 4,400 |

Each scene is faster: the best one takes 0.22 of PicoDrive's time, the worst one 0.59.

The same 40 games from power on, 2,400 pictures of each, with logos, titles, demos and loading: 6.6 ms in the mean with PicoDrive, 2.4 ms with this core, and in each game at most half of it. The slowest picture of all took 9.0 ms. Titles that change something in every line, and moments in which a game loads much at once, are the slow ones.

The games cannot be in the repository, and the scripts that counted are not in it yet; `cores/frog2000-snes/test/cost.py` counts in the same way for the Super NES core.

## Tests

    sh test/run.sh [M68000 [680X0 [Z80]]]   # all parts, simple and fast; the clones of SingleStepTests are optional, see the top of the file
    sh test/cpu_mips.sh [M68000 [680X0]]    # all of the test of the fast 68000, of which run.sh does an eighth
    sh test/layout.sh [GAME...]             # the order in memory, and whole games in both versions
    sh test/gate.sh [GAME...]               # whole games with buttons, as on the card beside the simple version, here and in qemu
    sh test/life.sh [LIVES [STEPS]]         # the whole core as the player uses it, both versions (run.sh does a few of them)
    sh test/mutants.sh [PART [WORD]]        # small mistakes in a copy of the simple version: each has to be found
    sh test/cpu_mips.sh mutants [WORD]      # the same for the fast 68000, and for the others: painter_mutants.sh,
                                            #   painter4_mutants.sh, sound_fast_mutants.sh, z80_mips_mutants.sh, z80_small_mutants.sh,
                                            #   life_mutants.sh, gate_mutants.sh
    sh test/present.sh [PART ...]           # beside PicoDrive; needs qemu (tools/pr-qemu.sh) and sh cores/picodrive/build.sh
    python3 test/present_games.py LIST --games DIR   # whole games of your own, see the top of the file

Each part of the simple version has a test, `test/PART.c`, and a list of small mistakes that it must find, `test/PART_mutants.txt`. Each fast part has a program that runs it beside the simple one on random work and compares everything: registers, clocks, memory, pictures, samples. What is C runs on this computer, what is assembly in qemu with the toolchain of the console; without qemu it is skipped, and the test says so. `vdp.c` has a slow twin in `test/vdp_slow.h`.

`test/life.sh` looks for what the fast parts forgot to throw away: long random lives in one process through the interface of the player, with states, the button, other games, hidden pictures and battery memory, in programs that it makes up itself and in free games if they are there (mistakes: `test/life_mutants.sh`). Whoever adds a table outside of `md` adds the mistake of not throwing it away to `test/life_mutants.txt`.

`cores/quick-gates.sh genesis` runs `run.sh`, `layout.sh` and `gate.sh` with the free games, and GitHub runs that for every pull request. The lists of SingleStepTests, longer runs and the mistakes only run here. Games under copyright cannot be in this repository: `gate.sh`, `layout.sh` and `life.sh` take files of your own.

## The order in memory

The console's two caches have 16 KiB each, and a picture needs several times that. How often pieces of code push each other out depends only on where they lie, modulo 8 KiB. So with all four fast parts `build.sh` cuts the functions into pieces and writes `genesis.order`, which tells the linker where each one goes; `player/build.sh` takes that file by itself. Not one value changes. Most of the work is done by `cores/frog2000-snes/layout/` (its README, "The order in memory"); `layout/` here has what is different:

| File | What it does |
|---|---|
| `places.txt` | the places, made by `train.sh`. A piece that is not in it fills a gap: after a change of the code it is still right, only slower |
| `train.sh` | looks for better places with a list of scenes: one command, see the top of the file |
| `worst.py` | for `train.sh`: finds the rare pictures in which the places are bad, and makes scenes of them |
| `shared.py` | runs a script of `frog2000-snes/layout` with the names of this core |
| `cc.sh`, `block.py` | compile a file; put the pieces of the processors in assembly where `places.txt` wants them |
| `data.py` | the same for tables, buffers and variables |
| `trace.c`, `pack.py` | for `train.sh`: what ran, and which pieces are needed together and so share a line of the cache |
| `placed.py` | looks whether a finished program has everything at its place |

A new file in C needs nothing. One in assembly has to leave `$28` as it finds it (the build says so if it does not), a new processor in assembly gets its name in `BLOCKS` of `block.py`, and a small variable that several files share gets its name in `ELSEWHERE` of `shared.py`. `near.py` of `frog2000-snes` knows little of C that it never met: what it got wrong with other code is set right in `shared.py`, each with an example in `test/layout_odd.c`.

The scenes for `train.sh` decide what the order is worth. A game that changes colours or registers in every line of a picture, as titles and some levels do, sends the painter through all its code 200 times, and that loop has to fit into the cache as a whole. (Video memory and the vertical scroll may change in every line: the painter still does all lines at once.) Places that were made only from scenes in the middle of a game made such pictures slower than no order at all (one from 22 to 27 ms; now 8). `WORST=DIR` of `train.sh` finds them.

`test/layout.sh` is the test. `test/same_code.py` in it follows each function as the compiler wrote it and as the scripts left it, in symbols, and says where the two do something else: after a change of the scripts or the compiler it is the first thing to run. The order itself can be lost without a wrong picture, so `placed.py` looks at the finished programs, the player for the console among them. `test/layout-gate.sh` does that with the player of the card, as a step of `tools/build-card.sh`.

## Rules

- A number in a comment, as (10.21), is a fact in the sheet that the head of the file names. A change of behaviour needs a fact; if there is none, it is written down as open.
- What nobody knows, and how it is done here, stands in the head of each file and at the end of each sheet.
- On the console each address has its topmost bit, so no code may take that bit for a mark of its own. The tests that run on the console's processor are linked there, too (`HIGH` in the scripts).
- PicoDrive is no judge. Where the two differ, the `present_*.py` scripts name the fact that speaks for this one.
- The lists of SingleStepTests were made by programs, not measured at a chip. The manuals count more.
- What the console has and this core does not: `facts/machine.md`, "What the core leaves out".
- `STATE_VERSION` in `libretro.c` goes up with every change of `md_t`; the player then does not take the states of the version before, so save states of a release are lost with it. `test/pr-saves.py` has the number, too.
- What one version does the other one has to do, too, to the byte. Where that needed a rule that is not the console's, it stands in `facts/machine.md`, "What the core does in its own way".

## What a player notices beside PicoDrive, the core before

All other differences are in the `present_*.py` scripts, each with its reason.

- **Loudness.** Genesis games are about 1 dB louder. Games that play recorded sounds through the small sound chip are up to 5 dB louder there (After Burner II). Master System and Game Gear are 2 to 5 dB louder; that is a choice (`SMALL` in `sound.c`), and somebody should decide it by ear.
- **Instruments with tremolo while the chip's slow oscillator is off** are quieter (`facts/fm.md` 124, O10). Ecco the Dolphin has them. The sources disagree; a recording of a console would settle it.
- **A head that names Japan and Europe but not America** means 60 pictures a second here, 50 there. Golden Axe III runs 20 % faster so (`facts/cartridges.md` 3.7).
- **Sonic 2 with two players** shows both halves of its interlaced picture in turn, as the console does, and fine lines flicker. PicoDrive shows one half only.
- **A file with a part missing** is refused, and the log says why; there the screen stays black.
- **The Master System picture** is always 256 dots wide. PicoDrive cuts 8 off when a game hides them.
- **Save files** of the battery memory are the same byte for byte, in both directions. Save states are not: this core cannot read those of PicoDrive. The player shows their slots as empty and leaves the files alone until somebody saves there.
- **The dots of a line** can differ for one line where a game changes colours or registers in the middle of a picture.
