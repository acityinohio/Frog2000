#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Probe: does the boot image reach frog2000-init's launcher every time?

Boots the image under test (FROG2000_ASD, or --asd) N times with the same
card (base tree + /system/frog2000-debug + one ROM per system) and waits for
"frog2000: init launcher t_ms=" each time.  A boot that does not get there
within --timeout host seconds is diagnosed while QEMU still runs
(frogqemu.Machine.diagnose: does the guest clock still move, PC, CP0
Status/Cause/EPC) and its log is kept; then the next boot starts.
--parallel P runs P boots at a time (host load makes the guest slower, the
check is the guest-side outcome).

  probe_bootloop.py [-n 10] [--parallel 2] [--asd F] [--screen BIN] [--name NAME]
--screen BIN replaces /usr/sbin/sf2000-screen with a guest test program
from $OUT/test/bin (e.g. screen-standin-termpet, as scenario 10 does): a
different initramfs size moves the boot's interrupt timing, which is what
exposes the eret livelock in the kernel's first return to /init (run-all
uses it; the stock screen image hung 0 of 24 times, the stand-in image 3 of
32 on the 02:04 Frog2000 image).
PASS when every boot reached the launcher.
Artefacts: $OUT/test/<name>/boot-<i>/, summary.txt
"""
import argparse
import os
import sys
import threading

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402


def one(sc, img, asd, i, timeout, rows):
    m = fq.Machine(os.path.join(sc.dir, "boot-%02d" % i), img, asd, icount=C.ICOUNT)
    try:
        m.start()
        try:
            i_, mm = m.wait_any([C.M_INIT_LAUNCHER, r"Kernel panic", r"sf2000: watchdog timeout reset"],
                                timeout)
            if i_ == 0:
                rows[i] = ("ok", "launcher t_ms=%s (wall %.1f s)" % (mm.group(1), mm.wall))
            else:
                rows[i] = ("bad", mm.text)
        except fq.Timeout:
            last = [ln for ln in m.lines if not ln.raw.startswith("harness: ")][-1:]
            rows[i] = ("hang", "%s; last log line: %s"
                       % (m.diagnose(), last[0].raw[:120] if last else "none"))
        except fq.Exited as e:
            rows[i] = ("exit", str(e))
    finally:
        m.close()


def body(sc, a):
    asd = a.asd or C.need_frog2000_asd()
    if a.screen:
        C.need_guest_bins()
        asd = C.variant("bootloop-" + a.screen, base=asd,
                        puts=[("/usr/sbin/sf2000-screen", os.path.join(C.GUEST_BIN, a.screen))])
        sc.log("boot image %s (sf2000-screen = %s)" % (asd, a.screen))
    img_src = C.image(sc.name, [C.sd_tree(), C.debug_overlay(), C.rom_overlay()])
    rows = {}
    pending = list(range(a.n))
    while pending:
        batch, pending = pending[:a.parallel], pending[a.parallel:]
        ts = []
        for i in batch:
            img = os.path.join(sc.dir, "boot-%02d.img" % i)
            # Each boot gets its own copy of the card (QEMU writes to it).
            with open(img_src, "rb") as fi, open(img, "wb") as fo:
                while True:
                    b = fi.read(1 << 20)
                    if not b:
                        break
                    fo.write(b)
            t = threading.Thread(target=one, args=(sc, img, asd, i, a.timeout, rows))
            t.start()
            ts.append(t)
        for t in ts:
            t.join()
        for i in batch:
            os.unlink(os.path.join(sc.dir, "boot-%02d.img" % i))
            sc.log("boot %d: %s %s" % (i, *rows.get(i, ("?", "no result"))))
    bad = [i for i in range(a.n) if rows.get(i, ("?",))[0] != "ok"]
    with open(os.path.join(sc.dir, "summary.txt"), "w") as f:
        for i in range(a.n):
            f.write("boot %d: %s %s\n" % (i, *rows.get(i, ("?", "no result"))))
    sc.check(not bad, "%d of %d boots reached the launcher (asd %s)%s"
             % (a.n - len(bad), a.n, asd, "; failed: %s" % bad if bad else ""))
    return "%d/%d boots reached the launcher" % (a.n, a.n)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("-n", type=int, default=10)
    ap.add_argument("--parallel", type=int, default=2)
    ap.add_argument("--timeout", type=float, default=120.0)
    ap.add_argument("--asd", default=None)
    ap.add_argument("--screen", default=None)
    ap.add_argument("--name", default="probe-bootloop")
    a = ap.parse_args()
    C.Scenario(a.name, "repeated boots reach the launcher").run(lambda sc: body(sc, a))
