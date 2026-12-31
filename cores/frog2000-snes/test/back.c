/* SPDX-License-Identifier: MIT
 *
 * test/back.c: a state is loaded while the core runs, as a player does it in the middle of a game.  tools/pr-run.c loads one
 * only before the first picture.  Linked with -Wl,--wrap=retro_run; BACK=A:B in the environment: the state before picture A
 * is loaded before picture B.
 */
#include <stdio.h>
#include <stdlib.h>
#include "libretro.h"

void __real_retro_run(void);
void __wrap_retro_run(void);
void __wrap_retro_run(void)
{
	static unsigned now, from = ~0u, to = ~0u;
	static void *kept;
	size_t n = retro_serialize_size();

	if (!now && getenv("BACK"))
		sscanf(getenv("BACK"), "%u:%u", &from, &to);
	if (now == from && (!(kept = malloc(n)) || !retro_serialize(kept, n)))
		exit(5);
	if (now++ == to && (!kept || !retro_unserialize(kept, n)))
		exit(6);
	__real_retro_run();
}
