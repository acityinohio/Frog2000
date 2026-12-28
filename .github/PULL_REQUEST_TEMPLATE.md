<!-- Only a faster emulator core? One new patch file and nothing else, then the checks can say yes by themselves
     (AGENTS.md, "Handing in work"). Delete the parts below that do not fit. New or changed tests: an issue first, please. -->

## What and why

<!-- What was wrong or missing, and what this changes. One subject per pull request. Fixes #... -->

## How it was tested

<!-- The commands you ran and their last lines. Say what was skipped. -->

- [ ] the quick tests of the part I changed (AGENTS.md, "Test")
- [ ] `bash test/run-all.sh`
- [ ] on a console: <!-- what you did and what you saw; or "not tested on a console" -->

## Effect

- Picture and sound of the emulators: <!-- unchanged, shown by gate ...; or exactly what differs -->
- Saves and files on the card: <!-- unchanged; or what is new, and what an older card does with it -->
- Speed: <!-- before and after, which scenes, measured on a console or from the model; or "no effect" -->

## Checklist

- [ ] no games, save states, firmware, BIOS files or box art in the change
- [ ] no new setting
- [ ] no test was changed or made weaker (the owner looks at tests; new ones have mutants that they catch)
- [ ] the documents say how it is now
