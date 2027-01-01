#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""shared.py NAME [ARGUMENT...]: a script of cores/frog2000-snes/layout for this core.  Where one has the names of that
core built in, CHANGES says what takes their place.  A Python script runs, of another file the changed text comes
out."""
import os
import sys

sys.dont_write_bytecode = True
from block import BLOCKS        # noqa: E402

CHANGES = {
    "near.py": [
        # small variables (up to 300 bytes, zeros at the beginning) that several files share
        ('ELSEWHERE = {"snes_block", "chip"}', 'ELSEWHERE = {"cart", "vdp_news", "md_fine", "md_trace", "md_trace_z80",'
         ' "md_blind", "md_width", "md_lines", "md_rgb", "md_sounds"}'),
        ("sltiu mul clz ", "sltiu mul clz clo "),
        # what is stored on the stack for nobody: also in a function that hands over more than four values
        ("own_stack = self.args == 16 and", "own_stack = self.args < 99 and"),
        ("int(x.memory[1]) >= 16}", "int(x.memory[1]) >= self.args}"),
    ],
    "cut.py": [
        ("LEAST = 16 ", "LEAST = 6 "),          # pack.py puts small pieces together again
    ],
    "order.py": [
        ('if ".text.cpu_mips" in size:', f"if set({['.text.' + b for b in BLOCKS]}) & size.keys():"),
        # the functions in C count on $28, which makes the ways of near.py so short
        ("    for part in text.split(", """    kept = [set(re.findall(rf"\\t{w}\\tgp,(\\d+\\(sp\\))", text))
            for w in ("sw", "lw")]
    if o.endswith("_S.o") and re.search(r"\\t(?!sw)\\S+\\tgp,", text) and not kept[0] & kept[1]:
        sys.exit(f"order.py: {o.split('/')[-1]} changes $28 and does not bring it back")
    for part in text.split("""),
        # pieces that lie one behind the other, "OBJECT:.text.A+.text.B".  And a program that is not
        # position independent gets 16 bytes more in front of a function that it calls
        ("    size = {m[1]: (int(m[2], 16) + 15) // 16 for m in",
         """    bytes_ = {m[1]: int(m[2], 16) + 16 * m[1].startswith(".text.retro_") for m in"""),
        ("    own[obj] = [", """    size = {}
    for w in [w for w in want if w.startswith(obj + ":.text.")]:
        if parts := [n for n in w[len(obj) + 1:].split("+") if n in bytes_]:
            size["+".join(parts)] = (sum(bytes_.pop(n) for n in parts) + 15) // 16
            want[f"{obj}:{'+'.join(parts)}"] = want[w]
    size |= {n: (b + 15) // 16 for n, b in bytes_.items()}
    own[obj] = ["""),
        ('{at[n] * 16};\\n  *{obj}.o({n})")',
         '{at[n] * 16};", *(f"  *{obj}.o({m})" for m in n.split("+")), sep="\\n")'),
        # data.py does this
        ('for kind in ("sbss", "bss"):', "for kind in ():"),
    ],
    "place.c": [
        # two more numbers in each line: the piece can only lie at each Nth place, and so many of its object
        # at the same one
        ("uint32_t at, size, place;", "uint32_t at, size, place, step;"),
        ("static int crowds;", "static int crowds, room;"),
        ('fscanf(f, "%x %x %79s", &a, &b, name) == 3',
         'fscanf(f, "%x %x %79s %u %d", &a, &b, name, &fn[fns].step, &room) == 5'),
        ('int tables = !strncmp(name, "cpu_mips:", 9), n =', "int tables = 0, n ="),
        ("most = tables ? TABLES : OBJECTS;", "most = room;"),
        ("if (!fits(f, p, 1))", "if (p % f->step || !fits(f, p, 1))"),
    ],
}
name, folder = sys.argv[1], os.path.dirname(os.path.abspath(__file__))
path = os.path.normpath(os.path.join(folder, "../../frog2000-snes/layout", name))
with open(path) as f:
    text = f.read()
for old, new in CHANGES.get(name, []):
    if text.count(old) != 1:
        sys.exit(f"shared.py: {name} has changed: {old}")
    text = text.replace(old, new)
if name.endswith(".py"):
    sys.argv = [path] + sys.argv[2:]
    exec(compile(text, path, "exec"), {"__name__": "__main__", "__file__": path})
else:
    sys.stdout.write(text)
