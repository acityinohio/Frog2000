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
        ("self.next[i] += [labels[p] for p in self.places]", """if not self.places:
                        raise Odd("a jump without a table")
                    self.next[i] += [labels[p] for p in self.places]"""),
        # what is stored on the stack for nobody: also in a function that hands over more than four values
        # (but not in one that ends with a call: that function may find something there)
        ("own_stack = self.args == 16 and", 'own_stack = self.args < 99 and not any(x.op == "jr" and x.args == ["$25"] or'
         ' x.op == "b" and not x.args[0].startswith("$L") for x in self.ins) and'),
        ("int(x.memory[1]) >= 16}", "int(x.memory[1]) >= self.args}"),
        # a weak function: others can call it, and it may be another one that they get
        ("if f.odd:", 'if f.odd or "\\t.weak\\t" + now[0] in lines:'),
        ('raise Odd("#APP")', 'raise Odd("#APP" if f.odd else "weak")'),
        # gcc's own copies of a function have a point in their names, "x.constprop.0"
        ('re.findall(r"\\.word\\t(\\w+)"', 're.findall(r"\\.word\\t([\\w.]+)"'),
        ('re.findall(r"%(?:got|call16)\\((\\w+)\\)"', 're.findall(r"%(?:got|call16)\\(([\\w.]+)\\)"'),
        ('re.findall(r"%got\\((\\w+)\\)"', 're.findall(r"%got\\(([\\w.]+)\\)"'),
        # a register that is only kept and brought back: always at one place, else it carries something from one to another
        ("if mine and all(", "if mine and len({str(x.args) for x in mine}) == 1 and all("),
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
        # the numbers of the lines get 32 bits: a hundred scenes read more than 65535 different ones
        ("#define MOST 65535", "#define MOST 262143"),
        ("#define NOBODY 65535", "#define NOBODY 0xffffffff\n#define uint16_t uint32_t"),
        ("2654435761u >> 15;", "2654435761u >> 13;"),
        ("(h + 1) & 0x1ffff;", "(h + 1) & 0x7ffff;"),
        ("key[1 << 17], moments;", "key[1 << 19], moments;"),
        ("of_key[1 << 17];", "of_key[1 << 19];"),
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
