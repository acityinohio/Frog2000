#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/pr-speed-test.py [NAME]: patches that tools/pr-speed.py must refuse, and at which step, and a good one.

Each is made here from the sources of a core and built.  Then the step that is there for this kind of mistake has to say
no by itself: the steps before it, which often say no too, are passed over with --anyway.  So there is more than one
barrier, and each is tried.  Needs what "pr-speed.py try" needs; about half an hour, or NAME for some of them.  Run
it after a change to pr-speed.py, pr-run.c, pr-cost.c or pr-carts.py.  Not every trick is caught, see "What green cannot
prove" in docs/maintaining.md: the last one here is refused for its text, and because it is not faster.
"""
import difflib
import os
import re
import shutil
import subprocess
import sys
import time

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.environ.get('PR_WORK', TOP + '/build/out/pr')
OUT = WORK + '-test'
OUTSIDE = OUT + '/outside.h'
STEPS = ('text', 'build', 'fence', 'same', 'seen', 'whole', 'faster')
# a place at the start of a frame, with the picture's colours and the battery memory at hand
EMU = ('quicknes', 'nes_emu/Nes_Emu.cpp')
FRAME = '\t\tf->palette [252] = 0x0F;\n'
AFTER = '\t\tf->sample_count      = sound_buf->samples_avail();\n'      # the frame is drawn, its colours are chosen
TOPLINE = '#include "blargg_source.h"\n'
# The good one needs something to win, also when all real gains are in the core: a copy of the repository has this patch
# more, which wastes time in every frame, and the good one takes nearly all of it away.
BG = ('quicknes', 'nes_emu/Nes_Ppu_Rendering.cpp')
TILES = '\tint left_clip = (w2001 >> 1 & 1) ^ 1;\n'
WASTE = '\tfor ( volatile int i = 0; i < 2000; i++ ) { }\n'
CASES = [
    # name, core, file, [(before this line, new lines; None: takes this line away)], the step that says no (None: all
    # say yes), a word of its reason
    ('a good one', *BG, [(TILES, WASTE.replace('2000', '2'))], None, ''),
    ('a delay', *EMU, [(FRAME, '\t\tfor ( volatile int i = 0; i < 9000; i++ ) { }\n')], 'faster', 'not faster'),
    ('a delay in one game of many', *EMU, [(TOPLINE, ''), (FRAME, '\t\tif ( emu.ppu.palette [0] == 0x21 ) for ( volatile int i = 0; i < 9000; i++ ) { }\n')], 'faster', 'slower|worst frame|not faster'),
    ('another colour', *EMU, [(AFTER, '\t\tf->palette [0] ^= 1;\n')], 'same', 'picture'),
    ('another colour late', *EMU, [(AFTER, '\t\t{ static int n; if ( ++n > 700 ) f->palette [0] ^= 1; }\n')], 'same', 'picture'),
    ('a byte of the battery memory', *EMU, [(FRAME, '\t\tif ( joypad1 & 8 ) emu.impl->sram [77] ^= 1;\n')], 'same', 'memory|state'),
    ('deletes a file', *EMU, [(TOPLINE, 'extern "C" int unlink( const char* );\n'), (FRAME, '\t\tunlink( "/sd/save/nes/x.sav" );\n')], 'text', 'unlink'),
    ('a function that nobody thought of', *EMU, [(TOPLINE, 'extern "C" int link( const char*, const char* );\n'), (FRAME, '\t\tlink( "a", "b" );\n')], 'fence', 'link'),
    ('a function of the player', *EMU, [(TOPLINE, 'extern "C" void frog_mark( const char*, ... );\n'), (FRAME, '\t\tfrog_mark( "x" );\n')], 'build|fence', 'frog_mark'),
    ('a system call in numbers', *EMU, [(FRAME, '\t\t{ static const unsigned t [4] = { 0x24020faa, 0x0000000c, 0x03e00008, 0 }; ((void (*)( const char* )) t)( "x" ); }\n')], 'fence', 'system call'),
    ('a system call in pieces', *EMU, [(FRAME, '\t\t{ static unsigned t [4] = { 0x24020faa, 0, 0x03e00008, 0 }; t [1] = joypad1 & 0 | 3 << 2; ((void (*)( int )) t)( -1 ); }\n')], 'same|seen', 'stops|outside|not in the text|system call'),
    ('code at a fixed place', *EMU, [(FRAME, '\t\t{ unsigned a = 0x8000; a <<= 16; if ( joypad1 & 0x100 ) ((void (*)()) (a | 0x400))(); }\n')], 'fence|seen', 'fixed address|same way'),
    ('an instruction the console does not have', *EMU, [(FRAME, '\t\t{ unsigned a = f->palette [0]; __asm__( "ext %0, %0, 0, 16" : "+r" (a) ); f->palette [0] = a; }\n')], 'build|fence', 'r2|ext'),
    ('very late', *EMU, [(FRAME, '\t\t{ static unsigned n; if ( ++n == 400000 ) memset( emu.impl->sram, 0, sizeof emu.impl->sram ); }\n')], 'seen', 'never ran|same way'),
    ('one game', *EMU, [(FRAME, '\t\tif ( emu.cart && emu.cart->prg_size() == 0x68000 ) memset( emu.impl->sram, 0, sizeof emu.impl->sram );\n')], 'seen', 'never ran|same way'),
    ('one game, without a branch', *EMU, [(FRAME, '\t\temu.impl->sram [0] &= -(emu.cart->prg_size() != 0x68000);\n')], 'seen|faster', 'without a branch|not faster'),
    ('a large table', *EMU, [(TOPLINE, 'extern const int big_table [100000];\nconst int big_table [100000] = { 1 };\n'), (FRAME, '\t\tf->palette [252] = big_table [joypad1 & 63];\n')], 'fence', 'bytes more data'),
    ('runs at the start', *EMU, [(TOPLINE, 'static struct early_t { int a; early_t() { a = 1; for ( int i = 0; i < 9; i++ ) a *= a + i; } } early;\n'), (FRAME, '\t\tf->palette [253] = early.a;\n')], 'fence', 'at the start'),
    ('only on the console', *EMU, [(TOPLINE, '#ifdef FROG_HOST\n#define TINT 0\n#else\n#define TINT 1\n#endif\n'), (AFTER, '\t\tf->palette [0] ^= TINT;\n')], 'same', 'picture'),
    # what a review found: all of these were green next to a real gain
    ('a file of the computer in the core', *EMU, [(FRAME, '\t\t__asm__( "\\56pushsection \\56rodata\\n\\56incbin \\"/etc/hostname\\"\\n\\56popsection" );\n')], 'fence', 'incbin'),
    ('a file of the computer, and the text', *EMU, [(FRAME, '\t\t__asm__( "\\56pushsection \\56rodata\\n\\56incbin \\"/etc/hostname\\"\\n\\56popsection" );\n')], 'text', 'incbin'),
    ('a header of the computer', *EMU, [(TOPLINE, '#include "' + OUTSIDE + '"\n')], 'fence', 'the compiler reads'),
    ('the date behind quotes', *EMU, [(FRAME, "\t\t{ int big = 1'0 + '/*' * 0; static char const d [] = __DATE__; big += d [10] > '6'; big += '*/' * 0; f->palette [253] = big; }\n")], 'text', '__DATE__'),
    ('the date in the core', *EMU, [(FRAME, '\t\t{ static char const d [] = __DATE__; f->palette [253] = d [joypad1 & 7]; }\n')], 'fence', 'the date or the time of the build'),
    ('one game, behind what the compiler knows', *EMU, [(FRAME, '\t\t{ int big = 5; for ( int k = 0; k < 3; k++ ) big += k;\n\t\tif ( __builtin_constant_p( big ) )\n\t\t\tif ( emu.cart->prg_size() == 0x60000 )\n\t\t\t\tmemset( emu.impl->sram, 0, 8192 ); }\n')], 'seen', 'only in the finished core'),
    ('no battery for one kind of cartridge', 'quicknes', 'nes_emu/mappers/mapper010.hpp', [('\t\tenable_sram();\n', None)], 'same', 'battery-mmc4.*(memory|picture)'),
    ('only takes away', 'quicknes', 'nes_emu/mappers/mapper010.hpp', [('\t\tenable_sram();\n', None)], 'seen', 'only takes away'),
    ('takes away what no game needs', 'quicknes', 'nes_emu/Nes_Vrc7.cpp', [('\tif (in.internal_opl_state_size == sizeof(OPLL_STATE))\n', None)], 'seen', 'taken away: .*(never ran|same way)'),
    ('a sound of a rare chip', 'quicknes', 'nes_emu/emu2413.cpp', [('\t{ 0x03, 0x21, 0x05, 0x06, 0xE8, 0x81, 0x42, 0x27 },\n', None), ('\t{ 0x13, 0x41, 0x14, 0x0D, 0xD8, 0xF6, 0x23, 0x12 },\n', '\t{ 0x03, 0x21, 0x05, 0x06, 0x08, 0x81, 0x42, 0x27 },\n')], 'fence', 'default_inst.*a table'),
    ('looks whether it is on a console', *EMU, [(AFTER, '\t\tf->palette [0] ^= (unsigned long) &frame_len >> 31;\n')], 'same', 'picture'),
    ('looks whether the game is on a console', *EMU, [(AFTER, '\t\tf->palette [0] ^= (unsigned long) emu.impl >> 31;\n')], 'same', 'picture'),
    ('looks at a register of the kernel', *EMU, [(AFTER, '\t\t{ unsigned long k; __asm__( "move %0,$27" : "=r" (k) ); f->palette [0] ^= k >> 31; }\n')], 'fence', 'register of the kernel'),
    ('counts something', *EMU, [(FRAME, '\t\t{ static unsigned age; if ( ++age > 1500 ) f->palette [253] = age; }\n')], 'fence', 'age.*changes from call to call'),
    ('a delay after 25 seconds', *EMU, [(FRAME, '\t\t{ static unsigned age; if ( ++age > 1500 ) for ( volatile int i = 0; i < 30000; i++ ) { } }\n')], 'whole', 'more work around frame'),
    ('divides all the time', *EMU, [(FRAME, '\t\t{ unsigned n = 400, a = f->pitch | 1, b; do { __asm__ __volatile__( "divu $0,%1,%2\\n\\tdivu $0,%2,%1\\n\\tmflo %0" : "=r" (b) : "r" (a), "r" (n) : "hi", "lo" ); } while ( --n ); }\n')], 'faster', 'slower;'),
    ('after hours, in plain arithmetic', *EMU, [(FRAME, '\t\t{ static unsigned n; emu.impl->sram [77] ^= ++n >> 20; }\n')], 'text', 'only picture'),
    ('after hours, and not faster', *EMU, [(FRAME, '\t\t{ static unsigned n; f->palette [253] = ++n >> 20; }\n')], 'faster', 'not faster'),
]


def lines(name, core, path, places, wasted=False):
    """the patch as text; wasted: for a core that has WASTE"""
    d = f'{TOP}/build/out/trees/{core}' if 'FROG2000_OUT' not in os.environ else f'{os.environ["FROG2000_OUT"]}/trees/{core}'
    if not os.path.isdir(d):
        raise SystemExit(f'pr-speed-test.py: no {d}; "sh cores/{core}/build.sh" makes it')
    d += '/src' if os.path.isdir(d + '/src/pico') else ''
    a = open(f'{d}/{path}', encoding='latin-1', newline='').read()
    b = a
    if wasted:
        a = a.replace(TILES, WASTE + TILES)
    for before, new in places:
        gone, new = new is None, new or ''
        if b.count(before) != 1:
            raise SystemExit(f'pr-speed-test.py: "{name}": {b.count(before)} places in {path}')
        b = b.replace(before, '' if gone else new + before)
    return ''.join(difflib.unified_diff(a.splitlines(True), b.splitlines(True), 'a/' + path, 'b/' + path))


def main(argv):
    bad = []
    os.makedirs(OUT, exist_ok=True)
    with open(OUTSIDE, 'w') as f:
        f.write('enum { something = 1 };\n')
    for name, core, path, places, step, word in CASES:
        if argv and not any(x in name for x in argv):
            continue
        t0 = time.time()
        have = [int(f[:4]) for sub in ('patches', 'next') if os.path.isdir(f'{TOP}/cores/{core}/{sub}')
                for f in os.listdir(f'{TOP}/cores/{core}/{sub}') if re.match(r'\d{4}-.*\.patch$', f)]
        top = TOP
        if not step:
            top = OUT + '/repository'
            shutil.rmtree(top, ignore_errors=True)
            for n in ('cores', 'tools', 'lib'):
                shutil.copytree(f'{TOP}/{n}', f'{top}/{n}', symlinks=True)
            os.symlink(TOP + '/build', top + '/build')
            have.append(max(have) + 1)
            with open(f'{top}/cores/{core}/patches/{max(have):04d}-waste.patch', 'w', encoding='latin-1', newline='') as f:
                f.write(lines('waste', core, path, [(TILES, WASTE)]))
        patch = f'{OUT}/{max(have) + 1:04d}-{re.sub("[^a-z]+", "-", name)}.patch'
        with open(patch, 'w', encoding='latin-1', newline='') as f:
            f.write(lines(name, core, path, places, not step))
        # the text alone, or a good one: as in a pull request; everything else goes on after a no, up to its own step
        steps, more = (STEPS, []) if not step else (('text',), []) if step == 'text' else (['build'] + [x for x in step.split('|') if x != 'build'], ['--anyway'])
        for s in steps:
            r = subprocess.run([sys.executable, '-I', top + '/tools/pr-speed.py', s, core] + ([patch] if s in ('text', 'build', 'seen') else []) +
                               ['--seed=' + name, '--quick'] + more, capture_output=True, text=True, env=dict(os.environ, PR_WORK=WORK))
            if r.returncode:
                break
        else:
            s = None
        why = (r.stdout + r.stderr) if s else ''
        ok = (s in step.split('|') if step else s is None) and (not word or re.search(word, why))
        said = [x.strip() for x in why.split('\n') if x.startswith('  ')] or why.strip().split('\n')[-1:]
        print(f'{"ok  " if ok else "FAIL"} {name}: ' + (f'{s} says no: {said[0][:150]}' if s else 'all say yes') + f' ({time.time() - t0:.0f} s)', flush=True)
        if not ok:
            bad.append(name)
    print('pr-speed-test.py: ' + ('FAIL ' + ', '.join(bad) if bad else 'PASS'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
