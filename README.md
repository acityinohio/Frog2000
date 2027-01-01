# Frog2000

Frog2000 is an opinionated fork of [frog2k-linux](https://github.com/axgdev/frog2k-linux)
for the Data Frog SF2000. It turns the console into one thing: an optimized and
streamlined way to play Game Boy, Game Boy Color, Game Boy Advance, NES,
Super NES, Genesis / Mega Drive, Master System, Game Gear and PC Engine games.

<p>
<img src="docs/images/start.png" width="320" alt="Start screen: a frog, the name Frog2000 and six small consoles">
<img src="docs/images/systems.png" width="320" alt="A list of six systems">
<br>
<img src="docs/images/games.png" width="320" alt="A list of games with box art">
<img src="docs/images/pause.png" width="320" alt="The pause menu with save slot 2 and a picture of the saved state">
</p>

*Drawn by the real menu code. The games, the box and the game scene are made up
for this page.*

**This is a separate project.** The authors of frog2k-linux did not make it and do
not support it. Without their work there would be no Frog2000: thank you. If
something in Frog2000 does not work, please open an issue here, not there.

## Origin Story

I bought three Data Frog SF2000s for my kids two years ago, assuming they’d work out of the box for any of the classic games I cared about. They sort-of worked, but really struggled with SNES and GBA. They promptly gathered dust for some time, until I realized we live in an age of miracles and hyper-optimized software on esoteric hardware targets is now trivial with AI. Does it make economic sense to spend the equivalent of thousands of dollars of Opus and Fable tokens to make a streamlined OS and Super Nintendo playable on $30 devices when I could have simply spent a little more to buy more powerful hardware? Maybe. But I’m not an economist, I’m a tinkerer who vaguely recollects the sunk cost fallacy.

(The rest below is mostly AI generated — there is much work to be done on optimizing other emulators so feel free to point your agents at some of the work if you’d like)

## Goals

1. **One good set-up instead of settings.** There is no menu for screen, sound or
   emulators. If something needs a setting to be good, it is not finished.
2. **Speed.** Measured on the console where possible, and in a simulator
   checked against the console where not.
3. **The same picture and sound.** A change that makes an emulator faster must give
   every frame the same pixels and the same sound as before. Tests compare them with
   the original emulators, and our own two emulators with a simple version of
   themselves that is easier to check. (The few wanted differences are listed
   [below](#emulators).)
4. **Saves that are safe at any moment.** The console has a plain power switch and
   people use it. A cut must never damage a save.
5. **Only this console.** Every choice is made for the SF2000's processor, memory,
   screen and speaker.

## Not goals

- Settings, themes, filters, cheats, fast-forward, rewind.
- Many emulators for one system, or as many systems as possible.
- Other consoles in this repository. A fork is welcome.
- Games. There are none here, on the card or in the issues, and no links to them.

## The OS

- Starts into the list of your systems. About 5 seconds are the console and Linux
  starting, then the start screen shows for 2 seconds.
- Shows proper game titles, whatever the file is called, and [box art](#box-art) if you add it.
- Reads plain and zipped games from one folder per system.
- Start + Select opens a menu in the game: save state, load state, quit. Every
  game has four save slots, each with a small picture. After saving, the menu
  stays open and shows the new picture; B goes back to the game.
- Writes the game's own battery save about a second after the game saves, while the
  game goes on.
- Sends the screen one picture for every frame of the game and hides the slanted
  tear this screen normally shows.
- Shows a warning at low battery. When it is nearly empty it stops writing to the
  card, so that a sudden end cannot hurt a save.

## Compared with the stock firmware

What we know about the stock firmware comes from the community's
[notes on the SF2000](https://github.com/vonmillhausen/sf2000), and the 49
pictures a second from our own measurement. We have not tested the stock firmware
game by game.

| | Frog2000 | Stock firmware |
|---|---|---|
| Super NES speed | see [the numbers](#speed) | an older version of Snes9x; the notes call Super NES and GBA speed hit-or-miss |
| Pictures a second | the game's own rate, about 60 | about 49, so about 11 of 60 are never shown |
| Tearing | hidden in 60 Hz games on the console we tested | visible, according to the notes |
| Picture shape | Game Boy and GBA keep their shape, the others fill the 4:3 screen | everything stretched to the full screen |
| Sound | both channels mixed for the one speaker, the high tones of NES, Super NES and Sega games kept, loud peaks held back, amplifier off in silence | only the left channel is heard |
| Saves made in the game | kept, with the copy before | not reliable for most systems, according to the notes; save states work |
| Save states | four slots with pictures; the older copy is kept until the new one is written | four slots with pictures |
| Power switch during a save | tested with hundreds of power cuts in a simulated console | unknown |
| Titles and art | names found from the game itself; an optional art pack or your own pictures | file names; a picture when the game is packed in the stock firmware's own file type |
| Source code | open | closed |
| Arcade games | **no** | yes |
| TV output | **no** | yes, PAL and NTSC |
| Wireless second player | **no** | yes |
| Favourites, history, search | **no** | yes |
| Button mapping, themes, menu languages | **no**, English only | yes |
| Games included | **no** | yes, thousands |

If you want one of the things in the lower half, keep the stock card. You can also
own two cards and swap them: Frog2000 changes nothing inside the console.

## Speed

Measured on one SF2000 on 31 December 2026 with Super NES games, as fast as the console
can run them. The numbers are milliseconds for one picture, the mean, so less is better. At
normal speed a picture has 16.6 ms; what is left is room for busy scenes. Release 1.0 had
Snes9x 2005 with our changes, which had made it much faster. Now the emulator is
[our own](cores/frog2000-snes/README.md).

| Super NES | Release 1.0 | Now |
|---|--:|--:|
| 46 games, the first 20 seconds from power-on | 6.3 | 3.1 |
| Final Fantasy III, a fight | 9.5 | 4.5 |
| Super Metroid, the landing | 10.3 | 6.3 |
| Star Fox, the training | 10.4 | 8.2 |
| Star Fox, over the city | 11.1 | 9.4 |
| Super Mario RPG, Bowser's Keep | 12.4 | 8.2 |
| Super Mario Kart, a race | 11.5 | 9.5 |
| Yoshi's Island, a cave | 11.8 | 10.0 |

How to read this:

- The scenes begin in the middle of play, for both emulators at the same place and with the same
  buttons. More of them are in the [README of the emulator](cores/frog2000-snes/README.md#scenes-that-are-played).
- In the first row the new emulator is faster in all 46 games. Each of the 55,200 pictures was
  the same as one that a computer had worked out before.
- It is an average. The slowest hundredth of the pictures became a little slower in three of the
  46 games: 10.7 ms and not 9.2 in Castlevania: Dracula X, 9.7 and not 9.1 in Donkey Kong
  Country 2, 16.4 and not 15.1 in Star Fox.
- At normal speed, with sound, on the same console: 4 of 2,406 pictures came late in the
  training of Star Fox, and 52 in the flight over the city. With release 1.0 it was 42 of 2,399, and 291.
- Computed by the model of the console, not measured: in 110,400 pictures of the 46 games, with
  buttons pressed, 2 of 10,000 need more time than a picture has. With release 1.0 it was 25.
- Where it began: Snes9x 2005 as frog2k-linux builds it ran Star Fox at 73 % of full speed, Super
  Mario Kart at 77, Yoshi's Island at 84, Super Mario RPG at 91, Donkey Kong Country 2 at 144
  and Super Metroid at 252 %. That was measured on the same console, but earlier and in
  another way: title screens and demos, 30 seconds from the tenth second after power-on,
  with no button pressed. So do not compare it with the table.
- The stock firmware uses an older version of Snes9x. We never benchmarked it, so there is no
  number for it here.

**Genesis, Master System and Game Gear** now have an emulator of our own, too
([frog2000-genesis](cores/frog2000-genesis/README.md)). Before, it was PicoDrive with our changes.
<!-- NUMBERS: put a table measured on a console here, as for the Super NES, and take the word "computed" away -->
**No console has run it yet.** These numbers are computed by the model of the console, not
measured: milliseconds for one picture of the emulator alone, in 81 scenes of play from 40 games,
60 pictures of each.

| Genesis, Master System, Game Gear, by the model | PicoDrive | Now |
|---|--:|--:|
| Mean of all scenes | 8.3 | 3.3 |
| Slowest scene | 11.9 | 5.4 |
| Slowest single picture | 16.0 | 7.8 |

The same games from power on, with logos, titles and loading, 2,400 pictures of each: 6.6 with
PicoDrive and 2.4 now in the mean, and the slowest picture now takes 9.0. For our Super NES emulator
the console needed 0.87 of what this model says in the mean, and 0.51 to 1.28 in single scenes.

## Emulators

| System | Emulator | Files | Where to put them |
|---|---|---|---|
| Game Boy | Gambatte | `.gb` | `/rom/gb` |
| Game Boy Color | Gambatte | `.gbc` `.gb` `.cgb` | `/rom/gbc` |
| Game Boy Advance | gpSP multicore | `.gba` | `/rom/gba` |
| NES | QuickNES | `.nes` | `/rom/nes` |
| Super NES | [our own](cores/frog2000-snes/README.md) | `.sfc` `.smc` | `/rom/snes` |
| Genesis / Mega Drive | [our own](cores/frog2000-genesis/README.md) | `.gen` `.md` `.bin` `.smd` | `/rom/genesis` |
| Master System | the same | `.sms` | `/rom/sms` |
| Game Gear | the same | `.gg` `.sms` | `/rom/gg` |
| PC Engine / TurboGrafx-16 | Beetle PCE Fast | `.pce` | `/rom/pce` |

`.zip` works everywhere, `.7z` and `.rar` do not. No BIOS file is needed.

The wanted differences from the original emulators: sound is made in mono for Game
Boy and at 32 kHz for the NES, because the console has one
speaker; gpSP starts without its splash screen, keeps its sound clock running
when a game is silent and plays sampled sound at its full level, and with it Super Mario
Advance runs, which stops in the original.

The Super NES emulator has no original. It is written only from descriptions of the console and
from tests. In two things it is unlike the console on purpose: the chip in Star Fox works eight times as
fast, which gives the game the pace that it had in release 1.0, and the sound is
brighter, because it joins two samples with a straight line and not with the console's curve. It knows
the chips Super FX, SA-1, DSP-1, Cx4, OBC1, S-RTC, S-DD1 and SPC7110. Nobody has tried the last
four with a game yet; seven games have them. Games with the chips DSP-2, DSP-3, DSP-4,
ST010, ST011 or ST018 do not start: Dungeon Master, SD Gundam GX, Top Gear 3000, F1 ROC II and
two games of shogi.

The emulator for Genesis, Master System and Game Gear has no original either and is written in the
same way. It was compared with PicoDrive, which played these games before. Two kinds of Genesis
games do not start, and the menu says "Could not load this game": Virtua Racing, which has a
processor of its own in the cartridge, and games for the add-on 32X, like its After Burner. Games on
CD never ran here. Games that know the pad with six buttons, like Street Fighter II, get one: L, X
and R are its X, Y and Z, and Y, B and A are A, B and C as in every Genesis game. Master System
games play without the extra FM sound that only Japanese consoles had, and that was so before. What
else is left out is in
[facts/machine.md](cores/frog2000-genesis/facts/machine.md#what-the-core-leaves-out).

## Installing

You need a micro SD card formatted as FAT32 and a card reader.

1. **Copy the card that came with the console to your computer.** The stock firmware
   on it (`/bios/bisrv.asd`) is your way back, and we cannot give it to you.
2. Unzip `Frog2000-sdcard.zip` onto the top level of the card. `/bios` must
   hold only the one file `BISRV.ASD`.
3. Make a folder `rom` and in it `gb`, `gbc`, `gba`, `nes`, `snes`, `genesis`, `sms`, `gg`,
   `pce`, as you need them. Put your own games there.
4. Put the card into the console and switch it on.

The card file is on the [releases page](../../releases). You can also
[build it](#building) yourself.

The full guide, with updating (on a Mac do not drag folders in Finder: it deletes
what was in them), box art, coming from frog2k-linux and going back:
[docs/install.md](docs/install.md).

## Box art

The menu can show a picture for each game. The card comes without any, because the
rights in them are not ours. There are two ways to add them, and you can use both; your own
picture wins.

- **Your own pictures.** Make a folder `art` inside the folder of the system and put a
  `.png` or `.jpg` in it that has the same name as the game's file. The picture for
  `/rom/snes/My Game.sfc` is `/rom/snes/art/My Game.png`. The menu fits it into
  144 x 192 pixels; the file can have up to 4 MB and about 2 million pixels. This also works for
  hacks, translations and homebrew.
- **An art pack for the known games.** A script in this repository makes it from the
  [libretro-thumbnails](https://github.com/libretro-thumbnails) collection: box art, or the
  title screen where there is no box, about 15,500 pictures for all nine systems.

  ```sh
  tools/artpack/build.sh      # build/out/Frog2000-artpack.zip, about 170 MB
  ```

  It runs on Linux and needs `git`, Python 3 with Pillow (`python3-pil`) and an internet
  connection, but not the rest of the build. It takes several minutes, and for some of them it
  prints nothing. Unzip the file over a card that has Frog2000 on
  it, in the same way as the system itself. Updates leave it there; to remove it, delete
  `/system/art`.

A game gets its picture from the pack by its content or its name, so the file may be called
almost anything. Hacks and translations have none. More in
[docs/install.md](docs/install.md#box-art) and [tools/artpack/README.md](tools/artpack/README.md).

## Status and known limits

Frog2000 works from the start screen to the last save, but it has been tested on one
console only. Other batches of the SF2000 may differ; a report from yours helps, good
or bad.

- The heaviest scenes of a few Super NES games, like Star Fox, and of some GBA games can still
  drop frames. The game and its sound go on; up to two pictures in a row are left out.
- The emulators for Super NES and for Genesis, Master System and Game Gear are new. **They cannot
  load save states that the emulators before them made,** which release 1.0 had for all four
  systems: the slot shows as empty, and the old file stays until you save there. What the games save
  by themselves works as before.
- The one for Genesis, Master System and Game Gear has not run on a console yet, only on computers
  and in the simulated console. Its sound is somewhat louder than before, on Master System and Game
  Gear the most.
- Once a Super NES game stayed on the menu's "Loading" page until the console was switched off.
  Then the same game started. That was one of about 140 starts on a console; 100 of them were a
  test that starts games one after the other, and none of those stopped. We do not know the
  cause ([issue 164](../../issues/164)).
- European games that run at 50 Hz use the plain screen mode: 49 pictures a second,
  with the tear.
- On Master System and Game Gear light guns, paddles and the 3D glasses do not work, and a
  few Game Gear baseball games cannot keep their own saves; save states work.
- PC Engine is new too. Two games have been played on a console and ran well. The one
  that was logged, a shooter, kept full speed for three minutes: 8 of 10,919 frames were
  late, none was left out, and the sound had no gap. By the simulator the heaviest free
  programs only just fit.
  Only games on cards (HuCards) work, not those on CD and not those for the SuperGrafx.
  Games with a wide picture (more than 320 points in a line) show the tear, the others do
  not.
- After a long game whose background never changes, a faint trace of it can stay on the
  screen for a while, also in the menu and the next game. On our console it was still there after
  switching off and on, so it is in the screen and not in the software. It faded while a game
  with more movement ran; such games probably leave none.
- The battery levels are from the community's scale and not checked with a meter.
- The drawing chip used to stop now and then in the middle of long work. We do not know
  why. The player now gives it short pieces, and it has not stopped since on our console. If
  it does, the player notices within 40 ms and goes on.
- Not supported: TV output, the stick, a wireless pad, two players.

What is planned or open is in the [issues](../../issues).

## How it got here

It began as a benchmark. frog2k-linux had put Linux on this console, and we wanted
to know which emulator runs how fast on it. The numbers led to a report: what
the time goes into, and what a system would look like that does nothing but play
games. That system had the working name FrogOS. Now it is Frog2000, with a
nod to an operating system from the year 2000.

What made the difference, in order:

- **Measure on the console.** A benchmark on the card timed every frame and took
  checksums of picture and sound.
- **A model of the processor.** The two small caches decide more about speed
  than the number of instructions. From the console's numbers came a formula that
  predicts a frame's time from counts taken in an emulated processor, within
  about 3 % on the runs it was made from.
- **A simulated SF2000.** frog2k's QEMU board learned the console's screen timing, sound
  chip, slow cards and faults. Hundreds of checks run there before a card goes into
  a real console.
- **One rule: every frame's picture and sound stay identical.** It allows
  large changes, because a mistake shows at once.
- **Generated code.** The code for the Super NES's main processor is written by a
  generator. The programs of the Super FX chip in Star Fox and Yoshi's Island become
  code of the console's own processor while they run. Tests compare both with the simple version.
- **A new way to draw Super NES lines**, tile by tile into finished pixels, and only
  what changed.
- **The sound driver.** Hiss, distortion and a stuck loop of old sound went
  away one after the other, each with a recording from a real console as the judge.
- **The slanted tear.** The screen redraws itself column by column, about 59
  times a second, while the console writes its memory row by row. Frog2000 asks the
  screen where it is and puts every picture together so that the seam falls
  between two equal halves.
- **Power cuts.** The simulated console is switched off at every moment of a save,
  and then the card is checked.
- **Emulators of our own,** made for this processor: first for the Super NES, then for Genesis,
  Master System and Game Gear. Each began as a
  simple version that is easy to check, then came a fast one that must give the same.

Frog2000 was built with AI coding agents, directed by its owner, who tested each
round on real hardware. [AGENTS.md](AGENTS.md) has what an agent (or a person in
a hurry) needs to know to work on it.

## Building

On a 64-bit Linux computer, with about 4 GB of free space:

```sh
tools/fetch.sh          # downloads the pinned sources, about 0.9 GB
tools/build-card.sh     # build/out/Frog2000-sdcard.zip
```

The second step takes about 20 minutes on four cores. [AGENTS.md](AGENTS.md) lists
the packages it needs, [CONTRIBUTING.md](CONTRIBUTING.md) says how to
help, [docs/design.md](docs/design.md) how it works, [docs/hardware.md](docs/hardware.md)
what we learned about the console, [docs/testing.md](docs/testing.md) how it is tested.

## Licences

Our own code, with the emulators for Super NES and for Genesis, Master System and Game Gear, is
under the [MIT licence](LICENSE). The other emulators, Linux and the libraries keep their own;
[THIRD_PARTY.md](THIRD_PARTY.md) has the list.

**Whoever passes a card on must also offer its complete source code:** the GPL asks for it.
`tools/source-bundle.sh` makes the archive. **An older card may not be sold, and neither may a
console with one in it,** if `frog2000-picodrive` or `frog2000-snes9x2005` is in its folder
`/system/cores`, as in release 1.0: the licences of PicoDrive and Snes9x allow only non-commercial
use. Nothing on a card that is built from here now has such a licence, as far as we know.

## Thanks

- **axgdev** for [frog2k-linux](https://github.com/axgdev/frog2k-linux), its
  [frontend](https://github.com/axgdev/frog2k-linux-frontend), from which our player
  began, its toolchain and its QEMU board.
- The authors of **Gambatte**, **gpSP** and gpSP multicore, **QuickNES** (and Nes_Emu),
  and **Mednafen** with Beetle PCE Fast, and
  [libretro](https://www.libretro.com), whose versions of them we use.
- The authors of **Snes9x** and Snes9x 2005 and of **PicoDrive**, which played the games of Super
  NES and of Genesis, Master System and Game Gear on the first cards. Our own emulators are still
  compared with them.
- Everybody who wrote down how the Super NES works or made tests for it: Fullsnes, the Super Famicom
  Development Wiki, SnesLab, SingleStepTests and PeterLemon. The [README of the
  emulator](cores/frog2000-snes/README.md#sources) has the list. And the same for Genesis, Master
  System and Game Gear: Plutiedev, SMS Power, SpritesMind, SingleStepTests and many more, named at
  the top of each sheet in [cores/frog2000-genesis/facts](cores/frog2000-genesis/facts/machine.md).
- **No-Intro** and the libretro database for the game titles, and libretro-thumbnails
  for the pictures the art pack tool fetches.
- **Linux**, **uClibc-ng**, **GCC** and **QEMU**.
- **stb_image** by Sean Barrett and the **Spleen** fonts by Frederic Cambus.
- The SF2000 community, and vonmillhausen's notes above all, for what is known about
  this console.
- The authors of the free homebrew games and test programs we test with; the list is in
  [bench/homebrew-roms/LICENSES.txt](bench/homebrew-roms/LICENSES.txt).
