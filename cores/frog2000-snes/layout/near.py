#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""near.py < IN.s > OUT.s: shorter ways from one function to another and to the small variables, in what gcc wrote (-S).

The programs on the console can lie anywhere, so gcc writes every call and every variable as if it could lie anywhere, too:
the address comes from a table, by $28, and each function works out $28 anew and loads it again after each call.  But the core
is one piece with one table, all functions leave $28 as it is (those in assembly save it), and that is known here:

- a function of the same file is called with "bal": it lies near enough, see order.py;
- who is only called in this way finds $28 as it has to be, the others are entered behind the lines that make it;
- a small variable gets a place beside the table (.sbss), where one instruction reaches it from $28;
- then the addresses that nobody needs any more go, and the registers that were only saved for them.

Not a single value changes, only the way to it.
"""
import re
import sys

SMALL = 300                             # bytes of the largest variable that comes beside the table
ELSEWHERE = {"snes_block", "chip"}      # small ones of another file
DEST = set("lw lbu lhu lb lh li lui move addiu addu subu and or xor nor andi ori xori sll srl sra sllv srlv srav slt slti sltu "
           "sltiu mul clz mfhi mflo movn movz lwl lwr".split())
READS_IT = {"movn", "movz", "lwl", "lwr"}       # what was in the first register counts, too
NONE = set("sw sb sh swl swr mult multu div divu madd maddu msub msubu mthi mtlo teq nop pref sync".split())
BRANCH = set("beq bne blez bgtz bltz bgez".split())
NAMES = {"sp": "$29", "fp": "$30", "gp": "$28", "at": "$1", "zero": "$0"}
SAVED = {f"${n}" for n in (16, 17, 18, 19, 20, 21, 22, 23, 30)}
KEPT = SAVED | {"$28", "$29"}
ARGS = {"$4", "$5", "$6", "$7"}
LOST = {f"${n}" for n in range(1, 32)} - KEPT


class Odd(Exception):
    pass


class Ins:
    def __init__(self, line, to=None):
        self.set(line)
        self.to = to                    # the function that it calls, if the compiler says so
        self.slot = False
        self.takes, self.kills = ARGS, set()    # the registers in which that function finds something, and those that it changes

    def set(self, line):
        self.line = line = re.sub(r"\$(sp|fp|gp|at|zero)\b", lambda m: NAMES[m[1]], line)
        p = line.split("#")[0].split(None, 1)
        self.op, self.args = p[0], [a.strip() for a in p[1].split(",")] if len(p) > 1 else []
        self.memory = re.fullmatch(r"(.*)\((\$\d+)\)", self.args[-1]) if self.args else None

    def jumps(self):
        return self.op in BRANCH or self.op in ("b", "j", "jr", "jalr", "bal")

    def calls(self):
        return self.op in ("jalr", "bal")

    def writes(self):
        if self.op in DEST:
            return {self.args[0]}
        if self.calls():
            return LOST
        if self.jumps() or self.op in NONE:
            return set()
        raise Odd(self.op)

    def reads(self):
        return set(re.findall(r"\$\d+", " ".join(self.args[1:] if self.op in DEST and self.op not in READS_IT else self.args)))

    def later(self, gives):
        """what is read behind the instruction that comes after this jump: by the function that it goes to, or by who called this one"""
        if self.calls():
            return self.takes | {"$28", "$29"}
        if self.op == "jr" and self.args == ["$31"]:
            return KEPT | gives
        if self.op == "jr" and self.args == ["$25"] or self.op == "b" and not self.args[0].startswith("$L"):
            return KEPT | self.takes | {"$31"}
        return set()


class Function:
    """the lines from .ent to .end"""

    def __init__(self, name, lines):
        self.name, self.lines, self.odd = name, [], "#APP" in lines
        self.cpload, self.args = False, 99      # args: bytes on the stack for the functions that it calls
        self.gives = {"$2", "$3"}               # the registers of its result that anybody wants
        to, places, free, jump = None, set(), True, False
        for l in lines:                 # free: the assembler puts something behind each jump; here it stands there itself
            w = l.split()
            if w and w[0] == ".set":
                if w[1] in ("reorder", "noreorder"):
                    free = w[1] == "reorder"
                continue
            if w and w[0] == ".cprestore":
                continue
            if l.startswith("1:") and to:
                self.lines.append(Ins(l[2:], to))
                to = None
            elif w and l[0] == "\t" and re.match(r"[a-z]", w[0]):
                self.lines.append(Ins(l))
            else:
                if w and w[0] == ".reloc":
                    to = w[1].split(",")[2]
                    continue
                if w and w[0] == ".gpword":
                    places.add(w[1])
                if m := re.search(r"args= (\d+)", l):
                    self.args = int(m[1])
                self.cpload |= bool(w) and w[0] == ".cpload"
                self.lines.append(l)
                continue
            if free and self.lines[-1].jumps():
                self.lines.append(Ins("\tnop"))
        self.places = places
        self.flow()

    def flow(self):
        """which instruction comes after which one"""
        ins, labels = [], {}
        for l in self.lines:
            if isinstance(l, Ins):
                ins.append(l)
            elif m := re.match(r"(\$\w+):", l):
                labels[m[1]] = len(ins)
        self.ins, self.next = ins, [[] for _ in ins]
        for i, x in enumerate(ins):
            x.slot = i > 0 and ins[i - 1].jumps()
        for i, x in enumerate(ins):
            if x.jumps():
                if i + 1 == len(ins) or ins[i + 1].jumps():
                    raise Odd("a jump behind a jump")
                self.next[i] = [i + 1]
            elif x.slot:
                j = ins[i - 1]
                if j.op in BRANCH or j.op == "b" and j.args[0].startswith("$L") or j.op == "j" and j.args[0].startswith("$L"):
                    self.next[i].append(labels[j.args[-1]])
                elif j.op in ("jr", "j") and j.args[0] not in ("$31", "$25"):
                    self.next[i] += [labels[p] for p in self.places]
                if j.op in BRANCH or j.calls():
                    self.next[i].append(i + 1)
            else:
                self.next[i] = [i + 1]
            self.next[i] = [n for n in self.next[i] if n < len(ins)]

    def drop(self, dead):
        """takes these instructions out"""
        out = []
        for l in self.lines:
            if isinstance(l, Ins) and l in dead:
                if l.slot:
                    l.set("\tnop")
                else:
                    continue
            out.append(l)
        self.lines = out
        self.flow()

    def addresses(self, small, own):
        """what is known about the registers before each instruction: ("page" or "at", variable, offset)"""
        state = [None] * len(self.ins)
        state[0] = {}
        todo = [0]
        while todo:
            i = todo.pop()
            x, s = self.ins[i], dict(state[i])
            is_ = None
            if x.op == "lw" and (m := re.fullmatch(r"%got\((\S+)\)\(\$28\)", x.args[1])) and m[1] in small:
                is_ = ("page" if m[1] in own else "at", m[1], 0)
            elif x.op == "move":
                is_ = s.get(x.args[1])
            elif x.op == "addiu" and (was := s.get(x.args[1])):
                m = re.fullmatch(r"%lo\(([\w.]+)([+-]\d+)?\)", x.args[2])
                if m and was[0] == "page" and m[1] == was[1]:
                    is_ = ("at", m[1], int(m[2] or 0))
                elif was[0] == "at" and re.fullmatch(r"-?\d+", x.args[2]):
                    is_ = ("at", was[1], was[2] + int(x.args[2]))
            before = self.ins[i - 1] if x.slot else None
            for r in x.writes() if not x.calls() else ():
                s.pop(r, None)
            if is_:
                s[x.args[0]] = is_
            if before and before.calls():
                for r in LOST:
                    s.pop(r, None)
            for n in self.next[i]:
                old = state[n]
                new = s if old is None else {r: v for r, v in old.items() if s.get(r) == v}
                if old is None or new != old:
                    state[n] = dict(new)
                    todo.append(n)
        return state

    def live(self):
        """the registers that somebody still reads behind each instruction"""
        n = len(self.ins)
        # what a call changes, it changes behind the instruction that stands behind it
        reads, writes = [x.reads() for x in self.ins], [set() if x.calls() else x.writes() for x in self.ins]
        before, after = [set() for _ in range(n)], [set() for _ in range(n)]
        again = True
        while again:
            again = False
            for i in range(n - 1, -1, -1):
                out = set().union(*(before[k] for k in self.next[i]))
                if self.ins[i].slot:
                    jump = self.ins[i - 1]
                    out = (out - jump.kills if jump.calls() else out) | jump.later(self.gives)
                into = reads[i] | (out - writes[i])
                if into != before[i] or out != after[i]:
                    before[i], after[i], again = into, out, True
        self.before = before
        return after

    def shorter(self, functions, small, own):
        self.drop({x for x in self.ins if x.op == "lw" and x.args[0] == "$28"})
        for x in self.ins:
            if x.to in functions and x.op in ("jalr", "jr"):
                x.set(f"\t{'bal' if x.op == 'jalr' else 'b'}\t$near_{x.to}")
        for x, s in zip(self.ins, self.addresses(small, own)):
            if s is None:
                continue
            if x.op == "addiu" and (m := re.fullmatch(r"%lo\((\S+)\)", x.args[2])) and (was := s.get(x.args[1])) and was[0] == "page":
                x.set(f"\taddiu\t{x.args[0]},$28,%gp_rel({m[1]})")
            elif x.memory and (was := s.get(x.memory[2])):
                m = re.fullmatch(r"%lo\((\S+)\)", x.memory[1])
                if m and was[0] == "page":
                    at = m[1]
                elif was[0] == "at" and re.fullmatch(r"-?\d*", x.memory[1]):
                    k = was[2] + int(x.memory[1] or 0)
                    at = was[1] + (f"{k:+d}" if k else "")
                else:
                    continue
                x.set("\t%s\t%s,%%gp_rel(%s)($28)" % (x.op, x.args[0], at))
        half = {m for x in self.ins for m in re.findall(r"%lo\(([\w.]+)", x.line)}
        self.drop({x for x in self.ins if x.op == "lw" and (m := re.match(r"%got\(([\w.]+)\)", x.args[1])) and m[1] in own and m[1] not in half})
        while True:
            dead = {x for x, a in zip(self.ins, self.live()) if x.op in ("move", "addiu", "lw") and x.args[0] not in a and
                    x.args[0] not in ("$29", "$28") and (x.op != "lw" or "%got(" in x.args[1] or x.memory[2] == "$29")}
            own_stack = self.args == 16 and not any(x.op not in ("lw", "sw") and "$29" in x.args[1:] and x.args[0] != "$29" for x in self.ins)
            if own_stack and not any(x.memory and x.memory[2] == "$29" and x.op not in ("lw", "sw") for x in self.ins):
                read = {x.memory[1] for x in self.ins if x.op == "lw" and x.memory and x.memory[2] == "$29"}
                dead |= {x for x in self.ins if x.op == "sw" and x.memory and x.memory[2] == "$29" and x.memory[1] not in read and int(x.memory[1]) >= 16}
            if not dead:
                break
            self.drop(dead)
        for x in self.ins:              # the others need no table either
            if x.op == "lw" and (m := re.fullmatch(r"%got\((\S+)\)\(\$28\)", x.args[1])) and m[1] in small and m[1] not in own:
                x.set(f"\taddiu\t{x.args[0]},$28,%gp_rel({m[1]})")
        for r in SAVED:
            mine = [x for x in self.ins if r in re.findall(r"\$\d+", " ".join(x.args))]
            if mine and all(x.op in ("lw", "sw") and x.args[0] == r and x.memory and x.memory[2] == "$29" for x in mine):
                self.drop(set(mine))
        self.fill()

    def fill(self):
        """what stands before a jump can take the empty place behind it"""
        out, moved = self.lines, True
        while moved:
            moved = False
            for i in range(2, len(out)):
                n, j, p = out[i], out[i - 1], out[i - 2]
                if not all(isinstance(x, Ins) for x in (n, j, p)) or n.op != "nop" or not j.jumps() or p.jumps() or p.slot:
                    continue
                if p.op in ("nop", "teq", "div", "divu", "mult", "multu") or p.writes() & j.reads():
                    continue
                if "$31" in p.writes() | p.reads() and j.calls():
                    continue
                out[i - 2:i + 1] = [j, p]
                self.flow()
                moved = True
                break

    def text(self, far):
        out, begun = [], False
        for l in self.lines:
            if isinstance(l, Ins) or l.split()[:1] == [".cpload"]:
                if not begun:
                    out += ["\t.set\tnoreorder"] + ["\t.cpload\t$25"] * (self.cpload and far) + [f"$near_{self.name}:", "\t.set\tnomacro"]
                    begun = True
                if isinstance(l, Ins):
                    out.append(l.line)
            elif l.split()[:1] == [".end"]:
                out += ["\t.set\tmacro", "\t.set\treorder", l]
            else:
                out.append(l)
        return out


def calls_of(functions, known):
    """what each function takes, what it changes for certain, and whether anybody wants its result.  Who calls a function of the
    same file goes on with what it leaves alone: so where it is not known which one is called, it may have changed nothing.
    Not all who call a function are known if it is not in "known"."""
    changes = {n: set().union(*(x.writes() for x in f.ins if not x.calls())) & LOST for n, f in functions.items()}
    calls = {n: [x for x in f.ins if x.calls() or x.op == "jr" and x.args == ["$25"]] for n, f in functions.items()}
    again = True
    while again:
        again = False
        for n in functions:
            new = changes[n].union(*(changes.get(x.to, set()) for x in calls[n]))
            again |= new != changes[n]
            changes[n] = new
    takes = {n: set() for n in functions}
    for n in known:
        functions[n].gives = set()
    again = True
    while again:
        again = False
        for n, f in functions.items():
            for x in calls[n]:
                x.takes, x.kills = takes.get(x.to, ARGS), changes.get(x.to, set())
            f.live()
            new = f.before[0] & ARGS
            again |= new != takes[n]
            takes[n] = new
            for i, x in enumerate(f.ins):
                if x.to in known:
                    new = f.gives if x.op == "jr" else {"$2", "$3"} & set().union(*(f.before[k] for k in f.next[i + 1]))
                    again |= not new <= functions[x.to].gives
                    functions[x.to].gives |= new


def main():
    lines = sys.stdin.read().split("\n")
    shared = set(re.findall(r"^\t\.globl\t(\S+)", "\n".join(lines), re.M))
    size = {n: int(z) for n, z in re.findall(r"^\t\.size\t(\S+), (\d+)$", "\n".join(lines), re.M)}
    zero = set(re.findall(r'^\t\.section\t\.bss\.(\S+),"aw",@nobits', "\n".join(lines), re.M))
    beside = {n for n in zero if size.get(n, SMALL + 1) <= SMALL}
    parts, now = [], None
    for l in lines:
        w = l.split()
        if w and w[0] == ".ent":
            now = (w[1], [])
        if now:
            now[1].append(l)
            if w and w[0] == ".end":
                try:
                    f = Function(*now)
                    if f.odd:
                        raise Odd("#APP")
                    parts.append(f)
                except Odd as e:
                    print(f"near.py: {now[0]} stays as it is: {e}", file=sys.stderr)
                    parts.append(now[1])
                now = None
        else:
            m = re.match(r'\t\.section\t\.bss\.(\S+),"aw",@nobits', l)
            parts.append([l.replace(".bss.", ".sbss.", 1) if m and m[1] in beside else l])
    functions = {f.name: f for f in parts if isinstance(f, Function)}
    pointers = set(re.findall(r"\.word\t(\w+)", "\n".join(lines)))
    for f in parts:                     # one that stays as it is wants the results of those that it calls
        if not isinstance(f, Function):
            pointers |= set(re.findall(r"%(?:got|call16)\((\w+)\)", "\n".join(f)))
    for f in functions.values():
        far = [x for x in f.ins if x.op == "jalr" or x.op == "jr" and x.args == ["$25"]]
        called = {x.to for x in far} if all(x.to for x in far) else set()       # else any of them can be the one
        pointers |= {m for x in f.ins for m in re.findall(r"%got\((\w+)\)", x.line) if m not in called}
    calls_of(functions, functions.keys() - shared - pointers)
    for f in parts:
        if isinstance(f, Function):
            f.shorter(functions, beside | ELSEWHERE, beside - shared)
    rest = "\n".join(x.line if isinstance(x, Ins) else x for f in parts for x in (f.lines if isinstance(f, Function) else f))
    named = set(re.findall(r"%(?:got|call16|lo|hi)\(([\w.]+)", rest)) | set(re.findall(r"\.(?:word|gpword)\t([\w.]+)", rest))
    for f in parts:
        print("\n".join(f.text(f.name in shared or f.name in named) if isinstance(f, Function) else f))


main()
