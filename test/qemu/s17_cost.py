#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 17 cost (docs/design.md §6.11): what scanout page flips cost per frame,
and that they change no emulator output.

Two boots run the same bench file: one in-player job per core (bench mode:
no pacing, the frame time is the core plus the present), once with flips
(default) and once with /system/frog2000-noflip.  Under -icount the guest
clock follows executed instructions (shift=1: 2 ns per instruction), so the
frame time difference is the instruction cost of the flip path (the
hardware GE in the board model finishes in 100 us of guest time, long
before the next frame's present, so no wait is counted).  Device time is
about 1.4x the guest time per instruction (cost model: 2.6 cycles
per instruction at 918 MHz), before cache misses.

Checks: every job ok in both boots, video and audio hashes equal between
the boots (flips change nothing in the emulation), and the flip boot's
"player flip on" marker per job.  Reports frame_us and present_us per core.
The flip boot's player_flip line (docs/design.md §6.11 "Cost"): the next frame's
page is chosen without staging the previous one (avoided >= 90% of the
measured frames), the staging needs no GE wait of its own (syncs=0: the
CPU staging's fence already finished the GE's work), the per-frame flip
calls read no clock (clock_reads=0) and at most one GMA register per
commit plus the mask re-read every 64 commits (gma_reads).
S17C_FLIPCHECK=0 skips these checks (players of older cards, whose
player_flip line differs or is absent).

Cost model (S17C_PLUGIN=<qemu contrib libcache.so>): two more boots per
tag with --frames=0, all four under the cache plugin over the whole system
(kernel included; L1 16 KiB 2-way 16 B lines, the device geometry), and
(frames N - frames 0) / (N * jobs) gives instructions, D-misses and
I-misses per measured frame; cost.txt adds the device model
    us = (2.00*insns + 53.36*dmiss + 158.51*imiss) / 918
for flip and noflip and their difference (uncached MMIO latency and
syscall entry costs beyond their instructions are not modelled).  Run one
system at a time (S17_SYSTEMS=gb) with S17C_FRAMES=1000 or more: the
boots before the job are not bit-identical, the per-frame noise is about
(boot difference) / N.
S17C_FRAMES (default 300) frames per job after 30 warm-up frames.
Artefacts: $OUT/test/s17-cost/{cost.txt,flip.txt,noflip.txt}
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

ORDER = ["nes", "gb", "genesis", "gba", "snes"]
R_FLIP = re.compile(r"player_flip on=(\d+) syncs=(\d+) avoided=(\d+) commits=(\d+) "
                    r"latch_timeouts=(\d+) gma_reads=(\d+) clock_reads=(\d+)")
MODEL = (2.00, 53.36, 158.51, 918.0)
R_RES = re.compile(r"# result job=(\d+) status=(\S+) mean_ms=(\S+) speed_pct=\S+ video_hash=(\S+) "
                   r"audio_hash=(\S+) binary=player:(\S+)")


def plugin_sum(path):
    """contrib cache plugin: "core #, daccess, dmiss, drate, iaccess, imiss, irate"."""
    for line in open(path, errors="replace"):
        t = line.split()
        if len(t) >= 7 and (t[0] == "sum" or t[0] == "0") and t[1].isdigit():
            return int(t[1]), int(t[2]), int(t[4]), int(t[5])
    return None


def run(sc, tag, trees, njobs, plugin=None):
    img = C.image("s17-cost-" + tag, trees)
    extra = None
    if plugin:
        extra = ["-plugin", plugin + ",dcachesize=16384,dassoc=2,dblksize=16,icachesize=16384,"
                 "iassoc=2,iblksize=16,evict=lru,limit=0", "-d", "guest_errors,unimp,plugin"]
    m = sc.machine(img, C.ASD, props={"gma-oracle": "on"}, sub=tag, extra=extra)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.goto_system(sc, m, r"bench\w*")
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"frog2000: screen=bench", C.STEP_TIMEOUT, since=mark)
    m.gsleep(0.5)
    mark = m.mark()
    m.press("a")
    C.wait_or_fail(m, r"frog2000: launch bench", C.STEP_TIMEOUT, since=mark)
    C.wait_or_fail(m, r"frog2000: screen=", 3600, since=mark + 1)
    m.gsleep(1.0)
    m.close()
    res = os.path.join(sc.dir, tag + ".txt")
    fq.pull(img, "/bench/results/s17c-001.txt", res)
    text = open(res, errors="replace").read()
    jobs = {}
    for blk in text.split("## job ")[1:]:
        r = R_RES.search(blk)
        if not r:
            continue
        sp = re.search(r"player_split run_us=(\S+) present_us=(\S+)", blk)
        fu = re.search(r"frame_us mean=(\S+)", blk)
        jobs[r.group(6)] = {"status": r.group(2), "video": r.group(4), "audio": r.group(5),
                            "frame_us": float(fu.group(1)) if fu else None,
                            "present_us": float(sp.group(2)) if sp else None,
                            "flip": R_FLIP.search(blk)}
    log = open(os.path.join(m.outdir, "timeline.txt"), errors="replace").read() \
        if os.path.isfile(os.path.join(m.outdir, "timeline.txt")) else ""
    cache = plugin_sum(m.log) if plugin else None
    if plugin:
        sc.check(cache is not None, "%s: cache plugin summary in %s" % (tag, m.log))
    return jobs, log.count("player flip on"), log.count("player flip unavailable err=-1"), cache


def body(sc):
    C.need_real_launcher()
    C.need_dev_image()
    if not any("gma-oracle=" in l for l in os.popen(fq.QEMU + " -M sf2000,help 2>&1")):
        raise C.Skip("board model without gma-oracle (tools/qemu-sf2000/build.sh)")
    systems = [s for s in os.environ.get("S17_SYSTEMS", ",".join(ORDER)).split(",") if s]
    cores = [C.CORES[s] for s in systems]
    C.need_players(sorted(set(cores)))
    frames = int(os.environ.get("S17C_FRAMES", "300"))
    o = C.overlay("s17c-players")
    for core in sorted(set(cores)):
        C.put(o, "system/cores/frog2000-" + core, src=C.player(core), mode=0o755)
    plugin = os.environ.get("S17C_PLUGIN") or None
    flipcheck = os.environ.get("S17C_FLIPCHECK", "1") == "1"

    def bench(n, name):
        jobs = "".join("player:%s rom:%s --warmup=30 --frames=%d\n" % (C.CORES[s], C.ROM_FOR[s], n)
                       for s in systems)
        # one "bench" overlay directory: each call replaces the previous
        # one, so build the frames=0 boots' overlay only after the others
        return C.bench_overlay({"s17c.fbench": "# Frog2000 QEMU scenario 17 cost (%s)\n" % name + jobs})

    b = bench(frames, "s17c-bench")
    trees = [C.sd_tree(), C.debug_overlay(), C.rom_overlay(systems), o, b]
    nf = C.overlay("s17c-noflip")
    C.put(nf, "system/frog2000-noflip", data="")
    a, on_a, na_a, ca = run(sc, "flip", trees, len(systems), plugin)
    z, on_z, na_z, cz = run(sc, "noflip", trees + [nf], len(systems), plugin)
    if plugin:
        b0 = bench(0, "s17c-bench0")
        trees0 = [C.sd_tree(), C.debug_overlay(), C.rom_overlay(systems), o, b0]
        _, _, _, ca0 = run(sc, "flip-f0", trees0, len(systems), plugin)
        _, _, _, cz0 = run(sc, "noflip-f0", trees0 + [nf], len(systems), plugin)
    if flipcheck:
        sc.check(on_a == len(systems) and na_z == len(systems),
                 "flips on in every flip job (%d) and off in every noflip job (%d)" % (on_a, na_z))
    else:  # S17C_FLIPCHECK=0 also measures players without flips (noise baseline)
        sc.log("flip jobs with flips on: %d, noflip jobs with flips off: %d" % (on_a, na_z))
    out = open(os.path.join(sc.dir, "cost.txt"), "w")
    out.write("%-16s %12s %12s %9s %12s %12s %9s %s\n" % ("core", "frame_us_flip", "frame_us_old",
              "d_us", "present_flip", "present_old", "d_us", "hashes"))
    rows = []
    for core in cores:
        f, n = a.get(core), z.get(core)
        sc.check(f is not None and n is not None and f["status"] == "ok" and n["status"] == "ok",
                 "%s: the job ran in both boots" % core)
        same = f["video"] == n["video"] and f["audio"] == n["audio"]
        sc.check(same, "%s: video/audio hashes equal with and without flips (%s/%s)"
                 % (core, f["video"], f["audio"]))
        d = f["frame_us"] - n["frame_us"]
        dp = f["present_us"] - n["present_us"]
        out.write("%-16s %12.1f %12.1f %+9.1f %12.1f %12.1f %+9.1f %s\n" % (
            core, f["frame_us"], n["frame_us"], d, f["present_us"], n["present_us"], dp,
            "equal" if same else "DIFFER"))
        fl = f.get("flip")
        if flipcheck:
            ok = fl is not None and fl.group(1) == "1"
            sc.check(ok and int(fl.group(3)) >= 0.9 * frames,
                     "%s: the next page is chosen without staging the previous one (%s)"
                     % (core, fl.group(0) if fl else "no player_flip line"))
            if ok:
                commits = int(fl.group(4))
                sc.check(fl.group(2) == "0", "%s: the staging needs no GE wait of its own (syncs=%s)"
                         % (core, fl.group(2)))
                sc.check(fl.group(7) == "0", "%s: no clock read on the per-frame flip path "
                         "(clock_reads=%s)" % (core, fl.group(7)))
                sc.check(int(fl.group(6)) <= commits + 2 * (commits // 64) + 2,
                         "%s: at most one GMA register read per commit (gma_reads=%s commits=%d)"
                         % (core, fl.group(6), commits))
        rows.append("%s %+.1fus" % (core, d))
    if plugin and ca and cz and ca0 and cz0:
        n = float(frames * len(systems))
        A, B, Cc, MHZ = MODEL

        def per(c1, c0):
            return [(x - y) / n for x, y in zip(c1, c0)]
        pf, pz = per(ca, ca0), per(cz, cz0)
        out.write("\ncost model per measured frame (whole system, %d frames x %d jobs):\n"
                  % (frames, len(systems)))
        out.write("%-8s %12s %10s %10s %10s\n" % ("boot", "insns", "dmiss", "imiss", "model_us"))
        mus = {}
        for tag, p in (("flip", pf), ("noflip", pz)):
            mus[tag] = (A * p[2] + B * p[1] + Cc * p[3]) / MHZ
            out.write("%-8s %12.0f %10.1f %10.1f %10.2f\n" % (tag, p[2], p[1], p[3], mus[tag]))
        out.write("%-8s %+12.0f %+10.1f %+10.1f %+10.2f\n" % (
            "delta", pf[2] - pz[2], pf[1] - pz[1], pf[3] - pz[3], mus["flip"] - mus["noflip"]))
        out.write("frames=0 boots (noise and one-off costs; whole boot): flip-noflip insns %+d "
                  "dmiss %+d imiss %+d\n" % (ca0[2] - cz0[2], ca0[1] - cz0[1], ca0[3] - cz0[3]))
        rows.append("model flip %+.2fus/frame" % (mus["flip"] - mus["noflip"]))
    out.close()
    sc.log(open(os.path.join(sc.dir, "cost.txt")).read())
    return "; ".join(rows)


if __name__ == "__main__":
    C.Scenario("s17-cost", "scanout page flips: per-frame cost and unchanged hashes").run(body)
