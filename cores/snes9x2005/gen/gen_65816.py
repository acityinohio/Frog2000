#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""gen_65816.py -- generate a computed-goto 65816 interpreter for Snes9x 2005.

    gen_65816.py [--src DIR] [--out FILE] [--mut N[,N...]] [--list-muts]

Reads Snes9x 2005's own 65816 sources (pinned libretro/snes9x2005 @ b6035697):
    DIR/cpuops.c   the 482 opcode functions and the five SOpcodes tables
    DIR/cpuaddr.h  the addressing-mode helpers
    DIR/cpumacro.h the ALU / RMW / load / store helpers
    DIR/cpuexec.h  S9xFixCycles (checked, then re-expressed as FIXCYCLES)
and emits ONE C file (default ./cpu_gen.c; it carries Snes9x's licence, being
a mechanical transformation of Snes9x code) that replaces S9xMainLoop()
(cpuexec.c) when compiled with -DCPU_GEN:

  * one handler per opcode function (all 256 opcodes x the five tables E1,
    M1X1, M1X0, M0X1, M0X0; a function shared by several tables is emitted
    once), each the body of the cpuops.c function with every helper and macro
    it uses inlined, in the source's own statement order;
  * dispatch: 32-bit label offsets (&&H_x - &&H_base) per table, no
    relocations (the device build is a static PIE linked with -z text); every
    handler ends with its own copy of the fetch / dispatch (DISPATCH()), and
    rare paths carry branch hints (HINTS) so that the common path is laid
    out contiguously (the function is larger than the +-128 KiB branch range;
    a far block costs a 5-instruction long-branch sequence each way);
  * state: the Registers / lazy flags / ICPU / CPU structures of Snes9x stay
    where they are (other code reads them).  Only CPU.PC, CPU.Cycles,
    CPU.PCBase, CPU.MemSpeed(x2) and OpAddress live in locals; they are
    written back (SPILL) before anything outside the generated code can look
    at them and re-read (RELOAD) after it returns.  Settings.Shutdown and
    "an SA-1 WaitByte address is set" are read once per call (memmap.c sets
    them at ROM load only);
  * memory: S9xGetByte/GetWord/SetByte/SetWord are inlined for blocks whose
    Map/WriteMap entry is a real pointer (getset.c's own fast branch, with the
    same speed, WaitAddress and SA-1 WaitByte bookkeeping); everything else
    (I/O, SRAM, special chips, word accesses that cross a 4 KiB block) calls
    the original function.  S9xSetPCBase is inlined the same way;
  * the main loop keeps cpuexec.c's S9xMainLoop_{SA1,NoSA1}_{SFX,NoSFX}
    structure (-DLAGFIX included) but skips APU_EXECUTE, the CPU.Flags test,
    the SA-1 test and the HBlank test between two instructions when they
    provably do nothing: "deadline" is min(CPU.NextEvent, APU.Cycles) computed
    when CPU.Flags == 0 and the SA-1 is idle, and every path that can change
    any of these inputs (an I/O call, the shutdown APU loops, an SA-1 WaitByte
    hit) forces the full path for the instruction (FORCE).

Bit-exactness rules the transformation follows (and the generator checks):
  * every bus access is the same call or the same inlined fast branch, in the
    same order.  C leaves the order of the two calls in
    "S9xGetWord(a) + (S9xGetByte(a + 2) << 16)" unspecified; the reference
    build (gcc, -O2) evaluates them left to right (checked on Op67M1, OpDC,
    Op77M1, Op87M1 by disassembly), so such statements are rewritten into
    explicit left-to-right temporaries (hoist()), and anything else with two
    bus calls in one statement aborts generation;
  * every CPU.Cycles increment stays at its place.  ONE_CYCLE / TWO_CYCLES
    are the constants 6 / 12 in S9xMainLoop(): when they are not (the
    overclock option; libretro.c's check_variables() changes them only
    between frames) it runs cpuexec.c's own S9xMainLoop, renamed
    S9xMainLoop_Orig by the patch.  cpu_gen_step() (test harness) reads them
    once per call;
  * the opcode functions are recognised by the SHA-1 of the inputs; a
    different source aborts unless --force (then the checks below still run:
    unknown calls, unknown CPU fields, leftover CPU.PC/Cycles uses, OpAddress
    read before written, multi-access statements).

--mut N injects mutation N (see --list-muts) for the mutation gate.
"""
import argparse, hashlib, os, re, sys

PINNED = {  # sha1 of the pristine inputs at b60356971fc9caae02cd0853676dced886a08be7
    'cpuops.c':  'd2b4a7f3f6ee4233b9ee7f12522b965ad8e48f2f',
    'cpuaddr.h': '1ca9052d122a53d9760d0e53138fb716f95af4d5',
    'cpumacro.h': '2786fe523cd51be8e9475679f931f72222f3f718',
    'cpuexec.h': '27ae557793739845eadcee865f4c56e3eae2549f',
    '65c816.h': '8ab0ad185f4dcafe6c3b792bb3b372d79db7719c',   # (asm back end only)
}
DEFS = {'FAST_ALIGNED_LSB_WORD_ACCESS'}  # MIPSEL (port.h); not SA1_OPCODES, not USE_BLARGG_APU
TABLES = ['E1', 'M1X1', 'M1X0', 'M0X1', 'M0X0']

# Mutations for gate (d): (handler, old, new) applied to the generated body text.
MUTATIONS = {
    1: ('Op65M1', 'if (A1 > 9)', 'if (A1 > 10)',
        'ADC dp (8-bit): decimal-mode low-digit carry threshold 9 -> 10'),
    2: ('OpEEM0', 'WR8(Work16 >> 8, OpAddress + 1); WR8(Work16 & 0xFF, OpAddress);',
        'WR8(Work16 & 0xFF, OpAddress); WR8(Work16 >> 8, OpAddress + 1);',
        'INC abs (16-bit): the two byte writes swapped (bus order)'),
    3: ('OpC8X1', 'cyc += oc1;', '',
        'INY (8-bit index): the ONE_CYCLE increment dropped'),
    4: ('Op69M1', 'if (A1 > 9)', 'if (A1 > 10)',
        'ADC #imm (8-bit): decimal-mode low-digit carry threshold 9 -> 10'),
}


def die(msg):
    sys.stderr.write('gen_65816.py: %s\n' % msg)
    sys.exit(1)


# ---------------------------------------------------------------- C front end
def preprocess(text, defs):
    """Evaluate the #if/#ifdef structure for DEFS (only 'defined X' tests occur);
    keep #define lines (macros are parsed later)."""
    out, stack = [], []
    lines = text.split('\n')
    i = 0
    while i < len(lines):
        line = lines[i]
        s = line.strip()
        m = re.match(r'#\s*(ifdef|ifndef|if|elif|else|endif)\b\s*(.*)', s)
        if m:
            d, arg = m.group(1), m.group(2).strip()
            arg = re.sub(r'/\*.*?\*/', '', arg).strip()
            if d in ('ifdef', 'ifndef'):
                v = arg in defs
                if d == 'ifndef':
                    v = not v
                stack.append([v, v])
            elif d == 'if':
                mm = re.match(r'!?\s*defined\s*\(?\s*(\w+)\s*\)?$', arg)
                if not mm:
                    die('unsupported #if: ' + arg)
                v = mm.group(1) in defs
                if arg.startswith('!'):
                    v = not v
                stack.append([v, v])
            elif d == 'elif':
                mm = re.match(r'defined\s*\(?\s*(\w+)\s*\)?$', arg)
                if not mm:
                    die('unsupported #elif: ' + arg)
                v = (not stack[-1][1]) and mm.group(1) in defs
                stack[-1][0] = v
                stack[-1][1] |= v
            elif d == 'else':
                stack[-1][0] = not stack[-1][1]
                stack[-1][1] = True
            else:
                stack.pop()
            i += 1
            continue
        if all(x[0] for x in stack):
            out.append(line)
        i += 1
    if stack:
        die('unbalanced #if')
    return '\n'.join(out)


def strip_comments(t):
    t = re.sub(r'/\*.*?\*/', ' ', t, flags=re.S)
    return re.sub(r'//[^\n]*', ' ', t)


def parse_macros(text):
    """Function-like #defines: name -> (params, body)."""
    macros = {}
    lines = text.split('\n')
    i = 0
    while i < len(lines):
        line = lines[i]
        m = re.match(r'\s*#\s*define\s+(\w+)\(([^)]*)\)(.*)$', line)
        if m:
            body = m.group(3)
            while body.rstrip().endswith('\\'):
                body = body.rstrip()[:-1] + ' '
                i += 1
                body += lines[i]
            params = [p.strip() for p in m.group(2).split(',') if p.strip()]
            macros[m.group(1)] = (params, norm(body))
        i += 1
    return macros


def remove_directives(text):
    """Drop preprocessor lines (with their continuation lines)."""
    out, lines, i = [], text.split('\n'), 0
    while i < len(lines):
        if lines[i].lstrip().startswith('#'):
            while lines[i].rstrip().endswith('\\'):
                i += 1
            i += 1
            continue
        out.append(lines[i])
        i += 1
    return '\n'.join(out)


def norm(s):
    return re.sub(r'\s+', ' ', s).strip()


def match_paren(t, i):
    """t[i] == '(' -> index just past the matching ')'."""
    assert t[i] == '('
    depth = 0
    j = i
    while j < len(t):
        c = t[j]
        if c == '(':
            depth += 1
        elif c == ')':
            depth -= 1
            if depth == 0:
                return j + 1
        j += 1
    die('unbalanced parentheses: ' + t[i:i + 60])


def split_args(s):
    """'a, f(b, c), d' -> ['a', 'f(b, c)', 'd'] (top-level commas)."""
    args, depth, cur = [], 0, ''
    for c in s:
        if c in '([':
            depth += 1
        elif c in ')]':
            depth -= 1
        if c == ',' and depth == 0:
            args.append(cur.strip())
            cur = ''
        else:
            cur += c
    if cur.strip():
        args.append(cur.strip())
    return args


def parse_functions(text):
    """'[static] [INLINE] void name(params) { body }' -> name -> (params, body)."""
    funcs = {}
    for m in re.finditer(r'(?:static\s+)?(?:INLINE\s+)?void\s+(\w+)\s*\(([^)]*)\)\s*\{', text):
        i = m.end()
        depth = 1
        while depth:
            if text[i] == '{':
                depth += 1
            elif text[i] == '}':
                depth -= 1
            i += 1
        params = []
        for p in m.group(2).split(','):
            p = p.strip()
            if p and p != 'void':
                pm = re.match(r'(.*?)(\w+)$', p)
                params.append((norm(pm.group(1)), pm.group(2)))
        funcs[m.group(1)] = (params, norm(text[m.end():i - 1]))
    return funcs


def parse_tables(text):
    tabs = {}
    for t in TABLES:
        m = re.search(r'SOpcodes\s+S9xOpcodes%s\s*\[256\]\s*=\s*\{(.*?)\};' % t, text, re.S)
        if not m:
            die('table %s not found' % t)
        ents = re.findall(r'\{\s*(\w+)\s*\}', m.group(1))
        if len(ents) != 256:
            die('table %s has %d entries' % (t, len(ents)))
        tabs[t] = ents
    return tabs


TOKEN = re.compile(r'[A-Za-z_]\w*|0[xX][0-9a-fA-F]+|\d+|->|\+\+|--|\S')


def subst_ident(body, mapping):
    """Replace identifier tokens (not member names after '.'/'->')."""
    out, prev = [], ''
    pos = 0
    for m in re.finditer(r'[A-Za-z_]\w*|->|\.|\s+|.', body):
        tok = m.group(0)
        if tok in mapping and re.match(r'[A-Za-z_]', tok) and prev not in ('.', '->'):
            out.append(mapping[tok])
        else:
            out.append(tok)
        if not tok.isspace():
            prev = tok
        pos = m.end()
    return ''.join(out)


# ---------------------------------------------------------------- expansion
class Expander:
    def __init__(self, macros, funcs):
        self.macros = macros    # name -> (params, body)       C preprocessor semantics
        self.funcs = funcs      # name -> (params, body)       inline helpers (statements)
        self.uid = 0

    def expand(self, body):
        names = '|'.join(sorted(list(self.macros) + list(self.funcs), key=len, reverse=True))
        rx = re.compile(r'(?<![\w.])(%s)\s*\(' % names)
        for _ in range(10000):
            m = rx.search(body)
            if not m:
                return body
            name = m.group(1)
            po = body.index('(', m.start())
            pe = match_paren(body, po)
            args = split_args(body[po + 1:pe - 1])
            if name in self.macros:
                params, mbody = self.macros[name]
                if len(args) != len(params):
                    die('macro %s: %d args' % (name, len(args)))
                rep = subst_ident(mbody, dict(zip(params, args)))
                body = body[:m.start()] + rep + body[pe:]
            else:
                params, fbody = self.funcs[name]
                if len(args) != len(params):
                    die('function %s: %d args' % (name, len(args)))
                rest = body[pe:]
                sm = re.match(r'\s*;', rest)
                if not sm:
                    die('function %s used as an expression' % name)
                decls, mapping = [], {}
                for (ptype, pname), a in zip(params, args):
                    if ptype == 'bool':
                        if a not in ('true', 'false'):
                            die('%s(%s): non-constant bool' % (name, a))
                        mapping[pname] = a
                    else:
                        self.uid += 1
                        nn = '%s_%d' % (pname, self.uid)
                        decls.append('%s %s = (%s);' % (ptype, nn, a))
                        mapping[pname] = nn
                rep = '{ ' + ' '.join(decls) + (' ' if decls else '') + subst_ident(fbody, mapping) + ' }'
                body = body[:m.start()] + rep + rest[sm.end():]
        die('expansion does not terminate')


# ---------------------------------------------------------------- translation
SUBS = [
    (r'\bCPU\.PCBase\b', 'pcb'),
    (r'\bCPU\.PC\b', 'pc'),
    (r'\bCPU\.Cycles\b', 'cyc'),
    (r'\bCPU\.MemSpeedx2\b', 'ms2'),
    (r'\bCPU\.MemSpeed\b', 'ms'),
    (r'\bONE_CYCLE\b', 'oc1'),
    (r'\bTWO_CYCLES\b', 'oc2'),
    (r'\bS9xGetByte\b', 'RD8'),
    (r'\bS9xGetWord\b', 'RD16'),
    (r'\bS9xSetByte\b', 'WR8'),
    (r'\bS9xSetWord\b', 'WR16'),
    (r'\bS9xSetPCBase\b', 'SETPCBASE'),
    (r'\bS9xFixCycles\s*\(\s*\)', 'FIXCYCLES()'),
    (r'\bSettings\.Shutdown\b', 'shut'),
    (r'\breturn\s*;', 'DISPATCH();'),
]

# The shutdown speed hacks (CPUShutdown, ForceShutdown, WAI) run the SPC700
# up to CPU.NextEvent with ICPU.CPUExecuting false, where spc700.c's
# APUShutdown reads and writes CPU.Cycles.  The loop, verbatim, becomes the
# out-of-line gen_apu_idle() (same statements), with the locals spilled
# around it and the full between-instruction path forced after it.
IDLE_LOOP = ('ICPU.CPUExecuting = false; do { APU_EXECUTE1(); } '
             'while (APU.Cycles < CPU.NextEvent); ICPU.CPUExecuting = true;')
IDLE_CALL = 'SPILL(); gen_apu_idle(); RELOAD(); FORCE();'

ALLOWED_CALLS = {
    'RD8', 'RD16', 'WR8', 'WR16', 'SETPCBASE', 'FIXCYCLES', 'SPILL', 'RELOAD', 'FORCE', 'DISPATCH',
    'GEN_UNLIKELY',
    'S9xPackStatus', 'S9xUnpackStatus', 'gen_apu_idle',
    'CheckEmulation', 'CheckCarry', 'CheckZero', 'CheckNegative', 'CheckOverflow',
    'CheckDecimal', 'CheckIndex', 'CheckMemory', 'CheckIRQ', 'CheckFlag',
    'SetCarry', 'ClearCarry', 'SetZero', 'ClearZero', 'SetIRQ', 'ClearIRQ',
    'SetDecimal', 'ClearDecimal', 'SetIndex', 'ClearIndex', 'SetMemory', 'ClearMemory',
    'SetOverflow', 'ClearOverflow', 'SetNegative', 'ClearNegative', 'SetFlags', 'ClearFlags',
    'if', 'while', 'switch', 'for', 'int8_t', 'uint8_t', 'int16_t', 'uint16_t',
    'int32_t', 'uint32_t',
}
ALLOWED_CPU = {'WaitAddress', 'BranchSkip', 'WaitCounter', 'Flags', 'NextEvent',
               'WaitingForInterrupt', 'PCAtOpcodeStart'}
BUS = re.compile(r'\b(RD8|RD16|WR8|WR16)\s*\(')


def segments(body):
    """Split at ';', '{', '}' outside parentheses -> [(start, end)]."""
    segs, depth, start = [], 0, 0
    for i, c in enumerate(body):
        if c == '(':
            depth += 1
        elif c == ')':
            depth -= 1
        elif depth == 0 and c in ';{}':
            segs.append((start, i))
            start = i + 1
    segs.append((start, len(body)))
    return segs


def top_calls(expr):
    """Bus calls in EXPR that are not inside another bus call's arguments."""
    calls, i = [], 0
    while True:
        m = BUS.search(expr, i)
        if not m:
            return calls
        po = expr.index('(', m.start())
        pe = match_paren(expr, po)
        calls.append((m.start(), pe, m.group(1)))
        i = pe


def hoist(body, where):
    """Rewrite statements with two or more sequential bus calls into
    left-to-right temporaries (see module doc)."""
    n = 0
    while True:
        done = True
        for (s, e) in segments(body):
            seg = body[s:e]
            calls = top_calls(seg)
            if len(calls) < 2:
                continue
            # strip an 'if (...)' / 'else' prefix
            stmt_off = 0
            mm = re.match(r'\s*(else\s+)?if\s*\(', seg)
            if mm:
                pe = match_paren(seg, seg.index('(', mm.start(0) + len(mm.group(1) or '')))
                stmt_off = pe
            else:
                mm = re.match(r'\s*else\b', seg)
                if mm:
                    stmt_off = mm.end()
            stmt = seg[stmt_off:]
            am = re.match(r'(\s*)(OpAddress) = (.*)$', stmt, re.S)
            if not am:
                die('%s: two bus accesses in one statement: %s' % (where, norm(stmt)))
            expr = am.group(3)
            decls, out, last = [], '', 0
            for (cs, ce, kind) in top_calls(expr):
                n += 1
                t = 'h%d' % n
                decls.append('%s %s = %s;' % ('uint8_t' if kind == 'RD8' else 'uint16_t',
                                                t, expr[cs:ce]))
                out += expr[last:cs] + t
                last = ce
            out += expr[last:]
            rest = re.sub(r'\(OpenBus = h\d+\)', 'X', out)
            if re.search(r'\w\s*\(|\+\+|--|[^=!<>]=[^=]', rest.replace(' << ', ' ').replace(' >> ', ' ')):
                die('%s: cannot sequence: %s' % (where, norm(stmt)))
            if any(k.startswith('WR') for (_, _, k) in top_calls(expr)):
                die('%s: write in a multi-access statement' % where)
            new = '{ ' + ' '.join(decls) + ' OpAddress = ' + out.strip() + '; }'
            # replace the statement and its ';'
            body = body[:s + stmt_off] + ' ' + new + body[e + 1:]
            done = False
            break
        if done:
            return body


# Branch-probability hints (no semantic change): paths that are rare in the
# hot loop, so that gcc lays the common path out contiguously (S9xMainLoop is
# far larger than the +-128 KiB branch range: a far block costs a 5-insn
# long-branch sequence each way).
HINTS = [
    ('if(CPU.BranchSkip)', 'if (GEN_UNLIKELY(CPU.BranchSkip))'),
    ('if (CheckDecimal())', 'if (GEN_UNLIKELY(CheckDecimal()))'),
    # (operands swapped, both side-effect free: with the shutdown hack on, the
    # rare test is the address one; gcc would otherwise keep "shut" inline
    # and put the address test in the far block)
    ('if (shut && pc == CPU.WaitAddress)', 'if (GEN_UNLIKELY(pc == CPU.WaitAddress) && shut)'),
]


def translate(body, where):
    n = body.count(IDLE_LOOP)
    if body.count('CPUExecuting') != 2 * n or body.count('APU_EXECUTE1') != n:
        die('%s: SPC700 loop that is not the shutdown idle loop' % where)
    body = body.replace(IDLE_LOOP, IDLE_CALL)
    for rx, rep in SUBS:
        body = re.sub(rx, rep, body)
    body = norm(body)
    for old, new in HINTS:
        body = body.replace(old, new)
    body = hoist(body, where)
    # checks
    for m in re.finditer(r'\bCPU\.(\w+)', body):
        if m.group(1) not in ALLOWED_CPU:
            die('%s: CPU.%s not handled' % (where, m.group(1)))
    for m in re.finditer(r'(?<![\w.])([A-Za-z_]\w*)\s*\(', body):
        if m.group(1) not in ALLOWED_CALLS:
            die('%s: unknown call %s()' % (where, m.group(1)))
    for bad in ('ONE_CYCLE', 'TWO_CYCLES', 'SLOW_ONE_CYCLE', 'return', 'S9xGet'):
        if re.search(r'\b%s\b' % bad, body):
            die('%s: leftover %s' % (where, bad))
    if re.search(r'\bS9xSet(?!PCBase)', body):
        die('%s: leftover S9xSet*' % where)
    # OpAddress must be written before it is read (it is a local here; the
    # global keeps its last SA-1 value, which no 65816 handler can observe).
    m = re.search(r'\bOpAddress\b(\s*=(?!=))?', body)
    if m and not m.group(1):
        die('%s: OpAddress read before it is written' % where)
    return body


def pretty(body, indent):
    """One statement per line, braces indented."""
    out, depth, cur, pdepth = [], 0, '', 0
    for c in body:
        if c == '(':
            pdepth += 1
        elif c == ')':
            pdepth -= 1
        if pdepth == 0 and c == '{':
            if cur.strip():
                out.append('   ' * (indent + depth) + cur.strip())
            out.append('   ' * (indent + depth) + '{')
            depth += 1
            cur = ''
        elif pdepth == 0 and c == '}':
            if cur.strip():
                out.append('   ' * (indent + depth) + cur.strip())
            depth -= 1
            out.append('   ' * (indent + depth) + '}')
            cur = ''
        elif pdepth == 0 and c == ';':
            out.append('   ' * (indent + depth) + (cur + ';').strip())
            cur = ''
        else:
            cur += c
    if cur.strip():
        out.append('   ' * (indent + depth) + cur.strip())
    # glue "else" / "case x:" onto readable lines
    res = []
    for line in out:
        res.append(line)
    return '\n'.join(res)


# ---------------------------------------------------------------- emission
PREAMBLE = r'''#include "../copyright"

/* cpu_gen.c: GENERATED by cores/snes9x2005/gen/gen_65816.py from
 * cpuops.c, cpuaddr.h, cpumacro.h and cpuexec.h (sha1 %(sha)s).
 * Do not edit; regenerate.
 *
 * -DCPU_GEN: S9xMainLoop() below replaces cpuexec.c's (which 0004 renames
 * S9xMainLoop_Orig; it runs instead when the overclock option is on).
 * A computed-goto 65816 interpreter that is bit-exact with cpuops.c and
 * cpuexec.c's S9xMainLoop_{SA1,NoSA1}_{SFX,NoSFX}: same bus accesses in the
 * same order, same CPU.Cycles increments, same flags, same NMI/IRQ, HBlank,
 * WAI/STP/shutdown and APU lockstep behaviour (see gen_65816.py).  The SA-1
 * keeps Snes9x's own interpreter (sa1cpu.c).
 * -DCPU_GEN_STEP (test harness only): cpu_gen_step() runs exactly one
 * instruction (what one turn of the original loop does after its Flags
 * test) and returns.  Without either define this file is empty.
 */
#if (defined(CPU_GEN) || defined(CPU_GEN_STEP)) && !defined(CPU_GEN_ASM)
#include "snes9x.h"
#include "memmap.h"
#include "cpuops.h"
#include "ppu.h"
#include "cpuexec.h"
#include "gfx.h"
#include "apu.h"
#include "dma.h"
#include "fxemu.h"
#include "sa1.h"
#include "spc7110.h"
#ifdef SPC_CATCHUP
#include "spc_catchup.h"   /* 0007 */
#endif
#include <limits.h>
#include <stdint.h>

#if defined(SA1_OPCODES) || defined(USE_BLARGG_APU) || defined(MSB_FIRST)
#error "cpu_gen.c was generated for the main 65816, the Snes9x APU and a little-endian host"
#endif

/* GNU C by design: statement expressions, computed goto, label addresses.
 * ONE_CYCLE / TWO_CYCLES (snes9x.h) mix int and unsigned, as everywhere. */
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wpointer-arith"
#pragma GCC diagnostic ignored "-Wsign-compare"
/* Each handler keeps its own copy of DISPATCH() (no merging of the identical
 * tails back into one block). */
#pragma GCC optimize("no-tree-tail-merge", "no-crossjumping")

#define GEN_LIKELY(x)   __builtin_expect(!!(x), 1)
#define GEN_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define GEN_NOINLINE    __attribute__((noinline))

/* ---- Between two instructions.
 * cpuexec.c's loop does, after every opcode: the SA-1 (SA1 loops), the
 * HBlank test, the finishedFrame test (LAGFIX), then APU_EXECUTE() and the
 * CPU.Flags test before the next opcode.  All of it does nothing while
 *     CPU.Flags == 0, !(SA-1 loop && SA1.Executing), !finishedFrame,
 *     Cycles < CPU.NextEvent  and  !(IAPU.APUExecuting && APU.Cycles <= Cycles),
 * and only APU_EXECUTE() does something when only the last one fails.
 * gen_sync() turns the inputs into two bounds: gen_evdl (CPU.NextEvent, or
 * LONG_MIN when any of the first three fails) and the local "deadline"
 * (min(gen_evdl, APU.Cycles if the SPC700 runs)).  Every input changes only
 * outside the handlers (HBlank processing, the I/O handlers, DMA, the
 * SPC700, the SA-1) or in the few handler paths that FORCE(); gen_sync() is
 * re-run after each of them.  The bounds only gate the work: the work itself
 * is cpuexec.c's, in cpuexec.c's order. */
static long gen_dl, gen_evdl;
static bool gen_sa1;

#ifdef SPC_CATCHUP
/* -DSPC_CATCHUP (0007): instead of running the SPC700 at the deadline, every
 * lockstep target (the cycle at the start of each instruction) is recorded
 * in spc_catchup.c's ring (local rp, spilled to SPC_RP with the PC and the
 * cycles) and replayed at its sync points; the ring needs no bound on the
 * deadline (spc_catchup.h: at most one scanline of entries between two
 * syncs). */
_Static_assert(SPC_RING - SPC_RING_SLACK > 1364, "SPC_RING: one scanline (SNES_CYCLES_PER_SCANLINE) of entries");
#endif

static GEN_NOINLINE void gen_sync(void)
{
   long d = CPU.NextEvent;
   if (CPU.Flags || (gen_sa1 && SA1.Executing)
#ifdef LAGFIX
       || finishedFrame
#endif
      )
      d = LONG_MIN;
   gen_evdl = d;
#ifndef SPC_CATCHUP
   if (IAPU.APUExecuting && APU.Cycles < d)
      d = APU.Cycles;
#endif
   gen_dl = d;
}

/* getset.c's accessors for everything that is not a plain Map / WriteMap
 * pointer (I/O, SRAM, special chips, word accesses that cross a 4 KiB
 * block): the original function, then gen_sync() (the handler may have
 * raised an IRQ, moved CPU.NextEvent, run DMA and HBlank processing, started
 * the SA-1 or the SPC700, finished the frame). */
static GEN_NOINLINE uint8_t gen_rd8_slow(uint32_t a)
{
   uint8_t v = S9xGetByte(a);
   gen_sync();
   return v;
}
static GEN_NOINLINE uint16_t gen_rd16_slow(uint32_t a)
{
   uint16_t v = S9xGetWord(a);
   gen_sync();
   return v;
}
static GEN_NOINLINE void gen_wr8_slow(uint8_t v, uint32_t a)
{
   S9xSetByte(v, a);
   gen_sync();
}
static GEN_NOINLINE void gen_wr16_slow(uint16_t v, uint32_t a)
{
   S9xSetWord(v, a);
   gen_sync();
}

/* cpuexec.c's APU_EXECUTE() (spc700.h), out of line.  Returns the deadline
 * for after it: with ICPU.CPUExecuting true the SPC700 (spc700.c, apu.c,
 * apumem.h, soundux.c) changes only IAPU / APU / DSP state (APUShutdown may
 * clear IAPU.APUExecuting), never CPU, SA1 or finishedFrame, so gen_evdl
 * still holds and only the APU bound is recomputed. */
static GEN_NOINLINE long gen_apu_execute(void)
{
   long d = gen_evdl;
#ifdef SPC_CATCHUP
   /* (not reached: with SPC_CATCHUP gen_dl is gen_evdl) */
   spc_sync();
#else
   APU_EXECUTE();
   if (IAPU.APUExecuting && APU.Cycles < d)
      d = APU.Cycles;
#endif
   gen_dl = d;
   return d;
}

/* cpuops.c's shutdown idle loop (CPUShutdown, ForceShutdown, WAI), verbatim:
 * the SPC700 runs up to CPU.NextEvent with ICPU.CPUExecuting false
 * (spc700.c's APUShutdown then sets APU.Cycles = CPU.Cycles = NextEvent). */
static GEN_NOINLINE void gen_apu_idle(void)
{
#ifdef SPC_CATCHUP
   /* the handler tested IAPU.APUExecuting before the replay */
   spc_sync();
   if (!IAPU.APUExecuting)
      return;
#endif
   ICPU.CPUExecuting = false;
   do
   {
      APU_EXECUTE1();
   } while (APU.Cycles < CPU.NextEvent);
   ICPU.CPUExecuting = true;
}

/* Locals <-> CPU structure.  SPILL before anything outside this file may read
 * CPU.PC / CPU.Cycles; RELOAD after it returns (the
 * I/O handlers, DMA and the SPC700 shutdown hack may change PC and Cycles;
 * PCBase / MemSpeed / MemSpeedx2 change only in S9xSetPCBase (here, and in
 * S9xOpcode_IRQ / _NMI, between instructions) and ICPU.S9xOpcodes only in
 * S9xFixCycles (here) and the resets / state loads, outside S9xMainLoop). */
#ifdef SPC_CATCHUP
#define SPILL()  do { CPU.PC = pc; CPU.Cycles = cyc; SPC_RP_SET(rp); } while (0)
#define RELOAD() do { pc = CPU.PC; cyc = CPU.Cycles; rp = SPC_RP; } while (0)
#define GEN_REC() do { *rp++ = (int32_t) cyc; } while (0)
#else
#define SPILL()  do { CPU.PC = pc; CPU.Cycles = cyc; } while (0)
#define RELOAD() do { pc = CPU.PC; cyc = CPU.Cycles; } while (0)
#define GEN_REC() do {} while (0)
#endif
/* After gen_sync(). */
#define SYNCED() do { deadline = gen_dl; } while (0)
/* Something the between-instruction work depends on may have changed in a
 * handler: take the full path after this instruction. */
#define FORCE()  do { deadline = gen_evdl = LONG_MIN; } while (0)
/* The end of a handler: while nothing between two instructions is due, the
 * next opcode's fetch and dispatch (the "fetch:" path below), replicated in
 * every handler (one indirect jump per handler, no long branch back to a
 * shared tail); otherwise "next:", the full path. */
#ifdef CPU_GEN_STEP
#define DISPATCH() goto next
#else
#define DISPATCH() do { \
   if (GEN_LIKELY(cyc < deadline)) \
   { \
      GEN_TRACE_INSN(); \
      GEN_REC(); \
      CPU.PCAtOpcodeStart = pc; \
      cyc += ms; \
      goto *tbl[*pc++]; \
   } \
   goto next; } while (0)
#endif

#ifdef CPU_TRACE
#define GEN_TRACE_BUS(t, a, v) do { if (frogos_trace_on) { CPU.Cycles = cyc; frogos_trace_bus((t), (a), (v)); } } while (0)
#define GEN_TRACE_INSN() do { if (frogos_trace_on) { CPU.PC = pc; CPU.Cycles = cyc; frogos_trace_cpu_insn(); } } while (0)
#else
#define GEN_TRACE_BUS(t, a, v) do {} while (0)
#define GEN_TRACE_INSN() do {} while (0)
#endif

/* getset.c's S9xGetByte / S9xGetWord / S9xSetByte / S9xSetWord: the branch
 * for a real Map / WriteMap pointer inline (CPU.InDMA is false here, and the
 * speed is added for every non-MAP_CPU block anyway), everything else
 * through the original (traced, under CPU_TRACE, by getset.c itself). */
#define RD8(A) ({ \
   uint32_t rb_a = (uint32_t) (A); \
   int32_t rb_k = (rb_a >> MEMMAP_SHIFT) & MEMMAP_MASK; \
   uint8_t* rb_p = Memory.Map[rb_k]; \
   uint8_t rb_v; \
   if (GEN_LIKELY(rb_p >= (uint8_t*) MAP_LAST)) \
   { \
      cyc += Memory.MemorySpeed[rb_k]; \
      if (Memory.BlockIsRAM[rb_k]) \
         CPU.WaitAddress = CPU.PCAtOpcodeStart; \
      rb_v = rb_p[rb_a & 0xffff]; \
      GEN_TRACE_BUS(FROGOS_TR_RD8, rb_a, rb_v); \
   } \
   else \
   { \
      SPILL(); \
      rb_v = gen_rd8_slow(rb_a); \
      RELOAD(); \
      SYNCED(); \
   } \
   rb_v; })

#define RD16(A) ({ \
   uint32_t rw_a = (uint32_t) (A); \
   int32_t rw_k = (rw_a >> MEMMAP_SHIFT) & MEMMAP_MASK; \
   uint8_t* rw_p = Memory.Map[rw_k]; \
   uint16_t rw_v; \
   if (GEN_LIKELY((rw_a & 0x0fff) != 0x0fff && rw_p >= (uint8_t*) MAP_LAST)) \
   { \
      cyc += (Memory.MemorySpeed[rw_k] << 1); \
      if (Memory.BlockIsRAM[rw_k]) \
         CPU.WaitAddress = CPU.PCAtOpcodeStart; \
      rw_v = *(rw_p + (rw_a & 0xffff)) | (*(rw_p + (rw_a & 0xffff) + 1) << 8); \
      GEN_TRACE_BUS(FROGOS_TR_RD16, rw_a, rw_v); \
   } \
   else \
   { \
      SPILL(); \
      rw_v = gen_rd16_slow(rw_a); \
      RELOAD(); \
      SYNCED(); \
   } \
   rw_v; })

/* (wbchk: SA1.WaitByteAddress1 or 2 is set; memmap.c sets them at ROM load
 * only.  A Map / WriteMap pointer plus offset is never NULL.) */
#define GEN_SA1_WAITBYTE(P) do { \
   if (GEN_UNLIKELY(wbchk) && ((P) == SA1.WaitByteAddress1 || (P) == SA1.WaitByteAddress2)) \
   { \
      SA1.Executing = SA1.S9xOpcodes != NULL; \
      SA1.WaitCounter = 0; \
      FORCE(); \
   } } while (0)

#define WR8(V, A) do { \
   uint8_t wb_v = (uint8_t) (V); \
   uint32_t wb_a = (uint32_t) (A); \
   int32_t wb_k = (wb_a >> MEMMAP_SHIFT) & MEMMAP_MASK; \
   uint8_t* wb_p = Memory.WriteMap[wb_k]; \
   if (GEN_LIKELY(wb_p >= (uint8_t*) MAP_LAST)) \
   { \
      GEN_TRACE_BUS(FROGOS_TR_WR8, wb_a, wb_v); \
      CPU.WaitAddress = NULL; \
      cyc += Memory.MemorySpeed[wb_k]; \
      wb_p += wb_a & 0xffff; \
      GEN_SA1_WAITBYTE(wb_p); \
      *wb_p = wb_v; \
   } \
   else \
   { \
      SPILL(); \
      gen_wr8_slow(wb_v, wb_a); \
      RELOAD(); \
      SYNCED(); \
   } } while (0)

#define WR16(V, A) do { \
   uint16_t ww_v = (uint16_t) (V); \
   uint32_t ww_a = (uint32_t) (A); \
   int32_t ww_k = (ww_a >> MEMMAP_SHIFT) & MEMMAP_MASK; \
   uint8_t* ww_p = Memory.WriteMap[ww_k]; \
   if (GEN_LIKELY((ww_a & 0x0fff) != 0x0fff && ww_p >= (uint8_t*) MAP_LAST)) \
   { \
      GEN_TRACE_BUS(FROGOS_TR_WR16, ww_a, ww_v); \
      CPU.WaitAddress = NULL; \
      cyc += Memory.MemorySpeed[ww_k] << 1; \
      ww_p += ww_a & 0xffff; \
      GEN_SA1_WAITBYTE(ww_p); \
      *ww_p = (uint8_t) ww_v; \
      *(ww_p + 1) = ww_v >> 8; \
   } \
   else \
   { \
      SPILL(); \
      gen_wr16_slow(ww_v, ww_a); \
      RELOAD(); \
      SYNCED(); \
   } } while (0)

/* getset.c's S9xSetPCBase; the CPU fields are kept current (other code reads
 * them), the locals mirror them. */
#define SETPCBASE(A) do { \
   uint32_t sp_a = (uint32_t) (A); \
   int32_t sp_k = (sp_a >> MEMMAP_SHIFT) & MEMMAP_MASK; \
   uint8_t* sp_p = Memory.Map[sp_k]; \
   if (GEN_LIKELY(sp_p >= (uint8_t*) MAP_LAST)) \
   { \
      CPU.MemSpeed = ms = Memory.MemorySpeed[sp_k]; \
      CPU.MemSpeedx2 = ms2 = ms << 1; \
      CPU.PCBase = pcb = sp_p; \
      pc = pcb + (sp_a & 0xffff); \
   } \
   else \
   { \
      S9xSetPCBase(sp_a); \
      pc = CPU.PC; \
      pcb = CPU.PCBase; \
      ms = CPU.MemSpeed; \
      ms2 = CPU.MemSpeedx2; \
   } } while (0)

/* Dispatch tables: label addresses, built from the offset tables (which need
 * no relocation) on the first call. */
enum { GEN_E1, GEN_M1X1, GEN_M1X0, GEN_M0X1, GEN_M0X0, GEN_EXT, GEN_NTAB };
static void* gen_jt[GEN_NTAB][256];
static bool gen_jt_ready;

/* cpuexec.h's S9xFixCycles, also switching the local dispatch table. */
#define FIXCYCLES() do { \
   if (CheckEmulation()) \
   { \
      ICPU.S9xOpcodes = S9xOpcodesE1; \
      tbl = gen_jt[GEN_E1]; \
   } \
   else if (CheckMemory()) \
   { \
      if (CheckIndex()) \
      { \
         ICPU.S9xOpcodes = S9xOpcodesM1X1; \
         tbl = gen_jt[GEN_M1X1]; \
      } \
      else \
      { \
         ICPU.S9xOpcodes = S9xOpcodesM1X0; \
         tbl = gen_jt[GEN_M1X0]; \
      } \
   } \
   else \
   { \
      if (CheckIndex()) \
      { \
         ICPU.S9xOpcodes = S9xOpcodesM0X1; \
         tbl = gen_jt[GEN_M0X1]; \
      } \
      else \
      { \
         ICPU.S9xOpcodes = S9xOpcodesM0X0; \
         tbl = gen_jt[GEN_M0X0]; \
      } \
   } } while (0)

/* The local dispatch table for ICPU.S9xOpcodes (GEN_EXT: any other table,
 * run through its function pointers). */
#define SYNC_TBL() do { \
   SOpcodes* st_o = ICPU.S9xOpcodes; \
   tbl = gen_jt[st_o == S9xOpcodesM1X1 ? GEN_M1X1 : st_o == S9xOpcodesE1 ? GEN_E1 : \
         st_o == S9xOpcodesM1X0 ? GEN_M1X0 : st_o == S9xOpcodesM0X0 ? GEN_M0X0 : \
         st_o == S9xOpcodesM0X1 ? GEN_M0X1 : GEN_EXT]; \
   } while (0)

#define RELOAD_ALL() do { \
   RELOAD(); \
   pcb = CPU.PCBase; \
   ms = CPU.MemSpeed; \
   ms2 = CPU.MemSpeedx2; \
   SYNC_TBL(); \
   } while (0)

#ifdef CPU_GEN_STEP
void cpu_gen_step(void)
#else
void S9xMainLoop_Orig(void);   /* cpuexec.c's S9xMainLoop, renamed by 0004 */

void S9xMainLoop(void)
#endif
{
%(tables)s
   void* const* tbl;
   uint8_t* pc;
   uint8_t* pcb;
   long cyc, ms, ms2, deadline;
   int32_t OpAddress;
#ifdef SPC_CATCHUP
   int32_t* rp;
#endif
#ifdef CPU_GEN_STEP
   const unsigned oc1 = ONE_CYCLE;
   const unsigned oc2 = TWO_CYCLES;
#else
   /* The handlers below are specialised for the unclocked ONE_CYCLE and
    * TWO_CYCLES (snes9x.h; libretro.c's check_variables() changes them, only
    * between frames): anything else runs cpuexec.c's own loops. */
   if (ONE_CYCLE != 6u || TWO_CYCLES != 12u)
   {
      S9xMainLoop_Orig();
      return;
   }
   const unsigned oc1 = 6u;
   const unsigned oc2 = 12u;
#endif
   /* memmap.c sets these at ROM load only. */
   const bool shut = Settings.Shutdown;
   const bool wbchk = SA1.WaitByteAddress1 != NULL || SA1.WaitByteAddress2 != NULL;

   if (GEN_UNLIKELY(!gen_jt_ready))
   {
      int i;
      for (i = 0; i < 256; i++)
      {
         gen_jt[GEN_E1][i] = &&H_base + T_E1[i];
         gen_jt[GEN_M1X1][i] = &&H_base + T_M1X1[i];
         gen_jt[GEN_M1X0][i] = &&H_base + T_M1X0[i];
         gen_jt[GEN_M0X1][i] = &&H_base + T_M0X1[i];
         gen_jt[GEN_M0X0][i] = &&H_base + T_M0X0[i];
         gen_jt[GEN_EXT][i] = &&H_EXT;
      }
      gen_jt_ready = true;
   }
#ifdef CPU_GEN_STEP
   gen_sa1 = false;
   RELOAD_ALL();
   deadline = gen_evdl = LONG_MAX;
   CPU.PCAtOpcodeStart = pc;
   cyc += ms;
   goto *tbl[*pc++];
next:
   SPILL();
   (void) deadline;
   return;
#else
   gen_sa1 = Settings.SA1;
   const bool gen_sfx = Settings.SuperFX;

#ifdef SPC_CATCHUP
   SPC_ENTER();
#endif
   RELOAD_ALL();
   /* cpuexec.c: S9xMainLoop_{SA1,NoSA1}_{SFX,NoSFX}, -DLAGFIX structure. */
top:
#ifdef SPC_CATCHUP
   SPC_TOP();
#else
   gen_apu_execute();   /* APU_EXECUTE(); the bounds are recomputed below */
#endif
   if (CPU.Flags)
   {
      if (CPU.Flags & NMI_FLAG)
      {
         if (--CPU.NMICycleCount == 0)
         {
            CPU.Flags &= ~NMI_FLAG;
            if (CPU.WaitingForInterrupt)
            {
               CPU.WaitingForInterrupt = false;
               CPU.PC++;
            }
            S9xOpcode_NMI();
         }
      }

      if (CPU.Flags & IRQ_PENDING_FLAG)
      {
         if (CPU.IRQCycleCount == 0)
         {
            if (CPU.WaitingForInterrupt)
            {
               CPU.WaitingForInterrupt = false;
               CPU.PC++;
            }
            if (CPU.IRQActive && !Settings.DisableIRQ)
            {
               if (!CheckFlag(IRQ))
                  S9xOpcode_IRQ();
            }
            else
               CPU.Flags &= ~IRQ_PENDING_FLAG;
         }
         else if (--CPU.IRQCycleCount == 0 && CheckFlag(IRQ))
            CPU.IRQCycleCount = 1;
      }
      if (CPU.Flags & SCAN_KEYS_FLAG)
         goto loop_break;
   }
   /* (S9xOpcode_NMI / _IRQ may have moved PC, PCBase and the speeds; they
    * never change ICPU.S9xOpcodes.) */
   RELOAD();
   pcb = CPU.PCBase;
   ms = CPU.MemSpeed;
   ms2 = CPU.MemSpeedx2;
   gen_sync();
   SYNCED();
fetch:
   GEN_TRACE_INSN();
   CPU.PCAtOpcodeStart = pc;
   cyc += ms;
   goto *tbl[*pc++];

next:
   if (GEN_LIKELY(cyc < deadline))
   {
      GEN_REC();
      goto fetch;
   }
   if (cyc < gen_evdl)
   {
      /* Only the SPC700 is due: of the between-instruction work, only
       * APU_EXECUTE() does anything (SPC_CATCHUP: the ring is nearly full). */
#ifdef SPC_CATCHUP
      SPILL();
      deadline = gen_apu_execute();
      RELOAD();
      GEN_REC();
#else
      CPU.Cycles = cyc;
      deadline = gen_apu_execute();
#endif
      goto fetch;
   }
   SPILL();
   if (gen_sa1 && SA1.Executing)
      S9xSA1MainLoop();
   if (CPU.Cycles >= CPU.NextEvent)
   {
      if (gen_sfx)
         S9xDoHBlankProcessing_SFX();
      else
         S9xDoHBlankProcessing_NoSFX();
   }
#ifdef LAGFIX
   if (finishedFrame)
      goto loop_break;
#endif
   goto top;

loop_break:
#ifdef SPC_CATCHUP
   spc_sync();
#endif
   ICPU.Registers.PC = CPU.PC - CPU.PCBase;
   IAPU.Registers.PC = IAPU.PC - IAPU.RAM;
#ifdef LAGFIX
   if (!finishedFrame)
   {
      S9xPackStatus();
      S9xAPUPackStatus();
      CPU.Flags &= ~SCAN_KEYS_FLAG;
      goto top;
   }
   finishedFrame = false;
#ifdef SPC_CATCHUP
   SPC_LEAVE();
#endif
   return;
#else
   S9xPackStatus();
   S9xAPUPackStatus();
   CPU.Flags &= ~SCAN_KEYS_FLAG;
#ifdef SPC_CATCHUP
   SPC_LEAVE();
#endif
   return;
#endif
#endif

   /* Opcode handlers.  H_base is the origin of the table offsets. */
H_base:
H_EXT:
   /* ICPU.S9xOpcodes is none of the five tables: call through it. */
   SPILL();
   (*ICPU.S9xOpcodes[pc[-1]].S9xOpcode)();
   RELOAD_ALL();
   FORCE();
   goto next;
'''

POSTAMBLE = r'''}
#else
typedef int cpu_gen_unused_t;   /* ISO C: a translation unit is not empty */
#endif
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    here = os.path.dirname(os.path.abspath(__file__))
    ap.add_argument('--src', default=None, help='directory with cpuops.c cpuaddr.h cpumacro.h cpuexec.h')
    ap.add_argument('--out', default='cpu_gen.c')
    ap.add_argument('--mut', default='', help='comma-separated mutation numbers')
    ap.add_argument('--list-muts', action='store_true')
    ap.add_argument('--force', action='store_true', help='accept inputs other than the pinned ones')
    ap.add_argument('--asm-out', default=None, help='also write the MIPS32r1 core (cpu_gen_asm.c)')
    ap.add_argument('--asm-mut', default='', help='comma-separated asm back-end mutations (asm65816.py)')
    ap.add_argument('--order', default=None, help='asm handler order: file of handler names, hottest first')
    ap.add_argument('--two-level', action='store_true', help='asm: shared addressing and operation routines (asm65816.TWO_LEVEL)')
    ap.add_argument('--place', default=None, help='asm, two-level: text order of the routines and the tables, with gaps (gen/place65816.txt)')
    ap.add_argument('--two-report', default=None, help='asm: write the two-level routine map (routine, instructions, opcode functions) to this file')
    a = ap.parse_args()
    if a.list_muts:
        for k, (h, o, n, d) in sorted(MUTATIONS.items()):
            print('%d %s: %s' % (k, h, d))
        return
    if not a.src:
        die('--src DIR is required')
    raw, shas = {}, []
    inputs = ['cpuops.c', 'cpuaddr.h', 'cpumacro.h', 'cpuexec.h'] + (['65c816.h'] if a.asm_out else [])
    for f in inputs:
        data = open(os.path.join(a.src, f), 'rb').read()
        sha = hashlib.sha1(data).hexdigest()
        if sha != PINNED[f] and not a.force:
            die('%s: sha1 %s is not the pinned %s (use --force and review)' % (f, sha, PINNED[f]))
        shas.append(sha[:12])
        raw[f] = data.decode()

    pp = {f: preprocess(raw[f], DEFS) for f in raw}
    ops = strip_comments(pp['cpuops.c'])
    addr = strip_comments(pp['cpuaddr.h'])
    mac = strip_comments(pp['cpumacro.h'])
    exh = strip_comments(pp['cpuexec.h'])

    # S9xFixCycles must be what FIXCYCLES re-expresses.
    fx = parse_functions(exh)
    want = ('if (CheckEmulation()) ICPU.S9xOpcodes = S9xOpcodesE1; else if (CheckMemory()) '
            '{ if (CheckIndex()) ICPU.S9xOpcodes = S9xOpcodesM1X1; else ICPU.S9xOpcodes = '
            'S9xOpcodesM1X0; } else { if (CheckIndex()) ICPU.S9xOpcodes = S9xOpcodesM0X1; '
            'else ICPU.S9xOpcodes = S9xOpcodesM0X0; }')
    if fx.get('S9xFixCycles', (None, None))[1] != want:
        die('cpuexec.h: S9xFixCycles is not the expected one')

    macros = parse_macros(ops)
    for k in list(macros):
        if k not in ('BranchCheck', 'PushB', 'PushBE', 'PushW', 'PushWE',
                     'PullB', 'PullBE', 'PullW', 'PullWE'):
            die('unexpected macro in cpuops.c: ' + k)
    ops_nomac = remove_directives(ops)   # function bodies only
    helpers = {}
    helpers.update(parse_functions(addr))
    helpers.update(parse_functions(mac))
    opfuncs = parse_functions(ops_nomac)
    tabs = parse_tables(ops)
    for f in ('CPUShutdown', 'ForceShutdown'):
        helpers[f] = opfuncs.pop(f)
    # opcode functions used by the tables
    used = []
    for t in TABLES:
        for f in tabs[t]:
            if f not in used:
                used.append(f)
    for f in used:
        if f not in opfuncs:
            die('table entry %s has no function' % f)
        if opfuncs[f][0]:
            die('%s takes parameters' % f)

    ex = Expander(macros, helpers)
    bodies = {}
    for f in used:
        b = ex.expand(opfuncs[f][1])
        bodies[f] = translate(b, f)

    muts = [int(x) for x in a.mut.split(',') if x.strip()]
    for k in muts:
        h, old, new, d = MUTATIONS[k]
        if bodies[h].count(old) != 1:
            die('mutation %d: pattern found %d times in %s' % (k, bodies[h].count(old), h))
        bodies[h] = bodies[h].replace(old, new)

    tables = []
    for t in TABLES:
        ents = ', '.join('&&H_%s - &&H_base' % f for f in tabs[t])
        tables.append('   static const int32_t T_%s[256] = { %s };' % (t, ents))
    # wrap long table lines
    tl = []
    for line in tables:
        head, rest = line.split('{ ', 1)
        items = rest[:-3].split(', ')
        tl.append(head + '{')
        for i in range(0, len(items), 4):
            tl.append('      ' + ', '.join(items[i:i + 4]) + ',')
        tl.append('   };')
    out = [PREAMBLE % {'sha': ' '.join(shas), 'tables': '\n'.join(tl)}]
    if muts:
        out[0] = out[0].replace('/* cpu_gen.c: GENERATED', '/* MUTATED (%s) */\n/* cpu_gen.c: GENERATED' %
                                ', '.join(str(k) for k in muts), 1)
    for f in used:
        out.append('H_%s:\n   {\n%s\n   }\n   DISPATCH();\n' % (f, pretty(bodies[f], 2)))
    out.append(POSTAMBLE)
    text = '\n'.join(out)
    tmp = a.out + '.tmp'
    with open(tmp, 'w') as fh:
        fh.write(text)
    os.replace(tmp, a.out)
    sys.stderr.write('gen_65816.py: %s: %d handlers, %d table entries%s\n' %
                     (a.out, len(used), 256 * len(TABLES),
                      (', mutations ' + a.mut) if muts else ''))
    if a.asm_out:
        sys.path.insert(0, here)
        sys.dont_write_bytecode = True      # no __pycache__ in the source tree
        import asm65816
        asm65816.TWO_LEVEL = bool(a.two_level)
        amut = [x for x in a.asm_mut.split(',') if x.strip()]
        for m in amut:
            if m not in asm65816.ASM_MUTATIONS and not (a.two_level and m in asm65816.TWO_MUTATIONS):
                die('unknown asm mutation ' + m)
        h65 = strip_comments(preprocess(raw['65c816.h'], DEFS))
        m65 = parse_macros(h65)
        consts = {}
        for m in re.finditer(r'^\s*#\s*define\s+(\w+)\s+(\d+)\s*$', h65, re.M):
            consts[m.group(1)] = int(m.group(2))
        for k in ('Carry', 'Zero', 'IRQ', 'Decimal', 'IndexFlag', 'MemoryFlag', 'Overflow', 'Negative',
                  'Emulation'):
            if k not in consts:
                die('65c816.h: no %s' % k)
        status = {k: v for k, v in fx.items() if k in ('S9xPackStatus', 'S9xUnpackStatus')}
        if len(status) != 2:
            die('cpuexec.h: S9xPackStatus / S9xUnpackStatus not found')
        order = None
        if a.order:
            order = [x.split()[0] for x in open(a.order) if x.strip() and not x.startswith('#')]
            rest = [f for f in used if f not in order]
            order = [f for f in order if f in used] + rest
        place = None
        if a.place:
            place = [(x.split()[0], int(x.split()[1])) for x in open(a.place) if x.strip() and not x.startswith('#')]
        try:
            lines, stats = asm65816.build(bodies, tabs, used, m65, status, TABLES, consts, amut, order, place)
        except asm65816.GenError as e:
            die('asm: %s' % e)
        text = asm65816.c_file(lines, stats, ' '.join(shas))
        if muts or amut:
            text = text.replace('/* cpu_gen_asm.c: GENERATED', '/* MUTATED (%s) */\n/* cpu_gen_asm.c: GENERATED' %
                                ', '.join([str(k) for k in muts] + amut), 1)
        tmp = a.asm_out + '.tmp'
        with open(tmp, 'w') as fh:
            fh.write(text)
        os.replace(tmp, a.asm_out)
        sys.stderr.write('gen_65816.py: %s: %d handlers, %d hot + %d cold instructions%s\n' %
                         (a.asm_out, stats['handlers'], stats['hot'], stats['cold'],
                          (', asm mutations ' + a.asm_mut) if amut else ''))
        if a.two_level:
            sys.stderr.write('gen_65816.py: two-level: %d opcode functions through %d addressing + %d operation routines%s\n' % (
                stats['two'], stats['two_a'], stats['two_b'],
                ('; left one-level (registers): ' + ' '.join(stats['two_failed'])) if stats.get('two_failed') else ''))
            if a.two_report:
                with open(a.two_report, 'w') as fh:
                    for r, us in sorted(stats['two_users'].items(), key=lambda x: (x[0][0], int(x[0][1:]))):
                        fh.write('%s %d %s\n' % (r, stats['two_sizes'][r], ' '.join(us)))
        if stats.get('xpool_names'):
            sys.stderr.write('gen_65816.py: %d handlers with $v1/$a0/$v0 in the pool: %s\n' %
                             (len(stats['xpool_names']), ' '.join(stats['xpool_names'])))
        if stats.get('inline_names'):
            sys.stderr.write('gen_65816.py: %d handlers with the inline memory paths (register pressure): %s\n' %
                             (len(stats['inline_names']), ' '.join(stats['inline_names'])))


if __name__ == '__main__':
    main()
