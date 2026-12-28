/* SPDX-License-Identifier: MIT
 *
 * fatnames: launcher stand-in for test/qemu/probe_fatnames.py.
 *
 * Writes the boot image name, as a user copying the card on Linux would,
 * through the guest's own vfat driver (mounted by frog2000-init with
 * shortname=mixed, the Linux default): /probe-lower/bisrv.asd and
 * /probe-upper/BISRV.ASD, each alone in a fresh directory.  Then syncs and
 * prints "frog2000-test: fatnames done".  The harness counts the raw
 * directory slots offline (tools/fatprobe.py), which checks the
 * model in tools/mksd.sh (lower case: 4 slots, upper case: 3).
 */
#include <sys/stat.h>
#include "tg.h"

static int put(const char *dir, const char *name)
{
	char path[128];
	int fd;

	if (mkdir(dir, 0755) != 0 && errno != EEXIST)
		return -errno;
	snprintf(path, sizeof path, "%s/%s", dir, name);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0)
		return -errno;
	(void)write(fd, "fatnames probe\n", 15);
	fsync(fd);
	close(fd);
	return 0;
}

int main(void)
{
	int a = put("/mnt/sd/probe-lower", "bisrv.asd");
	int b = put("/mnt/sd/probe-upper", "BISRV.ASD");

	sync();
	tg_mark("fatnames done lower=%d upper=%d", a, b);
	for (;;)
		pause();
}
