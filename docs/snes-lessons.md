# Lessons from the former Super NES core

What the work on the former Super NES core (`cores/snes9x2005/`, on the card up to release 1.0) taught us, for whoever works on the new one, frog2000-snes (`cores/frog2000-snes/`, [issue 37](https://github.com/acityinohio/Frog2000/issues/37)). The page is from the time when the new core was not on the card yet. Most of it is about the special chips, because the new core had none when this page was written. Down to the end of "Where the time goes" it is for everybody. The rest is for whoever writes the core, in the words of the hardware descriptions.

## How this page was made

The new core is written only from descriptions of the hardware, so that it can have the MIT licence. The former core is Snes9x 2005 with 40 patches of ours, and has another licence. The two sides are kept apart like this:

- This page was written by agents that **have read** the former core, its patches, its tests and its issues. They do not work on the new core.
- The page has **no code**, no pseudocode, no names of functions, variables or files out of the emulator, and does not say how the emulator is built or how it does something step by step. Ideas that paid are told in general words, as in the tables of issue 37.
- Facts about the hardware have a **public description** as their source, named at the place or at the top of the chapter. If only the emulator's source says something about the hardware, this page does not say it. "Not described" then means: look for a public source, or try it on a Super NES.
- What games do was **counted**: with counters in the original emulator, in commercial games that the owner owns. Some older counts come from the notes on our patches. Only the numbers are here. No picture and no program text of a game is on this page.
- Where the former core is called wrong, that was seen by running it, or it is already written in an issue or in `cores/frog2000-snes/README.md`. What was only worked out says so.
- Every sentence was checked against the source and the patches of the former core, so that nothing of them is carried over, and against the public descriptions.
- Most numbers were counted or worked out a second time. The others were only compared with the place that they come from: the times from the console, most numbers of the old model, and some older counts.
- Nothing on this page was tried on a Super NES.
- The owner reads this page before it is merged. While it is only in a pull request, whoever writes the new core must not use it. That is also the rule for every later change.

**Words.** "A picture" is one of the 60 a second. "The console" is the SF2000; it has 15.3 million cycles, 16.7 ms, for a picture. A "code miss": the next instructions have to be fetched from slow memory, which costs as much as 80 to 100 instructions. The machine of the games is "a Super NES". The main processor is its 65816, the sound processor its SPC700. DMA copies memory without the main processor; HDMA does that with a few bytes at each line. Mode 2 and mode 7 are two of the eight background modes of a Super NES: 2 can shift each column, 7 turns and scales. The "painter" is the part of a core that draws. Addresses and values of registers are hexadecimal. The descriptions: [Fullsnes](https://problemkaputt.de/fullsnes.htm), [SnesLab](https://sneslab.net/wiki), [Super Famicom Development Wiki](https://wiki.superfamicom.org).

**Kinds of numbers.** Each one has its kind behind it:

| Mark | What it is |
|---|---|
| (console) | measured on an SF2000 |
| (count) | counted in an emulator or in a file: how often a game does something. The original emulator without our patches, on a computer, if nothing else is said |
| (model) | worked out from instructions and cache misses with today's rule in `docs/hardware.md`, which `cores/frog2000-snes/test/cost.py` uses, too. These can be compared with the new core. The mean of a scene is good to about 6 %, but a single picture can be wrong by a third, so take the worst pictures only roughly |
| (old model) | the same with the rules from before issue 84. There were two, up to 6 % apart. Compare these numbers only roughly with each other, and never with new ones |
| (photo) | read from the photos of the SNES Speed Test, which show a real cartridge |
| (worked out), (a conclusion) | calculated or concluded from other numbers and facts, not measured |
| (guess) | nobody has measured it |

## The short version

1. **In the mean the chip is the smaller part.** In every game with a chip, the picture, the main processor and the sound together cost more, and large gains came from there. The SA-1 is the dearest chip, then the Super FX. The Super FX takes half of the time in the worst pictures of Star Fox. DSP-1 and Cx4 hardly count in the former core.
2. **The mean says little, the worst picture says much.** Star Fox runs at 171 % on average and still has 82 late pictures in 1,800 (console).
3. **Give the Super FX its real time.** The former core finishes its jobs at once, but for a few games. That puts the work of several pictures into one. A core that lets the chip work beside the main processor, as a Super NES does, should spread it by itself. The new core does it this way ([cores/frog2000-snes](../cores/frog2000-snes/README.md), "Super FX"), but for Star Fox: see "Real time for the chip".
4. **Keep the code small.** The console holds only 16 KiB of code close to the processor (the instruction cache), and fetching the rest is slow. A small interpreter of a chip was better than a large one that needs fewer instructions.
5. **With an SA-1 both processors wait a lot, the main processor most of the time.** In the one game that we measured, a fifth to a half of what the SA-1 does is waiting, and more at its true speed. For the main processor it is 85 to 88 %. Skipping exactly that is the cheapest gain there is.
6. **The Cx4 needs no secrets.** Its programs lie in the cartridge. Rebuilding its commands by hand was wrong in many places for years; running the programs is right at once.
7. **The DSP chips do need one.** Their programs are inside the chip, and the public descriptions do not say enough to rebuild the commands exactly. For the DSP-1 this is decided and done, see "The decision that comes first" below; for the others it is open.
8. **The former core is a good measure for pictures and memories, and a bad one for time.** With a chip it is worse still. Two chapters near the end say what not to compare, and which of our test programs are only for the former core.
9. **Free games do not test the chips.** For the Super FX and the SA-1 there are free test programs, for the DSP-1 only some of our own, for the others nothing.

## Which chip needs what

The Super FX draws polygons and turned pictures. The SA-1 is a second main processor, up to four times as fast. The DSP-1 and the Cx4 calculate, for roads, wire frames and turned sprites. The S-DD1 and the SPC7110 unpack pictures, the OBC1 helps with sprites, the S-RTC is a clock. The lists of games are in Fullsnes.

| Chip | Games | Can it be written from public descriptions? | To test with |
|---|--:|---|---|
| Super FX | 8, and 2 that were not sold then | yes, only the times outside of its cache are vague | 58 small programs of PeterLemon/SNES; `c-poly`, `c-spin` and three state tests of ours; Star Fox, Yoshi's Island |
| SA-1 | 33 to 35 | yes, with some open points | two free programs with results of a real cartridge; two scenes, a waiting loop and a test of both processors of ours; Super Mario RPG |
| DSP-1 | 16 to 19 | **not exactly**: which numbers go in and out is public, but not how they are scaled and rounded | two race scenes and a state test of ours; Super Mario Kart |
| Cx4 | 2 | yes | Mega Man X2 and X3 |
| S-DD1 | 2 | yes, but not where the save memory lies | packed pictures of our own (`cores/frog2000-snes/test/sdd1_pack.py`); no game here |
| SPC7110 | 3 | yes, with several open points | a packed text printed in Fullsnes; no game here |
| OBC1 | 1 | nearly | easy to write; no game here |
| S-RTC | 1 | yes | easy to write; no game here |
| DSP-2, 3, 4, ST010, ST011, ST018 | 1 each | **no**, worse than the DSP-1 | nothing |

Issue 37 puts the DSP-1 among the first three. It had to wait for the decision below, and is written now ([cores/frog2000-snes/chips/dsp1.md](../cores/frog2000-snes/chips/dsp1.md)). The Super FX, the SA-1, the Cx4, OBC1, S-RTC, S-DD1 and SPC7110 are written, too; the rest perhaps never.

## Where the time goes

**On the console** (pull request 81: 1,800 pictures from the tenth second after power-on, no buttons, with player and sound; the core was a little older than it is now). "99 %": 99 of 100 pictures took at most this long. "Late": longer than 16.69 ms. "Speed": 100 % is a Super NES. This is about what release 1.0 gave the players:

| Game | Chip | Speed | Mean | 99 % | Worst | Late |
|---|---|--:|--:|--:|--:|--:|
| Star Fox | Super FX | 171 % | 9.75 ms | 19.03 | 27.14 | 82 |
| Yoshi's Island | Super FX 2 | 164 % | 10.18 ms | 12.06 | 28.72 | 2 |
| Super Mario Kart | DSP-1 | 157 % | 10.60 ms | 12.42 | 12.78 | 0 |
| Super Mario RPG | SA-1 | 150 % | 11.11 ms | 16.66 | 17.41 | 16 |
| Donkey Kong Country 2 | none | 218 % | 7.65 ms | 10.97 | 14.59 | 0 |
| Super Metroid | none | 301 % | 5.54 ms | 6.36 | 7.24 | 0 |

**Inside a picture** (model, the former core in its last form, alone and without the player, 300 pictures of each scene, ms). To compare the new core with these times: `cores/frog2000-snes/test/cost.py` counts by the same rule. "Main processor" is with registers, DMA and what is done at the end of each line. The rest, 0.1 to 0.4 ms, is not shown:

| Scene | Mean | Chip | Main processor | Sound | Picture | Worst picture | Chip in it |
|---|--:|--:|--:|--:|--:|--:|--:|
| Star Fox, flying, 3 places | 9.9 to 10.3 | 2.0 to 2.3 | 2.5 to 2.8 | 1.5 | 3.6 | 14.5 to 17.0 | 6.7 to 9.0 |
| Star Fox, title | 6.5 | 0.6 | 2.8 | 1.2 | 1.8 | 8.7 | 2.1 |
| Star Fox, demo | 8.6 | 1.9 | 2.6 | 1.4 | 2.5 | 16.0 | 8.9 |
| Yoshi's Island, first level, 2 places | 8.1, 9.2 | 0.9, 1.1 | 2.4, 2.5 | 1.4, 1.5 | 3.3, 4.0 | 8.5, 11.6 | 0.9, 2.0 |
| Yoshi's Island, demo | 7.9 | 0.9 | 1.9 | 0.9 | 3.9 | 10.6 | 3.4 |
| Super Mario Kart, racing, 2 places | 9.9, 10.1 | 0.2, 0.3 | 3.7 | 1.5, 1.4 | 4.3, 4.5 | 10.3, 10.7 | 0.3 |
| Super Mario RPG, demo, 2 places | 10.2, 13.2 | 3.4, 4.7 | 2.5, 2.9 | 1.1 | 2.9, 4.3 | 16.3, 16.9 | 6.1, 7.0 |
| Super Mario RPG, walking in the castle | 9.7 | 2.5 | 2.1 | 1.1 | 3.8 | 10.6 | 2.8 |
| Mega Man X2, first level | 8.4 | 0.0 | 2.1 | 0.8 | 5.2 | 9.9 | 0.1 |
| Mega Man X2 and X3, story and title, 3 places | 6.1 to 6.9 | 0.0 to 0.2 | 2.1 | 1.4 to 1.5 | 2.2 to 3.2 | 7.2 to 8.7 | 0.0 to 0.1 |

So the SA-1 takes 25 to 35 % of the time in the mean, the Super FX 9 to 22 %.

**What single steps outside of the chips brought** (percents: old model; instructions: count):

| Step, as an idea | Gain |
|---|---|
| A painter with ways of its own for what games show: mode 2, mode 7, maths with two screens | Star Fox in flight 93 to 113 % of full speed, Yoshi's Island in a level 100 to 112 %, Super Mario Kart 100 to 110 % |
| Draw columns of mode 2 for up to 8 lines at once | Star Fox in flight: 9.07 to 5.70 million instructions a picture |
| Copy to picture memory by DMA in words | Star Fox 130,000, Yoshi's Island 62,000 instructions fewer a picture |

Two more the new core has already: the sound processor runs in few long stretches, and one picture is seldom cut into pieces to draw it. Star Fox flies in mode 2, so mode 2 must be fast before the Super FX can be judged.

## Before you start

**Pages not to open.** Never follow a link from a wiki to program code. These pages are known to be a danger, and there may be more:

- Super Famicom Development Wiki, **ST010** and **Cx4**: contain program code. Take both chips from Fullsnes only. The ST010 code comes from the same place as the one in the former core.
- Super Famicom Development Wiki, **Mega Man X3**: prints a C program and program text of the game.
- Super Famicom Development Wiki, **S-DD1** and **SPC7110**: the text is a description and fine, but it links files with code. The one for the S-DD1 has the same author as the code in the former core.
- SnesLab, **NMI**, **IRQ** and **WAI** of the main processor: the text is fine, but it links to Snes9x itself.
- SnesLab, the commands of the DSP-1, STOP of the Super FX, OBC1, and the Memory Controller Chip: the text is fine, but it links to the source of other emulators.

In this repository, everything in `cores/snes9x2005/` stays closed. Two scripts there may be run, see "Our own test programs".

**How to know the chip** (Fullsnes, "SNES Cartridge ROM Header"). The bytes at FFD6 and FFBF name it. If the upper half of FFD6 is 0, there is a chip only when the lower half is 3 or more. With any other upper half there is always one: one SA-1 game has 32. The byte does not say *which* DSP it is, so three games need a list: Dungeon Master has a DSP-2, SD Gundam GX a DSP-3, Top Gear 3000 a DSP-4. All others have a DSP-1. ST010 and ST011 look the same, too. For everything else go by these bytes and not by the title: then test programs and translated games get their chip.

## Super FX

Sources: Fullsnes, "SNES Cart GSU-n" (all chapters); SnesLab, "Super FX" and its page for each instruction. A "job" is one run of the chip, from its start to STOP. A prefix counts as an instruction of its own on this page.

### What the games ask of it (count)

| | Jobs a picture | Instructions a picture, mean | 95 % | Most in one picture | Longest job |
|---|--:|--:|--:|--:|--:|
| Star Fox, title and demo | 3.5 | 66,000 | 292,000 | 699,000 | 593,000 |
| Star Fox, flying in the first level | 4.6 | 76,000 | 244,000 | 347,000 | 347,000 |
| Yoshi's Island, title and demo | 5.1 | 29,000 | 53,000 | 142,000 | 120,000 |
| Yoshi's Island, first level | 14.3 | 35,000 | 43,000 | 46,000 (second run: once 395,000) | 9,600 (second run: 191,000) |
| Yoshi's Island, first 30 s after power-on | 3.5 | 20,000 | 52,000 | 1,949,000 | 533,000 |

The chip has about 179,000 clocks in a picture at 10.7 MHz (Star Fox) and 357,000 at 21.4 MHz (Yoshi's Island), and an instruction takes at least one. In flight, **at least one Star Fox picture in five asks for more than the chip can do in that time** (383 of 1,900, count). On a Super NES the game then waits. In the former core the job is done at once, and the picture is late. This is the main reason for the late pictures of Star Fox (a conclusion, not measured).

Star Fox and Yoshi's Island are two different loads:

| (count) | Star Fox | Yoshi's Island |
|---|---|---|
| Clock, STOP interrupt | 10.7 MHz, interrupt on | 21.4 MHz, interrupt masked, the game asks the chip |
| What it draws | a whole picture, 16 colours, 192 lines high, mostly with dithering | single turned and scaled sprites, 16 colours, OBJ layout; colour 0 drawn, too |
| PLOT | 2,300 to 3,600 a picture, up to 59,000 | 400 to 1,200, up to 16,000 in play, 65,000 at the start |
| RPIX | 2 to 9 | about 1 |
| Instructions from the code cache | 82 to 86 % | 92 to 94 % in a level, more than 99 % in the demo |
| Instructions from cartridge RAM | none | none |
| Status read by the main processor | 8 to 10 times a picture at 3030, 4 to 5 at 3031 | once each for every job, and in a level the result in the registers 10 to 18 times |
| Writes of 303A (who has the buses) | 9 to 11 a picture | 22 to 26 in a level |
| Writes of 0 to 3030 | never | before each job in the demo, before 79 to 93 % of the jobs in a level |
| When jobs start | in flight on any line | nearly all between line 208 and line 47 |

In both, a job always starts by writing R15 (301F) from code in work RAM, and both bus bits (RON, RAN) are set. The write of the high byte, 301F, starts it (Fullsnes); SnesLab names 301E, the low byte. Star Fox draws a new image in about every third picture; in these it runs CMODE about 290 times, and the setting hardly ever changes.

**Which instructions cost time** (console, samples of a timer with a plain interpreter). Fetching the next instruction, which all share, took 35 to 39 % of all samples. The shares below are of the rest. Star Fox: all prefixes together 18 %, ADD 12.5, RAM 12, INC 10.6, PLOT 8.4, LOOP 7.8, bytes from ROM 1.5, multiplications only 0.9. Yoshi's Island: prefixes 23 %, RAM 17, bytes from ROM 3.7, no PLOT, so probably at the start of the game (guess). 40 forms of instructions make about 70 %. So fetching, prefixes and RAM must be cheap; in Star Fox the loops that draw count more than the arithmetic.

### What paid and what did not

- **A small interpreter beats a complete one.** One of 97 KiB needed fewer instructions than one of 14.5 KiB. The small one was kept, because the instruction cache has 16 KiB.
- **Starting and stopping must be cheap.** Yoshi's Island has 14 short jobs a picture; going in and out of the interpreter was about 5 % of the chip's time there (console).
- **Two loops are worth a way of their own**: LOOP with PLOT behind it, which is one row of a polygon in one colour, and a loop that clears memory word by word. Every rule of the description still holds inside of such a loop: X has 8 bits, the height of the picture, colour 0, dithering, the end of the chip's time, words at odd addresses, the end of the 64 KiB, and a loop that writes over its own code. Test each of them.
- **Turning the chip's code into code of the console** at run time (model, one core with and without): an instruction of the chip then takes 19 to 26 cycles of the console instead of 27 to 31 in Star Fox, and 19 to 37 instead of 29 to 49 in Yoshi's Island. The mean gains only 0.2 to 0.5 ms, but the worst picture of Star Fox's demo went from 30.7 to 16.0 ms. In one of our three places in flight 11 late pictures of 300 became none; in another 3 of 300 are still late with it. The made code is about eight times as long as the original, so it pays only for a short piece that runs many times in a row. Choose the pieces from the late pictures: they run other code than the rest.
- If code is made at run time: each piece needs a system call that brings the two caches together. One piece cost about 0.05 ms, many at once 2 to 5 ms (old model). Ask for the memory once, at the start, and only with such a game. Test it at the start, and go on with the interpreter if anything fails. The player with the former core has a switch for that: after a crash of a Super FX game, or with L and R held at power-on, only the interpreter runs.

### Real time for the chip

The chip can be given its time in slices, for example one for each line. Then a picture has an upper limit. For Star Fox it is 179,000 instructions, fewer with code outside of the cache. With the 27 to 31 cycles of our interpreter that is about 6 ms, without making any code at run time (worked out from the model). For the fast clock of Yoshi's Island it is 357,000, or 11 to 19 ms. In a level the game asks for a tenth of that in the mean, but when it builds a new screen it asks for up to 1.9 million in one picture (count). There the limit helps, too: a Super NES needs more than five pictures for that.

The changes between the chip and the rest cost code misses on top; nobody has counted them. At the real speed of its chip Star Fox shows 10 to 14 new pictures a second, in the former core 20 (count; five places, the former core in four of them). On a console that felt slow to somebody who knows the former core, though the console kept its full speed. So in the new core Star Fox, and nothing else, has a chip eight times as fast. That gives the work of several pictures to one again, but it still takes less time than in the former core (model; the numbers are in [cores/frog2000-snes](../cores/frog2000-snes/README.md)).

**The price is waiting.** Both games ask 3030 at least once for each job. As soon as a job takes time, the main processor goes round in such a loop until the chip stops. This loop has to be skipped, too: until the chip stops, or until something else is due for the main processor. The former core never waits there, so none of the times on this page contains it (a conclusion).

### Traps in the descriptions

- **Branches 06 and 07.** 06 is BGE and 07 is BLT. The official book has them the wrong way round, and SnesLab, too. Fullsnes has it right. The book also exchanges the registers of LJMP, and SnesLab does the same. Right is: the address comes from the source register, the bank from Rn. And the book exchanges those of MOVES (the first byte, 2x, names the target, the second, Bx, the source); SnesLab has these right.
- **The byte after a jump is always run.** Also after LOOP and after a write to R15. If it is the first byte of a longer instruction, the rest comes from the target. This is the normal case: most loops end with it. SnesLab writes that it belongs to the fast clock only (3039). Do not follow that: Star Fox runs with the slow clock, and its commonest loop is LOOP with PLOT in the byte behind it (count).
- **Branches leave prefixes alone.** Doom puts ALT1 or ALT2 in front of branches and uses them or not, depending on the branch (Fullsnes).
- **ROM seen by the main processor** while the chip runs and has the ROM (GO and RON): fixed bytes, so that NMI goes to 0108 and IRQ to 010C in work RAM. As soon as jobs take time, the first NMI during a job needs this.
- **RAM seen by the main processor** while the chip has it (RAN): open bus (SnesLab only). The copy of the finished picture must wait for the chip. SnesLab does not say whether the RAM stays closed after STOP while RAN is still set. For ROM the end of the job is enough (Fullsnes), so take the same for RAM (guess).
- **The buses can change hands during a job.** If the main processor clears RON or RAN, the chip waits at its next access and goes on when the bit is set again (Fullsnes, SnesLab). It is not an abort. Code in the cache that uses only registers needs neither. Star Fox sets both bits about once a picture more often than it starts a job (count), so expect it while a job runs (guess).
- **What empties the code cache.** CACHE only if the base changes (table of instructions in Fullsnes, and SnesLab); another chapter of Fullsnes says always. LJMP always. STOP leaves it as it is. **Writing GO = 0 to 3030** ends a running job for good, empties the cache and sets its base to 0. Yoshi's Island does that before each job in the demo and before 79 to 93 % of the jobs in a level (count), so these start with an empty cache. The others go on with what the cache holds from the job before.
- **The main processor may write code into the cache itself**, at 3100 to 32FF after GO = 0 (Fullsnes). A line of 16 bytes counts as filled when its last byte is written (Fullsnes, SnesLab). Neither of our two games does it (count).
- **After STOP** R15 points two bytes behind STOP, because the next byte has been fetched already. Fullsnes says that this byte is not run. SnesLab says that it stays in the chip, so a NOP must stand there. Think of it when GO is set again: **Dirt Trax FX** goes on after STOP by setting GO in 3030, not by writing R15 (Fullsnes).
- **The interrupt flag** in 3031 is set by STOP even if the interrupt is masked, says one place in Fullsnes; another has a question mark. Reading 3031 clears it.
- **Words at odd addresses** stay in their pair of bytes: bit 0 of the address only swaps the two.
- **GETxx right after ROMB** still gives the byte of the old bank.
- **Flags that surprise:** MERGE sets Z when the result AND F0F0 is *not* zero. DIV2 of −1 is 0. LOOP with R12 = 0 runs 65,536 times.
- **Two slips in Fullsnes about drawing:** the OBJ mode is bit 4 of the options of PLOT, not bit 3 as one line says (the table there and SnesLab have bit 4). And in the picture of the tile numbers for 192 lines the last column begins with 2E8, not 1E8; the formula below it is right.
- **Size of the RAM:** FFD8 is 0 in these games. It is in FFBD, if FFDA is 33. Star Fox, Star Fox 2 and Powerslide do not have that part of the header; Star Fox has 32 KiB.
- **The version register** (303B) is 1 on the first chip and 4 on the GSU2, the others are not known.
- **The times outside of the cache** "aren't well documented", says Fullsnes. SnesLab has a page for each instruction with its clocks from ROM, from RAM and from the cache. Exact times still cannot be the goal.

### How to test it

- Write the plain interpreter first and keep it as the judge. The best test was to run **every job twice from the same start**, plain and fast, and to compare all registers and the whole RAM: 64 programs, 658 million instructions, no difference in the end.
- Then **cut the jobs at random instructions**, from one instruction on, and compare after each piece. Whole jobs do not show these mistakes: a byte of the ROM buffer read twice, a prefix lost at the cut, a count that is wrong by one, a row of dots that runs over the end of its time.
- Cases that games do not show: take them from the tables of the description. A loop counter of 1, and of 0, which means 65,536 rounds. Every kind of branch, taken and not taken, in front of instructions of each length and in front of a prefix. A jump to the second byte of an instruction. R13, R14 and R15 written by different instructions. A program that runs past address FFFF. CACHE and LINK on all 16 addresses of a cache line. Words at odd addresses. Code in the chip's RAM that is rewritten by the chip or by the main processor. A new colour depth, picture height or picture base, in the middle of a job and between two.
- Random programs can hang the chip, and then the rest of the test tests nothing. Ask for a smallest number of finished jobs.
- In qemu both caches are always in step. A forgotten flush after making code is only seen by a check made for it, or on the console.

## SA-1

Sources: Fullsnes, "SNES Cart SA-1" (all chapters); SnesLab, "SA-1" and "SA-1 Hardware Behavior" (what its author tried on the chip: arithmetic, bit reader, times of the memories, fast ROM); the [SNES Speed Test](https://github.com/VitorVilela7/SnesSpeedTest) of Vitor Vilela, whose photos show the numbers of a real cartridge.

### What Super Mario RPG does with it (count)

It is the only SA-1 game that we have measured, and the most expensive of our six games in the mean.

- Its code runs from ROM, less than 1 % from the internal memory. (On this page "internal memory" is the I-RAM of the descriptions, "cartridge RAM" the BW-RAM.)
- **20 to 48 % of its instructions are waiting loops**, in the mean of a scene: 20 % in a part of the demo with many figures, 35 % while Mario walks in one room, 48 % in the first 50 seconds. In the two short battles of the demo it is 74 and 63 %. Nine tenths of that or more is the plainest loop: load a byte of the internal memory, go back while it is zero.
- **The main processor waits even more.** 85 to 88 % of its instructions are waiting loops in work RAM. Two thirds of all its instructions are one loop, four instructions long, that asks two bytes of the internal memory. Another 10 to 27 % are a loop of two instructions that asks 4212. Apart from the waiting it runs only 600 to 1,400 instructions a picture. During 94 to 97 % of the SA-1's work it sits in such a loop.
- The SA-1 uses its multiplier 11 to 32 times a picture and sends 0 to 1 message a picture to the main processor (2209, answered by an interrupt). In the title and the demo it switches its window into the cartridge RAM (2225) about twice a picture, in the castle room never.
- Seen only at the start: vectors, ROM banks, write protection, timer registers, bitmap format. **Never seen:** DMA, character conversion, variable-length reads.

**With more time the waiting grows, not the work.** The former core gives the SA-1 no clock of its own: it runs 16,000 to 27,000 instructions a picture in the mean of a scene, and 37,000 to 38,000 in the two battles of the demo. The real chip has time for roughly 45,000 to 55,000 (guess). We let the SA-1 of the original emulator run two and three times as fast, for 5,400 pictures. What is not waiting stayed at 13,100 instructions a picture in the demo and at 9,600 while playing. The waiting rose from about 40 to 70 %. Only the heaviest picture grew, from 41,000 to over 100,000; on the real chip its clock is the limit (count).

**It is a second main processor, and costs like one.** An instruction of the SA-1 that is not waiting takes 200 to 240 cycles of the console in the former core, about as much as one of the main processor in the same game (240 to 270), and five to thirteen times as much as one of the Super FX (model, 3 scenes). The former core skips the waiting already. What is left costs 2 to 3.4 ms a picture in the mean of 5,400 pictures, and more than 5.4 ms in one picture of twenty of the demo (worked out). The 4.7 ms in the table above are from a part of the demo that is busier than its mean: 21,500 instructions that are not waiting instead of 13,100. After the skipping, the best single step would be to let the assembly of the new 65816 run the SA-1, too.

### How fast the real chip is

From the photos of SNES Speed Test 5.1 on a real cartridge, in MHz of the SA-1:

| Main processor runs from | SA-1 runs from | Speed |
|---|---|--:|
| work RAM | internal memory | 10.74 |
| work RAM | ROM (the row for Super Mario RPG) | 10.07 |
| work RAM | cartridge RAM | 5.37 |
| ROM | ROM | 5.04 |
| internal memory | internal memory | 3.72 |
| cartridge RAM | cartridge RAM | 2.69 |

- They slow each other down only in the *same* memory, and then the SA-1 waits.
- Refresh of the work RAM does not stop the SA-1. DMA and HDMA of the main processor cost it time only if they use its memory: 8 channels of HDMA from ROM leave 8.55 of 10.07 MHz, a DMA from ROM leaves 5.08.
- A loop in ROM can be slower than in the internal memory, because ROM is read two bytes at a time. JMP, JML, RTS, RTL and RTI cost a cycle more, and a jump to an odd address another one. A BRA to an even address costs nothing more (worked out from the photos). SnesLab names two more cases: a read at an odd address, and a read of a single byte.
- Its own DMA lets it run on, if its code lies in ROM and the DMA goes between internal memory and cartridge RAM. A DMA out of ROM stops such code almost completely: 0.14 to 0.25 MHz are left. The DMA copies ROM to the internal memory at 10.1 MHz and everything else at 5.6. The priority bit of 2230 made no difference in the photo.

**What follows for the new core.** Let the SA-1 run in long stretches. Changing between the two after every instruction would be the most expensive way on this console, and the game does not need it.

**Waiting loops.** Skipping them is worth it on both sides. In the former core the skip on the SA-1's side saves 134,000 to 402,000 instructions of the console a picture (count). The SA-1 cannot reach work RAM: it ends a loop that asks only there by an interrupt, or not at all. A loop that asks the chip's memories or registers can be ended by the other side at any time. So a skip has to stop at every write of the other side to the byte that is asked for, and "the byte is zero now" does not prove that the loop goes on: short pulses, a value written and cleared at once, are sometimes seen by a real loop and sometimes not.

### Traps in the descriptions

- **Write protection.** After a reset nobody may write to the chip's memories. The cartridge RAM needs bit 7 of 2226 (main processor) and 2227 (SA-1), the internal memory 2229 and 222A, one bit for 256 bytes, **1 = may write**. For the internal memory the Super Famicom Development Wiki says it the other way round; the speed test, which runs on real cartridges, agrees with Fullsnes. What 2228 protects exactly is open.
- **Each register belongs to one side**, only 2231 to 2237 to both. A write from the wrong side does nothing.
- **Division** is signed by unsigned. The result is cut towards zero, and the remainder is the amount without a sign: −7 / 2 is −3, remainder 1 (worked out from the values that SnesLab measured; Fullsnes says only that the remainder is unsigned). **By zero:** Fullsnes says 0 and 0. SnesLab measured FFFF for a positive number and 0001 for a negative one, and as the remainder the amount of the first number. The write of 2254 starts the calculation; a multiplication keeps the first number, a division destroys it.
- **The SA-1's own vectors** (reset, NMI, IRQ) come always from 2203 to 2208, never from ROM.
- **ROM banks:** 2220 to 2223 move the 32 KiB banks only if bit 7 is set.
- **Two slips in Fullsnes:** banks 00 and 01 show the same ROM as bank C0, not bank 40, which is cartridge RAM. And conversion 2 ends when bit 7 of 2230 is cleared, not bit 0.
- **Sizes:** the chip can take 8 MB of ROM and 256 KiB of cartridge RAM. Real cartridges have at most 4 MB and 64 KiB (Fullsnes). Changed games may use more (guess).
- **Version register** 230E: open bus on real cartridges (SnesLab and the photos).
- **Timer:** what 2212 to 2215 mean, and the clock of the linear mode, is not known to Fullsnes. It names no game that needs it. The Super Famicom Development Wiki adds that in the linear mode the first pair holds the lower 9 bits and the second pair the upper 9 bits of one number.
- **The variable-length reader:** Fullsnes is unsure how its address is meant. SnesLab tried it: it is an address as the SA-1 sees it, so it goes through the bank registers. Bit 0 does not count, and banks 40 to 7F show bank 0. Writing the address sets 2258 back to 0. So the automatic mode works only if 2258 is written after the address, and this write already moves on by one step.
- **3.5 MHz for the main processor in ROM** (420D): Fullsnes says that it may not be used with this chip. SnesLab tried it: it works in banks 80 to FF, and the SA-1 stands still during each such access. SnesLab knows no game that does it.

**Not in any game that we have:** SA-1 DMA, character conversion, variable-length reads, vectors for the main processor. Fullsnes names the games that use them. Write these parts from the description and say that no game has shown them.

### How to test it

- **SNES Speed Test 5.1** first. Four pages, changed with left and right, about 70 combinations, and photos of all pages from a real cartridge (`img/hardware/v51-1L8B-10` in its repository). Compare with the photo, not with 10.74: two rows show 15.6 and 16.1 there because the program counts wrong.
- **`sa1-multest`** of the same author, in the branch `multest` of the same place, for multiplication and division. SnesLab, "SA-1 Hardware Behavior", has a table of results to compare with. Neither program has a licence text, so neither goes into the repository.
- Two scenes of ours, a role-playing field and a battle, have no DMA, conversion, timer or interrupts between the two. `sa1lock` lets both processors work at once: messages, interrupts in both directions, both memories, the multiplier. `sa1idle` waits in many ways.
- Programs for the skipping of waits need these cases: the byte in the internal memory and in the cartridge RAM; a load of 8 and of 16 bits; an interrupt while the loop runs; a value that is written and cleared again at once; and a stretch of work that begins or ends at any instruction of the loop. We ran both ways at each skip and compared all registers, 2 million times for each variant (count).
- None of our own programs finds a mistake in these three things, so write new ones: the exact amount of work of the SA-1 in a stretch, an event that is due at the moment of the change, and an interrupt of the main processor while the SA-1 is held.

## DSP-1 and the other NEC chips

Sources: Fullsnes, "SNES Cart DSP-n/ST010/ST011" and "SNES Cart Seta ST018"; SnesLab, one page for nearly every command of the DSP-1.

### The decision that comes first

The DSP-1 to 4, ST010 and ST011 are processors of NEC with a program **inside the chip**. That program is not in the game file and not ours to give. There are two ways:

| | Run the chip's own program | Rebuild the commands |
|---|---|---|
| What it needs | a file with the program of the chip, from the player | how each command takes, scales and rounds its numbers |
| Is that public? | the processor is described completely in Fullsnes | partly. SnesLab says for the DSP-1 which numbers go in, which come out, and how many cycles a command takes, but not how they are scaled and rounded. Nintendo's manual for developers (book II, section 3) has the formulas and the time after each number, but not the rounding either. It was made for its licensees |
| Result | exact, one interpreter for six chips | as good as the description; the tables in the chip are not ours to copy, so the last digits may differ |
| Price | the README promises "No BIOS file is needed" | much work for each chip |
| Time | in a race of Super Mario Kart about 11,000 instructions a picture (worked out from the counts below and the cycles on SnesLab), so 0.3 to 0.4 ms if one costs as much as with our Super FX interpreter (guess), and if its waiting is skipped. Never more than 126,000 with the DSP-1 to 4, 183,000 with the ST010 and 250,000 with the ST011 | less |

The owner decided on 2026-12-29 for the DSP-1: the commands are rebuilt, and the manual may be read for facts, with its name among the sources. The scaling and rounding were measured by running the former core. For the other chips it is open. How the former core does it is known to us and is left out here on purpose.

### What Super Mario Kart asks (count, in a race)

- 178 bytes to the chip and 134 from it in a picture, and 51 looks at its status. The emulator that counted this has a chip that is always ready. If a command takes its time, the game may look more often (a conclusion).
- Commands a picture: 06 (project a point) 13, 04 (sine and cosine) 8 to 9, 02 (set up the projection) 2, 28 (distance) 1, 00 (multiply) 0.6, 0C (turn in two dimensions) 0.3. The raster command 0A was not seen in the races that we counted; the game may use it elsewhere.
- So the chip has little to do. The road in mode 7, windows that move 15 to 17 times a picture, HDMA in each line and the sound are the work.

### Facts and traps

- **Where it lies:** in LoROM at 8000 (data) and C000 (status), banks 30-3F, or 20-3F with battery memory. In HiROM at 6000 and 7000, banks 00-1F, with battery memory in 20-3F; boards with the later DSP-1B have it in 00-0F and 20-2F, and the memory only in 30-3F (Fullsnes, with a question mark at the memory). All of it is there again 80 banks higher. Fullsnes lists a third place, for LoROM of 2 MB, data at 60-6F:0000 and status at 60-6F:4000, and doubts that it was ever made. If a DSP-1 game of 2 MB waits for ever, try that.
- Bit 7 of the status says that the chip waits for the main processor. 16-bit numbers go low byte first.
- Some programs do not ask before each byte. Dungeon Master (DSP-2) sends its data without asking (Fullsnes). So let the chip run until it waits for its port whenever the port is used; an exact clock is not needed (guess).
- The **DSP-1B** repairs a mistake of the DSP-1 in command 28 (length of a vector). It can be seen in the demonstration of Pilotwings, so "right" changes the picture there.
- **For an interpreter of the chip** (Fullsnes): the flag S1 is officially undefined after a logic instruction, but it seems to take the sign of the result. The DSP-1's program uses that once, and Super Air Diver 2 needs it.
- **The file with the chip's program** comes in three forms: 8 KB with the low byte first, 8 KB with the high byte first, and an old one of 10 KB. ST010 and ST011 have 52 KB. One of the first four instructions is always 97C00x; that tells the forms apart. The program can also stand at the end of the game file (Fullsnes).
- **For rebuilt commands:** after a finished command the port gives 80, in the DSP-4 FFFF. So a program that reads too far starts nothing new (Fullsnes).
- What the chip remembers from one picture to the next: three matrices, the projection, and half a command. A state without them loads well, and then the chip works with old numbers (a conclusion, not seen in a game).
- **ST010:** its 4 KiB of memory at 68-6F:0000 are the battery memory of the game. That part must work even if the commands do not.
- **ST011 and ST018** contain a chess player. No rebuilding replaces that.

## Cx4

Sources: Fullsnes, "SNES Cart Capcom CX4", and for the times "Some tidbits about the Cx4" in the NESdev forum (2016 to 2018), notes of somebody who measured a real chip. Mega Man X2 and X3.

- **Everything it runs is in the cartridge**, at 02:8000 to 02:9FFF. Only a table of 1,024 numbers is in the chip, and Fullsnes gives the formulas (reciprocal, root, sine, arc sine, tangent, cosine). So write an interpreter for its processor and work out the table at the start. Cut the numbers off, do not round them: the last number of each part, which Fullsnes prints, shows it. The tangent of 45 degrees must be exactly 010000, which floating point just misses.
- **Do not rebuild the commands by hand.** In the original emulator that looked right for years, but many results were wrong. It shows only when the numbers are compared, not in the picture.
- **How much it has to do** (count): in the first level of Mega Man X2 one command in each picture, the list of sprites; in its story and title 0.8 to 0.9, with wire frames; in the story of X3 0.6, light beams. The chip runs at 20 MHz. If it never stopped, that would be 333,000 cycles a picture: about 60 ms with a plain interpreter in C, and about 2 ms with its programs translated (worked out from the model with the new core, not measured on a console). In the wire frames of X2 it is 143,000 (count).
- **Its times are known** (measured by the author of those notes). Most instructions take 1 cycle, a jump or call that is taken and a return 3, a skip 1 more for the instruction that it leaves out. A byte of the cartridge takes 1 cycle and the wait states of 7F50. The chip holds two pages of the program, 512 bytes each, and reads a page when it needs another one: with the settings of the games that takes 2,560 cycles, more than most small commands.
- **The two games have the same programs** but for two bytes, the bank with the points of the model. Fullsnes compared only the American versions.
- The functions at page 000E are self-tests: a good first goal, without playing the game. Both games run two of them at the start. One of these (000E:89) adds up the table inside the chip, so it can show whether the table is right.
- Not every instruction and flag is described. Fullsnes has the call stack once with 8 places and once with 16: the chip has 8 (measured in the same notes). After a subtraction the carry is **off** if something was borrowed. A program reads a byte from ROM with three instructions: 612E starts it, 4000 counts the address up, 1C00 waits until the byte is there (the notes; Fullsnes does not know which of them does what). The two games are all that must work, so stop with a clear message at an unknown instruction.
- While the chip works, the main processor may not see the ROM, and the vectors come from 7F6A and 7F6E. Fullsnes does not know whether this happens by itself. From its own memory the main processor gets FF until the program is over (the notes).
- For a program that is made here: chip bytes F3 at FFD6 and 10 at FFBF. The former core wants the title of Mega Man X2 or X3 besides, or it gives the program no Cx4 (tried).
- Test a fast interpreter against a second, simple one, with random numbers for each command.

## The smaller chips

From Fullsnes, if no other source is named. We have no game for any of them. Fullsnes prints the unpacking of the S-DD1 and the SPC7110 like a program: take the method from it, not the text.

- **OBC1** (Metal Combat): a port that puts sprites into a table in the battery memory. Open are what 7FF7 does, what a read of 7FF4 gives, and bits 5 and 7 of 7FF6. Write through the ports, build the same table by hand, compare the 8 KiB. **The whole area 6000-7FFF is battery memory**, with the table of sprites in it, so it probably changes all the time (guess).
- **S-RTC** (Dai Kaiju Monogatari 2): Fullsnes has its two addresses, the digits and what the game sends. The console has no clock that runs while it is off, so the date must go into the save file and may never run backwards. The player does its part already: it writes what a core reports as its clock memory behind the battery memory, and still loads an old file without it.
- **S-DD1** (Star Ocean, Street Fighter Alpha 2): unpacks while a DMA runs. A bit in 4800 *and* one in 4801 for the channel of the DMA; the second goes off after the transfer. The Super Famicom Development Wiki has a second description of the packing in words, which also says how to pack. A packer written from it by somebody else gives test data without a game. The wiki warns that the real chip hangs on long rows of 1 bits in the packed data; a core need not copy that. Where the save memory of Star Ocean lies is not described. Cost: at most a fifth of a picture for a full vertical blank (guess).
- **SPC7110** (Far East of Eden Zero, Momotaro Dentetsu Happy, Super Power League 4): Fullsnes prints a text of 64 letters packed in all three ways: write that test first. Open are the offset at 4805/4806, what 4807, 4808, 480B and 4834 do, when the status at 480C changes, the special steps of the direct reading and what switches it on (one report: a number other than 0 written to 4813), the times of its arithmetic, and what 482E does (one report: bit 0 switches to numbers with a sign). With empty battery memory all three games show a test of the chip first: A and B start its two parts, and after each part comes a reset. That is not a crash. The battery memory lies at 6000 to 7FFF already in bank 00, not only in 20-3F as on most HiROM boards, and bit 7 of 4830 switches it on.
- **Two sources disagree** about the commands of the clock in Far East of Eden Zero. It is an ordinary part with a public data sheet.

## Files, headers, saves and states

- **The memory map changes while a game runs.** The SA-1, the S-DD1 and the SPC7110 show another part of the ROM after a write to a register (Fullsnes). The Super FX takes ROM and RAM away and gives them back, about 13 times a picture in a level of Yoshi's Island. So such a change must be cheap. What is remembered by address, for example a waiting loop, must go with it.
- **Battery memory must have the size that the former core reports**, or the files do not fit. Seen from outside, with made-up headers (count): Super FX as FFBD says (05 is 32 KiB, 06 is 64) if FFDA is 33, otherwise 32 KiB, but 64 for Star Fox 2; this also for games without a battery. SA-1, DSP-1, S-DD1, SPC7110, OBC1 and S-RTC as FFD8 says. ST010, ST011, ST018 and Cx4 4 KiB, though the Cx4 games have none. Never more than 128 KiB.
- **Work memory of a chip is not a save.** Star Fox, Doom, Vortex, Dirt Racer, Dirt Trax FX and two SA-1 games have memory without a battery. The header cannot say it for sure. The player has a list and decides (pull request 32); the core reports the memory.
- **The battery memory of HiROM games does not always lie in the same banks** (Fullsnes, "HiROM Mapping"). Most boards have it at 6000 to 7FFF in 20-3F and A0-BF, some in 10-1F, 30-3F, 90-9F and B0-BF, and the board of Tales of Phantasia in all of 80-BF. When this was written the new core had it only in 20-3F and A0-BF. Not tried with a game.
- **Files of old copiers:** some HiROM games are stored with all upper 32 KB halves first and then all lower ones. Their header stands at 7FC0 and names a HiROM map (Fullsnes, "ROM-Image Interleave"). The former core plays such a file, the new one stayed black (tried with one game). Put the file in order in its own place, because a second copy of 4 MB may not fit. Satellaview and Sufami Turbo files are not of this kind.
- **Headers lie.** The title of Rockfall is one letter too long. Its last letter lies where the header names the memory map, and there it means "more than 4 MB". The file has only 384 KB. Check each size against the file. Mega Man X2 says 2 MB and has 1.5. Never refuse a file for its checksum. 400 files with random headers found three more crashes in the former core; do that again with each new kind of cartridge.
- **The player looks at the battery memory every 15 pictures.** What a chip still holds back must be in it at the end of a picture.
- **A state can fall into the middle of a job.** For the Super FX it needs: the byte that was fetched already, the prefixes, colour and options of PLOT, the byte from ROM, the last RAM address, the base, the valid lines and the 512 bytes of the code cache, both pixel caches, and the time that is left over. For the SA-1: a running DMA or conversion, the place of the bit reader, the timer, and how far one processor is ahead of the other. For the DSP-1: "What the chip remembers", in its chapter.
- **Test of states:** the same 120 pictures without saving, loaded into the running core, and loaded in a new process: pictures, sound and memories must be equal. The test program must *use* old settings and set them rarely. One that sets everything anew in each picture does not notice when a part of the state is missing.
- **What is worked out in advance** (made code, tiles) must go at a reset, a load, and when a cheat changes the ROM. Three planted mistakes, one for each.

## The picture

`cores/frog2000-snes/README.md` says how the new painter works and where it differs from the former one. This is what the games taught us beyond that. Sources for the hardware: Fullsnes, the "SNES PPU" chapters, and the Super Famicom Development Wiki, pages Backgrounds, Windows and Rendering the Screen.

| What games do | How often | What follows |
|---|---|---|
| Move windows that nothing uses | Star Fox 26 of 40 moves a picture; Yoshi's Island 12,000 of 13,500 in 2,400 pictures (count) | A position counts only if the window is on for a layer that is on a screen and masked there, or for the colour window while 2130 asks for it. Other moves need not end anything |
| Change the fixed colour 2132 in each line | Yoshi's Island in a level, for the sky, with maths on the backdrop only (2131 = 20) | Only one colour is new on such a line, the layers stay as they are. The picture need not be drawn in pieces: 211 a picture before, none after (count) |
| The same with maths on a layer | The caves of Yoshi's Island, one room in six (2131 = 24, BG2 on the second screen) | The hardest mixture that we know: 38 ms a picture at first, 11.8 at the end (old model) |
| Mode 2 with the same offsets as the line above | Star Fox in flight, 86 % of the lines (count) | Such lines can be drawn together. The leftmost column never has an offset (Super Famicom Development Wiki; the chapter in Fullsnes is empty). That counts from the edge of the screen, not of a window |
| Mosaic at each change of a room | Final Fantasy II | The first picture took 22 ms in the former core for a long time (old model). All lines of a row of blocks show the same |
| Sprites with another window on each screen | Final Fantasy II in its rooms, Killer Instinct in a part of each picture | Not a rare case. The sprites are the same on both screens, only the window differs |
| The same layer on both screens, added and halved | Rooms in Final Fantasy II | Equal dots stay as they are |
| Write some picture memory, or the whole list of sprites, in each picture | Most games (nobody has counted it) | Mostly nothing changes that a layer shows. Look whether the map entries, the tiles, and the places and sizes of the sprites are still the same, and keep what was worked out from them. The gain was not measured alone |

Facts out of the description that make mixed pictures cheaper: the second screen shows only under dots of the main screen that are empty or take part in the maths. With maths on sprites only, nothing changes but dots of sprites with palettes 4 to 7. With maths on the backdrop only, nothing changes but the empty dots.

**Slowest places** (former core, old model, worst picture): the map of Donkey Kong Country 3 (16.9 ms), Star Fox's tunnel, where a window cuts mode 2 (16.1), a boss of ActRaiser 2 (14.9). Also slow: the snow of Final Fantasy III, fights in Mortal Kombat 3, and the pipes of Yoshi's Island.

## The main processor, waiting and DMA

- **When skipping a waiting loop is wrong:** the same address is not always the same loop. The data bank, the direct page or the flags may differ; an interrupt may have changed the loop's own code in work RAM; the loop may count something. HDMA may write the byte through 2180 with no interrupt at all, and an interrupt may point a running channel there.
- **An interrupt that waits behind the I flag is normal.** In Star Fox the chip's interrupt stays pending for thousands of instructions a picture. It must not send each of them through a slow check.
- **Interrupts get windows of one instruction**: CLI, NOP, SEI; a PLP; an RTI with changed flags. CLI, SEI, PLP, SEP and REP look with the old flag, RTI with the new one (Super Famicom Development Wiki, "Timing").
- **Gradius III** fills picture memory with a loop of the processor, word by word, not by DMA.
- **A measure for the time of HDMA, from a real cartridge.** The photo of page 1 of the SNES Speed Test also shows the main processor alone: 2.61 MHz from ROM and from work RAM. With 8 channels of HDMA, each with 4 bytes and a new indirect address in every line, it is 1.81 and 1.82 MHz. That is 465 to 473 clocks a line (worked out), and the wiki gives 466 as the most. The former core shows 1.37 (count), so it is no measure here.
- **HDMA switched on inside a picture:** Fullsnes reports two different behaviours and asks for research. Super Ghouls'n Ghosts does it.

## The sound

Source for the hardware: Fullsnes, the "SNES APU" chapters. We counted 46 commercial games for 5,400 pictures each, with a program pressing buttons in a fixed rhythm (count). Useful to choose what must be fast:

| What | How often |
|---|---|
| The sound processor only waits | 36 % of its time in the mean. Below 1 % in F-Zero, Mortal Kombat II, Return of the Jedi, EarthBound, Super Mario RPG and Star Fox: measure with these |
| The main processor writes the same value to a port again and again while it waits | Earthworm Jim, 2,628 times in 4 pictures. The sound side cannot notice such a write, unless it has cleared the port in between |
| Writes to the registers of the sound chip that change nothing | 85 % of 53 a picture |
| Voices at a time | 4.6 |
| Echo is on | 76 % of the pictures, 39 games; in 12 games the filter has only its first number |

Places to listen to, each for one thing:

| Game | What it shows |
|---|---|
| N-Warp Daisakusen, Earthworm Jim 2 | sound sent by HDMA, four and two bytes in each line, **without an answer**: the sound side counts 65 of its cycles for a line. 20 to 30 cycles wrong break Earthworm Jim 2, 52 broke N-Warp (count). HDMA comes behind the last dot of a line, not before the first |
| Donkey Kong Country 2 and 3, Super Star Wars | the reset of the sound chip (bit 7 of FLG) ends the voices and keeps all volumes |
| Super R-Type | notes started while their key-off bit is still set |
| Mega Man X3 | the echo goes on when only writing to it is switched off |
| Mortal Kombat II | loads music while playing, clears ports, reads registers back, changes the echo length: the hardest test of all |
| F-Zero | a sound processor that never waits: the worst case for speed |

## This console

`docs/hardware.md` has the facts. What they meant for this core:

- **Code misses are 14 to 28 % of the time in the games with a chip**, even with a trained order of the code (model). Before the training they were half of it in Super Mario Kart (old model).
- **A chip has to be in the training of the order**, at work, together with the processor, the picture and the sound: what counts is what runs in the same picture. Trained with free programs and only small chip tests, new orders lost 0.8 to 1.1 ms in the scenes with a chip and 0.2 in all others. With 16 more scenes, made like games, eight of them with a chip at work, it was 0.4 to 0.8 and still about 0.2 (old model, code misses only). The order of the new core has been trained with chips at work since then (`cores/frog2000-snes/README.md`, "Loops that wait, and the order in memory").
- **What did not help:** more weight for the chip scenes, three times the training time, more variants of the same scenes, and running all the code once.
- **After a change, move only what has changed.** Moving everything gave the same mean, but lost 0.6 to 0.7 ms with a chip instead of 0.1 to 0.3 (old model).
- **Differences below 0.1 to 0.3 ms prove nothing** if the order was not trained again for both.
- **Data, too:** large blocks of memory all begin at the same place of the data cache, tables 8 or 16 KiB apart push each other out, and the place of the stack once depended on the length of the file's name. The memory of a chip needs a place that was chosen.
- **Memory for games:** one piece of nearly 8 MB (8,323,072 bytes) is found. Do not count on a second one: even with 60 MB free there may be no piece that large.

## Our own test programs

Many of our own test programs once worked only because the former core allows what the descriptions forbid. Those for the chips are repaired now ([issue 126](https://github.com/acityinohio/Frog2000/issues/126)): somebody who does not write the new core changed them by the descriptions, and a checker looks at every access they make. It says that they keep to the descriptions, not that any console has run them: **none of them was tried on a Super NES.**

Whoever writes the new core takes only the finished files:

- `bash cores/snes9x2005/layout/free/fetch.sh` puts 35 of them into `build/ext/snes-free/gen`, among them all `c-*`, `gsu-alu` and `sa1idle`, and the SNES Speed Test (`speed_test_v51.sfc`) into `build/ext/snes-free`.
- `sh cores/snes9x2005/test/genroms.sh` puts 120 into `build/out/snes/genroms`, among them `sa1lock-*`, `gsuslice` and `gsuprefix`. A few are in both places.

**Only run these two scripts. Do not open them, nor any other file in `cores/snes9x2005/`.** Their comments and the files beside them tell how the former core works, and some name its functions.

| | Good for every core | Only for the former core |
|---|---|---|
| Super FX | `c-poly*`, `c-spin*`, `gsustate`, `gsuslice`, `gsuprefix`, `gsu-alu` | `gsustale`, `gsu-span`, `gsu-fuzz` |
| SA-1 | `c-sa1*`, `sa1lock-*`, `sa1idle` | |
| DSP-1 | `c-race*`, `dsp1state` | `dsp1raster` |
| no chip | `c-field*`, `c-cave*`, `c-battle*`, `c-run*`, `opttest-*`, `opt*`, `spckeyon`, `sramexec` | all others |

### How to compare them

`sh cores/frog2000-snes/test/rows.sh` compares the new core with the former one in this way. Of the bytes that go to 2132 it sees in the former core only the colours that reach the screen; each of them must come in the row of the new core, in the same order.

**Never picture 100 with picture 100.** Two right cores are not equally fast, above all with a chip: in the former core a Super FX job takes no time. So one shows a picture sooner, or twice. The checker runs every program of the left column a second time on a slower machine (every instruction of the main processor takes two cycles more, the Super FX does three quarters and the SA-1 two thirds of the work in the same time). What is in this table was the same both times (count, the first 1,000 pictures, no button pressed):

| Programs | What two right cores have in common |
|---|---|
| `c-*`, `sa1lock-*`, `opttest-*`, `opt*` | The row of different pictures: leave out every picture that is like the one before, then compare the rows. The first three may show only how the screen is switched on. Press nothing: a button counts from the moment at which it comes. |
| `gsustate`, `gsuslice`, `gsuprefix`, `gsu-alu`, `dsp1state`, `spckeyon`, `sramexec` | The row of bytes that the program writes to 2132, without those that change nothing there. These programs show a running sum as a colour and go on as fast as they can, some of them many times in a picture. So the pictures differ, and that is right. |
| `sa1idle` | Nothing but that the colours go on changing for ever. They count how often an access of one processor fell between two of the other. |

- **Super FX:** the checker also works out every instruction a second time, from the opcode tables of Fullsnes. Every result in the programs of the left column is the same both ways (count), so there the former core is a good measure.
- **DSP-1:** the checker looks only at how a program speaks to the chip, not at the numbers that come back. `c-race*` and `dsp1state` add up what the chip gives, so one other last digit changes everything after it. The place where the first DSP-1 gets command 28 wrong does not matter in `c-race*`: it calls the command, but does not use the result.
- **Memory that nobody has set:** `opttest-*`, `opt*` and `sramexec` read work RAM or picture registers that nobody has set after power-on. Two right cores that fill their memory in another way may differ there. No other program on the left does that.
- **Two things that the descriptions leave open:** whether the Super FX waits when a program reads its RAM right after a write (Fullsnes does not know), and whether the ROM is there again in the lower half of the banks 00 to 3F (Fullsnes: yes, SnesLab: no). No program on the left asks for either.

### Why the others are no measure

They compare two ways of the same core. Another core may show something else there and be right:

- Most of them write to picture memory while the picture is on: `flushdefer-*`, `fixedcolour-*`, `fixcol`, `winseg*`, `vramdma*`, `dmaedge-*`, `waitloop-*`, `rtotest`, `ppumix*`, `journal*`.
- `cputorture-*`, `fuzz-*` and `gsu-fuzz` are random code. The first two also read work RAM that nobody has written, and addresses where nothing answers. `fuzz-*` shows at which instruction an interrupt came, so there every cycle counts. `cputorture-*` calculates in decimal mode with the digits A to F, which the descriptions leave open.
- `spcfuzz-*` and `spc` show a sum of what stood in the sound ports at the moment of each read, so there every cycle of both processors counts. In `spcfuzz-*v2` the sound processor stops for good after a while, and from then on the former core shows random numbers.
- `cputorture-*` and `spcsync-*` show nothing, neither a picture nor a sound. They are for comparing two traces.
- `gsustale` relies on what the chip happens to keep between two jobs, `gsu-span` changes its own code while it runs.
- `dsp1raster` uses the raster command of the DSP-1 (0A). It gives the matrix of one line after another. Nothing that is public says how the lines follow each other, or what ends them. So this program can only say whether a core does the same as the former one. The new core does ([dsp1.md](../cores/frog2000-snes/chips/dsp1.md)).
- `speedhack` uses two opcodes that do something else on a console: DB stops the processor until a reset, 42 does nothing.

## What not to compare with the former core

- **Time with a chip.** A Super FX job, a command of the DSP-1 or of the Cx4 and an SA-1 DMA are over at once there; so games show new pictures sooner and load faster. For a few games it makes exceptions.
- **The time of the main processor.** It is too fast there: many games start 1 to 10 % earlier than in the new core. `cores/frog2000-snes/README.md` has the reasons.
- **The speed of the SA-1.** In the same test loop it did 36,000 rounds a picture while the main processor worked, 3,200 while it asked a register, and 800 while it was in WAI (count). The real chip does about 15,000 while the main processor is in WAI, and about half of that while both run from ROM (worked out from the tables of cycles and speeds).
- **SA-1 details** (seen with test programs): no timer; no NMI to the SA-1; the hold bits in 2200 do not stop it; the bit reader counts bit 0 of its address, finds no ROM in banks 40 to 7F, and keeps 2258 when the address is written; 230E gives 1; write protection and sides of registers are ignored; −7 / 2 leaves the remainder FFFF instead of 1, and a division by zero gives 0 and 0; the overflow flag comes each time the running sum changes its sign (by the description only when the sum leaves its 40 bits); its DMA reaches only the lower half of the internal memory; the 4-bit view through 6000 has all blocks but the first at a wrong place; the NMI vector for the main processor listens to bit 5 instead of 4.
- **Super FX details** (seen with a test program): the version register gives 0; STOP does not set the flag in 3031 while the interrupt is masked; dots are in the RAM at once, so a program that forgets RPIX before STOP looks right; code that the main processor writes to 3100 to 32FF is not run; code that was changed in the cartridge RAM counts at once, so a program that forgets to empty the cache looks right; GO = 0 does not set the cache base to 0; a job starts only if RON and RAN are both set, even if it needs only one of them; with 256 colours the colours 10 and 30 are left out, as if they were colour 0; with 4 colours, colour 4 is drawn as colour 0 and not left out; RPIX puts its dot into R0 even if TO names another register, and does not set S and Z; ALT1, ALT2 or ALT3 between WITH and TO or FROM makes a prefix again out of what should be a MOVE.
- **The clock S-RTC** never answers, and **Metal Combat's battery memory** does not reach the save file. Both seen with a test program; both are faults of the former core (issue 125).
- **Games with a DSP-3, ST011 or ST018.** We have none of them and never ran one. Do not take the former core as a measure there.
- **Games that it knows by name.** It changes the time of some games by their title, or by the game code in the header (FFB2 to FFB5). If a game differs without a reason, change both and run it in the former core again. Some games then lose sound (`cores/frog2000-snes/README.md`), and Mega Man X2 and X3 their Cx4.
- **Sound and pictures**, besides what `cores/frog2000-snes/README.md` lists. Do not compare the sound sample by sample, only starts of notes and loudness: the music there is about 1.6 % slower (worked out, not measured), and very high notes are up to 9 dB louder (issue 67). Pictures differ with mosaic and a window, mosaic in mode 7, direct colour while fading, and 512 dots by 2133 bit 3 (seen with small test programs). Follow the description.

## Testing: what we would do again

- **A planted mistake for each test**, and rules for them: one that changes nothing or does not build is an error, a list of programs that got shorter is an error, a test of a chip must prove that the chip ran, and a test that ends by its time limit has found nothing.
- **Random programs must do what games do.** Fully random registers mostly make pictures that take the slow way, so the fast ways stay untested. Half of random writes to memory must aim at what is in use.
- **Test what ships.** A build with a trace is another program.
- **Keep the line about slow pictures** that the player writes into its log. Real play finds what no set of scenes has.
