# A new Super NES core (issue 37)

Written only from descriptions of the hardware and from tests, under the MIT licence. **Nothing here goes on the card yet.** The present core is `cores/snes9x2005/`. Whoever works here does not open it; the rules are in issue 37.

This is step 2, the simple version in plain C. It is meant to be right and easy to read, not fast. Later it is what the assembly is checked against.

| File | What it is |
|---|---|
| `snes.h` | the whole state in one block without pointers: a save state is a copy of it |
| `cpu.h` | the 65816, one bus access after the other |
| `machine.c` | time, the bus, interrupts, DMA and HDMA, the registers of the processor's chip |
| `cart.c` | what kind of cartridge a file is, and where its memory lies |
| `ppu_ports.c` | the ports of the picture chip |
| `ppu.c` | draws a line of the picture: backgrounds, sprites, windows, colour math |
| `spc.h` | the SPC700, one bus access after the other |
| `apu.c` | the sound side around it: ports, timers, a start-up program of our own, and how it keeps pace with the 65816 |
| `dsp.c` | the chip that makes the sound: eight voices, envelopes, noise, echo. 32,000 samples a second |
| `libretro.c` | how the player starts a game, runs a picture, saves and loads |
| `build.sh` | builds the archive for the console's processor, `build/out/cores/snes-new.a`. Nothing calls it yet |
| `run.c` | runs a game file on a computer: trace, text on the screen, sums of the memories, the sound as a WAV file, the last picture as a PPM file |
| `test/` | `run.sh` tests the core, `gate.sh` runs games in it beside the present one, `mutants.sh` shows that both find mistakes |
| `step1/` | the test pieces for the speed: a 65816 loop in assembly and a painter |

    bash test/run.sh PETERLEMON SINGLESTEP SINGLESTEP-SPC   # optional clones, see the top of the file
    bash build.sh                       # also gets libretro.h, which the tests of the interface need
    bash test/gate.sh GAME...           # needs build/out/cores/snes9x2005.a and qemu, see the top of the file
    bash test/mutants.sh "" GAME GAME GAME

## Sources

- libretro.h of [libretro-common](https://github.com/libretro/libretro-common) (MIT): the interface
- [Fullsnes](https://problemkaputt.de/fullsnes.htm)
- [Super Famicom Development Wiki](https://wiki.superfamicom.org): Timing, DMA and HDMA, Registers, Memory Mapping, Backgrounds, Sprites, Windows, Rendering the Screen
- the instruction tables of the W65C816S data sheet
- [SingleStepTests/65816](https://github.com/SingleStepTests/65816), [SingleStepTests/spc700](https://github.com/SingleStepTests/spc700) and the programs of [PeterLemon/SNES](https://github.com/PeterLemon/SNES), only to test with. One thing was taken from the lists of the SPC700 tests: in which order an instruction uses the bus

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

`speed_test_v51` needs a chip that is not there yet, `horizontal-shooter` and `astrohawk` see above.

The author of PeterLemon/SNES put a picture beside most programs. **35 of the 41 are the new core's, dot by dot**, among them the four `...HiRes`, three with interlace and `RedSpace9BitHDMA`, where the present core gives something else. The other 6 show a moment after some buttons, or other colours (`test/pictures.py` says which). One contradicts the description: `MosaicMode5` with blocks 8 dots wide and 16 lines high. The new core makes them as high as wide. We do not know which emulator or console the author's pictures come from.

**The sound** cannot be compared bit by bit: the present core makes 0.8% more samples for the same note. With that taken out (and the order of the echo filter turned round, see below), the sound of `PlayBRRSample` of PeterLemon/SNES is the same but for the loudness: correlation 0.9999 in the middle of 96 pieces, also with other settings of envelope and echo. What is left follows the description in the new core:

| What | New | Present core |
|---|---|---|
| The 8 numbers of the echo filter | the first belongs to the oldest sample, so an echo with only this number comes 7 samples later | the other way round |
| Slow fading ("exponential") | below 1/8 of the full level it goes down evenly and ends | goes on fading, about one and a half times as long |
| Noise | as loud as a full sample | about half as loud |
| Loudness of a voice | volume / 128 | up to 2% louder |
| `nwarpdaisakusen` | the music plays | each piece of music stops after about 1/8 second |

These are comparisons on a computer. None of them was checked on a console.

**All of it as a test.** `test/gate.sh` builds the new core with the brightness and the mode 7 of the present one (`-DGATE`), because those two would hide everything else. Then 27 free games run for 300 pictures from power on, without buttons. In 13 of them every picture, the picture memory, the battery memory and the loudness are the same. The other 14 stand in `test/games.py`, each with its reason and with how much may differ. The counts are from this comparison; they are not a promise for other games.

**Larger games.** 40 commercial games without an extra chip, which are not in the repository, ran for 600 pictures from power on in both cores, and for 3,200 pictures with buttons pressed. All 40 start and can be played, and states and skipped pictures are right. 15 are the same in everything that is compared. The reasons for the others:

| What | New | Present core | Seen in |
|---|---|---|---|
| Time that instructions take | as in the tables of the data sheet, and 40 clocks of each line for the refresh of the memory; `test/speed.py` measures 25 of them | no refresh (3% faster); no extra cycle for `(dp),Y` and `abs,Y` with 16-bit registers; `JSL` and `RTL` together one cycle less | many games start 1 to 10% later in the new core, and things that move by different clocks are at other places to each other: `Zelda`, `Gradius III`, `Mortal Kombat 1-3`, `Secret of Mana`, `Super Punch-Out!!`, `Donkey Kong Country 3`, `Breath of Fire II`, `The Empire Strikes Back` |
| `ActRaiser` 1 and 2, `Earthworm Jim 2` | like every other game | knows them by their name and treats them in another way. With the name changed, `ActRaiser` no longer starts 20 pictures earlier, and all three have less sound or none | |
| The mode changes at dot 1 of a line | counts for this line, whose first dot is dot 22 | counts from the next line on | the title of `F-Zero` |
| Main volume after a reset of the sound chip | stays | becomes 127 (issue 67) | `Donkey Kong Country` 2 and 3, 6.5 dB louder there |
| GAIN, exponential decrease | as in the table of rates | about twice as fast | `Final Fantasy II`, `Mega Man X` |
| High sounds | rounded by the curve of the description | straight lines between two samples | a guess for the 1 to 2 dB in `Gradius III`, `Dracula X`, `Super R-Type`, `Contra III` |

Not explained: in `Killer Instinct` the first dot of some lines in 10 pictures, and 1 dB in `X-Men`.

## States and battery saves

- A state is a short head and a copy of the block in `snes.h`: 264,064 bytes and the battery memory. States of the present core cannot be loaded, and the other way round. The head has a number for that, and `build.sh` writes one from 1001 on for the player, which checks it, too.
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
- No extra chips. A game with one is refused, so the player says so instead of showing a black screen. The exception is the clock S-RTC: such a game starts, but finds no clock.
