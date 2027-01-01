# How Frog2000 is tested

This page explains the kinds of tests and what each can and cannot say. The list of every item is in
[test/README.md](../test/README.md), the commands for daily work are in
[AGENTS.md](../AGENTS.md).

## Four levels

| Level | Where it runs | What it is good for | What it cannot see |
|---|---|---|---|
| Host tests | your computer, native | logic: names, save containers, menus, battery steps, screen timing | the console's processor |
| qemu-user | one MIPS program on your computer | the real emulators and players: checksums of every picture and all sound, instruction and cache counts | kernel, screen, card |
| Simulated SF2000 | QEMU with the console's board | the whole card from power-on: menu, players, saves, sound driver, screen timing, power cuts | how it looks and sounds, true speed |
| The console | an SF2000 | everything | it is slow to ask, and only a person can see and hear |

The first three need `tools/fetch.sh --qemu --tests`. That also gets the free homebrew games of
[bench/homebrew-roms](../bench/homebrew-roms) into `build/roms/<system>/`; each has its own licence, and none of
them is in this repository. Most tests without their input say SKIP, a few fail.

## Bit-exact cores

Every speed patch of an emulator is compared with the original emulator: same game, same frames, then a
checksum over every pixel of every frame and every sample of sound. The gate of a core runs over
homebrew, public test programs, and programs that we generate on purpose to hit rare paths. Where whole
frames are too coarse a sieve, two versions run in lockstep and are compared after each
instruction.

Our own Super NES core, frog2000-snes, has no original. There a simple version in C is the judge, which is written to be right and
easy to check, and the fast version must give the same pictures, sound, memories and states. What a game shows is also
compared with Snes9x 2005; where the two differ, and why, is in the [core's README](../cores/frog2000-snes/README.md).
Our core for Genesis, Master System and Game Gear, frog2000-genesis, is checked in the same way ([its README](../cores/frog2000-genesis/README.md), "Tests"),
and compared with PicoDrive, the one before.

Wanted differences are few, and the gates know each of them: sound in mono (Game Boy), 32 kHz (NES), the
missing splash of gpSP, its sound clock and the faults that we repaired in it. The core's README has them.

Every core also has to pass the check for forbidden instructions. Code that is made at run time is looked at too: gpSP runs on a
processor model that stops at an instruction the console does not have, and a plugin reads the code that it makes. So does the
Super NES core with its code for the Cx4; its test for the Super FX reads the made code by itself. The console's processor also has a fault: right behind an `ext` or `ins` it can take the wrong register.
`tools/extins.py` finds such places in a finished program, the plugin in the made code. The model has the fault too, but not over a jump.

## The simulated console

`tools/qemu-sf2000` adds to frog2k's QEMU board what we measured on a console: the screen's own clock and scan
line, the sound engine's position and its habit of repeating old sound, a battery with chosen
values, a card that is slow or stops for a second, a drawing engine that stops in the middle of a list. All faults
are off unless a test switches them on.

A scenario starts a card image, presses keys, waits for lines that the programs print, takes screenshots
and looks at the card afterwards. `docs/design.md` 9.4 lists the first thirteen; the later ones each belong to
one problem.

**The model is no proof about the real screen or speaker.** It tells us that the program does what we
planned. Whether the plan is right, a console says.

## Power cuts

The simulated console is stopped, without warning, during a save, during the first save of a game (which makes a
new file), during save states, and while the menu writes its small files. Some of the
runs count block writes and stop after each of them in turn. Then the card must have the old or the new save,
complete; the file system must be sound but for lost clusters; and the next start must work.

## Mutants

A check counts only when it has been seen to fail. For most checks there is a list of deliberate mistakes
that are made in a copy of the source; the check must catch each one. `sh player/test/mutations.sh`,
`python3 launcher/test/mutations.py`, `sh lib/test/mutations.sh`, `sh lib/test/tone_mutations.sh`, `sh test/mutations.sh`,
and the scripts of the cores.

## Speed

Speed is measured with the benchmark of the development card and predicted with the model in
[hardware.md](hardware.md). The model needs scenes. Ours are save states of games people own, so they cannot be in
this repository; make your own (AGENTS.md, "Measuring speed"). For the Super NES there is also a set of free programs that
anybody can fetch: `bash cores/snes9x2005/layout/free/fetch.sh`.

## On a console

What a new card should get before others use it, about half an hour:

1. Start with a full battery. Start screen, list of systems, a list with many games.
2. One game of each system: picture, sound, all buttons.
3. In a fast sideways-moving 60 Hz game: no slanted tear, no jumps.
4. Save in a game, wait two seconds, switch off. Start again: the save is there.
5. A save state in each of the four slots; load each; quit; load again after a restart.
   If a core was replaced: battery saves of the last release load, and its states show as empty slots.
6. Pause and resume with loud music: no click, no old sound.
7. Open and close games for some minutes. The menu always comes back.
8. The benchmark (development card), then compare its checksums with an earlier run.
9. Look at `/system/frog2000-log.txt`: `repairs=0` in the `S` lines and `ge=0/0` in the `display` lines are good
   signs.

Say in the report which card, which console, and what you did not try.
