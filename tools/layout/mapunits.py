#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mapunits.py LINK.map > units.txt

Lists the input sections placed in the output .text section of a GNU ld
link map, in address order: "ADDR SIZE SECTION FILE" (FILE is the input
object, "archive.a(member.o)" for archive members).  These are the units a
--section-ordering-file can move."""
import re, sys
lines = open(sys.argv[1]).read().split('\n')
in_text = False
units = []
i = 0
while i < len(lines):
    l = lines[i]
    if re.match(r'^\.text\s', l):
        in_text = True; i += 1; continue
    if in_text and re.match(r'^\.\S', l):
        break                                   # next output section
    if in_text:
        m = re.match(r'^ (\.\S+)\s*$', l)
        if m and i + 1 < len(lines):            # name on its own line
            sec = m.group(1); rest = lines[i + 1].split(); i += 1
        else:
            m = re.match(r'^ (\.\S+)\s+(0x\S+.*)$', l)
            sec, rest = (m.group(1), m.group(2).split()) if m else (None, None)
        if sec and len(rest) >= 3 and rest[0].startswith('0x') and rest[1].startswith('0x'):
            a, s = int(rest[0], 16), int(rest[1], 16)
            if s:
                units.append((a, s, sec, ' '.join(rest[2:])))
    i += 1
for a, s, sec, f in sorted(units):
    print(f'{a:08x} {s:x} {sec} {f}')
