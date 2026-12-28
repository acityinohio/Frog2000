/* SPDX-License-Identifier: MIT
 *
 * frog_log.c: the passive health log (frog_log.h).
 */
#define _GNU_SOURCE
#include "frog_log.h"
#include "frog_sys.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define LOG FROG_SD "/system/frog2000-log.txt"
#define LOG_OLD FROG_SD "/system/frog2000-log.old.txt"
#define BOOT_MARK FROG_TMP_DIR "/frog2000-log-boot"

/* A line that goes over a cluster's end takes a new cluster: a change in the
 * FAT and one in the directory (the size), and a power cut can fall between
 * them.  vfat's fsync() of the file writes the size first: a size without
 * clusters, and the card is read-only as soon as the kernel reads there.  So
 * the directory is synced before (that writes the FAT alone), which leaves a
 * cluster more than the size needs.  That would do the same harm when the file
 * grows again ("clusters badly computed"), so before it grows the file is cut
 * to its own size: vfat then frees what is left over.  Lines that end in the
 * cluster they begin in, nearly all, do none of this. */
int frog_log_write(int fd, const void *buf, size_t n)
{
	struct stat st;
	int dir, grow, r = 0;

	if (fstat(fd, &st) < 0)
		return -errno;
	grow = st.st_blksize > 0 && n > 0 &&
	       (st.st_size == 0 || (st.st_size - 1) / st.st_blksize !=
				   (st.st_size + (off_t)n - 1) / st.st_blksize);
	if (grow && st.st_size > 0 && ftruncate(fd, st.st_size) < 0)
		return -errno;
	if (write(fd, buf, n) != (ssize_t)n)
		r = -EIO;
	if (grow) {
		dir = open(FROG_SD "/system", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		if ((dir < 0 || fdatasync(dir) < 0) && !r)
			r = -errno;     /* the file's own fsync is still worth it */
		if (dir >= 0)
			close(dir);
	}
	if (fsync(fd) < 0 && !r)
		r = -errno;
	return r;
}

int frog_log_append(const char *line)
{
	char buf[FROG_LOG_LINE_MAX + 1];
	struct stat st;
	size_t n = strlen(line);
	int fd, r;

	if (n > FROG_LOG_LINE_MAX - 1)
		n = FROG_LOG_LINE_MAX - 1;
	memcpy(buf, line, n);
	if (!n || buf[n - 1] != '\n')
		buf[n++] = '\n';
	if (stat(LOG, &st) == 0 && st.st_size > FROG_LOG_CAP)
		return -EFBIG;
	fd = open(LOG, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
	if (fd < 0)
		return -errno;
	r = frog_log_write(fd, buf, n);
	close(fd);
	return r;
}

int frog_log_boot_first(void)
{
	int fd = open(BOOT_MARK, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);

	if (fd < 0)
		return 0;
	close(fd);
	return 1;
}

void frog_log_rotate(void)
{
	struct stat st;

	if (stat(LOG, &st) == 0 && st.st_size > FROG_LOG_ROTATE)
		(void)rename(LOG, LOG_OLD);
}
