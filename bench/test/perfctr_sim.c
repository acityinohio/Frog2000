/* SPDX-License-Identifier: MIT
 *
 * perfctr_sim.c: perfctr.c against a simulated CP0 (qemu-user; built with
 * -DPERFCTR_SIM by perfctr_sim.sh).
 * Usage: perfctr_sim MODE [KIND]
 *   MODE 0: frog_perf_start(0); MODE 1: frog_perf_start(1) (--cfgmirror).
 *   KIND "mR.S" (mfc0 $R, S) or "tR.S" (mtc0): every access of that kind
 *   raises SIGILL, as an instruction or register the CPU does not have
 *   would.
 * Prints perfctr.c's lines, "sim kinds=<every kind used, in first-use
 * order>" and "sim cp0_accesses=N cfg_after=.. cfg_writes=N".
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void frog_perf_start(int);
void frog_perf_window(int);
void frog_perf_frame(void);
void frog_perf_report(void);

static uint32_t cfg0, count, ctl[2], cnt[2];
static int writes_cfg;
static unsigned accesses;
static const char *trap_kind;
static char kinds[512] = ",";

static void access_(char dir, int reg, int sel)
{
	char k[24];

	snprintf(k, sizeof(k), "%c%d.%d", dir, reg, sel);
	if (trap_kind && !strcmp(k, trap_kind))
		raise(SIGILL);
	accesses++;
	strcat(k, ",");
	{
		char pat[32];

		snprintf(pat, sizeof(pat), ",%s", k);
		if (!strstr(kinds, pat) && strlen(kinds) + strlen(k) < sizeof(kinds))
			strcat(kinds, k);
	}
}

uint32_t perfctr_sim_mfc0(int reg, int sel)
{
	access_('m', reg, sel);
	count += 1000;
	for (int i = 0; i < 2; i++)
		if (ctl[i] & 0xf) cnt[i] += ((ctl[i] >> 5) & 0x3f) * 1000000000u + 7;
	switch (reg * 8 + sel) {
	case 15 * 8: return 0x00019300;
	case 16 * 8: return cfg0;
	case 16 * 8 + 1: return 0x80d96c9e;     /* M set: Config2 exists; PC */
	case 16 * 8 + 2: return 0x80000000;     /* M set: Config3 exists */
	case 16 * 8 + 3: return 0x00000000;
	case 16 * 8 + 7: return 0x12345678;
	case 22 * 8: return 1;
	case 12 * 8: return 0x10000000;
	case 9 * 8: return count;
	case 25 * 8: return ctl[0] | 0x80000000u;
	case 25 * 8 + 1: return cnt[0];
	case 25 * 8 + 2: return ctl[1];
	case 25 * 8 + 3: return cnt[1];
	}
	return 0;
}

void perfctr_sim_mtc0(int reg, int sel, uint32_t v)
{
	access_('t', reg, sel);
	switch (reg * 8 + sel) {
	case 16 * 8: cfg0 = v; writes_cfg++; break;
	case 25 * 8: ctl[0] = v; break;
	case 25 * 8 + 1: cnt[0] = v; break;
	case 25 * 8 + 2: ctl[1] = v; break;
	case 25 * 8 + 3: cnt[1] = v; break;
	}
}

int main(int argc, char **argv)
{
	int mode = argc > 1 ? atoi(argv[1]) : 0;

	trap_kind = argc > 2 ? argv[2] : NULL;
	cfg0 = 0x80000483u;
	frog_perf_start(mode == 1);
	frog_perf_window(1);
	for (int i = 0; i < 10; i++)
		frog_perf_frame();
	frog_perf_window(0);
	frog_perf_report();
	printf("sim kinds=%s\n", kinds + 1);
	printf("sim cp0_accesses=%u cfg_after=0x%08x cfg_writes=%d\n", accesses, (unsigned)cfg0, writes_cfg);
	return 0;
}
