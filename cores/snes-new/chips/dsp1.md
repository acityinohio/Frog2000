# DSP-1 (issue 129)

`dsp1.c` is the DSP-1, also as 1A and 1B: a small processor of NEC in about 17 cartridges, among them Super Mario Kart and Pilotwings. The game sends the number of a command and some numbers, and gets results: products, turned points, the road of mode 7. The player needs nothing but the game. The program inside the real chip is not ours to give, so its commands are rebuilt here.

## Where it comes from

1. [Fullsnes](https://problemkaputt.de/fullsnes.htm): where the chip lies, its two ports, 80 behind a finished command.
2. [SnesLab](https://sneslab.net/wiki/DSP1): which numbers go in and come out, and the time of a whole command.
3. **Measuring.** Neither says how the numbers are scaled and cut. A small program of our own sent commands to the present core, which was run and not read (rule 4 of issue 37), and the formulas were worked out from its answers. Two short lists were found this way, too, and not taken from a file: 13 roots that are one lower than a rounded root, and 16 limits for the angle of the view. This version was complete, and is a commit of its own, before the next source was opened.
4. Nintendo's "SNES Development Manual", book II, section 3, which the owner of the project decided to use. Only facts were taken: the time after each single number, and what command 0E means. Its formulas agree with what was measured. No text, table or example of it is in the repository, only the times as numbers.

No source of an emulator, and no program or table out of the chip.

## Where it differs from the present core, and why

| What | New | Present core | Why |
|---|---|---|---|
| Time | the chip is busy after each number, as long as the manual says | always ready | Super Mario Kart has a large table calculated at the start, so its logo comes at picture 144 instead of 125 |
| Status | 84 when it waits for a command, 80 for a number, 90 between two bytes, bit 7 off while busy | always 80 | Fullsnes |
| Behind the last answer | 80 | FF | Fullsnes |
| 0E, the second number | plus the sine | minus | The manual: 0E gives the place on the ground that the screen shows at a point. With minus, 06 does not lead back to the point and the road of 0A has another place there, up to some hundred units away, but for a view to the north or the south. With plus all three agree. Not checked on a console |
| 17, 1F, 37, 3F | give one 0 | | give out the table of the chip, which we do not have. No game is known to ask for it |

28 has the mistake of the first version, as in the present core: the length is cut to a multiple of 16 when the largest number lies in one certain range. SnesLab says that the 1B does not have it. Which cartridge has which version is not in its header.

## Tests

`sh test/dsp1.sh` (`MUTANTS=1`: 33 small mistakes, all of them found):

- by itself: ports, places on each kind of board, times, states at any byte, and that 06, 0A and 0E mean the same view
- random questions, asked again by a program for the 65816 in the present core and in this one, built for the console's processor (qemu)

**On a computer, not on a console:**

| What | Result |
|---|---|
| 220,000 questions to all commands but 17 and its like, the present core beside this one (before the change of 0E) | all answers the same |
| 79,000 different questions that Super Mario Kart asked in menus and a race | all the same |
| Super Mario Kart, 2,200 pictures with buttons pressed, the core for the console's processor (qemu) beside the simple one | the same bytes |
| Super Mario Kart without buttons, with a chip that needs no time | 1,980 pictures the same as in the present core; then a race begins, see below |

In that race three things differ, none of them the chip:

- The map is filled up with tile 0 outside. Here each dot has the colour that this tile has at its place, as described; in the present core not.
- The large place number is drawn with windows. Both edges belong to a window (Fullsnes), so 225 to 229 are five dots; the present core draws six.
- While the picture fades in, the number is up to one step of 32 lighter or darker: here the light is added first and the sum is dimmed.

No other game with the chip was tried.
