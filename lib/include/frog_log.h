/* SPDX-License-Identifier: MIT
 *
 * frog_log.h: the passive health log FROG_SD/system/frog2000-log.txt
 * (docs/design.md 6.5 "Audio", round 4; the display session lines of
 * frog_screen.c go to the same file).
 *
 * frog_log_append(): one open(O_APPEND | O_CREAT), one write() of one line
 * (at most FROG_LOG_LINE_MAX bytes, a newline added when missing) by
 * frog_log_write(), close.  Nothing is written while the file is over
 * FROG_LOG_CAP (the rotation, below, did not run).  Information only: every
 * failure is ignored by the callers.
 *
 * frog_log_write(): adds to the end of a file in /system (fd at its end, or
 * O_APPEND) and syncs it, so that a power cut at any moment leaves a card that
 * can be written on.  0 or -errno.  Safe in a signal handler.
 *
 * Rotation: frog2000-init renames a log over 256 KiB to frog2000-log.old.txt
 * once per boot, right after the SD card is mounted (frog_log_rotate() is
 * the same rule for tools that run without init).
 *
 * frog_log_boot_first(): 1 for the first caller after a boot (a marker in
 * FROG_TMP_DIR), else 0; the player writes its B lines then.
 */
#ifndef FROG_LOG_H
#define FROG_LOG_H

#include <stddef.h>

#define FROG_LOG_LINE_MAX 480
#define FROG_LOG_ROTATE (256 * 1024)
#define FROG_LOG_CAP (512 * 1024)

int frog_log_append(const char *line);
int frog_log_write(int fd, const void *buf, size_t n);
int frog_log_boot_first(void);
void frog_log_rotate(void);

#endif
