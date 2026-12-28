#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 8 (docs/design.md §9.4): the Benchmark entry runs a 3-job file (2 headless, 1 player).

/bench/ gets the Frog2000 frogbench-run and two frogbench-<core>-frog2000
binaries from $OUT/bench/device plus test2.fbench with one short headless
job each (rom:<sys>/<file>, --warmup=10 --frames=60) and one in-player job
(player:gambatte on the gambatte job's ROM and frames, so the real
player's bench mode runs under the real kernel, GE and vfork).  SYSTEMS
must show a Benchmark row; A on it opens the bench list, A runs
test2.fbench; when the launcher is back, /bench/results/test2-001.txt must
hold real results (bench/test/check_results.py): "## summary
jobs=3 ok=3 skipped=0 failed=0", a hash=v2 and a frame_us mean= line per
job, and the player job's hash equal to frogbench-gambatte-frog2000's.
Needs the real launcher, frog2000-gambatte and the Frog2000 bench binaries.
Artefacts: $OUT/test/s08-bench/{results.txt,...}
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

sys.path.insert(0, os.path.join(fq.FROG2000, "bench", "test"))
import check_results  # noqa: E402  (bench/test, read only)

SYS_OF = {c: s for s, c in C.CORES.items() if s != "gbc"}


def body(sc):
    C.need_real_launcher()
    C.need_dev_image()
    dev = C.BENCH_DIR
    cands = sorted(f for f in (os.listdir(dev) if os.path.isdir(dev) else [])
                   if f.startswith("frogbench-") and f.endswith("-frog2000"))
    jobs = []
    for f in cands:
        core = f[len("frogbench-"):-len("-frog2000")]
        if core in SYS_OF and len(jobs) < 2:
            s = SYS_OF[core]
            jobs.append("%s rom:%s/%s --frog2000 --warmup=10 --frames=60\n"
                        % (f, s, os.path.basename(C.ROM_FOR[s])))
    if len(jobs) < 2:
        raise C.Skip("fewer than two frogbench-*-frog2000 binaries in %s" % dev)
    if "frogbench-gambatte-frog2000" not in [j.split()[0] for j in jobs]:
        raise C.Skip("no frogbench-gambatte-frog2000 in %s for the player job's twin" % dev)
    C.need_players(["gambatte"])
    # the real player in bench mode, on the gambatte job's ROM and frames
    jobs.append("player:gambatte rom:gb/%s --warmup=10 --frames=60\n" % os.path.basename(C.ROM_FOR["gb"]))
    b = C.bench_overlay({"test2.fbench": "# Frog2000 QEMU scenario 8\n" + "".join(jobs)})
    C.put(b, "system/cores/frog2000-gambatte", src=C.player("gambatte"), mode=0o755)
    systems = sorted({j.split()[1].split(":")[1].split("/")[0] for j in jobs})
    img = C.image("s08-bench", [C.sd_tree(), C.debug_overlay(), C.rom_overlay(systems), b])
    m = sc.machine(img, C.ASD)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    row = C.goto_system(sc, m, r"bench\w*")
    sc.log("Benchmark row: " + row.text)
    mark = m.mark()
    m.press("a")                                   # open the bench list
    C.wait_or_fail(m, r"frog2000: screen=bench", C.STEP_TIMEOUT, since=mark)
    m.gsleep(0.5)
    m.screendump("bench-list.png", freeze=True)
    mark = m.mark()
    m.press("a")                                   # run test2.fbench
    C.wait_or_fail(m, r"frog2000: launch bench", C.STEP_TIMEOUT, since=mark)
    t0 = time.monotonic()
    # frogbench-run replaces the screen while it runs; the launcher comes
    # back with a screen= marker.
    back = C.wait_or_fail(m, r"frog2000: screen=", 1800, since=mark + 1)
    sc.log("launcher back after %.0f s: %s" % (time.monotonic() - t0, back.text))
    m.gsleep(2.0)
    m.close()
    res = os.path.join(sc.dir, "results.txt")
    names = fq.ls(img, "/bench/results") or []
    sc.check(any(n.lower().startswith("test2-001") for n in names), "results file written (%s)" % names)
    fq.pull(img, "/bench/results/" + [n for n in names if n.lower().startswith("test2-001")][0], res)
    with open(res, errors="replace") as f:
        text = f.read()
    for j in jobs:
        sc.check(j.split()[0] in text, "results mention %s" % j.split()[0])
    # real results, not just a file naming the binaries: summary ok=N
    # failed=0, a hash and frame_us line per job, player hash == headless
    for good, msg in check_results.check(text, jobs=len(jobs)):
        sc.check(good, "results: " + msg)
    return "%d-job bench ran: %s" % (len(jobs), ", ".join(j.split()[0] for j in jobs))


if __name__ == "__main__":
    C.Scenario("s08-bench", "Benchmark entry runs a 3-job file").run(body)
