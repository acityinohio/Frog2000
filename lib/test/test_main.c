/* SPDX-License-Identifier: MIT
 *
 * test_main.c: runs every libfrog unit test (or those whose name starts
 * with argv[1]).  Exit status 0 only when every check passed and no file
 * descriptor was created without O_CLOEXEC.
 */
#define _GNU_SOURCE
#include "ftest.h"

#include <stdlib.h>
#include <string.h>

unsigned long ft_checks, ft_failures;
const char *ft_current = "";

#define T(name) void name(void);
#include "tests.def"
#undef T

static const struct {
	const char *name;
	void (*fn)(void);
} tests[] = {
#define T(name) { #name, name },
#include "tests.def"
#undef T
};

int main(int argc, char **argv)
{
	const char *filter = argc > 1 ? argv[1] : NULL;
	unsigned long before;
	size_t i;
	int ran = 0;

	/* frog_mark() and frog_debug_enabled() are cached on first use */
	setenv("FROG_HOST_DEBUG", "1", 1);
	{
		static char mark[1024];

		snprintf(mark, sizeof(mark), "%s/marks.log", fx_tmpdir("mark"));
		setenv("FROG_HOST_MARK_FILE", mark, 1);
	}
	for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		if (filter && strncmp(tests[i].name, filter, strlen(filter)) != 0)
			continue;
		ft_current = tests[i].name;
		before = ft_failures;
		tests[i].fn();
		printf("%s %s\n", ft_failures == before ? "ok  " : "FAIL", tests[i].name);
		fflush(stdout);
		ran++;
	}
	ft_current = "cloexec";
	CHECK_EQ(fx_cloexec_violations(), 0);
	printf("checks=%lu failures=%lu tests=%d opens_audited=%lu cloexec_violations=%lu\n",
	       ft_checks, ft_failures, ran, fx_opens_seen(), fx_cloexec_violations());
	return ft_failures || !ran ? 1 : 0;
}
