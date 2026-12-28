#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 10 (docs/design.md §9.4): watchdog hand-off.

The boot image under test is copied with /usr/sbin/sf2000-screen replaced
by a stand-in (test/guest/screen-standin.c) that arms WDT0 for 8 s
exactly as the real screen does at guarded panel init and publishes ready.
frog2000-init must keep WDT0 disarmed through its stop (SIGTERM, then SIGKILL
after 500 ms), so there must be no reset within 30 s of guest time after
the hand-off.  Two stand-ins, one boot each:
  ignore   (the case of docs/design.md) ignores SIGTERM, never pets or disarms WDT0;
  termpet  on SIGTERM re-arms WDT0 every 50 ms until it is killed, so WDT0
           is armed at the moment the screen dies and only frog2000-init's
           disarm after the reap prevents the reset (a check the "ignore"
           stand-in cannot make: its WDT0 is already off after the disarm
           before SIGTERM).

Guest time is measured by the stand-in's helper process (it outlives the
screen and prints "frog2000-test: tick n=<k> since_gone_ms=<ms>" every 5 s of
guest CLOCK_MONOTONIC).  QEMU runs with -no-reboot, so a watchdog reset
ends it ("sf2000: watchdog timeout reset" in the log); the loader's
"linux-loader: start kernel" line (printed on every boot, whatever the
kernel log level) must appear exactly once.

  s10_watchdog.py [--case ignore|termpet|all]   the check (default all)
  s10_watchdog.py --mutant   screen-standin-mutant (re-arms WDT0 after the
                             hand-off): must FAIL (mutations.sh)
Artefacts: $OUT/test/s10-watchdog[-mutant]/<case>/
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

RESET = r"sf2000: watchdog timeout reset"
TICK = r"frog2000-test: tick n=(\d+) since_gone_ms=(\d+)"
BOOT = r"linux-loader: start kernel="
STANDINS = {"ignore": "screen-standin", "termpet": "screen-standin-termpet",
            "mutant": "screen-standin-mutant"}


def run_case(sc, case):
    standin = os.path.join(C.GUEST_BIN, STANDINS[case])
    asd = C.variant("s10-" + STANDINS[case], puts=[("/usr/sbin/sf2000-screen", standin)])
    sc.log("[%s] variant image %s (sf2000-screen = %s)" % (case, asd, os.path.basename(standin)))
    img = C.image("s10-watchdog-" + case, [C.sd_tree(), C.debug_overlay(), C.rom_overlay()])
    m = sc.machine(img, asd, sub=case)
    m.start()
    i, r = m.wait_any([r"frog2000-test: screen-standin ready published", RESET, r"Kernel panic"],
                      C.BOOT_TIMEOUT)
    sc.check(i == 0, "[%s] screen stand-in armed WDT0 and published ready (%s)" % (case, r.text))

    def why_alive(why):
        # The helper prints the screen's /proc status every 2 s.
        import re
        sts = [x for x in m.find_all(r"frog2000-test: diag /proc/(\d+)/status: (.*)", since=0)
               if x.group(1) != "1"]
        st = sts[-1] if sts else None
        start = m.find(r"frog2000-test: screen-standin start .*text=(\S+)", since=0)
        if st and re.search(r"SigPnd:\W?0*100;", st.text):
            why += ("; SIGKILL is pending on the screen stand-in but it does not die (%s; text=%s: "
                    "outside the 0x84000000-0x87ffffff window the kernel's user_mode() treats as "
                    "userspace, so pending signals are never acted on)"
                    % (st.group(2)[:60], start.group(1) if start else "?"))
        return why

    try:
        i, init = m.wait_any([C.M_INIT_LAUNCHER, RESET, r"Kernel panic", r"frog2000: init error.*"], 180)
    except fq.Timeout:
        raise C.Fail(why_alive("[%s] frog2000-init never started the launcher" % case))
    if i == 3:
        # frog2000-init gives up on a screen that survives SIGKILL (bounded
        # wait), says so and starts the launcher anyway: still a failure.
        raise C.Fail(why_alive("[%s] frog2000-init reported: %s" % (case, init.text)))
    sc.check(i == 0, "[%s] frog2000-init stopped the screen and started the launcher (%s)"
             % (case, init.text))
    gone = m.find(r"frog2000-test: screen-standin helper: screen gone after (\d+) ms", since=0) or \
        m.wait(r"frog2000-test: screen-standin helper: screen gone after (\d+) ms", 60, since=0)
    sc.log("[%s] screen reaped %s ms after the stand-in started its helper" % (case, gone.group(1)))
    stopped = m.find(r"frog2000: init screen-stop .*", since=0)
    if case == "mutant":
        sc.log("mutant hand-off: %s" % (stopped.text if stopped else "no screen-stop marker"))
    else:
        sc.check(stopped is not None and "how=sigkill" in stopped.text,
                 "[%s] frog2000-init had to SIGKILL the stand-in (%s)"
                 % (case, stopped.text if stopped else "no marker"))
    if case == "termpet":
        sc.check(m.find(r"frog2000-test: screen-standin SIGTERM: re-arming WDT0", since=0) is not None,
                 "[termpet] the stand-in got SIGTERM and kept WDT0 armed until it was killed")
    # 30 s of guest time after the screen was gone, then one more tick.
    last = None
    while True:
        i, t = m.wait_any([TICK, RESET, r"Kernel panic"], 240)
        if i == 1:
            raise C.Fail("[%s] watchdog reset %.1f s (wall) after the launcher started: %s"
                         % (case, t.wall - init.wall, t.text))
        if i == 2:
            raise C.Fail("[%s] kernel panic: %s" % (case, t.text))
        last = t
        if int(t.group(2)) >= 35000:
            break
    rate = C.guest_rate(m, gone, last)
    sc.check(m.alive(), "[%s] QEMU still running" % case)
    sc.check(m.find(RESET, since=0) is None, "[%s] no watchdog reset in the log" % case)
    boots = len(m.find_all(BOOT, since=0))
    sc.check(boots == 1, "[%s] exactly one boot (%d '%s' lines)" % (case, boots, BOOT))
    m.close()
    return ("%s: no reset in %.1f s of guest time (tick n=%s; guest/wall %.2f)"
            % (case, int(last.group(2)) / 1000.0, last.group(1), rate or -1))


def body(sc, mutant, case):
    C.need_frog2000_asd()
    C.need_guest_bins()
    cases = ["mutant"] if mutant else (["ignore", "termpet"] if case == "all" else [case])
    return "; ".join(run_case(sc, c) for c in cases)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--mutant", action="store_true")
    ap.add_argument("--case", default="all", choices=["all", "ignore", "termpet"])
    ap.add_argument("--name", default=None)
    a = ap.parse_args()
    name = a.name or ("s10-watchdog" + ("-mutant" if a.mutant else "")
                      + ("" if a.case == "all" else "-" + a.case))
    C.Scenario(name, "watchdog hand-off with screens that ignore SIGTERM").run(
        lambda sc: body(sc, a.mutant, a.case))
