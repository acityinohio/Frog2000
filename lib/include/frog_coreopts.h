/* SPDX-License-Identifier: MIT
 *
 * frog_coreopts.h: the fixed core options of Frog2000 (there are no settings).
 * One table, used by the player (RETRO_ENVIRONMENT_GET_VARIABLE) and by the
 * Frog2000 build of frogbench (--frog2000), so "Frog2000 headless" benchmark jobs
 * run exactly the shipped configuration.  A key not in the table gets the
 * core's own default (the player answers GET_VARIABLE with NULL).
 */
#ifndef FROG_COREOPTS_H
#define FROG_COREOPTS_H

typedef struct {
	const char *core;  /* "gambatte", "quicknes", "picodrive", "snes9x2005", "gpsp_multicore", "pce_fast" */
	const char *key;
	const char *value;
} frog_coreopt_t;

extern const frog_coreopt_t frog_coreopts[];   /* terminated by {0,0,0} */
const char *frog_core_option(const char *core, const char *key);

#endif
