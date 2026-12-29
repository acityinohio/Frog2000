#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/dsp1.py [--present] FILE CORE...: does another core give the same answers?

FILE holds questions to a DSP-1 with the answers of chips/dsp1.c ("dsp1-test ask" writes it).  They are asked again by a small
program of ours for the 65816, which looks at the status before each byte.  CORE is the command that runs it: test/dsp1_ask.c
with that core.  The present core is run, never read.

--present: that core is the present one, whose second number of 0E is not compared.  It contradicts its own 06 and 0A and the
manual there (chips/dsp1.c, target()).
"""
import os
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ANSWERS = 0x2000                # they begin at 7E:2000
ROOM = 0x20000 - ANSWERS


def program(jobs):
    """a cartridge that does these jobs: (bytes to write, number of bytes to read)"""
    hexa = bytes.fromhex
    script = b"".join(bytes([len(w)]) + w + bytes([r]) for w, r in jobs) + b"\0"
    c = bytearray(hexa("78 18 fb e2 20 c2 10"           # SEI CLC XCE SEP #20 REP #10
                       "9c 00 42 a9 80 8d 00 21"        # no interrupts, no picture
                       "9c 81 21 a9 20 8d 82 21 9c 83 21"       # 2181-3: 7E:2000
                       "64 10 64 11 a9 01 85 12 a0 00 80"))     # the script: 10-12 = 010000, Y = 8000
    get = hexa("b7 10 c8 d0 05 e6 12 a0 00 80 85 20 a5 20")     # LDA [10],Y  INY  BNE +5  INC 12  LDY #8000  STA 20  LDA 20

    def back(to):
        c.append((to - len(c) - 1) & 255)

    job = len(c)
    c += get + b"\xf0"                                  # BEQ: the end
    end = len(c)
    c += b"\0"
    one = len(c)
    c += hexa("af 00 c0 30 10 fa")                      # LDA 30C000  BPL: wait
    c += get[:10] + hexa("8f 00 80 30 c6 20 d0")        # STA 308000  DEC 20  BNE
    back(one)
    c += get + b"\xf0"
    back(job)
    one = len(c)
    c += hexa("af 00 c0 30 10 fa af 00 80 30 8d 80 21 c6 20 d0")
    back(one)
    c += b"\x80"
    back(job)
    c[end] = len(c) - end - 1
    c += hexa("a9 a5 85 30 80 fe")                      # 7E:0030 = A5, and stop
    rom = bytearray(b"\xff" * 0x8000)
    rom[:len(c)] = c
    rom += script
    size = 0x8000
    while size < len(rom):
        size *= 2
    assert size <= 0x100000
    rom += b"\xff" * (size - len(rom))
    rom[0x7fc0:0x7fd5] = b"FROG ASKS THE CHIP".ljust(21)
    rom[0x7fd5:0x7fdc] = bytes([0x20, 0x03, size.bit_length() - 11, 0, 1, 0, 0])
    rom[0x7ffc:0x7ffe] = b"\x00\x80"
    rom[0x7fdc:0x7fe0] = b"\xff\xff\0\0"
    total = sum(rom) & 0xffff
    rom[0x7fdc:0x7fe0] = struct.pack("<HH", total ^ 0xffff, total)
    return bytes(rom)


def answers(core, jobs):
    with tempfile.NamedTemporaryFile(suffix=".sfc") as f:
        f.write(program(jobs))
        f.flush()
        p = subprocess.run([*core, f.name, "4000"], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if p.returncode:
        sys.exit(f"  WRONG: the program does not come to its end ({p.returncode}) {p.stderr[-200:].decode(errors='replace')}")
    out, at = [], ANSWERS
    for _, n in jobs:
        out.append(p.stdout[at:at + n])
        at += n
    return out


def main():
    present = sys.argv[1] == "--present"
    data, core = open(sys.argv[1 + present], "rb").read(), sys.argv[2 + present:]
    parts, jobs, want, keep, i = [], [], [], {}, 0
    read = 0
    while i < len(data):
        c, n, k = data[i:i + 3]
        i += 3
        asked, given = data[i:i + 2 * n], data[i + 2 * n:i + 2 * (n + k)]
        i += 2 * (n + k)
        if read + len(given) + 100 > ROOM or sum(len(w) + 2 for w, _ in jobs) > 0xf0000:
            parts.append((jobs, want))
            # the chip in the next cartridge knows nothing: its matrices and its view again
            jobs, want, read = list(keep.values()), [None] * len(keep), 8
        job = (bytes([c]) + asked, len(given))
        if c & 15 in (1, 2, 5):
            keep[2 if c & 15 == 2 else c >> 4 & 3 if c >> 4 < 3 else 0, c & 15 == 2] = job
        jobs.append(job)
        want.append(given)
        read += len(given)
        if c & 15 == 10:                # the end of the lines: four numbers written instead of read
            jobs.append((bytes([0, 0x80] * 4), 0))
            want.append(b"")
    parts.append((jobs, want))
    asked = wrong = 0
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        for (jobs, want), got in zip(parts, pool.map(lambda p: answers(core, p[0]), parts)):
            for (w, _), a, b in zip(jobs, want, got):
                asked += bool(a)
                if present and a and w[0] & 15 == 14:
                    a, b = a[:2], b[:2]
                if a is not None and a != b:
                    wrong += 1
                    if wrong <= 8:
                        n = [struct.unpack(f"<{len(x) // 2}h", x) for x in (w[1:], a, b)]
                        print(f"  WRONG command {w[0]:02x} {n[0]}: chips/dsp1.c {n[1]}, the other {n[2]}")
    print(f"{asked} questions, {wrong} answers not the same")
    return wrong != 0 or not asked


sys.exit(main())
