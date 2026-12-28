#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 11 (docs/design.md §9.4): SYSTEMS with every system plus Benchmark:
7 rows of 28 px from y=22 fit, the last ending at y=217 above the button-hint
footer at y=220 (docs/design.md §5.4), and the rows after them scroll in.

ROMs for every system and a /bench/*.fbench file (the Benchmark row
appears when one exists).  Screenshot with the cursor on row 0, move down
to row 6, screenshot again.  The selection bar
moved from row 0 to row 6: the changed pixels must span y 22..217, end
above the footer (y 220), and row 6's band (y 190..217) must change.
Every further Down brings the next row in at the bottom: the bar stays in
row 6's band, the rows above it change, the footer does not.
Needs the development image (os/build.sh --dev), like every test with the
benchmark.  Then the same card in the released image ($OUT/os/bisrv.asd or
FROG2000_RELEASE_ASD): no Benchmark, and the Down after the last
system goes round to the first.
Needs the real launcher.
Artefacts: $OUT/test/s11-systems-fit/{row0,row6,last}.png, release/last.png
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

RELEASE = os.environ.get("FROG2000_RELEASE_ASD", os.path.join(C.OUT, "os/bisrv.asd"))


def released(sc, trees):
    """The same card in the image that players get: no Benchmark."""
    if not os.path.isfile(RELEASE):
        sc.log("no released image (%s): not looked at" % RELEASE)
        return "released image not looked at"
    m = sc.machine(C.image("s11-release", trees), RELEASE, sub="release")
    C.boot_to_launcher(sc, m)
    sels = [C.wait_or_fail(m, C.M_SYSTEMS, 60).group(1)]
    for i in range(len(C.SYSTEMS)):
        if i == len(C.SYSTEMS) - 1:
            m.screendump("last.png", freeze=True)
        mark = m.mark()
        m.press("down")
        sels.append(C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark).group(1))
    sc.log("released image, rows: %s" % sels)
    sc.check(sels == C.SYSTEMS + C.SYSTEMS[:1], "released image: every system and no Benchmark (%s)" % sels)
    m.close()
    return "released image: %d rows, no Benchmark" % len(C.SYSTEMS)


def body(sc):
    C.need_real_launcher()
    C.need_dev_image()
    b = C.overlay("s11-bench")
    C.put(b, "bench/quick.fbench", data="# rows test only\n")
    trees = [C.sd_tree(), C.debug_overlay(), C.rom_overlay(), b]
    img = C.image("s11-systems-fit", trees)
    m = sc.machine(img, C.ASD)
    C.boot_to_launcher(sc, m)
    first = C.wait_or_fail(m, C.M_SYSTEMS, 60)
    sels = [first.group(1)]
    m.gsleep(0.5)
    r0 = m.screendump("row0.png", freeze=True)
    for i in range(1, len(C.SYSTEMS) + 1):
        mark = m.mark()
        m.press("down")          # guest-timed hold, then a guest-timed release gap
        sels.append(C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark).group(1))
        if i == 6:
            m.gsleep(0.5)
            r6 = m.screendump("row6.png", freeze=True)
    m.gsleep(0.5)
    rl = m.screendump("last.png", freeze=True)
    sc.log("rows: %s" % sels)
    sc.check(sels[:-1] == C.SYSTEMS and sels[-1] not in C.SYSTEMS, "every system in table order, then Benchmark (%s)" % sels)
    box = fq.diff_bbox(r0, r6)
    sc.log("bar moved: changed box %s" % (box,))
    sc.check(box is not None and box[1] <= 28 and box[3] >= 210, "changes span rows 0..6 (%s)" % (box,))
    sc.check(box[3] <= 220, "row 6 ends above the hint footer (y 220)")
    from PIL import ImageChops
    band = ImageChops.difference(fq.load_rgb(r0).crop((0, 190, 320, 218)),
                                 fq.load_rgb(r6).crop((0, 190, 320, 218))).getbbox()
    sc.check(band is not None, "row 6 band (y 190..217) changes: the bar is drawn there")
    a, b = fq.load_rgb(r6), fq.load_rgb(rl)
    sc.check(a.getpixel((2, 200)) == b.getpixel((2, 200)) != fq.load_rgb(r0).getpixel((2, 200)),
             "the bar stays on the last row that fits while the list scrolls")
    sc.check(ImageChops.difference(a.crop((0, 22, 320, 190)), b.crop((0, 22, 320, 190))).getbbox() is not None,
             "the rows above it have moved up")
    sc.check(ImageChops.difference(a.crop((0, 220, 320, 240)), b.crop((0, 220, 320, 240))).getbbox() is None,
             "the footer has not changed")
    fq.contact_sheet([r0, r6, rl], os.path.join(sc.dir, "sheet.png"), cols=3, labels=["row 0", "row 6", "last row"])
    m.close()
    return "7 rows fit, the others scroll; bar box %s; %s" % (box, released(sc, trees))


if __name__ == "__main__":
    C.Scenario("s11-systems-fit", "7 rows on SYSTEMS fit on screen, the others scroll").run(body)
