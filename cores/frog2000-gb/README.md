# frog2000-gb, our own core for Game Boy and Game Boy Color (issue 172)

**Not finished, and not on the card yet:** there `cores/gambatte` plays these games. Written only from descriptions of the hardware and from test programs, under the MIT licence. **Whoever works here opens no source of another emulator**, also not `cores/gambatte/`: the rules are in [AGENTS.md](../../AGENTS.md), "Cores of our own". Games and states of them never go into the repository.

**Two versions.** The simple one is plain C, goes forward one M-cycle at a time and draws dot by dot. It is the judge. The fast one computes the same lazily, its hot parts in MIPS assembly: same pictures, same sound, same state at the end of each run, byte for byte. `build.sh` says how to choose, also part by part.

| File | What it is |
|---|---|
| `facts/` | what we know about the hardware: one sheet for each chip, each fact with a number, its source and how sure it is. Comments name these numbers |
| `gb.h` | the whole state in one block, and what the parts ask of each other |
| `machine.c`, `cpu.h` | simple: time, bus, timer, DMA, interrupts; the processor |
| `lcd.c`, `lcd_rgb.c` | simple: the picture chip dot by dot; the colours |
| `sound.c`, `sound.h`, `sound_table.h` (made by `sound_table.py`) | simple: the sound chip, 32,000 samples a second |
| `cart.c`, `cart.h` | both: the boards of the cartridges, save files, the clock |
| `fast.h` | what the fast parts ask of each other |
| `machine_fast.c` | fast: the order of things, events instead of M-cycles |
| `sm83_mips.py` (`cpu_run.c`: the same in C) | fast: writes the processor in assembly |
| `lcd_fast.c` | fast: modes and interrupts by formulas; lines that are disturbed go through `lcd.c` |
| `painter.c`, `painter_mips.S` | fast: draws many lines at once |
| `sound_fast.c`, `sound_mips.S` | fast: the sound chip |
| `libretro.c` | how the player starts a game, runs a picture, saves and loads |
| `run.c` | runs a game file on a computer, without the player |
| `test/` | `run.sh` tests all parts, `mutants.sh` and the scripts `*.sh mutants` show that the tests find mistakes, `fuzz.py` compares two versions with programs made by chance, `suites.py` runs the free test programs; `life.sh` is not finished |

    sh cores/frog2000-gb/build.sh                                   # build/out/cores/gb.a
    KIND=simple NAME=gb-simple sh cores/frog2000-gb/build.sh        # the judge
    sh cores/frog2000-gb/test/run.sh [LISTS [PROGRAMS]]             # see its head
