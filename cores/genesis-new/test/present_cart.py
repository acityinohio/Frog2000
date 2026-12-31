#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""present_cart.py [GROUP ...]: compares cartridges and save files with the present core.

Small cartridges of our own, one for each case; no game is needed.  For the save files a small front end is built with both cores: it loads a
cartridge, puts a save file into the memory that the core gives, as the player does, runs some pictures and writes the memory out again.  So a file
goes from one core through the other and back.  Groups, all if none is given:
save, small, eeprom, countries, chips, banks, small_banks, lockon, files.

What it takes: see present.py; for the front end also the cross compiler and the present core built by cores/build.sh ($OUT/cores).  Without them
the groups that need it are skipped, and it says so.  Returns 1 if there is a difference that nobody has explained.

The present core is no judge: facts/cartridges.md is.  These differences are known, the list KNOWN below names each with the fact
that we go by.  If one of them is not met any more, it says so.

Written from: facts/cartridges.md; what the present core does was seen from outside.  No source of an emulator was read for it.
"""
import os
import random
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

import present as P

KNOWN = {       # name: what is different
    "new memory": "holds FF here (4.9), 00 there",
    "no entry": "no memory if the program never speaks of any (4.6); there always 16 KB",
    "one word": "an entry of a single word is an EEPROM (4.4); there battery memory of 2 bytes",
    "chip": "an EEPROM has the bytes of its chip (5.7); there 8 KB, and only the first 128 bytes are used",
    "on top": "Sonic & Knuckles: the entry is that of the cartridge on top of it (6.4); there 16 KB",
    "wrong entry": "no entry, or addresses that cannot be right: 64 KB at 200000 (4.5, 4.6); there 16 KB",
    "too long": "an entry of more than 64 KB: the first 64 KB (4.5); there all of it",
    "protected": "bit 1 of A130F1 protects the memory (4.7); there it does nothing",
    "always there": "memory that has nothing below it does not need A130F1 (4.8); there 0 hides it, too",
    "no chip": "where no chip answers there is what was last on the bus (2.1, 4.10); there 00",
    "repeats": "a program smaller than its room is seen again (2.2, 2.3, 6.5); there 00",
    "small program": "up to 48 KB there are no registers and no memory (8.1); there 32 KB",
    "number too large": "a bank that the program does not have: lines that are not there do not count (2.3); there it is not switched",
    "shift": "FFFC bits 1 and 0 add 8, 16, 24 to a bank (8.4); there nothing",
    "first bank": "Codemasters: bank 0 at 8000 when it starts (8.7); there 2",
    "anywhere": "Codemasters: a write anywhere in the 16 KB chooses the bank there (8.7); there only one to its first address",
    "Janggun": "the board of Janggun-ui Adeul is told by its writes (9.4); there that takes the real game, it seems",
    "word": "a word at A130Fx puts its lower half on the odd address (machine.md 2.5); there it does nothing",
    "Japan first": "a game for Japan and Europe runs as in Japan, 60 Hz (3.7); there as in Europe, 50 Hz",
    "E and a digit": "E beside a digit means Europe (3.5, 3.6); there it means nothing, and the game runs as in America",
    "copier": "512 bytes in front of a program are taken off, also if it is not interleaved (1.4); there it does not start",
}

FRONT = r"""
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "frog_coreopts.h"
static void quiet(enum retro_log_level l, const char *f, ...) { (void)l; (void)f; }
static bool env(unsigned c, void *d)
{
	struct retro_variable *v = d;

	switch (c) {
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)d)->log = quiet; return true;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **)d = "/nowhere"; return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: v->value = v->key ? frog_core_option("picodrive", v->key) : NULL; return v->value != NULL;
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)d = false; return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: case RETRO_ENVIRONMENT_SET_GEOMETRY: case RETRO_ENVIRONMENT_SET_VARIABLES: return true;
	default: return false;
	}
}
static void video(const void *d, unsigned x, unsigned y, size_t p) { (void)d; (void)x; (void)y; (void)p; }
static size_t batch(const int16_t *d, size_t n) { (void)d; return n; }
static void one(int16_t l, int16_t r) { (void)l; (void)r; }
static void poll(void) { }
static int16_t input(unsigned p, unsigned d, unsigned i, unsigned k) { (void)p; (void)d; (void)i; (void)k; return 0; }
static char *file(const char *name, size_t *n)
{
	FILE *f = fopen(name, "rb");
	char *p;

	if (!f)
		exit(2);
	fseek(f, 0, SEEK_END);
	*n = (size_t)ftell(f);
	rewind(f);
	p = malloc(*n + 1);
	if (fread(p, 1, *n, f) != *n)
		exit(2);
	fclose(f);
	return p;
}
/* front CARTRIDGE PICTURES FILE-BEFORE FILE-NEW FILE-AFTER: prints the size of the memory, pictures in a second, region */
int main(int c, char **v)
{
	struct retro_system_info info;
	struct retro_system_av_info av;
	struct retro_game_info g = { v[1], NULL, 0, NULL };
	size_t n, size;
	uint8_t *m;
	FILE *f;

	if (c != 6)
		return 2;
	memset(&info, 0, sizeof(info));
	memset(&av, 0, sizeof(av));
	retro_set_environment(env);
	retro_set_video_refresh(video);
	retro_set_audio_sample(one);
	retro_set_audio_sample_batch(batch);
	retro_set_input_poll(poll);
	retro_set_input_state(input);
	retro_get_system_info(&info);
	retro_init();
	if (!info.need_fullpath)
		g.data = file(v[1], &g.size);
	if (!retro_load_game(&g)) {
		printf("\n=refused");
		return 0;
	}
	retro_get_system_av_info(&av);
	m = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	size = m ? retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) : 0;
	printf("\n=%u %.3f %u", (unsigned)size, av.timing.fps, retro_get_region());
	f = fopen(v[4], "wb");
	fwrite(m, 1, size, f);
	fclose(f);
	if (*v[3]) {
		char *p = file(v[3], &n);

		memcpy(m, p, n < size ? n : size);
	}
	for (int i = atoi(v[2]); i; i--)
		retro_run();
	f = fopen(v[5], "wb");
	fwrite(m, 1, size, f);
	return fclose(f);
}
"""
NEW, OLD = os.path.join(P.WORK, "front-new"), os.path.join(P.WORK, "front-present")
PLACE = 0x10000                 # the programs show one word from each of these
chance = random.Random(2026)
explained, wrong = {}, []


def build():
    """the front end with each core; False: there is no cross compiler or no present core"""
    os.makedirs(P.WORK, exist_ok=True)
    with tempfile.TemporaryDirectory() as d:
        with open(d + "/front.c", "w") as f:
            f.write(FRONT)
        script = """
            . "$TOP/cores/common.sh"
            I="-I$LRINC -I$TOP/lib/include"; O="$TOP/lib/src/frog_coreopts.c"
            [ -e "$OUT/cores/picodrive.a" ]
            gcc -std=gnu11 -O2 -w $I "-I$HERE" -o "$NEW" front.c "$O" $(ls "$HERE"/*.c | grep -v /run.c) -lm
            "${X}gcc" -O2 -w $I -c front.c "$O"
            "${X}g++" -static -no-pie -Wl,--gc-sections -o "$OLD" front.o frog_coreopts.o "$OUT/cores/picodrive.a" "$OUT/cores/lrc.a" -lm"""
        env = dict(os.environ, TOP=P.TOP, HERE=P.HERE, NEW=NEW, OLD=OLD)
        return subprocess.run(["sh", "-euc", script], cwd=d, env=env, stderr=subprocess.DEVNULL).returncode == 0


def front(core, rom, before=b"", kind="gen", frames=6):
    """returns the length of the save memory, "pictures region", the memory when it is new, and the memory afterwards"""
    with tempfile.TemporaryDirectory() as d:
        game = d + "/g." + kind
        for name, data in (game, rom), (d + "/before", before):
            with open(name, "wb") as f:
                f.write(data)
        run = ["setarch", "-R", P.QEMU, "-cpu", "24Kc", OLD] if core == OLD else [NEW]
        out = subprocess.run(run + [game, str(frames), d + "/before", d + "/new", d + "/after"], stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL, check=True).stdout.decode(errors="replace").split("\n=")[1].split("\n")[0].split()
        if out == ["refused"]:
            return 0, "refused", b"", b""
        with open(d + "/new", "rb") as f, open(d + "/after", "rb") as g:
            return int(out[0]), " ".join(out[1:]), f.read(), g.read()


def same(what, new, old, why=None):
    """one comparison; why: the name of the known difference that this must be, if there is one"""
    if new == old:
        return "the same"
    if why:
        KNOWN[why]                      # a name that is not in the list is a fault of this script
        return why
    wrong.append("%s: here %s, there %s" % (what, new, old))
    return "different"


def all_of(cases, one):
    with ThreadPoolExecutor(2) as t:
        return [n for part in t.map(one, cases) for n in part]


def rams(rom, kind="gen", frames=6):
    return P.here(rom, frames, kind=kind).ram, P.there(rom, frames, kind=kind).ram


# ---------------------------------------------------------------- save files

def there_and_back(what, rom, kind="gen", why=None, frames=6):
    """A file goes into both, and what the game makes of it is the same.  Then what one core has written goes into the other"""
    first = second = chance.randbytes(0x10000)
    for turn in "the same file", "exchanged", "and back":
        long, _, new, a = front(NEW, rom, first, kind, frames)
        old_long, _, old_new, b = front(OLD, rom, second, kind, frames)
        if turn == "the same file":
            yield same(what + ", length", long, old_long, why)
            if why in ("no entry", "small program", "one word"):
                return
            a_new, b_new = sorted(set(new)), sorted(set(old_new))
            yield same(what + ", new", a_new, b_new, "new memory" if (a_new, b_new) == ([255], [0]) else None)
        n = 128 if why == "chip" else min(long, old_long)
        at = [i for i in range(n) if a[i] != b[i]]
        yield same(what + ", " + turn, "%d other bytes from %x on" % (len(at), at[0]) if at else "", "")
        first, second = b, a


def head(rom, entry=None, at=0x1b0):
    b = bytearray(rom)
    if entry:
        b[at:at + 12] = b"RA" + bytes(entry[:2]) + entry[2].to_bytes(4, "big") + entry[3].to_bytes(4, "big")
    return bytes(b)


def uses(first, last, lanes, switch):
    """a program that reads the memory, writes what it has read plus 3 to other places, and also to both ends; each lane that has a chip"""
    start, step = (first & ~1) + (lanes == 1), 1 if lanes == 3 else 2
    text = "" if switch is None else "	move.b #%d, 0xa130f1\n" % switch
    for a in range(start, start + 8 * step, step):
        text += "	move.b 0x%x, %%d0\n	addq.b #3, %%d0\n	move.b %%d0, 0x%x\n" % (a, a + 0x20)
    if lanes == 3:
        text += "	lea 0x%x, %%a0\n	move.w 8(%%a0), 0x40(%%a0)\n	move.l 10(%%a0), 0x46(%%a0)\n	move.w #0x1234, 0x50(%%a0)\n" % (first & ~1)
        text += "	move.b #0x56, 0x%x\n" % (last & ~1)
    return text + "	move.b #0x78, 0x%x\n" % ((last & ~1) + (lanes & 1))


def save():
    E, NO = 0xe0, None
    cases = [       # kind, first and last address, length of the program, what goes to A130F1, known difference
        (0xf8, 0x200001, 0x203fff, 0x20000, NO, None), (0xf8, 0x200000, 0x203fff, 0x20000, NO, None),
        (0xf0, 0x200000, 0x203ffe, 0x20000, NO, None), (E, 0x200000, 0x203fff, 0x20000, NO, None), (E, 0x200000, 0x20ffff, 0x20000, NO, None),
        (0xf8, 0x200001, 0x20ffff, 0x20000, NO, None), (0xf8, 0x200001, 0x2003ff, 0x20000, NO, None), (0xf8, 0x300001, 0x303fff, 0x20000, NO, None),
        (0xb8, 0x200001, 0x203fff, 0x20000, NO, None), (0xa0, 0x200000, 0x203fff, 0x20000, NO, None),
        (0xf8, 0x200001, 0x203fff, 0x300000, 1, None), (0xf0, 0x200000, 0x203ffe, 0x300000, 1, None), (E, 0x200000, 0x203fff, 0x300000, 1, None),
        (E, 0x200000, 0x203fff, 0x300000, 0, None), (E, 0x200000, 0x203fff, 0x300000, NO, None), (E, 0x200000, 0x203fff, 0x20000, 1, None),
        (0xf8, 0x200001, 0x21ffff, 0x20000, NO, "too long"), (0xf8, 0x203fff, 0x200001, 0x20000, NO, "wrong entry"),
        (0xf8, 0x200001, 0x200001, 0x20000, NO, "one word"), (None, 0x200000, 0x203fff, 0x20000, NO, "wrong entry")]

    def one(case):
        kind, first, last, size, switch, why = case
        lanes = {0xf8: 1, 0xb8: 1, 0xf0: 2}.get(kind, 3)
        a, z = (first, last) if first < last else (0x200000, 0x203fff)
        what = "%s, %d KB, A130F1 %s" % ("%02X %x-%x" % (kind, first, last) if kind else "no entry", size >> 10, switch)
        rom = P.program(uses(a, min(z, a + 0xffff), lanes, switch), size)
        if kind:
            rom = head(rom, (kind, 0x20, first, last))
        return list(there_and_back(what, rom, why=why))

    def quiet(size):
        return list(there_and_back("nothing speaks of memory, %d KB" % (size >> 10), P.program("\n", size), why="no entry"))

    def protected(_):
        out = []
        for switch, size, why in (3, 0x300000, "protected"), (0, 0x20000, "always there"):
            rom = head(P.program("	move.b #%d, 0xa130f1\n	move.w #0x1234, 0x200010\n" % switch, size), (E, 0x20, 0x200000, 0x203fff))
            a, b = (front(c, rom, bytes(0x4000))[3][0x10:0x12].hex() for c in (NEW, OLD))
            out.append(same(why, a, b, why if (a, b) == {3: ("0000", "1234"), 0: ("1234", "0000")}[switch] else None))
        return out

    def on_top(_):
        rom = bytearray(head(P.program(uses(0x200001, 0x2003ff, 1, 1), 0x400000), (0xf8, 0x20, 0x200001, 0x2003ff), 0x2001b0))
        rom[0x150:0x162] = b"SONIC & KNUCKLES  "
        return list(there_and_back("lock-on", bytes(rom), why="on top"))
    return all_of(cases, one) + all_of([0x20000, 0x300000], quiet) + all_of([0], protected) + all_of([0], on_top)


def z80(items, size, everywhere=False):
    """a cartridge for the small machines.  items: (address, value): writes it; (from, to, 0): copies a byte.  everywhere: the program is in
    each bank, so that it goes on when its own is taken away"""
    code = b"\xf3\x31\xf0\xdf"                                      # DI; LD SP,DFF0
    for i in items:
        code += bytes([0x3a, i[0] & 255, i[0] >> 8, 0x32, i[1] & 255, i[1] >> 8]) if len(i) == 3 else \
            bytes([0x3e, i[1], 0x32, i[0] & 255, i[0] >> 8])        # LD A,(nn) or LD A,n; LD (nn),A
    b = bytearray((code + b"\x18\xfe").ljust(size, b"\0"))          # JR to itself
    for bank in range(1, size // 0x4000):
        b[bank * 0x4000 + 0x3f00] = bank
        if everywhere:
            b[bank * 0x4000:bank * 0x4000 + len(code) + 2] = b[:len(code) + 2]
    b[0x7ff0:0x8000] = b"TMR SEGA" + bytes(7) + b"\x4c"
    return bytes(b)


def small():
    first = [(0xfffc, 8), (0x8000, 0x8100, 0), (0x9ffe, 0x8102, 0), (0xa000, 0x8101, 0), (0xbfff, 0x9ffc, 0), (0x8001, 0x11), (0xbffe, 0x12)]
    second = [(0xfffc, 12), (0x8000, 0xbf00, 0), (0xbfff, 0xbf01, 0), (0x8001, 0x21), (0x9fff, 0x22), (0xfffc, 0), (0x8003, 0x31)]

    def one(case):
        kind, size = case
        return list(there_and_back("%s, %d KB" % (kind, size >> 10), z80(first + second, size), kind, "small program" if size <= 0xc000 else None))
    return all_of([(k, n) for k in ("sms", "gg") for n in (0x8000, 0xc000, 0x20000, 0x40000, 0x80000)], one)


SERIAL = """
	bra	main
lines:	move.b	%d5, %d4		| clock in d5, data in d6: fact 5.8, the wires of Sega
	add.b	%d4, %d4
	or.b	%d6, %d4
	move.b	%d4, 0x200001
	rts
clock:	moveq	#1, %d5
	bsr	lines
	move.b	0x200001, %d2
	andi.b	#1, %d2
	moveq	#0, %d5
	bra	lines
begin:	moveq	#1, %d6
	moveq	#1, %d5
	bsr	lines
	moveq	#0, %d6
	bsr	lines
	moveq	#0, %d5
	bra	lines
end:	moveq	#0, %d6
	bsr	lines
	moveq	#1, %d5
	bsr	lines
	moveq	#1, %d6
	bsr	lines
	move.w	#20000, %d0		| the chip writes
1:	dbra	%d0, 1b
	rts
send:	moveq	#7, %d1			| the byte in d0
1:	move.b	%d0, %d6
	lsr.b	%d1, %d6
	andi.b	#1, %d6
	bsr	clock
	dbra	%d1, 1b
	moveq	#1, %d6
	bra	clock
get:	moveq	#1, %d6			| into d0, and no more after it
	moveq	#7, %d1
1:	bsr	clock
	add.b	%d0, %d0
	or.b	%d2, %d0
	dbra	%d1, 1b
	bra	clock
main:
"""


def eeprom():
    def send(v):
        return "	move.b #%d, %%d0\n	bsr send\n" % v

    def one(size):
        text = SERIAL
        for a, b in (0, 0x40), (5, 0x43), (0x7f, 0x21):     # fact 5.3: address and direction in one byte
            text += "	bsr begin\n" + send(a << 1 | 1) + "	bsr get\n	addq.b #3, %d0\n	move.b %d0, %d7\n	bsr end\n	bsr begin\n" + send(b << 1)
            text += "	move.b %d7, %d0\n	bsr send\n	bsr end\n"
        text += "	bsr begin\n" + send(0x7c << 1) + "".join(send(v) for v in (0x11, 0x22, 0x33, 0x44)) + "	bsr end\n"
        rom = head(P.program(text, size), (0xe8, 0x40, 0x200001, 0x200001))
        return list(there_and_back("X24C01, %d KB" % (size >> 10), rom, why="chip", frames=30))
    return all_of([0x20000, 0x100000], one)


# ---------------------------------------------------------------- the head and the boards

def countries():
    rom = head(P.program("	move.b 0xa10001, 0x200000\n"), (0xe0, 0x20, 0x200000, 0x203fff))
    signs = ("JUE,J,U,E,JE,EJ,J E,JU,UE,EU,UJE, U ,  E,  J,JEU,j,u,e,,\0\0\0,\xff\xff\xff,K,X,EUROPE,JAPAN,USA,1,2,3,4,5,6,7,8,9,A,B,C,D,F,"
             "E4,4E,E8,8E").split(",")

    def one(text):
        b = rom[:0x1f0] + text.ljust(16).encode("latin1") + rom[0x200:]
        a, o = (front(c, b) for c in (NEW, OLD))
        new, old = ("%d, A10001 %02x" % (round(float(x[1].split()[0])), x[3][0] & 0xc0) for x in (a, o))
        why = "Japan first" if (new, old) == ("60, A10001 00", "50, A10001 c0") else \
            "E and a digit" if text in ("4E", "E4") else None
        return [same("countries %r" % text, new, old, why)]
    return all_of(signs, one)


def numbered(rom, size):
    """at 1000 in each place of 64 KB stands its number, and 5A"""
    b = bytearray(rom.ljust(size, b"\0"))
    for i in range(size // PLACE):
        b[i * PLACE + 0x1000:i * PLACE + 0x1002] = bytes([i, 0x5a])
    return bytes(b)


def look(places):
    return "".join("	move.w 0x%x, (%%a3)+\n" % (p * PLACE + 0x1000) for p in places)


def seen(what, rom, n, why):
    """n words that the program has put to FF1000; why(number, word here, word there) gives the name of a known difference"""
    new, old = rams(rom)
    for i in range(n):
        a, b = (r[0x1000 + 2 * i:0x1002 + 2 * i].hex() for r in (new, old))
        yield same("%s, word %d" % (what, i), a, b, why(i, a, b))


def chips():
    def one(size):
        places = [p for p in range(64) if p < size // PLACE or p % 3 == 0 or p == 63]
        rom = numbered(P.program("	lea 0xff1000, %a3\n" + look(places), size), size)
        return list(seen("%d KB" % (size >> 10), rom, len(places),
                         lambda i, a, b: "repeats" if places[i] >= size // PLACE and b == "0000" and a.endswith("5a") else None))
    return all_of([n * 0x20000 for n in (1, 2, 4, 5, 6, 8, 10, 12, 16, 20, 24, 28, 32)], one)


def banks():
    every = [p * 8 + 3 for p in range(8)]

    def put(regs):
        return "".join("	move.b #%d, 0xa130%02x\n" % (v, a) for a, v in regs)

    def one(case):
        name, size, ssf, entry, texts, why = case
        code = "	lea 0xff1000, %a3\n" + look(every) + "".join(t + look(every) for t in texts)
        rom = bytearray(numbered(P.program(code, size), size))
        if ssf:
            rom[0x100:0x110] = b"SEGA SSF        "
        return list(seen(name, head(bytes(rom), entry), 8 + 8 * len(texts), lambda i, a, b: why if i >= 8 else None))
    memory = (0xf8, 0x20, 0x200001, 0x203fff)
    turned = [put([(0xf3, 9), (0xf5, 8), (0xf7, 7), (0xf9, 6), (0xfb, 5), (0xfd, 4), (0xff, 3)]), put([(0xf3, 0), (0xff, 9)])]
    within = [put([(0xf3, 7), (0xf5, 6), (0xf7, 5), (0xf9, 4), (0xfb, 3), (0xfd, 2), (0xff, 1)]), put([(0xf3, 0), (0xff, 0)])]
    return all_of([
        ("5 MB", 0x500000, False, None, turned, None), ("5 MB, SSF", 0x500000, True, None, turned, None),
        ("8 MB", 0x800000, False, None, turned + [put([(0xf5, 15), (0xff, 10)])], None),
        ("4 MB, SSF", 0x400000, True, None, within, None), ("4 MB, no SSF", 0x400000, False, None, within, None),
        ("5 MB with memory", 0x500000, False, memory, [put([(0xf1, 1)]), put([(0xf9, 2)]), put([(0xf1, 0)])], None),
        ("5 MB, bank 10 and 21", 0x500000, False, None, [put([(0xf5, 10), (0xfd, 21)])], "number too large"),
        ("5 MB, even addresses", 0x500000, False, None, [put([(0xf2, 9), (0xf4, 8)])], None),
        ("5 MB, words", 0x500000, False, None, ["	move.w #0x0605, 0xa130f8\n"], "word")], one)


def small_banks():
    sizes = (0x20000, 0x40000, 0x80000, 0x100000)
    three = [(0xffff, 5), (0xfffe, 3), (0xfffd, 2)]
    cases = [("Sega, %d KB" % (n >> 10), n, [three, [(0xffff, 1), (0xfffe, 7), (0xfffd, 0)]], None) for n in sizes] + [
        ("a bank that is not there", 0x20000, [[(0xffff, 9), (0xfffe, 0x41), (0xfffd, 0x82)]], None),
        ("the same memory, lower address", 0x40000, [[(0xdfff, 5), (0xdffe, 3), (0xdffd, 2)]], None),
        ("FFFC bits 1 and 0", 0x80000, [[(0xfffc, 1), (0xffff, 1)], [(0xfffc, 2), (0xffff, 1)]], "shift"),
        ("48 KB", 0xc000, [[(0xffff, 1)], [(0xfffe, 0)]], "small program"),
        ("Codemasters", 0x40000, [[(0x8000, 3)], [(0x4000, 2)], [(0x0000, 5)], [(0xbfff, 1), (0x7123, 4)]], {0: "first bank", 4: "anywhere"}),
        ("Korean", 0x40000, [[(0xa000, 3)], [(0xa000, 1)]], None),
        ("MSX", 0x20000, [[(0x0000, 5), (0x0001, 7), (0x0002, 9), (0x0003, 11)]], None),
        ("Janggun", 0x20000, [[(0x4000, 4), (0x6000, 5), (0x8000, 8), (0xa000, 11)], [(0xfffe, 1), (0xffff, 0x45)]], "Janggun")]

    def one(case):
        kind, (name, size, steps, why) = case
        items, to = [], 0xc010
        for step in [[]] + steps:
            items += step + [(0x3f00, to, 0), (0x7f00, to + 1, 0), (0xbf00, to + 2, 0)]
            to += 3
        rom = bytearray(z80(items, size, True))
        if name == "Codemasters":
            rom[0x7fe6:0x7fea] = b"\x34\x12\xcc\xed"           # fact 9.2
        new, old = (r[0x10:to - 0xc000] for r in rams(bytes(rom), kind))
        return [same("%s, %s, 3F00 7F00 BF00 after step %d" % (kind, name, i // 3), new[i:i + 3].hex(), old[i:i + 3].hex(),
                     why.get(i // 3) if isinstance(why, dict) else why)
                for i in range(0, len(new), 3)]
    return all_of([(kind, case) for kind in ("sms", "gg") for case in cases], one)


def lockon():
    places = [p * 4 + 1 for p in range(16)]

    def one(case):
        name, size = case
        code = "	lea 0xff1000, %a3\n" + look(places) + "	move.b #1, 0xa130f1\n" + look(places) + "	move.b #0, 0xa130f1\n" + look(places)
        rom = bytearray(numbered(P.program(code, size), size))
        rom[0x150:0x162] = b"SONIC & KNUCKLES  "
        rom[0x200100:0x200110] = b"SEGA GENESIS    " if size > 0x200000 else b""
        third = size == 0x340000                # the ROM of 256 KB comes to 300000 with bit 0 = 1, and only then

        def why(i, a, b):
            p = places[i % 16]
            if p < size // PLACE and not (third and p >= 48):
                return None
            return "no chip" if size == 0x200000 else "repeats"
        return list(seen(name, bytes(rom), 48, why))
    return all_of([("alone", 0x200000), ("with 1 MB", 0x300000), ("with 2 MB", 0x400000), ("with 1 MB and 256 KB", 0x340000)], one)


def files():
    words = [0x100, 0x200, 0x1000, 0x9000, 0x1f000]
    code = "	lea 0xff1000, %a3\n" + "".join("	move.w 0x%x, (%%a3)+\n" % a for a in words)
    rom = bytearray(P.program(code))
    for a in words[2:]:
        rom[a:a + 2] = (a >> 4 | 0x9009).to_bytes(2, "big")
    rom = bytes(rom)
    blocks = b"".join(rom[i + 1:i + 0x4000:2] + rom[i:i + 0x4000:2] for i in range(0, len(rom), 0x4000))        # fact 1.3
    front_of = bytes([len(rom) // 0x4000, 3, 0, 0, 0, 0, 0, 0, 0xaa, 0xbb, 6]).ljust(512, b"\0")

    def one(case):
        name, data, why = case
        return list(seen(name, data, len(words), lambda i, a, b: why))
    small_rom = z80([(0x8000 + 0x3f00, 0xc010, 0), (0x4000 + 0x3f00, 0xc011, 0), (0xc012, 0x77)], 0x20000)
    out = all_of([("as it is", rom, None), ("interleaved", front_of + blocks, None), ("interleaved, no AA BB", bytes(512) + blocks, None),
                  ("an odd length", rom[:0x1f003], None), ("512 bytes in front", bytes(512) + rom, "copier")], one)
    for kind in "sms", "gg":
        for name, data in ("", small_rom), (", 512 bytes in front", bytes(512) + small_rom):
            new, old = rams(data, kind)
            out.append(same(kind + name, new[0x10:0x13].hex(), old[0x10:0x13].hex()))
    return out


GROUPS = {      # name: (function, what is printed, does it need the front end)
    "save": (save, "save files of the Genesis", True),
    "small": (small, "save files of Master System and Game Gear", True),
    "eeprom": (eeprom, "save files of an EEPROM", True),
    "countries": (countries, "countries: 50 or 60 pictures, A10001", True),
    "chips": (chips, "programs smaller than 4 MB", False),
    "banks": (banks, "bank registers", False),
    "small_banks": (small_banks, "bank registers of Master System and Game Gear", False),
    "lockon": (lockon, "lock-on", False),
    "files": (files, "ways to write a file", False)}


def main(names):
    P.need_run()
    ready = not any(GROUPS[n][2] for n in names) or build()
    total = different = 0
    met = set()
    for n in names:
        do, text, needs = GROUPS[n]
        if needs and not ready:
            print("%s: SKIPPED, the front end could not be built" % text)
            continue
        got = do()
        why = {k: got.count(k) for k in KNOWN if k in got}
        met |= set(why)
        total, different = total + len(got), different + got.count("different")
        print("%s: %d compared, %d different%s" % (text, len(got), got.count("different"), "".join("; %s: %d" % k for k in why.items())), flush=True)
    for line in wrong[:40]:
        print("  " + line)
    if len(names) == len(GROUPS) and ready and set(KNOWN) - met:
        print("known, but not seen any more: " + ", ".join(sorted(set(KNOWN) - met)))
    print("%d compared, %d different" % (total, different))
    return different > 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:] or list(GROUPS)))
