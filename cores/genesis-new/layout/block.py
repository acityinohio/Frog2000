#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""block.py NAME PLACES < IN.S > OUT.S: puts the pieces of a processor's assembly (cpu_mips.py, z80_mips.py) where
PLACES wants them, modulo 8 KiB, one way of the instruction cache.  What a processor needs is one block: its tables
hold the distances from one place in it, the middle, so no piece may be further than 32 KiB away from there.

A piece begins at a label behind a jump that is always taken, for nothing runs on into it.  Tables with a place for
each operation byte stay whole.  PLACES has lines "NAME:PIECE PLACE", PLACE in units of 16 bytes; "PIECE+PIECE" are
two or more that lie one behind the other without a gap, because they are needed together.  The table is
"NAME.table:z80_table".  What is not there fills the gaps.  Not one instruction changes.
"""
import re
import sys

WAY, HALF = 512, 2048                   # in units of 16 bytes: 8 KiB, 32 KiB
LEAST = 8                               # instructions in a piece that has no name of its own
# first: where the pieces begin; middle: the label that the distances count from; table: what stays whole there;
# most: so many pieces find room at one place; step: what wants to lie at a round address; keep: labels that stay
# behind what is in front of them
Z80 = dict(first="\t.p2align 6", middle="z80_table", table="z80_table", most=3, step={"z80_table": 32, "jr_taken": 4},
           keep=("next_f",))
BLOCKS = {
    "cpu_mips": dict(first="cpu_mips_code:", middle="cpu_mips_code", table=None, most=6, step={}, keep=()),
    "z80_mips": Z80,
    "z80_small": Z80,
}


def instruction(l):
    return re.match(r"\t[a-z]", l) is not None


def size(ls):
    return 4 * sum(map(instruction, ls))


def split(name, lines, keep):
    """the lines as [name, lines] of each piece"""
    crossed, seen = set(), {}           # no cut between "1f" and "1:"
    for i, l in enumerate(lines):
        if m := re.match(r"(\d):", l):
            for k in range(seen.pop(m[1] + "f", i) + 1, i + 1):
                crossed.add(k)
            seen[m[1]] = i
        for n, way in re.findall(r"\b(\d)([fb])\b", l.split("/*")[0]) if instruction(l) else ():
            if way == "f":
                seen.setdefault(n + way, i)
            else:
                crossed.update(range(seen[n] + 1, i + 1))
    pieces, jump, own, k = [[None, []]], 0, None, 0
    for i, l in enumerate(lines):
        label = re.match(r"([.\w]+):", l)
        if jump == 2 and label and i not in crossed and label[1] not in keep:
            named = not label[1].startswith(".L") and not label[1].isdigit()
            if named or size(pieces[-1][1]) >= 4 * LEAST:
                pieces.append([label[1] if named else None, []])
                k = 0 if named else k + 1
        if label and not label[1].startswith(".L") and not label[1].isdigit():
            own = pieces[-1][0] = pieces[-1][0] or label[1]
        elif pieces[-1][0] is None and own:
            pieces[-1][0] = f"{own}.{k}"
        if instruction(l):
            jump = 2 if jump == 1 else 1 if re.match(r"\t(b|j|jr)\s", l) else 0
        if not re.match(r"\t\.(ent|end|type|p2align)\b", l):
            pieces[-1][1].append(l)
    for n, ls in pieces:
        code = [l for l in ls if instruction(l)]
        while code and code[-1].split()[0] == "nop" and len(code) > 2:
            code.pop()
        if not any(re.match(r"\t(b|j|jr)\s", l) for l in code[-2:]):
            sys.exit(f"block.py: {name}:{n} runs on into what comes next")
    return pieces


def main():
    name, places = sys.argv[1:]
    how, text = BLOCKS[name], sys.stdin.read().split("\n")
    want = {}                           # names of pieces, with + between them -> place
    for l in open(places):
        if l.split(":")[0] in (name, name + ".table"):
            n, at = l.split(":")[1].split()
            want[n] = int(at) % WAY
    begin = text.index(how["first"])
    end = next((i for i in range(begin, len(text)) if re.match(r"\t\.(data|section)\b", text[i])), len(text))
    head, tail = text[:begin], text[end:]
    table = []
    if how["table"]:
        k = head.index(how["table"] + ":")
        head, table = head[:k], head[k:]
    at, free = {}, [True] * (2 * HALF)

    def put(n, units, p):
        at[n] = p
        free[p:p + units] = [False] * units

    units = {}
    if table:                           # numbers behind it are a part of it
        bytes_ = size(table) + sum(len(l.split(",")) for l in table if l.startswith("\t.byte"))
        units[how["table"]] = (bytes_ + 15) // 16
        put(how["table"], units[how["table"]], HALF + want.get(how["table"], 0) // 32 * 32)
    pieces = dict(split(name, text[begin:end] if table else text[begin + 1:end], how["keep"]))
    groups = []
    for g in [n for n in want if n != how["table"]]:
        if p := [n for n in g.split("+") if n in pieces and not any(n in q for q in groups)]:
            groups.append(p)
            want.setdefault("+".join(p), want[g])
    hot = len(groups)
    groups += [[n] for n in pieces if not any(n in g for g in groups)]
    lost = 0
    for i, g in sorted(enumerate(groups), key=lambda x: (x[0] >= hot, -size(sum((pieces[n] for n in x[1]), [])))):
        n, room = "+".join(g), (size(sum((pieces[n] for n in g), [])) + 15) // 16
        step = how["step"].get(g[0], 1)
        near = sorted(range(0, 2 * HALF - room, step), key=lambda p: abs(p - HALF))
        for some in ([p for p in near if i < hot and p % WAY == want[n]], near):
            p = next((p for p in some if all(free[p:p + room])), None)
            if p is not None:
                break
        else:
            sys.exit(f"block.py: {name}: no room for {n}")
        lost += i < hot and p % WAY != want[n]
        put(n, room, p)
    start = min(at.values()) // WAY * WAY
    base = at[how["table"]] if table else HALF
    out = [l for l in head if not l.startswith("\t.ent")]
    out += [f'\t.section .text.{name},"ax",@progbits', "\t.p2align 13", f"{name}_begin:"]
    if not table:
        out += [f"{how['middle']} = {name}_begin + {16 * (base - start)}"]
    for n in sorted(at, key=at.get):
        out.append(f"\t.org {name}_begin + {16 * (at[n] - start)}")
        for one in [n] if n == how["table"] else n.split("+"):
            out += [f"\t.type {name}.{one}, @function", f"{name}.{one}:"]
            out += table if n == how["table"] else pieces[one]
            out += [f"\t.size {name}.{one}, . - {name}.{one}"]
    print("\n".join(out + tail))
    used = [p + n for p, n in ((at[n], len(free)) for n in at)]
    print(f"{name}: {len(pieces)} pieces, {hot} of {len(groups)} have a place, {lost} found no room at theirs; "
          f"{16 * (max(i for i, f in enumerate(free) if not f) + 1 - start)} bytes", file=sys.stderr)


if __name__ == "__main__":
    main()
