# DSP-1 (issue 129)

`dsp1.c` is the DSP-1, also as 1A and 1B: a small processor of NEC in about 17 cartridges, among them Super Mario Kart and Pilotwings. The game sends the number of a command and some numbers, and gets results: products, turned points, the road of mode 7. The player needs nothing but the game. The program inside the real chip is not ours to give, so its commands are rebuilt here.

## Where it comes from

1. [Fullsnes](https://problemkaputt.de/fullsnes.htm): where the chip lies, its two ports, 80 behind a finished command.
2. [SnesLab](https://sneslab.net/wiki/DSP1): which numbers go in and come out, and the time of a whole command.
3. **Measuring.** Neither says how the numbers are scaled and cut. A small program of our own sent commands to the former core (Snes9x 2005, on the card up to release 1.0), which was run and not read (rule 4 of issue 37), and the formulas were worked out from its answers. Two short lists were found this way, too, and not taken from a file: 13 roots that are one lower than a rounded root, and 16 limits for the angle of the view. This version was complete, and is a commit of its own, before the next source was opened.
4. Nintendo's "SNES Development Manual", book II, section 3, which the owner of the project decided to use. Only facts were taken: the time after each single number, and what command 0E means. No text, table or example of it is in the repository, only the times as numbers.

The formulas of the manual and the measured ones agree for 00, 04, 08, 0C, 10, 14, 18 and 28. For 01 the manual names the first two axes the other way round, for 1C also the order and the direction of the turns, and it says that the angle 0 of 02 looks along the first axis, where the former core looks along the second. The measured way was kept there: the games run with it in the former core. None of it was checked on a console.

No source of an emulator, and no program or table out of the chip.

## Where it differs from the former core, and why

| What | This core | Former core | Why |
|---|---|---|---|
| Time | the chip is busy after each number, as long as the manual says | always ready | Super Mario Kart has a large table calculated at the start, so its logo comes at picture 144 instead of 125 |
| Status | 84 when it waits for a command, 80 for a number, 90 between two bytes, bit 7 off while busy | always 80 | Fullsnes |
| Behind the last answer | 80 | FF | Fullsnes |
| 0E, the second number | plus the sine | minus | The manual: 0E gives the place on the ground that the screen shows at a point. With minus, 06 does not lead back to the point and the road of 0A has another place there, but for a view along the second axis: by some hundred to more than a thousand units, near the horizon by much more. With plus all three agree in every direction. Not checked on a console |
| 17, 1F, 37, 3F | give one 0 | | give out the table of the chip, which we do not have. No game is known to ask for it |

28 has the mistake of the first version, as in the former core: for lengths between about 5,793 and 8,191 the lowest bits of the sum of the squares are lost before the root is taken, so the answer is up to 4 too small. SnesLab says that the 1B does not have it. Which cartridge has which version is not in its header.

## Tests

`sh test/dsp1.sh` (`MUTANTS=1`: 39 small mistakes, all of them found):

- by itself: ports, places on each kind of board, the time after each number, states at any byte, a reset in the middle, and that 06, 0A and 0E mean the same view
- random questions, half of them with a view as in a game, asked again by a program for the 65816 in the former core and in this one, built for the console's processor (qemu). `LONG=1`: 220,000 more, in the former core. The second number of 0E is not compared there

**On a computer, not on a console:**

| What | Result |
|---|---|
| 220,000 questions to all commands but 17 and its like, the former core beside this one, without the second number of 0E | all answers the same |
| 79,000 different questions that Super Mario Kart asked in menus and a race | all the same |
| Super Mario Kart, 2,000 pictures with buttons pressed, the core for the console's processor (qemu) beside the simple one | the same bytes |
| Super Mario Kart without buttons, with a chip that needs no time | 1,980 pictures the same as in the former core; then a race begins, see below |
| `c-race1`, `c-race2`: our own road of mode 7, 1,000 pictures, the row of different pictures | from the second on all the same as in the former core (494 and 599 of them); 12 dots of the first differ, see below |
| `dsp1state`, `dsp1raster`: our own programs that show a running sum of the answers as a colour | each colour that the former core shows in 1,000 and 600 pictures (20,824 and 5,755 one after another) is written here, too, in the same order |

In that race three things differ, none of them the chip:

- The map is filled up with tile 0 outside. Here each dot has the colour that this tile has at its place, as described; in the former core not.
- The large place number is drawn with windows. Both edges belong to a window (Fullsnes), so 225 to 229 are five dots; the former core draws six.
- While the picture fades in, the number is up to one step of 32 lighter or darker: here the light is added first and the sum is dimmed.

In the first picture of `c-race1` and `c-race2` everything outside a window from 0 to 255 is cut off. That is nothing, because both edges belong to it. The former core cuts off dot 0 in 12 lines.

[docs/snes-lessons.md](../../../docs/snes-lessons.md) says how to get our own programs and how to compare them. `sh test/rows.sh` compares them once they are there, `dsp1raster` only if it is named. Together they use the commands 01, 02, 04, 06, 0A (only `dsp1raster`), 0C, 0D and 28, and 11, 1D, 21 and 2D, but not 0E. No console has run them.

No other game with the chip was tried.
