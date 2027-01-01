# Helping with Frog2000

Thank you for wanting to. You do not need to write code.

## If you have an SF2000

The project was tested on one console so far. The most useful thing you can do is to play on
yours and tell us:

- that it works, and since when you have the console (batches may differ);
- what does not. Use the bug report form in the [issues](../../issues). It asks for
  `/system/frog2000-log.txt` from the card. That file has technical counters and, for every
  game you played, a checksum by which a released game can be recognised. It has no
  file names and nothing about you.

Never attach games, save states with somebody else's game in them, or the stock firmware.

## If you have an idea

Open an issue and say what you want to do with it, not only what to add. Please look at the
goals and not-goals in the [README](README.md) first: we say no to settings, and that is not
about your idea.

Problems with Frog2000 belong here, not in frog2k-linux. If you find something that is
also wrong in frog2k-linux or in one of the emulators, tell them too, with a way to
see it there.

## If you want to change something

1. Issues marked `good first issue` are a good start. Say in the issue that you are on it.
2. [AGENTS.md](AGENTS.md) has the commands, the rules and what a pull request must contain. It
   is written for coding agents, and it is the short version for people too.
3. Building needs a 64-bit Linux computer (a virtual machine or a container is fine):
   `tools/fetch.sh`, then `tools/build-card.sh`.
4. Run the tests for the part you changed and say in the pull request what you ran.

How quickly it gets in depends on what it is:

- **Something got faster?** That is the quick way. Send one new patch for one emulator core and nothing else. The
  checks compare every picture, every sound and the save states with what we have, and measure the speed.
  When they are green it is usually merged within a week or two, without anybody having to decide. You can run
  the same before: `python3 tools/pr-speed.py try CORE PATCH`. "NO, or a person has to look" does not mean that your
  patch is bad. The quick way is narrow on purpose: only the files for picture, sound and processor, no new tables, no
  counters, no condition that the free games do not meet both ways. And the gain must be larger than chance: for the NES and the
  Game Boy 0.3 % is enough, for the GBA it takes about 0.8 %, because there it depends more on
  where the code lies. Most of the GBA emulator writes machine code and always waits for the owner. A small honest gain is
  welcome all the same: the owner looks at it, best with numbers from a console.
- **Super NES, Genesis, Master System or Game Gear got faster?** These emulators are our own (`cores/frog2000-snes`, `cores/frog2000-genesis`) and
  not a list of patches. Change the source; the owner looks at it. The simple version and the fast one must still give the same, see
  the README [there](cores/frog2000-snes/README.md) and [there](cores/frog2000-genesis/README.md).
- **A new test, or a change to one?** The owner looks at those in person, because the tests decide about everything else.
  Please open an issue with the idea first, and do not change tests in a pull request about something else.
- **A repair or a feature?** The owner decides, and it can take a little. All tests must be green, also the one that looks
  whether every save on the card is still there.

You may use a coding agent. You are responsible for what it hands in: read it, run it, and be
able to say why it is right.

## Licences

What you write for our own files comes under the [MIT licence](LICENSE). A patch to an emulator, to
Linux or to QEMU has the licence of that project. Do not bring in code whose licence you do
not know, and nothing that was taken out of the console's firmware.

Our own emulators, `cores/frog2000-snes` and `cores/frog2000-genesis`, can be under the MIT licence because they are written
only from descriptions of the hardware and from tests. Whoever works on them does not open the source of another emulator for it,
whatever its licence, and not `cores/snes9x2005` or `cores/picodrive` in this repository either
([AGENTS.md](AGENTS.md), "Cores of our own"). You may run another emulator and compare.

## How we talk to each other

Be kind, be concrete, and stay with the subject.
