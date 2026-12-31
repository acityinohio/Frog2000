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
3. **The same picture and sound as the original emulators.** A change that makes a
   core faster must give every frame the same pixels and the same sound as
   before. Tests compare them. (The few wanted differences are listed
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
| Super NES speed | see [the numbers](#speed) | an older version of the same emulator; the notes call Super NES and GBA speed hit-or-miss |
| Pictures a second | the game's own rate, about 60 | about 49, so about 11 of 60 are never shown |
| Tearing | hidden in 60 Hz games on the console we tested | visible, according to the notes |
| Picture shape | Game Boy and GBA keep their shape, the others fill the 4:3 screen | everything stretched to the full screen |
| Sound | both channels mixed for the one speaker, the high tones of NES and Sega games kept, loud peaks held back, amplifier off in silence | only the left channel is heard |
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

Measured on one SF2000 with the first minute of real games, as fast as the
console can run them. 100 % is full speed; more is room for busy scenes. The right
column is from 28 December 2026, the left one is older.

| Game | Snes9x 2005 as frog2k-linux builds it | Frog2000 |
|---|--:|--:|
| Star Fox | 73 % | 171 % |
| Super Mario Kart | 77 % | 157 % |
| Yoshi's Island | 84 % | 164 % |
| Super Mario RPG | 91 % | 150 % |
| Donkey Kong Country 2 | 144 % | 218 % |
| Super Metroid | 252 % | 301 % |

How to read this:

- Each number is the average of 1,800 frames (30 seconds) from the tenth second
  after power-on, with no button pressed: title screens and demos, not play.
- Both columns ran the same games with the same settings. When the table was first made, both
  also gave the same checksums of picture and sound. Since then a few faults of the
  emulator were repaired on purpose, and the checksums were not compared again.
- It is an average. In the same run 82 of the 1,800 frames of Star Fox and 16 of Super
  Mario RPG took longer than the 16.7 ms that a frame has, 2 of Yoshi's Island, and none of
  the other three. In play the pictures of such frames can be left out.
- The left column ran in a test program that does not draw on the screen. The
  right column ran in the real player, which does more work. So the
  comparison is, if anything, unkind to Frog2000.
- With a later card the same console played all six games at normal speed with
  picture and sound, four of them from save states in the middle of play: 100 %
  in all six.
- An earlier build of Frog2000 had 161, 152, 144, 138, 189 and 308 % in the same order. So
  five games became faster, Yoshi's Island and Donkey Kong Country 2 the most, and Super
  Metroid 2 % slower.
- In the simulator, over 97 scenes from about 40 games, 1 frame in 29,100 is late; it was 898.
- The stock firmware uses an older version of the same emulator. We never
  benchmarked the stock firmware itself, so there is no number for it here.

## Emulators

| System | Emulator | Files | Where to put them |
|---|---|---|---|
| Game Boy | Gambatte | `.gb` | `/rom/gb` |
| Game Boy Color | Gambatte | `.gbc` `.gb` `.cgb` | `/rom/gbc` |
| Game Boy Advance | gpSP multicore | `.gba` | `/rom/gba` |
| NES | QuickNES | `.nes` | `/rom/nes` |
| Super NES | Snes9x 2005 | `.sfc` `.smc` | `/rom/snes` |
| Genesis / Mega Drive | PicoDrive | `.gen` `.md` `.bin` `.smd` | `/rom/genesis` |
| Master System | PicoDrive | `.sms` | `/rom/sms` |
| Game Gear | PicoDrive | `.gg` `.sms` | `/rom/gg` |
| PC Engine / TurboGrafx-16 | Beetle PCE Fast | `.pce` | `/rom/pce` |

`.zip` works everywhere, `.7z` and `.rar` do not. No BIOS file is needed.

The wanted differences from the original emulators: sound is made in mono for Game
Boy, Genesis, Master System and Game Gear and at 32 kHz for the NES, because the console has one
speaker; gpSP starts without its splash screen, keeps its sound clock running
when a game is silent and plays sampled sound at its full level, and with it Super Mario
Advance runs, which stops in the original; some effects in Mega Man X2 and X3 are now drawn as the
real chip does; Super NES files whose header names the wrong kind of cartridge load, where the
original emulator crashes or stays black; Super NES games that send their music to the sound
chip line by line, like N-Warp Daisakusen, play it to the end, where it stops at once in the
original emulator; and Donkey Kong Country 2 and 3 play at the volume that they ask for, where the
original emulator is twice as loud and cuts off the loud places.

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

- The heaviest scenes of a few Super NES and GBA games can still drop frames. The
  game and its sound go on; up to two pictures in a row are left out.
- European games that run at 50 Hz use the plain screen mode: 49 pictures a second,
  with the tear.
- Master System and Game Gear are new. Game Gear has been played on one console: the sound
  works, and in the one game that was logged the console kept full speed. Master System has
  been tested on a computer only. Light guns, paddles and the 3D glasses do not work, and a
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
- **Generated code.** The code for the Super NES's main processor, and for the
  Super FX chip in Star Fox and Yoshi's Island, is written by generators, which
  makes it possible to check each instruction against the original emulator.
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

Our own code is under the [MIT licence](LICENSE). The emulators, Linux and the
libraries keep their own; [THIRD_PARTY.md](THIRD_PARTY.md) has the list.

**A Frog2000 card may not be sold, and neither may a console with one in it.**
The licences of Snes9x and PicoDrive allow only non-commercial use. Whoever gives
a card away must also offer its complete source code; `tools/source-bundle.sh` makes
the archive.

## Thanks

- **axgdev** for [frog2k-linux](https://github.com/axgdev/frog2k-linux), its
  [frontend](https://github.com/axgdev/frog2k-linux-frontend), from which our player
  began, its toolchain and its QEMU board.
- The authors of **Gambatte**, **gpSP** and gpSP multicore, **QuickNES** (and Nes_Emu),
  **Snes9x** and Snes9x 2005, **PicoDrive**, and **Mednafen** with Beetle PCE Fast, and
  [libretro](https://www.libretro.com), whose versions of them we use.
- **No-Intro** and the libretro database for the game titles, and libretro-thumbnails
  for the pictures the art pack tool fetches.
- **Linux**, **uClibc-ng**, **GCC** and **QEMU**.
- **stb_image** by Sean Barrett and the **Spleen** fonts by Frederic Cambus.
- The SF2000 community, and vonmillhausen's notes above all, for what is known about
  this console.
- The authors of the free homebrew games and test programs we test with; the list is in
  [bench/homebrew-roms/LICENSES.txt](bench/homebrew-roms/LICENSES.txt).
