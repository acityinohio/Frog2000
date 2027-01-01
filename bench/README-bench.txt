Frog2000 benchmark
==================

The benchmark is on the development card only (tools/build-card.sh --dev).
The release card has neither this folder nor the Benchmark entry.

  Omni-Bench.fbench   the usual run: 10 jobs, about 5 minutes, one press of A
  homebrew.fbench     42 short jobs: every homebrew game with the original
                      core, with ours, and in the player (3 to 5 minutes).
                      For the Super NES the first one is Snes9x 2005,
                      another emulator than ours
  bin/                the benchmark programs
  results/            the results, one text file per run (made by the first
                      run; earlier files are never changed)


Where the games go
------------------

homebrew.fbench uses 14 free homebrew games, Omni-Bench.fbench six of
them. They are not on the card.
bench/homebrew-roms/ in the source has where each comes from, its licence
and its checksum. Put them into /rom/<system>/, for example
/rom/snes/gothicvania.sfc. A game that is not there is skipped.


How to run it
-------------

1. Charge the console, or leave the charger plugged in during the run.
2. On the home screen go to "Benchmark", press A, choose a list, press A.
3. Leave the console alone until the screen says "Finished". It shows the
   name of the results file, for example /bench/results/Omni-Bench-001.txt.

To stop early press B on the benchmark's own screen. Switching off is safe
at any moment; the results so far are kept. A game that hangs is ended after
its time and the run goes on with the next one. The benchmark only reads
save states and never writes a save.

When the battery gets too low, the run stops and writes nothing more. The
screen says so for ten minutes or until you press a button. The results of
the jobs before are kept.


Your own lists
--------------

Any text file /bench/NAME.fbench is a list. A line is one job; "#" starts a
comment, "#!timeout=SECONDS" sets the longest time of the jobs after it.

  live:CORE rom:PATH [state:PATH] [--pad=SCRIPT] --seconds=N [--pause=N]
      the game as the menu runs it, with sound, at normal speed; --pause
      opens and closes the pause menu once after N seconds
  player:CORE rom:PATH [state:PATH] [--pad=SCRIPT] --warmup=N --frames=N
      the player as fast as it can go
  frogbench-CORE-frog2000 rom:PATH [--state=...] --frog2000 --warmup=N --frames=N
      the core alone, without the player

CORE is gambatte, quicknes, snes, genesis, gpsp_multicore or pce_fast. PATH
is below /rom (rom:) or /save (state:); put a name with spaces in quotes with
its prefix: "rom:snes/My Game.sfc" "state:snes/My Game.sta". A button script
is BUTTON:PERIOD[:ON[:PHASE]] in frames, several with commas.

A list made for release 1.0 or older says snes9x2005: write snes there. Where
it says picodrive, write genesis. It also needs new save states of the games
for the Super NES, the Genesis, the Master System and the Game Gear, the old
ones do not load.

A list with your own games and save states (call it states.fbench) says the
most about real play. Do not publish such games or states.

tools/mksd.sh --dev puts the lists of the folder $BENCH_JOBS_DIR (default:
bench/) on the card.


What is in the results file
---------------------------

Every live job has a line like "# verdict job=2 live ok", or what was wrong:
"live gaps=3 longest_ms=1250 faults=2" means 3 pauses of more than 50
milliseconds, the longest 1.25 seconds, and 2 times that the drawing engine
did not answer. At the end there is a table with one line per job:

  status       ok; SKIP (the game or save state is not there); not-run (the
               run was stopped before this job); nomem (not enough free
               memory; switching off and on again frees it); timeout, or how
               the job failed
  mean_ms      average time to run one frame, in milliseconds
  speed_%      100 means full speed, 200 twice as fast as needed
  video_hash,  fingerprints of picture and sound: if they are the same on
  audio_hash   two cards, the game ran identically. Super NES, Genesis, Master
               System and Game Gear games have others than on a card with
               the emulators before ours (frog2000-snes9x2005 and
               frog2000-picodrive in /system/cores); there only the times
               can be compared
