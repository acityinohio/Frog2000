#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""cut.py < IN.s > OUT.s: cuts the functions that gcc wrote (-S -ffunction-sections) into pieces that can lie anywhere.

A large function has a few places that are needed all the time, and between them much that is not.  After a jump that is
always taken nothing runs on into what comes next, so there a new piece can begin: it gets a section of its own,
.text.NAME.1, .text.NAME.2 and so on, and order.py puts each where places.txt wants it.  Not one instruction changes.
"""
import re
import sys

LEAST = 16      # instructions in a piece, but for the last one of a function

text = sys.stdin.read()
halves = set(re.findall(r"%lo\((\S+?)\)", text)) | set(re.findall(r"^(\w+):", text, re.M)) - set(re.findall(r"^\t\.globl\t(\S+)", text, re.M))
out, name, piece, count, jump = [], None, 0, 0, False
alone = {}      # an address in two halves: the assembler wants to see the second one in the same section


def end():
    """what never runs, but shows the assembler the other half"""
    out.extend(f"\taddiu\t$0,$0,%lo({s})" for s in alone)
    alone.clear()


def cut():
    """a new piece of the function begins"""
    global piece, count, due
    piece, count, due = piece + 1, 0, False
    return f'\t.section\t.text.{name}.{piece},"ax",@progbits'


due, fixed, table, ended = False, False, False, False
for l in text.split("\n"):
    word = l.split("#")[0].split()
    if len(word) > 1 and word[0] == ".ent":
        name, piece, count, jump, due, fixed, table, ended = word[1], 0, 0, False, False, False, False, False
    elif name and word:
        code = re.match(r"[a-z]", word[0])
        if word[0] == ".end":
            end()
            name = None
            if ended:
                continue
        elif word[0] == ".section" and word[1].startswith(".rodata"):       # a table of jumps
            table = True
        elif word[0] == ".section" and word[1].split(",")[0] == f".text.{name}":
            table = False
            l = cut() if due else l.replace(f".text.{name}", f".text.{name}.{piece}") if piece else l
        elif word[0] == ".set" and word[1] in ("reorder", "noreorder"):
            fixed = word[1] == "noreorder"
        elif due and not table and (code or word[0].startswith("$")):
            out.append(cut())
        if code and name:
            count += 1
            for kind, s in re.findall(r"%(got|lo)\((\S+?)\)", l):
                if kind == "lo":
                    alone.pop(s, None)
                elif s in halves:
                    alone[s] = 1
            if jump:                    # this one runs before the jump; what is behind it is reached only by its label
                out.append(l)
                end()
                jump, due = False, count >= LEAST
                if due and not ended:   # the assembler writes down how long the function is: only its first piece
                    out.append(f"\t.end\t{name}")
                    ended = True
                continue
            jump = word[0] in ("b", "j", "jr") and fixed
    if word and word[0] == ".size" and ended:
        continue
    out.append(l)
print("\n".join(out))
