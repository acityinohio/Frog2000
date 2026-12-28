<!-- SPDX-License-Identifier: MIT -->
# Training the Super NES cache layout with free programs

Everybody can fetch these programs. With them you can put a changed Super NES core back in order without owning a
single game. None of the programs is in this repository: `roms.tsv` has the address, the sha256 and the licence of each.

## The commands

```sh
tools/fetch.sh --qemu                                       # once: qemu-user with plugins
tools/build-card.sh --no-fetch lib cores                    # the changed core, still with the old order file
cd cores/snes9x2005/layout/free
bash fetch.sh                                               # 28 programs, 17 MB, and 19 of our own generators
bash scenes.sh                                              # 58 scenes, 2 minutes.  Look at build/ext/snes-free/scenes.png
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

Measured with the cost model of the core's README over 97 scenes from commercial games, 300 frames each. None of these scenes was in a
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

## What would close the gap

The free programs run nearly all the code (99 % of the instructions of the 97 scenes are in functions that they run too), but not in the
same mixture. Missing are programs, or generators like those in `../../test`, that do in one frame what such a game does:

- an SA-1 game: the SA-1 writing to its RAM while the main processor draws. `sa1-speed` only measures, `g-sa1idle` waits;
- the DSP-1 together with a Mode 7 picture, sprites and music. `g-dsp1state` calculates and draws nothing;
- a Super FX game: polygons and a normal picture around them. The three `g-gsu-*` do one thing each;
- a role-playing or action game with colour math, windows and HDMA over a scrolling map, with music.

To add one: a line in `roms.tsv` (an address with a commit or a release in it, the sha256, the licence), a line in `scenes.tsv`, then
`fetch.sh` and `scenes.sh`. The picture must show the busy place. Some of the present scenes could be better, too: `tchou-play` is
paused half of the time and `hshoot` is mostly its game-over screen.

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
