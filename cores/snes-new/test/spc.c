/* SPDX-License-Identifier: MIT
 *
 * test/spc.c FILE.json...: runs spc.h over the tests of github.com/SingleStepTests/spc700: registers,
 * memory, and each cycle: read or write, address and value, or a wait.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static uint8_t mem[65536];
static struct { char kind; int a, v; } did[64];
static int n;

static void note(char kind, int a, int v)
{
	if (n < 64)
		did[n].kind = kind, did[n].a = a, did[n].v = v;
	n++;
}
static uint8_t rd(uint16_t a) { note('r', a, mem[a]); return mem[a]; }
static void wr(uint16_t a, uint8_t v) { note('w', a, v); mem[a] = v; }
#define SPC_R(a) rd(a)
#define SPC_W(a, v) wr(a, v)
#define SPC_IDLE() note('-', -1, -1)
#include "../spc.h"

/* only as much of JSON as these files hold */
static const char *p;
static void past(const char *what)
{
	p = strstr(p, what);
	if (!p) {
		printf("this is not one of the tests\n");
		exit(2);
	}
	p += strlen(what);
}
static int number(void)			/* -1: null */
{
	while (*p != 'n' && !isdigit((unsigned char)*p))
		p++;
	if (*p == 'n') {
		p += 4;
		return -1;
	}
	return (int)strtol(p, (char **)&p, 10);
}
static int more(void)			/* in a list of lists: is there another one? */
{
	while (*p != '[' && *p != ']')
		p++;
	return *p++ == '[';
}
static void registers(spc_t *c)		/* in any order */
{
	const char *end = strstr(p, "\"ram\"");

	while (p < end) {
		char *k = strchr(p, '"') + 1;
		int v;

		if (k > end)
			break;
		p = strchr(k, ':');
		v = number();
		if (!strncmp(k, "pc", 2)) c->pc = (uint16_t)v;
		else if (!strncmp(k, "psw", 3)) c->p = (uint8_t)v;
		else if (!strncmp(k, "sp", 2)) c->s = (uint8_t)v;
		else if (*k == 'a') c->a = (uint8_t)v;
		else if (*k == 'x') c->x = (uint8_t)v;
		else if (*k == 'y') c->y = (uint8_t)v;
	}
	past("\"ram\":");
	while (*p++ != '[')
		;
}
int main(int argc, char **argv)
{
	int all = 0;

	for (int i = 1; i < argc; i++) {
		FILE *f = fopen(argv[i], "rb");
		long size;
		char *text;
		int tests = 0, wrong = 0, order = 0;

		if (!f)
			return 2;
		fseek(f, 0, SEEK_END);
		size = ftell(f);
		rewind(f);
		text = malloc((size_t)size + 1);
		if (!text || fread(text, 1, (size_t)size, f) != (size_t)size)
			return 2;
		text[size] = 0;
		fclose(f);
		for (p = text; strstr(p, "\"initial\""); tests++) {
			spc_t c, e;
			int bad = 0, late = 0, k = 0;

			memset(&c, 0, sizeof(c));
			memset(&e, 0, sizeof(e));
			past("\"initial\"");
			registers(&c);
			while (more()) {
				int a = number();

				mem[a] = (uint8_t)number();
				past("]");
			}
			n = 0;
			spc_step(&c);
			while (c.stopped && n < 7)	/* the tests list 7 cycles of a processor that stands */
				spc_step(&c);
			past("\"final\"");
			registers(&e);
			while (more()) {
				int a = number();

				bad |= mem[a] != number();
				past("]");
			}
			past("\"cycles\":");
			while (*p++ != '[')
				;
			for (; more(); k++) {
				int a = number(), v = number();
				char kind;

				p = strchr(p, '"') + 1;
				kind = *p == 'w' ? p[1] == 'r' ? 'w' : '-' : 'r';
				past("]");
				if (k >= n || did[k].kind != kind || (kind != '-' && did[k].a != a) || (kind != '-' && v >= 0 && did[k].v != v))
					late = 1;
			}
			c.stopped = 0;
			bad |= c.pc != e.pc || c.a != e.a || c.x != e.x || c.y != e.y || c.s != e.s || c.p != e.p;
			wrong += bad;
			order += late || k != n;
		}
		if (wrong || order)
			printf("%s: %d tests, %d with a wrong result, %d with other cycles\n", argv[i], tests, wrong, order);
		all += wrong != 0;
		free(text);
	}
	return all != 0;
}
