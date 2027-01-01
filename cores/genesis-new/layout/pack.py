#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""pack.py pack MAP NM READELF BEGIN DIR: for train.sh, between trace.c and place.c of cores/frog2000-snes.

It takes the pieces of the core out of a finished program (the map that the linker wrote, "nm -n -S", and "readelf -SW" of the
archive) and what ran of them in
DIR/train-*.code and DIR/outside-*.code, and finds pieces that are better put together: a piece ends in the middle of a line of 16
bytes as a rule, and if another one goes on there that is needed at the same time, a line less has to come into the cache.
Then it writes for place.c

  DIR/code.sections, DIR/data.sections   a line "ADDRESS SIZE NAME STEP MOST" for each piece and each block of data, see shared.py;
                           NAME is OBJECT:NUMBER, and "other" stays where it is
  DIR/*.lines              which lines of code were needed, as if the pieces that go together did lie together already
  DIR/names                the number of each and its name in places.txt, "OBJECT:PIECE" or "OBJECT:PIECE+PIECE"
  DIR/begin.names          where they are to begin, out of BEGIN, a places.txt

pack.py names DIR PLACES...: what place.c found, with the names, as lines for places.txt
"""
import collections
import glob
import re
import sys

import numpy as np

from block import BLOCKS                        # their pieces have names in the program
MANY = 12                                       # so many of an object in C can lie at one place: order.py keeps them within 120 KiB
FAR = 0x10000000                                # here the pieces lie for place.c
TURN = 12000                                    # straight pieces of code: in such a time the cache is filled about twice
TOGETHER = 8                                    # pieces, at most


def sections(map_, nm, elf):
    """(address, size, name, step, most) of the code, and of the data"""
    steps, text = {}, open(elf).read()
    for o in text.split("\nFile: ")[1:]:
        for m in re.finditer(r"\] (\.(?:bss|data)\S*) .* (\d+)$", o, re.M):
            steps[f"{o[o.index('(') + 1:o.index('.o)')]}:{m[1]}"] = max(1, int(m[2]) // 16)
    text = open(map_).read()
    text = text[text.index("Linker script and memory map"):]
    code, data, small, where = [], [], [], r"\s+0x(\w+)\s+0x(\w+)\s+\S*?genesis-new\S*\.a\((\w+)\.o\)$"
    for m in re.finditer(r"^ (\.text\S*)" + where, text, re.M):
        if int(m[3], 16) and m[1].removeprefix(".text.") not in BLOCKS:
            code.append((int(m[2], 16), int(m[3], 16), m[4] + ":" + m[1], 1, MANY))
    for m in re.finditer(r"^ (\.(s?bss|data)\S*)" + where, text, re.M):
        at, n = int(m[3], 16), int(m[4], 16)
        if m[2] == "sbss" and n:
            small.append((at, at + n))
        elif n >= 256:
            name = m[5] + ":" + m[1]
            data.append((at, n, re.sub(r"\.\d+$", "", name), steps[name], 1 << 20))
    if small:                                   # all together
        at = min(small)[0] // 16 * 16
        data.append((at, max(e for _, e in small) - at, "small:.sbss", 1, 1 << 20))
    mine = [r[:2] for r in code]
    for l in open(nm):
        p = l.split()
        if len(p) != 4 or p[2] not in "tT" or not int(p[1], 16):
            continue
        at, size, (block, _, piece) = int(p[0], 16), int(p[1], 16), p[3].partition(".")
        if block in BLOCKS and piece:
            how, name, most = BLOCKS[block], f"{block}:{piece}", BLOCKS[block]["most"]
            if piece == how["table"]:
                name, most = f"{block}.table:{piece}", 1 << 20
            code.append((at, size, name, how["step"].get(piece, 1), most))
        elif block not in BLOCKS and not any(a <= at < a + n for a, n in mine):
            code.append((at, size, "other:" + p[3], 1, 1 << 20))
    return sorted(code), sorted(data)


class Pieces:
    """the pieces that ran, and when"""

    def __init__(self, code, traces):
        self.code, self.traces = code, traces
        self.kinds = np.unique(np.concatenate([np.unique(t) for t in traces.values()]))
        self.kinds = self.kinds[self.kinds != 0xffffffff]
        at, self.size = (self.kinds & 0x7fffff).astype(np.int64) * 4, (self.kinds >> 23).astype(np.int64) * 4
        begin, n = np.array([r[0] for r in code]), np.array([r[1] for r in code])
        self.piece = np.searchsorted(begin, at, side="right") - 1
        self.at, self.off = at, at - begin[self.piece]
        known = (self.piece >= 0) & (self.off < n[self.piece])
        known &= ~np.array([r[2].startswith("other:") for r in code])[self.piece]
        self.piece[~known] = -1

    def together(self):
        """lists of pieces"""
        pairs, turns = [], 0
        for name, t in self.traces.items():
            if name.startswith("train"):
                t = np.searchsorted(self.kinds, t[t != 0xffffffff])
                pairs.append(np.unique((np.arange(len(t)) // TURN + turns) * len(self.kinds) + t))
                turns += len(t) // TURN + 1
        pairs = np.concatenate(pairs)
        turn, kind = pairs // len(self.kinds), pairs % len(self.kinds)
        turn, kind = turn[self.piece[kind] >= 0], kind[self.piece[kind] >= 0]
        ran, piece = np.unique(self.piece[kind], return_inverse=True)
        size = np.array([self.code[p][1] for p in ran])
        count = len(ran)
        lines, first, last = [], [], []         # for each begin of a piece in a line, 0, 4, 8 and 12 bytes behind its begin
        for r in range(0, 16, 4):
            a, b = (self.off[kind] + r) // 16, (self.off[kind] + self.size[kind] + r - 4) // 16
            key = np.unique(np.concatenate([(turn * count + piece)[b - a >= k] * 4096 + (a + k)[b - a >= k]
                                            for k in range((b - a).max() + 1)]))
            lines.append(np.bincount((key >> 12) % count, minlength=count))
            for l, hit in ((first, a == 0), (last, b == (size[piece] + r - 4) // 16)):
                m = np.zeros((turns, count), np.float32)
                m[turn[hit], piece[hit]] = 1
                l.append(m)
        names = [self.code[p][2] for p in ran]
        objects = np.array([n.split(":")[0] for n in names])
        alone = np.array([self.code[p][3] > 1 or ".text.retro_" in n for p, n in zip(ran, names)])      # see order.py in shared.py
        bundle, end, tail = [[i] for i in range(count)], size.copy(), last[0].copy()
        gain = np.zeros((count, count), np.float32)

        def look(some):
            """what is won if each other piece goes behind these"""
            for r in range(1, 4):
                if len(i := some[end[some] % 16 == 4 * r]):
                    gain[i] = tail[:, i].T @ first[r] + (lines[0] - lines[r])
                    gain[i] *= (objects[i][:, None] == objects[None]) & ~alone[None]
            gain[some, some] = 0
            gain[some[end[some] % 16 == 0]] = 0

        for i in range(0, count, 256):
            look(np.arange(i, min(i + 256, count)))
        gain[:, alone] = 0
        won, before = 0, sum(lines[0])
        while True:
            a, b = divmod(int(gain.argmax()), count)
            if gain[a, b] < turns / 500:
                break
            won += gain[a, b]
            r = end[a] % 16
            inside = r + size[b] <= 16
            tail[:, a] = np.maximum(tail[:, a] * inside, last[r // 4][:, b])
            end[a] += size[b]
            bundle[a].append(b)
            bundle[b] = None
            gain[b], gain[:, b], gain[:, a] = 0, 0, 0   # b is in it, and a has something behind it
            gain[a] = 0
            if len(bundle[a]) < TOGETHER:
                look(np.array([a]))
                gain[a, [i for i, x in enumerate(bundle) if x is None or len(x) > 1]] = 0
        print(f"{sum(len(x) > 1 for x in bundle if x)} times two or more pieces go together, {100 * won / before:.1f} of 100 lines less",
              file=sys.stderr)
        out = [[int(ran[i]) for i in x] for x in bundle if x]
        ran = set(ran.tolist())
        return out + [[p] for p, r in enumerate(self.code) if p not in ran and not r[2].startswith("other:")]

    def lines(self, new, trace):
        """the lines of a trace, with the pieces at their new addresses"""
        at = np.where(self.piece >= 0, new[self.piece] + self.off, self.at)
        first, n = at >> 4, ((at + self.size - 4) >> 4) - (at >> 4) + 1
        t = np.searchsorted(self.kinds, trace[trace != 0xffffffff])
        n = n[t]
        out = np.repeat(first[t] - np.concatenate([[0], np.cumsum(n)[:-1]]), n) + np.arange(n.sum())
        return out[np.concatenate([[True], out[1:] != out[:-1]])].astype(np.uint32)


def main():
    map_, nm, elf, begin, folder = sys.argv[2:]
    code, data = sections(map_, nm, elf)
    traces = {f.split("/")[-1].removesuffix(".code"): np.fromfile(f, np.uint32) for f in sorted(glob.glob(folder + "/*.code"))}
    pieces = Pieces(code, traces)
    new, at = np.array([r[0] for r in code]), FAR
    rows, names, number = [r for r in code if r[2].startswith("other:")], {}, collections.Counter()
    want = dict(l.split() for l in open(begin) if l.strip())
    first = {p: k for k in want for p in [k.split("+")[0]]}     # a piece that stands at the beginning

    def add(row, name):
        object_ = name.split(":")[0]
        short = f"{object_}:{number[object_]}"
        number[object_] += 1
        names[short] = name
        return row[:2] + (short,) + row[3:]

    for g in pieces.together():
        size = 0
        for p in g:
            new[p] = at + size
            size += code[p][1]
        name = "+".join([code[g[0]][2]] + [code[p][2].split(":", 1)[1] for p in g[1:]])
        rows.append(add((at, size, "") + code[g[0]][3:], name))
        at += (size + 15) // 16 * 16
    with open(folder + "/code.sections", "w") as f:
        f.writelines("%x %x %s %d %d\n" % r for r in rows)
    with open(folder + "/data.sections", "w") as f:
        f.writelines("%x %x %s %d %d\n" % add(r, r[2]) for r in data)
    for n, t in traces.items():
        pieces.lines(new, t).tofile(f"{folder}/{n}.lines")
    with open(folder + "/names", "w") as f:
        f.writelines(f"{k} {n}\n" for k, n in names.items())
    with open(folder + "/begin.names", "w") as f:
        for k, n in names.items():
            if p := want.get(n) or want.get(first.get(n.split("+")[0], "")):
                f.write(f"{k} {p}\n")


def found():
    names = dict(l.split() for l in open(sys.argv[2] + "/names"))
    print("\n".join(sorted(f"{names[k]} {p}" for f in sys.argv[3:] for k, p in map(str.split, open(f)))))


{"pack": main, "names": found}[sys.argv[1]]()
