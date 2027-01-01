# frog2000-snes, our own Super NES core (issue 37)

Written only from descriptions of the hardware and from tests, under the MIT licence. It is the core that plays the Super NES games on the card. **Whoever works here opens no source of another emulator**, also not `cores/snes9x2005/`: the rules are in issue 37 and in [AGENTS.md](../../AGENTS.md), "Cores of our own".

**Names.** The core is called frog2000-snes, its ID is `snes`: `build/out/cores/snes.a`, `core=snes`, `player:snes`, `frogbench-snes-frog2000`, and `/system/cores/frog2000-snes` on the card. "The former core" on this page is Snes9x 2005 with our patches, `cores/snes9x2005/`, which was on the card up to release 1.0. It is still there to compare with. The usual build does not make it, `sh cores/snes9x2005/build.sh` does.

**Two versions.** The simple one is plain C. It is meant to be right and easy to read, not fast, and it is the judge for the fast one. That has other parts for the 65816 (issue 86), the painter (issue 92) and the sound (issue 97), mostly in assembly, and its code has an order in memory (issue 100). `build.sh` takes the fast parts. `VARIANT=ref1 CPU=c PICTURE=c SOUND=c sh build.sh` takes the simple ones and makes `snes-ref1.a` and `frogbench-snes-ref1` beside them. Pictures, sound and states are the same.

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
| `build.sh` | builds the archive for the console's processor, `build/out/cores/snes.a`, and the benchmark program; `tools/build-card.sh` calls it |
| `run.c` | runs a game file on a computer: trace, text on the screen, sums of the memories, the sound as a WAV file, the last picture as a PPM file |
| `test/` | `run.sh` tests the core, `cpu_mips.sh` runs the assembly beside the C version, `painter.sh` the fast painter and `both.sh` the fast sound beside the simple ones, `programs.sh` small random programs in the whole core, fast and simple, `fx.sh` the Super FX, `rare.sh` the chips OBC1, S-RTC, S-DD1 and SPC7110, `gate.sh` runs games in the core beside the former one, `rows.sh` compares our own test programs in both cores, however fast each one is, `dsp1.sh` tests the chip DSP-1 by itself and beside the former core, `sa1.sh` the SA-1 by itself and with random programs, `ins.sh` tries `check_ins.py`, `mutants.sh` shows that they find mistakes (`rows.sh` does that by itself), `cost.py` says what a picture costs |
| `layout/` | the order of the code in memory: `cc.sh` compiles a file, has `near.py` make the ways between its functions shorter and `cut.py` cut them into pieces, `places.txt` says where the pieces lie, `order.py` tells the linker, `placed.py` looks whether a finished program follows it, `train.sh` looks for better places with `place.c` |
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
    bash test/gate.sh GAME...           # needs qemu; beside the former core only with snes9x2005.a, see the top of the file
    sh test/rows.sh                     # needs snes9x2005.a, qemu and our own programs, see the top of the file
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
- [docs/snes-lessons.md](../../docs/snes-lessons.md): what the former core taught us, mostly about the special chips, in plain words and without code (rule 5 of issue 37)

Each file names what it was written from. Facts were taken, no text and no code.

## Where it differs from the former core, and why

| Program | What | Why |
|---|---|---|
| `horizontal-shooter` | about 500 bytes of picture memory | The file has 109,824 bytes, no full number of banks. The former core reads zeros where the file still has data |
| `astrohawk` | 19 KB of picture memory stay empty | The program copies them while the picture is on. The descriptions say that the console refuses that; the former core takes them |

**The picture.** `run -v` writes every picture. 28 free games ran for 400 pictures and 47 picture programs of PeterLemon/SNES for 60, and each dot was compared with the former core, whose pictures may come a few earlier or later. In 48 of the 75 every picture was the same when both ran for 60. The rest:

| What | This core | Former core | Seen in |
|---|---|---|---|
| Brightness | (n + 1) / 16, as described | n / 15. This is taken out of the comparison | everything that fades |
| Mode 7 | the lowest 6 bits of three products do not count, as described | they count. Without this rule this core would give the same dots | `moonbase`, `StarWars` |
| 512 dots in a line, with new colours in each line | drawn | black | the 4 programs `...HiRes` |
| Interlace | the first row is row 2 of the background, as line 1 shows row 1 | everything a row lower; sprites with 2133.1 at another height | 6 programs `Interlace...`, `smalltext` |
| Mosaic in modes 5 and 6 | at least one whole dot, as described | half dots | `MosaicMode5` |
| Two windows joined with XNOR | the last dot is X2, as described | one dot further | `jetpilotrising` |
| A picture that is switched on halfway | dark above, drawn below | all of it drawn, or from an earlier line on | one picture each in several programs |
| Something moves at another moment | | | `bucket`, `kannagi` (shows how long it takes), `saf` (jumps with the music; with the sound chip 0.1% faster it does so in this core, too) |

`speed_test_v51` shows how fast the SA-1 is, see there; `horizontal-shooter` and `astrohawk` see above.

The author of PeterLemon/SNES put a picture beside most programs. **35 of the 41 are this core's, dot by dot**, among them the four `...HiRes`, three with interlace and `RedSpace9BitHDMA`, where the former core gives something else. The other 6 show a moment after some buttons, or other colours (`test/pictures.py` says which). One contradicts the description: `MosaicMode5` with blocks 8 dots wide and 16 lines high. This core makes them as high as wide. We do not know which emulator or console the author's pictures come from.

**The sound** cannot be compared bit by bit: the former core makes 0.8% more samples for the same note. With that taken out (and the order of the echo filter turned round, see below), the sound of `PlayBRRSample` of PeterLemon/SNES is the same but for the loudness: correlation 0.9999 in the middle of 96 pieces, also with other settings of envelope and echo. What is left follows the description in this core:

| What | This core | Former core |
|---|---|---|
| The 8 numbers of the echo filter | the first belongs to the oldest sample, so an echo with only this number comes 7 samples later | the other way round |
| Slow fading ("exponential") | below 1/8 of the full level it goes down evenly and ends | goes on fading, about one and a half times as long |
| Noise | as loud as a full sample | about half as loud |
| Loudness of a voice | volume / 128 | up to 2% louder |
| `nwarpdaisakusen` | the music plays | the same now; before, each piece of music stopped after about 1/8 second |

These are comparisons on a computer. None of them was checked on a console.

**All of it as a test.** `test/gate.sh` builds this core with the brightness and the mode 7 of the former one (`-DGATE`), because those two would hide everything else. Then 28 free games run for 300 pictures from power on, without buttons. In 13 of them every picture, the picture memory, the battery memory and the loudness are the same. The other 15 stand in `test/games.py`, each with its reason and with how much may differ. The counts are from this comparison; they are not a promise for other games.

**Our own test programs.** Two right cores are not equally fast, above all with a special chip, so a picture must not be compared with the one that has the same number. `test/rows.sh` compares what a program shows one after another, as [docs/snes-lessons.md](../../docs/snes-lessons.md) asks for. In the first 300 pictures, without buttons, 24 of the 32 programs that every core must show are the same as in the former core (count); `c-battle1`, `c-battle2`, `c-sa1b-1`, the four `opttest-*` and one sprite in `c-poly1` are not (issue 144). Later `c-spin2`, `c-run2`, `c-poly2` and `c-field1` differ, too, in a few dots, from pictures 385, 428, 701 and 1040 on. `MUTANTS=1 sh test/rows.sh` finds 16 mistakes that were planted in this core, and does not mind when a chip or the processor is only slower.

**Larger games.** 40 commercial games without an extra chip, which are not in the repository, ran for 600 pictures from power on in both cores, and for 3,200 pictures with buttons pressed. All 40 start and can be played, and states and skipped pictures are right. 15 are the same in everything that is compared. The reasons for the others:

| What | This core | Former core | Seen in |
|---|---|---|---|
| Time that instructions take | as in the tables of the data sheet, and 40 clocks of each line for the refresh of the memory; `test/speed.py` measures 25 of them | no refresh (3% faster); no extra cycle for `(dp),Y` and `abs,Y` with 16-bit registers; `JSL` and `RTL` together one cycle less | many games start 1 to 10% later in this core, and things that move by different clocks are at other places to each other: `Zelda`, `Gradius III`, `Mortal Kombat 1-3`, `Secret of Mana`, `Super Punch-Out!!`, `Donkey Kong Country 3`, `Breath of Fire II`, `The Empire Strikes Back` |
| `ActRaiser` 1 and 2, `Earthworm Jim 2` | like every other game | knows them by their name and treats them in another way. With the name changed, `ActRaiser` no longer starts 20 pictures earlier, and all three have less sound or none | |
| The mode changes at dot 1 of a line | counts for this line, whose first dot is dot 22 | counts from the next line on | the title of `F-Zero` |
| An offset for each column (modes 2 and 4) | the lower three bits of BG3HOFS do not count; column T takes entry T-1 | they count, so a column can take the next entry | our own test program `opttest-v0`; more in issue 144 |
| The 34 tiles of sprites in a line | only tiles that begin between dot -7 and 255 count | one that begins at exactly dot 256 counts, too | our own test programs `c-run2`, `c-field1` |
| Main volume after a reset of the sound chip | stays | the same now; before, it became 127 (issue 67) | `Donkey Kong Country` 2 and 3, 6.5 dB louder there before |
| GAIN, exponential decrease | as in the table of rates | about twice as fast | `Final Fantasy II`, `Mega Man X` |
| High sounds | were rounded by the curve of the description; now straight lines as well, on purpose (see "Heard on a console") | straight lines between two samples | here `Gradius III` was 2.0 dB quieter and is 0.9 now, `Dracula X` 2.1 and 1.0, `Super R-Type` 1.7 and 1.0, `Contra III` 1.7 and 0.6 (600 pictures from power on); where the rest comes from is not known |

Not explained: in `Killer Instinct` the first dot of some lines in 10 pictures, and 1 dB in `X-Men`.

## The 65816 in assembly

Each instruction has its place in a table, and there is a table for each width of the registers, so nothing is looked up. The assembly does what needs only plain memory, and knows how long that may go on: until something happens that must not fall into an instruction, an interrupt or the end of the picture. The instruction in which it comes is done alone (`once()` in `cpu_mips.h`): the assembly does it, and the look at the interrupts, which comes before its last cycle, is taken after it as of that clock. Decimal mode, BRK and other rare things are done by the C version, cycle by cycle. So every clock is the same.

**DMA and HDMA come between two instructions.** On the console they take the bus between two cycles of the processor, so also in the middle of an instruction. No game can count on which cycle that is, but to follow it, both versions had to look for HDMA in every cycle, and in play nearly every game has HDMA in every line. Now both do it when the instruction is over during which it became due. The time it takes is the same, and what it writes comes at most one instruction later: some of the 340 dots of a line.

**A line in which nothing else can happen** is most of them: no interrupt, no DMA, no chip that wants the time, not the first or last of the picture. In such lines (`calm` in `machine.c`) nobody sees at once that a line is drawn, and that HDMA has brought its bytes: only who asks or tells the picture chip something, and who changes what HDMA takes. So that comes then (`pay()`), or behind the last one, for many lines in one go.

**HDMA that is known in advance.** A line of HDMA stops the processor for a time that its tables tell. So `foresee()` follows the tables of all channels at once, up to the end of the picture, and leaves a list: the pause of each line. The assembly takes these pauses by itself, some forty instructions each, and does not leave its registers for the rest of the picture if nothing else comes. For that nobody may change the tables and the bytes before their time. What lies in the ROM is safe. The work RAM from 2000 on is guarded: its map sends each write into these pages through C, which looks whether it is one of the places that are still needed. The same value again changes nothing. If it is a byte that is only on its way to a port, HDMA of the lines until now is done first, and the list stays; only another entry of a table makes a new list. The same with the registers of HDMA: many games write all of them in each picture, while HDMA is at work, with what is there already, and where the table for the next picture begins (`hdma_minds()`). Below 2000 the assembly writes without a map. There the bytes are copied at the clock of their line, four at a time, and the entry of a table is looked at again before the line that it counts for; if it says something else now, the list is thrown away and made anew. `hdma_lanes()` gives the bytes to the picture chip: for each channel it has noted where they are and what the port does with them. A channel can also write to 2133, which says how many lines the picture has: Chrono Trigger does it because the port is a neighbour of the one it wants. That is followed as long as it writes what is there already.

A program that writes to a register whose moment does not matter (multiplication, division, the tables of DMA, 2180 to 2183) does not end the assembly's run either. The simple version has none of these ways, so the comparisons below test them all.

**How it was checked**, on the console's processor in qemu, not on a console:

- `test/cpu_mips.sh`: random instructions, each with new registers and with many addresses where memory ends or registers begin, on two machines side by side. Registers, clock and all registers of the machine are compared after each, all memories after every 32. Also long loops, block moves and WAI with interrupts and HDMA by chance.
- `test/gate.sh`: free games give the same pictures, sounds, memories and state with the fast core, the simple one, and on a computer.
- 40 commercial games without an extra chip, which are not in the repository, ran for 1,500 pictures with buttons pressed: every sound, the memories and a state are the same with both.

This comparison found two mistakes in the C version, both repaired. When a DMA was started just where HDMA begins in a line, and no channel had HDMA, the processor paused for some clocks for nothing. And when a program changed from 239 to 224 lines after line 225, lines below the picture were drawn, over other memory.

**What it costs** is in the table under "Scenes that are played".

**What it costs to leave the assembly.** Not the work, but the way: between two events the program itself needs more than the 16 KiB of the cache, so what an event needs has to come from the memory again, some hundred lines of code. So each of the usual events has one short way, and all that is rare is a function of its own far from it: a multiplication or division whose result nobody asks for too early is over at once, also when a jump, a branch or an index comes before the question (`math_path()`). Games multiply in the same few places again and again, so what was found out about the instructions behind such a place is kept (`new_path()`), with all that it hangs on: the registers, and the program itself if it lies in the RAM. The same way goes a write beside what HDMA needs; a block that is moved; RTI and CLI; an interrupt. And what nobody can notice waits: the clock at which a chip wants to run counts only when the chip can interrupt the program then (`asks()` in `chip.h`).

Three known differences, and no game is known that has one of them. A program can run on over the end of one memory into another without a jump, at 1FFF, 7FFF or FFFF: the assembly reads on in the first one. The stack of a `JSR (a,X)` can lie over the last byte of that instruction: the assembly has read this byte before it writes there. And a program that has gone wild can jump to where no memory answers: the two versions find another first instruction there.

## Scenes that are played

All earlier numbers here come from the first minutes of the games, with buttons pressed at random: titles, menus, demos. The first try on a console showed that this says little about playing. So there are now 46 scenes from the middle of 20 games, which are not in the repository: fights, levels, races, some where a game loads its sounds, and 14 where somebody saw trouble on a console, each with its own buttons. Time for a picture in them, ms, mean of 40 pictures; from the model, not measured on a console, and about 1.4 ms of each number are a copy of the picture that only the measuring program makes. "Before" is the version before the last round of work. One scene is missing here, because there is no saved state of it for the former core:

| | before | now | former core |
|---|--:|--:|--:|
| A Link to the Past, rain | 7.2 | 5.7 | 12.4 |
| Return of the Jedi, the speeder | 10.6 | 7.2 | 15.4 |
| Mortal Kombat 3, a fight | 9.9 | 6.9 | 14.2 |
| Final Fantasy III, a walk and 3 fights | 12.0 | 7.0 | 14.3 |
| Chrono Trigger, 3 scenes | 8.4 | 6.0 | 11.5 |
| Street Fighter II Turbo, a fight | 7.2 | 5.7 | 10.2 |
| Super Metroid, 7 scenes | 13.0 | 6.4 | 12.0 |
| Mega Man X | 7.2 | 5.8 | 9.9 |
| Mega Man X2, 3 scenes | 15.1 | 5.8 | 12.8 |
| Dracula X, 2 scenes | 9.3 | 7.1 | 11.5 |
| Donkey Kong Country 1 and 2, 3 levels | 9.3 | 6.7 | 11.2 |
| Super Mario RPG, 2 fights | 14.6 | 6.3 | 13.6 |
| Super Mario RPG, Bowser's Keep, 2 scenes | 19.4 | 9.7 | 15.9 |
| Killer Instinct, a fight | 11.6 | 7.8 | 13.3 |
| Earthworm Jim 2 | 9.1 | 6.2 | 9.6 |
| Super Mario World | 8.1 | 5.8 | 8.4 |
| F-Zero, 2 scenes of a race | 12.6 | 8.9 | 12.1 |
| Super Mario Kart, a race | 16.6 | 10.4 | 13.2 |
| Star Fox, 5 scenes, with a quicker chip now | 16.4 | 9.2 | 11.8 |
| Yoshi's Island, 3 scenes | 23.7 | 11.4 | 12.8 |
| **mean of the 45 scenes** | **13.1** | **7.4** | **12.4** |
| scenes above the mark of 14 ms | 15 | 0 | 8 |

In all 45 this core is faster than the former one. It is closest between the tall buildings of Star Fox, where it needs 95 % of the time, and in the three scenes of Yoshi's Island, 86 to 92 %. Star Fox took 7.9 with the chip as fast as in the original (see "Super FX"). What the misses of the instruction cache cost depends on where the code lies; without that part 44 of the 45 are faster, 7.3 ms in the mean and 11.0 in the former core. The tables further down are older, where they do not say something else.

**Effects that change something in every line.** No table can speak for scenes that it does not have. On 31 December 2026 the owner saw the map of `Super Mario RPG` slow down on a console, and a search for more of that kind found effects that took longer than in the former core, some of them longer than a picture has (16.7 ms). Ms a picture, from the model, not measured on a console; for the former core only where both could be brought to the same place:

| | before | now | former core |
|---|--:|--:|--:|
| `Contra III`, stage 2, the floor turns, 900 pictures | 22.0 | 7.0 | 15.8 |
| `Chrono Trigger`, the motorcycles of the opening | 22.8 | 10.6 | 14.9 |
| `Chrono Trigger`, a palace comes out of the sea | 21.5 | 13.2 | |
| `Yoshi's Island`, level 1-7, all of it sways | 20.5 | 13.2 | 15.2 |
| `Yoshi's Island`, level 1-7, Yoshi touches a fuzzy, 14 pictures | 26.5 | 14.6 | about 12 |
| `Final Fantasy II`, the end of a fight, in coarse blocks | 23.1 | 9.1 | |
| `Super Mario RPG`, a circle opens on the map | 27.0 | 10.1 | |
| **mean of 89 scenes, with these** | **11.3** | **8.4** | |

There were two reasons. Pieces of the code pushed each other out of the instruction cache, because their places had been made without such scenes (see "The order in memory"). And the painter worked line by line on what is the same in several lines, or nearly the same: the second layer of mode 7, mosaics, and offsets in a layer that sways (see "The fast painter"). The fuzzy has all at once: a mosaic over layers with offsets that sway. The circle also needed HDMA from the memory of the SA-1, which came byte by byte.

The owner watched a card that plays 21 scenes by itself, with a version in between: 19 ran at full speed, and two still left out pictures, 26 of 962 with the motorcycles and 17 of 838 with the fuzzy (counted on the console). The floor of `Contra III` took the console half the time there: half of its pictures were done in 7.4 ms, and in 14.9 with the former core, with all that the player does. The motorcycles multiply some hundred times a picture, each time in the same few places, and the core looked anew each time at the instructions behind it; now it keeps what it found. The fuzzy has other offsets in nearly every column, and the painter made each of these columns as if it were a layer; now what they share is done once, and a mosaic is made of tiles. One picture in twenty took longer than 14.2 ms with the motorcycles and 16.0 with the fuzzy before that, and 10.6 and 15.0 now (from the model).

**Measured on a console**, both cores in turn, each scene from the same place with the same buttons; ms, mean of 600 pictures; in brackets the time that one picture in a hundred goes over:

| | this core | former core |
|---|--:|--:|
| Final Fantasy III, a fight | 4.6 (8.3) | 9.5 (11.7) |
| Mega Man X2, a boss | 5.8 (7.4) | 10.0 (12.1) |
| Super Metroid, while it loads sounds | 5.9 (8.0) | 9.5 (12.1) |
| Super Metroid, the landing | 6.3 (7.2) | 10.3 (12.3) |
| Earthworm Jim 2, a level | 6.8 (9.7) | 9.0 (10.9) |
| Star Fox, a level over a city, its chip as in the original | 6.8 (13.6) | 11.1 (18.2) |
| Star Fox, the training, the same | 6.8 (12.6) | 10.4 (15.8) |
| Mortal Kombat 3, a fight | 7.2 (10.4) | 12.6 (15.5) |
| Super Mario RPG, Bowser's Keep, a jump | 7.4 (10.7) | 12.4 (15.4) |
| Super Mario RPG, Bowser's Keep | 8.2 (10.9) | 12.4 (14.7) |
| Yoshi's Island, first level | 8.4 (10.2) | 9.5 (11.1) |
| F-Zero, a race | 8.7 (10.3) | 10.8 (12.8) |
| Super Mario Kart, a race | 9.6 (11.5) | 11.5 (13.4) |
| Yoshi's Island, a cave, second scene | 10.1 (13.3) | 11.8 (14.0) |
| Yoshi's Island, a cave | 10.6 (13.2) | 12.0 (14.2) |
| **mean** | **7.5** | **10.9** |

So this core is faster in all 15. In 8 of the scenes the console also played 1,800 pictures and compared each one and its sound with what a computer had worked out before: no difference.

**Measured on a console on 31 December 2026**, with the core as it is on the card, so with the quick chip of Star Fox ("Super FX"); ms, mean:

| | this core | former core |
|---|--:|--:|
| 46 commercial games from power on, 20 seconds each | 3.14 | 6.31 |
| Final Fantasy III, a fight | 4.49 | 9.47 |
| Star Fox, the training | 8.18 | 10.42 |
| Star Fox, the first level | 8.87 | 10.43 |
| Star Fox, over the city | 9.35 | 11.10 |
| Star Fox, a boss | 8.38 | 10.20 |
| Super Mario Kart, a race | 9.45 | 11.48 |
| Yoshi's Island, a cave | 10.00 | 11.79 |

- This core is faster in all 46 games, and each of the 55,200 pictures was the same as the one worked out on a computer.
- In three of the 46 the slowest hundredth of the pictures is a little slower: Castlevania: Dracula X 10.7 and not 9.2 ms, Donkey Kong Country 2 9.7 and not 9.1, Star Fox 16.4 and not 15.1.
- At normal speed with sound, in the player: 4 of 2,406 pictures of Star Fox came late in the training (42 of 2,399 with the former core), and 52 in the flight over the city (291).

How the model fits: on the console the 15 scenes of the first table took 0.51 to 1.28 times what the model says for this core, 0.87 in the mean, and 0.46 to 0.95 times for the former one, 0.83 in the mean. The model looks at 40 pictures of a scene and the console at 600, so a busy moment counts for more in the model.

**Played on a console** for 17 minutes, nine games, 58,929 pictures: 75 came late, 30 of them in Yoshi's Island and 24 in Star Fox. In ten more live runs of 40 or 90 seconds with this core it was 2 to 4 of 2,400 or 5,400. The pictures were right as far as an eye can see, and no game slows down while it loads sounds any more.

**One start stayed on the "Loading" page for good**, of Super Mario RPG after a game of Yoshi's Island; after the console had been off, the game started. The cause is not known (issue 164). Since the core came there were about 140 starts on a console, and that was the only one. 100 of them were a test on 31 December 2026 that starts these two games in turn.

## Two instructions that the console does wrong

The first card with this core stopped in three games and drew wrong dots in others, though the very same programs did everything right in qemu. The reason are the instructions `ins` and `ext`: the console's processor at times gives the instruction behind them a wrong value ([docs/hardware.md](../../docs/hardware.md), "Processor", has the rule). The assembly had 5,200 `ins`, and more than 200 of them had an instruction behind them that could be hit. A wrong register gave a dot of a wrong colour in the painter and a wrong address in the 65816, and so the crashes.

How it was found, on a console: a program that runs a game and compares the picture, the sound and the state again and again with what a computer had worked out before; and one that makes up random pieces of code out of the instructions the core uses. Issue 128 has more about both. With the repaired core the first one found no difference in 19 runs with nine games, 38,000 pictures, while the old one went wrong again in the same hour (measured on a console).

**No part of the core has an `ins` now**, and no `ext` with an instruction behind it that could be hit. Two or three other instructions do the work of an `ins`. `check_ins.py` looks for both, also behind jumps, and `build.sh` stops if it finds one. It cannot see the code that the Cx4 makes while a game runs; `test/cx4.c` looks at that. `test/ins.sh` tries `check_ins.py` with known pieces of code. 79 scenes of commercial games, 60 pictures each, also ran on the model of the console's own processor (`tools/qemu-hc15xx`), with its two plugins looking at each instruction, also at the code that the Cx4 and the Super FX make: no place where the fault could show, no code that runs before the instruction cache knows it, and the same pictures, sound and states as on the other model.

## Loops that wait, and the order in memory

**Loops that wait.** Most of the 40 games spend more than a third of the time in a loop of two or three instructions: they wait for the end of the picture, or for an answer of the sound processor or a chip. `learn()` in `cpu_mips.h` reads such a loop once, at one of its questions or at the jump back: up to 8 instructions, the places that it asks, what the answers have to be so that it goes on, and where in the round each instruction begins. It is kept, and the next time only the answers are looked at. When it is certain that they stay as they are for some time, `wait()` goes over all these rounds at once, also over HDMA in each line, whose pause comes between two instructions of the round as it does in the assembly. The places can be memory, a port of the sound processor (which runs ahead and says when it will speak next), one of the chip in the cartridge (which says the same: `silent()`), 4210, and 4212, which says something else in the blank of each line. The last round is always done by the assembly, so the program finds the answer that ends the loop by itself, and at the right clock.

Any other loop runs one round on a copy of the registers with `cpu.h` itself (`round.c`), and counts as waiting only if every register is as before and nothing new was written; WAI with an interrupt that is not allowed goes the same way. When a chip runs ahead of a program that waits for it, `snes_hdma_apart()` first follows the tables of HDMA to the end of the picture: only what they really lead to counts, not where they could lead. And while the controllers are read, a copy to the picture memory still goes in pieces: Super Mario RPG copies at that moment in nearly every picture.

**Shorter ways.** The programs on the console can lie anywhere in memory, so the compiler writes each call and each variable as if it could lie anywhere, too: with an address from a table, and a register for that table which each function works out anew. But the core is one piece. `layout/near.py` changes what the compiler wrote: functions of one file call each other with one instruction, small variables lie beside the table, and what nobody needs any more goes. Not a value changes. The code of `machine.c` and `sound.c` is a tenth shorter with it, that of `painter.c` 3 % (counted).

**The order in memory.** The instruction cache has 16 KiB, and what the core needs for a picture is several times that. How often pieces of code push each other out depends only on where they lie, modulo 8 KiB. A function is not all needed or all not, so `layout/cc.sh` has the compiler write assembly, and `layout/cut.py` cuts it into pieces of 64 bytes or more, each of which ends with a jump that is always taken, so that it can lie anywhere. `build.sh` writes `snes.order`, which puts the pieces where `layout/places.txt` wants them; `player/build.sh` takes that file by itself, and `test/layout-gate.sh` looks whether the finished player has them there. `layout/train.sh` makes `layout/places.txt`: it notes which lines of code some pictures of each game need, counts the misses for each set of the cache, and takes out one piece after the other to ask what each of the 512 places would cost for it. A game that misses more counts more. The pieces of one object have to stay within 120 KiB, so only 12 of them can have the same place, and `build.sh` says how many found no room at theirs. A piece that was changed or is new only costs time. After larger changes it is worth to run it again.

The data cache has the same size. The core puts its tables, the map of the memory and the state of the machine at round addresses, so they always take the same places in it. The small variables did not: each new version had them somewhere else, and by chance on the same places. That cost up to 1.2 ms in a heavy scene, and one version was slower than the one before without a reason in the code. Now `order.py` puts them all together where the others are not (from the model: 39 instead of 44 of 1,000 pictures above 16.7 ms).

`places.txt` was made first from many games: two pictures at two places (from picture 1300 and from picture 2400 on) of 27 free games and of 40 commercial ones, which are not in the repository. Then it was made several times more, each time beginning with the places before, from the scenes that are played and the moments in which a game loads its sounds or was slow; the last time from 109 and 33 of them, four pictures each. The core needs 8.01 ms a picture in 89 of these scenes with it; with a cache of the same size that could keep any line anywhere it would be 7.85 (from the model, 120 pictures each; 1.4 ms of both are a copy of the picture that only the tool makes). How much a moment loses that it was not made from: `Contra III` needed 20 ms a picture while it loads its sounds with the echo on, and 9 since it is among them; the motorcycles in `Chrono Trigger` 23 ms, and 14 since then, with the same code. It holds only names and numbers. What places bring to a game that they were not made from, in misses of the instruction cache a picture, from the model; counted for issue 120, with an earlier core:

| | without places | in order |
|---|--:|--:|
| the 67 games it was made from | 24,900 | 8,000 |
| 20 games that a trial with the other 47 had not seen | 27,000 | 10,500 |

**The whole core beside the former one.** Both cores in the same 46 commercial games, all that we have, with and without extra chips, from power-on, 2,400 pictures each with buttons pressed, 110,400 in all; the scene is not always the same in both. The model of `docs/hardware.md`, not measured on a console; on the card tried on 2026-12-30 a scene needed 0.97 to 0.98 of the model's time on the average of 14 scenes, for both cores, single ones 0.77 to 1.22:

| | tried 2026-12-30 | now | former core |
|---|--:|--:|--:|
| ms a picture, mean | 6.0 | 3.2 | 6.9 |
| 99 of 100 pictures are done in, ms | 33.8 | 9.0 | 14.7 |
| the slowest picture, ms | 107 | 128 | 37 |
| pictures above 16.7 ms, of 1,000 | 63 | 0.19 | 2.5 |
| half seconds that need more than half a second, of 3,680 | 183 | 0 | 0 |

A picture has 16.7 ms, and the player needs some of them. The mark of issue 37 is 14 ms: 94 of the 110,400 pictures are above it now, 68 of them in Star Fox with its quick chip (13 with the chip as in the original); 1,896 in the former core. No game needs more time on average than in the former core. That does not say it of each scene: some effects were slower than there, and too slow, until 31 December 2026: see "Effects that change something in every line" above. The slowest picture is a single one before the title of `Yoshi's Island`, where the Super FX runs what the fast version leaves to the simple one.

The same games once more with 9,000 pictures each, 414,000 in all, had only two stretches in which more than a few pictures in a row took too long: `Contra III` while it loads its sounds with the echo on (20 ms), and `Secret of Mana` for two seconds (14 ms). Both came from places, and `places.txt` knows them now: 9 ms in both.

**How it was checked**, on the console's processor in qemu, not on a console:

- `test/programs.sh`: small random programs for the whole core. They wait in all these loops, with and without interrupts, also in loops that allow interrupts only for a moment, multiply, divide, move blocks, change the registers that say when something happens, and have HDMA in every line, also with tables in the work RAM into which they write. After each piece they note the registers and the place of the beam, so one clock too many is seen. The programs from 5001 on wait for the picture's end, those from 7001 on do that in long loops that ask 4212. The programs from 9001 on have everything at once, also what games do not do: tables of HDMA anywhere, also in the work RAM and at the end of a memory, copies to and from odd places, ports that nobody uses, copies while the controllers are read, interlace, 50 Hz. Those from 41001 on write into the tables of HDMA while it is at work there. Ten are always the same, for what chance hardly ever brings: above all an interrupt, DMA or HDMA that takes the result of a division in the middle of it, a question that comes one cycle too early, and a loop that lies where another one was. 1,000 programs, and 600 with the chip of `test/chip.c`, 100 pictures each: every picture, the sound, the memories and a state are the same with the fast core and the simple one. `test/mutants.sh prg-` puts 176 mistakes into the shortcuts, one at a time. 138 of them were found, 38 were not in 200 programs; six of these in the next 600. They show seldom, so these places are tested less well than the others.
- `test/gate.sh`, `test/cpu_mips.sh` and `test/both.sh`, as above and below.
- 40 commercial games, which are not in the repository, and 28 free ones ran for 1,500 pictures with buttons pressed on a computer, where the simple version before this work, the simple one now and the fast painter and sound gave the same. The fast core with the assembly, in the order of `places.txt`, ran the 40 for 100 pictures in qemu: the same. After issue 120 and after issue 140 all of this was done again.

They found a mistake that both versions had from the start: when a program changed between 224 and 239 lines at the wrong moment in each picture, the picture never ended, and the player would have stopped. Now it ends with the last line at the latest.

## The fast painter

`ppu.c` works out each dot for itself. `painter.c` only notes that a line is due and what changes between the lines, and draws the picture in one go when it is over, or before a program changes the picture memory or the sprites under lines that can be seen. It cuts the picture into blocks of up to 8 lines and draws them tile by tile, with colours that are finished already. That goes in two steps: first all blocks are planned, which gives a list of pieces for each, then the lists are drawn. So the code of each step comes into the instruction cache once for a picture and not once for a block.

Many games change the scrolling, a window, the rotation of mode 7 or the colour behind everything in each line. These have a value for each line, so the lines still are one block. A register that nothing asks for at the moment does not end a block either: many tables of HDMA go on writing to registers of layers that are off. With an offset for each column (modes 2 and 4) the columns are drawn by tiles, too, also where the layer moves a few dots to and fro from line to line, and with 512 dots (mode 5) each screen gets its half of the dots as tiles of their own. Mode 7 can have a second layer, which is the same dots once more with a priority: the first layer shows it, and only where a sprite may lie between the two its dots are drawn once more. Of a mosaic only the first dot of each of its blocks is seen; so a layer with one gets new tiles that look like that, made for the columns of the screen, and it does not matter where the layer lies in each line. What else is seldom (mode 6, a mosaic of 256 colours or of 512 dots) goes line by line. Where a line has more sprites than the console can show, only the sprites are worked out line by line. The head of the file says more.

These things keep it from doing what is not needed:

- **What is as it was is not drawn again.** Each block notes which parts of the picture memory it read (512 bytes of tiles, 64 bytes of a map), which colours it used and how many lines it had. In the next picture it stays if nothing of that changed, no sprite came or went there, and the registers that count are the same at its first line and change in the same way until its last. What the layers of the block do not use may change, like a window for a layer that is off, or a colour that only other tiles have. If only sprites moved, only the columns with them are drawn, in mode 7 as well. For that the sprites of up to three parts of a picture are kept, because a game with two halves of the screen has others in each. Lines with 512 dots stay, too, and one with 256 dots is made wider only once. In 30 scenes from the middle of 19 games a quarter of the lines stays, in a quiet fight three quarters. A picture in which all moves gains nothing and pays about 0.04 ms.
- **What was read from a map stays.** For each row of tiles of a layer the painter keeps where its tiles lie, which of them are empty and which have no hole. A layer that only moves uses them again; what comes into view is added, and a row is read anew when something changed in its part of the map or in its tiles.
- **What is behind something is not drawn.** The layers are looked at from front to back before the first dot is drawn. A tile behind full tiles is left out, and so is a layer behind a full layer. The second screen is only drawn in the columns where the colour math uses it. Edges that a window makes black, as many games have them, are not drawn at all, only filled.
- **Two screens are only mixed where they have to be.** Both are drawn into buffers then, and the sum goes into the picture. Where only the colour behind everything takes part in the math, the second screen is drawn first, with that colour already in its own colours, and the main screen over it. Columns in which nothing is mixed are only copied. While a picture is darker than full brightness, each two dots cost three times as much as else; so two that are like the two before them are not worked out again.
- **What is needed for each block stays in the data cache.** All of that is one structure at a round address. What is needed again and again lies where the lines that are being drawn do not push it out.

**How it was checked**

- `test/painter.sh`: random memory, registers and sprites, and changes between the lines, in both painters: every dot, the size of the picture and the two flags of the sprites. Four of five pictures are nearly the one before, with a few small changes, because of what is not drawn again; in many of them only sprites move. On a computer, and on the console's processor in qemu with the loops in assembly. Before them come a few pictures made for what chance seldom shows, like one sprite too many on a line. Some of the programs do what the heaviest scenes of games do: several ports get values in every line or every few lines, mostly the same ones again, while the layers move and their maps are written at the edges. `test/mutants.sh pnt-` puts 375 mistakes into it, one at a time; all are found. Some mistakes show only once in 6,000 pictures, so after a larger change it is worth to try many, with other seeds: `test/painter.sh 300 41`.
- `test/gate.sh`, as above.
- 40 commercial games without an extra chip, which are not in the repository, ran for 1,500 pictures with buttons pressed on a computer: every picture, sound, the memories and a state are the same with both painters. For 100 pictures also in qemu, with the 65816 in assembly.

**What it costs**, from the model in `docs/hardware.md`, not measured on a console. `test/cost.py --frames 8 --at 300` with 27 free games, and `--at 1300` with buttons pressed for the 40 others; all three parts as they are now; ms, mean of a picture:

| | simple | fast | simple, 40 games | fast, 40 games |
|---|--:|--:|--:|--:|
| picture | 107.5 | 4.1 | 90.4 | 3.7 |
| processor, time, DMA, HDMA and registers | 8.9 | 1.1 | 14.5 | 2.1 |
| sound (see below) | 7.0 | 1.0 | 12.7 | 2.1 |

These numbers are older than the things above. In 26 scenes from the middle of games, 20 pictures each, the painter needed 4.4 ms a picture before them, and 2.3 when it left out what is as it was and what is behind something and had its data at round addresses. Since it plans the whole picture first, keeps the rows of the maps, gives lines values of their own in more cases and mixes less, the whole core needs 9.8 ms a picture in 46 scenes, 40 pictures each, and 10.3 before that (all of this without the misses of the instruction cache that come from the order in memory). Most of it was won where HDMA writes several registers in every line: 16.9 ms before, 9.2 now, in the heaviest scene of that kind. Where three layers shine through each other it is little, 0.8 of 23 ms: there the dots themselves are the work. A plain picture needs 1 to 3 ms, one that mixes two screens up to 5. The slowest free one is `smalltext` (512 dots and interlace in every line): 15.5 ms a picture for the whole core, 25 before 512 dots were drawn by tiles.

## The fast sound

`apu.c` does one cycle after the other, and stops in the middle of an instruction each time the 65816 looks at a port. `sound.c` does as much as it can in one go, mostly once a picture. The head of the file says more.

- **The SPC700** runs ahead of the 65816 in whole instructions, up to the end of the picture, until it wants to know what the 65816 has written to a port. What it writes itself carries the cycle in which the 65816 may see it, and what the 65816 writes the one from which on the SPC700 can read it: so a write does not wake anybody. A loop that only waits is skipped. While a port surely stays the same, the 65816 gets its answer at once.
- **While sounds are loaded** the two answer each other more than a thousand times in a picture. Then not the work counts, but how much code a turn needs, because the 65816 pushes it out of the cache in between. So what the 65816 asks and tells the SPC700 is in assembly beside it, and a turn of both hardly needs any C. For each byte it has to say in which cycle of the SPC700 it was written; for that it multiplies, because a division takes this processor some thirty cycles.
- **The sound chip** comes behind, mostly when the picture is over, and does up to 128 samples at once, one voice after the other. What the SPC700 writes to its registers waits until the chip is there, with the cycle from which on it counts: there is a list for each voice, one for the notes that begin and end, and one for the rest, so that a new note of one voice does not stop the others. When the SPC700 writes over a sample that was not played yet, the old byte is noted with its cycle. Only when it changes where the echo lies, or reads or writes a place that the echo gets to in this time, the chip has to come at once; a program that clears the whole buffer is mostly somewhere else. What a voice may still read is marked, block by block up to the end of its sample and not further. So a game that keeps the memory of the echo right behind its samples does not lose the 128 samples at once; and where the echo does write into a sample, the chip stops only right before the voice needs that block.
- **Asking the chip.** Most programs ask whether a voice has ended, or how loud it is, some of them in a loop. The chip need not come for that: where the voices will be by then, and their envelopes, is soon worked out without a sample, from the place where the chip still is and from what waits in the lists. The answer also says how long it stays the same, so that a loop gets it at once. The chip comes only when a note begins or ends in between, or when one voice shakes another. What a voice gave last (OUTX) does need its samples: then the chip does the whole ones, and in the one that has begun the voice goes on only to see it.
- **Timers** are counted when one of them is due.
- **In assembly** are the SPC700 and its ports (`spc_mips.S`: small, because each line of code has to come into the cache again in each picture; what is rare in it goes through `spc.h`), the loop that adds a voice to the sum, both sides at once, and echo and volume. An echo that nothing goes into and that is empty costs next to nothing: many games leave it on and never use it. Most of the time no voice can make the sum turn over; where one could, another loop looks at each sample. The echo filter keeps the sums for the next samples in registers, so it needs none of the old ones.
- What these loops work with is one block of 5 KiB at a round address, so that nothing in it takes the place of something else there in the data cache.

**How it was checked**

- `test/both.sh`: programs, samples and settings of the chip made up at random, and a 65816 that reads and writes the ports at any time: what it reads, every sample, all memory and registers. On a computer and on the console's processor in qemu. More than 700,000 such programs gave the same with the version of issue 97, more than 150,000 with the one of issue 120, more than 300,000 with the one before the straight lines between samples, and 88,000 with the one of now. Before that, the long runs had found two mistakes that only one program in 15,000 and one in 200,000 showed; the test now makes such cases more often. It also looks whether everything the sound chip reads was marked before, so that a write there would have been noticed: that found a third mistake, which no sound had shown.
- `test/mutants.sh snd-`: 224 planted mistakes, 46 of them in the assembly, are all found.
- `test/gate.sh`, as above.
- 40 commercial games without an extra chip, which are not in the repository, as above: 1,500 pictures on a computer, 100 in qemu with all fast parts: the same.

**What it costs** is in the table above, but from before the last changes. In 26 scenes of play of 16 games the sound needed 2.4 ms a picture then and 1.2 now (0.5 to 2.1): 340,000 instructions instead of 680,000, and 2,100 misses of the instruction cache instead of 5,300. A quarter of it is the SPC700, about 29 instructions for each of its own, and nearly a half the voices.

Two games were far slower than that for a moment, because their programs fill the memory of the echo while it is on, and each byte woke the sound chip. Ten pictures of `Killer Instinct` needed 38 ms each for that reason, and now 5.5; eight of `Final Fantasy Mystic Quest` 12, and now 5 (all from the model). Of 46 games, 2,400 pictures each from power on, no other one did this.

**Heard on a console** in ten games: no clicks, voices and music right, but duller than the former core, because of the curve that this core had at that time. In games that are too slow the sound has holes.

**Between two samples this core draws a straight line, on purpose unlike the original chip.** A voice rarely plays its samples as fast as they were recorded, so most of what is heard lies between two of them. The chip of the console mixes four samples there by a curve that takes away high tones, and up to December 2026 this core did the same, number by number as in the description. The former core draws straight lines. In six scenes most tones from 2 to 11 kHz were 0.5 to 8 dB weaker with the curve (worked out on a computer). On 31 December 2026 four versions of the sound were compared by ear on a console, switching between them for 90 seconds in each of `Super Metroid`, `Donkey Kong Country 2` and `Chrono Trigger`. In all three the one with the straight lines won. It was heard together with a better change from 32 kHz to the rate of the console, which is the player's work and not in this folder. So it is a choice by ear, not a mistake: whoever wants the sound of the original finds the curve in `dsp.c` before this change. A line also needs two products and not four, never leaves the 15 bits of the samples and needs no table of 2 KiB: the sound takes about 0.1 ms less a picture (from the model). The rest of the chip is as described.

## Special chips

A chip in the cartridge is one file in `chips/`, connected only through `chip.h`, which says what it has to keep to. In short:

- **On the bus:** for every 8 KiB the chip says whether there is plain memory (`place()`), or whether it wants to be asked for each byte (`read()`, `write()`). Processor, DMA and HDMA all go the same way. What the processor finds at an address can change at any time, also under the running program.
- **Time:** the chip is behind most of the time, and catches up when somebody looks at it, at the end of a picture, and at one clock that it can name in advance (`snes_chip_at()`). How often it is asked must make no difference. So the 65816 in assembly keeps running in long stretches, and the chip runs in long stretches, too. When a program only waits for the chip, the chip says for how long it will answer the same (`silent()`), and those rounds are left out. A chip that does nothing at the moment can take what is written to it at once, without a stop of the machine (`at_rest()`).
- **Taking the program away:** a chip that does this many times in a picture has up to four ready maps (`snes_map_view()`); a change is then only another pointer.
- **Interrupts:** a line that the chip holds (`sn.chip_irq`), and vectors of its own. A chip can say that its next moment brings no interrupt (`asks()`): then the program is not stopped for it.
- **DMA:** a chip can give other bytes for a copy than those in the memory (`dma()`). One that never does so where `place()` gave memory says that (`as_placed`), and copies from the ROM go as without a chip. One whose bytes stay as they are until the clock goes on says that, too (`whole`), and HDMA takes the bytes for a line from it in one piece. `Super Mario RPG` has the edge of its black circle in the memory of the SA-1.
- **At rest:** while a chip waits for the program, it can say that its memory stays as it is until somebody writes (`still()`). Then a block that the program moves from there goes at once, and so do copies while the controllers are read. And it can take what the program writes to its registers without a clock (`at_rest()`), if it makes no difference when that comes.
- **States and saves:** one struct in `sn.chip`, memory with a battery in `sn.sram`, a clock with a battery behind it in the save file.

A game without a chip pays for this only where the core is slow already. A second 65816 can use the assembly with a block of registers and a map of its own: `cpu_raw.h`.

`test/chip.c` is a chip that no cartridge ever had. `test/chips.c` checks with it what `chip.h` promises, against known answers. `CHIP=1 test/programs.sh` runs random programs that use it in all ways, in the fast core and the simple one: with it, two mistakes were found in the shortcuts of the fast processor, both rare moments at which something of the chip fell next to HDMA or to the sound processor.

### SA-1 (Super Mario RPG)

The SA-1 is a second 65816 in the cartridge, up to four times as fast as the one of the console, with 2 KiB of memory of its own, arithmetic, a timer, a reader of bits and two ways to turn pictures into tiles while they are copied. About 35 games have it. `chips/sa1.c` runs it with the same C version of the processor as the console's, `chips/sa1_mips.h` with the same assembly. The head of `sa1.c` says what the descriptions leave open.

- **Time.** What the chip does can be seen by the console only every 512 clocks, about three times in a line, and for a while after the console has written to it every 64 clocks. Super Mario RPG needs that: it gives the chip a command and looks 18 cycles later whether it is done. With 512 clocks it mostly still found the answer to the command before, and the room behind a battle came back as a heap of wrong tiles. The chip's interrupt for the console comes only every 2048 clocks, a line and a half, or when the console writes to the chip. So it does not matter who asks how often, and both can run in long stretches.
- **Waiting.** In most games one of the two waits for the other. When the console waits, the chip runs ahead until something changes that the console looks at; it does not even leave the assembly in between. When the chip waits, its rounds are counted, not done, and only when somebody asks how far it is: until the console writes to the one place that the chip looks at, or to a register, the console uses the memory as if there were no chip.

**What it costs**, the first 3,000 pictures of Super Mario RPG from power on, without buttons; from the model, not measured on a console, with about 1.4 ms of the test program itself; ms a picture:

| | mean | median | above 16.7 |
|---|--:|--:|--:|
| this core | 8.3 | 7.6 | 4% of the pictures |
| this core before the chip's part was made shorter | 9.9 | 9.0 | 13% |
| former core | 11.8 | 12.3 | 7% |

The slow pictures are one long scene of the story, 11 to 22 ms here and up to 24 in the former core: the console does HDMA in every line there and asks the chip in between. The model is too kind to this core, though: on a console the first 1,800 pictures took 10.0 ms here, before issue 151, and 8.2 in the former core (issue 128).

**How it was checked**, on a computer and on the console's processor in qemu, not on a console:

- `test/sa1.c`: 2,541 checks. 1,806 of them ask whether running ahead gives the same as not running ahead; the others are what the descriptions say, among them the speeds that they name, 10.74 MHz in the ROM and 5.37 in the battery memory, with 7% to spare.
- `test/sa1.sh`: random programs for both processors at once, which wait for each other, send interrupts, copy, calculate, move ROM and memory around, and ask the chip and the sound processor in turn: 600 of them, 100 pictures each, with a state that is loaded in the middle, and 20 more from another one, are the same in the fast core and the simple one. In one of five the chip hardly does anything but change four bytes, which HDMA and DMA take as colours, because these have to come in the same pieces in both. They found three mistakes, and a second look at such copies two more. Reading the chip against the descriptions two more times found nine others, among them an interrupt that came one instruction too early, with which a game could have waited for ever; the tests reach all of them now. None of this found the steps that were too long, as both versions had them: a fight in Super Mario RPG did.
- `test/sa1_mutants.sh`: 254 of 262 planted mistakes are found. The other 8 are in what only the fast core does (`fast-chip-wait-for-one-byte`, `fast-window-only-below` and the like); 60 to 300 random programs each did not show them.
- Our own programs for the SA-1 (issue 126) beside the former core, 300 pictures with `test/rows.sh` and 1,000 before that: `c-sa1-1` and the four `sa1lock` show the same row of pictures. In `sa1idle` the colours go on changing, as they should. In `c-sa1b-1` some dots of sprites differ where a line has about 34 tiles of sprites or more; the same scene without the chip, `c-battle1`, differs there, too, so that is not the chip.
- Super Mario RPG, which is not in the repository: 3,000 pictures from power on, 2,500 with buttons pressed and 900 from each of three states in and after fights are the same with the fast core and the simple one, with the sound, the memories and a state.

**Beside the former core**, without buttons: the first 850 pictures are the same, up to 5 later here. Then a scene of the story, in which butterflies fly up, is over after 65 pictures less, and from there on the same pictures come at another moment. In this scene the work of the chip fits just into one picture: with 4% less speed the scene is as long as in the former core. Nobody knows on which side a console is, but its ROM is rather slower than here, see below.

The Speed Test is a free program that measures the chip, and there are photos of it with a real cartridge. MHz, while the console works in its own memory (photos: measured on a console; the rest on a computer):

| The chip's program | here | photo |
|---|--:|--:|
| in the ROM | 10.07 | 10.07 |
| in the battery memory | 5.37 | 5.37 |
| in the internal memory | 10.07 | 10.74 |
| in the ROM, nothing but `JMP` | 10.07 | 7.67 |

The former core gives 10.38 for the first two.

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

**Beside the former core**, from power on, without buttons, 5,000 pictures. Apart from the row about the wire frames, the pictures come up to 24 later in this core, for the reason in the first row of the table under "Larger games".

| Game | What | This core | Former core |
|---|---|---|---|
| X3 | 3,649 pictures | the same | |
| X3 | 1,351 pictures, nearly all with the beams of light | the right edge of a window is its last dot, as described | one dot further, in each line of a beam |
| X2 | 3,336 of the first 3,338 pictures | the same; the other two are the first picture of a scene | |
| X2 | the wire frames, from picture 3338 on | turn as slowly as the chip draws | turn faster: a command of the chip takes no time there. Everything after them comes at another moment |

Neither game has battery memory. The former core reports 4 KiB for them all the same, the new one none.

### Super FX (Star Fox, Yoshi's Island)

The Super FX is a processor of its own that also draws dots. Its programs are in the cartridge, so `chips/fx.c` runs them; no command is rebuilt by hand, and nothing of a game is in the file. The head of the file names what it was written from, and says what the descriptions leave open. Nearly all that they describe is there: both speeds, the cache of 512 bytes, the byte that the chip asks the ROM for in advance, the bytes that are still on their way to the RAM while it goes on, and the memories that come and go between the two processors.

**Time.** A job of the chip takes as long as in the descriptions, while the 65816 goes on beside it. To the core this is work in one piece: the chip runs ahead of the 65816, for about 64 lines (at most 112, in a program that hardly ever jumps), and then waits until the machine has come to the same clock. In between nobody can see what it did: the 65816 has neither memory while the chip runs, and only asks whether it is done. If the 65816 takes a memory away in the middle of the work, which Star Fox does in every picture, the chip begins as much later again as it was ahead.

**Star Fox is quicker than on a Super NES, and on purpose.** Its chip works eight times as fast as the real one. In the former core a job of the chip takes no time, and that is the pace the game has had here. Beside it the original's speed felt slow on a console, so the owner of this project decided for the pace of the former core. So `begin()` in `chips/fx.c` looks at the name in the cartridge (Star Fox, and Starwing, as it is called in Europe); there is nothing to choose. All other games have the chip as it is described, Star Fox 2 and Yoshi's Island, too; only an early version of Star Fox 2 (June 1995) says `STAR FOX` in its header like the first game, and nobody tried it. A quicker chip does not make the game run faster by itself: it shows more new pictures in a second, and with them everything in it moves on faster. The game's own count of new pictures, in 300 pictures of the console:

| | chip as in the original | eight times as fast | former core |
|---|--:|--:|--:|
| training | 68 | 100 | 99 |
| first level | 61 | 100 | 99 |
| between its tall buildings | 52 | 96 | 100 |
| the end of the first level | 56 | 99 | 100 |
| ships in space | 69 | 98 | not tried |
| ms a picture, mean | 7.0 | 8.6 | 10.8 |
| 95 of 100 pictures are done in, ms | 11.6 | 14.4 | 15.2 |
| pictures above 14 ms | 2 of 600 | 38 of 600 | 38 of 160 |

Eight times is enough: with 16 and 32 times the game shows no more new pictures. With twice it shows 77 to 96 in 300, with four times 92 to 100. The milliseconds are from the model, not measured on a console, for 120 pictures in each place, in the former core 40 and not the ships in space. The 1.4 ms for a copy of the picture that only the tool makes, which the other tables here have in them, are taken off. The five scenes of the first table have the loading of a level (5.8) in place of the ships in space. With the quick chip the work comes in lumps: of three pictures one has most of it, because the game gives the chip its longest job right after the beginning of a picture, and loses a whole one if that is not done before the next. Between the tall buildings 25 of 120 pictures take longer than 14 ms, and one right after a state was loaded 25, because all code is made anew then. From power on, with buttons pressed, 72 of 2,400 pictures take longer than 14 ms and 9 longer than 16.7, the slowest 18; in the former core 352, 89 and 27. Most of them are where the ships take off through the gates, every third picture. Before the map between the levels the chip unpacks for five pictures, and now does it in one, in 17 ms. What a console measured is under "Scenes that are played".

**The fast version** makes code of the console's processor out of the programs of the chip, while they run. `chips/fx_mips.h` does that, and says how; `chips/fx_mips.S` has what this code needs again and again: a line for the cache of the chip, memory, dots. Code is made for a place when somebody comes there for the first time, and stays: up to 240 KiB, then all of it is thrown away and made anew. The registers of the chip stay in registers of the console, flags are worked out only when somebody asks for them, and clocks are added in one sum for several instructions. Two loops of two and four instructions are known, because games run them ten thousand times in a picture: the one that clears memory, and the one that fills a surface with dots; many rounds of them are done at once. It takes 0.3 MiB of memory, and with such a cartridge up to 1 MiB more; if that is not there, the simple version does everything. Nothing of this is in a state. What is rare is left to the simple version, which stays the judge.

The 65816 has less to do with the chip, too: it writes the registers of a chip that rests without stopping for it (`at_rest()` in `chip.h`), and Yoshi's Island does that more than a hundred times in a picture.

What it costs, from the model, not measured on a console; ms a picture, mean of 40 pictures in places of real play, with buttons pressed. "All" is the whole core, with what the place of the code in memory costs and with the 1.4 ms of the first table. Counted before the straight lines of the sound, which took off 0.1 ms:

| | the chip | all |
|---|--:|--:|
| Star Fox, its chip as in the original: flight in the first level | 2.2 | 8.3 |
| between its tall buildings | 2.7 | 8.8 |
| the end of the first level | 2.4 | 8.3 |
| ships in space | 2.6 | 9.2 |
| Yoshi's Island, first level | 2.1 | 10.4 |
| its cave, two places | 2.3, 2.4 | 11.1, 12.5 |
| levels 2-1 and 5-1, a fort | 1.2 to 1.5 | 8.9 to 9.7 |
| level 1-7 | 2.2 | 12.3 |
| level 4-1 and one in a jungle | 2.1, 1.9 | 10.3, 10.6 |
| choice of the level, story | 0.6 to 0.7 | 5.0 to 7.0 |

So all of these places are below 14 ms in the mean now, Star Fox with the quick chip as well (above). Single pictures of Star Fox take more, up to 25. In both games the chip is the smaller part of the time.

New code costs time once. The model counts the work of making it, about 2 ms in the first picture of a new place and less soon after, but not the calls to the system that tell the instruction cache of it: 700 to 1,000 in such a first picture, about 5 in one after that. Nobody has measured them on a console.

**How it was checked**, on a computer and on the console's processor in qemu, not on a console:

- `test/fx.sh`: random programs for the chip in the simple and the fast version, in pieces of any length, with ports read and written, states loaded and memories taken away in between: all registers, flags, memories and clocks are the same. An eighth more of the programs run with the quick chip of Star Fox. A part of it runs with little room for the made code and with short slices, so that this code is thrown away again and again. The last runs had 24,000 programs on the console's processor, half of them in that way, and 3,000 on a computer. The same test asks both versions 394 questions, with answers that were worked out by hand from the descriptions: how long instructions take at both speeds, what the ports say, where the memories lie, the moment of an interrupt. Then there are 36 small programs without an end, 34 of them cut into pieces of every length between two and three lines, for what happens only at one certain cycle, and states in which one byte is wrong. And no instruction may be made that the console lacks, or run before the instruction cache was told of it.
- The 58 programs for this chip in [PeterLemon/SNES](https://github.com/PeterLemon/SNES), in the simple version on a computer and in the fast one on the console's processor. 54 draw the picture that comes with them, as they are; for the other four `test/fx.py` says what it changes, and why.
- `test/rows.sh`: the eight of our own programs for the chip that every core must show. The chip draws the same as in the former core in all of them, also in 1,000 pictures; in `c-poly1`, `c-poly2` and `c-spin2` nine pictures differ, only in dots of sprites (issue 144).
- `test/fx_mutants.sh`: 274 planted mistakes are found but for one, `fxf-merge-zero`, which 300 programs did not show. The 14 for the quick chip and for a branch to LOOP were tried last, the other 260 before these were written.
- Both games, which are not in the repository, with buttons pressed: 28,900 pictures from power on, in four runs, with the fast core on the console's processor and with the simple one on a computer. Every picture, the sound, the memories and a state are the same. That was with the chip of Star Fox as in the original; with the quick one the two versions did the same in 3,600 pictures of Star Fox from power on and in 1,200 from six saved scenes, both on the console's processor.
- Beside an earlier version, whose clock could be some cycles off when it called the chip: in Star Fox a state that is saved while the chip works can differ in how far the chip has run ahead (75 of 10,680 pictures from power on). No picture and no sound differs, and after one or two pictures the state is the same again. Each version loads the states of the other.

**Beside the former core**, from power on: in Yoshi's Island 14 of 300 pictures differ, because scenes begin at other moments: in the former core a job of the chip takes no time. In Star Fox no picture differs, in 900 (`test/gate.sh`, which looks for each picture among the 14 before and after it); with the chip as in the original 105 of the first 300 did, and 705 of 900. The sound is as loud as there, too, within 0.2 dB; it was 5.3 dB quieter, because the music began later. After 300 pictures 439 bytes of the picture memory differ in Star Fox, and in both games some of the memory that the chip works in. The battery memory is as big as there.

**Not done:** while the chip works, 3030 gives its flags as 0, but for the one that says that it works; the console shows them as they are at that moment, and the one that says that the ROM is being read. The later chip (GSU2) can have more memory for the 65816 alone; no game is known that uses it. How fast the chip is beside a console is not measured; the descriptions are vague about code outside of its cache.

### DSP-1

The DSP-1 (`dsp1.c`, issue 129) multiplies, turns points and works out the road of mode 7 for Super Mario Kart, Pilotwings and about 15 more games. The player needs only the game: the commands are rebuilt from descriptions and from the answers of the former core. Of these games only Super Mario Kart was tried, on a computer. Sources, tests and differences: [chips/dsp1.md](chips/dsp1.md).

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
- `test/rare_mutants.sh`: 145 small mistakes in the four chips; the checks find each of them.

**What it costs**, from the model in `docs/hardware.md`, not measured on a console, with made-up tiles: for each KiB 0.35 to 0.45 ms with the S-DD1 and 0.5 to 0.75 ms with the SPC7110; data that hardly packs take up to twice as long. A DMA moves 6.0 KiB at most in a normal pause between two pictures at 60 Hz, so that is 2 to 4.5 ms a picture, 7 at worst. At 50 Hz, or while a game loads with a dark screen, more can be moved. If a game has the SPC7110 leave out many bytes at the beginning, they are unpacked at once when it starts: 30 to 70 ms for 64 KiB. No game is known to do that.

## States and battery saves

- A state is a short head and a copy of the block in `snes.h`: 264,060 bytes, the battery memory, and what a chip needs. States of the former core cannot be loaded, and the other way round. The head has a number for that, `STATE_VERSION`, and `build.sh` writes 1000 more than it as `abi` for the player, which checks it, too; the former core has 3. In the menu such a slot is empty, and the file stays until somebody saves there. The name in the header of all saves is `snes9x2005` for both cores (`save_core` in `lib/src/frog_sys.c`), so battery saves go from one to the other and back.
- What would lead outside of a table is looked for before anything is loaded. A state that is refused changes nothing.
- After loading, the first picture with interlace shows the new half in both rows. The older half is not in the state.
- A battery save is the plain memory of the cartridge, as big as the former core makes it. `test/gate.sh` sends one through the former core, this one and the former one again.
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
- Between two samples a voice draws a straight line, not the curve of the chip. That is on purpose: see "Heard on a console".
- With which of its samples a voice begins is not in the description. Here it is the second one.
- All rates of the envelopes are counted from one counter, and all begin at the same moment. The description leaves that open.
- The test register of the SPC700 (F0) does nothing.
- What happens when both processors use the same port in the same cycle is not done.

- A byte is read or written at the end of its cycle. The descriptions do not say where in the cycle.
- The automatic reading of the controllers always begins at dot 74.5. On the console it moves with every picture.
- The two dots 153 at which the console misses an interrupt are not done.
- Picture memory is closed while a line is drawn, as described. The memory of the sprites and of the colours is not closed: the descriptions are vague there.
- A program that goes on where no memory is reads what was last on the bus. The fast core does not know that byte when it comes there from plain memory. A random program found it by running wild; no game is known that does it.
- Of the extra chips there are the Super FX, the SA-1, the DSP-1, the Cx4, and OBC1, S-RTC, S-DD1 and SPC7110, none of those four tried with a game (see above). A game with another one is refused, so the menu says "Could not load this game" instead of a black screen: DSP-2 (Dungeon Master), DSP-3 (SD Gundam GX) and DSP-4 (Top Gear 3000) are known by their names, because their header is the one of the DSP-1; ST010, ST011 and ST018 by their headers.
- The core counts nothing for the log or the benchmark: it has no `frogcore_frame`, `frogcore_session` and `frogcore_stats`. So the log has no `R` line.
