#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 2 (docs/design.md §9.4): every system's game list, art loaded and missing.

/rom/<sys>/ holds one homebrew ROM per system; gb, nes and snes also get
generated box art (test/qemu/common.make_art, no third-party art).
For each system: open it from SYSTEMS, wait for
"frog2000: screen=games sys=<id> sel=0 key=<key> art=<...>", let the art
settle, screenshot, go back with B.  Art systems must reach art=loaded and
show the art pixels in the 144x192 slot at (172,26); the others report
art=missing (after art=pending while a file whose name is not a known
title is CRC-checked against the card's title databases) and draw the name panel there.  Needs
the real launcher.
Artefacts: $OUT/test/s02-lists/{<sys>.png,sheet.png}
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

ART = ("gb", "nes", "snes")
SLOT = (172, 26, 172 + 144, 26 + 192)


def body(sc):
    C.need_real_launcher()
    img = C.image("s02-lists", [C.sd_tree(), C.debug_overlay(), C.rom_overlay(art_for=ART)])
    m = sc.machine(img, C.ASD)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    shots, slot = [], {}
    for s in C.SYSTEMS:
        g = C.open_system(sc, m, s)
        key = os.path.splitext(os.path.basename(C.ROM_FOR[s]))[0]
        sc.check(g.group(2) == "0" and g.group(3) == key, "%s list opens on %s (%s)" % (s, key, g.text))
        state = g.group(4)
        if s in ART and state != "loaded":
            g2 = C.wait_or_fail(m, r'frog2000: screen=games sys=%s sel=0 key="%s" art=loaded' % (s, key),
                                C.STEP_TIMEOUT)
            state = g2.group(0).rsplit("=", 1)[1]
        elif s not in ART and state == "pending":
            # The card's title databases (system/titles) are present: a file
            # whose name is not a known title is CRC-checked in the
            # background first (art=pending, the "checking" icon); with no
            # art pack it then has no art.
            g2 = C.wait_or_fail(m, r'frog2000: screen=games sys=%s sel=0 key="%s" art=missing' % (s, key),
                                C.STEP_TIMEOUT)
            state = "missing"
        m.gsleep(0.6)
        p = m.screendump("%s.png" % s, freeze=True)
        shots.append(p)
        slot[s] = fq.crop_hash(p, SLOT)
        sc.check(state == ("loaded" if s in ART else "missing"), "%s: art=%s" % (s, state))
        mark = m.mark()
        m.press("b")
        C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    sc.check(len({slot[s] for s in ART}) == len(ART), "each art system shows its own art")
    sc.check(not ({slot[s] for s in ART} & {slot[s] for s in C.SYSTEMS if s not in ART}),
             "art slots differ from the missing-art panels")
    fq.contact_sheet(shots, os.path.join(sc.dir, "sheet.png"), cols=3, labels=C.SYSTEMS)
    m.close()
    return "%d lists; art loaded for %s, missing for the rest" % (len(C.SYSTEMS), ",".join(ART))


if __name__ == "__main__":
    C.Scenario("s02-lists", "game lists with and without art").run(body)
