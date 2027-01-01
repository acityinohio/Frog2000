#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""player/test/ratectl.py: the audio rate control (lib frog_resample.c
frog_ratectl via player.c audio_refill_sustain, docs/design.md §6.5) under speed
transitions.  The stream runs at 44.1 kHz (Standard) and the
queue bounds are in ms (target 176 ms, dead band +-15 ms; 247 and 219 ms
are 7900 and 7000 frames at the earlier 32 kHz).

Runs the qemu FROG_HOST player in normal play with the pacing model
(FROG_HOST_PACE, host/host_io.c: the virtual clock advances by a per-frame
cost from a trace and the PCM stand-in is a ring drained at the sink rate)
and FROG_HOST_RATE_TRACE=1 (one "ratectl" line per rate update: delay,
smoothed delay, trim, output rate, nominal).  Each scenario is a frame-cost
trace (render cost = skip cost, so a slow frame cannot be skipped away):

  full      12 ms frames: full speed.  The output rate must be exactly the
            nominal rate from 10 s on, no sustain.
  step      full speed, 2 s at 20 ms frames (83%), full speed for 60 s: back
            to exactly nominal and the delay near the target within 15 s,
            and it stays there (the dead-band integrator, with a
            +5% allowance, swung +-5% in a 6-10 s limit cycle forever).
  slow96    a core at 96% speed for 40 s then full speed for 40 s: from
            20 s on a steady stretch (pitch constant within 0.3%) that ends
            at the +4.17% that such a core needs, no sustain, then back to
            nominal without overfilling the ring.  (Its limit of +5% is only
            0.8% more than the need, so filling the queue again takes long.)
  slow83then 20 s at 83% (the stretch held at its limit) then full speed:
            the trim must not have wound up (ring under 7000 frames).
  jitter    full speed, frame times 8..16 ms and a 30 ms spike every 5 s:
            the rate within 0.3% (5 cents) of nominal, no sustain.
  slow83    20 ms frames (83%): beyond the +5% stretch, the sustain repeats
            keep the ring from running empty.
  repair    full speed; from 20 s, 8 times every 7.3 s, the ring's pointer
            stands still for 230 ms and the driver's `health` stand-in then
            reports a repair
            (FROG_HOST_PCM_STALL, the QEMU frozen-at-ms fault).  The player
            notices each within 0.4 s: one catch-up (game audio left out), and
            from then on the pitch stays within the normal +-0.5 % (no
            -3.1 % recovery dip), the queue does not undershoot (no repeat
            block, never under 120 ms) and is back near the target within
            1.5 s.
  startfail the stream's first START fails (FROG_HOST_PCM_START_FAIL=1):
            the player retries within a second and then plays normally.

usage: ratectl.py [--player PATH] [--rom ROM] [--only NAME] [--keep DIR]
Exit 0 when every check passes, 77 (SKIP) when the game, the player or
qemu-user is missing.  Takes about half a minute (gothicvania, from
$FROG2000_ROMS/snes, default build/roms/snes).
"""
import argparse
import os
import shutil
import subprocess
import sys
import tempfile

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
SCR = FROG2000 + "/build"
OUT = os.environ.get("OUT") or os.environ.get("FROG2000_OUT") or SCR + "/out"
QEMU = os.environ.get("FROG2000_QEMU_USER", SCR + "/in/qemu-user/inst/bin/qemu-mipsel")
ROM = os.environ.get("FROG2000_ROMS", SCR + "/roms") + "/snes/gothicvania.sfc"
FPS = 60.0988
FRAME_MS = 1000.0 / FPS


def run(player, rom, costs, keep=None, label="run", stall=None, extra=None):
    wd = tempfile.mkdtemp(prefix="ratectl-")
    try:
        with open(wd + "/trace", "w") as f:
            for c in costs + costs[-1:] * 64:
                us = int(round(c * 1000))
                f.write("%d %d\n" % (us, us))
        env = {"FROG_HOST_PACE": wd + "/trace", "FROG_HOST_PACE_REPORT": "600",
               "FROG_HOST_MARK_FILE": wd + "/marks",
               "FROG_HOST_STOP_FRAME": str(len(costs)), "FROG_HOST_HANG_S": "600",
               "FROG_HOST_BATT_RAW": "200", "FROG_HOST_COST": "1",
               "FROG_HOST_RATE_TRACE": "1", "FROG_HOST_DEBUG": "1", "PATH": "/usr/bin:/bin"}
        env.update(extra or {})
        if stall:
            par = wd + "/sys/module/snd_sf2000/parameters"
            os.makedirs(par)
            for n in ("sound", "level"):
                open(par + "/" + n, "w").close()
            open(par + "/health", "w").write(
                "cfg=standard rung=0 floor=0 state=running level=3 rate=44100 "
                "starts=1 reinit=0 rungup=0\n")
            env["FROG_HOST_SND_SYS"] = wd + "/sys"
            env["FROG_HOST_PCM_STALL"] = stall
        p = subprocess.run([QEMU, "-cpu", "24Kc", player, "--system=snes",
                            "--rom=" + rom, "--key=ratectl", "--name=Ratectl"],
                           env=env, cwd=wd, stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=3600)
        err = p.stderr.decode(errors="replace")
        marks = open(wd + "/marks").read() if os.path.exists(wd + "/marks") else ""
        if keep:
            os.makedirs(keep, exist_ok=True)
            open(os.path.join(keep, label + ".stderr"), "w").write(err)
            open(os.path.join(keep, label + ".marks"), "w").write(marks)
    finally:
        shutil.rmtree(wd)
    rows = []
    for line in err.splitlines():
        if line.startswith("ratectl "):
            d = {}
            for kv in line.split()[1:]:
                k, v = kv.split("=", 1)
                d[k] = int(v)
            d["f"] = d["n"] * 8 + 16  # two skipped updates while priming
            rows.append(d)
    under = 0
    for line in err.splitlines():
        if line.startswith("pace f="):
            under = int(dict(kv.split("=", 1) for kv in line.split()[1:])["underruns"])
    sustain = [int(x) for x in __import__("re").findall(r"sustain=(\d+) sustained", marks)]
    # sustain blocks counted from frame 600 (the speed marker every 600
    # frames): the start-up priming may sustain once
    if stall or extra:
        return rows, under, (sustain[-1] - sustain[0] if sustain else 0), marks
    return rows, under, (sustain[-1] - sustain[0] if sustain else 0)


def window(rows, a, b):
    return [r for r in rows if a <= r["f"] < b]


def pct(rate, nominal):
    return 100.0 * (rate - nominal) / nominal


class Check:
    def __init__(self):
        self.failed = 0

    def ok(self, cond, what, detail=""):
        print("%s %s%s" % ("ok  " if cond else "FAIL", what, ("  [%s]" % (detail,)) if detail != "" else ""))
        if not cond:
            self.failed += 1


def summary(rows, a, b):
    w = window(rows, a, b)
    if not w:
        return None
    nom = w[0]["nominal"]
    return {"n": len(w), "rate_min": min(r["rate"] for r in w), "rate_max": max(r["rate"] for r in w),
            "dmin": min(r["delay"] for r in w), "dmax": max(r["delay"] for r in w),
            # the queue in ms at the stream's rate (44.1 kHz)
            "msmin": min(r["delay"] for r in w) * 1000.0 / nom,
            "msmax": max(r["delay"] for r in w) * 1000.0 / nom,
            "pmin": pct(min(r["rate"] for r in w), nom), "pmax": pct(max(r["rate"] for r in w), nom),
            "exact": all(r["rate"] == nom for r in w),
            "near": all(abs(r["rate"] - nom) * 1000 <= nom for r in w)}


def fmt(s):
    return "rate %+.2f..%+.2f%% delay %.0f..%.0f ms" % (s["pmin"], s["pmax"], s["msmin"],
                                                       s["msmax"])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--player", default=OUT + "/player/qemu/frog2000-snes")
    ap.add_argument("--rom", default=ROM)
    ap.add_argument("--only")
    ap.add_argument("--keep")
    a = ap.parse_args()
    for path, how in ((QEMU, "tools/fetch.sh --qemu"), (a.rom, "tools/fetch.sh --tests"),
                      (a.player, "sh player/build.sh snes")):
        if not os.path.exists(path):
            print("ratectl: SKIP no %s (get it with: %s)" % (path, how))
            return 77
    ck = Check()
    slow96 = FRAME_MS / 0.96

    def want(n):
        return not a.only or a.only == n

    if want("full"):
        rows, under, sus = run(a.player, a.rom, [12.0] * 1800, a.keep, "full")
        s = summary(rows, 600, 1800)
        print("full:", fmt(s), "underruns", under, "sustain", sus)
        ck.ok(s["exact"], "full speed: exactly the nominal rate from 10 s", fmt(s))
        ck.ok(under == 0 and sus == 0, "full speed: no underrun, no sustain", (under, sus))
    if want("step"):
        costs = [12.0] * 1200 + [20.0] * 120 + [12.0] * 3600
        rows, under, sus = run(a.player, a.rom, costs, a.keep, "step")
        t = summary(rows, 1320, 2220)
        s = summary(rows, 2220, 4920)
        e = summary(rows, 2820, 4920)
        print("step: transition", fmt(t), "| settled", fmt(s), "| end", fmt(e),
              "underruns", under, "sustain", sus)
        ck.ok(s["near"], "after a 2 s slowdown: within 0.1% of nominal from 15 s later", fmt(s))
        ck.ok(e["exact"], "after a 2 s slowdown: exactly nominal from 25 s later to the end", fmt(e))
        ck.ok(s["msmax"] - s["msmin"] <= 30 and abs((s["msmax"] + s["msmin"]) / 2 - 176) <= 15,
              "after a 2 s slowdown: the delay stays in the dead band (176 +- 15 ms)", fmt(s))
        ck.ok(t["msmax"] < 247 and under == 0, "transition: ring never full or empty", fmt(t))
    if want("slow96"):
        costs = [slow96] * 2400 + [12.0] * 2400
        rows, under, sus = run(a.player, a.rom, costs, a.keep, "slow96")
        s = summary(rows, 1200, 2400)
        e = summary(rows, 2280, 2400)
        t = summary(rows, 2400, 3300)
        f = summary(rows, 3300, 4800)
        g = summary(rows, 3900, 4800)
        print("slow96: slow", fmt(s), "| transition", fmt(t), "| fast", fmt(f), "underruns", under, "sustain", sus)
        ck.ok(3.0 <= s["pmin"] and s["pmax"] <= 5.0 and s["pmax"] - s["pmin"] <= 0.3,
              "96% speed: steady stretch of about 4.2% from 20 s on (within 0.3%)", fmt(s))
        ck.ok(abs(e["pmin"] - 100 / 24) <= 0.05 and abs(e["pmax"] - 100 / 24) <= 0.05,
              "96% speed: it ends at what this speed needs (4.17%)", fmt(e))
        ck.ok(sus == 0 and under == 0, "96% speed: no sustain, no underrun", (under, sus))
        ck.ok(t["msmax"] < 247, "back to full speed: the ring does not overfill", fmt(t))
        ck.ok(f["near"], "back to full speed: within 0.1% of nominal from 15 s later", fmt(f))
        ck.ok(g["exact"], "back to full speed: exactly nominal from 25 s later", fmt(g))
    if want("slow83then"):
        costs = [20.0] * 1200 + [12.0] * 2400
        rows, under, sus = run(a.player, a.rom, costs, a.keep, "slow83then")
        t = summary(rows, 1200, 2100)
        f = summary(rows, 2100, 3600)
        print("slow83then: transition", fmt(t), "| fast", fmt(f), "underruns", under)
        ck.ok(t["msmax"] < 219 and under == 0,
              "20 s at 83% then full speed: the trim has not wound up (queue under 219 ms)", fmt(t))
        ck.ok(f["near"], "20 s at 83% then full speed: within 0.1% of nominal from 15 s later", fmt(f))
    if want("jitter"):
        # Full speed on average with frame times spread 8..16 ms (scene
        # load spikes of 30 ms every 5 s): no pitch wobble beyond 0.1%.
        import random
        rnd = random.Random(7)
        costs = [rnd.uniform(8.0, 16.0) if i % 300 else 30.0 for i in range(2400)]
        rows, under, sus = run(a.player, a.rom, costs, a.keep, "jitter")
        s = summary(rows, 600, 2400)
        print("jitter:", fmt(s), "underruns", under, "sustain", sus)
        # a 30 ms spike loses ~430 frames of ring, made up over a few s
        ck.ok(s["pmax"] <= 0.3 and s["pmin"] >= -0.3,
              "full speed with jitter and spikes: within 0.3% (5 cents) of nominal", fmt(s))
        ck.ok(under == 0 and sus == 0, "full speed with jitter and spikes: no sustain", (under, sus))
    if want("slow83"):
        rows, under, sus = run(a.player, a.rom, [20.0] * 1800, a.keep, "slow83")
        s = summary(rows, 600, 1800)
        print("slow83:", fmt(s), "underruns", under, "sustain", sus)
        ck.ok(under == 0 and sus > 0, "83% speed: sustained, never empty", (under, sus))
        # the refill fires at the 72 ms low mark (a delay reading
        # can sit a frame's worth under it, never far below)
        ck.ok(s["msmin"] >= 55, "83% speed: refilled at the 72 ms low mark (delay >= 55 ms)",
              fmt(s))
        ck.ok(s["pmax"] <= 5.0 and s["pmin"] >= 4.0, "83% speed: the stretch is held at +5%", fmt(s))
    if want("repair"):
        # 8 stalls, one every 7.3 s: the repairs are seen at different
        # phases of the 8-frame update interval
        nst = 8
        rows, under, sus, marks = run(a.player, a.rom, [12.0] * (1200 + nst * 440 + 300),
                                      a.keep, "repair", stall="20000:230:7300:%d" % nst)
        starts = [i for i, r in enumerate(rows) if r.get("skip", 0) and
                  (i == 0 or not rows[i - 1].get("skip", 0))]
        nrep = marks.count("audio driver repair")
        print("repair: repairs", nrep, "catch-ups", len(starts), "underruns", under,
              "sustain", sus)
        ck.ok(nrep == nst and len(starts) == nst,
              "repair: the player saw each repair and caught up once", (nrep, len(starts)))
        # each repair is seen soon (health is polled every 100 ms while the
        # queue is off its target, else once a second): the recovery regime
        # the stall started runs for at most 3 updates (0.4 s) before it
        lags = []
        for i0 in starts:
            k = i0 - 1
            while k >= 0 and rows[k]["wide"]:
                k -= 1
            lags.append(i0 - 1 - k)
        print("repair: recovery regime before each catch-up for %s updates" % lags)
        ck.ok(lags and max(lags) <= 3, "repair: each repair seen within 0.4 s of the dip",
              max(lags) if lags else "-")
        worst = None
        for j, i0 in enumerate(starts):
            post = rows[i0:starts[j + 1] - 30] if j + 1 < len(starts) else rows[i0:]
            nom = post[0]["nominal"]
            pmin = min(pct(r["rate"], nom) for r in post)
            pmax = max(pct(r["rate"], nom) for r in post)
            msmin = min(r["delay"] for r in post[2:]) * 1000.0 / nom
            back = next((k for k, r in enumerate(post)
                         if abs(r["delay"] * 1000.0 / nom - 176) < 20), 999)
            w = (pmin, pmax, msmin, back)
            if worst is None:
                worst = list(w)
            else:
                worst = [min(worst[0], pmin), max(worst[1], pmax), min(worst[2], msmin),
                         max(worst[3], back)]
        if worst:
            print("repair: after the catch-ups rate %+.2f..%+.2f%% delay min %.0f ms, back "
                  "after at most %d updates" % tuple(worst))
            ck.ok(worst[0] >= -0.5 and worst[1] <= 0.5,
                  "repair: no pitch dip after any catch-up (within +-0.5%)",
                  "%+.2f..%+.2f" % (worst[0], worst[1]))
            ck.ok(worst[2] >= 120, "repair: no undershoot (delay >= 120 ms)", "%.0f" % worst[2])
            ck.ok(worst[3] <= 11, "repair: back near the target within 1.5 s", worst[3])
        ck.ok(sus == 0 and under == 0, "repair: no sustain, no underrun", (under, sus))
    if want("startfail"):
        # the first START fails (the stream stays prepared): the player
        # retries within a second and plays, no sustain afterwards
        rows, under, sus, marks = run(a.player, a.rom, [12.0] * 900, a.keep, "startfail",
                                      extra={"FROG_HOST_PCM_START_FAIL": "1"})
        s = summary(rows, 300, 900)
        print("startfail:", fmt(s) if s else "-", "retried", marks.count("audio start retried"))
        ck.ok(marks.count("audio start retried: playing") == 1,
              "start failed: retried once and playing", marks.count("audio start retried"))
        ck.ok(s is not None and abs((s["msmax"] + s["msmin"]) / 2 - 176) <= 20 and s["near"],
              "start failed: then the queue at its target and the rate nominal",
              fmt(s) if s else "-")
    print("ratectl: %s (%d failed)" % ("PASS" if not ck.failed else "FAIL", ck.failed))
    return 1 if ck.failed else 0


if __name__ == "__main__":
    sys.exit(main())
