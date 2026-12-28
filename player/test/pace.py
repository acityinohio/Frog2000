#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""player/test/pace.py: the render-skip and pacing model (docs/design.md §6.8).

Runs the qemu FROG_HOST player in normal play (pacer, render-skip, audio
sustain: the real player code) with FROG_HOST_PACE (host/host_io.c): every
emulated frame advances the virtual clock by a cost taken from a trace, one
cost when the frame is rendered and one when it is render-skipped, and the
PCM stand-in is a DMA ring drained at the sink rate in virtual time.  So the
player sees exactly the frame times the trace describes and reacts as it
would on the device.

The trace is synthetic, drawn from a device frame-time distribution
(--mean/--p50/--p90/--p99/--max, ms, as frogbench prints them) with
scene-like correlation (Gaussian copula, AR(1) rho), plus --overhead ms per
rendered frame; a skipped frame costs --skip-ratio times the rendered one
(the part a render-skip cannot remove: CPU, APU, GSU).

Prints, over frames --from..--to (past the start-up):
  emulated speed % (frames per virtual second / the core's fps),
  displayed fps, skipped %, ring underruns, starved ms, sustain blocks
  and sustained ms (from the speed marker), lowest ring delay.

usage: pace.py CORE SYS ROM --mean M --p50 .. --p90 .. --p99 .. --max ..
               [--skip-ratio K] [--overhead MS] [--rho R] [--seed S]
               [--from F] [--to T] [--player PATH] [--label NAME]
"""
import argparse
import math
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCR = FROG2000 + "/build"
OUT = os.environ.get("OUT") or os.environ.get("FROG2000_OUT") or SCR + "/out"
QEMU = os.environ.get("FROG2000_QEMU_USER", SCR + "/in/qemu-user/inst/bin/qemu-mipsel")


def inv_cdf(knots):
    """Piecewise-linear inverse CDF through (u, q) knots."""
    def f(u):
        for (u0, q0), (u1, q1) in zip(knots, knots[1:]):
            if u <= u1:
                return q0 + (q1 - q0) * (u - u0) / (u1 - u0)
        return knots[-1][1]
    return f


def fit_knots(a):
    """Knots u=0,.5,.9,.99,1 with the 0-quantile chosen so the mean matches
    (clamped to [0.3 p50, p50])."""
    def mean_of(q0):
        k = [(0.0, q0), (0.5, a.p50), (0.9, a.p90), (0.99, a.p99), (1.0, a.max)]
        return sum((q0_ + q1_) / 2 * (u1 - u0) for (u0, q0_), (u1, q1_) in zip(k, k[1:])), k
    lo, hi = 0.3 * a.p50, a.p50
    for _ in range(60):
        mid = (lo + hi) / 2
        m, _ = mean_of(mid)
        if m > a.mean:
            hi = mid
        else:
            lo = mid
    m, k = mean_of((lo + hi) / 2)
    return k, m


def trace(a, n):
    knots, fitted_mean = fit_knots(a)
    f = inv_cdf(knots)
    rnd = random.Random(a.seed)
    z = rnd.gauss(0, 1)
    s = math.sqrt(1 - a.rho * a.rho)
    rows = []
    for _ in range(n):
        z = a.rho * z + s * rnd.gauss(0, 1)
        u = 0.5 * (1 + math.erf(z / math.sqrt(2)))
        r = f(u) + a.overhead
        rows.append((int(r * 1000), int(r * a.skip_ratio * 1000)))
    return rows, knots, fitted_mean


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("core")
    ap.add_argument("sys")
    ap.add_argument("rom")
    for k in ("mean", "p50", "p90", "p99", "max"):
        ap.add_argument("--" + k, type=float, required=True)
    ap.add_argument("--skip-ratio", type=float, default=0.35)
    ap.add_argument("--overhead", type=float, default=0.1)
    ap.add_argument("--rho", type=float, default=0.98)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--from", dest="frm", type=int, default=600)
    ap.add_argument("--to", type=int, default=6600)
    ap.add_argument("--player")
    ap.add_argument("--label", default="")
    ap.add_argument("--keep", help="copy the run's stderr (pace lines) and markers here")
    a = ap.parse_args()
    player = a.player or "%s/player/qemu/frog2000-%s" % (OUT, a.core)
    rows, knots, fm = trace(a, a.to + 64)
    wd = tempfile.mkdtemp(prefix="pace-")
    try:
        with open(wd + "/trace", "w") as f:
            f.write("".join("%d %d\n" % r for r in rows))
        e = {"FROG_HOST_PACE": wd + "/trace", "FROG_HOST_PACE_REPORT": "1",
             "FROG_HOST_MARK_FILE": wd + "/marks", "FROG_HOST_STOP_FRAME": str(a.to + 2),
             "FROG_HOST_HANG_S": "600", "FROG_HOST_BATT_RAW": "200", "FROG_HOST_COST": "1",
             "FROG_HOST_DEBUG": "1",
             "PATH": os.environ.get("PATH", "/usr/bin:/bin")}
        sdfx = OUT + "/player/fx/sd"
        os.makedirs(sdfx, exist_ok=True)
        p = subprocess.run([QEMU, "-cpu", "24Kc", player, "--system=" + a.sys,
                            "--rom=" + a.rom, "--key=pace", "--name=Pace"],
                           env=e, cwd=wd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=3600)
        err = p.stderr.decode(errors="replace")
        marks = open(wd + "/marks").read() if os.path.exists(wd + "/marks") else ""
        if a.keep:
            os.makedirs(a.keep, exist_ok=True)
            with open(a.keep + "/stderr", "w") as f:
                f.write(err)
            with open(a.keep + "/marks", "w") as f:
                f.write(marks)
            shutil.copy(wd + "/trace", a.keep + "/trace")
    finally:
        shutil.rmtree(wd, ignore_errors=True)
        # the run's own battery save, if the game made one
        for d in ("save", "states"):
            pth = os.path.join(OUT, "player/fx/sd", d)
            for root, _, files in os.walk(pth):
                for fn in files:
                    if fn.startswith("pace."):
                        os.unlink(os.path.join(root, fn))
    pace = {}
    for l in err.splitlines():
        if l.startswith("pace f="):
            d = dict(kv.split("=", 1) for kv in l.split()[1:])
            pace[int(d["f"])] = {k: int(v) for k, v in d.items()}
    fps = re.search(r"player running fps=([0-9.]+)", marks)
    fps = float(fps.group(1)) if fps else 60.0
    # the stream's rate (44.1 kHz for Standard since round 4)
    hz = re.search(r"player running .* audio_hz=(\d+)", marks)
    khz = int(hz.group(1)) / 1000.0 if hz else 32.0
    if a.frm not in pace or a.to not in pace:
        print("pace.py: run incomplete (rc=%s)\n%s" % (p.returncode, err[-2000:]))
        return 1
    A, B = pace[a.frm], pace[a.to]
    n = B["f"] - A["f"]
    vs = (B["virt_us"] - A["virt_us"]) / 1e6
    mind = min(pace[f]["min_delay"] for f in range(a.frm + 1, a.to + 1)
               if f in pace and pace[f]["min_delay"] >= 0)
    sp = [tuple(int(x) for x in m.groups()) for m in re.finditer(
        r"speed skipped=(\d+) late=(\d+) underruns=(\d+) sustain=(\d+) sustained=(\d+)", marks)]
    # speed markers are every 600 frames: the window's first and last
    s_first = sp[a.frm // 600 - 1] if a.frm >= 600 and len(sp) >= a.frm // 600 else (0,) * 5
    s_last = sp[a.to // 600 - 1] if len(sp) >= a.to // 600 else sp[-1]
    sus_ev = s_last[3] - s_first[3]
    sus_ms = (s_last[4] - s_first[4]) / khz
    rendered = B["rendered"] - A["rendered"]
    print("%s skip_ratio=%.2f trace_mean=%.2fms speed=%.1f%% displayed_fps=%.1f skipped=%.1f%% "
          "underruns=%d starved_ms=%.1f sustain_blocks=%d sustained_ms=%.0f min_delay=%d "
          "(frames %d-%d, %.1f s virtual)" % (
              a.label or os.path.basename(a.rom), a.skip_ratio, fm + a.overhead,
              100.0 * n / vs / fps, rendered / vs, 100.0 * (n - rendered) / n,
              B["underruns"] - A["underruns"], (B["starved"] - A["starved"]) / khz,
              sus_ev, sus_ms, mind, a.frm, a.to, vs))
    return 0


if __name__ == "__main__":
    sys.exit(main())
