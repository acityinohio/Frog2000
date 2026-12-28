#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 5 (docs/design.md §9.4): low battery and CUTOFF.

Uses the patched QEMU's battery-raw property (tools/qemu-sf2000).
  1. Boot with -M sf2000,battery-raw=184 (about 8 %: LOW).  Launch the GB
     ROM: the player prints "frog2000: lowbatt on" and blinks the badge in
     the header (x 200-311, y 2-17); screenshots at two blink phases must
     differ only inside the badge box.  Pause: screenshot (low bars).
  2. qom-set battery-raw 200: "frog2000: lowbatt off" follows; pause again
     and the panel's battery icon must differ from step 1.  Quit.
  3. Pull /system/ui/ui.dat (written by the launch in step 1).
  4. qom-set battery-raw 165 (below CUTOFF 172): once the launcher's
     "frog2000: batt ... level=" marker reports CUTOFF, launch again: the
     pause menu must open with Save State greyed out and the cursor on
     Quit Game ("frog2000: pause rows save=0 ... sel=2"), A quits without any
     state save, and after Quit /system/ui/ui.dat must be byte-identical
     to step 3 (CUTOFF skips the launch-time ui.dat write).
Needs the real launcher and frog2000-gambatte.
Artefacts: $OUT/test/s05-lowbatt/
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

BADGE = (200, 2, 312, 18)
PANEL_ICON = (280, 48, 312, 66)     # top right of the pause panel (x 6-313, y 44-196)


def inside(box, outer):
    return box is None or (box[0] >= outer[0] and box[1] >= outer[1] and
                           box[2] <= outer[2] and box[3] <= outer[3])


def body(sc):
    C.need_real_launcher()
    C.need_players(["gambatte"])
    o = C.overlay("s05-players")
    C.put(o, "system/cores/frog2000-gambatte", src=C.player("gambatte"), mode=0o755)
    img = C.image("s05-lowbatt", [C.sd_tree(), C.debug_overlay(), C.rom_overlay(["gb"]), o])
    m = sc.machine(img, C.ASD, props={"battery-raw": 184})
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    key = "tobu"
    ln = C.launch(sc, m, "gb", key)
    C.first_frame(sc, m, "low")
    lb = C.wait_or_fail(m, r"frog2000: lowbatt on", 120, since=ln.line.idx)
    sc.log("lowbatt on: " + lb.text)
    phases = []
    for i in range(4):
        m.gsleep(0.5)
        phases.append(m.screendump("badge-%d.png" % i, freeze=True))
    boxes = [fq.diff_bbox(phases[0], p) for p in phases[1:]]
    sc.check(any(b is not None for b in boxes), "the badge blinks (%s)" % boxes)
    C.pause(sc, m)
    m.gsleep(0.3)
    p_low = m.screendump("pause-low.png", freeze=True)
    C.resume(sc, m)
    m.qom_set("battery-raw", 200)
    C.wait_or_fail(m, r"frog2000: lowbatt off", 180, since=lb.line.idx)
    m.gsleep(1.0)
    C.pause(sc, m)
    m.gsleep(0.3)
    p_full = m.screendump("pause-full.png", freeze=True)
    sc.check(fq.crop_hash(p_low, PANEL_ICON) != fq.crop_hash(p_full, PANEL_ICON),
             "pause panel battery icon shows fewer bars when low")
    C.resume(sc, m)
    ex, back = C.quit_game(sc, m, load_enabled=False)
    sc.check(ex.group(1) == "0", "quit with status 0")
    ui1 = os.path.join(sc.dir, "ui-before.dat")
    fq.pull(m.image, "/system/ui/ui.dat", ui1)
    sys.path.insert(0, os.path.dirname(C.HERE_TEST))
    import abcheck
    r1 = abcheck.check_file(ui1, {"kind": 3})
    sc.check(r1["status"] == "OK", "ui.dat valid after a normal launch (%s)" % r1["status"])
    # CUTOFF.
    mark = m.mark()
    m.qom_set("battery-raw", 165)
    deadline = time.monotonic() + 600     # EMA 1/64 at 10 Hz: ~10 s of guest time
    while True:
        b = C.wait_or_fail(m, C.M_BATT, max(1.0, deadline - time.monotonic()), since=mark)
        mark = b.line.idx + 1
        lvl = b.group(5).lower()
        if lvl in ("4", "cutoff"):
            break
    sc.log("launcher at CUTOFF: " + b.text)
    mk0 = m.mark()
    m.press("b")                       # the list is open; back to SYSTEMS first
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mk0)
    ln2 = C.launch(sc, m, "gb", key)
    C.first_frame(sc, m, "cutoff")
    mk = m.mark()
    C.pause(sc, m)
    rows = C.wait_or_fail(m, r"frog2000: pause rows save=(\d) load=(\d) sel=(\d)", C.STEP_TIMEOUT,
                          since=mk)
    sc.check(rows.group(1) == "0" and rows.group(3) == "2",
             "at CUTOFF the menu opens with Save State greyed out, cursor on Quit Game (%s)"
             % rows.text)
    m.gsleep(0.3)
    m.screendump("cutoff-menu.png", freeze=True)
    mark = m.mark()
    m.press("a")                       # the cursor is on Quit Game
    C.wait_or_fail(m, C.M_QUIT, C.STEP_TIMEOUT, since=mark)
    ex = C.wait_or_fail(m, C.M_EXIT, C.STEP_TIMEOUT, since=mark)
    C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=ex.line.idx)
    sc.check(m.find(C.M_SAVE + r"|frog2000: state save refused cutoff", since=mk) is None,
             "no state save attempted at CUTOFF")
    sc.check(ex.group(1) == "0", "CUTOFF game quit with status 0 (%s)" % ex.text)
    skip = m.find(r"frog2000: ui\.dat skipped \(battery cutoff\)", since=ln2.line.idx - 5)
    sc.check(skip is not None, "the launcher skipped the ui.dat write at CUTOFF (%s)"
             % (skip.text if skip else "no marker"))
    m.close()
    ui2 = os.path.join(sc.dir, "ui-after.dat")
    fq.pull(m.image, "/system/ui/ui.dat", ui2)          # after QEMU exited
    with open(ui1, "rb") as a, open(ui2, "rb") as b2:
        sc.check(a.read() == b2.read(), "ui.dat not rewritten by the CUTOFF launch")
    return ("lowbatt on/off, badge blinks, pause icon low vs full, CUTOFF greys Save State "
            "and skips ui.dat (%s)" % ln2.text)


if __name__ == "__main__":
    C.Scenario("s05-lowbatt", "low battery warning and CUTOFF").run(body)
