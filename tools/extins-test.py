#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/extins-test.py [--mutants] [--random=N] [--seed=N]: does tools/extins.py find the places where the console's processor
can go wrong, and only them?

  - a list of small pieces of code, in some of which it can, and one finished program with tables and pointers;
  - N random functions (1000 if not given).  explore() below goes every way through each of them and does what the rule at the
    top of extins.py says; extins.py must name every place that it finds.  It may name more: it does not know what a caller
    has just done;
  - with --mutants, extins.py with a planted mistake, one after the other: the list has to notice each.

Needs the compiler of tools/fetch.sh ($TCB, else the one in build/in).  tools/audit-test.sh calls this.
"""
import os
import random
import subprocess
import sys
import tempfile
import types

HERE = os.path.dirname(os.path.abspath(__file__))
GCC = os.environ.get("TCB", HERE + "/../build/in/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-") + "gcc"
W = "or $8, $6, $7; "           # writes $8
E = "ext $2, $3, 0, 9; "        # can give its result for $8
R = "addu $3, $8, $0; "         # reads $8
WS, ES, RS = "or $16, $6, $7; ", "ext $2, $4, 0, 17; ", "addu $3, $16, $0; "        # the same for $16, which a function finds at rest
NOP5 = "nop; " * 5

# (name, the register that can be wrong or 0, code)
CASES = [
    ("written 1 before", 8, W + E + R),
    ("written 2 before", 8, W + "nop; " + E + R),
    ("written 3 before", 0, W + "nop; nop; " + E + R),
    ("ins", 8, W + "ins $2, $3, 1, 8; " + R),
    ("ins, a field that ends elsewhere", 0, W + "ins $2, $3, 0, 8; " + R),
    ("an odd target", 9, "or $9, $6, $7; ext $3, $4, 0, 9; addu $4, $9, $0"),
    ("an odd target, the even register", 0, W + "ext $3, $4, 0, 9; addu $4, $8, $0"),
    ("one bit, an odd target", 1, "or $1, $6, $7; ext $21, $1, 30, 1; ext $22, $1, 29, 1"),
    ("one bit, an even target", 0, "or $1, $6, $7; ext $22, $1, 29, 1; ext $21, $1, 30, 1; nop"),
    ("an odd length", 8, W + "ext $2, $3, 0, 10; " + R),
    ("another register", 0, W + "ext $2, $3, 0, 11; " + R),
    ("read later", 0, W + E + "nop; " + R),
    ("both read", 0, W + E + "addu $3, $8, $2"),
    ("loaded", 8, "lw $8, 0($3); " + E + R),
    ("loaded 50 before", 8, "lw $8, 0($3); " + NOP5 * 10 + E + R),
    ("loaded and used", 0, "lw $8, 0($3); addu $9, $8, $0; nop; " + E + R),
    ("loaded, movn puts something into it", 8, "lw $8, 0($3); movn $8, $9, $10; nop; nop; " + E + R),
    ("multiplied", 8, "mul $8, $6, $7; " + E + R),
    ("read by sll", 8, W + E + "sll $3, $8, 1"),
    ("read by addiu", 8, W + E + "addiu $3, $8, 1"),
    ("read by mul", 8, W + E + "mul $3, $4, $8"),
    ("read by multu", 8, W + E + "multu $4, $8"),
    ("read by clz", 8, W + E + "clz $2, $8"),
    ("read by movn", 8, W + E + "movn $2, $8, $7"),
    ("kept by movn", 8, W + E + "movn $8, $6, $7"),
    ("mixed in by lwr", 8, "lwl $8, 3($5); " + E + "lwr $8, 0($5)"),
    ("loaded, then written", 0, "lw $8, 0($3); or $8, $9, $10; nop; nop; " + E + R),
    ("read by mtc0", 8, W + E + "mtc0 $8, $12"),
    ("read by mfc0, no", 0, W + E + "mfc0 $8, $12"),
    ("rdhwr reads nothing", 0, W + E + "rdhwr $8, $29"),
    ("read by bne", 8, W + E + "bne $8, $0, 1f; nop; 1: nop"),
    ("read by blez", 8, W + E + "blez $8, 1f; nop; 1: nop"),
    ("read by jr", 8, W + E + "jr $8"),
    ("read by ext", 8, W + E + "ext $4, $8, 3, 1"),
    ("read by ins", 8, W + E + "ins $4, $8, 0, 1"),
    ("stored", 8, W + E + "sw $8, 0($4)"),
    ("an address, load", 0, W + E + "lw $4, 0($8)"),
    ("an address, store", 0, W + E + "sw $4, 0($8)"),
    ("inserted into", 0, W + E + "ins $8, $4, 0, 1"),
    ("lui reads nothing", 0, W + E + "lui $4, 8"),
    ("at the target of a jump", 8, W + "b 1f; " + E + "nop; 1: " + R),
    ("not at the target of a jump", 0, W + "b 1f; " + E + R + "nop; 1: nop"),
    ("behind a jump not taken", 8, W + "beq $4, $5, 1f; " + E + R + "1: nop"),
    ("at the target of a jump that may be taken", 8, W + "beq $4, $5, 1f; " + E + "nop; 1: " + R),
    ("before a trap, which is no jump", 0, W + "teqi $4, 5; " + E + "nop; " + R),
    ("in the slot of jr", 8, W + "jr $31; " + E),
    ("in the slot of jr, written long ago", 0, W + NOP5 + "jr $31; " + E),
    ("written in the slot of a jump there", 8, "b 1f; " + W + "nop; 1: " + E + R),
    ("loaded before a jump there", 8, "lw $8, 0($3); " + NOP5 + "b 1f; nop; nop; 1: " + E + R),
    ("two ways there, the short one", 8, "beq $4, $5, 1f; " + W + "nop; nop; nop; 1: " + E + R),
    ("two ways there, one used it", 8, "lw $8, 0($3); " + NOP5 + "beq $4, $5, 1f; nop; addu $9, $8, $0; nop; 1: " + E + R),
    ("two ways there, both used it", 0, "lw $8, 0($3); addu $9, $8, $0; beq $4, $5, 1f; nop; nop; 1: " + E + R),
    ("written at the end of a loop", 8, "nop; 1: " + E + R + "bne $4, $0, 1b; " + W),
    ("loaded at the end of a loop", 8, "nop; 1: " + E + R + NOP5 + "lw $8, 0($4); bne $4, $0, 1b; nop"),
    ("loaded at the end of a loop, $16", 16, "nop; 1: " + ES + RS + NOP5 + "lw $16, 0($4); bne $4, $0, 1b; nop"),
    ("a slot that did not run", 8, "lw $8, 0($3); nop; nop; beql $4, $5, 1f; addu $9, $8, $0; " + E + R + "1: nop"),
    ("behind a call", 16, "bal 1f; nop; ext $2, $4, 0, 17; addu $3, $16, $0; 1: jr $31; nop"),
    ("behind a call, used", 0, "bal 1f; nop; addu $9, $16, $0; nop; nop; ext $2, $4, 0, 17; addu $3, $16, $0; 1: jr $31; nop"),
    ("an argument", 4, "ext $2, $6, 0, 5; addu $3, $4, $0"),
    ("one that a function finds in any state", 8, E + R),
    ("behind a system call", 16, "addu $9, $16, $0; syscall; nop; nop; nop; ext $2, $4, 0, 17; addu $3, $16, $0"),
    ("behind a system call, used at once", 0, "syscall; addu $9, $16, $0; " + ES + RS),
    ("behind a system call, used", 0, "syscall; addu $9, $16, $0; nop; nop; ext $2, $4, 0, 17; addu $3, $16, $0"),
    ("the stack pointer, set in the slot of a jump here", 29, "ext $3, $4, 0, 29; addiu $29, $29, -32"),
    ("the pointer to the table of addresses", 28, "ext $2, $4, 0, 29; addu $3, $28, $0"),
    ("a register that belongs to the caller", 0, "ext $2, $4, 0, 17; addu $3, $16, $0"),
    ("the return address", 31, "ins $5, $5, 16, 16; jr $31; sw $5, 0($4)"),
    ("behind a call that may be left out", 16, "bgezal $4, 1f; nop; " + ES + RS + "nop; 1: jr $31; nop"),
    ("behind a call that puts $31 elsewhere", 16, "jalr $5, $25; nop; " + ES + RS),
    ("in a slot that is the target of a jump", 16,
     "beq $4, $0, 2f; nop; b 3f; 1: " + ES + RS + "jr $31; move $2, $3; 2: b 1b; " + WS + "3: jr $31; nop"),
    ("behind a slot that is the target of a jump", 16, "beq $4, $0, 2f; nop; b 3f; 1: " + WS + ES + RS + "2: b 1b; nop; 3: jr $31; nop"),
]

# a finished program: nobody is seen to come to t1, p1 and g1 from the places before t0, p0 and g0
PROGRAM = """
    .set noreorder; .set noat; .set mips32r2
    .globl __start; .globl f
    .text
__start: lw $25, %got(f)($28); jr $25; nop
f:  jr $5; lw $8, 0($4)
    addu $9, $8, $0; nop; nop
t1: ext $2, $3, 0, 9; addu $3, $8, $0; jr $5; nop
    addu $9, $8, $0; nop; nop
g1: ext $2, $3, 0, 9; addu $3, $8, $0; jr $5; nop
    addu $9, $8, $0; nop; nop
n1: ext $2, $3, 0, 9; addu $3, $8, $0; jr $31; nop
    b 1f
p1: ext $2, $3, 0, 9
    addu $3, $8, $0
1:  jr $31; nop
    .section .rodata
    .word t1
    .gpword g1
    .data
    .word p1
"""
PROGRAM_PLACES = ["g1", "p1", "t1"]

# (what, the text in extins.py, the text in its place)
MUTANTS = [
    ("no jumps backwards", "for t in self.targets(p) or ():", "for t in ():"),
    ("the farthest first", "todo.popleft()", "todo.pop()"),
    ("the end of one way ends the search", '                return "from outside"\n', '                return "from outside"\n'
     '            if not before:\n                return ""\n'),
    ("a call leaves nothing", "if call:", "if False:"),
    ("only jal and bal are calls", "if j and writes(w):", "if j and not j[1] and writes(w) == 31:"),
    ("functions find $28 and $29 at rest", "(*range(16, 24), 30)", "(*range(16, 24), 28, 29, 30)"),
    ("no arguments", "if x not in CALLER and", "if x not in CALLER and x > 7 and"),
    ("no return address", "if x not in CALLER and", "if x not in CALLER and x != 31 and"),
    ("functions find the others at rest", "if x not in CALLER and", "if x not in CALLER and (x < 8 or x == 31) and"),
    ("a system call leaves nothing", "if w & 0xfc00003f == 12 and not waited:", "if False:"),
    ("a used register waits behind a system call", "if w & 0xfc00003f == 12 and not waited:", "if w & 0xfc00003f == 12:"),
    ("movn ends a load", "(load or far <= 2 or x not in keeps(w))", "True"),
    ("no write ends a load", "(load or far <= 2 or x not in keeps(w))", "(load or far <= 2)"),
    ("no mtc0", " or op == 16 and rs == 4 else set()", " else set()"),
    ("no way out of a slot but the jump", "if j and (slot in self.back or slot in self.entry) and slot not in r:", "if False:"),
    ("no way behind a slot but the jump", "also = j[1] or p in self.back or p in self.entry", "also = j[1]"),
    ("loads only 8 back", "FAR = 128", "FAR = 8"),
    ("a load is like the others", "if not waited if load else far <= 2:", "if far <= 2:"),
    ("a used load counts", "waited = waited or x in reads(w)", "pass"),
    ("movn keeps nothing", "x not in value(v) | keeps(v)", "x not in value(v)"),
    ("rdhwr reads", "return {rt} if fn == 0x20 else set()", "return {rt}"),
    ("written 3 before", "else far <= 2:", "else far <= 3:"),
    ("written 1 before only", "else far <= 2:", "else far <= 1:"),
    ("no stores", "return {rt} if 0x28 <= op < 0x2f or op == 0x38 or", "return {rt} if"),
    ("addresses go wrong", "return {rt} if 0x28 <= op < 0x2f or op == 0x38 or", "return {rs, rt} if 0x28 <= op or"),
    ("no bne, no mul", "if op in (4, 5, 20, 21, 0x1c):", "if op in (99,):"),
    ("ext and ins read nothing", "or op == 0x1f and fn in (0, 4):", ":"),
    ("jr leads to nothing", "v = self.word.get(q) if q else None", "v = self.word.get(q) if q else 0"),
    ("a jump is always taken", "also = j[1] or", "also ="),
    ("X without the bit of T", "x = (m & 30) | (t & 1)", "x = m & 30"),
    ("X is M", "x = (m & 30) | (t & 1)", "x = m"),
    ("both read is wrong, too", "or t in reads(v)):", "):"),
    ("movn reads what it writes", "t in reads(v)", "t in reads(v) | keeps(v)"),
    ("beql runs its slot", "r.append(jump_at if j and skips else slot)", "r.append(slot)"),
    ("traps are jumps", "if op == 1 and not rt & 12 or", "if op == 1 or"),
    ("no tables", "for v, in struct.iter_unpack", "for v, in () and struct.iter_unpack"),
    ("tables count from 0", "for s in parts if names[s[0]:s[0] + 5] == b\".got\\0\"}", "for s in parts if False}"),
]


def assemble(functions):
    """the object of a list of pieces of code, each in a section of its own"""
    text = [".set noreorder", ".set noat", ".set mips32r2"]
    for i, f in enumerate(functions):
        text += ['.section .text.f%d,"ax",@progbits' % i] + [x.strip() for x in f.split(";") if x.strip()] + ["nop", "nop"]
    with tempfile.TemporaryDirectory() as d:
        with open(d + "/t.s", "w") as g:
            g.write("\n".join(text) + "\n")
        subprocess.run([GCC, "-march=mips32", "-msoft-float", "-mabi=32", "-mno-abicalls", "-c", d + "/t.s", "-o", d + "/t.o"], check=True)
        with open(d + "/t.o", "rb") as g:
            return g.read()


def link():
    """the finished PROGRAM, and where its places are"""
    with tempfile.TemporaryDirectory() as d:
        with open(d + "/t.s", "w") as g:
            g.write(PROGRAM)
        subprocess.run([GCC, "-march=mips32", "-msoft-float", "-mabi=32", "-fPIC", "-nostdlib", "-static", d + "/t.s", "-o", d + "/t"], check=True)
        names = subprocess.run([GCC[:-3] + "nm", d + "/t"], check=True, capture_output=True, text=True).stdout
        with open(d + "/t", "rb") as g:
            return g.read(), {int(x[0], 16): x[2] for x in map(str.split, names.splitlines()) if len(x) == 3}


def tool(change=("", "")):
    with open(HERE + "/extins.py") as g:
        s = g.read()
    if change[0] and s.count(change[0]) != 1:
        sys.exit("extins-test: %r stands %d times in extins.py" % (change[0], s.count(change[0])))
    m = types.ModuleType("extins")
    exec(compile(s.replace(*change) if change[0] else s, "extins.py", "exec"), m.__dict__)
    return m


def named(m, data, n):
    """per piece of code: {place: register} that extins.py names"""
    code = m.Code(data)
    sections = sorted({s for s, _ in code.word})
    sections = sections[len(sections) - n:]                             # .text itself is there, too, and empty
    r = [{} for _ in range(n)]
    for i, s in enumerate(sections):
        part = m.Code.__new__(m.Code)
        part.__dict__.update(code.__dict__)
        part.word = {p: w for p, w in code.word.items() if p[0] == s}
        for a, _, x, _, _ in part.places()[0]:
            r[i][a // 4] = x
    return r


REG = (8, 9, 10, 11, 2, 3, 4)


KEPT = -1                               # the register behind it is kept or mixed in: that goes wrong, but does not help


def plain(rnd):
    """(text, the values it takes, what else it reads, what it writes, is it a load, (T, X) of an ext or ins)"""
    k, a, b, d = rnd.random(), rnd.choice(REG), rnd.choice(REG), rnd.choice(REG)
    if k < .2:
        return "nop", (), (), 0, False, None
    if k < .33:
        return "lw $%d, 0($5)" % d, (), (5,), d, True, None
    if k < .43:
        return "or $%d, $%d, $%d" % (d, a, b), (a, b), (), d, False, None
    if k < .48:
        return "sll $%d, $%d, 3" % (d, a), (a,), (), d, False, None
    if k < .52:
        return "lui $%d, 1" % d, (), (), d, False, None
    if k < .56:
        return "sw $%d, 4($%d)" % (a, b), (a,), (b,), 0, False, None
    if k < .59:
        return "mul $%d, $%d, $%d" % (d, a, b), (a, b), (), d, False, None
    if k < .62:
        return "multu $%d, $%d" % (a, b), (a, b), (), 0, False, None
    if k < .65:
        return "lwl $%d, 3($5)" % d, (KEPT, d), (5,), d, True, None
    t, m = rnd.choice((2, 3, 9, 10)), rnd.choice((8, 9, 10, 2, 3))
    name, other = ("ext", ()) if k < .9 else ("ins", (t,))
    return "%s $%d, $%d, 0, %d" % (name, t, a, m + 1), (a,), other, t, False, (t, m & 30 | t & 1)


def function(rnd):
    """a list of plain instructions and jumps ["beq", a, b, place], each jump with its delay slot"""
    f = []
    while len(f) < rnd.randint(5, 14):
        k = rnd.random()
        if k < .46:
            f.append([rnd.choice(("beq", "beq", "beq", "beql")), rnd.choice(REG), rnd.choice(REG), 0] if k < .33 else
                     ["b", 0, 0, 0] if k < .4 else [rnd.choice(("bal", "bgezal")), rnd.choice(REG), 0, 0] if k < .44 else ["jr", 0, 0, 0])
        f.append(plain(rnd))
    slots = rnd.random() < .5                           # can a jump lead into a delay slot?
    free = [i for i in range(len(f)) if slots or not (i and isinstance(f[i - 1], list))]
    for x in f:
        if isinstance(x, list):
            x[3] = rnd.choice(free)
    return f + [["jr", 0, 0, 0], ("nop", (), (), 0, False, None)]


def text(f):
    r = []
    for i, x in enumerate(f):
        r.append("%d%d%d: " % (1, i // 10, i % 10))
        if not isinstance(x, list):
            r[-1] += x[0]
        elif x[0] == "jr":
            r[-1] += "jr $31"
        else:
            to = "%d%d%d%s" % (1, x[3] // 10, x[3] % 10, "b" if x[3] <= i else "f")
            r[-1] += "%s %s" % (x[0], to) if x[0] in ("b", "bal") else \
                "bgezal $%d, %s" % (x[1], to) if x[0] == "bgezal" else "%s $%d, $%d, %s" % (x[0], x[1], x[2], to)
    return "; ".join(r)


def explore(f):
    """the ext and ins behind which a register can go wrong: every way through f, one instruction after the other"""
    wrong, seen = set(), set()
    # place, where the jump before leads, the last two written, loads on their way, the ext before, where jr $31 leads
    todo = [(0, None, (0, 0), frozenset(), None, -1)]
    while todo:
        s = todo.pop()
        if s in seen:
            continue
        seen.add(s)
        at, to, near, loads, ext, back = s
        x = f[at]
        jump = isinstance(x, list)
        if jump:
            call = x[0] in ("bal", "bgezal")
            value = {"jr": (31,), "b": (), "bal": (), "bgezal": (x[1],)}.get(x[0], tuple(x[1:3]))
            other, d, load, field = (), 31 if call else 0, False, None
            leads, back = back if x[0] == "jr" else x[3], at + 2 if call else back
        else:
            _, value, other, d, load, field = x
        if ext and ext[2] in value and (ext[1] not in value or value[0] == KEPT) and ext[1] not in other:
            wrong.add(ext[0])
        ext = None
        if field and field[1] not in (0, field[0]) and (field[1] in near or field[1] in loads):
            ext = (at,) + field
        near = 0 if load else d, near[0]
        loads = loads - set(value) - set(other) - {d} | ({d} if load else set())
        if not jump:
            if to != -1:
                todo.append((at + 1 if to is None else to, None, near, loads, ext, back))
        else:
            todo.append((at + 1, leads, near, loads, ext, back))
            if x[0] == "beql" and x[1] != x[2]:
                todo.append((at + 2, None, near, loads, None, back))
            elif x[0] == "beq" and x[1] != x[2] or x[0] == "bgezal":
                todo.append((at + 1, at + 2, near, loads, ext, back))
    return wrong


def main(args):
    n, seed = 1000, 1
    for a in args:
        if a.startswith("--random="):
            n = int(a[9:])
        elif a.startswith("--seed="):
            seed = int(a[7:])
        elif a != "--mutants":
            sys.exit(__doc__)
    data = assemble([c[2] for c in CASES])

    program, names = link()

    def differ(m):
        got = named(m, data, len(CASES))
        there = sorted(names.get(a, "%x" % a) for a, _, _, _, _ in m.Code(program).places()[0])
        return ([] if there == PROGRAM_PLACES else ["the program: %s, not %s" % (" ".join(there) or "nothing", " ".join(PROGRAM_PLACES))]) + ["%s: %s, not %s" % (name, " and ".join("$%d" % x for x in g.values()) or "nothing", "$%d" % want if want else "nothing")
                for (name, want, _), g in zip(CASES, got) if set(g.values()) != ({want} if want else set())]

    bad = differ(tool())
    print("\n".join("FAIL " + b for b in bad) or "ok   %d pieces of code and a program" % len(CASES))

    rnd = random.Random(seed)
    functions = [function(rnd) for _ in range(n)]
    places = more = 0
    if n:
        for i, (f, got) in enumerate(zip(functions, named(tool(), assemble([text(f) for f in functions]), n))):
            want = explore(f)
            places += len(want)
            more += len(set(got) - want)
            if want - set(got):
                bad.append("random")
                print("FAIL random function %d, instruction %s not named: %s" % (i, sorted(want - set(got)), text(f)))
        print("%s %d random functions, %d places, all named; %d more named" % ("FAIL" if "random" in bad else "ok  ", n, places, more))
        if not places:
            bad.append("nothing tested")
    if "--mutants" in args:
        for what, a, b in MUTANTS:
            found = differ(tool((a, b)))
            print("%s mutant, %s: %s" % ("ok  " if found else "FAIL", what, found[0] if found else "not noticed"))
            if not found:
                bad.append(what)
    print("extins-test: " + ("FAIL" if bad else "PASS"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
