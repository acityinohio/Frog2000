#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""bench/test/run.py: qemu-user tests of the Frog2000 benchmark suite.

    run.py [TEST...]            (default: all; "list" lists the tests)

Runs $OUT/bench/qemu/frogbench-run (MIPS, -DFROG_HOST, built by
bench/build.sh with FROG_SD=$OUT/bench/fx/sd and
FROG_TMP_DIR=$OUT/bench/fx/tmp) under qemu-mipsel -cpu 24Kc on a fixture
SD tree it rebuilds for every test.  qemu-user hands frogbench-run's execve
to the host, so the fixture's /bench/bin/* and /system/cores/frog2000-* are
host shell scripts: stand-ins (test/standin.py) that record their argv and
print frogbench-format lines, or wrappers that run the real MIPS binaries
(the Frog2000 frogbench builds, the repository's baseline builds, the qemu
player $OUT/player/qemu/frog2000-<core>) under qemu-mipsel.

Environment: OUT (or FROG2000_OUT), FROG2000_QEMU_USER, BENCH_RUN (frogbench-run
binary to test, for mutants), BENCH_FB_DIR (the qemu frogbench-<core>-frog2000
builds, frogbench-snes-ref1, frogbench-genesis-ref1 and
frogbench-gpsp_multicore-nog8; default $OUT/bench/qemu),
BENCH_BASE_DIR (the baselines as qemu programs; default $OUT/bench/qemu, where
bench/build.sh links them when build/baseline has no copies),
BENCH_DEV_DIR (device binaries for the card test; default
$OUT/bench/device), BENCH_JOBS_DIR (homebrew.fbench, homebrew.fbench and
README-*.txt to test, for mutants; default bench),
BENCH_TEST_DIR (logs; default $OUT/bench/test), FROG2000_ROMS (bundled
ROMs), FROG2000_GBA_TESTS.

the GBA Frog2000 core includes G8 (cores/gpsp_multicore
patch 0006, -DFROGOS_SMC_BLOCKS; bit-exact with the build without it on
the SF2000 for all 6 GBA ROMs benchmarked) and the job files have 3 jobs
per game for every system: the separate G8 job (frogbench-gpsp_multicore-g8)
is gone.  Tests static, g8 and card check that (g8: under qemu
frogbench-gpsp_multicore-frog2000, built with G8, prints the same hashes as
the opt-out build frogbench-gpsp_multicore-nog8 (cores/gpsp_multicore/
build.sh G8=0); frogbench-run runs the GBA
jobs as shipped; a job file with a nog8 comparison job is checked by
check_results.py, and rejected when the card lacks its binary; card:
tools/mksd.sh does not carry the old G8 binary and fails on a job file
that still runs it).
Exit status 0 when every check passes.
"""
import binascii
import hashlib
import json
import os
import re
import shutil
import stat
import struct
import subprocess
import sys
import time
import zipfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
BENCH = os.path.dirname(HERE)
FROG2000 = os.path.dirname(BENCH)
REPO = FROG2000
SCR = FROG2000 + "/build"
OUT = os.environ.get("OUT") or os.environ.get("FROG2000_OUT") or SCR + "/out"
QEMU = os.environ.get("FROG2000_QEMU_USER", SCR + "/in/qemu-user/inst/bin/qemu-mipsel")
RUN = os.environ.get("BENCH_RUN", OUT + "/bench/qemu/frogbench-run")
FX = OUT + "/bench/fx"
SD = FX + "/sd"
TMP = FX + "/tmp"
WD = os.environ.get("BENCH_TEST_DIR", OUT + "/bench/test")
ROMS = os.environ.get("FROG2000_ROMS", SCR + "/roms")
GBAT = os.environ.get("FROG2000_GBA_TESTS", SCR + "/ext/gba-tests")
PLAYERQ = OUT + "/player/qemu"
FBDIR = os.environ.get("BENCH_FB_DIR", OUT + "/bench/qemu")  # qemu frogbench-<core>-frog2000
BASEDIR = os.environ.get("BENCH_BASE_DIR", FBDIR)  # the baselines for qemu, as bench/build.sh links them
DEVDIR = os.environ.get("BENCH_DEV_DIR", OUT + "/bench/device")
JOBS_DIR = os.environ.get("BENCH_JOBS_DIR", BENCH)  # job files and README under test
STANDIN = HERE + "/standin.py"
RUN_TMP = TMP + "/frogbench"
RUN_SYS = RUN_TMP + "/sys"
RUN_SAVE = RUN_TMP + "/save"
RUN_ZIP = SD + "/bench/tmp"  # zips are extracted to the card (docs/design.md §8)

CORES = ["gambatte", "quicknes", "genesis", "snes", "gpsp_multicore"]
ALL_CORES = CORES + ["pce_fast"]    # it has no build from before Frog2000 to compare with
BASELINE = {
    "snes": "frogbench-snes9x2005-pic-O2",   # another emulator than ours: only its speed compares
    "gpsp_multicore": "frogbench-gpsp-multicore-shipped",
    "genesis": "frogbench-picodrive-pic-O3",   # the same
    "quicknes": "frogbench-quicknes-pic-O2",
    "gambatte": "frogbench-gambatte-pic-O2",
}
SYS_CORE = {"gb": "gambatte", "gbc": "gambatte", "gba": "gpsp_multicore", "nes": "quicknes",
            "snes": "snes", "genesis": "genesis"}
# The GBA core's G8 builds.  frogbench-gpsp_multicore-frog2000 has G8;
# older job files ran the experimental
# frogbench-gpsp_multicore-g8 as a 4th GBA job, which no card carries now.
# frogbench-gpsp_multicore-nog8 is the opt-out (G8=0), not on the card:
# test g8 compares it with the default under qemu (G8 is bit-exact).
OLD_G8 = "frogbench-gpsp_multicore-g8"
NOG8 = {"gpsp_multicore": "frogbench-gpsp_multicore-nog8"}
# our own cores with their simple parts in C, the judges for the fast ones (bench/build.sh)
OURS = {"snes": "frogbench-snes-ref1", "genesis": "frogbench-genesis-ref1"}
# the cores before them, which no card carries now
OLD_CORES = {"snes": "frogbench-snes9x2005-frog2000", "genesis": "frogbench-picodrive-frog2000"}


def card_bins():
    """The headless binaries the card's bench/bin carries (tools/mksd.sh)."""
    return set(BASELINE.values()) | {"frogbench-%s-frog2000" % c for c in ALL_CORES}


def game_kinds(core):
    """Job kinds per game, in job-file order."""
    return ["base", "frog2000", "player"]


def job_lines(path):
    with open(path, encoding="utf-8") as f:
        return [l.strip() for l in f if l.strip() and not l.strip().startswith("#")]


# ---------------------------------------------------------------- checks

class Checks:
    def __init__(self):
        self.n = 0
        self.fails = []

    def ok(self, cond, msg, detail=None):
        self.n += 1
        if cond:
            print("  ok    %s" % msg)
        else:
            self.fails.append(msg)
            print("  FAIL  %s%s" % (msg, "" if detail is None else "  [%s]" % (detail,)))
        return cond

    def eq(self, got, want, msg):
        return self.ok(got == want, msg, "got %r want %r" % (got, want))

    def info(self, msg):
        print("  info  %s" % msg)


# --------------------------------------------------------------- fixture

def wfile(path, data, mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb" if isinstance(data, bytes) else "w") as f:
        f.write(data)
    os.chmod(path, mode)


def rom_bytes(name, size=4096):
    """Deterministic dummy ROM content, different for every name."""
    seed = hashlib.sha256(name.encode()).digest()
    return (seed * (size // len(seed) + 1))[:size]


def reset_fixture():
    for d in (SD, TMP):
        if os.path.isdir(d):
            shutil.rmtree(d)
        os.makedirs(d)
    for d in ("bench/bin", "system/cores", "system/bios", "rom"):
        os.makedirs(os.path.join(SD, d))


def standin(path, kind):
    wfile(path, "#!/bin/sh\nexec python3 -I %s %s \"$0\" \"$@\"\n" % (STANDIN, kind), 0o755)


def wrapper(path, target, extra=""):
    """Host script that runs a MIPS binary under qemu-mipsel."""
    wfile(path, "#!/bin/sh\nexec %s -cpu 24Kc %s \"$@\"%s\n" % (QEMU, target, extra), 0o755)


def player_wrapper(path, core, wd):
    """The real qemu player; its own host stand-ins log to its own files."""
    wfile(path, "#!/bin/sh\n"
          "unset FROG_HOST_FB_DIR FROG_HOST_PAD_SCRIPT FROG_HOST_BATT_FILE\n"
          "export FROG_HOST_MARK_FILE=%s/player-marks FROG_HOST_KMSG=%s/player-kmsg\n"
          "exec %s -cpu 24Kc %s/frog2000-%s \"$@\"\n" % (wd, wd, QEMU, PLAYERQ, core), 0o755)


def mkzip(path, entries, method=zipfile.ZIP_DEFLATED):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with zipfile.ZipFile(path, "w", method) as z:
        for name, data in entries:
            z.writestr(name, data)


def tree_state(d):
    """name -> sha256 of every file under d (for 'unchanged' checks)."""
    st = {}
    for root, _, files in os.walk(d):
        for n in files:
            p = os.path.join(root, n)
            with open(p, "rb") as f:
                st[os.path.relpath(p, d)] = hashlib.sha256(f.read()).hexdigest()
    return st


# ------------------------------------------------------------------ runs

class Run:
    pass


def run_bench(name, job, env=None, timeout=600, fresh_wd=True, strace=False):
    """frogbench-run JOB under qemu; returns a Run with everything seen.
    strace: qemu-user's -strace log of frogbench-run's own system calls
    goes to stderr (the jobs are host programs: not traced)."""
    wd = os.path.join(WD, name)
    if fresh_wd and os.path.isdir(wd):
        shutil.rmtree(wd)
    os.makedirs(wd + "/fb", exist_ok=True)
    res_dir = SD + "/bench/results"
    before = set(os.listdir(res_dir)) if os.path.isdir(res_dir) else set()
    e = {"PATH": os.environ.get("PATH", "/usr/bin:/bin"), "HOME": os.environ.get("HOME", "/root"),
         "FROG_HOST_DEBUG": "1", "FROG_HOST_MARK_FILE": wd + "/marks",
         "FROG_HOST_FB_DIR": wd + "/fb", "STANDIN_LOG": wd + "/standin.jsonl",
         "STANDIN_PLAYER_WAIT": "1.3"}
    if env:
        e.update(env)
    cmd = [QEMU, "-cpu", "24Kc"] + (["-strace"] if strace else []) + [RUN, job]
    with open(wd + "/cmd.txt", "w") as f:
        f.write(" ".join("%s=%s" % kv for kv in sorted(e.items())) + " \\\n  " + " ".join(cmd) + "\n")
    t0 = time.time()
    try:
        p = subprocess.run(cmd, env=e, cwd=wd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=timeout)
        rc, out, err = p.returncode, p.stdout, p.stderr
    except subprocess.TimeoutExpired as x:
        rc, out, err = "timeout", x.stdout or b"", x.stderr or b""
    r = Run()
    r.wd, r.rc, r.t_end = wd, rc, time.time()
    r.secs = r.t_end - t0
    r.stdout, r.stderr = out.decode(errors="replace"), err.decode(errors="replace")
    with open(wd + "/stdout", "w") as f:
        f.write(r.stdout)
    with open(wd + "/stderr", "w") as f:
        f.write(r.stderr)
    r.marks = open(wd + "/marks").read().splitlines() if os.path.exists(wd + "/marks") else []
    r.records = []
    if os.path.exists(wd + "/standin.jsonl"):
        with open(wd + "/standin.jsonl") as f:
            r.records = [json.loads(l) for l in f if l.strip()]
    after = set(os.listdir(res_dir)) if os.path.isdir(res_dir) else set()
    r.new_results = sorted(after - before)
    r.results = None
    if len(r.new_results) == 1:
        r.results_path = os.path.join(res_dir, r.new_results[0])
        shutil.copy(r.results_path, wd + "/results.txt")
        r.results = parse_results(open(r.results_path, encoding="utf-8", errors="replace").read())
    r.frames = sorted(n for n in os.listdir(wd + "/fb") if n.endswith(".ppm"))
    return r


def parse_results(text):
    """Results file -> dict(header, timeouts, jobs[], summary[], byrom[], done)."""
    res = {"text": text, "jobs": [], "summary": [], "byrom": [], "done": None, "header": None,
           "summary_head": None}
    lines = text.split("\n")
    cur = None
    sect = "head"
    for l in lines:
        if l.startswith("# frogbench-run job="):
            res["header"] = l
        m = re.match(r"^## job (\d+)/(\d+) \(line (\d+)\): (.*)$", l)
        if m:
            cur = {"n": int(m.group(1)), "of": int(m.group(2)), "line": int(m.group(3)),
                   "text": m.group(4), "body": []}
            res["jobs"].append(cur)
            sect = "job"
            continue
        if l.startswith("## summary "):
            res["summary_head"] = l
            sect = "summary"
            cur = None
            continue
        if l.startswith("## speed by rom"):
            sect = "byrom"
            continue
        if l.startswith("# frogbench-run done"):
            res["done"] = l
            continue
        if sect == "job" and cur is not None:
            cur["body"].append(l)
        elif sect == "summary" and l.strip() and not l.startswith("job "):
            f = l.split(None, 7)
            if len(f) == 8 and f[0].isdigit():
                res["summary"].append({"job": int(f[0]), "status": f[1], "mean_ms": f[2],
                                       "pct": f[3], "vhash": f[4], "ahash": f[5], "bin": f[6],
                                       "rom": f[7]})
        elif sect == "byrom" and l.strip():
            res["byrom"].append(l)
    for j in res["jobs"]:
        j["skip"] = [l for l in j["body"] if l.startswith("SKIP ")]
        j["exec"] = [l[len("# exec "):] for l in j["body"] if l.startswith("# exec ")]
        j["batt"] = [l for l in j["body"] if l.startswith("# batt ")]
    return res


def unquote_argv(s):
    """Inverse of frogbench-run's emit_argv (quotes around args with blanks)."""
    out, cur, q, started = [], [], False, False
    for ch in s:
        if ch == '"':
            q = not q
            started = True
        elif ch == " " and not q:
            if started or cur:
                out.append("".join(cur))
            cur, started = [], False
        else:
            cur.append(ch)
    if started or cur:
        out.append("".join(cur))
    return out


def job_record(r, j):
    """The stand-in record of job block j (matched by argv)."""
    if not j["exec"]:
        return None
    argv = unquote_argv(j["exec"][0])
    for rec in r.records:
        if [rec["argv0"]] + rec["args"] == argv:
            return rec
    return None


def check_summary(ck, r, label):
    """Every summary row against its job block and stand-in record."""
    res = r.results
    if not ck.ok(res is not None and res["summary_head"], "%s: summary table present" % label):
        return
    ck.eq(len(res["summary"]), len(res["jobs"]), "%s: one summary row per job" % label)
    bad = []
    for j, row in zip(res["jobs"], res["summary"]):
        if row["job"] != j["n"]:
            bad.append("row %d numbered %d" % (j["n"], row["job"]))
        if j["skip"]:
            want = "no-state" if j["skip"][0].startswith("SKIP no state=") else "SKIP"
            if row["status"] != want or row["mean_ms"] != "-" or row["vhash"] != "-":
                bad.append("job %d: SKIP row %r" % (j["n"], row))
            continue
        rec = job_record(r, j)
        if rec is None or rec.get("act", "ok") in ("noresult", "badalloc") or rec.get("act", "").startswith(
                ("signal:", "exit:")):
            continue
        if rec["mean"] is None:  # a live job: no frame time, no hashes
            if (row["status"], row["mean_ms"], row["pct"], row["vhash"]) != ("ok", "-", rec["pct"], "-"):
                bad.append("job %d: live row %r" % (j["n"], row))
            continue
        want_mean = "%.3f" % (float(rec["mean"]) / 1000.0)
        try:  # uClibc's printf may round the last digit the other way
            mean_ok = abs(float(row["mean_ms"]) - float(rec["mean"]) / 1000.0) <= 0.00051
        except ValueError:
            mean_ok = False
        if not mean_ok or (row["status"], row["pct"], row["vhash"], row["ahash"]) != \
                ("ok", rec["pct"], rec["vhash"], rec["ahash"]):
            bad.append("job %d: row %r vs stand-in mean=%s pct=%s v=%s a=%s" % (
                j["n"], row, want_mean, rec["pct"], rec["vhash"], rec["ahash"]))
    ck.ok(not bad, "%s: summary rows = job status, mean ms, speed %%, video/audio hash" % label,
          bad[:3])
    check_result_lines(ck, res, label)
    check_fds(ck, r, label)


RESULT_RE = re.compile(r"^# result job=(\d+) status=(\S+) mean_ms=(\S+) speed_pct=(\S+) "
                       r"video_hash=(\S+) audio_hash=(\S+) binary=(\S+) rom=(.*)$")


def result_lines(res):
    """job number -> the parsed '# result' lines of its section."""
    out = {}
    for j in res["jobs"]:
        out[j["n"]] = [RESULT_RE.match(l).groups() for l in j["body"] if RESULT_RE.match(l)]
    return out


def check_result_lines(ck, res, label):
    """Every job section ends with one '# result job=N ...' line (written and
    fsynced as the job ends) with the same values as its summary row."""
    rl = result_lines(res)
    bad = []
    for j, row in zip(res["jobs"], res["summary"]):
        got = rl.get(j["n"], [])
        # after it: only the echo of a "#!timeout=" line that follows the job
        last = [l for l in j["body"] if l.strip() and not l.startswith("# timeout=")][-1:]
        want = (str(j["n"]), row["status"], row["mean_ms"], row["pct"], row["vhash"], row["ahash"],
                row["bin"], row["rom"])
        if len(got) != 1 or got[0] != want or not last or not RESULT_RE.match(last[0]):
            bad.append("job %d: %r (last line %r) vs row %r" % (j["n"], got, last, want))
    ck.ok(res["jobs"] and not bad, "%s: each job ends with '# result job=N ...' = its summary row" % label,
          bad[:3])


def check_fds(ck, r, label):
    """A job inherits fds 0, 1 and 2 only: 1 and 2 are the results file, and
    no other descriptor of frogbench-run (job file, results, directories,
    copies) reaches it.  qemu-user's own descriptors are not under the
    fixture tree, so any fixture path at fd > 2 is a leak."""
    roots = (SD + "/", TMP + "/", r.wd + "/")
    leaks, std = [], []
    for rec in r.records:
        fds = rec.get("fds") or {}
        for fd, tgt in sorted(fds.items()):
            if int(fd) > 2 and tgt.startswith(roots):
                leaks.append("%s fd %s -> %s" % (rec["kind"], fd, tgt))
        if r.results is not None and (fds.get("1"), fds.get("2")) != (r.results_path, r.results_path):
            std.append((rec["kind"], fds.get("1"), fds.get("2")))
    if r.records:
        ck.ok(not leaks, "%s: jobs inherit no other frogbench-run descriptor (O_CLOEXEC)" % label, leaks[:4])
        ck.ok(not std, "%s: job stdout and stderr are the results file" % label, std[:2])


def mark_has(r, pat):
    return any(re.search(pat, m) for m in r.marks)


# ----------------------------------------------------------------- tests

def t_static(ck):
    """homebrew.fbench: every homebrew ROM, three jobs each (README-bench.txt)."""
    # homebrew.fbench: every bundled ROM, three jobs each, fewer frames
    hb = job_lines(JOBS_DIR + "/homebrew.fbench")
    roms = sorted("%s/%s" % (d, f) for d in os.listdir(ROMS) if os.path.isdir(ROMS + "/" + d)
                  for f in os.listdir(ROMS + "/" + d) if not f.endswith(".sav"))
    hroms = sorted(set(re.match(r"^\S+ rom:(\S+)", l).group(1) for l in hb))
    ck.eq(hroms, roms, "homebrew.fbench covers every bundled ROM")
    nhb = sum(len(game_kinds(SYS_CORE[r.split("/")[0]])) for r in roms)
    ck.eq(len(hb), nhb, "homebrew.fbench: 3 jobs per ROM (%d)" % nhb)
    ck.eq(nhb, 42, "homebrew.fbench: 14 ROMs x 3: 42 jobs")
    ck.ok(all("--frames=480" in l for l in hb), "homebrew.fbench: quick (480 frames)")
    hbad = []
    for r in roms:
        core = SYS_CORE[r.split("/")[0]]
        mine = [l.split(None, 1) for l in hb if re.match(r"^\S+ rom:%s( |$)" % re.escape(r), l)]
        kinds = []
        for b, rest in mine:
            kinds.append("player" if b.startswith("player:") else "base" if b in BASELINE.values()
                         else "frog2000" if b == "frogbench-%s-frog2000" % core else b)
        if kinds != game_kinds(core):
            hbad.append((r, kinds))
        args = {k: rest for k, (b, rest) in zip(kinds, mine)}
        fa = (args.get("frog2000") or "").split()
        if "--frog2000" not in fa or "--warmup=120" not in fa or "--frames=480" not in fa:
            hbad.append((r, "Frog2000 job arguments %r" % args.get("frog2000")))
    ck.ok(not hbad, "homebrew.fbench: per ROM baseline, Frog2000 headless --frog2000, player "
          "(no G8 comparison job)", hbad[:2])
    # every headless binary the job files run is one the card carries
    # (tools/mksd.sh copies these and fails on any other)
    for n, lines in (("homebrew.fbench", hb),):
        named = sorted(set(l.split()[0] for l in lines if not l.startswith("player:")))
        ck.ok(set(named) <= card_bins(), "%s: every headless binary is one the card carries (%s)"
              % (n, ", ".join(sorted(set(named) - card_bins())) or "all known"))
        ck.ok(OLD_G8 not in named, "%s: does not run the old G8 build %s" % (n, OLD_G8))
    omni = job_lines(JOBS_DIR + "/Omni-Bench.fbench")
    ck.ok(omni and all(re.match(r"^(live|player):\S+ rom:\S+ ", l) for l in omni), "Omni-Bench.fbench: live and player jobs only")
    ck.ok(set(re.search(r"rom:(\S+)", l).group(1) for l in omni) <= set(roms), "Omni-Bench.fbench: homebrew ROMs only")
    ck.ok(omni[0].startswith("live:") and omni[-1].startswith("player:"), "Omni-Bench.fbench: the live jobs first")
    for n in ("README-bench.txt", "Omni-Bench.fbench", "homebrew.fbench"):
        data = open(JOBS_DIR + "/" + n, "rb").read()
        ck.ok(b"\r" not in data, "%s: plain LF text" % n)


def t_bios(ck):
    """A GBA headless job gets a copy of the BIOS folder: what the program
    writes there (gpSP's save files) never reaches the card."""
    reset_fixture()
    wfile(SD + "/rom/gba/a game.gba", rom_bytes("a game.gba"))
    for b in (BASELINE["gpsp_multicore"], "frogbench-gpsp_multicore-frog2000"):
        standin(SD + "/bench/bin/" + b, "headless")
    wfile(SD + "/system/bios/gba_bios.bin", rom_bytes("bios", 16384))
    bios0 = tree_state(SD + "/system/bios")
    job = SD + "/bench/bios.fbench"
    wfile(job, "".join('%s "rom:gba/a game.gba" --frames=60 --system=%s/system/bios\n' % (b, SD)
                       for b in (BASELINE["gpsp_multicore"], "frogbench-gpsp_multicore-frog2000")))
    r = run_bench("bios", job, env={"STANDIN_SYSWRITE": "1"})
    ck.eq(r.rc, 0, "bios: exit 0")
    ck.eq(tree_state(SD + "/system/bios"), bios0, "bios: /system/bios unchanged although the jobs write into their --system folder")
    ck.eq([rec.get("sysdir") for rec in r.records], [["gba_bios.bin"]] * 2, "bios: each job started with a fresh copy")
    ck.ok(all("--system=" + RUN_SYS in rec["args"] for rec in r.records), "bios: the jobs get the copy's path")


def display_name(fn):
    """frog_display_name for the names used here (tags, ', The' move)."""
    stem = os.path.splitext(fn)[0]
    s = re.sub(r"[\(\[][^\)\]]*[\)\]]", "", stem)
    s = re.sub(r"\s+", " ", s).strip()
    s = re.sub(r" -$", "", s).strip()
    m = re.match(r"^(.*), (The|A)(\b.*)$", s)
    if m:
        s = "%s %s%s" % (m.group(2), m.group(1), m.group(3))
    return s or fn


def t_parse(ck):
    """fbench v2 parsing: quotes, comments, CRLF, BOM, #!timeout=, bad lines."""
    reset_fixture()
    wfile(SD + "/rom/SNES/Super Meteors.smc", rom_bytes("sm"))
    wfile(SD + "/bench/Sub Dir/Rel Game.NES", rom_bytes("rel"))
    absrom = SD + "/elsewhere/abs rom.smc"
    wfile(absrom, rom_bytes("abs"))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    many = " ".join("a%d" % i for i in range(41))
    lines = [
        "﻿# comment",
        "",
        "   # indented comment",
        "#!timeout=7",
        'frogbench-a "rom:SNES/Super Meteors.smc" --frames=10 --warmup=2',
        '\tfrogbench-a rom:"SNES/Super Meteors.smc"\t--opt "key=a b"',
        'frogbench-a "rom:SNES/Super Meteors.smc" "" --x',
        'frogbench-a "rom:SNES/unterminated.smc',
        'frogbench-a',
        'frogbench-a rom:SNES/x.smc ' + many,
        'frogbench-a "%s"' % absrom,
        'frogbench-a "sub dir/rel game.nes"',
        '#!timeout=9',
        'frogbench-a "rom:snes/SUPER METEORS.SMC" --frames=1 #notacomment',
    ]
    job = SD + "/bench/parse.fbench"
    wfile(job, ("\r\n".join(lines) + "\r\n#!hold=0").encode("utf-8"))
    r = run_bench("parse", job)
    ck.eq(r.rc, 0, "parse: exit 0")
    res = r.results
    if not ck.ok(res is not None, "parse: results file"):
        return
    ck.ok("jobs=9" in (res["header"] or ""), "parse: 9 job lines counted (comments, blank, #! skipped)",
          res["header"])
    ck.eq(len(res["jobs"]), 9, "parse: 9 job blocks")
    t = res["text"]
    ck.ok("# timeout=7 s" in t and "# timeout=9 s" in t, "parse: #!timeout= lines applied in order")
    sm = SD + "/rom/SNES/Super Meteors.smc"
    exp = {
        1: [sm, "--frames=10", "--warmup=2"],
        2: [sm, "--opt", "key=a b"],
        3: [sm, "", "--x"],
        7: [absrom],
        8: [SD + "/bench/Sub Dir/Rel Game.NES"],
        9: [sm, "--frames=1", "#notacomment"],
    }
    byn = {j["n"]: j for j in res["jobs"]}
    for n, want in exp.items():
        rec = job_record(r, byn[n]) if n in byn else None
        ck.ok(rec is not None and rec["args"] == want, "parse: job %d argv %r" % (n, want),
              rec and rec["args"])
    ck.ok(byn.get(4) and byn[4]["skip"] == ["SKIP bad job: unterminated quote"],
          "parse: unterminated quote -> SKIP", byn.get(4) and byn[4]["skip"])
    ck.ok(byn.get(5) and byn[5]["skip"] and "BINARY ROM" in byn[5]["skip"][0],
          "parse: one-field line -> SKIP bad job")
    ck.ok(byn.get(6) and byn[6]["skip"] and "more than 40 fields" in byn[6]["skip"][0],
          "parse: more than 40 fields -> SKIP")
    ck.eq(len(r.records), 6, "parse: exactly the 6 good jobs ran")
    check_summary(ck, r, "parse")
    ck.ok(res["done"] == "# frogbench-run done jobs=9", "parse: done line", res["done"])


def t_missing(ck):
    """Missing ROMs, unknown systems and missing programs give SKIP lines."""
    reset_fixture()
    wfile(SD + "/rom/SNES/Super Meteors.smc", rom_bytes("sm"))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    standin(SD + "/system/cores/frog2000-snes", "player")
    job = SD + "/bench/missing.fbench"
    wfile(job, "\n".join([
        '#!hold=0',
        'frogbench-a "rom:SNES/Nope.smc" --frames=5',
        'frogbench-a "rom:Atari 2600/x.a26"',
        'frogbench-missing "rom:SNES/Super Meteors.smc"',
        'player:snes "rom:SNES/Nope.smc"',
        'player:gambatte "rom:SNES/Super Meteors.smc"',
        'player:quicknes "rom:NES/x.nes"',
        'frogbench-a "/nowhere/abs.smc"',
        'frogbench-a rom:SNES',
        'frogbench-a "rom:SNES/Super Meteors.smc" --frames=7',
    ]) + "\n")
    r = run_bench("missing", job)
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "missing: exit 0 and results", r.rc):
        return
    sk = [j["skip"] for j in res["jobs"]]
    want = [
        ["SKIP missing rom=rom:SNES/Nope.smc"],
        ["SKIP missing rom=rom:Atari 2600/x.a26 reason=no-such-system"],
        ["SKIP missing bin=%s/bench/bin/frogbench-missing" % SD],
        ["SKIP missing rom=rom:SNES/Nope.smc"],
        None,  # core mismatch
        ["SKIP missing rom=rom:NES/x.nes"],
        ["SKIP missing rom=/nowhere/abs.smc"],
        None,  # malformed rom: spec
        [],
    ]
    for i, w in enumerate(want):
        if w is None:
            ck.ok(len(sk[i]) == 1 and sk[i][0].startswith("SKIP "), "missing: job %d SKIP %s" % (
                i + 1, sk[i]))
        else:
            ck.eq(sk[i] if i < len(sk) else None, w, "missing: job %d" % (i + 1))
    ck.ok("player:gambatte cannot run snes ROMs" in sk[4][0], "missing: core/system mismatch named")
    ck.eq(len(r.records), 1, "missing: only the last job ran (the run goes on after SKIPs)")
    rows = res["summary"]
    ck.eq([x["status"] for x in rows], ["SKIP"] * 8 + ["ok"], "missing: summary statuses")
    check_summary(ck, r, "missing")


def t_zip(ck):
    """Headless jobs get the ROM extracted to /mnt/sd/bench/tmp; player jobs the .zip."""
    reset_fixture()
    gb = rom_bytes("pokered", 20000)
    mkzip(SD + "/rom/Gameboy/Poketan Red.zip",
          [("__MACOSX/._Poketan Red.gb", b"mac junk"), ("readme.txt", b"hello"),
           ("._Poketan Red.gb", b"apple double"), ("Poketan Red.gb", gb)])
    gbc = rom_bytes("stored", 9000)
    mkzip(SD + "/rom/gbc/stored.zip", [("Dir/Game.GBC", gbc)], zipfile.ZIP_STORED)
    mkzip(SD + "/rom/gbc/empty.zip", [("readme.txt", b"no rom here")])
    # a CRC error: flip one byte of a stored entry's data
    mkzip(SD + "/rom/gbc/bad.zip", [("Bad.gbc", rom_bytes("bad", 4000))], zipfile.ZIP_STORED)
    b = bytearray(open(SD + "/rom/gbc/bad.zip", "rb").read())
    i = b.find(rom_bytes("bad", 4000)[:32])
    b[i + 100] ^= 0xff
    open(SD + "/rom/gbc/bad.zip", "wb").write(bytes(b))
    standin(SD + "/bench/bin/frogbench-gambatte-frog2000", "headless")
    standin(SD + "/system/cores/frog2000-gambatte", "player")
    job = SD + "/bench/zip.fbench"
    wfile(job, "\n".join([
        '#!hold=0',
        'frogbench-gambatte-frog2000 "rom:gameboy/poketan red.zip" --frog2000',
        'frogbench-gambatte-frog2000 "rom:gbc/stored.zip"',
        'frogbench-gambatte-frog2000 "rom:gbc/empty.zip"',
        'frogbench-gambatte-frog2000 "rom:gbc/bad.zip"',
        'player:gambatte "rom:Gameboy/Poketan Red.zip" --warmup=1 --frames=2',
        'frogbench-gambatte-frog2000 "rom:gbc/stored.zip"',
    ]) + "\n")
    r = run_bench("zip", job, env={"STANDIN_PLAYER_WAIT": "0"})
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "zip: exit 0 and results"):
        return
    j = res["jobs"]
    rec1 = job_record(r, j[0])
    ck.ok(rec1 and rec1["rom"] == RUN_ZIP + "/Poketan Red.gb" and rec1["rom_sha"] ==
          hashlib.sha256(gb).hexdigest(), "zip: deflated entry extracted to /mnt/sd/bench/tmp/<name> "
          "(__MACOSX, ._ and readme skipped)", rec1 and rec1["rom"])
    ck.ok(any(l.startswith("# zip %s/rom/Gameboy/Poketan Red.zip -> %s/Poketan Red.gb (20000 bytes)"
                           % (SD, RUN_ZIP)) for l in j[0]["body"]), "zip: '# zip' line logged")
    rec2 = job_record(r, j[1])
    ck.ok(rec2 and rec2["rom"] == RUN_ZIP + "/Game.GBC" and rec2["rom_sha"] ==
          hashlib.sha256(gbc).hexdigest(), "zip: stored entry in a sub folder extracted",
          rec2 and rec2["rom"])
    ck.ok(rec2 and rec2["rom_dir_files"] == ["Game.GBC"],
          "zip: /mnt/sd/bench/tmp emptied between jobs", rec2 and rec2["rom_dir_files"])
    ck.ok(j[2]["skip"] and j[2]["skip"][0].startswith("SKIP zip error=") and
          "rom:gbc/empty.zip" in j[2]["skip"][0], "zip: no ROM inside -> SKIP zip error", j[2]["skip"])
    ck.ok(j[3]["skip"] and j[3]["skip"][0].startswith("SKIP zip error="),
          "zip: CRC error -> SKIP zip error", j[3]["skip"])
    rec5 = job_record(r, j[4])
    want = ["--system=gb", "--rom=%s/rom/Gameboy/Poketan Red.zip" % SD, "--key=Poketan Red",
            "--name=Poketan Red", "--bench=2,1"]
    ck.ok(rec5 and rec5["args"] == want, "zip: player job gets the .zip unchanged", rec5 and rec5["args"])
    ck.eq(os.listdir(RUN_ZIP) if os.path.isdir(RUN_ZIP) else [], [], "zip: nothing left in /mnt/sd/bench/tmp")
    check_summary(ck, r, "zip")


def t_numbering(ck):
    """results/<job>-NNN.txt: a new file per run, NNN one above the highest."""
    reset_fixture()
    wfile(SD + "/rom/nes/a.nes", rom_bytes("a"))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    job = SD + "/bench/num.fbench"
    wfile(job, "#!hold=0\nfrogbench-a rom:nes/a.nes\n")
    got = []
    for i in range(3):
        r = run_bench("num-%d" % i, job)
        got.append(r.new_results)
        ck.ok(r.results and ("results=%s/bench/results/num-%03d.txt" % (SD, i + 1)) in r.results["header"],
              "numbering: run %d header names its file" % (i + 1))
    ck.eq(got, [["num-001.txt"], ["num-002.txt"], ["num-003.txt"]], "numbering: 001, 002, 003")
    rd = SD + "/bench/results"
    for n in ("NUM-009.TXT", "num-abc.txt", "num-010.txt.bak", "numx-050.txt", "num-7.txt", "num--20.txt"):
        wfile(rd + "/" + n, "old " + n)
    before = tree_state(rd)
    r = run_bench("num-4", job)
    ck.eq(r.new_results, ["num-010.txt"], "numbering: after NUM-009.TXT (any case) comes num-010.txt; "
          "other names ignored")
    after = tree_state(rd)
    ck.ok(all(after.get(k) == v for k, v in before.items()), "numbering: earlier results untouched")
    job2 = SD + "/bench/Slate Run.fbench"
    wfile(job2, "#!hold=0\nfrogbench-a rom:nes/a.nes\n")
    r = run_bench("num-5", job2)
    ck.eq(r.new_results, ["Slate Run-001.txt"], "numbering: job name with a blank")


def t_player(ck):
    """player:<core> jobs per the contract; the screen belongs to the player."""
    reset_fixture()
    g1 = SD + "/rom/gb/My Game (USA) [!].gb"
    g2 = SD + "/roms/GBC/Legend of Zebra, The - Lynx's Awakening DX (USA).gbc"
    wfile(g1, rom_bytes("g1"))
    wfile(g2, rom_bytes("g2"))
    wfile(SD + "/rom/snes/s.sfc", rom_bytes("s"))
    standin(SD + "/system/cores/frog2000-gambatte", "player")
    standin(SD + "/bench/bin/frogbench-a", "headless")
    job = SD + "/bench/player.fbench"
    wfile(job, "\n".join([
        '#!hold=0',
        'player:gambatte "rom:gb/My Game (USA) [!].gb" --warmup=12 --frames=34',
        'player:gambatte "rom:Game Boy Color/legend of zebra, the - lynx\'s awakening dx (usa).GBC"',
        'frogbench-a "rom:gb/My Game (USA) [!].gb" --frames=3',
        'player:gambatte "rom:gb/My Game (USA) [!].gb" --system=/mnt/sd/system/bios',
        'player:gambatte "rom:gb/My Game (USA) [!].gb" --frog2000',
        'player:gambatte "%s"' % g1,
        'player:fceumm "rom:gb/My Game (USA) [!].gb"',
        'player:gambatte "rom:gb/My Game (USA) [!].gb" --frames=x',
    ]) + "\n")
    r = run_bench("player", job, env={"STANDIN_CTL": wd_ctl("player", {"headless": "sleep:2.6"})})
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "player: exit 0 and results"):
        return
    j = res["jobs"]
    exe = SD + "/system/cores/frog2000-gambatte"
    want1 = [exe, "--system=gb", "--rom=" + g1, "--key=My Game (USA) [!]", "--name=My Game",
             "--bench=34,12"]
    rec = job_record(r, j[0])
    ck.ok(rec and [rec["argv0"]] + rec["args"] == want1, "player: argv = frog2000-<core> --system=<id> "
          "--rom=<path> --key=<frog_rom_key> --name=<frog_display_name> --bench=F,W", rec and rec["args"])
    ck.eq(j[0]["exec"], ['%s --system=gb "--rom=%s" "--key=My Game (USA) [!]" "--name=My Game" '
                         '--bench=34,12' % (exe, g1)], "player: '# exec' line logs that argv")
    rec = job_record(r, j[1])
    want2 = [exe, "--system=gbc", "--rom=" + g2, "--key=Legend of Zebra, The - Lynx's Awakening DX (USA)",
             "--name=The Legend of Zebra - Lynx's Awakening DX", "--bench=1200,300"]
    ck.ok(rec and [rec["argv0"]] + rec["args"] == want2, "player: gbc via alias + case, ', The' "
          "name, default --bench=1200,300", rec and rec["args"])
    for n, frag in ((4, "--system= is not allowed"), (5, "takes only --warmup=N, --frames=N"),
                    (6, "needs a rom:<system>/<file> ROM"), (7, "unknown core"),
                    (8, "takes only --warmup=N, --frames=N")):
        ck.ok(j[n - 1]["skip"] and frag in j[n - 1]["skip"][0], "player: job %d rejected (%s)" % (n, frag),
              j[n - 1]["skip"])
    ck.eq(len(r.records), 3, "player: rejected jobs start nothing")
    # one owner of the screen
    pl = [x for x in r.records if x["kind"] == "player"]
    hl = [x for x in r.records if x["kind"] == "headless"]
    ck.ok(pl and all(x["fb_start"] == x["fb_end"] >= 1 for x in pl),
          "player: no frame presented by frogbench-run while the player runs",
          [(x["fb_start"], x["fb_end"]) for x in pl])
    ck.ok(hl and all(x["fb_end"] > x["fb_start"] for x in hl),
          "player: (control) the clock is redrawn while a headless job runs",
          [(x["fb_start"], x["fb_end"]) for x in hl])
    closed = [m for m in r.marks if "kind=player" in m]
    ck.ok(len(closed) == 2 and all("fb=closed" in m for m in closed),
          "player: frogbench-run's screen is closed when a player job starts", closed)
    done = [re.search(r"presents=(\d+) \(before (\d+)\)", m) for m in r.marks if "bench player done" in m]
    ck.ok(len(done) == 2 and all(d and d.group(1) == d.group(2) for d in done),
          "player: no redraw attempted while the player runs", [m for m in r.marks if "player done" in m])
    after = len(r.frames)
    ck.ok(after > max(x["fb_end"] for x in pl), "player: screen reopened and redrawn afterwards")
    check_summary(ck, r, "player")


def wd_ctl(name, table):
    p = os.path.join(WD, name + ".ctl.json")
    os.makedirs(WD, exist_ok=True)
    with open(p, "w") as f:
        json.dump(table, f)
    return p


def t_status(ck):
    """Timeouts, exit codes, signals and missing output."""
    reset_fixture()
    for n in "abcdefgh":
        wfile(SD + "/rom/nes/%s.nes" % n, rom_bytes(n))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    job = SD + "/bench/status.fbench"
    wfile(job, "\n".join([
        '#!hold=0', '#!timeout=2',
        'frogbench-a rom:nes/a.nes', 'frogbench-a rom:nes/b.nes', 'frogbench-a rom:nes/c.nes',
        'frogbench-a rom:nes/d.nes', '#!timeout=60', 'frogbench-a rom:nes/e.nes',
        'frogbench-a rom:nes/f.nes', 'frogbench-a rom:nes/g.nes',
    ]) + "\n")
    # f: a baseline out of memory (SIGABRT after std::bad_alloc) is nomem;
    # g: SIGABRT without it stays signal=6
    ctl = wd_ctl("status", {"a.nes": "sleep:30", "b.nes": "exit:3", "c.nes": "signal:11",
                           "d.nes": "noresult", "e.nes": "ok", "f.nes": "badalloc", "g.nes": "signal:6"})
    r = run_bench("status", job, env={"STANDIN_CTL": ctl})
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "status: exit 0 and results"):
        return
    ck.ok(r.secs < 25, "status: the hung job was killed at its timeout", "%.1f s" % r.secs)
    st = [x["status"] for x in res["summary"]]
    ck.eq(st, ["timeout", "exit=3", "signal=11", "no-result", "ok", "nomem", "signal=6"],
          "status: summary statuses")
    b = [j["body"] for j in res["jobs"]]
    ck.ok("# job timed out after 2 s and was killed" in b[0], "status: timeout logged")
    ck.ok("# job exit status 3" in b[1], "status: exit status logged")
    ck.ok("# job killed by signal 11" in b[2], "status: signal logged")
    ck.ok(any("no frame_us/realtime_pct line" in l for l in b[3]), "status: missing output logged")
    ck.ok(any(l.startswith("# job killed by signal 6 after std::bad_alloc") for l in b[5]),
          "status: SIGABRT after std::bad_alloc logged as out of memory", b[5][-4:])
    ck.ok("# job killed by signal 6" in b[6], "status: a plain SIGABRT is a signal", b[6][-4:])
    ck.ok(res["summary"][1]["mean_ms"] != "-", "status: a failed job still shows the numbers it printed")
    check_summary(ck, r, "status")


def t_state(ck):
    """Gameplay-state jobs (states.fbench): state:<system>/<file> from the
    save folder, passed as --state= (headless) and --bench-state= (player)
    with the --pad= script; its size and SHA-256 recorded; a missing state
    is a skip with status no-state, bad tokens are bad jobs."""
    reset_fixture()
    rom = SD + "/rom/snes/My Game.sfc"
    wfile(rom, rom_bytes("s"))
    sta = SD + "/save/snes/My Game.sta"
    data = bytes(range(256)) * 41 + b"frog"
    wfile(sta, data)
    other = SD + "/save/elsewhere.sta"
    wfile(other, b"other state")
    for b in ("frogbench-x-frog2000", "frogbench-x-ref6"):
        standin(SD + "/bench/bin/" + b, "headless")
    standin(SD + "/system/cores/frog2000-snes", "player")
    standin(SD + "/bench/bin/t", "headless")
    job = SD + "/bench/state.fbench"
    wfile(job, "\n".join([
        '#!hold=0',
        'frogbench-x-ref6 "rom:SNES/My Game.sfc" "state:snes/my game.STA" --pad=B:30:4,RIGHT --frames=5',
        'frogbench-x-frog2000 "rom:SNES/My Game.sfc" --frog2000 "state:SNES/My Game.sta" --pad=B:30:4,RIGHT --frames=5',
        'player:snes "rom:SNES/My Game.sfc" "state:snes/My Game.sta" --pad=B:30:4,RIGHT --frames=5',
        'frogbench-x-frog2000 "rom:SNES/My Game.sfc" "state:snes/Not Saved.sta" --frog2000',
        'player:snes "rom:SNES/My Game.sfc" "state:snes/Not Saved.sta"',
        'frogbench-x-frog2000 "rom:SNES/My Game.sfc" "state:%s" --frog2000' % other,
        'frogbench-x-frog2000 "rom:SNES/My Game.sfc" "state:snes/My Game.sta" "state:snes/My Game.sta"',
        'frogbench-x-frog2000 "rom:SNES/My Game.sfc" "state:nosuchsystem/My Game.sta"',
        'frogbench-x-frog2000 "rom:SNES/My Game.sfc" "state:snes/"',
        'tool:t - "state:snes/My Game.sta"',
        'player:snes "rom:SNES/My Game.sfc" --pad=B --pad=A',
        'player:snes "rom:SNES/My Game.sfc" "state:snes/My Game.sta"',
    ]) + "\n")
    r = run_bench("state", job)
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "state: exit 0 and results"):
        return
    j = res["jobs"]
    sha = hashlib.sha256(data).hexdigest()
    rec_line = "# state file=%s bytes=%d sha256=%s" % (sta, len(data), sha)
    for n in (1, 2, 3, 12):
        ck.ok(rec_line in j[n - 1]["body"], "state: job %d records the state's path, size and SHA-256" % n,
              [l for l in j[n - 1]["body"] if l.startswith("# state")])
    rec = [job_record(r, j[n]) for n in range(3)]
    ck.ok(rec[0] and rec[0]["args"] == [rom, "--pad=B:30:4,RIGHT", "--frames=5", "--state=" + sta],
          "state: headless argv = ROM, the job's args, --state=<file found ignoring case>",
          rec[0] and rec[0]["args"])
    ck.ok(rec[1] and rec[1]["args"] == [rom, "--frog2000", "--pad=B:30:4,RIGHT", "--frames=5",
                                        "--state=" + sta],
          "state: the state token may follow other args; system alias any case",
          rec[1] and rec[1]["args"])
    ck.ok(rec[2] and rec[2]["args"][-3:] == ["--bench=5,300", "--bench-state=" + sta,
                                             "--bench-pad=B:30:4,RIGHT"],
          "state: player argv ends --bench=F,W --bench-state=<file> --bench-pad=<spec>",
          rec[2] and rec[2]["args"])
    for n in (4, 5):
        ck.ok(j[n - 1]["skip"] and j[n - 1]["skip"][0].startswith("SKIP no state=snes/Not Saved.sta ")
              and "pause menu's Save State" in j[n - 1]["skip"][0],
              "state: job %d without its state file: 'SKIP no state=' and how to make one" % n,
              j[n - 1]["skip"])
        ck.eq(res["summary"][n - 1]["status"], "no-state", "state: job %d status no-state" % n)
    rec6 = job_record(r, j[5])
    ck.ok(rec6 and rec6["args"][-1] == "--state=" + other and
          "# state file=%s bytes=11 sha256=%s" % (other, hashlib.sha256(b"other state").hexdigest())
          in j[5]["body"], "state: state:/absolute/path is used as it is", rec6 and rec6["args"])
    for n, frag in ((7, "more than one state: token"),
                    (8, 'is not state:<system>/<file> or state:/<path>'),
                    (9, 'is not state:<system>/<file> or state:/<path>'),
                    (10, "a tool job takes no state: token"),
                    (11, "takes only --warmup=N, --frames=N, --pad=SPEC")):
        ck.ok(j[n - 1]["skip"] and frag in j[n - 1]["skip"][0] and
              res["summary"][n - 1]["status"] == "SKIP", "state: job %d is a bad job (%s)" % (n, frag),
              j[n - 1]["skip"])
    rec12 = job_record(r, j[11])
    ck.ok(rec12 and rec12["args"][-2:] == ["--bench=1200,300", "--bench-state=" + sta],
          "state: a player state job without --pad= gets no --bench-pad=", rec12 and rec12["args"])
    ck.eq(len(r.records), 5, "state: skipped and bad jobs start nothing")
    m = re.search(r"ok=(\d+) skipped=(\d+) failed=(\d+)", res["summary_head"] or "")
    ck.eq(m and m.groups(), ("5", "7", "0"), "state: summary counts the no-state jobs as skipped")
    check_summary(ck, r, "state")


def verdicts(res):
    return [next((l.split(" ", 3)[3] for l in j["body"] if l.startswith("# verdict job=")), None)
            for j in res["jobs"]]


def t_live(ck):
    """Live jobs (Omni-Bench.fbench): the launcher's argv plus --live=, bad
    lines, verdicts, a hung and a crashed game in the middle, the logs at
    the end of the results, the final screen."""
    reset_fixture()
    rom = SD + "/rom/snes/My Game.sfc"
    for n in ("My Game", "Hang", "Crash", "Bad", "Quits"):
        wfile(SD + "/rom/snes/%s.sfc" % n, rom_bytes(n))
    sta = SD + "/save/snes/My Game.sta"
    wfile(sta, b"state")
    for c in ("snes", "gambatte"):
        standin(SD + "/system/cores/frog2000-" + c, "player")
    log = SD + "/system/frog2000-log.txt"
    wfile(log, "an older line\n")
    wfile(SD + "/system/frog2000-boot.log", "boot stage one\n" + " " * 5000 + "\n")
    job = SD + "/bench/live.fbench"
    good = 'live:snes "rom:SNES/%s.sfc" --seconds=%d'
    bad = [("live:snes \"rom:SNES/My Game.sfc\"" + a, m) for a, m in (
        ("", "needs --seconds=N"), (" --seconds=0", "takes only"), (" --seconds=5x", "takes only"),
        (" --seconds=4000", "takes only"), (" --seconds=5 --seconds=6", "takes only"),
        (" --seconds=5 --frames=10", "takes only"), (" --seconds=5 --pause=5", "less than --seconds="),
        (" --seconds=5 --system=/x", "--system= is not allowed"),
        (" --seconds=5 --pause=2 --tear-check", "has no --pause="),
        (" --seconds=5 --tear-check --tear-check", "takes only"))] + [
        ('live:nocore "rom:SNES/My Game.sfc" --seconds=5', "unknown core"),
        ('live:gambatte "rom:SNES/My Game.sfc" --seconds=5', "that is live:snes"),
        ('live:snes /abs.sfc --seconds=5', "a live job needs a rom:"),
        ('player:snes "rom:SNES/My Game.sfc" --seconds=5', "a player job takes only")]
    wfile(job, "\n".join(["#!hold=0", "#!caption=0", "#!timeout=3",
                          'live:snes "rom:SNES/My Game.sfc" "state:snes/My Game.sta" --pad=B:30:4 '
                          '--seconds=9 --pause=4',
                          good % ("Hang", 60), good % ("Crash", 9), good % ("Bad", 9), good % ("Quits", 9),
                          'live:snes "rom:SNES/My Game.sfc" "state:snes/None.sta" --seconds=5',
                          good % ("Missing", 5), 'player:snes "rom:SNES/My Game.sfc" --frames=5']
                         + [b for b, _ in bad]) + "\n")
    ctl = wd_ctl("live", {"Hang": "sleep:30", "Crash": "signal:11", "Quits": "noresult"})
    r = run_bench("live", job, env={"STANDIN_CTL": ctl, "STANDIN_LIVE_BAD": "Bad", "STANDIN_PLAYLOG": log,
                                    "STANDIN_PLAYER_WAIT": "0"})
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "live: exit 0 and results"):
        return
    st = [x["status"] for x in res["summary"]]
    ck.eq(st, ["ok", "timeout", "signal=11", "ok", "no-result", "no-state", "SKIP", "ok"] + ["SKIP"] * len(bad),
          "live: a hung and a crashed game do not stop the run")
    rec = job_record(r, res["jobs"][0])
    ck.ok(rec and re.match(r"--batt=\d+$", rec["args"][4]) and rec["args"][:4] + rec["args"][5:] ==
          ["--system=snes", "--rom=" + rom, "--key=My Game", "--name=My Game", "--live=9,4",
           "--bench-state=" + sta, "--bench-pad=B:30:4"],
          "live: argv = the launcher's, --live=N,P, state and pad", rec and rec["args"])
    for j, (_, m) in zip(res["jobs"][8:], bad):
        ck.ok(j["skip"] and "bad job" in j["skip"][0] and m in j["skip"][0], "live: rejected: %s" % j["text"][:70],
              j["skip"])
    ck.eq(verdicts(res)[:8], ["live ok", "live ended=timeout", "live ended=signal=11",
                              "live gaps=2 longest_ms=1251 faults=3 engine=off follow=engine sound_low=2 speed=90.0%",
                              "live ended=no-result", None, None, None], "live: one verdict line per job that ran")
    t = res["text"]
    ck.ok(re.search(r"^## frog2000-log.txt: the \d+ bytes of this run\ndisplay req=auto of My Game.sfc\n"
                    r"display req=auto of Bad.sfc\ndisplay req=auto of Quits.sfc\n\n## frog2000-boot.log\nboot stage one\n", t, re.M) and "an older line" not in t,
          "live: this run's log lines and the boot log are at the end of the results", t[-700:])
    ck.ok(t.rstrip().endswith("# frogbench-run done jobs=%d" % len(st)), "live: the done line is the last one")
    fm = final_mark(r)
    ck.ok(fm and fm[0] == "Finished: 6 of %d run" % len(st), "live: the final screen says Finished", fm)
    ck.ok(mark_has(r, "kind=live fb=closed"), "live: the screen is the player's while it runs")
    check_summary(ck, r, "live")
    save_png(r, -1, "bench-live-final")

    # the tear check: the first game that is there paces it
    wfile(SD + "/rom/gb/zz.gb", rom_bytes("zz"))
    wfile(SD + "/rom/gb/Bad one.gb", rom_bytes("bo"))
    wfile(SD + "/rom/gb/a note.txt", "no game")
    wfile(SD + "/rom/gb/.hidden.gb", "no game")
    wfile(job, "\n".join(["#!hold=0", "#!caption=0",
                          'live:any "rom:GB/None.zip" "rom:gb/BAD ONE.gb" "rom:SNES/My Game.sfc" --seconds=74 --tear-check',
                          'live:any "rom:Gameboy/None.zip" "rom:SNES/My Game.sfc" --pad=B --seconds=5 --tear-check',
                          'live:any "rom:GB/None.zip" "rom:gb/*" "rom:gb/" rom:gb --seconds=5 --tear-check',
                          'live:any --seconds=5']) + "\n")
    r = run_bench("live-tear", job, env={"STANDIN_LIVE_BAD": "Bad", "STANDIN_PLAYER_WAIT": "0"})
    res = r.results
    if ck.ok(r.rc == 0 and res is not None, "live-tear: exit 0 and results"):
        ck.eq([x["status"] for x in res["summary"]], ["ok", "ok", "SKIP", "SKIP"], "live-tear: statuses")
        a = [job_record(r, j) for j in res["jobs"][:2]]
        ck.ok(a[0]["args"][1] == "--rom=" + SD + "/rom/gb/Bad one.gb" and a[0]["args"][0] == "--system=gb" and
              a[0]["args"][5:] == ["--live=74", "--tear-check"], "live-tear: the first of the named games that is there", a[0]["args"])
        ck.ok(a[1]["args"][1] == "--rom=" + rom and a[1]["args"][5:] == ["--live=5", "--bench-pad=B", "--tear-check"],
              "live-tear: a missing game is passed over", a[1]["args"])
        ck.ok("tear_steps=4" in verdicts(res)[0] and verdicts(res)[1] == "live ok",
              "live-tear: the verdict counts the steps", verdicts(res))
        ck.ok("none of the job's games is on the card" in res["jobs"][2]["skip"][0], "live-tear: a wildcard or a folder is no game")

    # a stop with B during the first job: the logs are appended all the
    # same; a log over the cap keeps its beginning and its end
    wfile(job, "#!hold=0\nfrogbench-a rom:snes/Hang.sfc\n" + (good % ("My Game", 5) + "\n") * 2)
    wfile(log, "")
    big = "".join("line %06d of a long log\n" % i for i in range(8000))
    wfile(WD + "/big.txt", big)
    p = SD + "/bench/bin/frogbench-a"
    standin(p, "headless")
    wfile(p, open(p).read().replace("exec ", "cat %s/big.txt >> %s\nexec " % (WD, log), 1), 0o755)
    r = run_bench("live-stop", job, env={"STANDIN_ACT": "sleep:2.5", "FROG_HOST_PAD_SCRIPT":
                                         wd_pad("live-stop", "@1200 B\n@1700 0\n")})
    res = r.results
    if ck.ok(r.rc == 0 and res is not None, "live-stop: exit 0 and results"):
        t = res["text"]
        ck.eq([x["status"] for x in res["summary"]], ["ok", "not-run", "not-run"], "live-stop: stopped with B")
        ck.ok("line 000000 of" in t and "line 007999 of" in t and "line 004000 of" not in t and
              "bytes left out; they are in system/frog2000-log.txt" in t and len(t) < 150000,
              "live-stop: the log is appended after a stop too, at most 128 KiB", len(t))
        ck.ok(final_mark(r) and final_mark(r)[0] == "Stopped: 1 of 3 run", "live-stop: final screen")


def t_retry(ck):
    """A crashed baseline runs once more (fresh working directory), Frog2000
    binaries never; the kernel log of a failed job is recorded."""
    reset_fixture()
    for n in "abcdefg":
        wfile(SD + "/rom/nes/%s.nes" % n, rom_bytes(n))
    wfile(SD + "/system/bios/bios.bin", b"B" * 64)
    standin(SD + "/bench/bin/frogbench-a", "headless")
    standin(SD + "/bench/bin/frogbench-a-frog2000", "headless")
    standin(SD + "/bench/bin/frogbench-a-ref6", "headless")
    flag = os.path.join(WD, "retry.flag")
    flag2 = os.path.join(WD, "retry2.flag")
    for f in (flag, flag2):
        if os.path.exists(f):
            os.remove(f)
    job = SD + "/bench/retry.fbench"
    wfile(job, "\n".join([
        '#!hold=0',
        'frogbench-a rom:nes/a.nes --system=%s/system/bios' % SD,
        'frogbench-a rom:nes/b.nes',
        'frogbench-a-frog2000 rom:nes/c.nes --frog2000',
        'frogbench-a rom:nes/d.nes',
        'frogbench-a rom:nes/e.nes',
        'frogbench-a-ref6 rom:nes/g.nes',
        '#!retry=0',
        'frogbench-a rom:nes/f.nes',
    ]) + "\n")
    ctl = wd_ctl("retry", {"a.nes": "signal-once:11:" + flag, "b.nes": "signal:11", "c.nes": "signal:11",
                           "d.nes": "signal:6", "e.nes": "ok", "f.nes": "signal-once:4:" + flag2,
                           "g.nes": "signal:11"})
    r = run_bench("retry", job, env={"STANDIN_CTL": ctl, "STANDIN_SYSWRITE": "1"})
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "retry: exit 0 and results"):
        return
    runs = {}
    for x in r.records:
        runs.setdefault(os.path.basename(x["rom"]), []).append(x)
    ck.eq({k: len(v) for k, v in sorted(runs.items())},
          {"a.nes": 2, "b.nes": 2, "c.nes": 1, "d.nes": 1, "e.nes": 1, "f.nes": 1, "g.nes": 1},
          "retry: SIGSEGV of a baseline runs twice; Frog2000 headless (-frog2000, -ref6), SIGABRT, ok and #!retry=0 once")
    st = [x["status"] for x in res["summary"]]
    ck.eq(st, ["ok", "signal=11", "signal=11", "signal=6", "ok", "signal=11", "signal=4"], "retry: statuses")
    b = [x["body"] for x in res["jobs"]]
    ck.ok("# retry: a baseline binary crashed (signal=11); running it once more" in b[0] and
          "# retry: second run ok (first run signal=11)" in b[0] and
          "# retried job=1 first_run=signal=11 second_run=ok" in b[0],
          "retry: job 1 says it crashed, ran again and passed", [l for l in b[0] if "retr" in l])
    ck.ok("# retried job=2 first_run=signal=11 second_run=signal=11" in b[1],
          "retry: job 2 crashed twice", [l for l in b[1] if "retr" in l])
    ck.ok(not any("retr" in l for x in b[2:] for l in x), "retry: no other job retried")
    a = runs.get("a.nes", [])
    ck.ok(len(a) == 2 and a[0]["sysdir"] == a[1]["sysdir"] == ["bios.bin"],
          "retry: the second run gets a fresh --system= copy (no first-run save file)",
          [x.get("sysdir") for x in a])
    ck.ok(sum(1 for l in b[0] if l.startswith("# system dir ")) == 2, "retry: system dir copied again")
    for n in (1, 2, 3, 4, 6, 7):
        ck.ok(any(l.startswith("# klog") for l in b[n - 1]),
              "retry: job %d (a failed run) has '# klog' lines" % n)
    ck.ok(not any(l.startswith("# klog") for l in b[4]), "retry: a job that passed has no '# klog' lines")
    notes = [l for l in res["text"].split("\n") if l.startswith("# job ") and "ran once more" in l]
    ck.eq(notes, ["# job 1: the baseline crashed (signal=11) and ran once more: ok",
                  "# job 2: the baseline crashed (signal=11) and ran once more: signal=11"],
          "retry: the summary lists the retried jobs")
    check_summary(ck, r, "retry")


def t_tool(ck):
    """tool:<name> jobs (bench/sound-picker.fbench, bench/screen-picker.fbench): the program in bench/bin
    with the job's arguments after the "-", the screen closed while it runs
    (it draws its own) and reopened after, exit 0 is ok with no frame_us."""
    reset_fixture()
    wfile(SD + "/bench/bin/mytool", "#!/bin/sh\necho \"mytool ran $*\"\nexit 0\n", 0o755)
    wfile(SD + "/bench/bin/badtool", "#!/bin/sh\nexit 3\n", 0o755)
    job = SD + "/bench/tool.fbench"
    wfile(job, "\n".join(['#!hold=0', 'tool:mytool - --x=1', 'tool:badtool -', 'tool:nosuch -',
                          'tool:../bin/mytool -', 'tool: -']) + "\n")
    r = run_bench("tool", job)
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "tool: exit 0 and results"):
        return
    ck.eq([x["status"] for x in res["summary"]], ["ok", "exit=3", "SKIP", "SKIP", "SKIP"],
          "tool: summary statuses")
    ck.ok("mytool ran --x=1" in res["jobs"][0]["body"], "tool: the tool ran with its arguments",
          res["jobs"][0]["body"][-6:])
    ck.ok(any(l.startswith("SKIP missing bin=") for l in res["jobs"][2]["body"]),
          "tool: a missing tool is a SKIP")
    ck.ok(all(any(l.startswith("SKIP bad job: tool:<name>") for l in res["jobs"][i]["body"])
              for i in (3, 4)), "tool: a tool name with a / or none is rejected")
    starts = [m for m in r.marks if "bench job start" in m]
    ck.ok(len(starts) == 2 and all("kind=tool fb=closed" in m for m in starts),
          "tool: the screen is closed while a tool runs", starts)
    ck.ok(sum("bench tool done" in m for m in r.marks) == 2, "tool: the screen is reopened after")
    # the snd_sf2000 volume parameter is put back after every tool run
    # (here there is none: -2, -ENOENT; QEMU s16 checks the real one)
    resets = [m for m in r.marks if "bench tool audio reset rc=" in m]
    ck.ok(len(resets) == 2, "tool: the audio volume reset runs after each tool", resets)


def batt_fields(line):
    return dict(kv.split("=", 1) for kv in line.split()[3:] if "=" in kv)


def t_batt(ck):
    """Per job: battery raw, filtered, acked/unacked counts at start and end."""
    reset_fixture()
    for n in "abc":
        wfile(SD + "/rom/nes/%s.nes" % n, rom_bytes(n))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    bf = os.path.join(WD, "batt.raw")
    os.makedirs(WD, exist_ok=True)
    wfile(bf, "190 1\n")
    job = SD + "/bench/batt.fbench"
    wfile(job, "#!hold=0\nfrogbench-a rom:nes/a.nes\nfrogbench-a rom:nes/b.nes\nfrogbench-a rom:nes/c.nes\n")
    ctl = wd_ctl("batt", {"b.nes": "batt:%s:186:1.5" % bf})
    r = run_bench("batt", job, env={"FROG_HOST_BATT_FILE": bf, "STANDIN_CTL": ctl})
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "batt: exit 0 and results"):
        return
    ok = True
    for j in res["jobs"]:
        ok &= len(j["batt"]) == 2 and j["batt"][0].startswith("# batt start ") and \
            j["batt"][1].startswith("# batt end ")
    ck.ok(ok, "batt: every job logs '# batt start' and '# batt end'")
    s = [batt_fields(l) for j in res["jobs"] for l in j["batt"]]
    need = {"raw", "filt_q8", "filt", "pct", "bars", "level", "mode", "samples", "acked", "unacked",
            "misses", "raw_min", "raw_max"}
    ck.ok(all(need <= set(x) for x in s), "batt: fields raw, filt_q8, filt, pct, level, mode, "
          "acked/unacked counts, raw_min/max", s[0])
    ck.ok(s[0]["raw"] == "190" and s[0]["filt_q8"] == str(190 * 256) and s[0]["filt"] == "190.00" and
          s[0]["mode"] == "acked", "batt: start of job 1 = the injected raw 190, filtered 190.00", s[0])
    ck.ok(s[3]["raw"] == "186" and int(s[3]["filt_q8"]) < 190 * 256,
          "batt: end of job 2 sees the new raw value and the filter moving", s[3])
    ck.ok(int(s[5]["acked"]) > int(s[0]["acked"]) > 0 and s[5]["unacked"] == "0",
          "batt: acked count grows (int_st set: acked mode)", (s[0]["acked"], s[5]["acked"]))
    # unacked: int_st never set -> after 20 misses the module reads dout directly
    reset_fixture()
    wfile(SD + "/rom/nes/a.nes", rom_bytes("a"))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    wfile(job, "#!hold=0\nfrogbench-a rom:nes/a.nes\nfrogbench-a rom:nes/a.nes\n")
    ctl = wd_ctl("batt2", {"a.nes": "sleep:3"})
    r = run_bench("batt-unacked", job, env={"FROG_HOST_BATT_RAW": "195,0", "STANDIN_CTL": ctl})
    res = r.results
    if ck.ok(res is not None and len(res["jobs"]) == 2, "batt: unacked run"):
        e = batt_fields(res["jobs"][1]["batt"][1])
        ck.ok(e["mode"] == "unacked" and int(e["unacked"]) > 0 and e["raw"] == "195",
              "batt: unacked mode and counts logged when int_st never latches", e)
    # CUTOFF at start: nothing written at all
    reset_fixture()
    wfile(SD + "/rom/nes/a.nes", rom_bytes("a"))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    wfile(job, "#!hold=0\nfrogbench-a rom:nes/a.nes\n")
    sd0 = tree_state(SD)
    r = run_bench("batt-cutoff-start", job, env={"FROG_HOST_BATT_RAW": "170", "FROG_HOST_PAD_SCRIPT":
                                                  wd_pad("cut", "@300 A\n@500 0\n")})
    ck.eq(r.rc, 0, "batt: CUTOFF at start: exit 0")
    ck.eq(tree_state(SD), sd0, "batt: CUTOFF at start: nothing written to the SD (no results file)")
    ck.ok(mark_has(r, "battery cutoff at start") and not r.records, "batt: CUTOFF at start: no job runs")
    ck.ok(len(r.frames) >= 1, "batt: CUTOFF at start: the screen says so")
    # CUTOFF while a job runs: job killed, run stops, no more SD writes
    reset_fixture()
    for n in "ab":
        wfile(SD + "/rom/nes/%s.nes" % n, rom_bytes(n))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    wfile(bf, "200 1\n")
    wfile(job, "#!hold=0\nfrogbench-a rom:nes/a.nes\nfrogbench-a rom:nes/b.nes\n")
    ctl = wd_ctl("batt3", {"a.nes": "batt:%s:150:60" % bf})
    r = run_bench("batt-cutoff-mid", job, env={"FROG_HOST_BATT_FILE": bf, "STANDIN_CTL": ctl})
    res = r.results
    ck.ok(r.rc == 0 and r.secs < 40, "batt: CUTOFF mid-run: the job is stopped early", "%.1f s" % r.secs)
    ck.ok(res is not None and len(res["jobs"]) == 1 and res["summary_head"] is None,
          "batt: CUTOFF mid-run: no further jobs, nothing more written")
    ck.ok(mark_has(r, r"bench done jobs=1 finished=3"), "batt: CUTOFF mid-run: 'Battery too low' end")
    fm = final_mark(r, job=True)
    ck.ok(fm is not None and fm[0] == "Battery too low" and fm[6] == "-",
          "batt: CUTOFF mid-run: the final screen explains the stop (no job line)", fm)

    # CUTOFF during a player job's caption: the player never starts, and the
    # final screen explains the stop instead of naming that job
    reset_fixture()
    wfile(SD + "/rom/nes/a.nes", rom_bytes("a"))
    wfile(SD + "/rom/gb/Poketan Red.gb", rom_bytes("pr"))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    standin(SD + "/system/cores/frog2000-gambatte", "player")
    wfile(bf, "200 1\n")
    wfile(job, "#!hold=0\n#!caption=40000\nfrogbench-a rom:nes/a.nes\n"
          "player:gambatte \"rom:gb/Poketan Red.gb\"\nfrogbench-a rom:nes/a.nes\n")
    ctl = wd_ctl("batt4", {"a.nes": "batt:%s:150:0.1" % bf})
    r = run_bench("batt-cutoff-caption", job, env={"FROG_HOST_BATT_FILE": bf, "STANDIN_CTL": ctl})
    fm = final_mark(r, job=True)
    ck.ok(r.rc == 0 and r.secs < 40 and mark_has(r, "bench caption n=2") and
          not [x for x in r.records if x["kind"] == "player"] and mark_has(r, r"bench done jobs=\d+ finished=3"),
          "batt: CUTOFF during the caption: the player never starts, 'Battery too low' end", "%.1f s" % r.secs)
    ck.ok(fm is not None and fm[0] == "Battery too low" and fm[6] == "-",
          "batt: CUTOFF during the caption: the final screen explains the stop, not 'In player: ...'", fm)

    # a list with live jobs: its final screen waits for a button, but not
    # with an empty battery.  A run that the battery ended still shows why
    # for the usual time (5 s on a debug card)
    good = 'live:gambatte "rom:gb/Poketan Red.gb" --seconds=5\n'
    for name, act, lines, jobs in (
            ("job", "batt:%s:150:60", "frogbench-a rom:nes/a.nes\n" + good, 1),
            ("caption", "batt:%s:150:0.1", "#!caption=40000\nfrogbench-a rom:nes/a.nes\n" + good, 2)):
        what = "batt: CUTOFF in a live list, during a " + name
        reset_fixture()
        wfile(SD + "/rom/nes/a.nes", rom_bytes("a"))
        wfile(SD + "/rom/gb/Poketan Red.gb", rom_bytes("pr"))
        standin(SD + "/bench/bin/frogbench-a", "headless")
        standin(SD + "/system/cores/frog2000-gambatte", "player")
        wfile(bf, "200 1\n")
        wfile(job, lines)
        ctl = wd_ctl("batt-live", {"a.nes": act % bf})
        r = run_bench("batt-live-" + name, job, env={"FROG_HOST_BATT_FILE": bf, "STANDIN_CTL": ctl},
                      strace=name == "caption")
        fm = final_mark(r, job=True)
        t = final_time(r)
        shown = r.t_end - t if t else -1
        ck.ok(r.rc == 0 and mark_has(r, r"bench done jobs=\d+ finished=3") and fm and
              fm[0] == "Battery too low" and fm[6] == "-", what + ": the final screen explains the stop", fm)
        ck.ok(5 <= shown < 20, what + ": and stays for the usual time", "%.1f s" % shown)
        res = r.results
        body = [l for l in res["text"].split("\n") if l] if res else []
        ck.ok(res and len(res["jobs"]) == jobs and res["summary_head"] is None and
              body[-1].startswith("# batt start" if name == "job" else "## job 2/2"),
              what + ": the results file ends where the battery did", body[-1:])
        # from the fall on when a job is stopped for it, else from the final screen on
        late = written_since(os.stat(bf).st_mtime if name == "job" else t or 0)
        ck.ok(late == [], what + ": nothing on the card is written after that", late)
        if name == "job":
            continue
        # nor later by the kernel, from its memory: between the last write to
        # the results and the last mark, the final screen's, there is a sync
        calls = strace_calls(r.stderr)
        last = {}
        for f in ("/results/batt-001.txt", "/marks"):
            fd = [ret for n, a, ret in calls if n == "open" and f + '"' in a][:1]
            last[f] = max([i for i, (n, a, _) in enumerate(calls) if n == "write" and [a.split(",")[0]] == fd] or [-1])
        a, b = last.values()
        ck.ok(0 <= a < b and any(n == "sync" for n, _, _ in calls[a:b]),
              what + ": what was written before is on the card when the final screen comes", last)
    # the run is finished and nobody is there: an empty battery ends the wait
    reset_fixture()
    wfile(SD + "/rom/gb/Poketan Red.gb", rom_bytes("pr"))
    standin(SD + "/system/cores/frog2000-gambatte", "player")
    wfile(bf, "180 1\n")
    wfile(job, good)
    ctl = wd_ctl("batt-live", {"Poketan": "batt:%s:150:0.1" % bf})
    r = run_bench("batt-live-finished", job, env={"FROG_HOST_BATT_FILE": bf, "STANDIN_CTL": ctl}, timeout=60)
    fm = final_mark(r)
    ck.ok(r.rc == 0 and fm and fm[0] == "Finished: all 1 done",
          "batt: a finished live list left alone: the empty battery closes its screen", (r.rc, fm))


def wd_pad(name, text):
    p = os.path.join(WD, name + ".pad")
    os.makedirs(WD, exist_ok=True)
    with open(p, "w") as f:
        f.write(text)
    return p


def final_mark(r, job=False):
    """The 'bench screen final' mark: what the final screen says (with
    job=True also its job line, "-" when none is shown)."""
    for m in reversed(r.marks):
        x = re.search(r'bench screen final title="([^"]*)" counts="([^"]*)" notes="([^"]*)" '
                      r'recent=(\S+) bar=(\d+)/(\d+) job="([^"]*)"', m)
        if x:
            return x.groups() if job else x.groups()[:6]
    return None


def final_time(r):
    """When the final screen came up (time.time()): its mark is the last one
    of a run, so it is when the mark file was last written."""
    if not r.marks or "bench screen final" not in r.marks[-1]:
        return None
    return os.stat(r.wd + "/marks").st_mtime


def written_since(t):
    """Files and folders of the card changed after time t."""
    late = []
    for root, _, files in os.walk(SD):
        late += [os.path.relpath(p, SD) for p in [root] + [os.path.join(root, n) for n in files]
                 if os.stat(p).st_mtime > t]
    return sorted(late)


def save_png(r, idx, name):
    """Frame idx (negative: from the end) of run r as $BENCH_TEST_DIR/shots/<name>.png."""
    shots = os.path.join(WD, "shots")
    os.makedirs(shots, exist_ok=True)
    dst = os.path.join(shots, name + ".png")
    if r.frames:
        ppm_to_png(os.path.join(r.wd, "fb", r.frames[idx]), dst)
    return dst


def t_stop(ck):
    """B stops the run after the current job: the rest are "not run" (not
    "skipped"), the final screen gives the real counts and the last jobs
    that ran; A/B/START leaves the end screen."""
    reset_fixture()
    for n in "abcdef":
        wfile(SD + "/rom/nes/%s.nes" % n, rom_bytes(n))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    job = SD + "/bench/stop.fbench"
    wfile(job, "#!hold=0\nfrogbench-a rom:nes/a.nes\nfrogbench-a rom:nes/b.nes\nfrogbench-a rom:nes/c.nes\n")
    ctl = wd_ctl("stop", {"a.nes": "sleep:2.5"})
    r = run_bench("stop", job, env={"STANDIN_CTL": ctl,
                                    "FROG_HOST_PAD_SCRIPT": wd_pad("stop", "@1200 B\n@1700 0\n")})
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "stop: exit 0 and results"):
        return
    st = [x["status"] for x in res["summary"]]
    ck.eq(st, ["ok", "not-run", "not-run"], "stop: job 1 finishes, the rest are not run")
    ck.ok(all(j["body"][:1] == ["# not run: the run was stopped with B"] and not j["skip"]
              for j in res["jobs"][1:]), "stop: '# not run: the run was stopped with B', no SKIP line",
          [j["body"][:2] for j in res["jobs"][1:]])
    ck.ok(res["summary_head"] and res["summary_head"].startswith(
        "## summary jobs=3 ok=1 skipped=0 failed=0 not_run=2 ran=1 time="),
        "stop: summary line jobs=3 ok=1 skipped=0 failed=0 not_run=2 ran=1", res["summary_head"])
    ck.ok("# stopped with B: 1 of 3 jobs ran, 2 not run" in res["text"], "stop: '# stopped with B' note")
    ck.ok(mark_has(r, "bench stop requested") and mark_has(r, "finished=2"), "stop: marks")
    ck.eq(final_mark(r), ("Stopped: 1 of 3 run", "1 ok", "2 not run (stopped with B)", "1", "1", "3"),
          "stop: final screen title/counts/notes/recent jobs/bar")
    check_summary(ck, r, "stop")
    save_png(r, -1, "bench-stopped-small")

    # the showcase case: a skipped (missing) game, B during a later job
    wfile(job, "#!hold=0\n" + "".join("frogbench-a rom:nes/%s.nes\n" % n for n in
                                      ("a", "missing", "c", "d", "e", "f")))
    ctl = wd_ctl("stop-mix", {"c.nes": "sleep:3.5"})
    r = run_bench("stop-mix", job, env={"STANDIN_CTL": ctl,
                                        "FROG_HOST_PAD_SCRIPT": wd_pad("stop-mix", "@2600 B\n@3000 0\n")})
    res = r.results
    if ck.ok(r.rc == 0 and res is not None, "stop-mix: exit 0 and results"):
        st = [x["status"] for x in res["summary"]]
        ck.eq(st, ["ok", "SKIP", "ok", "not-run", "not-run", "not-run"],
              "stop-mix: ok, SKIP (missing ROM), ok (B during it), then not run")
        ck.ok(res["summary_head"] and res["summary_head"].startswith(
            "## summary jobs=6 ok=2 skipped=1 failed=0 not_run=3 ran=2 time="),
            "stop-mix: summary line ok=2 skipped=1 not_run=3 ran=2", res["summary_head"])
        ck.eq(final_mark(r), ("Stopped: 2 of 6 run", "2 ok, 1 skipped", "3 not run (stopped with B)",
                              "1,3", "3", "6"),
              "stop-mix: final screen 'Stopped: 2 of 6 run', '2 ok, 1 skipped', '3 not run', "
              "last results = jobs 1 and 3 (no skipped or not-run rows), bar 3/6")
        ck.eq(len([m for m in r.marks if "bench screen final" in m]), 1,
              "stop-mix: the not-run jobs are written without a redraw per job")
        check_summary(ck, r, "stop-mix")
        ck.info("final screen: %s" % save_png(r, -1, "bench-stopped"))

    # B during the caption of a player job: the player is never started
    reset_fixture()
    wfile(SD + "/rom/gb/g.gb", rom_bytes("g"))
    wfile(SD + "/rom/nes/a.nes", rom_bytes("a"))
    standin(SD + "/system/cores/frog2000-gambatte", "player")
    standin(SD + "/bench/bin/frogbench-a", "headless")
    wfile(job, "#!hold=0\n#!caption=4000\nplayer:gambatte rom:gb/g.gb\nfrogbench-a rom:nes/a.nes\n")
    r = run_bench("stop-caption", job, env={"FROG_HOST_PAD_SCRIPT": wd_pad("stop-caption",
                                                                          "@1500 B\n@1900 0\n")})
    res = r.results
    if ck.ok(r.rc == 0 and res is not None, "stop-caption: exit 0 and results"):
        ck.eq([x["status"] for x in res["summary"]], ["not-run", "not-run"],
              "stop-caption: B on the caption: the player job and the rest are not run")
        ck.eq(len(r.records), 0, "stop-caption: no program was started")
        ck.ok(mark_has(r, r"stop requested \(caption") and r.secs < 4.0 + 3.0,
              "stop-caption: B ends the caption at once", "%.1f s" % r.secs)
        ck.eq(final_mark(r)[:3] if final_mark(r) else None,
              ("Stopped: 0 of 2 run", "0 ok", "2 not run (stopped with B)"), "stop-caption: final screen")

    # end screen: default hold (5 s with frog2000-debug) ends early on A
    reset_fixture()
    wfile(SD + "/rom/nes/a.nes", rom_bytes("a"))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    wfile(job, "frogbench-a rom:nes/a.nes\n")
    r = run_bench("hold-wait", job)
    ck.ok(r.rc == 0 and 5 <= r.secs, "hold: the end screen waits (5 s on a debug card)", "%.1f s" % r.secs)
    ck.eq(final_mark(r), ("All 1 jobs done", "1 ok", "", "1", "1", "1"), "hold: final screen of a full run")
    t_wait = r.secs
    r = run_bench("hold-a", job, env={"FROG_HOST_PAD_SCRIPT": wd_pad("hold", "@200 A\n@400 0\n")})
    ck.ok(r.rc == 0 and r.secs < t_wait - 3, "hold: A leaves the end screen at once", "%.1f s" % r.secs)


def rgb565_ppm(r, g, b):
    """An RGB888 colour through RGB565 as the host framebuffer's PPM expands it."""
    r5, g6, b5 = r >> 3, g >> 2, b >> 3
    return ((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4), (b5 << 3) | (b5 >> 2))


ACCENT = rgb565_ppm(0x7c, 0xd0, 0x6c)  # FROG_C_ACCENT


def ppm_pixel(path, x, y):
    with open(path, "rb") as f:
        data = f.read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    w = int(m.group(1))
    o = m.end() + (y * w + x) * 3
    return tuple(data[o:o + 3])


def is_caption(path):
    """The caption panel: its accent outline on both sides (x 8 and 311)."""
    return all(ppm_pixel(path, x, y) == ACCENT for x in (8, 311) for y in (130, 150, 180))


def t_caption(ck):
    """Before a player job: the caption screen, left on the panel when the
    player starts (no redraw over it), outside the job's timed window."""
    reset_fixture()
    for n in "ab":
        wfile(SD + "/rom/nes/%s.nes" % n, rom_bytes(n))
    wfile(SD + "/rom/gb/Poketan Red.gb", rom_bytes("pr"))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    standin(SD + "/system/cores/frog2000-gambatte", "player")
    job = SD + "/bench/caption.fbench"
    hold = 1500
    wfile(job, "#!hold=0\n#!caption=%d\nfrogbench-a rom:nes/a.nes\nplayer:gambatte \"rom:gb/Poketan Red.gb\"\n"
          "frogbench-a rom:nes/b.nes\n" % hold)
    r = run_bench("caption", job)
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "caption: exit 0 and results"):
        return
    caps = [re.search(r"bench caption n=(\d+) presents=(\d+) hold_ms=(\d+) t_us=(\d+)", m) for m in r.marks
            if "bench caption" in m]
    ck.ok(len(caps) == 1 and caps[0] and caps[0].group(1) == "2" and caps[0].group(3) == str(hold),
          "caption: one caption, before job 2 (the player job), none before headless jobs",
          [m for m in r.marks if "caption" in m])
    pl = [x for x in r.records if x["kind"] == "player"]
    if not ck.ok(len(caps) == 1 and caps[0] and len(pl) == 1, "caption: the player ran once"):
        return
    p = int(caps[0].group(2))
    ck.ok(pl[0]["fb_start"] == pl[0]["fb_end"] == p,
          "caption: nothing presented between the caption and the player's end (the caption stays on "
          "the panel until the player's first frame)", (p, pl[0]["fb_start"], pl[0]["fb_end"]))
    cap_frame = os.path.join(r.wd, "fb", r.frames[p - 1])
    ck.ok(is_caption(cap_frame), "caption: the last frame before the player is the caption panel",
          r.frames[p - 1])
    ck.ok(not is_caption(os.path.join(r.wd, "fb", r.frames[0])) and
          not is_caption(os.path.join(r.wd, "fb", r.frames[-1])),
          "caption: (control) the progress screens have no caption panel")
    shown = pl[0]["mono_start"] * 1e6 - int(caps[0].group(4))
    ck.ok(shown >= hold * 1000 - 20000, "caption: shown %d ms before the player started (hold %d ms)"
          % (shown / 1000, hold))
    tline = [l for l in res["jobs"][1]["body"] if l.startswith("# job time_s=")]
    jt = float(tline[0].split("=")[1]) if tline else -1
    prun = pl[0]["mono_end"] - pl[0]["mono_start"]
    ck.ok(0 <= jt - prun < 0.6 and jt < prun + hold / 1000.0 - 0.5,
          "caption: outside the timed window: '# job time_s=%.1f' vs the player's own run %.2f s "
          "(the %d ms caption is not in it)" % (jt, prun, hold))
    check_summary(ck, r, "caption")
    ck.info("caption screen: %s" % save_png(r, p - 1, "bench-caption"))
    # #!caption=0: no caption, the player job still runs with the screen closed
    wfile(job, "#!hold=0\n#!caption=0\nplayer:gambatte \"rom:gb/Poketan Red.gb\"\n")
    r = run_bench("caption-off", job)
    ck.ok(r.rc == 0 and r.results and [x["status"] for x in r.results["summary"]] == ["ok"] and
          not mark_has(r, "bench caption") and mark_has(r, "kind=player fb=closed"),
          "caption: #!caption=0 runs the player job without a caption")


def strace_calls(text, pid=None):
    """qemu-user -strace lines of frogbench-run: [(name, args, ret)]."""
    out = []
    for l in text.splitlines():
        m = re.match(r"^(\d+) (\w+)\((.*)\) = (-?\d+|0x[0-9a-f]+)", l)
        if m:
            out.append((m.group(2), m.group(3), m.group(4)))
    return out


def t_durable(ck):
    """Power-cut safety of the results file, from frogbench-run's own
    system calls (qemu-user -strace): the results folder is fsynced after
    the file is created, and every finished job's '# result' line is
    fsynced before its 'bench job end' mark (and before the next job);
    the summary is fsynced before exit.  The power cut itself is
    qemu_powercut.py (QEMU sf2000 board)."""
    reset_fixture()
    for n in "abc":
        wfile(SD + "/rom/nes/%s.nes" % n, rom_bytes(n))
    standin(SD + "/bench/bin/frogbench-a", "headless")
    job = SD + "/bench/durable.fbench"
    wfile(job, "#!hold=0\nfrogbench-a rom:nes/a.nes\nfrogbench-a rom:nes/missing.nes\n"
          "frogbench-a rom:nes/b.nes\nfrogbench-a rom:nes/c.nes\n")
    r = run_bench("durable", job, strace=True)
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "durable: exit 0 and results"):
        return
    check_summary(ck, r, "durable")
    calls = strace_calls(r.stderr)
    ck.ok(len(calls) > 50, "durable: strace log (%d calls)" % len(calls))
    fd_res = fd_dir = fd_mark = None
    for i, (n, a, ret) in enumerate(calls):
        if n in ("open", "openat") and ret.isdigit():
            if "/bench/results/durable-001.txt\"" in a:
                fd_res = (ret, i)
            elif a.split(",")[0].endswith("/bench/results\"") and "O_DIRECTORY" in a:
                fd_dir = (ret, i)
            elif "/marks\"" in a:
                fd_mark = ret
    ck.ok(fd_res and fd_dir and fd_mark, "durable: results file, results folder and mark file opened",
          (fd_res, fd_dir, fd_mark))
    if not (fd_res and fd_dir and fd_mark):
        return
    # the folder is fsynced right after the file is created
    after = calls[fd_res[1]:]
    ck.ok(any(n == "fsync" and a == fd_dir[0] for n, a, _ in after[:6]) and fd_dir[1] > fd_res[1],
          "durable: the results folder is fsynced after the file is created (its entry on the card)")
    # mark writes, in order = the lines of the marks file
    mark_writes = [i for i, (n, a, _) in enumerate(calls) if n == "write" and a.split(",")[0] == fd_mark]
    if not ck.eq(len(mark_writes), len(r.marks), "durable: one write per mark line"):
        return
    ends = [mark_writes[k] for k, m in enumerate(r.marks) if "bench job end" in m]
    ck.eq(len(ends), 3, "durable: three 'bench job end' marks (jobs that ran)")
    bad = []
    for e in ends:
        last_w = max(i for i in range(e) if calls[i][0] == "write" and calls[i][1].split(",")[0] == fd_res[0])
        if not any(calls[i][0] == "fsync" and calls[i][1] == fd_res[0] for i in range(last_w + 1, e)):
            bad.append("mark write #%d: no fsync of the results file after its last write #%d" % (e, last_w))
    ck.ok(ends and not bad, "durable: every finished job's '# result' line is fsynced before its "
          "'bench job end' mark (the last write before the mark is the '# result' line)", bad[:2])
    # the job's '# result' line is the last thing frogbench-run wrote before that fsync
    rl = result_lines(res)
    ck.ok(all(len(rl[j["n"]]) == 1 for j in res["jobs"]), "durable: one '# result' line per job, "
          "skipped job included", {k: len(v) for k, v in rl.items()})
    # the summary: synced before exit
    last_w = max(i for i, (n, a, _) in enumerate(calls) if n == "write" and a.split(",")[0] == fd_res[0])
    ck.ok(any(n == "fsync" and a == fd_res[0] for n, a, _ in calls[last_w + 1:]),
          "durable: the summary is fsynced after its last write")
    ck.ok(not any(n in ("open", "openat") and "/bench/results/" in a and "durable-001" not in a and
                  ("O_WRONLY" in a or "O_RDWR" in a) for n, a, _ in calls),
          "durable: no other results file is opened for writing (earlier results never rewritten)")


def ppm_to_png(src, dst):
    with open(src, "rb") as f:
        data = f.read()
    m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    w, h = int(m.group(1)), int(m.group(2))
    pix = data[m.end():]
    raw = b"".join(b"\x00" + pix[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + \
        chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(dst, "wb") as f:
        f.write(png)


def t_screen(ck):
    """Progress screen frames (PNG copies in $BENCH_TEST_DIR/shots for review)."""
    reset_fixture()
    wfile(SD + "/rom/SNES/Super Meteors.smc", rom_bytes("sm"))
    wfile(SD + "/rom/Gameboy/Poketan Red.gb", rom_bytes("pr"))
    standin(SD + "/bench/bin/frogbench-snes-frog2000", "headless")
    standin(SD + "/system/cores/frog2000-gambatte", "player")
    job = SD + "/bench/screen.fbench"
    wfile(job, "\n".join([
        '#!hold=0',
        'frogbench-snes-frog2000 "rom:SNES/Super Meteors.smc" --frog2000',
        'player:gambatte "rom:Gameboy/Poketan Red.gb"',
        'frogbench-snes-frog2000 "rom:SNES/Missing Game.smc" --frog2000',
        'frogbench-snes-frog2000 "rom:SNES/Super Meteors.smc" --frog2000',
    ]) + "\n")
    ctl = wd_ctl("screen", {"Super Meteors": "sleep:2.2"})
    r = run_bench("screen", job, env={"STANDIN_CTL": ctl, "FROG_HOST_BATT_RAW": "192"})
    ck.ok(r.rc == 0 and len(r.frames) >= 6, "screen: frames presented", len(r.frames))
    shots = os.path.join(WD, "shots")
    os.makedirs(shots, exist_ok=True)   # keep the other tests' shots (stop, caption)
    pick = {"first": r.frames[0], "running": r.frames[2] if len(r.frames) > 2 else r.frames[-1],
            "final": r.frames[-1]}
    for k, f in pick.items():
        ppm_to_png(os.path.join(r.wd, "fb", f), os.path.join(shots, "bench-%s.png" % k))
    ck.info("screenshots: %s/bench-{first,running,final}.png" % shots)


def t_real(ck):
    """Real binaries: frogbench-<core>-frog2000 --frog2000 (GET_VARIABLE log),
    baseline vs Frog2000 hashes (for our own two cores: the simple version
    in C vs the fast one), and through frogbench-run: baseline,
    Frog2000 headless and the real qemu player on the same ROM."""
    roms = {"gambatte": ("gb", "tobu.gb"), "quicknes": ("nes", "thwaite.nes"),
            "genesis": ("genesis", "sgdk_cube3d.bin"), "snes": ("snes", "gothicvania.sfc"),
            "gpsp_multicore": ("gba", "tigermoth-20210617-jamedition.gba")}
    # docs/design.md §7 gates of each archive: video identical to the baseline for
    # every core that was made from it (except an archive whose .info lists a no-splash patch,
    # gpSP's G1: see below); audio identical only where the core keeps its audio path
    # (gambatte mono and QuickNES 32 kHz change it; so
    # does a gpSP archive whose .info lists the sound-ring patch, G9: it
    # emits silence where multicore emitted no samples, so its audio hash
    # differs from the shipped core's by design; G9's own gate is
    # cores/gpsp_multicore/test/g9check.sh + gate.sh step 3).
    # Our own two cores are not made from their baselines: their video and
    # audio must be those of their simple versions in C, OURS.
    audio_same = set()
    if not sound_ring_patch("gpsp_multicore"):
        audio_same.add("gpsp_multicore")
    W, F = 120, 480
    table = coreopts_table()
    hashes = {}
    os.makedirs(WD + "/real", exist_ok=True)
    for core in CORES:
        sysid, fn = roms[core]
        rom = os.path.join(ROMS, sysid, fn)
        fb = FBDIR + "/frogbench-%s-frog2000" % core
        base = BASEDIR + "/" + BASELINE[core]
        save = WD + "/real/save-" + core
        bios = WD + "/real/bios-" + core
        for d in (save, bios):
            shutil.rmtree(d, ignore_errors=True)
            os.makedirs(d)
        common = ["--warmup=%d" % W, "--frames=%d" % F]
        extra = ["--system=" + bios] if core == "gpsp_multicore" else []
        runs = {}
        cmds = [("base", [base, rom] + common + extra),
                ("frog2000-plain", [fb, rom] + common + extra + ["--save=" + save, "--logvars"]),
                ("frog2000", [fb, rom, "--frog2000"] + common + extra + ["--save=" + save])]
        if core in OURS:
            cmds.append(("ref", [FBDIR + "/" + OURS[core], rom, "--frog2000"] + common + ["--save=" + save]))
        for tag, cmd in cmds:
            p = subprocess.run([QEMU, "-cpu", "24Kc"] + cmd, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, timeout=900, cwd=WD + "/real")
            out, err = p.stdout.decode(errors="replace"), p.stderr.decode(errors="replace")
            with open(WD + "/real/%s-%s.log" % (core, tag), "w") as f:
                f.write("$ %s\n%s\n--- stderr\n%s" % (" ".join(cmd), out, err))
            m = re.search(r"^hash=v2 video_hash=(\w+) audio_hash=(\w+)$", out, re.M)
            runs[tag] = (p.returncode, m.groups() if m else None, out, err)
            ck.ok(p.returncode == 0 and m, "real %s: %s run ok with a hash line" % (core, tag),
                  (p.returncode, err[-300:]))
        b, pl, fr = runs["base"][1], runs["frog2000-plain"][1], runs["frog2000"][1]
        nosplash = splash_patch(core)
        if b and pl and nosplash:
            # docs/design.md §7.2 G1: the archive drops multicore's 360-frame splash,
            # so its frame f is the baseline's frame f+360 once the game runs
            # and the game sees frogbench's frame-indexed joypad script 360
            # frames earlier: a same-window hash cannot match.  G1's own gate
            # (splash-aware: frame shift, input shift, audio as a stream) is
            # the core stream's test/compare-splash.sh.  Here: the splash
            # removal must be in the lynxed archive (a splash build, e.g. the
            # stock archive lynxed by mistake, hashes like the baseline).
            ck.ok(pl[0] != b[0], "real %s: archive carries %s (docs/design.md §7.2 G1): video hash differs "
                  "from the splash baseline's in the same window" % (core, nosplash),
                  "got %r == baseline" % pl[0])
            ck.info("real %s: baseline video/audio %s/%s, archive %s/%s; output equivalence after the "
                    "splash point is G1's splash-aware gate (cores/%s/test/compare-splash.sh), "
                    "not a same-window hash" % (core, b[0], b[1], pl[0], pl[1], core))
            if sound_ring_patch(core):
                ck.info("real %s: archive carries %s (G9): its audio hash is expected to differ from "
                        "the shipped core's (silence where multicore gave no samples); not compared "
                        "here (cores/%s/test/g9check.sh)" % (core, sound_ring_patch(core), core))
        elif core in OURS:
            rf = runs["ref"][1]
            ck.ok(rf and rf == fr == pl, "real %s: video and audio hash of the fast core == those of the simple one "
                  "in C, with and without --frog2000" % core, (rf, fr, pl))
            ck.ok(not any(l.startswith("core_stats") for t in ("frog2000", "ref") for l in runs[t][2].splitlines()),
                  "real %s: no core_stats line" % core)
            ck.info("real %s: baseline (another emulator) video/audio %s, ours %s" % (core, b, pl))
        elif b and pl:
            ck.eq(pl[0], b[0], "real %s: Frog2000 archive video hash == baseline (docs/design.md §7 gate)" % core)
            if core in audio_same:
                ck.eq(pl[1], b[1], "real %s: audio hash == baseline (audio path unchanged)" % core)
            else:
                ck.info("real %s: audio hash %s the baseline's (this archive changes audio: %s; "
                        "its gate is in the core stream, not a hash)" % (
                            core, "equals" if pl[1] == b[1] else "differs from", info_of(core)))
        hashes[core] = fr
        # GET_VARIABLE log
        err = runs["frog2000"][3]
        got = re.findall(r"^# getvar key=(\S+) value=(.*) src=(\S+)$", err, re.M)
        want = {k: v for c, k, v in table if c == core}
        bad = [(k, v, s) for k, v, s in got if (want.get(k, "(null)"), "frog2000" if k in want else "none")
               != (v, s)]
        if core in OURS:
            ck.ok(not got and not want, "real %s: our own core has no options: it asks for none, and frog_coreopts "
                  "has none for it" % core, (got[:3], want))
        else:
            ck.ok(got and not bad, "real %s: --frog2000 answers GET_VARIABLE from frog_coreopts "
                  "(%d keys asked, table values for table keys, NULL otherwise)" % (core, len(got)), bad[:3])
        asked = {k for k, _, _ in got}
        unasked = sorted(set(want) - asked)
        if unasked:
            ck.info("real %s: table keys this core never asks for: %s" % (core, ", ".join(unasked)))
        ck.ok("# frog2000 options core_id=%s" % core in err, "real %s: --frog2000 names its core id" % core)
        plain = re.findall(r"^# getvar key=(\S+) value=(.*) src=(\S+)$", runs["frog2000-plain"][3], re.M)
        ck.ok(not any(s == "frog2000" for _, _, s in plain), "real %s: without --frog2000 the table is not "
              "used (frogbench's own defaults)" % core)
        with open(WD + "/real/getvar-%s.txt" % core, "w") as f:
            f.write("".join("%s=%s (%s)\n" % g for g in got))
        if core == "gpsp_multicore":
            ck.eq(os.listdir(bios), [], "real gpsp: --system dir left empty (saves go to --save)")
            ck.info("real gpsp: --save dir after the runs: %s" % sorted(os.listdir(save)))
    # one known hash of each of our own cores, at frogbench's default 300/1200
    # frames.  It comes from the simple version in C (OURS with the same
    # arguments); the fast one must give the same.  It changes only when the
    # core is meant to do something else.
    for core, sysid, fn, known in (("snes", "snes", "gothicvania.sfc", ("9c24e3523c90e7e9", "d506b9d29eb24785")),
                                   ("genesis", "genesis", "miniplanets_remix_rev04.bin", ("fa8a705d513f9034", "93627b5d374d9844"))):
        p = subprocess.run([QEMU, "-cpu", "24Kc", FBDIR + "/frogbench-%s-frog2000" % core, os.path.join(ROMS, sysid, fn),
                            "--frog2000", "--save=" + WD + "/real/save-" + core],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=900)
        m = re.search(r"^hash=v2 video_hash=(\w+) audio_hash=(\w+)$", p.stdout.decode(), re.M)
        ck.ok(m and m.groups() == known, "real %s: --frog2000 %s 300/1200 = the hashes of the simple version, %s / %s" % (
            (core, fn) + known), m and m.groups())
    # through frogbench-run, including the real player
    reset_fixture()
    lines = ["#!hold=0", "#!timeout=900"]
    for core in CORES:
        sysid, fn = roms[core]
        wfile(SD + "/rom/%s/%s" % (sysid, fn), open(os.path.join(ROMS, sysid, fn), "rb").read())
        wrapper(SD + "/bench/bin/" + BASELINE[core], BASEDIR + "/" + BASELINE[core])
        wrapper(SD + "/bench/bin/frogbench-%s-frog2000" % core, FBDIR + "/frogbench-%s-frog2000" % core,
                " --save=" + RUN_SAVE)
        have_player = os.path.exists(PLAYERQ + "/frog2000-" + core)
        if have_player:
            player_wrapper(SD + "/system/cores/frog2000-" + core, core, WD + "/real")
        sysarg = " --system=%s/system/bios" % SD if core == "gpsp_multicore" else ""
        lines += ['%s "rom:%s/%s" --warmup=%d --frames=%d%s' % (BASELINE[core], sysid, fn, W, F, sysarg),
                  'frogbench-%s-frog2000 "rom:%s/%s" --frog2000 --warmup=%d --frames=%d%s' % (
                      core, sysid, fn, W, F, sysarg)]
        if have_player:
            lines.append('player:%s "rom:%s/%s" --warmup=%d --frames=%d' % (core, sysid, fn, W, F))
    # a zipped ROM in a player job: the player extracts it itself
    tobu = open(os.path.join(ROMS, "gb", "tobu.gb"), "rb").read()
    mkzip(SD + "/rom/gb/tobu zipped.zip", [("tobu.gb", tobu)])
    if os.path.exists(PLAYERQ + "/frog2000-gambatte"):
        lines.append('player:gambatte "rom:gb/tobu zipped.zip" --warmup=%d --frames=%d' % (W, F))
    job = SD + "/bench/real.fbench"
    wfile(job, "\n".join(lines) + "\n")
    r = run_bench("real-run", job, timeout=3600)
    res = r.results
    if not ck.ok(r.rc == 0 and res is not None, "real run: exit 0 and results", r.rc):
        return
    rows = res["summary"]
    ck.ok(all(x["status"] == "ok" for x in rows), "real run: every job ok",
          [(x["bin"], x["status"]) for x in rows if x["status"] != "ok"])
    byb = {(x["bin"], x["rom"]): x for x in rows}
    for core in CORES:
        sysid, fn = roms[core]
        fr = hashes.get(core)
        row = byb.get(("%s-frog2000" % core, fn))
        ck.ok(row and fr and (row["vhash"], row["ahash"]) == fr,
              "real run %s: frogbench-run parsed the Frog2000 headless hash = direct run" % core,
              row and (row["vhash"], row["ahash"], fr))
        prow = byb.get(("player:" + core, fn))
        if prow is None:
            ck.info("real run %s: no qemu player at %s" % (core, PLAYERQ))
            continue
        ck.ok(prow["status"] == "ok" and fr and (prow["vhash"], prow["ahash"]) == fr,
              "real run %s: in-player hash == Frog2000 headless --frog2000 hash (same archive, "
              "options and input)" % core, (prow["vhash"], prow["ahash"], fr))
        j = [jb for jb in res["jobs"] if jb["text"].startswith("player:" + core + " ")][0]
        ck.ok(any(l.startswith("player_split ") for l in j["body"]),
              "real run %s: player output (player_split) in the results" % core)
    zrow = byb.get(("player:gambatte", "tobu zipped.zip"))
    if zrow:
        ck.ok((zrow["vhash"], zrow["ahash"]) == hashes.get("gambatte"),
              "real run: player job on a .zip = same hashes (the player extracted it)",
              (zrow["vhash"], zrow["ahash"]))
    with open(WD + "/real/summary.txt", "w") as f:
        f.write(res["text"][res["text"].find("## summary"):])
    # the results-file check the QEMU system tests use (check_results.py):
    # summary ok=N failed=0, a hash and frame_us line per job, and every
    # in-player job equal to its Frog2000 headless twin
    import check_results
    njobs = len([x for x in lines if not x.startswith("#")])
    bad = [m for good, m in check_results.check(res["text"], jobs=njobs, require_twin=False) if not good]
    ck.ok(not bad, "real run: check_results.py passes on the results file (%d jobs)" % njobs, bad[:3])


def run_hash(cmd, log, cwd):
    """One qemu-mipsel run: (rc, (video, audio) or None)."""
    p = subprocess.run([QEMU, "-cpu", "24Kc"] + cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       timeout=900, cwd=cwd)
    out, err = p.stdout.decode(errors="replace"), p.stderr.decode(errors="replace")
    with open(log, "w") as f:
        f.write("$ %s\n%s\n--- stderr\n%s" % (" ".join(cmd), out, err))
    m = re.search(r"^hash=v2 video_hash=(\w+) audio_hash=(\w+)$", out, re.M)
    return p.returncode, (m.groups() if m else None)


def t_superfx(ck):
    """check_results.py's Super FX rules on made-up results: a translator
    that was off, and a crash latch in force, are complained about for the
    games that asked for it and for no other.  The results are those of
    earlier cards (core snes9x2005); our own core has no such lines and is
    not asked for them, but it must have had its memory."""
    import check_results
    h = "hash=v2 video_hash=" + "a" * 16 + " audio_hash=" + "b" * 16
    yos = '"rom:SNES/Star Fox.smc" "state:snes/y.sta" --frog2000 --frames=9'
    smw = '"rom:SNES/Super Mango World.smc" --frog2000 --frames=9'

    def res(yosh, plain, extra=(), core="snes9x2005"):
        t = ["# frogbench-run job=x results=y jobs=2"]
        for i, (job, st) in enumerate(((yos, yosh), (smw, plain))):
            t += ["## job %d/2 (line %d): player:%s %s" % (i + 1, i + 1, core, job)]
            if i == 0:
                t += ["# state file=y bytes=1 sha256=" + "0" * 64, "state=y seq=1 bytes=1"] + list(extra)
            t += [h, "frame_us mean=1 p50=1", "uncapped_fps=1 realtime_pct=1"] + ([st] if st else [])
        return "\n".join(t + ["## summary jobs=2 ok=2 skipped=0 failed=0", "# frogbench-run done jobs=2"])
    on, off = "core_stats gsujit active=1 selftest=ok blocks=3", "core_stats gsujit active=0 selftest=%s blocks=0"
    for name, text, want in (
            ("on", res(on, off % "not-run"), []),
            ("off", res(off % "FAILED", off % "not-run"), ["active=0 selftest=FAILED"]),
            ("latched", res(off % "no-memory", off % "not-run", ["superfx latch=in-force"]), ["crash latch is in force"]),
            ("safe", res(off % "no-memory", off % "not-run", ["superfx latch=safe"]), ["L and R were held at power-on"]),
            ("missing line", res(None, off % "not-run"), ["a core_stats gsujit line"]),
            ("never asked", res(off % "not-run", off % "not-run"), ["a core_stats gsujit line"]),
            ("an older card", res(None, None), []),
            ("our own core", res(None, None, core="snes"), []),
            ("our own Genesis core", res(None, None, core="genesis"), []),
            ("our own Genesis core, no memory", res(None, None, core="genesis", extra=[
                "# player core allocations failed=1 first_bytes=528384 tolerated"]), ["all the memory that it asked for"]),
            ("our own core, no memory for its tables", res(None, None, core="snes", extra=[
                "# player core allocations failed=1 first_bytes=528384 tolerated"]), ["all the memory that it asked for"])):
        bad = [m for good, m in check_results.check(text, jobs=2, pairs=False) if not good]
        ck.ok(len(bad) == len(want) and all(w in b for w, b in zip(want, bad)),
              "superfx: %s: %s" % (name, want or "no complaint"), bad)


def t_g8(ck):
    """G8 in the shipped GBA core (): $OUT/cores/
    gpsp_multicore is built with -DFROGOS_SMC_BLOCKS and the smc-blocks
    patch; under qemu frogbench-gpsp_multicore-frog2000 (G8) prints the same
    hashes as the opt-out frogbench-gpsp_multicore-nog8 (G8=0) on
    homebrew.fbench's GBA ROMs (G8 is bit-exact by contract); frogbench-run
    runs homebrew.fbench's GBA jobs as shipped (3 per ROM) and
    check_results.py accepts the results.  A job file that adds a nog8
    comparison job (check_results.py's comparison rule) passes when the
    card carries the binary and is rejected (SKIP rows) when it does not."""
    core = "gpsp_multicore"
    nog8 = FBDIR + "/" + NOG8[core]
    fb = FBDIR + "/frogbench-%s-frog2000" % core
    flags = OUT + "/cores/%s.flags" % core
    info = OUT + "/cores/%s.info" % core
    ck.ok(os.path.exists(flags) and "-DFROGOS_SMC_BLOCKS" in open(flags).read().split(),
          "g8: %s has -DFROGOS_SMC_BLOCKS (G8 is in the default GBA build)" % flags)
    ck.ok(os.path.exists(info) and re.search(r"(^|[ ,])[0-9]*-?frog2000-smc-blocks(,|\s|$)", open(info).read()),
          "g8: %s lists the smc-blocks patch" % info)
    if not ck.ok(os.path.exists(nog8), "g8: qemu opt-out build %s present (cores/gpsp_multicore/build.sh "
                 "G8=0)" % nog8):
        return
    ck.ok(open(nog8, "rb").read() != open(fb, "rb").read(),
          "g8: %s and %s are different builds" % (os.path.basename(fb), os.path.basename(nog8)))
    d = WD + "/g8"
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    W, F = 120, 480
    gba = [l for l in job_lines(JOBS_DIR + "/homebrew.fbench") if re.match(r"^\S+ rom:gba/", l)]
    roms = sorted(set(re.match(r"^\S+ rom:gba/(\S+)", l).group(1) for l in gba))
    ck.ok(len(roms) == 2 and len(gba) == 6 and
          sum(1 for l in gba if l.startswith("frogbench-%s-frog2000 " % core)) == 2,
          "g8: homebrew.fbench has 3 jobs (baseline, Frog2000, player) for each of its 2 GBA ROMs", gba)
    direct = {}
    for fn in roms:
        for tag, b in (("frog2000", fb), ("nog8", nog8)):
            bios, save = d + "/bios-%s-%s" % (tag, fn), d + "/save-%s-%s" % (tag, fn)
            for x in (bios, save):
                os.makedirs(x)
            rc, h = run_hash([b, os.path.join(ROMS, "gba", fn), "--frog2000", "--warmup=%d" % W,
                              "--frames=%d" % F, "--system=" + bios, "--save=" + save],
                             d + "/%s-%s.log" % (tag, fn), d)
            ck.ok(rc == 0 and h, "g8 %s: %s run ok with a hash line" % (fn, tag), rc)
            direct[(fn, tag)] = h
        ck.ok(direct[(fn, "frog2000")] and direct[(fn, "frog2000")] == direct[(fn, "nog8")],
              "g8 %s: Frog2000 (G8) video/audio hashes == the non-G8 build's (--frog2000, %d+%d frames): %s vs %s"
              % (fn, W, F, direct[(fn, "frog2000")], direct[(fn, "nog8")]))
    import check_results
    for variant in ("card", "compare", "compare-missing"):
        reset_fixture()
        for fn in roms:
            wfile(SD + "/rom/gba/" + fn, open(os.path.join(ROMS, "gba", fn), "rb").read())
        wrapper(SD + "/bench/bin/" + BASELINE[core], BASEDIR + "/" + BASELINE[core])
        wrapper(SD + "/bench/bin/frogbench-%s-frog2000" % core, fb, " --save=" + RUN_SAVE)
        if variant == "compare":
            wrapper(SD + "/bench/bin/" + NOG8[core], nog8, " --save=" + RUN_SAVE)
        have_player = variant == "card" and os.path.exists(PLAYERQ + "/frog2000-" + core)
        if have_player:
            player_wrapper(SD + "/system/cores/frog2000-" + core, core, d)
        body = []
        for l in gba:
            if l.startswith("player:") and not have_player:
                continue
            body.append(l.replace("/mnt/sd/", SD + "/"))
            if variant != "card" and l.startswith("frogbench-%s-frog2000 " % core):
                body.append(NOG8[core] + l[len("frogbench-%s-frog2000" % core):])
        lines = ["#!hold=0", "#!timeout=900"] + body
        job = SD + "/bench/g8.fbench"
        wfile(job, "\n".join(lines) + "\n")
        r = run_bench("g8-" + variant, job, timeout=3600)
        res = r.results
        if not ck.ok(r.rc == 0 and res is not None, "g8 (%s): frogbench-run exit 0 and results" % variant, r.rc):
            continue
        rows = res["summary"]
        njobs = len(body)
        ck.eq(len(rows), njobs, "g8 (%s): %d summary rows" % (variant, njobs))
        byb = {(x["bin"], x["rom"]): x for x in rows}
        bad = [m for good, m in check_results.check(res["text"], jobs=njobs, require_twin=False) if not good]
        if variant in ("card", "compare"):
            ck.ok(all(x["status"] == "ok" for x in rows), "g8 (%s): every job ok" % variant,
                  [(x["bin"], x["status"]) for x in rows if x["status"] != "ok"])
            for fn in roms:
                fr = byb.get(("gpsp_multicore-frog2000", fn))
                ck.ok(fr and (fr["vhash"], fr["ahash"]) == direct[(fn, "frog2000")],
                      "g8 (%s) %s: Frog2000 headless row hashes == direct run" % (variant, fn),
                      fr and (fr["vhash"], fr["ahash"]))
                if variant == "compare":
                    nr = byb.get(("gpsp_multicore-nog8", fn))
                    ck.ok(nr and fr and (nr["vhash"], nr["ahash"]) == (fr["vhash"], fr["ahash"]),
                          "g8 (compare) %s: non-G8 row hashes == Frog2000 (G8) row" % fn)
                else:
                    ck.ok(any(l.startswith(fn + ":") and l.count(";") == (2 if have_player else 1)
                              and "g8" not in l for l in res["byrom"]),
                          "g8 (card) %s: speed by rom: baseline, Frog2000%s, no G8 entry"
                          % (fn, ", player" if have_player else ""))
            if variant == "card" and not have_player:
                ck.info("g8 (card): no qemu player at %s: player jobs left out" % PLAYERQ)
            ck.ok(not bad, "g8 (%s): check_results.py passes (%d jobs%s)"
                  % (variant, njobs, ", nog8 job == Frog2000 twin" if variant == "compare" else ""), bad[:3])
            if variant == "compare":
                ok_cmp = [m for good, m in check_results.check(res["text"], jobs=njobs, require_twin=False)
                          if good and m.startswith("G8 comparison job")]
                ck.eq(len(ok_cmp), 4, "g8 (compare): check_results.py compared the 2 nog8 jobs with their twins")
        else:
            sk = {x["bin"]: x["status"] for x in rows}
            cj = [j for j in res["jobs"] if j["text"].startswith(NOG8[core] + " ")]
            ck.ok(len(cj) == 2 and all(j["skip"] == ["SKIP missing bin=%s/bench/bin/%s" % (SD, NOG8[core])]
                                       for j in cj),
                  "g8 (compare-missing): a card without the nog8 binary gives 'SKIP missing bin=' for its jobs",
                  [j["skip"] for j in cj])
            ck.ok(sk.get("gpsp_multicore-frog2000") == "ok" and sk.get("gpsp-multicore-shipped") == "ok",
                  "g8 (compare-missing): the other jobs still run", sk)
            ck.ok(bad, "g8 (compare-missing): check_results.py rejects the results (comparison jobs skipped)")


def t_card(ck):
    """tools/mksd.sh: the card's bench/bin carries what the job files run
    and nothing of the old G8 job (frogbench-gpsp_multicore-g8) nor of the
    cores before our own two: what earlier builds left in
    $OUT/bench/device is not copied; a job file that
    still runs it, or names any binary the card lacks, fails mksd.sh;
    BENCH_EXTRA puts an extra build (the nog8 opt-out) on the card."""
    d = WD + "/card"
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d + "/bin")
    os.makedirs(d + "/players")
    need = ["frogbench-run"] + ["frogbench-%s-frog2000" % c for c in ALL_CORES]
    missing = [n for n in need if not os.path.exists(DEVDIR + "/" + n)]
    if not ck.ok(not missing, "card: device binaries in %s" % DEVDIR, missing):
        return
    # every frogbench-* of DEVDIR, as $OUT/bench/device holds them (the
    # stale G8 build included when it is there): mksd.sh must pick
    for n in sorted(os.listdir(DEVDIR)):
        if n in need or n in (OLD_G8, NOG8["gpsp_multicore"]):
            os.symlink(DEVDIR + "/" + n, d + "/bin/" + n)
    stale = os.path.exists(d + "/bin/" + OLD_G8)
    if not stale:
        shutil.copy(d + "/bin/frogbench-gpsp_multicore-frog2000", d + "/bin/" + OLD_G8)
    for core, old in OLD_CORES.items():
        shutil.copy(d + "/bin/frogbench-%s-frog2000" % core, d + "/bin/" + old)
    jobs = d + "/jobs"
    os.makedirs(jobs)
    ours = ("homebrew.fbench",)
    for n in ("Omni-Bench.fbench", "README-bench.txt") + ours:
        shutil.copy(JOBS_DIR + "/" + n, jobs + "/" + n)

    def mksd(name, jobs_dir, extra=None):
        e = dict(os.environ)
        e.pop("BENCH_EXTRA", None)
        # the baselines as bench/build.sh leaves them: copied, or rebuilt when
        # nobody has the binaries of before Frog2000 (build/baseline)
        e.update({"FROG2000_OUT": OUT, "MKSD_LOG": d + "/%s.log" % name, "BENCH_BASELINE_DIR": DEVDIR})
        e.update(extra or {})
        cmd = [FROG2000 + "/tools/mksd.sh", "--dev", "--partial", "--no-zip", "--asd", d + "/none.asd",
               "--fallback", d + "/none-fallback.asd", "--players", d + "/players",
               "--bench-bin", d + "/bin", "--bench-jobs", jobs_dir, "--sd", d + "/" + name]
        p = subprocess.run(cmd, env=e, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=900)
        out = p.stdout.decode(errors="replace")
        with open(d + "/%s.console" % name, "w") as f:
            f.write("$ %s\n%s" % (" ".join(cmd), out))
        return p.returncode, out

    rc, out = mksd("sd", jobs)
    sd = d + "/sd"
    ck.eq(rc, 0, "card: mksd.sh --partial builds the tree")
    have = set(os.listdir(sd + "/bench/bin")) if os.path.isdir(sd + "/bench/bin") else set()
    ck.ok(OLD_G8 not in have and NOG8["gpsp_multicore"] not in have,
          "card: no frogbench-gpsp_multicore-g8 / -nog8 on the card (the bin dir has %s)"
          % ("a stale " + OLD_G8 if stale else "a planted " + OLD_G8), sorted(have))
    for core, old in OLD_CORES.items():
        ck.ok("frogbench-%s-frog2000" % core in have and old not in have,
              "card: frogbench-%s-frog2000 on the card, a planted %s not" % (core, old), sorted(have))
    p = sd + "/bench/bin/frogbench-gpsp_multicore-frog2000"
    ck.ok(os.path.isfile(p) and open(p, "rb").read() == open(DEVDIR + "/frogbench-gpsp_multicore-frog2000", "rb").read(),
          "card: bench/bin/frogbench-gpsp_multicore-frog2000 (G8) on the card (= %s)" % DEVDIR)
    ck.ok(not [n for n in ours if os.path.exists(sd + "/bench/" + n)], "card: our own job files are not on the card")
    ck.eq(sorted(os.listdir(sd)), ["README-Frog2000.txt", "bench", "system"], "card: no rom, roms or save folder")
    ck.ok(not [x for x, ds, fs in os.walk(sd) if not ds and not fs], "card: no empty folder")
    ck.ok(not [x for x in ("art", "cache", "ui", "bios") if os.path.exists(sd + "/system/" + x)] and
          not os.path.exists(sd + "/bench/results"), "card: no folder of the art pack, the cache, the menu or the results")
    for n in ("Omni-Bench.fbench", "README-bench.txt"):
        p = sd + "/bench/" + n
        ck.ok(os.path.isfile(p) and open(p, "rb").read() == open(jobs + "/" + n, "rb").read(),
              "card: bench/%s on the card is the one under test" % n)
    man = open(sd + "/system/MANIFEST.txt").read() if os.path.exists(sd + "/system/MANIFEST.txt") else ""
    ck.ok(re.search(r"^  ok +bench frogbench-gpsp_multicore-frog2000 ", man, re.M)
          and not re.search(r"frogbench-gpsp_multicore-(no)?g8", man),
          "card: the manifest lists frogbench-gpsp_multicore-frog2000 and no G8 build")
    named = set()
    for n in ("homebrew.fbench",):
        named |= set(l.split()[0] for l in job_lines(jobs + "/" + n) if not l.startswith("player:"))
    ck.ok(named and named <= have, "card: old job files left on a card still find their headless binaries",
          sorted(named - have))
    # an old job file that still runs the G8 job(the card's)
    old = d + "/jobs-old"
    shutil.copytree(jobs, old)
    txt = open(old + "/homebrew.fbench").read()
    txt = re.sub(r'(?m)^(frogbench-gpsp_multicore-frog2000 (.*)\n)', lambda m: m.group(1) + OLD_G8 + " " + m.group(2) + "\n", txt)
    wfile(old + "/homebrew.fbench", txt)
    rc, out = mksd("old-g8", old, {"BENCH_JOBS": "Omni-Bench.fbench homebrew.fbench"})
    ck.ok(rc != 0 and "runs frogbench-gpsp_multicore-g8, which is not in bench/bin" in out,
          "card: a job file with the old G8 job fails mksd.sh (the card no longer carries it)",
          (rc, [l for l in out.splitlines() if "INVALID" in l][:2]))
    # a job file naming a binary nobody builds
    bad = d + "/jobs-bad"
    shutil.copytree(jobs, bad)
    txt = open(bad + "/homebrew.fbench").read().replace("frogbench-gpsp_multicore-frog2000 ", "frogbench-gpsp_multicore-g9 ")
    wfile(bad + "/homebrew.fbench", txt)
    rc, out = mksd("bad-name", bad, {"BENCH_JOBS": "Omni-Bench.fbench homebrew.fbench"})
    ck.ok(rc != 0 and "runs frogbench-gpsp_multicore-g9, which is not in bench/bin" in out,
          "card: a job file naming a binary the card lacks fails mksd.sh",
          (rc, [l for l in out.splitlines() if "INVALID" in l][:2]))
    # BENCH_EXTRA: the opt-out build on request
    if os.path.exists(d + "/bin/" + NOG8["gpsp_multicore"]):
        rc, out = mksd("extra", jobs, {"BENCH_EXTRA": NOG8["gpsp_multicore"]})
        p = d + "/extra/bench/bin/" + NOG8["gpsp_multicore"]
        ck.ok(rc == 0 and os.path.isfile(p), "card: BENCH_EXTRA=%s puts it on the card" % NOG8["gpsp_multicore"], rc)
    else:
        ck.info("card: no %s in %s: BENCH_EXTRA not tested" % (NOG8["gpsp_multicore"], DEVDIR))
    for n in ("old-g8", "bad-name", "extra"):
        shutil.rmtree(d + "/%s.tmp" % n, ignore_errors=True)
        shutil.rmtree(d + "/" + n, ignore_errors=True)


def splash_patch(core):
    """The no-splash patch named in OUT/cores/<core>.info's patches= list
    (gpsp_multicore's G1, docs/design.md §7.2), or None."""
    p = OUT + "/cores/%s.info" % core
    if not os.path.exists(p):
        return None
    m = re.search(r"(?:^|\s)patches=(\S+)", open(p).read())
    hit = [x for x in (m.group(1).split(",") if m else []) if re.search(r"(^|[-:])no-splash$", x)]
    return hit[0] if hit else None


def sound_ring_patch(core):
    """The sound-ring patch named in OUT/cores/<core>.info's patches= list
    (gpsp_multicore's G9, patches/0007: audio differs from the shipped
    core's by design), or None."""
    p = OUT + "/cores/%s.info" % core
    if not os.path.exists(p):
        return None
    m = re.search(r"(?:^|\s)patches=(\S+)", open(p).read())
    hit = [x for x in (m.group(1).split(",") if m else []) if re.search(r"(^|[-:])sound-ring$", x)]
    return hit[0] if hit else None


def info_of(core):
    p = OUT + "/cores/%s.info" % core
    if not os.path.exists(p):
        return "?"
    t = open(p).read()
    m = re.search(r"(channels=\S+|rate=\S+)", t)
    rates = re.findall(r"rate=(\d+)", t)
    return ("rate=%s" % rates[0] if rates else "") + (" " + m.group(1) if m and "channels" in m.group(1) else "")


def coreopts_table():
    src = open(FROG2000 + "/lib/src/frog_coreopts.c").read()
    return re.findall(r'\{ "([^"]+)", "([^"]+)", "([^"]*)" \}', src)


def t_save(ck):
    """--save=DIR keeps the BIOS (--system) dir clean, with a ROM that makes
    gpSP write its own backup file (gba-tests save/sram.gba)."""
    rom = GBAT + "/save/sram.gba"
    if not os.path.exists(rom):
        ck.info("save: no %s" % rom)
        return
    d = WD + "/save"
    shutil.rmtree(d, ignore_errors=True)
    for k in ("bios-frog2000", "save-frog2000", "bios-base", "bios-frog20002", "save-frog20002"):
        os.makedirs(d + "/" + k)
        wfile(d + "/" + k + "/notes.txt", "keep me\n")
    fb = FBDIR + "/frogbench-gpsp_multicore-frog2000"
    base = BASEDIR + "/" + BASELINE["gpsp_multicore"]
    st0 = tree_state(d + "/bios-frog2000")
    runs = [("frog2000", [fb, rom, "--warmup=30", "--frames=240", "--system=" + d + "/bios-frog2000",
                        "--save=" + d + "/save-frog2000"]),
            ("frog20002", [fb, rom, "--frog2000", "--warmup=30", "--frames=240", "--system=" + d + "/bios-frog20002",
                         "--save=" + d + "/save-frog20002"]),
            ("base", [base, rom, "--warmup=30", "--frames=240", "--system=" + d + "/bios-base"])]
    for tag, cmd in runs:
        p = subprocess.run([QEMU, "-cpu", "24Kc"] + cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=900, cwd=d)
        with open(d + "/%s.log" % tag, "wb") as f:
            f.write(p.stdout + b"\n--- stderr\n" + p.stderr)
        ck.eq(p.returncode, 0, "save: %s run" % tag)
    ck.eq(tree_state(d + "/bios-frog2000"), st0, "save: Frog2000 frogbench --system=DIR --save=DIR2: "
          "nothing written into the BIOS dir")
    written = sorted(set(os.listdir(d + "/save-frog2000")) - {"notes.txt"})
    ck.ok(written, "save: gpSP's own backup file went to the --save dir", written)
    ck.eq(sorted(os.listdir(d + "/bios-frog20002")), ["notes.txt"], "save: --frog2000: BIOS dir clean")
    ck.eq(sorted(os.listdir(d + "/save-frog20002")), ["notes.txt"],
          "save: --frog2000 (gpsp_save_method=libretro): gpSP writes no file of its own")
    hazard = sorted(set(os.listdir(d + "/bios-base")) - {"notes.txt"})
    ck.info("save: (control) the repository frogbench writes %s into its --system dir; frogbench-run "
            "therefore gives every headless job a RAM copy of --system (bios test)" % (hazard or "nothing"))


TESTS = [("static", t_static), ("parse", t_parse), ("missing", t_missing), ("zip", t_zip),
         ("numbering", t_numbering), ("player", t_player), ("status", t_status), ("state", t_state),
         ("live", t_live), ("bios", t_bios),
         ("retry", t_retry), ("tool", t_tool), ("batt", t_batt),
         ("stop", t_stop), ("caption", t_caption), ("durable", t_durable),
         ("screen", t_screen), ("save", t_save), ("real", t_real),
         ("superfx", t_superfx), ("g8", t_g8), ("card", t_card)]


def main():
    want = sys.argv[1:]
    if want == ["list"]:
        print(" ".join(n for n, _ in TESTS))
        return 0
    for p in (QEMU, RUN):
        if not os.path.exists(p):
            print("run.py: missing %s (run bench/build.sh)" % p)
            return 1
    if SD.encode() not in open(RUN, "rb").read():
        print("run.py: %s was not built with FROG_SD=%s" % (RUN, SD))
        return 1
    os.makedirs(WD, exist_ok=True)
    ck = Checks()
    for name, fn in TESTS:
        if want and name not in want:
            continue
        print("== %s" % name)
        t0 = time.time()
        try:
            fn(ck)
        except Exception as e:  # a crash in a test is a failed check
            import traceback
            traceback.print_exc()
            ck.ok(False, "%s: test raised %r" % (name, e))
        print("   (%.1f s)" % (time.time() - t0))
    print("bench qemu tests: %d checks, %d failed" % (ck.n, len(ck.fails)))
    for f in ck.fails:
        print("FAILED: " + f)
    return 1 if ck.fails else 0


if __name__ == "__main__":
    sys.exit(main())
