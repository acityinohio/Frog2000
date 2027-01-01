#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""same_code.py BEFORE.s AFTER.s: does every function still do what the compiler wrote?  BEFORE is what gcc wrote, AFTER
what near.py and cut.py made of it (layout/cc.sh keeps both with KEEP=FOLDER).  For test/layout.sh.

It knows nothing of how they do it.  The labels and the jumps have to be the same ones in the same order.  Between them
both versions are followed with symbols instead of numbers: a register holds "what $4 was at the beginning", "the
address of x", "the sum of this and that".  Each block has to read, store, call and decide the same in the same order,
and what is needed behind it, in a register or on the stack, has to be the same in both.  What that is comes from AFTER
alone: what nobody there reads cannot do harm.  Of other functions of the file it is known which registers they change,
for gcc counts on that, too.

A function with assembly inside must not have changed at all.  One whose stack grows by a number that is only known
when it runs cannot be judged and counts as different.
"""
import re
import sys

NAMES = {"sp": 29, "fp": 30, "gp": 28, "at": 1, "zero": 0}
KEPT = {f"${n}" for n in (*range(16, 24), 30)}                  # a function brings them back
ALL = {f"${n}" for n in range(1, 32)} | {"hi", "lo"}
FREE = ALL - KEPT - {"$28", "$29"}                              # a function can change them
GIVEN, RESULT = {"$4", "$5", "$6", "$7"}, {"$2", "$3"}
IF = {"beq", "bne", "blez", "bgtz", "bltz", "bgez"}
READ, STORE = {"lw", "lh", "lhu", "lb", "lbu", "lwl", "lwr"}, {"sw", "sh", "sb", "swl", "swr"}
LONG = {"mult", "multu", "div", "divu", "madd", "maddu", "msub", "msubu"}
PLAIN = set("addiu addu subu and or xor nor andi ori xori sll srl sra sllv srlv srav slt slti sltu sltiu mul clz clo "
            "li lui move".split())
NOBODY = {"longjmp", "abort", "exit"}                           # they do not come back
GP, SP = ("gp", 0), ("sp", 0)
STAYS = {"sym", "sp", "gp", "page", "int", "in"}                # these do not depend on when a block begins


class Bad(Exception):
    pass


def instruction(l):
    return re.match(r"(1:)?\t[a-z]", l) and " = " not in l


class Ins:
    """one instruction; to: the function that a jump goes to, table: the labels of a jump through a table"""
    def __init__(self, line, to=None):
        self.line = re.sub(r"\$(sp|fp|gp|at|zero)\b", lambda m: f"${NAMES[m[1]]}", line.split("#")[0].strip())
        self.op, *rest = self.line.split(None, 1)
        self.args = [a.strip() for a in rest[0].split(",")] if rest else []
        if self.op == "j":
            self.op = "jr" if self.args[0][1:].isdigit() else "b"
        near = self.args[-1] if self.args else ""
        self.to = near[6:] if near.startswith("$near_") else to
        self.table = []

    def kind(self):
        """if, go, call, last (a call that is the end), back, table, or None when it is no jump"""
        if self.op == "jr":
            return "back" if self.args[0] == "$31" else "table" if self.table or self.args[0] != "$25" else "last"
        if self.op == "b":
            return "last" if self.to else "go"
        return "if" if self.op in IF else "call" if self.op in ("bal", "jalr") else None

    def asks(self):
        """the registers that a jump reads"""
        return [a for a in self.args[-1 if self.op == "jalr" else 0:] if re.fullmatch(r"\$\d+", a)]

    def reads_writes(self):
        def regs(*a):
            return set(re.findall(r"\$\d+", " ".join(a))) - {"$0"}
        op, a = self.op, self.args
        if op in STORE or op in ("nop", "teq"):
            return regs(*a), set()
        if op in LONG:
            return regs(*a) | ({"hi", "lo"} if op[1:4] in ("add", "sub") else set()), {"hi", "lo"}
        if op in ("mthi", "mtlo"):
            return regs(a[0]), {op[2:]}
        if op in ("mfhi", "mflo"):
            return {op[2:]}, regs(a[0])
        old = a if op in ("movn", "movz", "lwl", "lwr") else a[1:]
        return regs(*old), regs(a[0]) | ({"hi", "lo"} if op == "mul" else set())


class Block:
    """labels, instructions, and at the end a jump with the instruction behind it, which comes first"""
    def __init__(self):
        self.labels, self.ins, self.jump, self.slot = [], [], None, None

    def all(self):
        return self.ins + [self.slot] * (self.slot is not None)

    def kind(self):
        return self.jump and self.jump.kind()


class Function:
    def __init__(self, name):
        self.name, self.blocks, self.lines, self.args = name, [Block()], [], 0
        self.assembly = self.makes_gp = False

    def text(self):
        """its instructions and labels, and the same as blocks: there is in it which instruction belongs to a jump"""
        return ([l for l in self.lines if instruction(l) or l[:1].strip()],
                [(b.labels, b.jump and b.jump.table, [i.line for i in (*b.ins, b.jump, b.slot) if i])
                 for b in self.blocks])

    def words_only(self):
        """nobody gets an address on the stack, and all that goes there are words"""
        return all(i.op in ("lw", "sw") or "$29" not in " ".join(i.args[1:]) or i.args[0] == "$29"
                   for b in self.blocks for i in b.all())


class File:
    def __init__(self, path):
        with open(path) as f:
            self.lines = f.read().split("\n")
        text = "\n".join(self.lines)
        self.weak = set(re.findall(r"^\t\.weak\t(\S+)", text, re.M))
        self.open = self.weak | set(re.findall(r"^\t\.globl\t(\S+)", text, re.M))
        # names whose address comes in two halves, %got() and %lo()
        self.halves = set(re.findall(r"^([$\w.]+):|^\t([\w.]+) = ", text, re.M))
        self.halves = {a or b for a, b in self.halves} - self.open
        self.functions = {}
        self.changes = {}
        self.parse()
        for f in self.functions.values():
            self.ways(f)

    def parse(self):
        f = to = jump = None
        reorder = code = True
        for l in self.lines:
            w = l.split()
            if not w:
                continue
            if w[0] == ".ent":
                f = self.functions[w[1]] = Function(w[1])
                reorder = code = True
            # behind .end cut.py can have one more piece of the function
            if f is None or w[0] == ".end":
                continue
            f.lines.append(l)
            b = f.blocks[-1]
            if w[0] == ".section":
                code = w[1].startswith(".text")
            elif w[0] == ".set" and w[1] in ("reorder", "noreorder"):
                reorder = w[1] == "reorder"
            elif w[0] == ".reloc":
                to = w[1].split(",")[2]
            elif w[0] == ".cpload":
                f.makes_gp = True
                if b.ins or len(f.blocks) > 1:
                    raise Bad(f"{f.name}: .cpload is not at the beginning")
            elif w[0] == ".gpword":                             # a table stands right behind its jump
                if len(f.blocks) < 2 or f.blocks[-2].kind() not in ("table", "last") or b.ins:
                    raise Bad(f"{f.name}: whose table is this?")
                f.blocks[-2].jump.table.append(w[1])
            elif w[0] == "#APP":
                f.assembly = True
            elif m := re.search(r"# vars= .*args= (\d+)", l):
                f.args = int(m[1])
            elif m := re.match(r"(\$\w+):\s*$", l):
                if jump:
                    raise Bad(f"{f.name}: {m[1]} stands between a jump and what belongs to it")
                if m[1].startswith("$near_"):
                    if m[1] != "$near_" + f.name or b.ins or len(f.blocks) > 1:
                        raise Bad(f"{f.name}: {m[1]} stands here")
                elif code and not m[1].startswith("$LC"):
                    f.blocks.append(Block())
                    f.blocks[-1].labels = [m[1]]
            if w[0] == ".cprestore":                            # that is what the assembler makes of it
                l = f"\tsw\t$28,{w[1]}($29)"
            if not instruction(l):
                continue
            i = Ins(l.removeprefix("1:"), to if l.startswith("1:") else None)
            to = None if l.startswith("1:") else to
            if i.op == "addiu" and i.args[0] == "$0":           # cut.py's: the other half of an address, see pieces()
                continue
            if jump and i.kind():
                raise Bad(f"{f.name}: a jump behind a jump")
            if jump or i.kind() and reorder:
                b.jump, b.slot, jump = jump or i, i if jump else Ins("nop"), None
                f.blocks.append(Block())
            elif i.kind():
                jump = i
            else:
                b.ins.append(i)

    def ways(self, f):
        """where each block goes on"""
        at = {l: i for i, b in enumerate(f.blocks) for l in b.labels}
        for i, b in enumerate(f.blocks):
            kind, on = b.kind(), [i + 1]
            if kind in ("if", "go"):
                on = [at[b.jump.args[-1]]] + on * (kind == "if")
            elif kind == "table":                               # without a table: who knows, so everywhere
                on = list(dict.fromkeys(at[l] for l in b.jump.table or at))
            b.next = [] if kind in ("back", "last") else on
            b.runs_on = len(f.blocks) in b.next
            if b.runs_on:
                b.next.remove(len(f.blocks))

    def pieces(self):
        """each piece is a section: nothing runs on behind its end, and in it are both halves of an address"""
        name, part, f = None, [], None
        for l in self.lines + ["\t.section\t.end"]:
            if l.startswith("\t.ent"):
                f = self.functions[l.split()[1]]
            if instruction(l):
                part.append(Ins(l.removeprefix("1:")))
            elif re.match(r"\t\.(section|text|data|rdata)\b", l):
                code = [i for i in part if i.op != "addiu" or i.args[0] != "$0"]
                if code and not any(i.kind() in ("go", "last", "back", "table", "call") for i in code[-2:]):
                    raise Bad(f"{name} runs on behind its end: {code[-1].line}")
                if code and code[-1].kind():
                    raise Bad(f"{name}: nothing behind the last jump")
                half = [set(re.findall(rf"%{h}\((\S+?)\)", "\n".join(i.line for i in part))) for h in ("got", "lo")]
                for n in half[0] - half[1]:
                    if offset(n)[0] in self.halves and f"%lo({n})" in "\n".join(f.lines):     # else nobody uses it
                        raise Bad(f"{name}: only one half of the address of {n}")
                name, part = l.split()[-1].split(",")[0], []

    def may_change(self, name):
        """the registers that a function, with those that it calls, can change"""
        if name not in self.functions or name in self.weak:
            return FREE
        if name not in self.changes:
            seen, todo, out = {name}, [name], set()
            while todo:
                for b in self.functions[todo.pop()].blocks:
                    for i in b.all():
                        out |= i.reads_writes()[1]
                    if b.kind() == "call":
                        out.add("$31")
                    if b.kind() in ("call", "last"):
                        if b.jump.to in self.functions and b.jump.to not in self.weak:
                            todo += {b.jump.to} - seen
                            seen.add(b.jump.to)
                        else:
                            out |= FREE
            self.changes[name] = out & FREE
        return self.changes[name]

    def only_near(self):
        """the functions that nobody but this file can call, and it only the short way"""
        named = set()
        no = {".ent", ".end", ".type", ".size", ".section", ".ascii", ".string", ".globl", ".file", ".ident"}
        for l in self.lines:
            what, *rest = l.split("#")[0].split(None, 1) or [""]
            if what not in no and rest and l[0] == "\t":
                named |= set(re.findall(r"(?<!\$near_)\b[A-Za-z_][\w.]*", rest[0]))
        return self.functions.keys() - self.open - named

    def needs(self):
        """for each block: b.first, the registers that somebody reads from its beginning on before they are written, and
        b.after, from its end on"""
        near = self.only_near()
        takes = {n: set() for n in self.functions}              # what a function reads of what it is given
        wanted = {n: set() if n in near else set(RESULT) for n in self.functions}
        for f in self.functions.values():
            for b in f.blocks:
                b.first = set()
        again = True
        while again:
            again = False
            for n, f in self.functions.items():
                for b in reversed(f.blocks):
                    kind, to = b.kind(), b.jump and b.jump.to
                    out = set().union(*(f.blocks[k].first for k in b.next))
                    known = to in self.functions and to not in self.weak
                    given = takes[to] if known else GIVEN
                    if kind in ("call", "last"):
                        new = out & RESULT if kind == "call" else wanted[n]
                        if to in near and not new <= wanted[to]:
                            wanted[to] |= new
                            again = True
                        out = out - self.may_change(to or b.jump.seen) if kind == "call" else set()
                        out |= given | {"$28", "$29"}
                    elif kind == "back":
                        out = {"$28", "$29"} | wanted[n]
                    b.after = set(out)
                    if b.jump:
                        for i in [b.slot]:
                            r, w = i.reads_writes()
                            out = out - w | r
                        out |= set(b.jump.asks())
                    for i in reversed(b.ins):
                        r, w = i.reads_writes()
                        out = out - w | r
                    if out != b.first:
                        b.first, again = out, True
                new = f.blocks[0].first & GIVEN
                if new != takes[n]:
                    takes[n], again = new, True
        return near


numbers, meaning = {}, []


def number(value):
    """a short name for what was computed, the same for the same: long ones would be compared again and again"""
    if value not in numbers:
        numbers[value] = ("x", len(meaning))
        meaning.append(value)
    return numbers[value]


def show(v, deep=3):
    if isinstance(v, tuple) and v and v[0] == "x":
        return show(meaning[v[1]], deep - 1) if deep else "..."
    return "(" + " ".join(show(x, deep) for x in v) + ")" if isinstance(v, (tuple, list)) else str(v)


def offset(s):
    m = re.fullmatch(r"([$\w.]+?)([+-]\d+)?", s)
    return m[1], int(m[2] or 0)


def add(v, k):
    if v[0] in ("sym", "sp", "gp"):
        return v[:-1] + (v[-1] + k,)
    if v[0] == "int":
        return ("int", (v[1] + k) & 0xffffffff)
    if v[0] == "+":
        v, k = v[1], v[2] + k
    return ("+", v, k) if k else v


class State:
    """what the registers and the words on the stack hold"""
    def __init__(self, regs, stack):
        self.r, self.m = dict(regs), dict(stack)


class Follow:
    """goes through the instructions of one version of a function.  done: what it reads from and stores to memory"""
    def __init__(self, file, f):
        self.file, self.f, self.block = file, f, 0

    def value(self, s, r):
        return ("int", 0) if r == "$0" else s.r.get(r, ("?", r))

    def address(self, s, a):
        off, base = re.fullmatch(r"(.*)\((\$\d+)\)", a).groups()
        return self.plus(self.value(s, base), off or "0")

    def plus(self, base, off):
        """base + off, which can be a half of an address"""
        if re.fullmatch(r"-?\d+", off):
            return add(base, int(off))
        if not (m := re.fullmatch(r"%(gp_rel|lo)\((\S+)\)", off)):
            raise Bad(f"{off} with {show(base)}")
        n, k = offset(m[2])
        # the second word of a long number, whose address is a multiple of 8, can use the first one's
        first = k - 4 if k % 8 == 4 and base == ("page", n, k - 4) else k
        if base != (GP if m[1] == "gp_rel" else ("page", n, first)):
            raise Bad(f"{off} with {show(base)}")
        return ("sym", n, k)

    def word(self, at):
        """a place on the stack that holds one word and that nobody else gets at"""
        return at[0] == "sp" and at[1] % 4 == 0 and (self.f.simple or at[1] in self.f.saves)

    def step(self, s, i, done):
        op, a = i.op, i.args
        if op == "nop":
            return
        if op == "lw" and (m := re.fullmatch(r"%(?:got|call16)\((\S+)\)\(\$28\)", a[1])):
            if self.value(s, "$28") != GP:
                raise Bad(f"{i.line}: $28 is {show(self.value(s, '$28'))}")
            n, k = offset(m[1])
            s.r[a[0]] = ("page", n, k) if n in self.file.halves else ("sym", n, k)
        elif op in READ:
            at = self.address(s, a[1])
            if op == "lw" and self.word(at):
                s.r[a[0]] = s.m.get(at[1], ("?stack", at[1]))
            elif op == "lw" and at[0] == "sp":
                # an address that waits there; else nobody misses it if it is left out
                s.r[a[0]] = s.m.get(at[1]) or ("stack", at[1], sum(d[0] == "store" for d in done), self.block)
            else:
                done.append(("load", op, at) + ((self.value(s, a[0]),) if op in ("lwl", "lwr") else ()))
                s.r[a[0]] = ("got", len(done), self.block)
        elif op in STORE:
            at, v = self.address(s, a[1]), self.value(s, a[0])
            if op == "sw" and self.word(at):
                s.m[at[1]] = v
                return
            if at[0] == "sp":
                s.m.pop(at[1] // 4 * 4, None)
                if op == "sw" and v[0] in ("page", "sym"):
                    s.m[at[1]] = v
            done.append(("store", op, at, v))
        elif op == "teq":
            done.append(("trap", self.value(s, a[0]), self.value(s, a[1])))
        elif op in LONG:
            v = (op, self.value(s, a[-2]), self.value(s, a[-1]))
            if op[1:4] in ("add", "sub"):
                v += (self.value(s, "hi"), self.value(s, "lo"))
            s.r["hi"], s.r["lo"] = number(("hi",) + v), number(("lo",) + v)
        elif op in ("mthi", "mtlo"):
            s.r[op[2:]] = self.value(s, a[0])
        elif op in ("mfhi", "mflo"):
            s.r[a[0]] = self.value(s, op[2:])
        elif op in ("movn", "movz"):
            s.r[a[0]] = number((op, self.value(s, a[1]), self.value(s, a[2]), self.value(s, a[0])))
        elif op not in PLAIN:
            raise Bad(f"{i.line}: what is that?")
        else:
            if op == "move" or op == "addu" and "$0" in a[1:]:
                v = self.value(s, a[1] if a[-1] == "$0" else a[-1])
            elif op == "li":
                v = ("int", int(a[1], 0) & 0xffffffff)
            elif op == "addiu":
                v = self.plus(self.value(s, a[1]), a[2])
            else:
                v = number((op, *(self.value(s, r) if r[0] == "$" else r for r in a[1:])))
            if op == "mul":
                s.r["hi"] = s.r["lo"] = ("lost",)
            if a[0] != "$0":
                s.r[a[0]] = v

    def start(self, i, known):
        """a block about whose beginning only this is known"""
        self.block = i
        return State({r: ("u", i, r) for r in ALL} | known[0], known[1])

    def always(self):
        """for each block what is the same whenever it begins: addresses, numbers, the stack, what the caller had"""
        blocks, at = self.f.blocks, [None] * len(self.f.blocks)
        at[0] = ({r: ("in", r) for r in ALL} | {"$29": SP, "$28": GP}, {})
        todo = [0]
        while todo:
            i = todo.pop()
            b, s = blocks[i], self.start(i, at[i])
            if b.runs_on:
                raise Bad("runs on behind its end")
            for x in b.ins:
                self.step(s, x, [])
            if b.jump:
                if b.kind() == "call" and not b.jump.to and self.value(s, "$25")[0] == "sym":
                    b.jump.seen = self.value(s, "$25")[1]
                self.step(s, b.slot, [])
                if b.kind() == "call":
                    for r in self.file.may_change(b.jump.to or b.jump.seen) | {"$31"}:
                        s.r.pop(r, None)
            new = tuple({k: v for k, v in d.items() if v[0] in STAYS} for d in (s.r, s.m))
            for n in b.next:
                both = new
                if at[n] is not None:
                    both = tuple({k: v for k, v in o.items() if d.get(k) == v} for o, d in zip(at[n], new))
                if at[n] != both:
                    at[n] = both
                    todo.append(n)
        return at

    def find_saves(self):
        """the places on the stack where a register of the caller waits and that are used for nothing else"""
        self.f.simple = True
        uses = {}
        for i, known in enumerate(self.always()):
            if known is None:
                continue
            s = self.start(i, known)
            for x in self.f.blocks[i].all():
                if x.op in READ | STORE and "%" not in x.args[1] and (at := self.address(s, x.args[1]))[0] == "sp":
                    own = x.op == "lw" or x.op == "sw" and self.value(s, x.args[0]) in (("in", x.args[0]), GP)
                    uses.setdefault(at[1], set()).add(x.args[0] if own else None)
                self.step(s, x, [])
        return {k for k, v in uses.items() if len(v) == 1 and v <= KEPT | {"$28", "$31"}}


def stack_needs(go, known):
    """for each block: b.words, the places on the stack that somebody reads from its beginning on before they are
    written, b.words_after, from its end on, and b.hands, those where the function that it calls may look"""
    f = go.f
    for i, b in enumerate(f.blocks):
        b.words, b.words_after, b.hands, b.sets = set(), set(), set(), set()
        if known[i] is None:
            continue
        if known[i][0].get("$29", "?")[0] != "sp":
            raise Bad("where is the stack?")
        s = go.start(i, known[i])
        for x in b.all():
            if x.op in ("lw", "sw") and "%" not in x.args[1] and go.word(at := go.address(s, x.args[1])):
                if x.op == "sw":
                    b.sets.add(at[1])
                elif at[1] not in b.sets:
                    b.words.add(at[1])
            go.step(s, x, [])
        if b.kind() in ("call", "last") and f.simple:
            # more than four values lie there, and for the last call those that this function was given itself
            low = s.r["$29"][1]
            b.hands = set(range(low + 16, low + max(16, f.args if b.kind() == "call" else 64), 4))
            b.words |= b.hands - b.sets
    again = True
    while again:
        again = False
        for b in reversed(f.blocks):
            b.words_after = set().union(*(f.blocks[n].words for n in b.next))
            new = b.words | b.words_after - b.sets
            if new != b.words:
                b.words, again = new, True


def check(old, new, a, b):
    """old, new: the files; a, b: the function in them"""
    go = Follow(old, a), Follow(new, b)
    if len(a.blocks) != len(b.blocks):
        raise Bad(f"{len(a.blocks)} blocks, now {len(b.blocks)}")
    always = go[0].always(), go[1].always()
    stack_needs(go[1], always[1])
    if more := new.may_change(b.name) - old.may_change(a.name):
        raise Bad(f"changes more registers than before: {' '.join(sorted(more))}")
    for i, (p, q) in enumerate(zip(a.blocks, b.blocks)):
        where = f"block {i} {' '.join(q.labels)}"
        # what the jumps read is compared in ends()
        one, two = ((b.labels, b.kind(), b.jump and b.jump.table, b.kind() in ("if", "go") and
                     (b.jump.op, b.jump.args[-1])) for b in (p, q))
        if one != two:
            raise Bad(f"{where}: {p.labels} {p.jump and p.jump.line}, now {q.labels} {q.jump and q.jump.line}")
        if always[0][i] is None:
            if always[1][i] is not None:
                raise Bad(f"{where}: nobody came here before")
            continue
        s, t = begin(go, i, (always[0][i], always[1][i]), q)
        ends(go, (old, new), i, where, (p, q), s, t)


def begin(go, i, known, q):
    """both versions at the beginning of a block: what AFTER needs is the same, of all else nothing is known"""
    s, t = go[0].start(i, ({}, {})), go[1].start(i, ({}, {}))
    for to, other, one, two, needs in ((s.r, t.r, known[0][0], known[1][0], q.first | {"$28", "$29"}),
                                       (s.m, t.m, known[0][1], known[1][1], q.words)):
        for k in (ALL if to is s.r else set(one) | set(two) | q.words | q.sets):
            v, w = one.get(k), two.get(k)
            if k not in needs or v and v[0] == "page" and w != v:       # half an address is no value, see ends()
                to[k], other[k] = v or ("before", i, k), w or ("now", i, k)
            elif v and w and v != w:
                raise Bad(f"block {i}: {k} is {show(v)}, now {show(w)}")
            else:
                to[k] = other[k] = v or w or ("same", i, k)
    return s, t


def ends(go, files, i, where, pair, s, t):
    """goes through a block in both versions and compares what it does and leaves behind"""
    p, q = pair
    done = [], []
    for g, st, b, d in zip(go, (s, t), pair, done):
        for x in b.ins:
            g.step(st, x, d)
    if q.jump:
        kind, to = q.kind(), q.jump.to
        if kind in ("call", "last") and to:
            # the compiler's jumps to an address; now it can be the short way to the same function
            if go[0].value(s, "$25") != ("sym", to, 0) or p.jump.to not in (None, to):
                raise Bad(f"{where}: calls {to}, before {show(go[0].value(s, '$25'))}")
            if "$near_" not in q.jump.line:
                if go[1].value(t, "$25") != ("sym", to, 0):
                    raise Bad(f"{where}: {q.jump.line} goes to {show(go[1].value(t, '$25'))}, not to {to}")
            elif to in files[1].weak:
                raise Bad(f"{where}: the short way to {to}, which another file can have, too")
            elif t.r["$28"] != GP:
                raise Bad(f"{where}: the short way to {to} without $28")
        else:
            one, two = ([g.value(st, r) for r in b.jump.asks()] for g, st, b in zip(go, (s, t), pair))
            if one != two:
                raise Bad(f"{where}: {q.jump.line}: {show(one)}, now {show(two)}")
        for g, st, b, d in zip(go, (s, t), pair, done):
            g.step(st, b.slot, d)
    if done[0] != done[1]:
        n = next((n for n, (x, y) in enumerate(zip(*done)) if x != y), min(map(len, done)))
        raise Bad(f"{where}: {show(done[0][n:n + 1])}, now {show(done[1][n:n + 1])}")
    if s.r["$29"] != t.r["$29"] or t.r["$28"] != GP:
        raise Bad(f"{where}: $29 or $28")
    if q.kind() in ("back", "last"):
        for r in KEPT | {"$29"} | ({"$31"} if q.kind() == "last" else set()):
            if t.r[r] != (SP if r == "$29" else ("in", r)):
                raise Bad(f"{where}: {r} is not what the caller had but {show(t.r[r])}")
        if q.kind() == "back" and q.jump.args[0] == "$31" and go[1].value(t, "$31") != ("in", "$31"):
            raise Bad(f"{where}: goes back to {show(t.r['$31'])}")
    for r in q.after - {"$28", "$29"} - ({"$31"} if q.kind() == "call" else set()):
        # BEFORE left half an address there: no value that anybody reads, and begin() says that it is unknown
        if (v := go[0].value(s, r))[0] != "page" and v != go[1].value(t, r):
            raise Bad(f"{where}: {r} goes on as {show(v)}, now {show(go[1].value(t, r))}")
    for k in q.words_after | (q.hands & s.m.keys()):
        if s.m.get(k) != t.m.get(k):
            raise Bad(f"{where}: at {k} on the stack {show(s.m.get(k))}, now {show(t.m.get(k))}")


def never_back(old, new):
    """a call of a function that does not come back is the end, too"""
    gone, again = set(NOBODY), True
    while again:
        again = False
        for n in old.functions.keys() - gone:
            blocks, seen, todo = old.functions[n].blocks, set(), [0]
            while todo:
                i = todo.pop()
                if i not in seen:
                    seen.add(i)
                    todo += [] if blocks[i].jump and blocks[i].jump.to in gone else blocks[i].next
            if not any(blocks[i].kind() in ("back", "last") for i in seen
                       if not (blocks[i].jump and blocks[i].jump.to in gone)):
                gone.add(n)
                again = True
    for n, f in old.functions.items():
        for a, b in zip(f.blocks, new.functions[n].blocks):
            if a.jump and a.jump.to in gone:
                a.next, b.next, a.runs_on, b.runs_on = [], [], False, False


def main():
    bad = 0
    name = sys.argv[2].split("/")[-1]
    old, new = File(sys.argv[1]), File(sys.argv[2])
    if old.functions.keys() != new.functions.keys():
        raise Bad(f"other functions: {' '.join(old.functions.keys() ^ new.functions.keys())}")
    new.pieces()
    never_back(old, new)
    for n, a in list(old.functions.items()):
        b = new.functions[n]
        for file, f in ((old, a), (new, b)):
            for x in f.blocks:
                if x.jump:
                    x.jump.seen = None
        if a.assembly:
            if a.text() != b.text():
                print(f"DIFFERENT {name} {n}: has assembly inside")
                bad += 1
            del old.functions[n]
            continue
        a.simple = b.simple = a.words_only() and b.words_only()
        a.saves = b.saves = set()
        try:
            if not a.simple:
                a.saves = b.saves = Follow(old, a).find_saves()
                a.simple = False
            for file, f in ((old, a), (new, b)):
                Follow(file, f).always()                        # finds out whom it calls
        except Bad as e:
            print(f"{name} {n}: {e}")
    near = new.needs()
    for n, a in old.functions.items():
        b = new.functions[n]
        try:
            check(old, new, a, b)
            if b.makes_gp and not a.makes_gp:
                raise Bad(".cpload from nowhere")
            uses = re.search(r"\$28|\$near_", " ".join(i.line for x in b.blocks for i in (*x.all(), x.jump) if i))
            if uses and not b.makes_gp and n not in near:
                raise Bad("counts on $28, and others can call it")
        except Bad as e:
            bad += 1
            print(f"DIFFERENT {name} {n}: {e}")
    if not bad:
        print(f"ok   {name}: {len(new.functions)} functions do the same")
    return bad


try:
    sys.exit(main() > 0)
except Bad as error:
    sys.exit(f"DIFFERENT {sys.argv[2].split('/')[-1]}: {error}")
