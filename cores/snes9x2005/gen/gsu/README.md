<!-- SPDX-License-Identifier: MIT -->
# Generated Super FX (GSU) core for Snes9x 2005

`gen_gsu.py` reads the opcode table of the original `fxinst.c` and writes a
register-pinned MIPS32r1 interpreter in assembly (`gsu_core.S`, entry point
`gsu_run`) and a computed-goto C twin from the same table (`gsu_cg.c`,
`gsu_run_cg`). With `--jit` it also writes the instruction templates of the
block translator (`gsu_jit_gen.h`, made by `gen_jit.py`).

The rule for both: behaviour bit-identical to Snes9x 2005's own C code, its
quirks included. Being closer to the real chip is not the goal.

## Files

| Path | What |
|---|---|
| `gen_gsu.py` | The generator. `--src`, `--out`, `--compact` (the shipped form), `--jit`, `--prof FILES`, `--mut NAME` (puts an error in, for the mutation check), `--counts`. |
| `gen_jit.py` | The templates for the translator (patches 0026 and 0031). |
| `prof_sfx1.txt`, `prof_sfx2.txt` | How often each handler ran in two games: the weights of the handler order. |
| `patch-header.txt`, `patch26-header.txt` | Headers of patches 0002 and 0026. |
| `harness/main.c` | Lockstep harness against the original `fxinst.c`/`fxemu.c`: directed cases, self-modifying code, random programs, every table entry, PLOT/RPIX, whole sessions. |
| `harness/rc.c` | A second harness, written independently: structured programs, span-fill loops, chained `FxEmulate` sessions. |
| `harness/torture.S` | Link-time wrapper: every C call the core makes trashes all caller-saved registers, `$gp` and `$at` included. |
| `roms/mkrom.py` | Makes two small Super FX ROMs: an ALU loop and a PLOT span fill. |
| `run.sh` | `gen`, `check` (against what patch 0002 adds), `harness`, `quick`, `long`, `mut`. |

## Design

Live for the whole session:

| Register | Holds |
|---|---|
| `s0` | `&GSU` |
| `s1` | R15 |
| `s2` | the pipe byte |
| `s3` | `pvPrgBank` |
| `s4` | the current dispatch table |
| `s5` | the instruction budget |
| `s6`, `s7`, `fp`, `t8` | sign, zero, carry, overflow |
| `t7` | the code base |
| `t6` | table 0 |
| `v0` | `pvRamBank` |
| `a0`, `a1` | pointers to the source and destination register |

R0-R14 stay in `GSU.avReg`. The carry is always 0 or 1.

**Dispatch.** 18 tables of 256 offsets: the state without a prefix, 16 prefix
states (ALT1/ALT2, B, FROM/TO given or not) and one for Sreg = R15. The next
opcode is fetched in the delay slot of the jump. In the shipped `--compact`
form rarely used register forms share handlers that decode the register
field: 312 handlers in 14.5 KiB instead of 1,543 in 97 KiB. The larger form
runs fewer instructions but does not fit the 16 KiB instruction cache.

**PLOT and RPIX** run natively for the standard 2-, 4- and 8-bit routines; a
pair of bit-plane bytes is written as one halfword through a mask table.

**Fallback.** The state with Sreg = R15 and non-standard PLOT tables call
Snes9x's own C handler, with flags, R15 and pipe written back before and
read again after.

**Position independence.** The tables hold offsets, so there are no added
relocations. No MIPS32r2 instruction is used.

## Checks

```sh
cd cores/snes9x2005/gen/gsu
GENFLAGS=--compact ./run.sh quick     # both harnesses, a few minutes under qemu-user
GENFLAGS=--compact ./run.sh check     # the generated files are the ones in patch 0002
GENFLAGS=--compact MUTS_EXTRA="gn_mask gn_r14w gn_r15" ./run.sh mut
```

`cores/snes9x2005/test/gsucheck.sh` runs the asm core and the C code side by
side inside the emulator on every Super FX ROM.
