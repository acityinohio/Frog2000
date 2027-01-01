#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""bench/test/check_results.py: does a frogbench-run results file
hold real results?

    check_results.py RESULTS.txt [--jobs N] [--no-pairs] [--allow-unpaired]
                     [--video-only] [--allow-no-state] [--allow-retried]

A results file passes when:
  - "## summary jobs=N ok=N skipped=0 failed=0" is present (N = --jobs when
    given, else the job count of the header line), and the file ends with
    "# frogbench-run done jobs=N";
  - every "## job i/N" section holds exactly one
    "hash=v2 video_hash=<16 hex> audio_hash=<16 hex>" line, a
    "frame_us mean=" line and an "uncapped_fps= ... realtime_pct=" line,
    and no "no frame_us" / "SKIP" / "job exit status" complaint;
  - every in-player job (player:<core> ROM ...) has a Frog2000 headless twin
    (frogbench-<core>-frog2000, same ROM, same --warmup/--frames) and both
    print the same hash=v2 line (docs/design.md §6.10: player and headless runs of
    the same archive compare).  --no-pairs skips this; --allow-unpaired
    accepts a player job without a twin (e.g. a zipped ROM); --video-only
    compares the video hash alone;
  - every comparison build job of the GBA core, frogbench-<core>-g8 (the
    experimental G8 job of earlier job files, whose results
    files this still checks) or frogbench-<core>-nog8 (the G8 opt-out, if a
    job file runs it), with --frog2000, has a Frog2000 headless twin and prints
    the same hash=v2 line (G8 is bit-exact by contract, so the build with
    it and the build without it emulate identically; not skipped by
    --allow-unpaired or --video-only, skipped by --no-pairs).  The shipped
    job files have no such job: G8 is in the Frog2000 core (frogbench-gpsp_multicore-frog2000, the player).

  - gameplay-state jobs (states.fbench: a "state:<system>/<file>"
    token after the ROM): every such job that ran has one
    "# state file=<path> bytes=<n> sha256=<hex>" line, and all jobs naming
    the same state token report the same file size and SHA-256, and the
    same "state=... seq=<n> bytes=<n>" load line (frogbench --state, the
    player's --bench-state); the state token and the --pad=SPEC script are
    part of the twin key (a player job pairs only with a headless job on
    the same state and script);
  - every reference job, frogbench-<core>-ref<N> (snes-ref1, or
    snes9x2005-ref6 in the states.fbench of earlier cards: no --frog2000),
    has a Frog2000 headless twin (same ROM, state, script and frames) and
    prints the same hash=v2 line (not skipped by --allow-unpaired or
    --video-only; skipped by --no-pairs);
  - no job of our own two cores, snes and genesis, says "allocations failed":
    without the tables of its translators the hash is the same, and the time
    is not that of the core;
  - Super FX translator (round 5; only results of earlier cards have it): a
    snes9x2005 job of the Frog2000 core whose "core_stats gsujit" line says
    that the game asked for the translator (selftest= anything but not-run)
    and active=0 fails, with the reason (selftest=, and "superfx
    latch=in-force": a Super FX game crashed on this card before,
    player/superfx.h, or "latch=safe": L and R were held at power-on); in a
    results file that has such lines, the Yoshi's Island and Star Fox jobs with a play state
    must have one that asked;
  - a live job (bench/Omni-Bench.fbench, "live:<core> ... --seconds=N") has
    no hash and no frame time: it needs the player's "live" and "display"
    lines and frogbench-run's "# verdict job=N live ..." line.  A verdict
    other than "live ok" does not fail the file (the results are real);
    live_report(text) and the command line print them;
  - a job whose state file is missing ("SKIP no state=", status no-state)
    fails the run unless --allow-no-state: then such jobs count as
    skipped (summary skipped= must equal their number) and need no hashes;
  - a crashed baseline that ran a second time ("# retried job=N ...")
    fails the run unless --allow-retried (the second run must still pass
    every other check).

A frogbench-run that cannot read its jobs' output back (the O_WRONLY bug
the stale snapshot had) writes "no result" rows and fails here, while
"the file exists and names the binaries" would pass.

Importable: check(text, jobs=None, pairs=True, video_only=False,
require_twin=True, allow_no_state=False, allow_retried=False) returns
[(ok, message)].  Exit 0 when every check passes.  Meant for the OS
stream's QEMU scenario s08 as well as bench/test/qemu_bench.py.
"""
import re
import sys

HASH_RE = re.compile(r"^hash=v2 video_hash=([0-9a-f]{16}) audio_hash=([0-9a-f]{16})$")
JOB_RE = re.compile(r"^## job (\d+)/(\d+) \(line \d+\): (.*)$")
SUM_RE = re.compile(r"^## summary jobs=(\d+) ok=(\d+) skipped=(\d+) failed=(\d+)\b")


def parse(text):
    """{'header_jobs', 'jobs': [{'n', 'line', 'body'}], 'summary', 'done'}"""
    r = {"header_jobs": None, "jobs": [], "summary": None, "done": None}
    cur = None
    for ln in text.splitlines():
        m = re.match(r"^# frogbench-run job=\S+ results=\S+ jobs=(\d+)", ln)
        if m and r["header_jobs"] is None:
            r["header_jobs"] = int(m.group(1))
            continue
        m = JOB_RE.match(ln)
        if m:
            cur = {"n": int(m.group(1)), "line": m.group(3), "body": []}
            r["jobs"].append(cur)
            continue
        m = SUM_RE.match(ln)
        if m:
            r["summary"] = tuple(int(x) for x in m.groups())
            cur = None
            continue
        if ln.startswith("## "):
            cur = None
            continue
        m = re.match(r"^# frogbench-run done jobs=(\d+)", ln)
        if m:
            r["done"] = int(m.group(1))
            continue
        if cur is not None:
            cur["body"].append(ln)
    return r


def job_state(line):
    """The job's "state:..." token (quotes removed), or None."""
    toks = [t.strip('"') for t in re.findall(r'"[^"]*"|\S+', line)]
    st = [t for t in toks[2:] if t.startswith("state:")]
    return st[0] if st else None


def job_key(line):
    """(kind, core, rom, warmup, frames, state, pad) of a job line, kind
    player|headless|g8|ref|other; state is the "state:" token, pad the
    --pad= script (None when absent)."""
    toks = [t.strip('"') for t in re.findall(r'"[^"]*"|\S+', line)]
    if len(toks) < 2:
        return None
    b, rom, rest = toks[0], toks[1], toks[2:]
    args = dict(re.findall(r"--(warmup|frames)=(\d+)", " ".join(rest)))
    pad = [t[6:] for t in rest if t.startswith("--pad=")]
    tail = (rom, args.get("warmup"), args.get("frames"), job_state(line), pad[0] if pad else None)
    if b.startswith("live:"):
        return ("live", b[5:]) + tail
    if b.startswith("player:"):
        return ("player", b[7:]) + tail
    m = re.match(r"^frogbench-(.+)-frog2000$", b)
    if m and "--frog2000" in rest:
        return ("headless", m.group(1)) + tail
    m = re.match(r"^frogbench-(.+)-(?:no)?g8$", b)
    if m and "--frog2000" in rest:
        return ("g8", m.group(1)) + tail
    m = re.match(r"^frogbench-(.+)-ref\d+$", b)
    if m:
        return ("ref", m.group(1)) + tail
    return ("other", b) + tail


STATE_REC_RE = re.compile(r"^# state file=(.*) bytes=(\d+) sha256=([0-9a-f]{64})$")
STATE_LOAD_RE = re.compile(r"^state=(.*) seq=(\d+) bytes=(\d+)\b")


def live_report(text):
    """[(job number, ROM, verdict, {live line}, {display line})] of the live jobs
    (the tear check: ROM "tear check")."""
    out = []
    for j in parse(text)["jobs"]:
        if not j["line"].startswith("live:"):
            continue
        kv = [dict(re.findall(r"(\w+)=(\S+)", next((x for x in j["body"] if x.startswith(p)), "")))
              for p in ("live fps=", "display commits=")]
        v = next((x.split(" ", 3)[3] for x in j["body"] if x.startswith("# verdict job=%d live" % j["n"])), None)
        out.append((j["n"], "tear check" if "--tear-check" in j["line"] else job_key(j["line"])[2], v, kv[0], kv[1]))
    return out


def tear_report(text):
    """[{step, trim, first, frames, pages, cut, follow, up, way, strips, base, latch}]
    of the tear check."""
    return [dict(re.findall(r"(\w+)=(\S+)", x)) for j in parse(text)["jobs"] for x in j["body"]
            if x.startswith("tear step=")]


def check(text, jobs=None, pairs=True, video_only=False, require_twin=True,
          allow_no_state=False, allow_retried=False):
    out = []

    def ok(cond, msg):
        out.append((bool(cond), msg))

    r = parse(text)
    n = jobs if jobs is not None else r["header_jobs"]
    ok(n is not None and n > 0, "job count known (header jobs=%s, expected %s)" % (r["header_jobs"], jobs))
    if jobs is not None:
        ok(r["header_jobs"] == jobs, "header line says jobs=%s (want %d)" % (r["header_jobs"], jobs))
    nostate = {j["n"] for j in r["jobs"] if any(x.startswith("SKIP no state=") for x in j["body"])}
    ok(allow_no_state or not nostate,
       "no job skipped for a missing state file (jobs %s; --allow-no-state accepts them)"
       % sorted(nostate))
    k = len(nostate) if allow_no_state else 0
    s = r["summary"]
    ok(s is not None and n is not None and s == (n, n - k, k, 0),
       "summary jobs=%s ok=%s skipped=%s failed=%s (want jobs=%s ok=%s skipped=%s failed=0)"
       % ((s if s else (None, None, None, None)) + (n, None if n is None else n - k, k)))
    ok(r["done"] == n, "trailer '# frogbench-run done jobs=%s' (got %s)" % (n, r["done"]))
    ok(len(r["jobs"]) == n, "%s job sections (want %s)" % (len(r["jobs"]), n))
    retried = [j["n"] for j in r["jobs"] if any(x.startswith("# retried job=") for x in j["body"])]
    ok(allow_retried or not retried,
       "no baseline crashed and ran a second time (jobs %s; --allow-retried accepts them)" % retried)
    states = {}
    for j in r["jobs"]:
        st = job_state(j["line"])
        if st is None or j["n"] in nostate:
            continue
        recs = [STATE_REC_RE.match(x) for x in j["body"] if x.startswith("# state file=")]
        loads = [STATE_LOAD_RE.match(x) for x in j["body"] if x.startswith("state=")]
        ok(len(recs) == 1 and recs[0] is not None,
           "job %d: one '# state file= bytes= sha256=' line for %s" % (j["n"], st))
        ok(len(loads) == 1 and loads[0] is not None,
           "job %d: the program's 'state=... seq= bytes=' load line for %s" % (j["n"], st))
        if len(recs) == 1 and recs[0] and len(loads) == 1 and loads[0]:
            states.setdefault(st, []).append(
                (j["n"], recs[0].group(2), recs[0].group(3), loads[0].group(2), loads[0].group(3)))
    for st, rows in sorted(states.items()):
        ok(len({x[1:] for x in rows}) == 1,
           "%s: every job read the same state file (size, sha256, seq, payload bytes): %s"
           % (st, ", ".join("job %d %s/%s.. seq=%s payload=%s" % (x[0], x[1], x[2][:12], x[3], x[4])
                            for x in rows)))
    hashes = {}
    live = {x[0]: x for x in live_report(text)}
    for j in r["jobs"]:
        if j["n"] in nostate:
            continue
        if j["n"] in live:
            _, _, v, lv, dp = live[j["n"]]
            ok(v and lv.get("frames", "0") != "0" and lv.get("expected", "0") != "0",
               "job %d: live line and verdict (%s, frames %s of %s)"
               % (j["n"], v, lv.get("frames"), lv.get("expected")))
            ok("ge" in dp and "follow" in dp, "job %d: display line with ge= and follow=" % j["n"])
            if "--tear-check" in j["line"]:
                t = [dict(re.findall(r"(\w+)=(\S+)", x)) for x in j["body"] if x.startswith("tear step=")]
                ok([x["step"] for x in t] == ["OFF"] + [str(i) for i in range(1, 14)] + ["A", "B"] and
                   all(int(x["frames"]) for x in t), "job %d: the tear check's 16 steps" % j["n"])
            bad = [x for x in j["body"] if re.search(r"^SKIP|job exit status|no live line", x)]
            ok(not bad, "job %d: no failure note %s" % (j["n"], bad[:2]))
            continue
        hs = [HASH_RE.match(x) for x in j["body"] if x.startswith("hash=v2 ")]
        ok(len(hs) == 1 and hs[0] is not None, "job %d (%s): one hash=v2 line with two 16-hex hashes"
           % (j["n"], j["line"]))
        if len(hs) == 1 and hs[0]:
            hashes[j["n"]] = hs[0].groups()
        ok(any(re.match(r"^frame_us mean=[0-9.]+ p50=", x) for x in j["body"]),
           "job %d: frame_us mean= line" % j["n"])
        ok(any(re.match(r"^uncapped_fps=[0-9.]+ realtime_pct=[0-9.]+", x) for x in j["body"]),
           "job %d: uncapped_fps/realtime_pct line" % j["n"])
        bad = [x for x in j["body"] if re.search(r"no frame_us|^SKIP|job exit status|no result", x)]
        ok(not bad, "job %d: no failure note %s" % (j["n"], bad[:2]))
    gsu = {}
    for j in r["jobs"]:
        k = job_key(j["line"])
        if k and k[0] in ("player", "headless") and k[1] == "snes9x2005" and j["n"] not in nostate:
            gsu[j["n"]] = (j, next((dict(re.findall(r"(\w+)=(\S+)", x)) for x in j["body"]
                                    if x.startswith("core_stats gsujit ")), None))
        if k and k[0] in ("player", "headless") and k[1] in ("snes", "genesis"):
            bad = [x for x in j["body"] if "allocations failed" in x]
            ok(not bad, "job %d: the core had all the memory that it asked for %s" % (j["n"], bad[:1]))
    if any(d for _, d in gsu.values()):
        for jn, (j, d) in sorted(gsu.items()):
            asked = bool(d) and d.get("selftest") not in (None, "not-run")
            if job_state(j["line"]) and re.search(r"yoshi|star fox", j["line"], re.I):
                ok(asked, "job %d: a core_stats gsujit line of a game that uses the Super FX (%s)" % (jn, d))
            latch = next((x for x in j["body"] if re.match("superfx latch=(in-force|safe)", x)), None)
            if asked:
                ok(d.get("active") == "1" and not latch,
                   "job %d: Super FX translator active=%s selftest=%s%s"
                   % (jn, d.get("active"), d.get("selftest"),
                      "" if not latch else
                      " (L and R were held at power-on: switch off and on again)" if "=safe" in latch else
                      " (the crash latch is in force: delete /system/frog2000-superfx-off to try it again)"))
    if pairs:
        keys = {j["n"]: job_key(j["line"]) for j in r["jobs"]}
        for jn, k in keys.items():
            if not k or k[0] != "player" or jn in nostate:
                continue
            twins = [m for m, kk in keys.items() if kk and kk[0] == "headless" and kk[1:] == k[1:]]
            if require_twin or twins:
                ok(twins, "player job %d (%s %s): a Frog2000 headless twin with the same ROM and frames"
                   % (jn, k[1], k[2]))
            for t in twins:
                a, b = hashes.get(jn), hashes.get(t)
                same = a is not None and b is not None and (a[0] == b[0] if video_only else a == b)
                ok(same, "player job %d hash == headless job %d hash (%s vs %s)" % (jn, t, a, b))
        for jn, k in keys.items():
            if not k or k[0] != "ref" or jn in nostate:
                continue
            twins = [m for m, kk in keys.items() if kk and kk[0] == "headless" and kk[1:] == k[1:]]
            ok(twins, "reference job %d (%s %s): a Frog2000 headless twin with the same ROM, state and frames"
               % (jn, k[1], k[2]))
            for t in twins:
                a, b = hashes.get(jn), hashes.get(t)
                ok(a is not None and a == b, "reference job %d hash == Frog2000 headless job %d hash (%s vs %s)"
                   % (jn, t, a, b))
        for jn, k in keys.items():
            if not k or k[0] != "g8":
                continue
            twins = [m for m, kk in keys.items() if kk and kk[0] == "headless" and kk[1:] == k[1:]]
            ok(twins, "G8 comparison job %d (%s %s): a Frog2000 headless twin with the same ROM and frames"
               % (jn, k[1], k[2]))
            for t in twins:
                a, b = hashes.get(jn), hashes.get(t)
                ok(a is not None and a == b, "G8 comparison job %d hash == Frog2000 headless job %d hash (%s vs %s)"
                   % (jn, t, a, b))
    return out


def main(argv):
    import argparse
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("results")
    ap.add_argument("--jobs", type=int)
    ap.add_argument("--no-pairs", action="store_true")
    ap.add_argument("--allow-unpaired", action="store_true")
    ap.add_argument("--video-only", action="store_true")
    ap.add_argument("--allow-no-state", action="store_true")
    ap.add_argument("--allow-retried", action="store_true")
    a = ap.parse_args(argv)
    with open(a.results, errors="replace") as f:
        text = f.read()
        res = check(text, a.jobs, not a.no_pairs, a.video_only, not a.allow_unpaired,
                    a.allow_no_state, a.allow_retried)
    for good, msg in res:
        print(("ok   " if good else "FAIL ") + msg)
    for t in tear_report(text):
        print("tear check step %-3s trim %4s half lines: frames=%s pages=%s cut=%s follow=%s way=%s strips=%s base=%s latch=%s"
              % tuple(t.get(k) for k in ("step", "trim", "frames", "pages", "cut", "follow", "way", "strips", "base", "latch")))
    for n, rom, v, lv, dp in live_report(text):
        print("live job %d %s: %s frames=%s/%s gaps=%s ge=%s follow=%s way=%s strips=%s base=%s latch=%s"
              % ((n, rom, v, lv.get("frames"), lv.get("expected"), lv.get("gaps")) +
                 tuple(dp.get(k) for k in ("ge", "follow", "way", "strips", "base", "latch"))))
    bad = sum(1 for g, _ in res if not g)
    print("check_results: %s checks=%d failures=%d" % ("PASS" if not bad else "FAIL", len(res), bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
