<!-- SPDX-License-Identifier: MIT -->
# Training the Super NES cache layout with free programs

Everybody can fetch these programs. With them you can put a changed Super NES core back in order without owning a
single game. None of the programs is in this repository: `roms.tsv` has the address, the sha256 and the licence of each.

## The commands

```sh
tools/fetch.sh --qemu                                       # once: qemu-user with plugins
tools/build-card.sh --no-fetch lib cores                    # the changed core, still with the old order file
cd cores/snes9x2005/layout/free
bash fetch.sh                                               # 28 programs, 17 MB, and 35 of our own generators
bash scenes.sh                                              # 74 scenes, 2 minutes.  Look at build/ext/snes-free/scenes.png
bash train.sh 600                                           # the new order: build/out/snes/free/new.order
R=../../../../build/out/snes/free
bash measure.sh $R/pl-old/frog2000-snes9x2005.debug $R/pl-new/frog2000-snes9x2005.debug
```

If the new order is better:

1. Copy `new.order` to `cores/snes9x2005/layout/snes9x2005.order` and build the core again. If `build.sh` says that the layout pins of the
   benchmark are not met and the lines `fb .text` and `sys .text` are both N bytes too far, take N off `FROGOS_SA1_POST` in `../../build.sh`
   and build once more. That pad lies behind all code that runs, so the order stays good; make the player's link of step 3 again with `padlink.sh`.
2. Bring the core's gates and pins up to date (`../../README.md`). If the Super FX translator changed its size, `test/gsujit.sh pad`
   says the new `GSU_JIT_PAD`; with another pad, build and train again.
3. Write a new reference for the player: `sh test/layout-player.sh -w $R/pl-new/frog2000-snes9x2005.debug > test/layout/snes9x2005.ref`.
4. Correct the md5 sum of the core in `tools/build-card.sh`, then run `tools/build-card.sh --no-fetch players layout`.
5. Say in the pull request: "trained with the free scenes", which functions moved (`train.sh` lists them), and the table of `measure.sh`.
   Somebody with games of their own can then measure what the free scenes do not show.

`train.sh` moves only functions that are new or have another size than in `../round10/units.txt`. All others go to the place that
was trained with many commercial games. That is why it works; see the next table. A function that changed but
kept its size stays where it is.

## How good it is

### Before the `c-` scenes

This table and the next are from the first set of 58 scenes. Measured with the cost model of the core's README over 97 scenes from commercial games, 300 frames each. None of these scenes was in a
training with the free programs. Milliseconds a frame; "95 %" and "worst frame" are over all 29,100 frames; "late" is more than
16.64 ms; the last two columns compare the means of the scenes with the shipped order. Nothing here was measured on a console.

| order of the same core | mean | 95 % | worst frame | late | mean lost | worst scene lost |
|---|---:|---:|---:|---:|---:|---:|
| shipped: trained with these games | 8.42 | 12.05 | 16.93 | 1 | | |
| *a new order from nothing* | | | | | | |
| functions in the compiler's order, no training | 9.36 | 13.19 | 17.11 | 4 | +0.93 | +2.8 |
| **trained with the free programs only**, first run | 8.68 | 12.46 | 16.93 | 2 | **+0.26** | +1.4 |
| the same, second run, by `MOVE=scratch bash train.sh 600` | 8.63 | 12.31 | 16.92 | 1 | +0.21 | +2.5 |
| *after a big change: from round 9's core and plan to this core* | | | | | | |
| round 9's order file kept | 9.31 | 13.28 | 18.29 | 17 | +0.89 | +2.2 |
| old functions back at their places, new ones in the gaps, no training | 8.55 | 12.21 | 17.27 | 4 | +0.13 | +1.4 |
| **`train.sh`: the same, and the changed functions trained** | 8.54 | 12.16 | 16.94 | 1 | **+0.11** | +0.7 |
| all functions trained on (like `MOVE=all`) | 8.53 | 12.17 | 16.93 | 2 | +0.11 | +0.7 |

"No training" still has the trained order inside the 65816 interpreter (`gen/place65816.txt`) and the trained places of the data. The big
change is 60 functions, 106 KB. Most changes are smaller and lose less: with all other functions at the *shipped* places, the same
functions trained this way lost 0.06, the worst scene 0.4. That is a best case, because those places were found together with the functions.

So the free programs are good enough for repairing the layout after a change. They get back nearly nine tenths of what the change cost,
and most of that comes from putting the old functions back where they were; the training itself mainly helps the worst scenes. They are not
good enough for replacing the whole layout: 13 to 26 of the 97 scenes lose more than 0.3 ms then. On the next 300 frames of 24 scenes, which no
training has seen, it looks the same: +0.16 (`train.sh`), +0.40 (from nothing), +1.15 (no training). The other way round, on 39 free
programs that it has never seen, the shipped order is as good as the one trained with them (0.03 ms).

Lost by kind of game ("from nothing" is the first run; the second lost 2.3 on SA-1):

| | scenes | from nothing | `train.sh` | all functions trained on |
|---|---:|---:|---:|---:|
| SA-1 | 2 | +1.25 | +0.11 | +0.56 |
| DSP-1 with Mode 7 | 3 | +0.74 | +0.26 | +0.70 |
| Super FX | 6 | +0.58 | +0.29 | +0.42 |
| all others | 86 | +0.20 | +0.09 | +0.05 |

That is why only the changed functions move by default: the search trades away the games that it does not see. Among the others the losses
are mostly in role-playing and action games with colour math over the whole picture, up to +1.2.

Tried without success: three times the weight for the Mode 7, Super FX, SA-1 and mode 2 scenes, all functions moving. It helped some of those
games by 0.1 to 0.2 ms, cost others up to 0.9, and the mean was no better (+0.12).

### With the `c-` scenes

The free programs ran nearly all the code (99 % of the instructions of the 97 scenes are in functions that they run too), but not in the
same mixture. `../../test/scene/scene.py` makes programs that do in one picture what a game does: 28 objects, a sprite list, a scrolling map,
HDMA, packed pictures, a script, music with 8 voices and echo. Sixteen scenes, `c-...` in `scenes.tsv`: two role-playing games with colour math and
windows, two caves, two battles, two action games, two with the SA-1 at work, two DSP-1 roads in mode 7, two with polygons and two with
turned pictures by the Super FX. The two weak scenes `tchou-play` (paused) and `hshoot` (game over) got other buttons.

All numbers of this page are from before issue 126. Since then the programs of these scenes keep to the hardware descriptions: the 65816
waits in work RAM while the Super FX has the cartridge, the SA-1's memories are opened first, the DSP-1 is asked before every command and
every word. And all sixteen show the same row of pictures on a slower machine, only each picture for longer. They cost as many instructions
as before (within 2.1 %; counted in qemu), so the next training should go the same way. Nobody has trained with them yet, and the shipped
order stays.

Compared on 113 other scenes of 45 commercial games (the 97 are not kept anywhere; these were made with a fixed script of buttons), 300
frames each, only the instruction cache (`measure.sh`), so **model, not measured on a console**. Milliseconds a frame lost against the
shipped order by a new order from nothing (`MOVE=scratch`), mean of all runs, and the lowest and highest mean of a run:

| | scenes | 58 scenes, 3 runs | 74 scenes, 4 runs |
|---|---:|---:|---:|
| **all** | 113 | **0.27** (0.25 to 0.29) | **0.21** (0.18 to 0.23) |
| Super FX | 6 | 0.92 (0.81 to 0.99) | 0.41 (0.34 to 0.45) |
| SA-1 | 2 | 1.07 (1.04 to 1.09) | 0.78 (0.57 to 0.94) |
| DSP-1 with mode 7 | 3 | 0.77 (0.74 to 0.81) | 0.51 (0.44 to 0.67) |
| all others | 102 | 0.20 (0.18 to 0.23) | 0.17 (0.14 to 0.20) |
| scenes that lose more than 0.3 | | 27 to 37 | 17 to 28 |
| worst scene | | 1.3 to 1.4 | 0.9 to 1.8 |

**The normal use, `train.sh` after a change, got a little better too, and there no kind of game loses more than 0.3 any more.** The same big
change as above (from round 9's core to this one, 71 functions, 116 KB), 600 seconds, two runs each:

| | scenes | 58 scenes | 74 scenes |
|---|---:|---:|---:|
| **all** | 113 | **0.059** and 0.059 | **0.052** and 0.048 |
| Super FX | 6 | 0.15 and 0.07 | 0.16 and 0.17 |
| SA-1 | 2 | 0.08 and 0.08 | 0.08 and 0.08 |
| DSP-1 with mode 7 | 3 | 0.40 and 0.40 | 0.22 and 0.22 |
| all others | 102 | 0.04 and 0.05 | 0.04 and 0.03 |
| scenes that lose more than 0.3 | | 5 and 5 | 5 and 3 |
| worst scene | | 0.53 and 0.55 | 0.55 and 0.55 |

One of the runs in each column had 1800 seconds instead of 600: 0.25 and 0.19, no clear gain. Nine more variants of the `c-` scenes (other seeds)
and 1800 seconds gave 0.24 and 0.19 in two runs: no gain either, so they are not in the set.
Where the `c-` scenes were improved, the profile (`parts.sh`) of seven of the 113 scenes was the guide: more work for the music, scenes without
colour math (another renderer draws them), windows moved by an IRQ. The first version had 0.20 and 0.19 in all, but 0.71 with the DSP-1.
Without all scenes of the games of those seven, 99 scenes are left; there the loss went from 0.19 to 0.15.

The aim for a new order from nothing, less than 0.1 and no kind of game more than 0.3, is not reached. For replacing the whole layout the set is still not good enough.

## What would close the gap

- One run differs from the next by 0.05, and by more than 1 ms in single scenes: the search ends in another place each time. Several runs, and then
  the best on scenes that the training did not see, may bring more than more scenes.
- What loses most now: one action game with big sprites and much 65816 code (0.8 to 1.8), the SA-1 game, the road of the DSP-1.

To add one: a line in `roms.tsv` (an address with a commit or a release in it, the sha256, the licence), a line in `scenes.tsv`, then
`fetch.sh` and `scenes.sh`. The picture must show the busy place. For another `c-` scene a line with another
seed is enough; `../../test/scene/scene.py` says what each look does.

## Files

| | |
|---|---|
| `roms.tsv` | the programs. "open": a licence that lets everybody pass them on. "get": their authors offer them for download, nothing more is said; do not pass them on |
| `scenes.tsv` | the scenes: program, frame, buttons, weight, what it exercises; and the commands for our own generators |
| `fetch.sh` `scenes.sh` `train.sh` `measure.sh` | the steps above; each explains itself at the top |
| `parts.sh` `parts.py` `wparts.c` | where a frame goes: instructions and cache misses of each part of the core (65816, picture, sound ...), for all frames and for the slowest 5 %. Needs `scenes.sh` and `padlink.sh`, about 3 minutes. Takes games of your own too (`JOBS_TSV`) |
| `padlink.sh` `padlink.py` | the player with a given order file, the core at its reference place in the cache |
| `movable.py` | which functions may move |
| `jobs.py` `freestate.c` | the table of jobs for `../retrain/env.sh`; states of the scenes |
| `imulti.c` | cache misses of up to 8 orders in one run |
