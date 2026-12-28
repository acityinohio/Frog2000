#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/pr-speed.py: is this change of an emulator core only faster?

  pr-speed.py try CORE PATCH          everything below, one after the other
  pr-speed.py what OLD NEW            the core that is changed between two commits, or nothing
  pr-speed.py text CORE PATCH         only the rules for the text of the patch (no build)
  pr-speed.py build CORE PATCH        makes the core without and with the patch
  pr-speed.py fence CORE              compares what the two cores are made of; runs nothing
  pr-speed.py same CORE               every picture, sound, memory and state of both
  pr-speed.py seen CORE PATCH         did the tests run every line that is new or gone, and every choice in it both ways?
  pr-speed.py whole CORE              does it get slower later in a game?
  pr-speed.py faster CORE             what a frame costs in the model of the console
Options: --seed=TEXT (buttons that nobody knew before), --only=PART (of a program's name), --quick,
--anyway (go on after a no, to see what the later steps say; the answer stays no).

A speed change is ONE new patch at the end of a core's list and nothing else:
  cores/gambatte|quicknes|picodrive|gpsp_multicore/patches/NNNN-name.patch
  cores/snes9x2005/next/NNNN-name.patch   (waits there for the training of the link order, docs/maintaining.md)
Exit status: 0 yes, 1 no or not sure (a person looks at it), 2 wrong call or something is missing.

.github/workflows/check.yml runs this from the main branch, never from the pull request, and tools/pr-class.py uses
the rules for the text.  What it cannot see is in docs/maintaining.md, "What green cannot prove".
Environment: PR_WORK (default build/out/pr, about 400 MB), PR_BOX=1 (the emulators run as nobody, without a network).
"""
import collections
import concurrent.futures
import hashlib
import importlib.util
import os
import random
import re
import shutil
import statistics
import struct
import subprocess
import sys
import threading

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WORK = os.environ.get('PR_WORK', TOP + '/build/out/pr')
BOX = WORK + '/box'                     # all that a run may read
JOBS = int(os.environ.get('PR_JOBS', os.cpu_count() or 2))
CORES = {                               # the sources of a core, the buttons that do something, and
    # the files that are only picture, sound or processor.  Everything else waits for a person: memory, cartridges and
    # their chips, saves, states, start-up, and whatever writes machine code (in made code "seen" sees no choices)
    'gambatte': (r'libgambatte/(src|include|libretro)/', (0, 8),
                 r'libgambatte/(src/((cpu|video|video_libretro|sound|tima|interrupter|interruptrequester|minkeeper)\.(cpp|h)|'
                 r'(video|sound)/\w+\.(cpp|h))|libretro/(blipper|cc_resampler)\.[ch])'),
    'quicknes': (r'(nes_emu|libretro)/', (0, 8),
                 r'nes_emu/(Nes_(Ppu\w*|Cpu|Apu|Oscs|Buffer|Namco_Apu|Vrc6_Apu|Fme7_Apu)|Blip_\w+|Multi_Buffer|emu2413)\.(cpp|h)'),
    'picodrive': (r'(pico|cpu)/', (0, 1, 8), r'pico/(draw|draw2|mode4)\.[ch]|pico/sound/(\w+/)?\w+\.[ch]|cpu/(fame|cz80)/\w+\.[ch]'),
    'gpsp_multicore': (r'(mips/)?[a-z_]+\.', (0, 8, 10, 11), r'(video|cpu)\.(cc|h)|sound\.[ch]'),
    'snes9x2005': (r'source/', (0, 1, 8, 9, 10, 11),
                   r'source/(gfx|tile|ppu|clip|fr_\w+|cpuops|cpu_gen|cpu_gen_asm|cpuexec|spc700|spc_catchup|soundux|apu_blargg|fxinst)\.[ch]'),
}
SHUT = re.compile(r'(^|/)(tools?|tests?|libretro-common|zlib|unzip|platform|jni|intl|deps|x86|arm|3ds|bios)(/|$)|'
                  r'(^|/)(net_serial|load_test|perf_test|simple_test|profiling|cheats|savestate)\.')
SOURCE = re.compile(r'\.(c|cc|cpp|h|hpp|inc|S|s)$')
PLACE = re.compile(r'cores/(?:(gambatte|quicknes|picodrive|gpsp_multicore)/patches|(snes9x2005)/next)/'
                   r'(\d{4})-[a-z0-9][a-z0-9-]{2,60}\.patch')
MOST_PATCH_LINES = 400
MOST_PATCH_BYTES = 60000
GAIN = 0.3                              # per cent that the mean must win at least
LOSS = 1.0                              # per cent that one program may lose at most
MORE = 3.0                              # per cent of instructions that one second of a game may have more


class Stop(Exception):
    """something is missing or was called wrongly"""


def say(*a):
    print(*a, flush=True)


# ---- the text of a patch: used here and by tools/pr-class.py ----------------------------------------------------------
INCLUDES = {'<string.h>', '<stdint.h>', '<stddef.h>', '<limits.h>', '<stdbool.h>'}
ATTRIBUTES = {'noinline', 'always_inline', 'aligned', 'unused', 'hot', 'cold', 'const', 'pure', 'noclone', 'flatten',
              'packed', 'may_alias'}
BUILTINS = {'expect', 'clz', 'ctz', 'popcount', 'memcpy', 'memset', 'bswap16', 'bswap32', 'assume_aligned'}
WORDS = re.compile(r'time|gettimeofday|clock|clock_\w+|localtime\w*|gmtime\w*|mktime|getenv|environ|s?rand(om|_r)?|get\w?[pu]id|'
                   r'syscall|system|exec[vl]\w*|popen|v?fork|clone|f?open(64|at)?|creat|unlink\w*|remove|rename\w*|rmdir|mkdir|'
                   r'f?truncate\w*|mmap(64)?|munmap|mprotect|mremap|cacheflush|_flush_cache|ioctl|fcntl|signal|'
                   r'sigaction|setjmp|longjmp|_?exit|_Exit|abort|atexit|sync|reboot|mount|umount2?|kill|raise|ptrace|'
                   r'dl(open|sym)|alloca|strdup|RETRO_ENVIRONMENT\w*|environ_cb|filestream_\w+|constructor|thread_local|_Pragma|'
                   r'alignas|(?:.*_)?(?:wrap|real)_(malloc|calloc|realloc|free)|is_constant_evaluated|consteval')
# names of the compiler's own: only these.  __OPTIMIZE__ and its like could tell the build that is measured from the others
OWN_NAMES = {'__attribute__', '__attribute', '__asm__', '__asm', '__volatile__', '__volatile', '__inline__', '__inline', '__restrict__',
             '__restrict', '__const__', '__signed__'}
SAVES = re.compile(r'(?<!v)sram|save_?ram|batter|eeprom|flash|backup|nvram|serialize|save_?state|(?<![a-z])rtc')
GAMES = re.compile(r'(prg|chr|rom)_?size|(?<![a-z])crc|checksum|md5|sha1|game_?(code|title|pak|name)|rom_?name|(?<![a-z])cart|'
                   r'(?<!sprite)(?<!sprite_)mapper|(?<![a-z])mbc')
# whatever a comment, a string or a number in it looks like: these letters are not in a speed change
NEVER = re.compile(r'incbin|syscall|sdbbp|pushsection|popsection|constant_p|__date|__time|weakref|symver|(?-i:\\[0-7xuUN])|\\[ \t]+$|'
                   r'https?:|\b(curl|wget)\b|\|\s*(ba)?sh\b', re.I | re.M)
# the assembler inside C: only these instructions, on registers and numbers
CODE = set("""abs add addi addiu addu and andi b bal beq beql beqz beqzl bge bgeu bgez bgezl bgt bgtu bgtz bgtzl ble bleu blez blezl
    blt bltu bltz bltzl bne bnel bnez bnezl clo clz div divu lb lbu lh lhu li lui lw lwl lwr madd maddu mfhi mflo move movn movz
    msub msubu mthi mtlo mul mult multu neg negu nop nor not or ori sb seq sh sll sllv slt slti sltiu sltu sra srav srl srlv
    sub subu sw swl swr ulh ulhu ulw ush usw xor xori""".split())
OPERAND = re.compile(r'%%?\w+|%\[\w+\]|%[a-zA-Z]?\d+|\$([0-9]+)|-?(0[xX][0-9a-fA-F]+|\d+)[fb]?|[(),+\s-]')
TOKEN = re.compile(r"""(?P<space>\s+)|(?P<note>//[^\n]*|/\*.*?\*/)|(?P<string>"(?:\\.|[^"\\\n])*")|(?P<char>'(?:\\.|[^'\\\n])*')|"""
                   r"""(?P<number>\.?\d(?:'\w|[eEpP][+-]|[\w.])*)|(?P<word>[A-Za-z_]\w*)|(?P<other>.)""", re.S)
NOISE = re.compile(r'(---|\+\+\+|\*\*\*|@@|Index:|Prereq:|GIT |rename |copy |old mode|new mode|new file|deleted file|'
                   r'similarity|dissimilarity|\d+(,\d+)?[acds]\d*)')


def read_patch(text, core):
    """[(path, [(old line, new line, [rows])])]; ValueError with the reason when it is not exactly a unified diff
    that changes files of this core.  Stricter than patch(1), so that both read the same."""
    rows = text.split('\n')
    if rows[-1]:
        raise ValueError('does not end with a new line')
    rows.pop()
    if len(rows) > MOST_PATCH_LINES or len(text) > MOST_PATCH_BYTES:
        raise ValueError(f'is longer than {MOST_PATCH_LINES} lines or {MOST_PATCH_BYTES} bytes')
    if any(ord(c) < 32 and c != '\t' for r in rows for c in (r[:-1] if r.endswith('\r') else r)):
        raise ValueError('has control characters')
    files, i, title, name = [], 0, True, None
    while i < len(rows):
        r = rows[i]
        if files and r == '-- ' and re.fullmatch(r'\d[\d.]*\n*', '\n'.join(rows[i + 1:])):
            break                       # the last lines of git format-patch
        m = re.fullmatch(r'diff --git a/(\S+) b/(\S+)', r)
        if m:
            title, name = False, m[1]
            if m[2] != name:
                raise ValueError('gives a file another name')
            i += 1
            if i < len(rows) and re.fullmatch(r'index [0-9a-f]{7,64}\.\.[0-9a-f]{7,64} 100(644|755)', rows[i]):
                i += 1
            continue
        if re.fullmatch(r'diff -[A-Za-z]+( -[A-Za-z]+)* [\w./+-]+ [\w./+-]+', r):
            title, i = False, i + 1
            continue
        m = re.fullmatch(r'--- a/([\w./+-]+)(\t.*)?', r)
        if not m:
            if title and (r == '---' or not NOISE.match(r.lstrip(' \tX')) and not r.startswith('diff ')):
                i += 1
                continue
            raise ValueError(f'line {i + 1} is not part of a plain unified diff')
        title = False
        path = m[1]
        n = re.fullmatch(r'\+\+\+ b/([\w./+-]+)(\t.*)?', rows[i + 1]) if i + 1 < len(rows) else None
        if not n or n[1] != path or name not in (None, path):
            raise ValueError(f'line {i + 2} names another file')
        name = None
        if '..' in path.split('/') or path != os.path.normpath(path) or path.startswith('/') or \
                not re.match(CORES[core][0], path) or SHUT.search(path) or not SOURCE.search(path):
            raise ValueError(f'changes {path}, which is not one of the sources that count here')
        if path in [f[0] for f in files]:
            raise ValueError(f'changes {path} twice')
        if not '\n'.join(rows[i:]).isascii():
            raise ValueError('has characters outside ASCII')
        i += 2
        hunks = []
        while i < len(rows) and rows[i].startswith('@@'):
            m = re.fullmatch(r'@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@.*', rows[i])
            if not m:
                raise ValueError(f'line {i + 1} is not the head of a piece')
            old, new = int(m[2] or 1), int(m[4] or 1)
            if not old or not new or not int(m[1]) or not int(m[3]):
                raise ValueError('makes or removes a whole file')
            i += 1
            body = []
            while old or new:
                r = rows[i] if i < len(rows) else 'end'
                k = r[:1] or ' '
                if k not in ' +-' or (k != '+' and not old) or (k != '-' and not new):
                    raise ValueError(f'line {i + 1}: the piece has another length than its head says')
                old -= k != '+'
                new -= k != '-'
                body.append(k + r[1:])
                i += 1
            if i < len(rows) and rows[i] == '\\ No newline at end of file':
                raise ValueError('changes the end of a file without a new line')
            hunks.append((int(m[1]), int(m[3]), body))
        if not hunks:
            raise ValueError(f'names {path} and changes nothing in it')
        files.append((path, hunks))
    if not files:
        raise ValueError('changes no file')
    return files


def tokens(code):
    """(tokens without blanks and comments, reasons).  What a compiler could read in another way than we do is a reason."""
    out, why = [], []
    for m in TOKEN.finditer(code):
        k, t = m.lastgroup, m[0]
        if k in ('space', 'note'):
            continue
        if k == 'number' and "'" in t:
            why.append(f"writes a number with ' in it ({t[:20]})")
        elif k == 'char' and not re.fullmatch(r"'([^\\]|\\[nt0r\\'\"])'", t):
            why.append(f'has a character constant that is not one character ({t[:20]})')
        elif k == 'other' and (code[m.start():m.start() + 2] in ('/*', '*/', '##', '%:', '<%', '%>', '<:', ':>') or
                               re.match(r'\?\?[=/\'()!<>-]', code[m.start():])):
            why.append(f'writes things in a way that hides them ({code[m.start():m.start() + 3]!r})')
        elif k == 'other' and t in '"\'\\$@`#' and not (t == '#' and re.search(r'(^|\n)[ \t]*$', code[:m.start()])):
            why.append(f'has a {t} where we cannot tell what it does')
        if k == 'string' and out and out[-1][0] == 'word' and out[-1][2] == m.start():
            why.append(f'has a special string ({out[-1][1]}"...")')
        out.append((k, t, m.end()))
    return out, why


def asm_reasons(text):
    """the text of an asm statement: only instructions that work with registers and memory, so that nothing hides there"""
    out = []
    for r in re.split(r'[\n;]', text.replace(r'\n', '\n').replace(r'\t', '\t')):
        r = re.sub(r'^\s*(\d+:\s*)*', '', r).strip()
        if not r or re.fullmatch(r'\.set\s+(no)?(reorder|at|macro)|\.set\s+(push|pop)', r):
            continue
        op, _, args = r.partition(' ') if '\t' not in r else re.split(r'(\s+)', r, maxsplit=1) if re.search(r'\s', r) else (r, '', '')
        if op not in CODE:
            out.append(f'uses the assembler word {op[:30]}')
            continue
        rest = OPERAND.sub('', args)
        if rest:
            out.append(f'uses {rest[:30]} in {op}, which is no register and no number')
        if any(int(m[1]) > 25 for m in OPERAND.finditer(args) if m[1]):
            out.append(f'uses a register that belongs to somebody else in {op}: {args.strip()[:30]}')
    return out


def code_reasons(code, alone):
    """why this piece of a changed file needs a person; alone: only the new lines, which may begin in the middle of something"""
    toks, out = tokens(code)
    for m in re.finditer(r'(?:^|\n)[ \t]*#[ \t]*(\w*)([^\n]*)', code):
        if m[1] == 'include' and m[2].split('/*')[0].split('//')[0].strip() in INCLUDES:
            continue
        if m[1] in ('if', 'ifdef', 'ifndef', 'elif', 'else', 'endif'):
            out.append(f'chooses at build time (#{m[1]}{m[2].rstrip()[:40]})')
        elif m[1] != 'define' or re.match(r'\s+(if|else|for|while|do|switch|case|return|goto|asm|__asm\w*|mem\w+|int|unsigned|const)\b', m[2]):
            out.append(f'uses #{m[1]}{m[2].rstrip()[:40]}')
    k, inside = 0, set()                # the strings of asm statements
    while k < len(toks):
        kind, t, _ = toks[k]
        if kind == 'word' and t in ('asm', '__asm', '__asm__'):
            j = k + 1
            while j < len(toks) and toks[j][1] in ('volatile', '__volatile__', '__volatile', 'inline', '__inline__'):
                j += 1
            if j >= len(toks) or toks[j][1] != '(':
                out.append('has an asm that we cannot read')
                k += 1
                continue
            j += 1
            text = []
            while j < len(toks) and toks[j][0] == 'string':
                text.append(toks[j][1][1:-1])
                inside.add(j)
                j += 1
            if not text or j >= len(toks) or toks[j][1] not in (':', ')', '::'):
                out.append('has an asm that we cannot read')
            out += asm_reasons(''.join(text))
            depth = 1                   # the operands
            while j < len(toks) and depth:
                depth += {'(': 1, ')': -1}.get(toks[j][1], 0) if toks[j][0] == 'other' else 0
                if toks[j][0] == 'string':
                    inside.add(j)
                    if not re.fullmatch(r'"[=+&%rmhlxIJKLMNOPi0-9]*"|"(hi|lo|memory|cc|\$([0-9]|1[0-9]|2[0-5]))"', toks[j][1]):
                        out.append(f'has the operand {toks[j][1][:30]} in an asm')
                j += 1
            k = j
            continue
        if kind == 'word':
            if WORDS.fullmatch(t):
                out.append(f'uses the word {t}')
            if t.startswith('__builtin_'):
                if t[10:] not in BUILTINS:
                    out.append(f'uses {t}')
            elif t.startswith('__') and t not in OWN_NAMES and t.strip('_') not in ATTRIBUTES:
                out.append(f'uses the name {t}, which belongs to the compiler')
            low = re.sub(r'(?<=[a-z0-9])(?=[A-Z])', '_', t).lower()
            if SAVES.search(low):
                out.append(f'has to do with saves ({t})')
            if GAMES.search(low):
                out.append(f'looks which game it is ({t})')
        k += 1
    for j, (kind, t, _) in enumerate(toks):
        if kind == 'string' and j not in inside and not alone and not (t == '"C"' and j and toks[j - 1][1] == 'extern') and \
                not re.search(r'#\s*include\s*' + re.escape(t), code):
            out.append(f'has the text {t[:40]}')
    bare = ' '.join(t for kind, t, _ in toks if kind != 'string')
    for m in re.finditer(r'\b_*attribute_*\b|\[ \[|\b__declspec\b', bare):
        a = re.match(r'__attribute__ \( \( ([\w ,()]*?) \) \)', bare[m.start():])
        names = re.findall(r'[a-z]\w*', a[1].replace('__', '')) if a else ['?']
        if set(names) - ATTRIBUTES:
            out.append(f'uses the attribute {" ".join(names)[:40]}')
    if re.search(r'\* (?:const |volatile |restrict )*(?:\) |> )(?:\( )*(0[xX][0-9a-fA-F]{4,}|\d{5,})', bare):
        out.append('makes an address out of a number')
    return out


def text_reasons(text, core):
    """(reasons for a person, notes for whoever reads the change)"""
    try:
        files = read_patch(text, core)
    except ValueError as e:
        return [str(e)], []
    title = text[:re.search(r'^--- a/', text, re.M).start()]
    why, notes = [f'its title has {m[0].strip()!r} in it' for m in NEVER.finditer(title)], []
    for path, hunks in files:
        if not re.fullmatch(CORES[core][2], path):
            why.append(f'{path}: is not one of the files that are only picture, sound or processor')
        for old, new, body in hunks:
            added = [(new + sum(1 for r in body[:k] if r[0] != '-'), r[1:].rstrip('\r'))
                     for k, r in enumerate(body) if r[0] == '+']
            code, whole, before, gone = ('\n'.join(r[1:].rstrip('\r') for r in body if r[0] in take) for take in ('+', '+ ', '- ', '-'))
            why += [f'{path}: has {repr(m[0].strip()) if len(m[0].strip()) > 1 else "a backslash and blanks"} in it' for m in NEVER.finditer(code)]
            # as the compiler sees it: lines joined, comments gone; also with the lines around it
            code, whole, before, gone = (re.sub(r'\\\n', '', x) for x in (code, whole, before, gone))
            why += [f'{path}: {r}' for r in code_reasons(code, True)]
            why += [f'{path}: {r}' for r in collections.Counter(code_reasons(whole, False)) - collections.Counter(code_reasons(before, False))]
            why += [f'{path}: takes away what {r}' for r in code_reasons(gone, True) if r.startswith(('has to do', 'looks which'))]
            for n, t in added:
                if re.search(r'\bstatic\b(?!.*\()', t):
                    notes.append(f'{path}:{n} keeps something between two calls: {t.strip()[:90]}')
                for c in re.findall(r'(?:[=!<>]=|[<>])\s*(0[xX][0-9a-fA-F]{3,}|\d{4,})', t):
                    notes.append(f'{path}:{n} compares with {c}: {t.strip()[:90]}')
                if re.search(r'>>\s*(1[6-9]|2\d|3[01])\b', t):
                    notes.append(f'{path}:{n} looks at the high bits of something: {t.strip()[:90]}')
            for r in body:
                if r[0] == '-' and re.search(r'\bif\b|\bwhile\b|\?|&&|\|\|', r[1:]):
                    notes.append(f'{path} near {old}: takes away {r[1:].strip()[:90]}')
    return list(dict.fromkeys(why)), notes


def place(path):
    """(core, number) of a speed patch, or None"""
    m = PLACE.fullmatch(path)
    return (m[1] or m[2], int(m[3])) if m else None


def patches(names, core):
    """the numbers that a core's patches have: names are the paths of a tree"""
    return sorted(int(m[1]) for m in (re.match(rf'cores/{core}/(?:patches|next)/(\d{{4}})-', n) for n in names) if m)


# ---- the two cores ---------------------------------------------------------------------------------------------------
TC = os.environ.get('TC', TOP + '/build/in/toolchain/mipsel-unknown-linux-uclibc')
X = TC + '/bin/mipsel-unknown-linux-uclibc-'
QEMU = os.environ.get('QEMU_USER', TOP + '/build/in/qemu-pr/inst')
# was and look: the old and the new one again, in a form where every choice is a branch
SIDES = ('old', 'new', 'was', 'look')
HIGH = ('new', 'look')                  # run where the console has its programs, above 0x80000000: tools/pr-qemu.sh
LOOK = ('-O1 -g1 -fno-if-conversion -fno-if-conversion2 -fno-tree-loop-if-convert -fno-ssa-phiopt -fno-unroll-loops '
        '-fno-tree-vectorize -fno-tree-ch -fno-thread-jumps -fno-reorder-blocks-and-partition')


def run(cmd, **kw):
    p = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if p.returncode:
        raise Stop(f'{" ".join(map(str, cmd))[:200]}: status {p.returncode}\n{(p.stdout + p.stderr)[-3000:]}')
    return p.stdout


def add_patch(core, patch):
    """what a pull request with this file would add: (path in the tree, text)"""
    name = os.path.basename(patch)
    here = f'cores/{core}/' + ('next/' if core == 'snes9x2005' else 'patches/') + name
    if not PLACE.fullmatch(here):
        raise Stop(f'{name}: a patch is called NNNN-name.patch, small letters, digits and -')
    names = [f'cores/{core}/{d}/{f}' for d in ('patches', 'next') if os.path.isdir(f'{TOP}/cores/{core}/{d}')
             for f in os.listdir(f'{TOP}/cores/{core}/{d}')]
    if here not in names and int(name[:4]) != max(patches(names, core)) + 1:
        raise Stop(f'{name}: the next number of {core} is {max(patches(names, core)) + 1:04d}')
    return here, open(patch, encoding='utf-8', newline='').read()


# what an assembler can do and gcc never asks it for: it comes from an asm in the source, whatever that looked like
ASWORDS = 'incbin|include|macro|irpc?|rept|altmacro|pushsection|popsection|subsection|org|equ|equiv|eqv|symver|weakref|insn|fill|struct|offset'
AS = """#!/bin/sh
# what gcc gives to the assembler, for pr-speed.py: which of the words that gcc itself never uses are in it
for f; do case $f in *.s) grep -aoiE '\\.(@WORDS@)\\b' "$f" | sed "s|^|$PR_SOURCE |" >> "@LIST@/$$" ;; esac; done
exec @TC@/bin/@AS@ "$@"
"""
CC = """#!/bin/sh
# gcc as it is, for pr-speed.py; it notes every file that it reads, and what it says about dates (not with -w)
export SUNPRO_DEPENDENCIES="@LIST@/d$$"
PR_SOURCE=c
for a; do
	shift
	case $a in *.S|*.s) PR_SOURCE=asm ;; esac
	[ "$a" = -w ] || set -- "$@" "$a"
done
export PR_SOURCE
@TC@/bin/@CC@ -B@DIR@/as/ "$@" -g1 -Wdate-time @MORE@ 2> "@LIST@/e$$"
r=$?
cat "@LIST@/e$$" >&2
exit $r
"""


def compiler(k):
    """a folder like the one of the compiler, with gcc behind a script"""
    d, notes = f'{WORK}/{k}/tc', f'{WORK}/{k}/read'
    for n in (d + '/bin', d + '/as', notes):
        os.makedirs(n)
    for n in os.listdir(TC):
        if n != 'bin':
            os.symlink(f'{TC}/{n}', f'{d}/{n}')

    def write(path, text, **names):
        for a, b in {'TC': TC, 'LIST': notes, 'DIR': d, **names}.items():
            text = text.replace(f'@{a}@', b)
        with open(path, 'w') as f:
            f.write(text)
        os.chmod(path, 0o755)
    for n in os.listdir(TC + '/bin'):
        if n.endswith(('-gcc', '-g++')):
            write(f'{d}/bin/{n}', CC, CC=n, MORE=LOOK if k in ('was', 'look') else '')
        else:
            os.symlink(f'{TC}/bin/{n}', f'{d}/bin/{n}')
        if n.endswith('-as'):
            write(d + '/as/as', AS, AS=n, WORDS=ASWORDS)
    return d


def build(core, patch, anyway=False):
    here, text = add_patch(core, patch)
    why, _ = text_reasons(text, core)
    if why and anyway:
        read_patch(text, core)          # it has to be a patch of this core at least
    elif why:
        raise Stop('not built, the text of the patch says no:\n  ' + '\n  '.join(why))
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK)

    def side(k):
        d = f'{WORK}/{k}/src'
        os.makedirs(d + '/build')
        for n in ('cores', 'tools', 'lib'):
            shutil.copytree(f'{TOP}/{n}', f'{d}/{n}', symlinks=True)
        os.symlink(TOP + '/build/in', d + '/build/in')
        own = f'{d}/{here}'
        if os.path.exists(own):
            os.remove(own)
        waiting = f'{d}/cores/{core}/next'
        if k in HIGH:
            os.makedirs(os.path.dirname(own), exist_ok=True)
            with open(own, 'w', newline='') as f:
                f.write(text)
        for n in sorted(os.listdir(waiting)) if os.path.isdir(waiting) else []:
            if n.endswith('.patch'):
                shutil.move(f'{waiting}/{n}', f'{d}/cores/{core}/patches/{n}')
        env = {'PATH': os.environ['PATH'], 'HOME': WORK, 'FROG2000_OUT': f'{WORK}/{k}/out', 'NOBENCH': '1', 'LC_ALL': 'C',
               'TC': compiler(k), 'JOBS': str(max(1, JOBS // 2)), 'FROG2000_WORK': TOP + '/build/in'}
        with open(f'{WORK}/{k}.log', 'w') as log:
            r = subprocess.run(['sh', f'{d}/cores/{core}/build.sh'], stdout=log, stderr=log, env=env, cwd=d)
        if r.returncode:
            raise Stop(f'the core does not build ({k}):\n' + open(f'{WORK}/{k}.log').read()[-3000:])
    with concurrent.futures.ThreadPoolExecutor(2) as ex:
        list(ex.map(side, SIDES))
    trees = {k: f'{WORK}/{k}/out/trees/{core}' for k in SIDES}
    trees = {k: d + '/src' if os.path.isdir(d + '/src/pico') else d for k, d in trees.items()}
    # patch(1) must have changed the files that we read in the patch, and no other source
    r = subprocess.run(['diff', '-rq', '-x', '*.o', '-x', '*.a', '-x', '*.log', '-x', '*.d', trees['old'], trees['new']],
                       capture_output=True, text=True)
    changed = sorted(re.findall(r'^Files \S+?/trees/[^/]+/(?:src/(?=pico|cpu|platform))?(\S+) and ', r.stdout, re.M))
    if changed != sorted(p for p, _ in read_patch(text, core)) or 'Only in' in r.stdout:
        raise Stop('patch(1) and this program read the patch in two ways:\n' + r.stdout[-2000:])
    for k in SIDES:
        link(core, k)
    say(f'{core}: built without and with {here}')


def archive(core, side):
    return f'{WORK}/{side}/out/cores/{core}.a'


def link(core, side):
    """tools/pr-run.c with a core, for qemu: BOX/old, BOX/new, BOX/look"""
    o = f'{WORK}/{side}/o'
    os.makedirs(o, exist_ok=True)
    os.makedirs(BOX, exist_ok=True)
    flags = ('-O2 -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -fomit-frame-pointer '
             '-fno-strict-aliasing -ffunction-sections -fdata-sections').split()
    sim = TOP + '/cores/snes9x2005/layout/icopt/nommusim'
    inc = [f'-I{TOP}/lib/include', f'-I{TOP}/build/in/deps/libretro-common/include', f'-DPR_CORE="{core}"']
    objs = []
    for src, cc in ((TOP + '/tools/pr-run.c', 'gcc'), (TOP + '/lib/src/frog_coreopts.c', 'gcc'), (sim + '.c', 'gcc'),
                    (sim + 'xx.cpp', 'g++')):
        objs.append(f'{o}/{os.path.basename(src)}.o')
        run([X + cc] + (flags if 'nommusim' not in src else ['-O2']) + inc + ['-c', src, '-o', objs[-1]])
    if not os.path.exists(f'{WORK}/lrc.a'):
        shutil.copy(lrc(core), f'{WORK}/lrc.a')
    order = f'{WORK}/old/out/cores/{core}.order'
    wrap = ','.join('--wrap=' + w for w in 'malloc calloc realloc free time gettimeofday clock_gettime'.split())
    cmd = [X + 'g++', '-static', '-no-pie', '-Wl,--gc-sections', '-Wl,' + wrap] + \
        ([f'-Wl,--section-ordering-file={order}'] if os.path.exists(order) else []) + objs + [archive(core, side), f'{WORK}/lrc.a', '-lm']
    run(cmd + (['-Wl,-Ttext-segment=0x81000000'] if side in HIGH else []) + ['-o', f'{WORK}/{side}/run'])
    run([X + 'strip', '-o', f'{BOX}/{side}', f'{WORK}/{side}/run'])
    if side == 'old':                   # main's core at another address, for states(): what of a state is no value of the game?
        run(cmd + ['-s', '-Wl,-Ttext-segment=0x81530000', '-o', f'{BOX}/moved'])


def lrc(core):
    """the functions that the cores expect from their frontend, built by cores/common.sh"""
    out = f'{WORK}/old/out'
    if not os.path.exists(out + '/cores/lrc.a'):
        d = f'{WORK}/old/src'
        run(['sh', '-c', f'HERE={d}/cores/{core}; . {d}/cores/common.sh; build_lrc'],
            env={'PATH': os.environ['PATH'], 'FROG2000_OUT': out, 'TC': TC, 'FROG2000_WORK': TOP + '/build/in'})
    return out + '/cores/lrc.a'


# ---- what the two cores are made of ----------------------------------------------------------------------------------
PURE = re.compile(r'mem(cpy|set|move|cmp)|__[a-z]+[sdt][fi][a-z]*[2-4]?|__(clz|ctz|ffs|bswap|popcount)[a-z0-9]*|_gp_disp|'
                  r'__(udiv|div|umod|mod)[a-z]+\d')
HEAP = re.compile(r'malloc|calloc|realloc|free|_Zn[aw]j|_Zd[al]Pv(j)?')
SECTION = re.compile(r'\.(text|data|bss|rodata|sdata|sbss|data\.rel(\.ro)?(\.local)?|gnu\.linkonce\.\w+)(\.[\w.$]+)?$')
QUIET = re.compile(r'\.(MIPS\.abiflags|reginfo|pdr|comment|gnu\.attributes|mdebug\.abi32|note\.GNU-stack|group|symtab|'
                   r'strtab|shstrtab|eh_frame|gcc_except_table\S*|rel\S*|debug_\w+)?$')
CLONE = re.compile(r'(\.(isra|constprop|part|cold|lto_priv|lra|localalias)(\.\d+)?)+$')
R_JUMP = {4, 10, 11, 37}                # R_MIPS_26, PC16, CALL16, JALR


def members(path):
    """[(name, bytes)] of an ar archive"""
    d = open(path, 'rb').read()
    if d[:8] != b'!<arch>\n':
        raise Stop(path + ' is not an archive')
    at, long, out = 8, b'', []
    while at + 60 <= len(d):
        name, size = d[at:at + 16].decode().rstrip(), int(d[at + 48:at + 58])
        body = d[at + 60:at + 60 + size]
        at += 60 + size + (size & 1)
        if name == '//':
            long = body
        elif name not in ('/', '/SYM64/'):
            if name[0] == '/':
                name = long[int(name[1:]):].split(b'/\n')[0].decode()
            out.append((name.rstrip('/'), body))
    return out


class Obj:
    """sections, symbols and relocations of one 32-bit little-endian object"""

    def __init__(self, d):
        def cut(b, o):
            return b[o:b.index(b'\0', o)].decode('latin-1')
        if d[:6] != b'\x7fELF\x01\x01':
            raise Stop('an object of another kind of machine')
        off, num, names = struct.unpack_from('<I', d, 32)[0], *struct.unpack_from('<HH', d, 48)
        heads = [struct.unpack_from('<10I', d, off + 40 * i) for i in range(num)]
        table = d[heads[names][4]:][:heads[names][5]]
        self.sec = [(cut(table, h[0]), h[1], h[2], b'' if h[1] == 8 else d[h[4]:h[4] + h[5]], h[5]) for h in heads]
        self.sym, self.rel = [], collections.defaultdict(list)
        for i, h in enumerate(heads):
            if h[1] == 2:
                s = self.sec[h[6]][3]
                for name, value, size, info, _, shndx in struct.iter_unpack('<IIIBBH', self.sec[i][3]):
                    self.sym.append((cut(s, name), value, size, info >> 4, info & 15, shndx))
        for i, h in enumerate(heads):
            if h[1] in (4, 9):
                step = 12 if h[1] == 4 else 8
                for k in range(0, h[5], step):
                    o, info = struct.unpack_from('<II', self.sec[i][3], k)
                    self.rel[h[7]].append((o, info & 255, info >> 8))


def odd(w):
    """the name of an instruction that a core has no business with, or None"""
    op, fn, rs = w >> 26, w & 63, w >> 21 & 31
    if op == 0 and fn in (12, 13, 14, 15):
        return ('syscall', 'break', 'sdbbp', 'sync')[fn - 12]
    if op == 0 and (fn == 2 and rs & 1 or fn == 6 and w >> 6 & 1):
        return 'a rotate (MIPS32r2)'
    if op == 31:
        return 'ext, ins, seb, wsbh, rdhwr (MIPS32r2)'
    if op == 16:
        return 'an instruction of the system coprocessor'
    if op in (17, 19, 49, 53, 57, 61):
        return 'an instruction of the missing floating point unit'
    if op in (18, 50, 54, 58, 62):
        return 'an instruction of coprocessor 2'
    if op == 47:
        return 'cache'
    if op in (48, 56):
        return 'll or sc'
    if op == 28 and fn == 63:
        return 'sdbbp'
    if op == 1 and w >> 16 & 31 == 31:
        return 'synci'
    regs = (w >> 21 & 31, w >> 16 & 31, w >> 11 & 31) if op in (0, 28) else (w >> 21 & 31,) if op in (1, 6, 7) else \
        () if op in (2, 3) else (w >> 21 & 31, w >> 16 & 31)
    if 26 in regs or 27 in regs:
        return 'a register of the kernel ($26, $27)'
    return None


def look_code(code, rel, tally):
    """what the instructions of one section do that a comparison with main should know"""
    at_rel = {o for o, _, _ in rel}
    known, frame = {}, 0
    for o in range(0, len(code) - 3, 4):
        w = struct.unpack_from('<I', code, o)[0]
        op, rs, rt, rd, imm = w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31, w & 0xffff
        simm = imm - 65536 if imm & 0x8000 else imm
        n = odd(w)
        if n:
            tally[n] += 1
        if op == 9 and rs == rt == 29 and simm < 0:
            frame = max(frame, -simm)
        if op == 0 and w & 63 in (33, 35, 32, 34) and rd == 29:
            tally['a stack of changing size'] += 1
        if op >= 32 and rs in known and o not in at_rel and not known[rs][1]:
            tally['memory at a fixed address'] += 1
        if op == 0 and w & 63 in (8, 9) and rs in known and not known[rs][1]:
            tally['a jump to a fixed address'] += 1
        if op in (2, 3) and o not in at_rel:
            tally['a jump to a fixed address'] += 1
        if op == 15:
            known[rt] = (imm << 16, o in at_rel)
        elif op in (9, 13) and (rs == 0 or rs in known):
            base = known.get(rs, (0, False))
            known[rt] = (base[0] + simm if op == 9 else base[0] | imm, base[1] or o in at_rel)
        elif op == 0:
            known.pop(rd, None)
        elif 8 <= op <= 14 or 32 <= op < 40 or op == 28:
            known.pop(rt if op != 28 else rd, None)
        if op == 3 or op == 0 and w & 63 == 9:
            for r in (1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 31):
                known.pop(r, None)
        known.pop(0, None)
    return frame


def things(o, member, out):
    """everything of an object that is no code: what it is, how large, and a sum of what is in it"""
    mine = collections.defaultdict(list)
    for name, value, size, _, kind, shndx in o.sym:
        if kind in (1, 6) and size and 0 < shndx < 0xff00 and not o.sec[shndx][2] & 4:
            _, how, flags, body, _ = o.sec[shndx]
            mine[shndx].append((value, value + size))
            what = 'changes from call to call' if flags & 1 and not re.match(r'\.data\.rel\.ro|\.gnu\.linkonce\.d\.rel\.ro', o.sec[shndx][0]) \
                else 'a table'
            out[(re.sub(r'\.\d+', '', name), what, size, hashlib.sha256(body[value:value + size]).hexdigest()[:16] if how != 8 else '')] += 1
        elif shndx == 0xfff2:
            out[(name, 'changes from call to call', size, '')] += 1
    for i, (name, how, flags, body, size) in enumerate(o.sec):
        if not flags & 2 or flags & 4 or not name.startswith(('.rodata', '.data', '.sdata', '.bss', '.sbss', '.lit', '.tbss', '.tdata', '.gnu.linkonce')):
            continue
        at = {x & ~3 for x, _, _ in o.rel[i]}
        rest = [k for k in range(0, size, 4) if k not in at and not any(a <= k < b for a, b in mine[i])]
        if how == 8 and rest:
            out[(name + ' of ' + member, 'changes from call to call', 4 * len(rest), '')] += 1
        for k in rest if how != 8 else ():
            if any(body[k:k + 4]):
                out[('a constant without a name in ' + member, 'a table', 4, body[k:k + 4].hex())] += 1


def inside(path):
    """what the fence compares: a dict of the archive"""
    r = {'outside': set(), 'globals': {}, 'names': set(), 'start': collections.Counter(), 'strings': set(), 'code': {},
         'edges': collections.defaultdict(collections.Counter), 'calls': collections.defaultdict(set), 'size': collections.Counter(),
         'data': collections.Counter(), 'things': collections.Counter()}
    objs = [(n, Obj(b)) for n, b in members(path)]
    where, seen = {}, collections.Counter()
    for n, o in objs:
        for name, _, _, bind, kind, shndx in o.sym:
            if bind and name and shndx:
                r['globals'][name] = (bind, kind, shndx == 0xfff2, 0xff00 <= shndx != 0xfff2)
    for n, o in objs:
        seen[n] += 1
        me = f'{n}#{seen[n]}'

        def node(i, me=me, o=o):
            return f'{me}:{CLONE.sub("", o.sec[i][0])}'
        for i, (name, kind, flags, body, size) in enumerate(o.sec):
            for x in o.sym:
                if x[3] and x[5] == i and x[4] in (1, 2, 0):
                    where[x[0]] = node(i)
        things(o, n, r['things'])
        for i, (name, kind, flags, body, size) in enumerate(o.sec):
            if not flags & 2:
                if not QUIET.fullmatch(name):
                    r['names'].add(name)
                continue
            if not (SECTION.match(name) or QUIET.fullmatch(name)) or re.match(r'\.text\.(startup|exit|unlikely\.|hot\.)', name):
                r['start'][name] += len(o.rel[i]) or 1
            if flags & 4 and (flags & 1 or not name.startswith('.text')):
                r['start'][name + ' (code that can be written)'] += 1
            r['size']['code' if flags & 4 else 'data'] += size
            if name.startswith('.rodata') and flags & 0x20:
                r['strings'] |= {s for s in body.split(b'\0') if len(s) > 3}
            me_n = node(i)
            if flags & 4:
                t = collections.Counter()
                f = look_code(body, o.rel[i], t)
                a, b = r['code'].get(me_n, (collections.Counter(), 0))
                r['code'][me_n] = (a + t, max(b, f))
            elif not name.startswith(('.eh_frame', '.gcc_except')):
                for k in range(0, len(body) - 7, 4):
                    a, b = struct.unpack_from('<II', body, k)
                    if b & 0xfc00003f == 12 and a >> 16 in (0x2402, 0x3402) and 4000 <= a & 0xffff < 4500 or \
                            a & 0xfc00003f == 12 and b >> 16 in (0x2402, 0x3402):
                        r['data']['the bytes of a system call'] += 1
            for _, how, s in o.rel[i]:
                x = o.sym[s]
                if x[5] == 0 and x[0]:
                    r['edges'][me_n][x[0]] += 1
                elif 0 < x[5] < 0xff00 and (o.sec[x[5]][2] & 4):
                    to = node(x[5])
                    if to != me_n:
                        r['edges'][me_n][to] += 1
                        r['calls'][me_n].add(to)
    for a, e in r['edges'].items():
        for b in [b for b in e if ':' not in b and b in r['globals']]:
            to = where.get(b, b)
            if to != a:
                e[to] += e[b]
                r['calls'][a].add(to)
            del e[b]
        r['outside'] |= {b for b in e if ':' not in b}
    return r


def outside_names(core):
    """names that belong to the C library, the player and the rest of a program"""
    out = set()
    root = TC + '/mipsel-unknown-linux-uclibc/'
    libs = [f'{root}{d}/{n}' for d in ('sysroot/usr/lib', 'lib') if os.path.isdir(root + d)
            for n in ('libc.a', 'libm.a', 'libstdc++.a', 'libsupc++.a') if os.path.exists(f'{root}{d}/{n}')]
    for a in libs + [f'{WORK}/lrc.a']:
        out |= set(re.findall(r'^\S+ [A-TV-Z] (\S+)$', subprocess.run([X + 'nm', '--defined-only', a], capture_output=True,
                                                                     text=True).stdout, re.M))
    for d in ('player', 'lib/src', 'lib/include'):
        for p, _, fs in os.walk(f'{TOP}/{d}'):
            for f in fs:
                if f.endswith(('.c', '.h', '.cpp')):
                    out |= set(re.findall(r'^[a-zA-Z_][\w \t*]*?\b(\w+)\s*[(\[=;]', open(f'{p}/{f}', encoding='utf-8',
                                                                                      errors='replace').read(), re.M))
    return out


def bad_reach(r):
    """name -> what it can get at in the end: a function outside that is not only arithmetic"""
    reach = {b: {b} for b in r['outside'] if not PURE.fullmatch(b)}
    todo = True
    back = collections.defaultdict(set)
    for a, e in r['edges'].items():
        for b in e:
            back[b].add(a)
    work = list(reach)
    while work:
        b = work.pop()
        for a in back[b]:
            if not a.split(':')[-1].startswith('.text'):
                continue                # through a table of functions: not followed, see docs/maintaining.md
            have = reach.setdefault(a, set())
            if reach[b] - have:
                have |= reach[b]
                work.append(a)
    del todo
    return reach


def read_by(side, core):
    """what the compiler and the assembler really read, after all tricks with letters, comments and macros"""
    why, words = [], {}
    good = tuple(os.path.realpath(d) + '/' for d in (f'{WORK}/{side}', TC, TOP + '/build/in', TOP + '/cores', TOP + '/lib', TOP + '/tools'))
    for k in ('old', side):
        words[k] = collections.Counter()
        d = f'{WORK}/{k}/read'
        for f in sorted(os.listdir(d)):
            for r in open(f'{d}/{f}', encoding='latin-1').read().replace('\\\n', ' ').split('\n'):
                if f[0] == 'e':
                    words[k]['a date'] += '[-Wdate-time]' in r
                elif f[0] != 'd':
                    words[k][r.strip().lower()] += bool(r.strip())
                elif k == side:
                    for p in re.findall(r'(?:\\.|\S)+', r.partition(': ')[2]):
                        # a name that begins in the folder of the core: four steps up are outside of this side
                        if p[0] == '/' and not os.path.realpath(p).startswith(good) or os.path.normpath(p).startswith('../../../..'):
                            why.append(f'the compiler reads {p[:80]}')
        if not any(f[0] == 'd' for f in os.listdir(d)):
            raise Stop('no list of what the compiler has read')
    if words[side]['a date'] > words['old']['a date']:
        why.append('has the date or the time of the build in it')
    return why + [f'gives the assembler the word {w.split()[-1]}' for w in sorted(words[side] - words['old']) if w != 'a date']


def fence(core):
    old, new = inside(archive(core, 'old')), inside(archive(core, 'new'))
    why = []
    for n in sorted(new['outside'] - old['outside']):
        if not PURE.fullmatch(n):
            why.append(f'the core now needs {n} from outside')
    strangers = outside_names(core)
    for n in sorted(set(new['globals']) - set(old['globals'])):
        if n in strangers or n in old['outside'] or n.startswith(('__wrap_', '__real_', 'retro_', 'frog_')):
            why.append(f'the new name {n} belongs to another part of the program')
    for n, v in new['globals'].items():
        if (v[0] != 1 or v[1] in (6, 10) or v[2] or v[3]) and old['globals'].get(n) != v and not (v[0] == 2 and n.startswith('_Z')):
            why.append(f'{n} is a weak, common, absolute or indirect name')
    for n in sorted(new['names'] - old['names']):
        why.append(f'the new section {n}')
    for n in sorted(set(new['start']) | set(old['start'])):
        if new['start'][n] != old['start'][n]:
            why.append(f'section {n}: {old["start"][n]} entries before, {new["start"][n]} now (code that runs at the start?)')
    for s in sorted(new['strings'] - old['strings']):
        why.append(f'a new text in the program: {s[:60]!r}')
    for name, what, size, _ in sorted(new['things'] - old['things'])[:20]:
        why.append(f'{name} ({size} bytes, {what}) is new or another one')
    if new['data'] - old['data']:
        why.append('its data has the bytes of a system call')
    for k, most in (('code', 48 << 10), ('data', 256 << 10)):
        if new['size'][k] > old['size'][k] + most:
            why.append(f'{new["size"][k] - old["size"][k]} bytes more {k}; {most} are allowed')
    had = collections.Counter()
    for t, _ in old['code'].values():
        had += t
    for n, (t, f) in sorted(new['code'].items()):
        t0, f0 = old['code'].get(n, (collections.Counter(), 0))
        for what in t - t0:
            why.append(f'{n}: {what}')
        if f > max(f0, 512):
            why.append(f'{n}: takes {f} bytes of the stack, {f0} before')
    why += read_by('new', core)
    reach = bad_reach(new)
    for a, e in sorted(new['edges'].items()):
        for b, k in sorted(e.items()):
            far = reach.get(b, set())
            if far and k > old['edges'].get(a, {}).get(b, 0) and (b not in old['edges'].get(a, {}) or ':' not in b):
                why.append(f'{a} now uses {b}' + ('' if b in far else f', which can get at {", ".join(sorted(far)[:4])}'))
    return list(dict.fromkeys(why))


# ---- runs -------------------------------------------------------------------------------------------------------------
def fetched(core=None, only='', names=None):
    """[(name, path)] of the free programs in pr-roms.tsv, fetched once and checked every time"""
    keep = os.environ.get('PR_ROMS', TOP + '/build/ext/pr-roms')
    os.makedirs(keep, exist_ok=True)
    rows = [r.rstrip('\n').split('\t') for r in open(TOP + '/tools/pr-roms.tsv', encoding='utf-8') if r[0] != '#' and r.strip()]
    rows = [r for r in rows if core in (None, r[0]) and only in r[1] and (names is None or r[1] in names)]

    def get(r):
        p = f'{keep}/{r[1]}'
        for turn in range(2):
            if os.path.exists(p) and hashlib.sha256(open(p, 'rb').read()).hexdigest() == r[2]:
                return r[1], p
            if not turn:
                run(['curl', '-fsSL', '--retry', '4', '--retry-all-errors', '--max-time', '180', '-o', p, r[3]])
        raise Stop(f'{r[1]} is not the file we know ({r[3]})')
    return pool(rows, get)


def carts():
    """tools/pr-carts.py"""
    spec = importlib.util.spec_from_file_location('pr_carts', TOP + '/tools/pr-carts.py')
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def roms(core, only=''):
    """[(name, path in BOX)]: what a core is tried with"""
    os.makedirs(BOX + '/roms', exist_ok=True)
    out = fetched(core, only)
    for name, (of, data) in carts().carts().items():
        if of == core and only in name:
            with open(f'{WORK}/{name}', 'wb') as f:
                f.write(data)
            out.append((name, f'{WORK}/{name}'))
    if core == 'snes9x2005':
        # what our own generators make: the chips that the free games do not have
        d = os.environ.get('PR_ROMS', TOP + '/build/ext/pr-roms') + '/snes-gen'
        os.makedirs(d, exist_ok=True)
        for row in open(TOP + '/cores/snes9x2005/layout/free/scenes.tsv', encoding='utf-8'):
            c = row.rstrip('\n').split('\t')
            if c[0] == '=' and len(c) > 2 and only in c[1]:
                p = f'{d}/{os.path.basename(c[1])}'
                w = c[2].split()
                run([sys.executable, '-I', f'{TOP}/cores/snes9x2005/test/{w[0]}'] + [p if x == '@' else x for x in w[1:]])
                out.append((os.path.basename(p), p))
    if not out:
        raise Stop(f'no program for {core} in tools/pr-roms.tsv')
    for name, p in out:
        shutil.copy(p, f'{BOX}/roms/{name}')
    if not os.path.exists(BOX + '/qemu'):
        shutil.copy(QEMU + '/bin/qemu-mipsel', BOX + '/qemu')
    if not os.path.exists(BOX + '/old'):
        raise Stop('pr-speed.py build comes first')
    return [(name, 'roms/' + name) for name, _ in out]


def buttons(core, seed, frames):
    """a script for pr-run: somebody who starts the game and plays without a plan"""
    r = random.Random(seed)
    fire = CORES[core][1]
    out, at = ['0 0'], r.randint(60, 140)
    while at < frames:
        k = r.random()
        if at < 900 and k < .6 or k < .07:
            m, hold, rest = 1 << 3, r.randint(4, 12), r.randint(20, 70)
        elif k < .1:
            m, hold, rest = 1 << 2, r.randint(4, 12), r.randint(10, 40)
        else:
            m = 1 << r.choice((4, 5, 6, 7, 7, 7)) if r.random() < .85 else 0
            m |= 1 << r.choice(fire) if r.random() < .55 or not m else 0
            hold, rest = r.randint(3, 80), r.randint(1, 25)
        out += [f'{at} {m:x}', f'{at + hold} 0']
        at += hold + rest
    return '\n'.join(out) + '\n'


def script(core, seed, frames):
    name = f's{hashlib.sha256(f"{seed} {frames}".encode()).hexdigest()[:12]}.txt'
    new = f'{BOX}/{name}.{threading.get_ident()}'
    with open(new, 'w') as f:
        f.write(buttons(core, seed, frames))
    os.replace(new, f'{BOX}/{name}')    # whole or not at all: another run may be reading it
    return name


def boxed(cmd):
    """as a command that reads BOX, writes no file, and has neither our name nor a network when PR_BOX=1"""
    pre = ['prlimit', '--fsize=0', '--core=0', '--cpu=1500']
    if os.environ.get('PR_BOX') == '1':
        pre = ([] if os.geteuid() == 0 else ['sudo', '-n']) + ['unshare', '-n', '-p', '-m', '-i', '--fork', '--kill-child',
               '--mount-proc', 'setpriv', '--reuid=65534', '--regid=65534', '--clear-groups', '--no-new-privs'] + pre
    return pre + ['setarch', '-R', 'env', '-i'] + (['LD_LIBRARY_PATH=lib'] if os.path.isdir(BOX + '/lib') else []) + cmd


def qemu(side, rom, *args, plugin=None):
    return boxed(['./qemu', '-cpu', '24Kc'] + (['-plugin', plugin, '-d', 'plugin'] if plugin else []) +
                 [f'./{side}', rom, *map(str, args)])


Frame = collections.namedtuple('Frame', 'picture sound memory')
PARTS = {'picture': 'the picture', 'sound': 'the sound', 'memory': 'the memory of the game'}


def play(side, rom, *args, keep=None):
    """(what the core says at the start, [Frame], [states], the battery memory at the end) of one run; a core that does not end
    well gives a reason"""
    p = subprocess.Popen(qemu(side, rom, *args), cwd=BOX, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    first, frames, saved, now, last, done, battery = hashlib.blake2b(), [], [], None, b'', False, b''
    rd = p.stdout

    def close():
        if now:
            frames.append(Frame(*(h if isinstance(h, bytes) else h.digest()[:12] for h in now)))
    try:
        while True:
            head = rd.read(16)
            if len(head) < 16:
                break
            magic, kind, a, n = struct.unpack('<4I', head)
            if magic != 0x46524f47 or n > 64 << 20 or kind > 127:
                return f'{side}: gives back something that is not a record', frames, saved, battery
            body = rd.read(n)
            k = chr(kind)
            if k == 'F':
                close()
                now = [last, hashlib.blake2b(), hashlib.blake2b()]
            elif k == 'V':
                last = hashlib.blake2b(head + body).digest()[:12]
                if now:
                    now[0] = last
            elif k == 'E':
                close()
                now, done = None, True
            elif k in 'IQ' or not now:
                first.update(head + body)
            elif k == 'A':
                now[1].update(body)
            elif k == 'M':
                now[2].update(head + body)
                battery = body if a == 0 else battery
            elif k == 'S':
                saved.append(body)
    finally:
        rd.close()
        p.wait()
    if p.returncode or not done:
        return f'{side}: stops after frame {len(frames)} with status {p.returncode}', frames, saved, battery
    return first.hexdigest(), frames, saved, battery


def states(a, b, moved):
    """Are the saved states the same?  Gambatte, for one, saves some bytes of memory that nobody has set, with addresses of the
    program in them.  Bytes that differ between main's core and main's core at another address (moved) do not count."""
    for x, y in zip(a, b):
        if x == y:
            continue
        z = moved()
        if len(x) != len(y) or not z or len(z[0]) != len(x):
            return 'a saved state is another one'
        free = {k + d for k, (p, q) in enumerate(zip(x, z[0])) if p != q for d in range(-3, 4)}
        bad = [k for k, (p, q) in enumerate(zip(x, y)) if p != q and k not in free]
        if bad:
            return f'a saved state is another one: {len(bad)} bytes, the first at {bad[0]}'
    return None if len(a) == len(b) else 'a saved state is missing'


def differ(a, b):
    """what is different in two runs, but for their saved states, or None"""
    for k, (x, y) in enumerate(zip(a[1], b[1])):
        for part, what in PARTS.items():
            if getattr(x, part) != getattr(y, part):
                return f'frame {k}: {what} is another one'
    if len(a[1]) != len(b[1]) or a[0] != b[0]:
        return b[0] if ':' in b[0] else 'the core says something else about itself, or ends at another frame'
    return None


def pool(jobs, fn):
    with concurrent.futures.ThreadPoolExecutor(JOBS) as ex:
        return list(ex.map(fn, jobs))


def runs(core, seed, only, quick):
    """[(name of the run, rom, script, frames, extra)]"""
    out, all_ = [], roms(core, only)
    frames = 900 if quick else 3000
    for name, rom in all_:
        out.append((f'{name}, buttons 1', rom, script(core, 'one', frames), frames, ('--clock=1000000000',)))
        if not quick:
            out.append((f'{name}, buttons 2 and reset', rom, script(core, 'two', frames), frames,
                        ('--clock=2000000000', f'--reset={frames * 2 // 3}')))
        out.append((f'{name}, buttons nobody knew', rom, script(core, f'{seed} {name}', frames), frames,
                    (f'--clock={random.Random(seed + name).randint(10**9, 2 * 10**9)}',)))
    if not quick:
        r = random.Random(seed + 'long')
        name, rom = r.choice(all_)
        n = r.randint(30000, 45000)
        out.append((f'{name}, {n} frames', rom, script(core, f'{seed} long', n), n, (f'--clock={r.randint(10**9, 2 * 10**9)}',)))
    return out


def same(core, seed, only, quick):
    """picture, sound, memory and states, from power on and from the other core's states"""
    total, written, know = [0], set(), carts()

    def one(job):
        name, rom, s, n, extra = job
        cut = n // 2 + 7
        old = play('old', rom, f'--frames={n}', f'--script={s}', f'--save={cut}', *extra)
        if ':' in old[0]:
            raise Stop(f'{name}: main itself fails: {old[0]}')
        new = play('new', rom, f'--frames={n}', f'--script={s}', f'--save={cut}', *extra)
        total[0] += len(old[1])
        if len(set(old[3])) > 8:
            written.add(rom)
        if rom.startswith('roms/battery-') and know.sound(old[3]):
            raise Stop(f'{name}: main itself does not keep the save: {know.sound(old[3])}')
        d = differ(old, new) or states(old[2], new[2], lambda: play('moved', rom, f'--frames={cut + 2}', f'--script={s}',
                                                                        f'--save={cut}', *extra)[2])
        if d:
            return f'{name}: {d}'
        if n > 10000 or not old[2] or not old[2][0]:
            return None
        # a game that goes on from a save of the other core
        st = f'st{hashlib.sha256(name.encode()).hexdigest()[:12]}'
        for k, x in (('old', old), ('new', new)):
            with open(f'{BOX}/{st}.{k}', 'wb') as f:
                f.write(x[2][0])
        want = play('old', rom, '--frames=400', f'--script={s}', f'--load={st}.old', *extra)
        for side, st_of in (('new', 'old'), ('old', 'new')):
            got = play(side, rom, '--frames=400', f'--script={s}', f'--load={st}.{st_of}', *extra)
            d = None if ':' in want[0] and ':' in got[0] else differ(want, got)     # main cannot load it either
            if d:
                return f'{name}: {side} core with a state of the {st_of} one: {d}'
        os.remove(f'{BOX}/{st}.old')
        os.remove(f'{BOX}/{st}.new')
        return None
    jobs = runs(core, seed, only, quick)
    why = [w for w in pool(jobs, one) if w]
    say(f'{core}: {len(jobs)} runs, {total[0]} frames in each core, {len(written)} programs that wrote a save, seed {seed}')
    if not written and not only:
        raise Stop('no program saved anything, so nothing is known about saves')
    return why


def plugin():
    so = BOX + '/libpr-cost.so'
    if not os.path.exists(so):
        flags = subprocess.run(['pkg-config', '--cflags', '--libs', 'glib-2.0'], capture_output=True, text=True).stdout.split()
        run(['gcc', '-O2', '-shared', '-fPIC', f'-I{QEMU}/include', TOP + '/tools/pr-cost.c', '-o', so] + flags)
        os.chmod(so, 0o755)
    return so


def count(side, rom, *args, options):
    p = subprocess.run(qemu(side, rom, *args, '--quiet', plugin='./libpr-cost.so,' + options), cwd=BOX, capture_output=True,
                       text=True, errors='replace')
    if p.returncode:
        raise Stop(f'{side} {rom}: stops with status {p.returncode} while it is counted: {p.stderr[-300:]}')
    return p.stderr


def strange(before, now):
    """what a run asked the system for, or ran outside the text of the program, that main's core does not"""
    a, b = [{m[0].replace('O ', '') for m in re.finditer(r'^S \d+$|^O (?=\w+$)', t, re.M)} for t in (before, now)]
    return ['runs code that is not in the text of the program' if x == '' else f'makes the system call {x[2:]}' for x in sorted(b - a)]


# ---- did the new lines run? -------------------------------------------------------------------------------------------
BRANCH = re.compile(r'b(eq|ne|eqz|nez|lez|gtz|ltz|gez|ltzal|gezal)l?$')


def its_lines(core, patch, side):
    """{file: {line}} that are new (side look) or that the patch takes away (side was), or use a macro of which that is true"""
    d = f'{WORK}/{side}/out/trees/{core}'
    d += '/src' if os.path.isdir(d + '/src/pico') else ''
    lines, macros, sign, texts = collections.defaultdict(set), set(), '+' if side == 'look' else '-', {}
    for p, _, fs in os.walk(d):
        for f in fs:
            if SOURCE.search(f):
                q = f'{p}/{f}'
                texts[os.path.relpath(q, d)] = open(q, encoding='latin-1').read().split('\n')

    def macro_at(t, n):
        k = n - 1
        while k > 0 and t[k - 1].rstrip().endswith('\\'):
            k -= 1
        m = re.match(r'\s*#\s*define\s+(\w+)|\s*\.macro\s+(\w+)', t[k])
        return (m[1] or m[2]) if m else None
    for path, hunks in read_patch(open(patch, encoding='utf-8', newline='').read(), core):
        for old, new, body in hunks:
            n = new if sign == '+' else old
            for r in body:
                if r[0] == sign:
                    m = macro_at(texts[path], n)
                    if m:
                        macros.add(m)
                    else:
                        lines[path].add(n)
                n += r[0] in (' ', sign)
    todo = set(macros)
    while todo:
        words = re.compile(r'\b(' + '|'.join(sorted(todo)) + r')\b')
        todo = set()
        for path, t in texts.items():
            for n, r in enumerate(t, 1):
                if words.search(r):
                    m = macro_at(t, n)
                    if m and m not in macros:
                        macros.add(m)
                        todo.add(m)
                    elif not m:
                        lines[path].add(n)
    return lines, sorted(macros)


def code_of(core, side, lines):
    """({(file, line): [addresses]}, {address of a branch: where it goes}, {(file, line): [moves with a condition]}) of these lines"""
    tree = f'{WORK}/{side}/out/trees/{core}/'
    at, watch, moves, here, n = collections.defaultdict(list), {}, collections.defaultdict(set), None, 0
    ends = collections.defaultdict(list)
    for f in lines:
        ends[os.path.basename(f)].append(f)
    dump = subprocess.Popen([X + 'objdump', '-dl', '--no-show-raw-insn', f'{WORK}/{side}/run'], stdout=subprocess.PIPE, text=True,
                            errors='replace')
    for r in dump.stdout:
        m = re.match(r' *([0-9a-f]+):\t(\S+)\s*(.*)', r)
        if m:
            n += 1
            if here:
                a, op, t = int(m[1], 16), m[2], re.search(r'([0-9a-f]+) <', m[3])
                at[here].append(a)
                if BRANCH.match(op) and t:
                    watch[a] = int(t[1], 16)
                elif op in ('movz', 'movn', 'movf', 'movt'):
                    moves[here].add(a)
            continue
        m = re.match(r'(\S+):(\d+)(?: \(discriminator \d+\))?$', r)
        if m:
            q = os.path.normpath(m[1])
            q = q[len(tree):] if q.startswith(tree) else q
            q = q[4:] if q.startswith('src/') else q
            here = next(((f, int(m[2])) for f in ends[os.path.basename(q)] if (q == f or f.endswith('/' + q) or q.endswith('/' + f)) and
                         int(m[2]) in lines[f]), None)
        elif re.match(r'[0-9a-f]+ <(.+)>:$', r):
            here = None
    if dump.wait() or n < 1000:
        raise Stop('no program to look at: pr-speed.py build comes first')
    return at, watch, moves


def seen(core, patch, seed, only, quick):
    """every new line ran in some test, and every choice in it went both ways: a condition that the tests
    never met is for a person, whatever it is there for.  The same for what the patch takes away, in main's core"""
    plugin()
    why, part = [], {}
    for side in ('look', 'was'):
        lines, macros = its_lines(core, patch, side)
        part[side] = code_of(core, side, lines)
        with open(f'{BOX}/{side}.watch', 'w') as f:
            f.writelines(f'{a:x} {t:x} {a + 8:x}\n' for a, t in part[side][1].items())
        if side == 'look':
            news = ' (macros: ' + ', '.join(macros) + ')' if macros else ''
            # the core that is measured has another -O: does it have a choice that "look" does not?
            real, turns, moves = code_of(core, 'new', lines)
            look_at, look_turns, look_moves = part['look']
            for p in sorted(real):
                if (moves[p] or any(a in turns for a in real[p])) and not look_moves[p] and not any(a in look_turns for a in look_at.get(p, ())):
                    why.append(f'{p[0]}:{p[1]} has a choice only in the finished core, not where we can follow it')
    if not part['look'][0]:
        why.append('no new line makes an instruction: the patch only takes away, or changes data')
    jobs = [j for j in runs(core, seed, only, quick) if j[3] < 10000]

    def one(job):
        name, rom, s, n, extra = job
        t = {k: count(k, rom, f'--frames={n}', f'--script={s}', *extra, options=f'seen={k}.watch') for k in part}
        why.extend(f'{name}: {x}' for x in strange(t['was'], t['look']))
        return t
    texts = pool(jobs, one)
    for side, (at, watch, moves) in part.items():
        ran, bits = set(), collections.Counter()
        ours = {a for v in at.values() for a in v}
        lo, hi = min(ours, default=0), max(ours, default=0)
        for text in texts:
            for m in re.finditer(r'^([XB]) (\w+) (\w+)$', text[side], re.M):
                a, b = int(m[2], 16), int(m[3], 16)
                if m[1] == 'B':
                    bits[a] |= b
                elif a <= hi and b > lo:
                    ran.update(x for x in range(a, b, 4) if x in ours)
        tree = f'{WORK}/{side}/out/trees/{core}/'
        tree += 'src/' if os.path.isdir(tree + 'src/pico') else ''

        def src(p):
            return open(tree + p[0], encoding='latin-1').read().split('\n')[p[1] - 1].strip()[:90]
        it = '' if side == 'look' else 'taken away: '
        for p in sorted(at):
            if not ran & set(at[p]):
                why.append(f'{it}{p[0]}:{p[1]} never ran: {src(p)}')
                continue
            way = {bits[a] for a in at[p] if a in watch and a in ran}
            if way - {3}:
                why.append(f'{it}{p[0]}:{p[1]} always went the same way: {src(p)}')
            elif moves[p] & ran:
                why.append(f'{it}{p[0]}:{p[1]} has a choice without a branch, which the tests cannot follow: {src(p)}')
    say(f'{core}: {len(part["look"][0])} new lines with code{news}, {len(part["look"][1])} choices; {len(part["was"][0])} taken away, '
        f'{len(part["was"][1])} choices; {len(jobs)} runs')
    return why


# ---- is it faster? ----------------------------------------------------------------------------------------------------
PLACES = 16                             # as many as MOST in tools/pr-cost.c


def places(side):
    """The program with its functions and data at PLACES other places each.  Where in the cache a function begins comes from
    its name alone: so a change does not push all others to new places, which would cost or win more than most changes do."""
    t = run([X + 'nm', '-n', '-S', '--defined-only', f'{WORK}/{side}/run'])
    code, data = [], []
    for a, s, k, n in re.findall(r'^(\w{8}) (\w{8}) (\w) (\S+)$', t, re.M):
        (code if k in 'tTwW' else data).append((int(a, 16), int(s, 16), n))
    frame = next(a for a, _, n in code if n == 'pr_frame')
    with open(f'{BOX}/{side}.place', 'w') as f:
        for kind, what in (('c', code), ('d', data)):
            for k in range(PLACES):
                end, free = 0, 0x10000000 if kind == 'c' else 0x40000000
                for a, s, n in what:
                    if a < end:
                        continue        # a second name of the same thing
                    end = a + max(s, 4)
                    want = 16 * int.from_bytes(hashlib.sha256(f'{k} {CLONE.sub("", n)}'.encode()).digest()[:2], 'little') & 8191
                    to = free + (want - free & 8191)    # 8 KiB: one way of a cache
                    free = to + (end - a + 15 & ~15)
                    f.write(f'{kind} {k} {a:x} {end:x} {to:x}\n')
    return frame


def cost(i, ic, dl, ds, mul=0, div=0):
    """Milliseconds: the model of docs/hardware.md (918 MHz, caches of 16 KiB).  It does not know what multiplications and
    divisions cost.  So those that the change adds count with the most they can cost by the manuals of such processors
    (5 and 37 cycles) and those that it saves with nothing: no change looks faster than it is because of them"""
    return (1.71 * i + 137.2 * ic + 181 * dl + 63.7 * ds + 5 * max(0, mul) + 37 * max(0, div)) / 918000


def whole(core, seed, only, quick):
    """what the instructions of whole games say, from the first frame on: a change must not get slower later"""
    frame = {k: next(int(a, 16) for a, n in re.findall(r'^(\w{8}) \w (\S+)$', run([X + 'nm', f'{WORK}/{k}/run']), re.M) if n == 'pr_frame')
             for k in ('old', 'new')}
    plugin()
    each, all_, r = 60, roms(core, only), random.Random(seed + 'whole')
    jobs = [(name, rom, 3000) for name, rom in all_]
    if not quick:
        jobs.append((*r.choice(all_), r.randint(30000, 45000)))

    def one(job):
        name, rom, n = job
        s = script(core, f'{seed} {name}', n)
        w = {}
        for k in frame:
            t = count(k, rom, f'--frames={n}', f'--script={s}', options=f'frame={frame[k]:x},each={each}')
            w[k] = [int(m) for m in re.findall(r'^W \d+ (\d+)$', t, re.M)]
        if len(w['old']) != len(w['new']) or len(w['old']) < n // each:
            raise Stop(f'{name}: {len(w["old"])} and {len(w["new"])} groups of frames counted, {n // each} wanted')
        more = [100 * (b / a - 1) for a, b in zip(w['old'], w['new'])]
        top = max(range(len(more)), key=more.__getitem__)
        total = 100 * (sum(w['new']) / sum(w['old']) - 1)
        if more[top] > MORE or total > LOSS:
            return f'{name}: {more[top]:.1f} % more work around frame {top * each}, {total:+.1f} % in all {n} frames'
        return None
    why = [x for x in pool(jobs, one) if x]
    say(f'{core}: the work of {sum(j[2] for j in jobs)} frames in {len(jobs)} runs compared, second by second')
    return why


def faster(core, only, quick):
    plugin()
    why = []
    frame = {k: places(k) for k in ('old', 'new')}
    warm, n = 30, 60 if quick else 150

    def one(job):
        name, rom, start = job
        s = script(core, 'speed', 6000)
        st = f'sp{hashlib.sha256((name + str(start)).encode()).hexdigest()[:12]}'
        got = play('old', rom, f'--frames={start + 1}', f'--script={s}', f'--save={start}')
        if ':' in got[0] or not got[2] or not got[2][0]:
            raise Stop(f'{name}: main gives no state at frame {start}' + (f' ({got[0]})' if ':' in got[0] else ''))
        with open(f'{BOX}/{st}', 'wb') as f:
            f.write(got[2][0])
        res, texts, had = {}, [], None
        for side in ('old', 'new'):
            t = count(side, rom, f'--frames={warm + n}', f'--script={s}', f'--load={st}',
                      options=f'frame={frame[side]:x},skip={warm},n={n},place={side}.place')
            texts.append(t)
            rows = [list(map(int, r.split()[2:])) for r in t.split('\n') if r.startswith('F ')]
            if len(rows) != n:
                raise Stop(f'{name}: {len(rows)} frames counted, {n} wanted')
            had = rows if side == 'old' else had
            res[side] = [[cost(r[0], r[3 + k], r[3 + PLACES + k], r[3 + 2 * PLACES + k], r[1] - h[1], r[2] - h[2])
                          for r, h in zip(rows, had)] for k in range(PLACES)]
            res[side + ' i'] = sum(r[0] for r in rows) / n
        os.remove(f'{BOX}/{st}')
        why.extend(f'{name}: {x}' for x in strange(*texts))
        return res
    all_ = roms(core, only)
    jobs = [(name, rom, start) for k, (name, rom) in enumerate(all_)
            for start in ((1500,) if quick else (900, 2400) if len(all_) <= 20 else (900 + k % 2 * 1500,))]
    gains, inst = [[] for _ in range(PLACES)], []
    say(f'{"program and frame":44} {"ms before":>9} {"ms now":>9} {"change":>8} {"instructions":>12} {"worst frame":>14}')
    for (name, _, start), r in zip(jobs, pool(jobs, one)):
        o = [statistics.fmean(x) for x in r['old']]
        w = [statistics.fmean(x) for x in r['new']]
        for k in range(PLACES):
            gains[k].append(100 * (1 - w[k] / o[k]))
        g = 100 * (1 - statistics.fmean(w) / statistics.fmean(o))
        inst.append(100 * (1 - r['new i'] / r['old i']))
        top = {k: max(statistics.fmean(p[f] for p in r[k]) for f in range(n)) for k in ('old', 'new')}
        say(f'{name + " @" + str(start):44} {statistics.fmean(o):9.3f} {statistics.fmean(w):9.3f} {-g:+7.2f}% {-inst[-1]:+11.2f}% '
            f'{top["old"]:6.2f} {top["new"]:6.2f}')
        if g < -LOSS:
            why.append(f'{name}: {-g:.2f} % slower; {LOSS} % is the most that one program may lose')
        if top['new'] > top['old'] * 1.01 + 0.02:
            why.append(f'{name}: its worst frame takes {top["new"]:.2f} ms, {top["old"]:.2f} before')
    each = [statistics.fmean(g) for g in gains]
    mean, err = statistics.fmean(each), statistics.stdev(each) / len(each) ** .5
    say(f'{core}: a frame costs {-mean:+.2f} % (+- {err:.2f} from the places in the caches), {-statistics.fmean(inst):+.2f} % '
        f'instructions, over {len(jobs)} scenes [model]')
    if mean < GAIN or mean < 2 * err:
        why.append(f'not faster: {mean:.2f} % less, wanted are {GAIN} % and twice the uncertainty of {err:.2f}')
    return why


# ---- the calls ---------------------------------------------------------------------------------------------------------
def what(old, new):
    """the core that a change is for, when it can be a speed change (tools/pr-class.py decides)"""
    f = run(['git', '-C', TOP, 'diff', '--no-renames', '--raw', '-z', old, new]).split('\0')
    p = place(f[1]) if len(f) == 3 else None    # exactly one file
    return (p[0], f[1]) if p and re.fullmatch(r':000000 100644 [0-9a-f]+ [0-9a-f]+ A', f[0]) else None


def verdict(title, why, notes=()):
    say(f'\n{title}: ' + ('yes' if not why else 'NO, or a person has to look'))
    for w in why[:60]:
        say('  ' + w)
    if len(why) > 60:
        say(f'  and {len(why) - 60} more')
    for n in notes:
        say('  for the reader: ' + n)
    return not why


def main(argv):
    opts = {a.split('=')[0]: a.partition('=')[2] for a in argv if a.startswith('--')}
    args = [a for a in argv if not a.startswith('--')]
    if not args or set(opts) - {'--seed', '--only', '--quick', '--anyway'}:
        print(__doc__.split('\n\n')[1], file=sys.stderr)
        return 2
    seed, only, quick = opts.get('--seed', 'nobody'), opts.get('--only', ''), '--quick' in opts
    anyway = '--anyway' in opts
    do, args = args[0], args[1:]
    if do == 'what' and len(args) == 2:
        r = what(*args)
        if r:
            print(f'core={r[0]}\npatch={r[1]}')
        return 0
    need_patch = do in ('try', 'text', 'build', 'seen')
    if do not in ('try', 'text', 'build', 'fence', 'same', 'seen', 'whole', 'faster') or len(args) != 1 + need_patch or args[0] not in CORES:
        print(__doc__.split('\n\n')[1], file=sys.stderr)
        return 2
    core, patch, ok = args[0], args[1] if need_patch else None, True
    if do in ('try', 'text'):
        ok = verdict('the text of the patch', *text_reasons(open(patch, encoding='utf-8', newline='').read(), core))
    if (ok or anyway) and do in ('try', 'build'):
        build(core, patch, anyway)
    if (ok or anyway) and do in ('try', 'fence'):
        ok &= verdict('made of the same things', fence(core))
    if not ok and not anyway:
        return 1                        # nothing of it runs
    if do in ('try', 'same'):
        ok &= verdict('the same picture, sound, memory and states', same(core, seed, only, quick))
    if do in ('try', 'seen'):
        ok &= verdict('all of it ran in the tests', seen(core, patch, seed, only, quick))
    if do in ('try', 'whole'):
        ok &= verdict('no slower later', whole(core, seed, only, quick))
    if do in ('try', 'faster'):
        ok &= verdict('faster', faster(core, only, quick))
    return 0 if ok else 1


if __name__ == '__main__':
    try:
        sys.exit(main(sys.argv[1:]))
    except (Stop, OSError) as e:
        print(f'pr-speed.py: {e}', file=sys.stderr)
        sys.exit(2)
