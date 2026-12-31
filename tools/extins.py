#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""tools/extins.py [-v] FILE...: the places in MIPS programs where the console's processor can go wrong.

The processor of the SF2000 has "ins" and "ext", but the instruction right behind one of them can get its result in place of
another register.  T is the register that the ins or ext writes, M the number in its bits 11 to 15, X = (M & 30) | (T & 1).
It happens when the instruction right behind reads X, and does not read T as well, and X was written
  - by one of the two instructions before the ins or ext, if that is no load, or
  - by a load, however far before, that nothing has waited for yet.
The address of a load or store and the register that an ins puts its bits into were never wrong.  All this was measured on a
console (issue 128: 25,920 combinations, and random pieces of code).  QEMU does not do it; tools/qemu-hc15xx does.

This follows the code backwards from each ins and ext, over the jumps that lead there, and forwards over the one it stands
behind.  Where it cannot know, or where nothing was measured, it says "wrong":
  - behind a jump through a register any instruction can come;
  - behind a call, behind syscall (the kernel loads the registers again), and at a place that a table of addresses or a pointer
    in the data leads to, every register can be on its way;
  - that the ins or ext itself reads X does not count as waiting;
  - movz, movn, lwl and lwr keep or mix in what stood in the register that they write: that goes wrong if it is X, does not
    help if it is T, and leaves a load on its way.
But in these cases it says "right" and that is not certain:
  - where nobody is seen to come from, as at the start of a function, $16 to $23 and $30 count as written long ago, because
    they belong to the caller.  The others can be on their way;
  - a place whose address the code works out itself, or takes from a table of distances, is not known to have a jump there:
    only the ways that are seen count, or else it is like the start of a function;
  - a load counts for 128 instructions, longer than a miss of the cache takes (132 ns, 121 cycles: docs/hardware.md);
  - behind an interrupt, which can come anywhere, the kernel has loaded the registers again, too.
Made for finished programs.  In an object (.o) jumps and tables are not filled in yet, so there it sees less.

One line for each place; with -v a line for each file.  Exit 0: none.  1: some.  2: a file that is no MIPS program, or has no
code.
"""
from collections import deque
import struct
import sys

LOADS = (0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x30)
LIKELY = (20, 21, 22, 23)
FAR = 128               # so many instructions back a load is looked for
CALLER = (*range(16, 24), 26, 27, 28, 29, 30)   # a function finds the caller's values in them, the kernel's, or an address


def fields(w):
    return w >> 26, w >> 21 & 31, w >> 16 & 31, w >> 11 & 31, w & 63


def value(w):
    """the registers that an instruction calculates with, stores or jumps by: they can go wrong"""
    op, rs, rt, _, fn = fields(w)
    if op == 0:
        if fn < 4:
            return {rt}
        return set() if fn in (12, 13, 15, 16, 18) else {rs} if fn in (8, 9, 17, 19) else {rs, rt}
    if op in (1, 6, 7, 22, 23) or 8 <= op < 15 or op == 0x1f and fn in (0, 4):
        return {rs}
    if op == 0x1c and fn in (0x20, 0x21):
        return {rs}
    if op in (4, 5, 20, 21, 0x1c):
        return {rs, rt}
    if op == 0x1f:
        return {rt} if fn == 0x20 else set()
    return {rt} if 0x28 <= op < 0x2f or op == 0x38 or op == 16 and rs == 4 else set()          # 16: mtc0


def reads(w):
    """these, its address, and what an ins puts its bits into: if T is one of them, nothing goes wrong"""
    op, rs, rt, _, fn = fields(w)
    r = value(w)
    if op >= 0x20 or op == 0x1f and fn == 4:
        r = r | {rs}
    if op == 0x1f and fn == 4:
        r = r | {rt}
    return r


def keeps(w):
    """the register of which movz, movn, lwl and lwr keep what stood there"""
    op, _, rt, rd, fn = fields(w)
    return {rd} if op == 0 and fn in (10, 11) else {rt} if op in (0x22, 0x26) else set()


def writes(w):
    """the register an instruction writes, or 0"""
    op, _, rt, rd, fn = fields(w)
    if op == 0:
        return 0 if fn in (8, 12, 13, 15, 17, 19) or 24 <= fn < 28 or fn >= 0x30 else rd
    if op == 0x1c:
        return rd if fn in (2, 0x20, 0x21) else 0
    if op == 0x1f:
        return rd if fn == 0x20 else rt
    if op == 3 or op == 1 and rt & 28 == 16:
        return 31
    return rt if 8 <= op < 16 or op in LOADS or op == 0x38 or op == 16 and w >> 21 & 31 == 0 else 0


def jump(a, w):
    """(the places a jump leads to, does the code behind its delay slot run too), or None if w is no jump"""
    op, rs, rt, _, fn = fields(w)
    near = a + 4 + 4 * ((w & 0xffff) - ((w & 0x8000) << 1))
    if op in (2, 3):
        return [(a + 4 & 0xf0000000) | (w & 0x3ffffff) << 2], False
    if op == 0 and fn in (8, 9):
        return [None], False
    if op in (4, 20) and rs == rt or op == 1 and rs == 0 and rt & 13 == 1:       # b, bal
        return [near], False
    if op == 1 and not rt & 12 or op in (4, 5, 6, 7) or op in LIKELY:
        return [near], True
    return None


class Code:
    """the instructions of a file: section and address -> word"""

    def __init__(self, data):
        if data[:4] != b"\x7fELF" or data[4:6] != b"\x01\x01" or struct.unpack_from("<H", data, 18)[0] != 8:
            raise ValueError("no little-endian MIPS program")
        kind, at, number = struct.unpack_from("<H", data, 16)[0], struct.unpack_from("<I", data, 32)[0], struct.unpack_from("<H", data, 48)[0]
        parts = [struct.unpack_from("<10I", data, at + 40 * i) for i in range(number)]
        self.word = {}
        self.open = set()               # jumps whose target the linker still fills in
        self.back = {}                  # place -> the delay slots before it, by a jump
        self.entry = set()              # places that the data name: tables of jumps, pointers to functions
        one = kind != 1                 # not an object: one address is one place
        if one and parts:
            names = data[parts[struct.unpack_from("<H", data, 50)[0]][4]:]
            bases = {0} | {s[3] + 0x7ff0 for s in parts if names[s[0]:s[0] + 5] == b".got\0"}          # tables count from $gp
            for s in parts:
                if s[1] not in (0, 8) and s[2] & 6 == 2:             # in memory, no code, not all zeros
                    self.entry |= {(0, v + g & 0xffffffff) for v, in struct.iter_unpack("<I", data[s[4]:s[4] + (s[5] & ~3)]) for g in bases}
        for n, s in enumerate(parts):
            if s[1] == 1 and s[2] & 4:
                for i, w in enumerate(struct.unpack_from("<%dI" % (s[5] // 4), data, s[4])):
                    self.word[0 if one else n, s[3] + 4 * i] = w
            if s[1] in (4, 9) and not one:
                self.open |= {(s[7], struct.unpack_from("<I", data, s[4] + i)[0]) for i in range(0, s[5], 12 if s[1] == 4 else 8)}
        if not self.word:
            raise ValueError("no code in it")
        for p in self.word:
            for t in self.targets(p) or ():
                if t is not None:
                    self.back.setdefault((p[0], t), []).append((p[0], p[1] + 4))

    def targets(self, p):
        j = jump(p[1], self.word[p])
        return j and ([None] if p in self.open else j[0])

    def behind(self, p):
        """the places that can run right behind p; None: anywhere"""
        n, a = p
        before = (n, a - 4)
        j = jump(a - 4, self.word[before]) if before in self.word else None
        if j is None:
            return [(n, a + 4)]
        also = j[1] or p in self.back or p in self.entry            # not taken, or a jump leads into the delay slot
        return [t if t is None else (n, t) for t in self.targets(before)] + ([(n, a + 4)] if also else [])

    def before(self, p):
        """the places that can run right before p, and whether p stands behind a call"""
        n, a = p
        r = list(self.back.get(p, ()))
        jump_at, slot = (n, a - 8), (n, a - 4)
        w = self.word.get(jump_at, 0)
        j = jump(a - 8, w)
        if j and writes(w):
            return r, True
        if slot in self.word and (j is None or j[1]):
            skips = w >> 26 in LIKELY or w >> 26 == 1 and w >> 17 & 1         # not taken, it leaves out its delay slot
            r.append(jump_at if j and skips else slot)
        if j and (slot in self.back or slot in self.entry) and slot not in r:
            r.append(slot)
        return r, False

    def fresh(self, p, x):
        """how x can be on its way when the ins or ext at p runs: "" not at all"""
        todo, seen = deque([(p, 0, False)]), set()      # the nearest first: each place is seen at its smallest distance
        while todo:
            q, far, waited = todo.popleft()
            if (q, waited) in seen or q not in self.word:
                continue
            seen.add((q, waited))
            w = self.word[q]
            if far:
                if w & 0xfc00003f == 12 and not waited:
                    return "behind a system call"
                load = fields(w)[0] in LOADS
                if writes(w) == x and (load or far <= 2 or x not in keeps(w)):
                    if not waited if load else far <= 2:
                        return "%x %d before" % (q[1], far)
                    continue
                waited = waited or x in reads(w)
            if far == FAR or waited and far >= 2:
                continue
            before, call = self.before(q)
            if call:
                return "behind a call"
            if q in self.entry:
                return "a table or pointer leads to %x" % q[1]
            if x not in CALLER and (not before or any(writes(self.word[n, a - 4]) == 31 for n, a in self.back.get(q, ()) if (n, a - 4) in self.word)):
                return "from outside"
            todo += [(r, far + 1, waited) for r in before]
        return ""

    def places(self):
        """(address, word, X, the word behind it or None) of each place that can go wrong; and how many ins and ext there are"""
        found, n = [], 0
        for p, w in sorted(self.word.items()):
            op, _, t, m, fn = fields(w)
            if op != 0x1f or fn not in (0, 4):
                continue
            n += 1
            x = (m & 30) | (t & 1)
            if x in (0, t):
                continue
            for q in self.behind(p):
                v = self.word.get(q) if q else None
                if v is not None and (x not in value(v) | keeps(v) or t in reads(v)):
                    continue
                why = self.fresh(p, x)
                if why:
                    found.append((p[1], w, x, v, why))
        return found, n


def main(args):
    verbose = "-v" in args
    bad = 0
    for f in [a for a in args if a != "-v"]:
        try:
            with open(f, "rb") as g:
                found, n = Code(g.read()).places()
        except (OSError, ValueError, struct.error) as e:
            print("%s: %s" % (f, e), file=sys.stderr)
            return 2
        for a, w, x, v, why in found:
            print("%s: %x: %08x (%s) can give the next instruction (%s) a wrong $%d (%s)"
                  % (f, a, w, "ins" if w & 63 else "ext", "unknown" if v is None else "%08x" % v, x, why))
        if verbose:
            print("%s: %d ins and ext, %d can go wrong" % (f, n, len(found)))
        bad += len(found)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
