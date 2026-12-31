# A new Super NES core (issue 37)

Written only from descriptions of the hardware and from tests, under the MIT licence. **Nothing here goes on the card yet.** The present core is `cores/snes9x2005/`. Whoever works here does not open it; the rules are in issue 37.

Step 2 was the simple version in plain C. It is meant to be right and easy to read, not fast. In step 3 its parts are replaced by assembly, one after the other, and each is checked against it. Three are there: the 65816 (issue 86), the painter (issue 92) and the sound (issue 97; first only fast C). Issue 100 then took away work that did nothing, and gave the code an order in memory. Issue 120 went through the games that were still too slow. After the first try on a console (issues 128 and 140) all of them were made faster once more, this time with scenes that are played. `build.sh` takes the fast ones, `CPU=c PICTURE=c SOUND=c build.sh` the simple ones; pictures, sound and states are the same.

| File | What it is |
|---|---|
| `snes.h` | the whole state in one block without pointers: a save state is a copy of it |
| `cpu.h` | the 65816, one bus access after the other |
| `cpu_mips.py` | writes the 65816 in MIPS assembly |
| `cpu_mips.h` | puts it into the machine: which work goes to C, and when |
| `check_ins.py` | finds the instructions that the console's processor could do wrong, see below; `build.sh` asks it |
| `round.c`, `round.h` | does one round of a loop on a copy of the registers, to find out whether it only waits |
| `machine.c` | time, the bus, interrupts, DMA and HDMA, the registers of the processor's chip |
| `cart.c` | what kind of cartridge a file is, which chip it has, and where its memory lies |
| `cpu_raw.h` | the registers as the assembly wants them, for the 65816 of the console or a second one |
| `chip.h`, `chips/` | how a special chip is connected to the machine, and one file for each of them, some with others beside it for the fast version |
| `ppu_ports.c` | the ports of the picture chip |
| `ppu.c` | draws a line of the picture: backgrounds, sprites, windows, colour math |
| `painter.c` | the fast painter: gives the same picture as `ppu.c` |
| `painter_mips.S` | its inner loops in MIPS assembly |
| `spc.h` | the SPC700, one bus access after the other |
| `apu.c` | the sound side around it: ports, timers, a start-up program of our own, and how it keeps pace with the 65816 |
| `dsp.c` | the chip that makes the sound: eight voices, envelopes, noise, echo. 32,000 samples a second |
| `sound.c` | the fast sound side: gives the same as `apu.c` and `dsp.c`, which are in it for what is rare |
| `sound_mips.S`, `spc_mips.S` | its inner loops and its SPC700 in MIPS assembly |
| `libretro.c` | how the player starts a game, runs a picture, saves and loads |
| `build.sh` | builds the archive for the console's processor, `build/out/cores/snes-new.a`. Nothing calls it yet |
| `run.c` | runs a game file on a computer: trace, text on the screen, sums of the memories, the sound as a WAV file, the last picture as a PPM file |
| `test/` | `run.sh` tests the core, `cpu_mips.sh` runs the assembly beside the C version, `painter.sh` the fast painter and `both.sh` the fast sound beside the simple ones, `programs.sh` small random programs in the whole core, fast and simple, `fx.sh` the Super FX, `rare.sh` the chips OBC1, S-RTC, S-DD1 and SPC7110, `gate.sh` runs games in the core beside the present one, `rows.sh` compares our own test programs in both cores, however fast each one is, `dsp1.sh` tests the chip DSP-1 by itself and beside the present core, `sa1.sh` the SA-1 by itself and with random programs, `ins.sh` tries `check_ins.py`, `mutants.sh` shows that they find mistakes (`rows.sh` does that by itself), `cost.py` says what a picture costs |
| `layout/` | the order of the code in memory: `cc.sh` compiles a file and has `cut.py` cut its functions into pieces, `places.txt` says where the pieces lie, `order.py` tells the linker, `train.sh` looks for better places with `place.c` |
| `step1/` | the test pieces for the speed: a 65816 loop in assembly and a painter |

    bash test/run.sh PETERLEMON SINGLESTEP SINGLESTEP-SPC   # optional clones, see the top of the file
    bash build.sh                       # also gets libretro.h, which the tests of the interface need
    bash test/cpu_mips.sh               # needs qemu (tools/pr-qemu.sh)
    bash test/painter.sh                # half of it needs qemu
    bash test/both.sh                   # this, too
    bash test/programs.sh               # needs qemu
    bash test/sa1.sh                    # run.sh calls it, too; half of it needs qemu; sa1_mutants.sh shows that it finds mistakes
    bash test/cx4.sh                    # half of it needs qemu; cx4_mutants.sh shows that it finds mistakes
    sh test/fx.sh                       # the Super FX; half of it needs qemu; fx_mutants.sh shows that it finds mistakes
    sh test/dsp1.sh                     # compares only with what is there: qemu, build/out/cores
    bash test/rare.sh                   # half of it needs qemu
    bash test/gate.sh GAME...           # needs build/out/cores/snes9x2005.a and qemu, see the top of the file
    sh test/rows.sh                     # needs the same two, and our own programs, see the top of the file
    bash test/mutants.sh "" GAME GAME GAME
    python3 test/cost.py GAME...        # needs qemu with plugins (tools/pr-qemu.sh)

## Sources

- libretro.h of [libretro-common](https://github.com/libretro/libretro-common) (MIT): the interface
- [Fullsnes](https://problemkaputt.de/fullsnes.htm)
- [Super Famicom Development Wiki](https://wiki.superfamicom.org): Timing, DMA and HDMA, Registers, Memory Mapping, Backgrounds, Sprites, Windows, Rendering the Screen, S-DD1, SPC7110
- Seiko Epson, [Application Manual of the RTC-4513](https://download.epson.eu/pub/electronics-de/quartz/manual/rtc4513.pdf), a clock
- the instruction tables of the W65C816S data sheet
- for the Super FX: the page "Super FX" of [SnesLab](https://sneslab.net) and its page for each instruction, and US patent 5,724,497, which describes the first of these chips
- for the SA-1 also [SnesLab](https://sneslab.net/wiki/SA-1) ("SA-1", "SA-1 Hardware Behavior"), and for its speeds the photos of the [SNES Speed Test](https://github.com/VitorVilela7/SnesSpeedTest) on a real cartridge
- for the times of the Cx4: "Some tidbits about the Cx4" in the NESdev forum
- [SingleStepTests/65816](https://github.com/SingleStepTests/65816), [SingleStepTests/spc700](https://github.com/SingleStepTests/spc700) and the programs of [PeterLemon/SNES](https://github.com/PeterLemon/SNES), only to test with. One thing was taken from the lists of the SPC700 tests: in which order an instruction uses the bus
- for the chip DSP-1 only, and only for facts: Nintendo's "SNES Development Manual", book II, section 3 (the owner's decision, [chips/dsp1.md](chips/dsp1.md)), and [SnesLab](https://sneslab.net/wiki/DSP1)
- [docs/snes-lessons.md](../../docs/snes-lessons.md): what the present core taught us, mostly about the special chips, in plain words and without code (rule 5 of issue 37)

Each file names what it was written from. Facts were taken, no text and no code.

## Where it differs from the present core, and why

| Program | What | Why |
|---|---|---|
| `horizontal-shooter` | about 500 bytes of picture memory | The file has 109,824 bytes, no full number of banks. The present core reads zeros where the file still has data |

| `astrohawk` | 19 KB of picture memory stay empty | The program copies them while the picture is on. The descriptions say that the console refuses that; the present core takes them |

**The picture.** `run -v` writes every picture. 28 free games ran for 400 pictures and 47 picture programs of PeterLemon/SNES for 60, and each dot was compared with the present core, whose pictures may come a few earlier or later. In 48 of the 75 every picture was the same when both ran for 60. The rest:

| What | New | Present core | Seen in |
|---|---|---|---|
| Brightness | (n + 1) / 16, as described | n / 15. This is taken out of the comparison | everything that fades |
| Mode 7 | the lowest 6 bits of three products do not count, as described | they count. Without this rule the new core gives the same dots | `moonbase`, `StarWars` |
| 512 dots in a line, with new colours in each line | drawn | black | the 4 programs `...HiRes` |
| Interlace | the first row is row 2 of the background, as line 1 shows row 1 | everything a row lower; sprites with 2133.1 at another height | 6 programs `Interlace...`, `smalltext` |
| Mosaic in modes 5 and 6 | at least one whole dot, as described | half dots | `MosaicMode5` |
| Two windows joined with XNOR | the last dot is X2, as described | one dot further | `jetpilotrising` |
| A picture that is switched on halfway | dark above, drawn below | all of it drawn, or from an earlier line on | one picture each in several programs |
| Something moves at another moment | | | `bucket`, `kannagi` (shows how long it takes), `saf` (jumps with the music; with the sound chip 0.1% faster it does so in the new core, too) |

`speed_test_v51` shows how fast the SA-1 is, see there; `horizontal-shooter` and `astrohawk` see above.

The author of PeterLemon/SNES put a picture beside most programs. **35 of the 41 are the new core's, dot by dot**, among them the four `...HiRes`, three with interlace and `RedSpace9BitHDMA`, where the present core gives something else. The other 6 show a moment after some buttons, or other colours (`test/pictures.py` says which). One contradicts the description: `MosaicMode5` with blocks 8 dots wide and 16 lines high. The new core makes them as high as wide. We do not know which emulator or console the author's pictures come from.

**The sound** cannot be compared bit by bit: the present core makes 0.8% more samples for the same note. With that taken out (and the order of the echo filter turned round, see below), the sound of `PlayBRRSample` of PeterLemon/SNES is the same but for the loudness: correlation 0.9999 in the middle of 96 pieces, also with other settings of envelope and echo. What is left follows the description in the new core:

| What | New | Present core |
|---|---|---|
| The 8 numbers of the echo filter | the first belongs to the oldest sample, so an echo with only this number comes 7 samples later | the other way round |
| Slow fading ("exponential") | below 1/8 of the full level it goes down evenly and ends | goes on fading, about one and a half times as long |
| Noise | as loud as a full sample | about half as loud |
| Loudness of a voice | volume / 128 | up to 2% louder |
| `nwarpdaisakusen` | the music plays | the same now; before, each piece of music stopped after about 1/8 second |

These are comparisons on a computer. None of them was checked on a console.

**All of it as a test.** `test/gate.sh` builds the new core with the brightness and the mode 7 of the present one (`-DGATE`), because those two would hide everything else. Then 28 free games run for 300 pictures from power on, without buttons. In 13 of them every picture, the picture memory, the battery memory and the loudness are the same. The other 15 stand in `test/games.py`, each with its reason and with how much may differ. The counts are from this comparison; they are not a promise for other games.

**Our own test programs.** Two right cores are not equally fast, above all with a special chip, so a picture must not be compared with the one that has the same number. `test/rows.sh` compares what a program shows one after another, as [docs/snes-lessons.md](../../docs/snes-lessons.md) asks for. In the first 300 pictures, without buttons, 24 of the 32 programs that every core must show are the same as in the present core (count); `c-battle1`, `c-battle2`, `c-sa1b-1`, the four `opttest-*` and one sprite in `c-poly1` are not (issue 144). Later `c-spin2`, `c-run2`, `c-poly2` and `c-field1` differ, too, in a few dots, from pictures 385, 428, 701 and 1040 on. `MUTANTS=1 sh test/rows.sh` finds 16 mistakes that were planted in the new core, and does not mind when a chip or the processor is only slower.

**Larger games.** 40 commercial games without an extra chip, which are not in the repository, ran for 600 pictures from power on in both cores, and for 3,200 pictures with buttons pressed. All 40 start and can be played, and states and skipped pictures are right. 15 are the same in everything that is compared. The reasons for the others:

| What | New | Present core | Seen in |
|---|---|---|---|
| Time that instructions take | as in the tables of the data sheet, and 40 clocks of each line for the refresh of the memory; `test/speed.py` measures 25 of them | no refresh (3% faster); no extra cycle for `(dp),Y` and `abs,Y` with 16-bit registers; `JSL` and `RTL` together one cycle less | many games start 1 to 10% later in the new core, and things that move by different clocks are at other places to each other: `Zelda`, `Gradius III`, `Mortal Kombat 1-3`, `Secret of Mana`, `Super Punch-Out!!`, `Donkey Kong Country 3`, `Breath of Fire II`, `The Empire Strikes Back` |
| `ActRaiser` 1 and 2, `Earthworm Jim 2` | like every other game | knows them by their name and treats them in another way. With the name changed, `ActRaiser` no longer starts 20 pictures earlier, and all three have less sound or none | |
| The mode changes at dot 1 of a line | counts for this line, whose first dot is dot 22 | counts from the next line on | the title of `F-Zero` |
| An offset for each column (modes 2 and 4) | the lower three bits of BG3HOFS do not count; column T takes entry T-1 | they count, so a column can take the next entry | our own test program `opttest-v0`; more in issue 144 |
| The 34 tiles of sprites in a line | only tiles that begin between dot -7 and 255 count | one that begins at exactly dot 256 counts, too | our own test programs `c-run2`, `c-field1` |
| Main volume after a reset of the sound chip | stays | the same now; before, it became 127 (issue 67) | `Donkey Kong Country` 2 and 3, 6.5 dB louder there before |
| GAIN, exponential decrease | as in the table of rates | about twice as fast | `Final Fantasy II`, `Mega Man X` |
| High sounds | rounded by the curve of the description | straight lines between two samples | a guess for the 1 to 2 dB in `Gradius III`, `Dracula X`, `Super R-Type`, `Contra III` |

Not explained: in `Killer Instinct` the first dot of some lines in 10 pictures, and 1 dB in `X-Men`.

## The 65816 in assembly

Each instruction has its place in a table, and there is a table for each width of the registers, so nothing is looked up. The assembly does what needs only plain memory, and stops one instruction before anything happens that must not fall into an instruction: an interrupt, the end of the picture. That instruction, DMA, decimal mode, BRK, RTI and other rare things are done by the C version, cycle by cycle. So every clock is the same.

**DMA and HDMA come between two instructions.** On the console they take the bus between two cycles of the processor, so also in the middle of an instruction. No game can count on which cycle that is, but to follow it, both versions had to look for HDMA in every cycle, and in play nearly every game has HDMA in every line. Now both do it when the instruction is over during which it became due. The time it takes is the same, and what it writes comes at most one instruction later: some of the 340 dots of a line.

**A line in which nothing else can happen** is most of them: no interrupt, no DMA, no chip that wants the time, not the first or last of the picture. In such a line (`calm` in `machine.c`) all that the machine does by itself, the pause for the memory, the end of the line, HDMA and the note for the painter, is done in one piece each, and the assembly goes on without taking its registers out. HDMA itself writes scrolling, mode 7, windows and colours without going through the registers one by one. A program that writes to a register whose moment does not matter (multiplication, division, the tables of DMA, 2180 to 2183) does not end the assembly's run either. The simple version has none of these ways, so the comparisons below test them all.

**How it was checked**, on the console's processor in qemu, not on a console:

- `test/cpu_mips.sh`: random instructions, each with new registers and with many addresses where memory ends or registers begin, on two machines side by side. Registers, clock and all registers of the machine are compared after each, all memories after every 32. Also long loops, block moves and WAI with interrupts and HDMA by chance.
- `test/gate.sh`: free games give the same pictures, sounds, memories and state with the fast core, the simple one, and on a computer.
- 40 commercial games without an extra chip, which are not in the repository, ran for 1,500 pictures with buttons pressed: every sound, the memories and a state are the same with both.

This comparison found two mistakes in the C version, both repaired. When a DMA was started just where HDMA begins in a line, and no channel had HDMA, the processor paused for some clocks for nothing. And when a program changed from 239 to 224 lines after line 225, lines below the picture were drawn, over other memory.

**What it costs** is in the table under "Scenes that are played".

One known difference: a program that runs on over the end of one memory into another without a jump, at 1FFF, 7FFF or FFFF. The assembly reads on in the first one. No game is known that does it.

## Scenes that are played

All earlier numbers here come from the first minutes of the games, with buttons pressed at random: titles, menus, demos. The first try on a console showed that this says little about playing. So there are now 30 scenes from the middle of 19 games, which are not in the repository: fights, levels, races, each with its own buttons. Time for a picture in them, ms, mean of 40 pictures; from the model, not measured on a console:

| | before | now | present core |
|---|--:|--:|--:|
| A Link to the Past, rain | 12.2 | 5.7 | 11.0 |
| Return of the Jedi, the speeder | 19.1 | 9.0 | 14.0 |
| Mortal Kombat 3, a fight | 18.0 | 8.4 | 12.8 |
| Final Fantasy III, a walk and 2 fights | 16.1 | 7.2 | 10.7 |
| Chrono Trigger, 3 scenes | 13.4 | 6.8 | 10.1 |
| Street Fighter II Turbo, a fight | 9.9 | 5.6 | 8.8 |
| Super Metroid, 4 scenes | 15.2 | 8.1 | 11.2 |
| Mega Man X | 8.4 | 5.5 | 8.5 |
| Dracula X, 2 scenes | 11.8 | 7.6 | 10.1 |
| Donkey Kong Country 1 and 2, 3 levels | 9.9 | 7.6 | 9.8 |
| Super Mario RPG, a fight | 13.4 | 9.3 | 11.5 |
| Killer Instinct, a fight | 12.9 | 9.8 | 11.9 |
| Earthworm Jim 2 | 13.1 | 7.4 | 8.2 |
| Super Mario World | 8.3 | 6.4 | 7.0 |
| F-Zero, 2 scenes of a race | 16.1 | 10.9 | 10.7 |
| Star Fox, first level | 20.4 | 12.5 | 11.3 |
| Super Mario Kart, a race | 20.8 | 14.8 | 11.8 |
| Super Mario RPG, Bowser's Keep | 20.9 | 16.8 | 13.6 |
| Yoshi's Island, first level | 26.2 | 20.6 | 10.3 |
| **mean of the 30 scenes** | **14.6** | **8.9** | **10.6** |
| scenes above the mark of 14 ms | 17 | 3 | 0 |

The work went into what these scenes have and menus do not: HDMA in every line, layers over layers, many sprites, voices that change all the time. In 25 of the 30 this core is faster than the present one now. It is still slower in three scenes with a chip in the cartridge (Bowser's Keep, Star Fox, the race of Super Mario Kart), a little in one of F-Zero, and by far in Yoshi's Island. The tables further down are older, where they do not say something else.

**Measured on a console**, both cores in turn, ms, mean of 600 pictures; in brackets the time that one picture in a hundred goes over. In six scenes the console also compared 1,800 pictures each, the sound and the state with what a computer had worked out: no difference.

| | this core | present core |
|---|--:|--:|
| Final Fantasy III, a walk | 7.8 (11.1) | 11.2 (12.9) |
| Final Fantasy III, a fight | 6.8 (11.1) | 10.1 (12.6) |
| Super Metroid, Crateria | 8.2 (10.1) | 10.5 (12.5) |
| Super Metroid, Ridley | 7.6 (9.7) | 9.6 (11.6) |
| Chrono Trigger, a field | 6.1 (9.2) | 8.7 (10.5) |
| Donkey Kong Country 2, a level | 8.6 (10.9) | 10.1 (12.1) |
| Mortal Kombat 3, a fight | 10.5 (16.8) | 12.6 (15.5) |
| Super Mario RPG, a fight | 10.2 (17.0) | 11.9 (14.1) |
| F-Zero, a race | 11.6 (13.6) | 10.7 (12.7) |
| F-Zero, the start | 11.5 (13.6) | 10.7 (13.0) |
| Star Fox, first level | 13.1 (20.3) | 10.4 (16.1) |
| Super Mario Kart, a race | 14.9 (17.3) | 11.5 (13.3) |
| Super Mario RPG, Bowser's Keep | 15.9 (21.7) | 12.4 (14.5) |
| Yoshi's Island, first level | 17.0 (19.6) | 9.5 (11.4) |

How the model fits: on the console these scenes took 0.80 to 1.25 times what the model says for this core, 1.01 in the mean, and 0.88 to 1.05 times for the present one.

**Played on a console** for 37 minutes, ten games: nothing stopped, and the pictures were right as far as an eye can see. Too slow were Star Fox, Yoshi's Island and Bowser's Keep, a little a boss in Mega Man X2. When pictures come late, the slanted line of the screen can be seen (docs/design.md 6.11). And a game that loads sounds slows down for that time: in Super Metroid a picture takes 27 ms there (measured on a console and in the model), in the present core 13 at most (from the model).

## Two instructions that the console does wrong

The first card with this core stopped in three games and drew wrong dots in others, though the very same programs did everything right in qemu. The reason are the instructions `ins` and `ext`: the console's processor at times gives the instruction behind them a wrong value ([docs/hardware.md](../../docs/hardware.md), "Processor", has the rule). The assembly had 5,200 `ins`, and more than 200 of them had an instruction behind them that could be hit. A wrong register gave a dot of a wrong colour in the painter and a wrong address in the 65816, and so the crashes.

How it was found, on a console: a program that runs a game and compares the picture, the sound and the state again and again with what a computer had worked out before; and one that makes up random pieces of code out of the instructions the core uses. Issue 128 has more about both. With the repaired core the first one found no difference in 19 runs with nine games, 38,000 pictures, while the old one went wrong again in the same hour (measured on a console).

**No part of the core has an `ins` now**, and no `ext` with an instruction behind it that could be hit. Two or three other instructions do the work of an `ins`. `check_ins.py` looks for both, also behind jumps, and `build.sh` stops if it finds one. It cannot see the code that the Cx4 makes while a game runs; `test/cx4.c` looks at that. `test/ins.sh` tries `check_ins.py` with known pieces of code.

## Loops that wait, and the order in memory

**Loops that wait.** Most of the 40 games spend more than a third of the time in a loop of two or three instructions: they wait for the end of the picture, or for an answer of the sound processor. When it is certain that the next rounds will be like this one until something happens, `cpu_mips.h` takes their time off at once and goes on behind them. It knows a loop that asks one place in memory, one that asks a port of the sound processor (which runs ahead and says when it will speak next), one that waits for the blank or the controllers (4212), and WAI. Any other short loop runs one round on a copy of the registers with `cpu.h` itself, and counts as waiting only if every register is as before and nothing new was written. In the same way a multiplication or division is over at once when nobody can look at it before its time.

Many games have HDMA in every line, and wait while it goes on, most of all for a chip in the cartridge. It comes between two instructions, so `hdma_waits()` notes how long the instructions of one round of the loop take, and then does all lines up to the next event in one place: HDMA, what the machine does by itself, and one by one only the instructions of the round that HDMA comes into. It takes 1 to 4 ms a picture off the 65816's part in Star Fox and Yoshi's Island (when it was made: 13.3 to 9.9 ms in a flight, 11.7 to 10.4 in a level; from the model).

It ends at a clock, not after so many lines, so it also helps where a wait is over after one or two lines. It knows loops that ask 4212, which says something else in the blank of each line. And when a chip runs ahead of a program that waits for it, `snes_hdma_apart()` first follows the tables of HDMA to the end of the picture: only what they really lead to counts, not where they could lead. A block that is moved into a chip goes there byte by byte, but without leaving this way. Super Mario RPG needs all four.

**The order in memory.** The instruction cache has 16 KiB, and what the core needs for a picture is several times that. How often pieces of code push each other out depends only on where they lie, modulo 8 KiB. A function is not all needed or all not, so `layout/cc.sh` has the compiler write assembly, and `layout/cut.py` cuts it into pieces of 64 bytes or more, each of which ends with a jump that is always taken, so that it can lie anywhere. `build.sh` writes `snes-new.order`, which puts the pieces where `layout/places.txt` wants them; `player/build.sh` takes that file by itself. `layout/train.sh` makes `layout/places.txt`: it notes which lines of code some pictures of each game need, counts the misses for each set of the cache, and tries other places. A game that misses more counts more. A piece that was changed or is new only costs time. After larger changes it is worth to run it again.

The data cache has the same size. The core puts its tables, the map of the memory and the state of the machine at round addresses, so they always take the same places in it. The small variables did not: each new version had them somewhere else, and by chance on the same places. That cost up to 1.2 ms in a heavy scene, and one version was slower than the one before without a reason in the code. Now `order.py` puts them all together where the others are not (from the model: 39 instead of 44 of 1,000 pictures above 16.7 ms).

`places.txt` was made first from many games and then once more, beginning with those places, from the 30 scenes that are played. In these the misses of the instruction cache went from 29,800 to 21,100 a picture with the new places (from the model). What it was made from the first time: two pictures at two places (from picture 1300 and from picture 2400 on) of 27 free games and of 40 commercial ones, which are not in the repository, from 66 more scenes of these 40, most of them where a game loads its sounds, and from 14 scenes with the chips. It holds only names and numbers. How well it does, in misses of the instruction cache a picture, from the model; counted for issue 120, before these scenes were added:

| | without places | in order |
|---|--:|--:|
| the 67 games it was made from | 24,900 | 8,000 |
| 20 games that a trial with the other 47 had not seen | 27,000 | 10,500 |

**The whole core beside the present one.** Both cores in the same 40 commercial games without an extra chip, from power-on, 3,000 pictures each with buttons pressed, 120,000 in all; the scene is not always the same in both. The model of `docs/hardware.md`, not measured on a console:

| | after issue 120 | new core | present core |
|---|--:|--:|--:|
| ms a picture, mean | 8.0 | 8.0 | 7.5 |
| 99 of 100 pictures are done in, ms | 29.8 | 20.6 | 16.0 |
| the slowest picture, ms | 64 | 51 | 25 |
| pictures above 16.7 ms, of 1,000 | 35 | 39 | 7 |
| half seconds that need more than half a second, of 3,960 | 130 | 137 | 14 |

A picture has 16.7 ms, and the player needs some of them. The mark of issue 37 is 14 ms. So most scenes are fast enough, and the heaviest are not. Two thirds of the pictures above 16.7 ms are in five games: `Mortal Kombat 3`, `Return of the Jedi`, `Contra III`, `F-Zero` and `Breath of Fire II`. Why:

- They have HDMA in every line, and beside it the program works or sends its sounds. Then nearly all parts of the core run in every line, and a third to a half of the time are misses of the instruction cache. A cache of the same size that could keep any line anywhere would still miss 76 to 89 % as often (counted for a scene each of `F-Zero`, `Mortal Kombat 3` and `Return of the Jedi`), so other places cannot help much. Only less code would.
- `Earthworm Jim 2` and `Donkey Kong Country` need about 30 ms for a second or two while they load their sounds. That is the same, with 512 dots a line on top in the second one.
- `Final Fantasy III` has full screens on top of each other, with colour math. That is work with dots, not misses.

**How it was checked**, on the console's processor in qemu, not on a console:

- `test/programs.sh`: small random programs for the whole core. They wait in all these loops, with and without interrupts, also in loops that allow interrupts only for a moment, multiply, divide, move blocks, change the registers that say when something happens, and have HDMA in every line. After each piece they note the registers and the place of the beam, so one clock too many is seen. The programs from 5001 on wait for the picture's end, those from 7001 on do that in long loops that ask 4212. The programs from 9001 on have everything at once, also what games do not do: tables of HDMA anywhere, copies to and from odd places, interlace, 50 Hz. 1,600 programs, and 1,100 with the chip of `test/chip.c`, 100 pictures each: every picture, the sound, the memories and a state are the same with the fast core and the simple one. The planted mistakes are all found.
- `test/gate.sh`, `test/cpu_mips.sh` and `test/both.sh`, as above and below.
- 40 commercial games, which are not in the repository, and 28 free ones ran for 1,500 pictures with buttons pressed on a computer, where the simple version before this work, the simple one now and the fast painter and sound gave the same. The fast core with the assembly, in the order of `places.txt`, ran the 40 for 100 pictures in qemu: the same. After issue 120 and after issue 140 all of this was done again.

They found a mistake that both versions had from the start: when a program changed between 224 and 239 lines at the wrong moment in each picture, the picture never ended, and the player would have stopped. Now it ends with the last line at the latest.

## The fast painter

`ppu.c` works out each dot for itself. `painter.c` only notes that a line is due and what changes between the lines, and draws the picture in one go when it is over, or before a program changes the picture memory or the sprites. It draws tile by tile in blocks of up to 8 lines, with colours that are finished already. Many games change the scrolling, the rotation of mode 7 or the colour behind everything in each line. These have a value for each line, so the lines still are one block. With an offset for each column (modes 2 and 4) the columns are drawn by tiles, too, and with 512 dots (mode 5) each screen gets its half of the dots as tiles of their own. What else is seldom (mode 6, too many sprites) goes line by line; so does a mosaic, but lines that are the same are drawn once. The head of the file says more.

Three things keep it from drawing what is not needed:

- **What is as it was is not drawn again.** Each block notes which parts of the picture memory it read (512 bytes of tiles, 64 bytes of a map), which colours it used and how many lines it had. In the next picture it stays if nothing of that changed, no sprite came or went there, and the registers that count are the same at its first line and change in the same way until its last. If only sprites moved, only the columns between the first and the last of them are drawn. In 30 scenes from the middle of 19 games a quarter of the lines stays, in a quiet fight three quarters. A picture in which all moves gains nothing and pays about 0.04 ms.
- **What is behind something is not drawn.** The layers are looked at from front to back before the first dot is drawn. A tile behind full tiles gets no entry in the list, and a layer behind a full layer is left out. The second screen is only drawn in the columns where the colour math uses it.
- **What is needed for each block stays in the data cache.** All of that is one structure at a round address. What is needed again and again lies where the lines that are being drawn do not push it out.

**How it was checked**

- `test/painter.sh`: random memory, registers and sprites, and changes between the lines, in both painters: every dot, the size of the picture and the two flags of the sprites. Four of five pictures are nearly the one before, with a few small changes, because of what is not drawn again; in many of them only sprites move. On a computer, and on the console's processor in qemu with the loops in assembly. `test/mutants.sh pnt-` puts some 140 mistakes into it, one at a time; all are found.
- `test/gate.sh`, as above.
- 40 commercial games without an extra chip, which are not in the repository, ran for 1,500 pictures with buttons pressed on a computer: every picture, sound, the memories and a state are the same with both painters. For 100 pictures also in qemu, with the 65816 in assembly.

**What it costs**, from the model in `docs/hardware.md`, not measured on a console. `test/cost.py --frames 8 --at 300` with 27 free games, and `--at 1300` with buttons pressed for the 40 others; all three parts as they are now; ms, mean of a picture:

| | simple | fast | simple, 40 games | fast, 40 games |
|---|--:|--:|--:|--:|
| picture | 107.5 | 4.1 | 90.4 | 3.7 |
| processor, time, DMA, HDMA and registers | 8.9 | 1.1 | 14.5 | 2.1 |
| sound (see below) | 7.0 | 1.0 | 12.7 | 2.1 |

These numbers are older than the three things above. In 26 scenes from the middle of games, 20 pictures each, the painter needs 2.3 ms a picture with them and needed 4.4 before (both without the misses of the instruction cache, which depend on the order in memory). A plain picture needs 1 to 3 ms, one that mixes two screens 5 to 7. The slowest free one is `smalltext` (512 dots and interlace in every line): 15.5 ms a picture for the whole core, 25 before 512 dots were drawn by tiles.

## The fast sound

`apu.c` does one cycle after the other, and stops in the middle of an instruction each time the 65816 looks at a port. `sound.c` does as much as it can in one go, mostly once a picture. The head of the file says more.

- **The SPC700** runs ahead of the 65816 in whole instructions, up to the end of the picture, until it wants to know what the 65816 has written to a port. What it writes itself carries the cycle in which the 65816 may see it. A loop that only waits is skipped. While a port surely stays the same, the 65816 gets its answer at once.
- **The sound chip** comes behind, mostly when the picture is over, and does up to 128 samples at once, one voice after the other. What the SPC700 writes to its registers waits until the chip is there, with the cycle from which on it counts: there is a list for each voice, one for the notes that begin and end, and one for the rest, so that a new note of one voice does not stop the others. When the SPC700 writes over a sample that was not played yet, the old byte is noted with its cycle. Only when it reads what the echo has written, or changes where the echo lies, the chip has to come at once.
- **Asking the chip.** Some programs ask in a loop whether a voice has ended. For this the chip does whole samples, and what the voices would do in the one that has begun is worked out only to see it.
- **Timers** are counted when one of them is due.
- **In assembly** are the SPC700 (`spc_mips.S`: small, because each line of code has to come into the cache again in each picture; what is rare in it goes through `spc.h`), the loop that adds a voice to the sum, both sides at once, and echo and volume. In a voice no sum of four samples and in the sum no voice can turn over most of the time; where they could, another loop looks at each sample. The echo filter keeps the sums for the next samples in registers, so it needs none of the old ones.
- What these loops work with is one block of 8 KiB, one way of the data cache.

**How it was checked**

- `test/both.sh`: programs, samples and settings of the chip made up at random, and a 65816 that reads and writes the ports at any time: what it reads, every sample, all memory and registers. On a computer and on the console's processor in qemu. More than 700,000 such programs gave the same with the version of issue 97, and more than 150,000 with the one of issue 120. Before that, the long runs had found two mistakes that only one program in 15,000 and one in 200,000 showed; the test now makes such cases more often. It also looks whether everything the sound chip reads was marked before, so that a write there would have been noticed: that found a third mistake, which no sound had shown.
- `test/mutants.sh snd-`: 129 planted mistakes, 22 of them in the assembly, are all found.
- `test/gate.sh`, as above.
- 40 commercial games without an extra chip, which are not in the repository, as above: 1,500 pictures on a computer, 100 in qemu with all fast parts: the same.

**What it costs** is in the table above, but from before the last changes. In 26 scenes of play of 16 games the sound needed 2.4 ms a picture then and 1.2 now (0.5 to 2.1): 340,000 instructions instead of 680,000, and 2,100 misses of the instruction cache instead of 5,300. A quarter of it is the SPC700, about 29 instructions for each of its own, and nearly a half the voices.

**Heard on a console** in ten games: no clicks, voices and music right, but duller than the present core. Between two samples the description rounds with a curve, as the real chip does; the present core draws straight lines. In six scenes most tones from 2 to 11 kHz come out 0.5 to 8 dB weaker because of that (worked out on a computer). In games that are too slow the sound has holes.

## Special chips

A chip in the cartridge is one file in `chips/`, connected only through `chip.h`, which says what it has to keep to. In short:

- **On the bus:** for every 8 KiB the chip says whether there is plain memory (`place()`), or whether it wants to be asked for each byte (`read()`, `write()`). Processor, DMA and HDMA all go the same way. What the processor finds at an address can change at any time, also under the running program.
- **Time:** the chip is behind most of the time, and catches up when somebody looks at it, at the end of a picture, and at one clock that it can name in advance (`snes_chip_at()`). How often it is asked must make no difference. So the 65816 in assembly keeps running in long stretches, and the chip runs in long stretches, too. When a program only waits for the chip, the chip says for how long it will answer the same (`silent()`), and those rounds are left out.
- **Taking the program away:** a chip that does this many times in a picture has up to four ready maps (`snes_map_view()`); a change is then only another pointer.
- **Interrupts:** a line that the chip holds (`sn.chip_irq`), and vectors of its own.
- **DMA:** a chip can give other bytes for a copy than those in the memory.
- **States and saves:** one struct in `sn.chip`, memory with a battery in `sn.sram`, a clock with a battery behind it in the save file.

A game without a chip pays for this only where the core is slow already. A second 65816 can use the assembly with a block of registers and a map of its own: `cpu_raw.h`.

`test/chip.c` is a chip that no cartridge ever had. `test/chips.c` checks with it what `chip.h` promises, against known answers. `CHIP=1 test/programs.sh` runs random programs that use it in all ways, in the fast core and the simple one: with it, two mistakes were found in the shortcuts of the fast processor, both rare moments at which something of the chip fell next to HDMA or to the sound processor.

### SA-1 (Super Mario RPG)

The SA-1 is a second 65816 in the cartridge, up to four times as fast as the one of the console, with 2 KiB of memory of its own, arithmetic, a timer, a reader of bits and two ways to turn pictures into tiles while they are copied. About 35 games have it. `chips/sa1.c` runs it with the same C version of the processor as the console's, `chips/sa1_mips.h` with the same assembly. The head of `sa1.c` says what the descriptions leave open.

- **Time.** What the chip does can be seen by the console only every 512 clocks, about three times in a line, and for a while after the console has written to it every 64 clocks. Super Mario RPG needs that: it gives the chip a command and looks 18 cycles later whether it is done. With 512 clocks it mostly still found the answer to the command before, and the room behind a battle came back as a heap of wrong tiles. The chip's interrupt for the console comes only every 2048 clocks, a line and a half, or when the console writes to the chip. So it does not matter who asks how often, and both can run in long stretches.
- **Waiting.** In most games one of the two waits for the other. When the console waits, the chip runs ahead until something changes that the console looks at. When the chip waits, its rounds are counted, not done.

**What it costs**, the first 3,000 pictures of Super Mario RPG from power on, without buttons; from the model, not measured on a console; ms a picture:

| | mean | median | above 16.7 |
|---|--:|--:|--:|
| this core | 11.1 | 10.2 | 17% of the pictures |
| this core before the waits with HDMA in every line were made shorter (issue 151) | 12.7 | 9.6 | 22% |
| present core | 11.2 | 11.7 | 9% |

The slow pictures are one long scene of the story, 15 to 23 ms here and 10 to 18 in the present core: the console does HDMA in every line there and asks the chip in between. So this game is not fast enough yet. And the model is too kind to this core: on a console the first 1,800 pictures took 10.0 ms here, before issue 151, and 8.2 in the present core (issue 128).

**How it was checked**, on a computer and on the console's processor in qemu, not on a console:

- `test/sa1.c`: 2,537 checks. 1,806 of them ask whether running ahead gives the same as not running ahead; the others are what the descriptions say, among them the speeds that they name, 10.74 MHz in the ROM and 5.37 in the battery memory, with 7% to spare.
- `test/sa1.sh`: random programs for both processors at once, which wait for each other, send interrupts, copy, calculate, move ROM and memory around, and ask the chip and the sound processor in turn: 600 of them, 100 pictures each, with a state that is loaded in the middle, and 20 more from another one, are the same in the fast core and the simple one. They found three mistakes. Reading the chip against the descriptions two more times found nine others, among them an interrupt that came one instruction too early, with which a game could have waited for ever; the tests reach all of them now. None of this found the steps that were too long, as both versions had them: a fight in Super Mario RPG did.
- `test/sa1_mutants.sh`: 232 planted mistakes are all found.
- Our own programs for the SA-1 (issue 126) beside the present core, 300 pictures with `test/rows.sh` and 1,000 before that: `c-sa1-1` and the four `sa1lock` show the same row of pictures. In `sa1idle` the colours go on changing, as they should. In `c-sa1b-1` some dots of sprites differ where a line has about 34 tiles of sprites or more; the same scene without the chip, `c-battle1`, differs there, too, so that is not the chip.
- Super Mario RPG, which is not in the repository: 3,000 pictures from power on, 2,500 with buttons pressed and 900 from each of three states in and after fights are the same with the fast core and the simple one, with the sound, the memories and a state.

**Beside the present core**, without buttons: the first 850 pictures are the same, up to 5 later here. Then a scene of the story, in which butterflies fly up, is over after 65 pictures less, and from there on the same pictures come at another moment. In this scene the work of the chip fits just into one picture: with 4% less speed the scene is as long as in the present core. Nobody knows on which side a console is, but its ROM is rather slower than here, see below.

The Speed Test is a free program that measures the chip, and there are photos of it with a real cartridge. MHz, while the console works in its own memory (photos: measured on a console; the rest on a computer):

| The chip's program | here | photo |
|---|--:|--:|
| in the ROM | 10.07 | 10.07 |
| in the battery memory | 5.37 | 5.37 |
| in the internal memory | 10.07 | 10.74 |
| in the ROM, nothing but `JMP` | 10.07 | 7.67 |

The present core gives 10.38 for the first two.

**What is not done.** The ROM costs the chip as much as its internal memory. A real one needs a cycle more for a jump, an odd address or a single byte in the ROM, so a program that jumps a lot can run too fast here. When both processors use the same memory, a real chip has to wait. The photos show how much: from 10.07 to 5.04 MHz when both read the ROM all the time. A trial version that counts this for each access came to the speeds in the photos within 3%. With it, 4,000 pictures of Super Mario RPG with buttons pressed were the same as without it, and 5,000 pictures without buttons came at most 7 pictures later, because the console mostly waits in its own memory while the chip works hard. The fast version cannot count it, so it is left out. A game that keeps both busy in the ROM could run a little too fast here. A cartridge that names 256 KiB of battery memory gets 128, which repeat; whether one was ever sold was not looked up. The fast version has memory at 0800-1FFF of the chip, where a real one and the simple version have nothing; no game is known that uses it.

### Cx4 (Mega Man X2 and X3)

The Cx4 is a small processor that turns sprites and draws wire frames. Its programs are in the cartridge, so `chips/cx4.c` runs them; no command is rebuilt by hand, and nothing of a game is in the file. The table inside the chip is worked out from the formulas in Fullsnes. The times come from the notes of somebody who measured a real chip; the head of the file names them, and says what is not described and what is not done.

In the wire frames of X2 the chip does about 143,000 cycles a picture, up to 190,000. Looking at each instruction would take 26 ms of the 16.7 that there are. So `chips/cx4_mips.h` translates the programs to code of the console's processor when the chip first comes to them: up to 64 KiB, in memory of its own, not in a state. `chips/cx4.c` stays the judge, and does what is rare. The fast core uses the translation, the simple one never does. What a program has drawn is copied to the picture chip in one go (`dma()`), which saves about 2 ms a picture in the wire frames.

What it costs, from the model, not measured on a console; ms a picture, mean of 8 pictures:

| | the chip | all fast parts together |
|---|--:|--:|
| X2, wire frames of the story (from picture 3270) | 2.1, 26.1 before the translation | 15.1 |
| X3, first level (from 3600, with buttons) | 0.8 | 16.2 |
| X3, beams of light in the story (from 1600) | 0.5 | 13.2 |
| X2, title (from 800, with buttons) | 0.9, 26.0 before | 9.8 |
| X2, first level (from 1500, with buttons) | 0.4 | 12.2 |
| three more places | 0.04 to 0.3 | 5.8 to 11.1 |

So two of the eight are above the mark of 14 ms, and not because of the chip: there the time goes into HDMA in every line, which the assembly leaves to C. These numbers are from before `places.txt` knew the chip; with it the wire frames of X2 cost about the same.

**How it was checked**, with `test/cx4.sh`, on a computer and on the console's processor in qemu, not on a console:

- `test/cx4.c`: what the descriptions say, one instruction and one port at a time, with its cycles; the expected numbers were worked out by hand from the text.
- 50,000 random programs beside a small interpreter for this chip that was in this repository already: all registers, flags and memory are the same. It knows no times, so those are compared only with the numbers from the description.
- 20,000 random programs in the translated and in the plain version, in pieces of any length, also with little room for the code: all registers, flags, memory and cycles are the same.
- Both once more on the model of the console's own processor (`tools/qemu-hc15xx`), which stops at instructions that the console lacks and notices code that runs before the cache knows it.
- `test/cx4.py`: a small program of our own that draws with the chip in every picture, 200 pictures in the fast core and the simple one.
- `test/cx4_mutants.sh`: 176 planted mistakes are all found.
- Both games, which are not in the repository: 4,000 pictures from power on, and 3,000 with buttons pressed: every picture, the sound, the memories and a state are the same with the fast core and the simple one.

**Beside the present core**, from power on, without buttons, 5,000 pictures. Apart from the row about the wire frames, the pictures come up to 24 later in the new core, for the reason in the first row of the table under "Larger games".

| Game | What | New | Present core |
|---|---|---|---|
| X3 | 3,649 pictures | the same | |
| X3 | 1,351 pictures, nearly all with the beams of light | the right edge of a window is its last dot, as described | one dot further, in each line of a beam |
| X2 | 3,336 of the first 3,338 pictures | the same; the other two are the first picture of a scene | |
| X2 | the wire frames, from picture 3338 on | turn as slowly as the chip draws | turn faster: a command of the chip takes no time there. Everything after them comes at another moment |

Neither game has battery memory. The present core reports 4 KiB for them all the same, the new one none.

### Super FX (Star Fox, Yoshi's Island)

The Super FX is a processor of its own that also draws dots. Its programs are in the cartridge, so `chips/fx.c` runs them; no command is rebuilt by hand, and nothing of a game is in the file. The head of the file names what it was written from, and says what the descriptions leave open. Nearly all that they describe is there: both speeds, the cache of 512 bytes, the byte that the chip asks the ROM for in advance, the bytes that are still on their way to the RAM while it goes on, and the memories that come and go between the two processors.

**Time.** A job of the chip takes as long as in the descriptions, while the 65816 goes on beside it. To the core this is work in one piece: the chip runs ahead of the 65816, for about 64 lines (at most 112, in a program that hardly ever jumps), and then waits until the machine has come to the same clock. In between nobody can see what it did: the 65816 has neither memory while the chip runs, and only asks whether it is done. If the 65816 takes a memory away in the middle of the work, which Star Fox does in every picture, the chip begins as much later again as it was ahead.

**The fast version.** `chips/fx_fast.h` makes 16 bytes of the program ready at a time and keeps that, up to 64 KiB of programs. For that it takes 1.5 MiB of memory, only when the cartridge has the chip; if there is no room, the simple version does everything. It is not in a state. `chips/fx_mips.S` is the loop over it, in assembly. No code is made at run time. What is rare is left to the simple version, which stays the judge.

What it costs, from the model, not measured on a console; ms a picture, mean of 30 pictures, with buttons pressed (`test/cost.py --frames 60`):

| | the chip | all fast parts together |
|---|--:|--:|
| Star Fox, first flight (from picture 4500) | 4.5, 19.6 with the simple version | 19.8 |
| Star Fox, the tunnel at the start (from 2500) | 5.9 | 18.9 |
| Star Fox, black screen while a level loads (from 3500) | 2.7 | 19.7 |
| Star Fox, the map (from 1500) | 4.2 | 11.6 |
| Star Fox, choice of the buttons (from 800) | 2.1 | 13.8 |
| Yoshi's Island, first level (from 4500) | 4.8, 11.4 with the simple version | 21.1 |
| Yoshi's Island, a sign in the first level (from 3500) | 2.2 | 16.7 |
| Yoshi's Island, story, 3 places (from 800, 1500, 2500) | 4.2 to 6.0 | 19.7 to 23.1 |

**So both games are too slow still**: eight of the ten are above the mark of 14 ms, and seven of them above the 16.7 ms that a picture has. The present core needs about 10 ms in the flight and 8 to 9 in the level ([docs/snes-lessons.md](../../docs/snes-lessons.md)). The chip is the smaller part of it. In Yoshi's Island the 65816 takes 6 to 10 ms, with HDMA in every line.

**How it was checked**, on a computer and on the console's processor in qemu, not on a console:

- `test/fx.sh`: random programs for the chip in the simple and the fast version, in pieces of any length, with ports read and written and memories taken away in between: all registers, flags, memories and clocks are the same. The last runs had 16,000 programs on a computer and 16,000 on the console's processor. The same test asks both versions nearly 300 questions, with answers that were worked out by hand from the descriptions: how long instructions take at both speeds, what the ports say, where the memories lie, the moment of an interrupt. And 27 small programs without an end, 25 of them cut into pieces of every length between two and three lines, for what happens only at one certain cycle.
- The 58 programs for this chip in [PeterLemon/SNES](https://github.com/PeterLemon/SNES), only on a computer, in both C versions. 54 draw the picture that comes with them, as they are; for the other four `test/fx.py` says what it changes, and why.
- `test/rows.sh`: the eight of our own programs for the chip that every core must show. The chip draws the same as in the present core in all of them, also in 1,000 pictures; in `c-poly1`, `c-poly2` and `c-spin2` nine pictures differ, only in dots of sprites (issue 144).
- `test/fx_mutants.sh`: 164 planted mistakes are all found.
- Both games, which are not in the repository, with buttons pressed: 4,600 pictures with the fast core on the console's processor and with the simple one on a computer. Every picture, the sound, the memories and a state are the same.

**Beside the present core**, from power on, 300 pictures: in Star Fox 105 pictures differ, in Yoshi's Island 14, because scenes begin at other moments: in the present core a job of the chip takes no time. The music of Star Fox begins later for the same reason, and is as loud as there (within 1 dB); over all 300 pictures `test/gate.sh` calls it 5.3 dB quieter. At the end 2,127 bytes of the picture memory differ in Star Fox, and in both games some of the memory that the chip works in. The battery memory is as big as there.

**Not done:** while the chip works, 3030 gives its flags as 0, but for the one that says that it works; the console shows them as they are at that moment, and the one that says that the ROM is being read. The later chip (GSU2) can have more memory for the 65816 alone; no game is known that uses it. How fast the chip is beside a console is not measured; the descriptions are vague about code outside of its cache.

### DSP-1

The DSP-1 (`dsp1.c`, issue 129) multiplies, turns points and works out the road of mode 7 for Super Mario Kart, Pilotwings and about 15 more games. The player needs only the game: the commands are rebuilt from descriptions and from the answers of the present core. Of these games only Super Mario Kart was tried, on a computer. Sources, tests and differences: [chips/dsp1.md](chips/dsp1.md).

### OBC1, S-RTC, S-DD1, SPC7110

Seven games have one of these. **Nobody here has one of the seven, so none was ever tried**, neither on a computer nor on a console. All that is said here was tested with programs, pictures and dates of our own.

| Chip | Games | What it does | File |
| --- | --- | --- | --- |
| OBC1 | Metal Combat | puts sprites into a table in the battery memory | `obc1.c` |
| S-RTC | Dai Kaiju Monogatari 2 | a clock with a battery | `srtc.c`, `clocks.c` |
| S-DD1 | Star Ocean, Street Fighter Alpha 2 | unpacks pictures while a DMA runs | `sdd1.c` |
| SPC7110 | Far East of Eden Zero, Momotaro Dentetsu Happy, Super Power League 4 | unpacks pictures, reads its own ROM, multiplies and divides; the first game also has a clock, RTC-4513 | `spc7110.c`, `clocks.c` |

The top of each file lists what the descriptions leave open or say in two ways, and what was chosen. If one of the games does not run, look there first. The largest guesses: where the battery memory of Star Ocean lies; the bytes that the SPC7110 leaves out at the beginning; what switches its direct reading on; and a part of its table of 53 lines that the only published example never reaches (counted from 0, lines 15 to 18 and 34 to 38, and where six more lead to: 5, 14, 20 and 33 after a usual bit, 5 and 41 after an unusual one), where a slip of the pen in the description would not be noticed.

**The clocks.** The console has no clock that runs while it is off. So the time in these games goes on only while they are played. The save file gets a time that is one to ten minutes ahead, and a new one every nine minutes: the time never runs backwards, and the card is not written every second.

**The tests:** `test/rare.sh`.

- Each chip over the bus, as a program would use it: about 18,900 checks. The packed pictures come from `sdd1_pack.py` and `spc7110_pack.py`. Those two were written from the descriptions alone, without a look at the C code, so a mistake in reading a description would have to be made twice. The packer for the SPC7110 also gives, byte for byte, the example that Fullsnes prints in all three modes; the example itself is not in this repository. The dates come from Python's calendar.
- Four small programs that use the chips in every picture: 200 pictures, the sound, the memories and a state are the same on a computer and with the fast core on the console's processor in qemu.
- `test/rare_mutants.sh`: 144 small mistakes in the four chips; the checks find each of them.

**What it costs**, from the model in `docs/hardware.md`, not measured on a console, with made-up tiles: for each KiB 0.35 to 0.45 ms with the S-DD1 and 0.5 to 0.75 ms with the SPC7110; data that hardly packs take up to twice as long. A DMA moves 6.0 KiB at most in a normal pause between two pictures at 60 Hz, so that is 2 to 4.5 ms a picture, 7 at worst. At 50 Hz, or while a game loads with a dark screen, more can be moved. If a game has the SPC7110 leave out many bytes at the beginning, they are unpacked at once when it starts: 30 to 70 ms for 64 KiB. No game is known to do that.

## States and battery saves

- A state is a short head and a copy of the block in `snes.h`: 264,060 bytes, the battery memory, and what a chip needs. States of the present core cannot be loaded, and the other way round. The head has a number for that, and `build.sh` writes one from 1001 on for the player, which checks it, too.
- What would lead outside of a table is looked for before anything is loaded. A state that is refused changes nothing.
- After loading, the first picture with interlace shows the new half in both rows. The older half is not in the state.
- A battery save is the plain memory of the cartridge, as big as the present core makes it. `test/gate.sh` sends one through the present core, the new one and the present one again.
- A reset keeps the memories but for that of the sound side, which begins anew.
- Pictures that the player skips are not drawn. The machine does not notice.
- One DMA can go on for longer than the rest of a picture. The lines of the next picture that it goes over are drawn at once, over those of the picture that is about to be shown. `Donkey Kong Country 2` does that once at the start.

## What is not done, or a guess

- A line is drawn in one go at dot 22, with the registers of that moment. The console reads them dot by dot, so what a program changes within a line is seen one line later here. The sprites of a line are looked up at the same moment, on the console during the line before; their two flags therefore come up to a line late.
- With 512 dots, the first half dot of a line has no main dot on its left. Here it is not joined with anything.
- A new size of the mosaic counts when the block that has begun is over. The description leaves open what the console does.
- The odd order of the sprites that 2103.7 gives when 2102 names a byte within a sprite is not done, nor what the console shows when sprite memory is written during the picture.
- Second screen and 512 dots: the maths of a half dot follow the main dot on its left, as described; checked on no console.

- The DSP does a voice in one go, when the chip reads its volume, not spread over several cycles. A program that changes a register in the few cycles between can hear a difference of one sample.
- Which four samples a voice mixes first after it starts is not in the description. Here they are the first four.
- All rates of the envelopes are counted from one counter, and all begin at the same moment. The description leaves that open.
- The test register of the SPC700 (F0) does nothing.
- What happens when both processors use the same port in the same cycle is not done.

- A byte is read or written at the end of its cycle. The descriptions do not say where in the cycle.
- The automatic reading of the controllers always begins at dot 74.5. On the console it moves with every picture.
- The two dots 153 at which the console misses an interrupt are not done.
- Picture memory is closed while a line is drawn, as described. The memory of the sprites and of the colours is not closed: the descriptions are vague there.
- A program that goes on where no memory is reads what was last on the bus. The fast core does not know that byte when it comes there from plain memory. A random program found it by running wild; no game is known that does it.
- Of the extra chips there are the Super FX, the SA-1, the DSP-1, the Cx4, and OBC1, S-RTC, S-DD1 and SPC7110, none of those four tried with a game (see above). A game with another one is refused, so the player says so instead of showing a black screen.
