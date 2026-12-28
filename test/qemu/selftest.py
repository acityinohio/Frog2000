#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Harness self-test on the stock frog2k image (independent of Frog2000).

Boots frog2k's own ASD with a small card built by mkimg.sh, waits for the
browser's ready marker, screendumps the home menu, presses DOWN (confirmed
by the pad's "state=0x200 DOWN" echo), screendumps, presses UP, screendumps
and quits.  PASS when: boot reached the browser, both key presses were seen
by the guest, DOWN changed the screen and UP restored it pixel for pixel.

  selftest.py [--qemu BIN] [--name NAME] [--layout mbr|superfloppy]

The default-behaviour identity gate runs this twice (original and patched
QEMU) and compares the three screenshots (test/qemu/gate_qemu.py).
"""
import argparse
import os
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

READY = r"sf2000-browser: ready"


def stock_tree():
    sd = os.path.join(fq.WORK, "frog2k-linux/build/sdcard")
    t = C.scratch("stock-tree")
    if os.path.isdir(t):
        shutil.rmtree(t)
    C.put(t, "bios/bisrv.asd", src=fq.STOCK_ASD)
    for f in ("ui.ttf", "ui-latin.ttf", "OFL.txt"):
        C.put(t, "sf2000/" + f, src=os.path.join(sd, "sf2000", f))
    C.put(t, "sf2000.conf", src=os.path.join(sd, "sf2000.conf"))
    C.put(t, "GB/tobu.gb", src=os.path.join(C.TEST_ROMS, "gb/tobu.gb"))
    return t


def run_sequence(sc, qemu, sub, layout="mbr"):
    """Boot stock frog2k, home -> DOWN -> UP.  Returns screenshot paths."""
    img = C.image("selftest-" + sub, [stock_tree()], layout=layout)
    m = sc.machine(img, fq.STOCK_ASD, qemu=qemu, sub=sub)
    m.start()
    r = m.wait(READY, C.BOOT_TIMEOUT)
    sc.log("%s: browser ready at guest %.3f s, wall %.1f s" % (sub, r.guest or -1, r.wall))
    m.wait(r"sf2000-pad: userspace input bridge ready", 30, since=0)
    # Let the first frame settle (the browser draws once after ready);
    # every delay is guest time (frogqemu.gsleep), every screenshot is
    # taken with the VM stopped.
    m.gsleep(1.0)
    shots = [m.screendump("home.png", freeze=True)]
    m.press_until("down", r"sf2000-pad: state=0x200 DOWN", timeout=10)
    m.wait(r"sf2000-pad: state=0x000", 10)
    m.gsleep(0.7)
    shots.append(m.screendump("down.png", freeze=True))
    m.press_until("up", r"sf2000-pad: state=0x100 UP", timeout=10)
    m.wait(r"sf2000-pad: state=0x000", 10)
    m.gsleep(0.7)
    shots.append(m.screendump("up.png", freeze=True))
    m.close()
    return shots


def body(sc, args):
    if not os.path.isfile(fq.STOCK_ASD):
        raise C.Skip("no stock frog2k ASD at %s" % fq.STOCK_ASD)
    home, down, up = run_sequence(sc, args.qemu, "run", args.layout)
    hh, hd, hu = (fq.pixel_hash(p) for p in (home, down, up))
    sc.log("pixel hashes home=%s down=%s up=%s" % (hh, hd, hu))
    sc.check(fq.nonblack_fraction(home) > 0.2, "home screenshot is not blank")
    sc.check(hh != hd, "DOWN changed the screen (bbox %s)" % (fq.diff_bbox(home, down),))
    sc.check(hh == hu, "UP restored the home screen pixel for pixel")
    fq.contact_sheet([home, down, up], os.path.join(sc.dir, "sheet.png"), cols=3,
                     labels=["home", "down", "up"])
    return "boot+keys+screendump ok (home=%s)" % hh


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--qemu", default=fq.QEMU)
    ap.add_argument("--name", default="selftest")
    ap.add_argument("--layout", default="mbr")
    a = ap.parse_args()
    C.Scenario(a.name, "harness self-test on stock frog2k").run(lambda sc: body(sc, a))
