/* SPDX-License-Identifier: MIT
 * test/spcgen.c's reference: spc_catchup.c with its C loops, under other
 * names, counting the opcodes it runs. */
#define spc_ring ref_ring
#define spc_rb ref_rb
#define spc_seg ref_seg
#define spc_nseg ref_nseg
#define spc_open ref_open
#define spc_defer ref_defer
#define spc_sync_segs ref_sync_segs
#define spc_sync_run ref_sync_run
#undef FROGOS_SPC_ASM
#include <stdio.h>
#include "snes9x.h"
#include "apu.h"
#include "spc700.h"
extern uint32_t spc_cov [256];
#undef FROGOS_TRACE_APU_INSN
int spc_ref_trace;
#define FROGOS_TRACE_APU_INSN() do { spc_cov [*IAPU.PC]++; if (spc_ref_trace) \
   printf("%04x %02x %02x %02x  cyc %d A %02x X %02x Y %02x S %02x P %02x C%d Z%02x V%d wc %u exec %d\n", (unsigned) (IAPU.PC - IAPU.RAM), IAPU.PC [0], IAPU.PC [1], IAPU.PC [2], \
          (int) APU.Cycles, IAPU.Registers.YA.B.A, IAPU.Registers.X, IAPU.Registers.YA.B.Y, IAPU.Registers.S, IAPU.Registers.P, IAPU._Carry, IAPU._Zero, IAPU._Overflow, (unsigned) IAPU.WaitCounter, IAPU.APUExecuting); } while (0)
#include "spc_catchup.c"
