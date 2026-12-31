/* SPDX-License-Identifier: MIT
 *
 * test/fx_made.h: for test/fx.sh, in front of chips/fx.c: the code that it makes goes by the test, fx.c, on its way
 */
#include <stdint.h>
void fx_made(uint32_t *from, uint32_t *to);
#define __builtin___clear_cache(from, to) fx_made((uint32_t *)(void *)(from), (uint32_t *)(void *)(to))
