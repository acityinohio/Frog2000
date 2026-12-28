/* SPDX-License-Identifier: MIT
 *
 * adcprobe: guest-side check of the QEMU "battery-raw" knob (docs/design.md §3.4).
 *
 * Reads SAR ADC reg0 at KSEG1 0xB8818400 and reports dout (bits 23:16),
 * int_st (bit 8) and int_en (bit 0) on the UART:
 *   frog2000-test: adc boot reg0=0x... dout=N int_st=N int_en=N ...
 *   frog2000-test: adc ack ...        one frog_batt "acked mode" step
 *   frog2000-test: adc change t_ms=T dout=N reg0=0x...   on every change
 *   frog2000-test: adc tick t_ms=T dout=N                every 5 s
 * Arguments (any order; frogbench-run passes a ROM path first, ignored):
 *   --secs=N       run time (default 120)
 *   --biosprobe    also create /mnt/sd/biosprobe/bisrv.asd (lowercase) and
 *                  /mnt/sd/biosprobe2/BISRV.ASD through this Linux vfat
 *                  mount, so the harness can count the directory entries a
 *                  Linux writer produces (bootloader 4n/4n+1 quirk).
 * Never writes reg1..reg3; the only reg0 write is the acked-mode step
 * (bit 8 = 1, bit 0 = 0), which frog_batt also performs.
 */
#include <stdlib.h>
#include <sys/stat.h>
#include "tg.h"

static void probe_file(const char *dir, const char *name)
{
	char path[128];
	int fd;

	(void)mkdir(dir, 0755);
	snprintf(path, sizeof path, "%s/%s", dir, name);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) {
		tg_mark("biosprobe open %s failed errno=%d", path, errno);
		return;
	}
	(void)write(fd, "asd", 3);
	fsync(fd);
	close(fd);
	fd = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (fd >= 0) {
		fsync(fd);
		close(fd);
	}
	sync();
	tg_mark("biosprobe wrote %s", path);
}

int main(int argc, char **argv)
{
	volatile uint32_t *adc = TG_KSEG1_32(TG_ADC_PHYS);
	unsigned secs = 120;
	int biosprobe = 0;

	for (int i = 1; i < argc; i++) {
		if (!strncmp(argv[i], "--secs=", 7))
			secs = (unsigned)strtoul(argv[i] + 7, NULL, 10);
		else if (!strcmp(argv[i], "--biosprobe"))
			biosprobe = 1;
	}
	uint64_t t0 = tg_now_ms();
	uint32_t r0 = adc[0];
	tg_mark("adc boot reg0=0x%08x dout=%u int_st=%u int_en=%u reg1=0x%08x reg2=0x%08x reg3=0x%08x",
		(unsigned)r0, (unsigned)((r0 >> 16) & 0xff), (unsigned)((r0 >> 8) & 1),
		(unsigned)(r0 & 1), (unsigned)adc[1], (unsigned)adc[2], (unsigned)adc[3]);

	/* One frog_batt acked-mode step: bit8 set means a fresh conversion;
	 * take dout, then write bit8 (bit0 = 0) to acknowledge, and see what
	 * int_st reads right after and 1 ms later. */
	uint32_t before = adc[0];
	adc[0] = (before & ~1u) | 0x100u;
	uint32_t after = adc[0];
	tg_sleep_ms(1);
	uint32_t later = adc[0];
	tg_mark("adc ack before=0x%08x after=0x%08x after_1ms=0x%08x int_st_before=%u int_st_after=%u int_st_1ms=%u int_en_after=%u",
		(unsigned)before, (unsigned)after, (unsigned)later, (unsigned)((before >> 8) & 1),
		(unsigned)((after >> 8) & 1), (unsigned)((later >> 8) & 1), (unsigned)(after & 1));

	if (biosprobe) {
		probe_file("/mnt/sd/biosprobe", "bisrv.asd");
		probe_file("/mnt/sd/biosprobe2", "BISRV.ASD");
	}

	unsigned last = (r0 >> 16) & 0xff;
	uint64_t next_tick = t0;
	tg_mark("adc start secs=%u", secs);
	for (;;) {
		uint64_t now = tg_now_ms();
		uint32_t r = adc[0];
		unsigned dout = (r >> 16) & 0xff;

		if (dout != last) {
			tg_mark("adc change t_ms=%llu dout=%u reg0=0x%08x",
				(unsigned long long)(now - t0), dout, (unsigned)r);
			last = dout;
		}
		if (now >= next_tick) {
			tg_mark("adc tick t_ms=%llu dout=%u", (unsigned long long)(now - t0), dout);
			next_tick = now + 5000;
		}
		if (now - t0 >= (uint64_t)secs * 1000u)
			break;
		tg_sleep_ms(100);
	}
	tg_mark("adc done dout=%u", last);
	return 0;
}
