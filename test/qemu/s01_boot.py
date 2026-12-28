#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 1 (docs/design.md §9.4): boot to SYSTEMS and record the boot time.

Real launcher: waits for frog2000-init's launcher marker, then
"frog2000: screen=systems sel=<id>" and "frog2000: launcher first-frame t_ms=",
and screenshots the systems screen; the backlight (GPIO-R05, active low)
must be on.
Placeholder image (no real launcher yet): waits for the launcher marker and
the placeholder's "first-frame" marker instead.  Either way the boot must
show no panic, no watchdog reset and no frog2000-init error, the screen must
not be blank, and the machine must still be up 10 s later.

Boot time is guest CLOCK_MONOTONIC (t_ms in the markers) under
-icount shift=1: QEMU's virtual time, not a device measurement.  The real
launcher holds its first frame until the boot splash has been lit for
2 s (launcher/main.c "Boot splash"): its "splash-hold" marker must be there
and the first frame must come lit + 2000 ms .. + 40 ms, and by
--boot-max-ms (4500; about 4.19 s in QEMU, 2.69 s with the earlier 500 ms
hold, 2.27 s before any hold).
Run it on the fallback image with FROG2000_ASD=$OUT/os/fallback/bisrv.asd
FROG2000_NAME_SUFFIX=-fallback (run-all.sh item s01-fallback).
Artefacts: $OUT/test/s01-boot/{systems.png,boot-time.txt,qemu.log,timeline.txt}
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

PLACEHOLDER_FRAME = r"frog2000: placeholder first-frame t_ms=(\d+)"
LAUNCHER_FRAME = r"frog2000: launcher first-frame t_ms=(\d+)"
SPLASH_HOLD = r"frog2000: launcher splash-hold lit_t_ms=(\d+) waited_ms=(\d+)"
HOLD_MS = 2000
GPIO_R_OUT = 0x188000F4


def body(sc, a):
    asd = C.need_frog2000_asd()
    kind = C.launcher_kind()
    sc.log("boot image %s, launcher: %s" % (asd, kind))
    img = C.image(sc.name, [C.sd_tree(), C.debug_overlay(), C.rom_overlay()])
    m = sc.machine(img, asd)
    m.start()
    init = C.wait_or_fail(m, C.M_INIT_LAUNCHER, C.BOOT_TIMEOUT)
    t_launcher = int(init.group(1))
    sc.log("frog2000-init started the launcher at t_ms=%d (printk %.3f s, wall %.1f s)"
           % (t_launcher, init.guest or -1, init.wall))
    if kind == "real":
        ready = C.wait_or_fail(m, C.M_SYSTEMS, 30)
        t_ready = int(round(ready.guest * 1000)) if ready.guest is not None else None
        what = "systems screen (sel=%s)" % ready.group(1)
        frame = C.wait_or_fail(m, LAUNCHER_FRAME, 30, since=0)
    else:
        ready = C.wait_or_fail(m, PLACEHOLDER_FRAME, 30)
        t_ready = int(ready.group(1))
        what = "placeholder first frame"
        frame = ready
    t_frame = int(frame.group(1))
    hold = m.find(SPLASH_HOLD, since=0) if kind == "real" else None
    if kind == "real":
        lit = int(hold.group(1)) if hold else None
        sc.check(hold is not None, "the launcher held its first frame for the boot splash (%s)"
                 % (hold.text if hold else "no splash-hold marker"))
        sc.check(lit is not None and lit + HOLD_MS <= t_frame <= lit + HOLD_MS + 40,
                 "first frame t_ms=%d: splash lit t_ms=%s + %d .. + %d" % (t_frame, lit, HOLD_MS,
                                                                           HOLD_MS + 40))
        sc.check(t_frame <= a.boot_max_ms, "first frame t_ms=%d <= %d" % (t_frame, a.boot_max_ms))
    sc.log("%s at t_ms=%s (wall %.1f s); launcher first frame t_ms=%d (printk %.3f s)"
           % (what, t_ready, ready.wall, t_frame, frame.guest or -1))
    m.gsleep(1.0)
    shot = m.screendump("systems.png", freeze=True)
    frac = fq.nonblack_fraction(shot)
    sc.check(frac > 0.05, "the screen is not blank (%.0f%% non-black)" % (100 * frac))
    r = m.hmp("xp /1wx 0x%x" % GPIO_R_OUT)
    try:
        gpio = int(r.split(":", 1)[1].split()[0], 16)
    except (IndexError, ValueError):
        gpio = None
    sc.check(gpio is not None and not gpio & (1 << 5),
             "backlight on (GPIO_R_OUT=%s, R05 low)" % (hex(gpio) if gpio is not None else r))
    # Stay up: 10 s more of guest time with no reset, panic or init error.
    m.gsleep(10.0)
    sc.check(m.alive(), "QEMU still running 10 s of guest time after the first frame")
    for p in C.FAIL_PATTERNS + [r"frog2000: init launcher-exit"]:
        bad = m.find(p, since=0)
        sc.check(bad is None, "no %r in the log%s" % (p, "" if bad is None else ": " + bad.text))
    # The loader's line is printed on every boot (the kernel banner is not
    # at loglevel=4): host seconds from QEMU start to the kernel's start.
    loader = m.find(r"linux-loader: start kernel=", since=0)
    with open(os.path.join(sc.dir, "boot-time.txt"), "w") as f:
        f.write("launcher=%s\n" % kind)
        f.write("image=%s\n" % C.ASD)
        f.write("init_launcher_t_ms=%d\n" % t_launcher)
        f.write("launcher_first_frame_t_ms=%d\n" % t_frame)
        f.write("launcher_first_frame_printk_s=%.3f\n" % (frame.guest if frame.guest is not None else -1))
        f.write("splash_hold=%s\n" % (hold.text if hold else None))
        f.write("ready_t_ms=%s (%s)\n" % (t_ready, what))
        f.write("loader_start_wall_s=%.2f\n" % (loader.wall if loader else -1))
        f.write("ready_wall_s=%.2f\n" % ready.wall)
        f.write("icount=%s\n" % C.ICOUNT)
    m.close()
    return ("%s at guest t_ms=%s, launcher first frame t_ms=%d (launcher started t_ms=%d), backlight on, %s"
            % (what, t_ready, t_frame, t_launcher, shot))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", default="s01-boot")
    ap.add_argument("--boot-max-ms", type=int, default=4500)
    a = ap.parse_args()
    C.Scenario(a.name, "boot to SYSTEMS, boot time").run(lambda sc: body(sc, a))
