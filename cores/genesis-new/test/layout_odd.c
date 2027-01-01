/* SPDX-License-Identifier: MIT
 *
 * test/layout_odd.c: for test/layout.sh: C that is unusual for the scripts that change what the compiler wrote
 * (layout/cc.sh), compiled with them and without.  It prints one number, which has to be the same.  The core has little
 * of this; who adds such a function to it shall not find out on the console.
 */
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define ALONE __attribute__((noinline, noclone))
typedef struct { int a, b, c, d; } four_t;
static int small, other[20], big[500], init = 7;
int shared_small[3];
static uint8_t bytes[13];
static jmp_buf back;

ALONE int five(int a, int b, int c, int d, int e) { small += a; other[b & 15] += e; return a * 3 + b - c * d + e; }
ALONE int seven(int a, int b, int c, int d, int e, int f, int g)
{
	return a + 2 * b + 3 * c + 5 * d + 7 * e + 11 * f + 13 * g;
}
/* The last call finds its fifth value on the stack, where this one got its own, which it does not read, ... */
ALONE int gives_on(int a, int b, int c, int d, int e) { (void)e; return five(a, b + 1, c, d, b); }
/* ... or the value only goes from one place there to another, through a register that is kept for the one who called */
ALONE int carries(int a, int b, int c, int d, int e, int f, int g)
{
	int x = five(b, e, 1, 2, 3);

	if (e)
		x += five(x, d, a, 7, g);
	return seven(a, x, c + 1, d, 63390, 0, f);
}
/* another file could have the one that counts */
__attribute__((weak, noinline)) int weak_one(int a) { small ^= a; return a * 5 + other[a & 15]; }
ALONE int asks_weak(int a) { return weak_one(a) + 1; }
int second_name(int a) __attribute__((alias("asks_weak")));
ALONE static long long wide(int a, unsigned b) { return (long long)a * b + small; }
ALONE static four_t give(int a) { return (four_t){ a, a + small, a * 2, other[a & 15] }; }
ALONE int takes(four_t f, int k) { return f.a + f.b * 2 + f.c * 3 + f.d * k; }
ALONE int sum(int n, ...)
{
	va_list v;
	int s = 0;

	va_start(v, n);
	while (n--)
		s += va_arg(v, int);
	va_end(v);
	return s;
}
__attribute__((noreturn, noinline)) static void gone(int a) { small = a; longjmp(back, a | 1); }
ALONE int jumps(int a)
{
	volatile int k = a;
	int r = setjmp(back);

	if (r)
		return r + k + small;
	k++;
	if (a & 1)
		gone(a * 3);
	return k;
}
ALONE int table(int a, int b)
{
	switch (a & 15) {
	case 0: return b;
	case 1: return b + 1;
	case 2: return five(b, 1, 2, 3, 4);
	case 3: return b * b;
	case 4: small = b; return 2;
	case 5: return small;
	case 6: return other[b & 15];
	case 7: return b / (a | 1);
	case 8: return b % (a | 3);
	case 9: return gives_on(a, b, 1, 2, 3);
	case 11: return b >> 3;
	default: return init++;
	}
}
ALONE int goes(int a)					/* a table of places that is no switch */
{
	static void *const to[] = { &&x, &&y, &&z };
	int s = 0;

	for (int i = 0; i < 9; i++) {
		goto *to[(unsigned)(a >> i) % 3];
x:		s += i;
		continue;
y:		s ^= small;
		continue;
z:		s += other[i];
	}
	return s;
}
ALONE int counts(unsigned a)				/* assembly in the middle */
{
	int r;

	__asm__("clz %0, %1" : "=r"(r) : "r"(a));
	small += r;
	return r + other[2];
}
static int (*const some[])(int) = { weak_one, asks_weak, second_name, jumps, goes };
ALONE int through(unsigned k, int a) { return some[k % 5](a); }
ALONE int arrays(int i)
{
	big[i & 255]++;
	bytes[(unsigned)i % 13] += (uint8_t)i;
	shared_small[(unsigned)i % 3] += bytes[(unsigned)i % 13];
	return big[i * 7 & 255] + shared_small[1];
}
ALONE unsigned anywhere(const char *p)
{
	unsigned v, w;

	memcpy(&v, p, 4);
	memcpy(&w, p + 5, 4);
	return v * 31 + w;
}
ALONE int copies(int a)
{
	four_t f[2];

	f[0] = give(a);
	f[1] = f[0];
	f[1].c = f[0].d;
	return takes(f[1], a) + takes(f[0], 3);
}

/* gcc makes a copy of it for the one value of mode, "part.constprop.0", and has no register for its address in many() */
__attribute__((noinline)) static int part(char *to, const char *from, int most, int mode)
{
	int n = (int)strlen(from);

	if (mode > 2 && n > most)
		n = most;
	if (!n)
		return -1;
	memcpy(to, from, (size_t)n);
	to[n] = 0;
	return n;
}
ALONE int many(const char *const *v, int n, int a, int b, int c, int d)
{
	char t[32], u[32];
	int s = 0, last = 0, x = a * b, y = c * d, z = a + d;

	for (int i = 0; i < n; i++) {
		if (part(t, v[i], 31, 3) < 0)
			continue;
		s += t[0] * a + b;
		last ^= s + x;
		for (int k = i + 1; k < n; k++) {
			int m = part(u, v[k], 31, 3);

			if (m > 4) {
				s += u[1] * c + m * d + y;
				last += (int)strlen(u) * z + strcmp(t, u);
			} else
				s -= x + k;
			z += m;
			y ^= z;
		}
		x += last;
	}
	return s + last + x + y + z;
}

int main(void)
{
	static const char text[] = "the strange ones, all of them";
	static const char *const words[] = { "one", "", "three", "and some more", "x" };
	unsigned h = 1;

#define H(x) h = h * 1103515245 + 12345 + (unsigned)(x)
	for (int i = 0; i < 1000; i++) {
		int a = (int)(h >> 7), b = (int)(h >> 19);

		H(five(a, b, 3, 4, 5));
		H(gives_on(a, b, i, 4, 9));
		H(carries(1, a, 3, b, 5, i, 7));
		H(asks_weak(b));
		H(second_name(a));
		H(wide(a, (unsigned)b));
		H(wide(a, (unsigned)b) >> 32);
		H(copies(b));
		H(sum(4, a, b, i, 7));
		H(jumps(a & 1023));
		H(table(a, b));
		H(goes(a & 0xffffff));
		H(counts((unsigned)a));
		H(through((unsigned)b, a & 1023));
		H(arrays(b));
		H(anywhere(text + (i & 15)));
		H(many(words, 5, i, a & 255, b & 255, 4));
		H(small + other[i & 15]);
	}
	printf("%08x\n", h);
	return 0;
}
