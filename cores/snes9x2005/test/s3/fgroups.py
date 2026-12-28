#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# test/s3/fgroups.py DIR_A DIR_B [KEY...]
#   Per-ROM, per-function-group comparison of two test/fprof.sh table
#   directories ($OUT/snes/fprof[-insn]/<name>), for patch 0005.  Inlining
#   differs between the builds (0001+0002 has the WRITE_4PIXELS16_* writers
#   out of line and the Mode 7 renderers inlined into RenderScreen; 0005
#   inlines the writers into the renderers, and S3DrawTile16Run does the
#   work of DrawTile16 calls), so the functions are compared in groups that
#   hold the same work in both builds (GROUPS below; "mode7" is RenderScreen
#   with the Mode 7 renderers, as those are inlined into it in 0001+0002).
#   A group that costs more in B is marked WORSE.  Prints, per ROM, per
#   group: modelled cycles per
#   frame A -> B, ratio, insns and D-misses per frame; then the per-group
#   totals over all ROMs.  A group that is absent from both builds for a ROM
#   is not printed.  KEYs (file names without .txt) select ROMs; default:
#   the ROMs in both directories.
import os
import re
import sys

GROUPS = [
    ("bg-tiles", r"(DrawTile16|DrawTile16_full|S3DrawTile16Run|WRITE_4PIXELS16|WRITE_4PIXELS16_FLIPPED)"),
    ("bg-clipped", r"DrawClippedTile16(_full)?"),
    ("bg-math", r"(DrawTile16|DrawClippedTile16)(Add|Add1_2|Sub|Sub1_2|FixedAdd1_2|FixedSub1_2)(_full)?"
                r"|WRITE_4PIXELS16(_FLIPPED)?_(ADD|ADD1_2|SUB|SUB1_2|ADDF1_2|SUBF1_2)"),
    ("DrawBackground", r"DrawBackground"),
    ("screen+backdrop", r"S9xUpdateScreenRange|sf_backdrop_\w+(\.part\.\d+)?|sf_fill32"),
    ("mode7", r"RenderScreen|DrawBGMode7Background16\w*"),
    ("TOTAL", None),
]


def load(path):
    t = {}
    for ln in open(path):
        if ln.startswith("#"):
            continue
        f = ln.split()
        if len(f) == 5:
            t[f[0]] = tuple(float(x) for x in f[1:])  # insns dmiss imiss cycles
    return t


def group(t, rx):
    s = [0.0, 0.0, 0.0, 0.0]
    names = []
    for k, v in t.items():
        if rx is None or re.fullmatch(rx, k):
            names.append(k)
            for i in range(4):
                s[i] += v[i]
    return s, names


def main():
    a, b = sys.argv[1], sys.argv[2]
    keys = sys.argv[3:] or sorted(
        k[:-4] for k in os.listdir(a) if k.endswith(".txt") and os.path.exists(os.path.join(b, k)))
    tot = {g: [0.0, 0.0] for g, _ in GROUPS}
    worse = 0
    print("# %s -> %s: per frame, cycles = 2.6 insns + 147 dmiss + 25 imiss" % (a, b))
    for k in keys:
        ta, tb = load(os.path.join(a, k + ".txt")), load(os.path.join(b, k + ".txt"))
        print("## %s" % k)
        for g, rx in GROUPS:
            (sa, na), (sb, nb) = group(ta, rx), group(tb, rx)
            if sa[3] == 0 and sb[3] == 0:
                continue
            tot[g][0] += sa[3]
            tot[g][1] += sb[3]
            r = sb[3] / sa[3] if sa[3] else float("inf")
            flag = "" if sb[3] <= sa[3] else "  WORSE"
            if flag:
                worse += 1
            print("%-16s cyc %11.0f -> %11.0f (%.4f)  ins %10.0f -> %10.0f  dmiss %8.1f -> %8.1f%s"
                  % (g, sa[3], sb[3], r, sa[0], sb[0], sa[1], sb[1], flag))
    print("## all ROMs")
    for g, _ in GROUPS:
        sa, sb = tot[g]
        if sa or sb:
            print("%-16s cyc %12.0f -> %12.0f (%.4f)" % (g, sa, sb, sb / sa if sa else float("inf")))
    print("groups worse: %d" % worse)


main()
