#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 9 (docs/design.md §9.4): player exit codes give the frog_sys.h toasts.

Stand-in players (test/guest/player-standin, installed as
/system/cores/frog2000-<core>) end by their ROM key: exit2, exit3, exit4,
exit129, exit139, kill9 (SIGKILL), ok0 (exit 0).  The Genesis player is
left out, so launching a Genesis ROM is the missing-player case (127).
The expected toasts are parsed from the normative comment in
lib/include/frog_sys.h, not copied.

Real launcher in the image: drives it with keys through SYSTEMS -> GB list
-> each ROM, checks "frog2000: launch ..." / "frog2000: player exit ..." markers,
the launcher's "frog2000: toast text=..." marker against frog_sys.h, and the
toast pixels: VM-stopped screenshots 0.3 s and 2.6 s of guest time after
the toast marker (the toast lasts 2 s of guest time); identical texts give
identical toast crops, different texts differ, ok0 shows none.

  s09_exitcodes.py --driver   placeholder mode even when the image carries
                              the real launcher

Placeholder image (no real launcher yet): the boot image is copied with
/usr/bin/frog2000-launcher replaced by test/guest/exitcode-driver,
which runs the same cases from /system/test-plan.txt through the docs/design.md
§5.3 launch protocol (vfork + execve, _exit(127) in the child) under the
real frog2000-init and kernel, and prints the markers and its toast text.

  s09_exitcodes.py            the check
  s09_exitcodes.py --mutant   placeholder mode with exitcode-driver-mutant
                              (no 127 row): must FAIL (mutations.sh)
  s09_exitcodes.py --crash    placeholder mode, one extra case: a player
                              that stores to address 0 must end (SIGSEGV,
                              or 139 from a fault handler) with the crash
                              toast and the system must stay up
Artefacts: $OUT/test/s09-exitcodes[-mutant]/
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

# (system, core, rom file, key, expected status or ("signal", n))
CASES = [
    ("gb", "gambatte", "exit2.gb", "exit2", 2),
    ("gb", "gambatte", "exit3.gb", "exit3", 3),
    ("gb", "gambatte", "exit4.gb", "exit4", 4),
    ("gb", "gambatte", "exit129.gb", "exit129", 129),
    ("gb", "gambatte", "exit139.gb", "exit139", 139),
    ("gb", "gambatte", "kill9.gb", "kill9", ("signal", 9)),
    ("gb", "gambatte", "ok0.gb", "ok0", 0),
    ("genesis", "picodrive", "missing.bin", "missing", 127),
]
# --crash: a player that stores to address 0 (beyond docs/design.md's list; the
# kernel's fault path for a user program).
CRASH_CASES = [("gb", "gambatte", "segv.gb", "segv", ("crash", 11))]
STANDIN_CORES = ["gambatte", "quicknes", "snes9x2005", "gpsp_multicore"]   # no picodrive


def case_overlay(cases):
    o = C.overlay("s09")
    standin = os.path.join(C.GUEST_BIN, "player-standin")
    for core in STANDIN_CORES:
        C.put(o, "system/cores/frog2000-" + core, src=standin, mode=0o755)
    for sys_, core, rom, key, _ in cases:
        C.put(o, "rom/%s/%s" % (sys_, rom), data=("Frog2000 test ROM %s\n" % key) * 64)
    return o


def no_picodrive(sc, img):
    """The missing-player case (127) needs the card without a Genesis player."""
    sc.check(not fq.exists(img, "/system/cores/frog2000-picodrive"),
             "no /system/cores/frog2000-picodrive on the card (missing-player case)")


def expect_of(table, want):
    """(acceptable exit marker values, toast).  ("crash", n): killed by
    signal n, or 128 + n from a fault handler."""
    if isinstance(want, tuple) and want[0] == "crash":
        return ("signal=%d" % want[1], "status=%d" % (128 + want[1])), C.expected_toast(table, signal=want[1])
    if isinstance(want, tuple):
        return ("signal=%d" % want[1],), C.expected_toast(table, signal=want[1])
    return ("status=%d" % want,), C.expected_toast(table, status=want)


def check_case(sc, m, table, case, launch_since):
    sys_, core, rom, key, want = case
    path = "/mnt/sd/rom/%s/%s" % (sys_, rom)
    ln = C.wait_or_fail(m, r'frog2000: launch sys=%s core=%s rom="%s"' % (sys_, core, path),
                        C.STEP_TIMEOUT, since=launch_since)
    try:
        ex = C.wait_or_fail(m, C.M_EXIT, C.STEP_TIMEOUT, since=ln.line.idx)
    except fq.Timeout:
        import re
        regs = m.hmp("info registers")
        pc = next((ln.split()[0] for ln in regs.splitlines() if ln.startswith("pc=")), "?")
        cp0 = next((" ".join(ln.split()) for ln in regs.splitlines() if "CP0 Status" in ln), "?")
        st = re.search(r"Status\s+0x([0-9a-f]+)", cp0)
        exl = (int(st.group(1), 16) >> 1) & 1 if st else None
        ran = m.find(r"frog2000-player: |frog2000: player running", since=ln.line.idx)
        raise C.Fail("%s: the player never ended within %.0f s (%s %s; EXL=%s%s)%s"
                     % (key, C.STEP_TIMEOUT, pc, cp0, exl,
                        ": the CPU is inside an exception handler" if exl else "",
                        "; a real player ran instead of the stand-in: " + ran.text if ran else ""))
    exp_exit, exp_toast = expect_of(table, want)
    got_exit = ex.text.split("player exit ", 1)[1].strip()
    sc.check(got_exit in exp_exit, "%s: player exit %s (want %s)" % (key, got_exit, " or ".join(exp_exit)))
    exp_exit = got_exit
    if want != 127:
        p = m.find(r"frog2000-test: player-standin pid=\d+ system=(\S+) key=(\S+) rom=\"([^\"]*)\" "
                   r"name=\"([^\"]*)\" batt=(\S*) argc=(\d+)", since=ln.line.idx)
        sc.check(p is not None and p.group(1) == sys_ and p.group(2) == key and p.group(3) == path,
                 "%s: player got --system=%s --key=%s --rom=%s" % (key, sys_, key, path))
        t = p.text.rsplit(" text=", 1)
        if len(t) == 2:
            sc.log("%s: player loaded at %s" % (key, t[1]))
    else:
        p = m.find(r"frog2000-test: player-standin", since=ln.line.idx, until=ex.line.idx)
        sc.check(p is None, "missing: no player ran, execve failed in the vfork child")
    return ex, exp_exit, exp_toast


def run_placeholder(sc, table, mutant, cases=CASES):
    drv = os.path.join(C.GUEST_BIN, "exitcode-driver-mutant" if mutant else "exitcode-driver")
    asd = C.variant("s09-exitcode-driver" + ("-mutant" if mutant else ""),
                    puts=[("/usr/bin/frog2000-launcher", drv)])
    o = case_overlay(cases)
    plan = "# system core rom key\n" + "".join(
        "%s %s /mnt/sd/rom/%s/%s %s\n" % (s, c, s, r, k) for s, c, r, k, _ in cases)
    C.put(o, "system/test-plan.txt", data=plan)
    img = C.image("s09-exitcodes", [C.sd_tree(), C.debug_overlay(), o])
    no_picodrive(sc, img)
    m = sc.machine(img, asd)
    m.start()
    C.wait_or_fail(m, r"frog2000-test: exitcode-driver start", C.BOOT_TIMEOUT)
    rows = []
    for case in cases:
        ex, exp_exit, exp_toast = check_case(sc, m, table, case, None)
        t = m.wait(r'frog2000-test: toast key=(\S+) text="([^"]*)"', 10)
        sc.check(t.group(1) == case[3], "toast line for %s" % case[3])
        sc.check(t.group(2) == exp_toast, "%s (%s): toast %r, frog_sys.h says %r"
                 % (case[3], exp_exit, t.group(2), exp_toast))
        rows.append("%s:%s:%r" % (case[3], exp_exit, t.group(2)))
    d = m.wait(r"frog2000-test: exitcode-driver done cases=(\d+)", 30)
    sc.check(int(d.group(1)) == len(cases), "all %d cases ran" % len(cases))
    oops = m.find(r"\bOops\b|Unable to handle kernel|Unhandled kernel unaligned", since=0)
    sc.log("kernel oops during the run: %s" % (oops.text if oops else "none logged"))
    sc.check(m.find(r"Kernel panic", since=0) is None, "no kernel panic")
    m.gsleep(2.0)
    sc.check(m.find(r"frog2000: init launcher-exit", since=0) is None,
             "the launcher stand-in stayed up (no frog2000-init launcher-exit)")
    sc.check(m.alive(), "QEMU still running")
    m.close()
    with open(os.path.join(sc.dir, "cases.txt"), "w") as f:
        f.write("\n".join(rows) + "\n")
    return "placeholder mode (exitcode-driver under frog2000-init): " + ", ".join(rows)


# The launcher shows a toast for L_TOAST_US = 2 s of guest CLOCK_MONOTONIC,
# starting when it prints "toast text=..." (after_child() sets L.now, prints
# the marker and draws in the same call).  Screenshots are taken with the
# VM stopped at fixed guest times after the harness saw the marker: TOAST_AT
# (inside the 2 s) and AFTER_AT (past it plus the next frame's redraw).
# Guest time, not host time: the guest runs at 0.1-1.2x host speed here.
TOAST_AT = 0.3
AFTER_AT = 2.6


def toast_shots(sc, m, key, ex, exp_toast):
    """Screenshots during and after the toast that follows the exit marker
    `ex`.  Checks the launcher's toast marker text against frog_sys.h.
    Returns (shot during, shot after, guest offsets)."""
    if exp_toast:
        t = C.wait_or_fail(m, C.M_TOAST, C.STEP_TIMEOUT, since=ex.line.idx)
        g0 = m.guest_us()
        sc.check(t.group(1) == exp_toast, "%s: launcher toast marker %r, frog_sys.h says %r"
                 % (key, t.group(1), exp_toast))
    else:
        C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=ex.line.idx)
        g0 = m.guest_us()
    m.gsleep(max(0.0, (g0 + TOAST_AT * 1e6 - m.guest_us()) / 1e6))
    a = m.screendump("%s-toast.png" % key, freeze=True)
    ga = (m.shot_guest_us - g0) / 1e6
    m.gsleep(max(0.0, (g0 + AFTER_AT * 1e6 - m.guest_us()) / 1e6))
    b = m.screendump("%s-after.png" % key, freeze=True)
    gb = (m.shot_guest_us - g0) / 1e6
    sc.log("%s: screenshots %.3f s and %.3f s of guest time after the %s marker was seen"
           % (key, ga, gb, "toast" if exp_toast else "list"))
    if not exp_toast:
        sc.check(m.find(C.M_TOAST, since=ex.line.idx) is None, "%s: no toast marker for status 0" % key)
    return a, b


def run_real(sc, table):
    C.need_real_launcher()
    o = case_overlay(CASES)
    img = C.image("s09-exitcodes", [C.sd_tree(), C.debug_overlay(), o])
    no_picodrive(sc, img)
    m = sc.machine(img, C.ASD)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    m.gsleep(0.3)
    # SYSTEMS lists gb then genesis (table order, systems with ROMs only).
    gb_cases = [c for c in CASES if c[0] == "gb"]
    # Natural order of the GB keys, as the launcher sorts them.
    import re

    def nat(k):
        return [int(x) if x.isdigit() else x.lower() for x in re.split(r"(\d+)", k)]
    order = sorted(gb_cases, key=lambda c: nat(c[2]))
    mark = m.mark()
    m.press("a")                                    # A opens the selected system
    g = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=mark)
    sc.check(g.group(1) == "gb", "first system is gb (%s)" % g.text)
    crops = {}
    shots = []
    for i, case in enumerate(order):
        if i:
            mark = m.mark()
            m.press("down")
            g = C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=mark)
        sc.check(g.group(3) == case[3], "cursor on %s (%s)" % (case[3], g.text))
        since = m.mark()
        m.press("a")
        ex, exp_exit, exp_toast = check_case(sc, m, table, case, since)
        a, b = toast_shots(sc, m, case[3], ex, exp_toast)
        shots += [a, b]
        box = fq.diff_bbox(a, b)
        sc.log("%s: toast region %s" % (case[3], box))
        if exp_toast:
            sc.check(box is not None, "%s: a toast was shown and went away" % case[3])
            crops.setdefault(exp_toast, []).append((case[3], a, box))
        else:
            sc.check(box is None, "%s: no toast for status 0" % case[3])
        back = m.find(C.M_GAMES, since=ex.line.idx)
        sc.check(back is not None and back.group(3) == case[3],
                 "back on the same game (%s)" % (back.text if back else "no list marker"))
    # Same text, same pixels; different texts differ.
    union = None
    for lst in crops.values():
        for _, _, b in lst:
            union = b if union is None else (min(union[0], b[0]), min(union[1], b[1]),
                                             max(union[2], b[2]), max(union[3], b[3]))
    hashes = {t: {fq.crop_hash(p, union) for _, p, _ in lst} for t, lst in crops.items()}
    for t, hs in hashes.items():
        sc.check(len(hs) == 1, "toast %r renders identically each time" % t)
    sc.check(len({next(iter(h)) for h in hashes.values()}) == len(hashes),
             "the %d different toast texts render differently" % len(hashes))
    # The missing player: back to SYSTEMS, down to genesis, open, launch.
    mark = m.mark()
    m.press("b")
    C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    mark = m.mark()
    m.press("down")
    s = C.wait_or_fail(m, C.M_SYSTEMS, C.STEP_TIMEOUT, since=mark)
    sc.check(s.group(1) == "genesis", "second system is genesis (%s)" % s.text)
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=mark)
    since = m.mark()
    m.press("a")
    ex, exp_exit, exp_toast = check_case(sc, m, table, CASES[-1], since)
    a, b = toast_shots(sc, m, "missing", ex, exp_toast)
    sc.check(fq.diff_bbox(a, b) is not None, "missing player: a toast was shown and went away")
    sc.check(fq.crop_hash(a, union) not in {next(iter(h)) for h in hashes.values()},
             "the 'Emulator missing' toast differs from the others")
    fq.contact_sheet(shots + [a, b], os.path.join(sc.dir, "sheet.png"), cols=4)
    m.close()
    return "real launcher: %d cases, toasts per frog_sys.h (marker text and pixels)" % len(CASES)


def body(sc, mutant, crash=False, driver=False):
    C.need_frog2000_asd()
    C.need_guest_bins()
    table = C.toast_table()
    sc.log("frog_sys.h toast table: %r" % table)
    if crash:
        return run_placeholder(sc, table, False, CRASH_CASES)
    if not mutant and not driver and C.launcher_kind() == "real":
        return run_real(sc, table)
    return run_placeholder(sc, table, mutant)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--mutant", action="store_true")
    ap.add_argument("--crash", action="store_true")
    ap.add_argument("--driver", action="store_true")
    a = ap.parse_args()
    name = ("s09-exitcodes" + ("-mutant" if a.mutant else "") + ("-crash" if a.crash else "")
            + ("-driver" if a.driver else ""))
    C.Scenario(name, "player exit codes and toasts").run(lambda sc: body(sc, a.mutant, a.crash, a.driver))
