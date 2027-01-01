#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""test/fingerprint.py: run a .fbench job list headless
under qemu-user and compare it with device results files.

For every job of FBENCH the qemu twin of the job's binary (the non-PIE
qemu-mipsel link of the same core archive and frogbench.c, or the FROG_HOST
qemu build of the player) runs the job's ROM with the job's
--warmup/--frames and arguments under qemu-mipsel-gate -cpu hc15xx (empty
environment, wall clock 0, stepped monotonic clock, fixed AT_RANDOM; see
tools/qemu-hc15xx/build.sh).  The video/audio hashes (hash=v2, the same
function on the device and here) are compared with each --device results
file, matched by binary label and ROM name ("# result" lines).  The device
binaries themselves (static PIE for the SF2000's NOMMU kernel) do not start
under qemu-user, hence the twins.

With --cost PLUGIN (qemu's contrib cache plugin, libcache.so) every headless
job also runs twice more with --nohash under the L1 model (default 16 KiB
2-way 16-byte lines, LRU, the geometry the SNES calibration
found): once with --frames=0 and once with the job's frames, and the
difference per frame gives insns, D-misses and I-misses of the measured
window.  The model estimate is
    ms = (A*insns + B*dmiss + C*imiss) / (MHZ*1000)
(--model A,B,C, default 2.00,53.36,158.51 at 918 MHz), and the report fits
one factor per core (device ms / model ms, least squares) and a global
3-coefficient refit, with residuals.

    fingerprint.py --fbench F --device R [--device R2]... --rom-map M --roms DIR
                   --bin-dir D [--bin-dir D2]... [--player-dir D]
                   [--qemu QEMU] [--cost PLUGIN] [--geometry S,W,L]
                   [--model A,B,C] [--mhz 918] [-j N] [--jobs 1-10,12]
                   [--alias LABEL=LABEL]... [--board RESULTS [--board-ns 2]] --out DIR

--alias A=B compares device rows labelled A (e.g. an older separate
gpsp_multicore-g8 job) with the twin run of label B.  --board RESULTS (a
results file of test/qemu/fp_sysbench.py: the card's own binaries on the
board model under -icount, NS ns per guest instruction) adds per job: the
board model's hashes vs the first --device file, the instruction count per
frame of the real binary (guest ms / NS, kernel included), its ratio to the
twin's, and the device CPI it implies (device ms * MHz / instructions).

ROM map (--rom-map): one line per ROM, tab separated:
    <path after "rom:">  <file name in --roms>  <sha256 of that file>
The file is checked against the sha256 before use.  Zipped ROMs (".zip"
in the job) are mapped to the uncompressed ROM: frogbench-run extracts the
zip before a headless job, and the player's content loader extracts it in
memory, so the core sees the same bytes.

Outputs in --out: runs/<job>.json (cached, keyed on the argv and the sha256 of
the binary and ROM it names; delete to rerun), table.tsv,
report.txt.  Exit status 1 when a job fails or a hash differs from the first
--device file, else 0.
"""
import argparse
import concurrent.futures as cf
import hashlib
import json
import math
import os
import re
import shlex
import subprocess
import sys
import tempfile

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCR = FROG2000 + "/build"
OUT0 = os.environ.get("OUT") or os.environ.get("FROG2000_OUT") or SCR + "/out"
QEMU0 = OUT0 + "/qemu-hc15xx/inst/bin/qemu-mipsel-gate"
# rom: folder -> player --system id (frogbench-run's system table)
SYS = {"snes": "snes", "gameboy advance": "gba", "gba": "gba", "sega genesis": "genesis",
       "genesis": "genesis", "megadrive": "genesis", "nes": "nes", "gameboy": "gb", "gb": "gb",
       "gameboy color": "gbc", "gbc": "gbc", "master system": "sms", "sms": "sms",
       "game gear": "gg", "gg": "gg", "pc engine": "pce", "pce": "pce"}
CORE_OF = [("snes9x2005", "snes9x2005"), ("snes", "snes"),      # the first that fits
           ("gpsp", "gpsp"), ("picodrive", "picodrive"), ("genesis", "genesis"),
           ("quicknes", "quicknes"), ("gambatte", "gambatte"), ("pce_fast", "pce_fast")]
R_RES = re.compile(r"^# result job=(\d+) status=(\S+) mean_ms=(\S+) speed_pct=(\S+) "
                   r"video_hash=(\S+) audio_hash=(\S+) binary=(\S+) rom=(.*)$")


def core_of(label):
    for k, v in CORE_OF:
        if k in label:
            return v
    return label


def parse_fbench(path):
    jobs = []
    for n, line in enumerate(open(path), 1):
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        t = shlex.split(s)
        jobs.append(dict(line=n, bin=t[0], args=t[1:], text=s))
    return jobs


def parse_device(path):
    res = {}
    for line in open(path, errors="replace"):
        m = R_RES.match(line.rstrip("\n"))
        if m:
            j, st, ms, sp, vh, ah, b, rom = m.groups()
            res[(b, rom.strip())] = dict(job=int(j), status=st, ms=None if ms == "-" else float(ms),
                                         speed=sp, video=vh, audio=ah)
    return res


def load_map(path, romdir):
    mp = {}
    for line in open(path):
        if not line.strip() or line.startswith("#"):
            continue
        k, f, sha = line.rstrip("\n").split("\t")
        mp[k] = (os.path.join(romdir, f), sha)
    return mp


def sha256(p):
    h = hashlib.sha256()
    with open(p, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def label_of(job):
    b = job["bin"]
    return b if b.startswith("player:") else b[len("frogbench-"):] if b.startswith("frogbench-") else b


def plan(job, a, mp):
    """-> (label, rom_key, rom_name, argv without qemu, frames, warmup, is_player)"""
    args = list(job["args"])
    romarg = next(x for x in args if x.startswith("rom:"))
    key = romarg[4:]
    path, _ = mp[key]
    warm = frames = None
    for x in args:
        if x.startswith("--warmup="):
            warm = int(x.split("=", 1)[1])
        if x.startswith("--frames="):
            frames = int(x.split("=", 1)[1])
    label = label_of(job)
    if job["bin"].startswith("player:"):
        core = job["bin"][7:]
        exe = os.path.join(a.player_dir, "frog2000-" + core)
        sysid = SYS[key.split("/", 1)[0].lower()]
        name = os.path.splitext(os.path.basename(key))[0]
        argv = [exe, "--system=" + sysid, "--rom=" + path, "--key=" + name, "--name=" + name,
                "--bench=%d,%d" % (frames, warm)]
        return label, key, os.path.basename(key), argv, frames, warm, True
    exe = None
    for d in a.bin_dir:
        if os.path.exists(os.path.join(d, job["bin"])):
            exe = os.path.join(d, job["bin"])
            break
    if not exe:
        raise SystemExit("no qemu twin of %s in %s" % (job["bin"], a.bin_dir))
    rest = []
    for x in args:
        if x == romarg:
            continue
        if x.startswith("--system="):
            x = "--system=@SYSDIR@"   # the device copied 0 files: an empty directory
        rest.append(x)
    return label, key, os.path.basename(key), [exe, path] + rest, frames, warm, False


def qrun(a, argv, wd, plugin_log=None, extra=None):
    cmd = [a.qemu, "-cpu", "hc15xx"]
    if plugin_log:
        s, w, l = a.geometry
        pa = ("dcachesize=%d,dassoc=%d,dblksize=%d,icachesize=%d,iassoc=%d,iblksize=%d,"
              "evict=lru,limit=0" % (s, w, l, s, w, l))
        cmd += ["-plugin", a.cost + "," + pa, "-d", "plugin", "-D", plugin_log]
    sysdir = os.path.join(wd, "sys")
    os.makedirs(sysdir, exist_ok=True)
    argv = [x.replace("@SYSDIR@", sysdir) for x in argv] + (extra or [])
    p = subprocess.run(cmd + argv, cwd=wd, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       timeout=a.timeout)
    return p.returncode, p.stdout.decode(errors="replace"), p.stderr.decode(errors="replace")


def sumrow(path):
    # contrib cache plugin: "core #, daccess, dmiss, drate, iaccess, imiss, irate"
    for line in open(path):
        t = line.split()
        if len(t) >= 7 and (t[0] == "sum" or t[0] == "0"):
            return int(t[1]), int(t[2]), int(t[4]), int(t[5])
    raise RuntimeError("no cache summary in " + path)


def with_frames(argv, frames, is_player, warm):
    out = []
    for x in argv:
        if x.startswith("--frames="):
            x = "--frames=%d" % frames
        out.append(x)
    return out


_SHA = {}


def file_sha(path):
    st = os.stat(path)
    k = (os.path.abspath(path), st.st_size, st.st_mtime_ns)
    if k not in _SHA:
        h = hashlib.sha256()
        with open(path, "rb") as f:
            for blk in iter(lambda: f.read(1 << 20), b""):
                h.update(blk)
        _SHA[k] = h.hexdigest()
    return _SHA[k]


def do_job(a, idx, job, mp):
    label, key, rname, argv, frames, warm, is_player = plan(job, a, mp)
    cache = os.path.join(a.out, "runs", "%02d.json" % idx)
    # the cache is keyed on the argv and on the bytes it names (binary, ROM):
    # a twin rebuilt or a ROM replaced at the same path is run again
    ident = {x: file_sha(x) for x in argv if os.path.isfile(x)}
    if os.path.exists(cache):
        r = json.load(open(cache))
        if r.get("argv") == argv and r.get("ident") == ident and (not a.cost or is_player or "insns" in r):
            return r
    r = dict(idx=idx, label=label, rom=rname, key=key, argv=argv, frames=frames, warmup=warm,
             player=is_player, ident=ident)
    with tempfile.TemporaryDirectory(dir=a.out) as wd:
        rc, so, se = qrun(a, argv, wd)
        r["rc"] = rc
        h = [l for l in so.splitlines() if l.startswith("hash=v2 ")]
        w = [l for l in so.splitlines() if l.startswith("warmup=")]
        r["hashline"] = h[-1] if h else None
        r["warmline"] = w[-1] if w else None
        m = re.search(r"video_hash=(\S+) audio_hash=(\S+)", h[-1]) if h else None
        r["video"], r["audio"] = (m.group(1), m.group(2)) if m else ("-", "-")
        if rc != 0:
            r["err"] = (so + se)[-600:]
        if a.cost and not is_player and rc == 0:
            v = []
            for f in (0, frames):
                pl = os.path.join(wd, "c%d.plugin" % f)
                av = with_frames(argv, f, False, warm) + ["--nohash"]
                crc, cso, cse = qrun(a, av, wd, plugin_log=pl)
                if crc != 0:
                    r["cost_err"] = (cso + cse)[-600:]
                    break
                v.append(sumrow(pl))
            if len(v) == 2:
                d = [(y - x) / frames for x, y in zip(v[0], v[1])]
                r["dacc"], r["dmiss"], r["insns"], r["imiss"] = d
    os.makedirs(os.path.dirname(cache), exist_ok=True)
    json.dump(r, open(cache, "w"), indent=1)
    return r


def model_ms(a, r):
    A, B, C = a.model
    return (A * r["insns"] + B * r["dmiss"] + C * r["imiss"]) / (a.mhz * 1000.0)


def solve3(rows):
    """least squares y = x.(i, d, m) by normal equations -> (a, b, c)"""
    M = [[0.0] * 3 for _ in range(3)]
    v = [0.0] * 3
    for x, y in rows:
        for i in range(3):
            v[i] += x[i] * y
            for j in range(3):
                M[i][j] += x[i] * x[j]
    # Gaussian elimination with partial pivoting
    A = [M[i] + [v[i]] for i in range(3)]
    for c in range(3):
        p = max(range(c, 3), key=lambda k: abs(A[k][c]))
        A[c], A[p] = A[p], A[c]
        for k in range(3):
            if k != c:
                f = A[k][c] / A[c][c]
                A[k] = [A[k][j] - f * A[c][j] for j in range(4)]
    return [A[i][3] / A[i][i] for i in range(3)]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--fbench", required=True)
    ap.add_argument("--device", action="append", default=[])
    ap.add_argument("--rom-map", required=True)
    ap.add_argument("--roms", required=True)
    ap.add_argument("--bin-dir", action="append", default=[])
    ap.add_argument("--player-dir")
    ap.add_argument("--qemu", default=QEMU0)
    ap.add_argument("--cost")
    ap.add_argument("--geometry", default="16384,2,16")
    ap.add_argument("--model", default="2.00,53.36,158.51")
    ap.add_argument("--mhz", type=float, default=918.0)
    ap.add_argument("-j", type=int, default=2)
    ap.add_argument("--jobs")
    ap.add_argument("--alias", action="append", default=[])
    ap.add_argument("--board")
    ap.add_argument("--board-ns", type=float, default=2.0)
    ap.add_argument("--timeout", type=int, default=3600)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    a.geometry = [int(x) for x in a.geometry.split(",")]
    a.model = [float(x) for x in a.model.split(",")]
    os.makedirs(a.out, exist_ok=True)

    jobs = parse_fbench(a.fbench)
    sel = set()
    if a.jobs:
        for part in a.jobs.split(","):
            lo, _, hi = part.partition("-")
            sel.update(range(int(lo), int(hi or lo) + 1))
    mp = load_map(a.rom_map, a.roms)
    for k, (p, sha) in mp.items():
        if not os.path.exists(p) or sha256(p) != sha:
            raise SystemExit("ROM %s: %s missing or sha256 differs" % (k, p))
    devs = [(os.path.basename(os.path.dirname(os.path.abspath(d))) + "/" + os.path.basename(d),
             parse_device(d)) for d in a.device]
    alias = dict(x.split("=", 1) for x in a.alias)

    todo = [(i, j) for i, j in enumerate(jobs, 1) if not sel or i in sel]
    with cf.ThreadPoolExecutor(max_workers=a.j) as ex:
        futs = {ex.submit(do_job, a, i, j, mp): i for i, j in todo}
        res = {}
        for f in cf.as_completed(futs):
            r = f.result()
            res[r["idx"]] = r
            print("job %2d %-34s %-44s %s %s%s" % (r["idx"], r["label"], r["rom"][:44], r["video"],
                  r["audio"], "" if r["rc"] == 0 else " rc=%d" % r["rc"]), flush=True)

    bad = 0
    lines = []
    tsv = ["\t".join(["job", "label", "rom"] + sum([[n + ":video", n + ":audio", n + ":ms", n + ":eq"]
                                                     for n, _ in devs], [])
                     + ["qemu:video", "qemu:audio", "insns", "dmiss", "imiss", "model_ms"])]
    lines.append("%-3s %-26s %-22s %-16s %-16s %s" % ("job", "label", "rom", "qemu video", "qemu audio",
                                                     "  ".join("%s v/a, ms" % n for n, _ in devs)))
    for i in sorted(res):
        r = res[i]
        cols = [str(i), r["label"], r["rom"]]
        txt = "%-3d %-26s %-22s %-16s %-16s" % (i, r["label"], r["rom"][:22], r["video"], r["audio"])
        for k, (n, d) in enumerate(devs):
            dv = d.get((r["label"], r["rom"]))
            if dv is None:
                # no row for this job in the device file (a renamed label or
                # ROM, a job missing from the results): nothing compared,
                # so the first device file's verdict cannot be PASS
                if k == 0:
                    bad += 1
                cols += ["-", "-", "-", "n/a"]
                txt += "  n/a" + ("  MISSING in the device results" if k == 0 else "")
                continue
            if dv["video"] == "-":
                eq = "dev-failed"
            else:
                eq = "%s/%s" % ("=" if dv["video"] == r["video"] else "DIFF",
                                "=" if dv["audio"] == r["audio"] else "DIFF")
            if k == 0 and eq != "=/=":
                bad += 1
            cols += [dv["video"], dv["audio"], "-" if dv["ms"] is None else "%.3f" % dv["ms"], eq]
            txt += "  %s %s" % (eq, "-" if dv["ms"] is None else "%.3f" % dv["ms"])
        if r["rc"] != 0:
            bad += 1
            txt += "  FAILED rc=%d" % r["rc"]
        cm = ["-"] * 4
        if "insns" in r:
            cm = ["%.0f" % r["insns"], "%.1f" % r["dmiss"], "%.1f" % r["imiss"], "%.3f" % model_ms(a, r)]
        cols += [r["video"], r["audio"]] + cm
        tsv.append("\t".join(cols))
        lines.append(txt)
    # device rows of aliased labels (e.g. an older G8 job) vs the qemu twin of the target
    for n, d in devs:
        for (lab, rom), dv in sorted(d.items()):
            if lab in alias:
                tgt = [r for r in res.values() if r["label"] == alias[lab] and r["rom"] == rom]
                if tgt:
                    r = tgt[0]
                    lines.append("    %s %s %s (alias of %s): %s/%s" % (n, lab, rom, alias[lab],
                                 "=" if dv["video"] == r["video"] else "DIFF",
                                 "=" if dv["audio"] == r["audio"] else "DIFF"))
    open(os.path.join(a.out, "table.tsv"), "w").write("\n".join(tsv) + "\n")

    # board model (fp_sysbench.py results: the card's own binaries under -icount)
    if a.board and devs:
        bd = parse_device(a.board)
        d0 = devs[0][1]
        lines.append("")
        lines.append("board model %s (card binaries, -icount: %g ns per guest instruction):" % (a.board, a.board_ns))
        lines.append("%-3s %-26s %-22s %-9s %10s %10s %7s %8s %6s" % (
            "job", "label", "rom", "hash/dev", "guest i/f", "twin i/f", "ratio", "dev ms", "CPI"))
        for i in sorted(res):
            r = res[i]
            b = bd.get((r["label"], r["rom"]))
            dv = d0.get((r["label"], r["rom"]))
            if not b:
                continue
            eq = "n/a" if not dv else "%s/%s" % ("=" if dv["video"] == b["video"] else "DIFF",
                                               "=" if dv["audio"] == b["audio"] else "DIFF")
            if dv and dv["video"] != "-" and eq != "=/=":
                bad += 1
            gi = b["ms"] * 1e6 / a.board_ns if b["ms"] else None
            ti = r.get("insns")
            cpi = dv["ms"] * a.mhz * 1000 / gi if (dv and dv["ms"] and gi) else None
            lines.append("%-3d %-26s %-22s %-9s %10s %10s %7s %8s %6s" % (
                i, r["label"], r["rom"][:22], eq, "%.0f" % gi if gi else "-", "%.0f" % ti if ti else "-",
                "%.3f" % (gi / ti) if gi and ti else "-", "%.3f" % dv["ms"] if dv and dv["ms"] else "-",
                "%.2f" % cpi if cpi else "-"))
    # cost model
    if a.cost and devs:
        d0 = devs[0][1]
        rows = []
        for i in sorted(res):
            r = res[i]
            dv = d0.get((r["label"], r["rom"]))
            if "insns" in r and dv and dv["ms"]:
                rows.append((r, dv["ms"], model_ms(a, r)))
        if rows:
            lines.append("")
            lines.append("cost model %s, geometry %s, %g MHz: ms = (%.2f*insns + %.2f*dmiss + %.2f*imiss)/%gk"
                         % (devs[0][0], "x".join(map(str, a.geometry)), a.mhz, a.model[0], a.model[1],
                            a.model[2], a.mhz))
            lines.append("%-3s %-26s %-22s %9s %7s %7s %8s %8s %7s %7s" % (
                "job", "label", "rom", "insns/f", "dmiss/f", "imiss/f", "dev ms", "model", "m/d", "k*m/d"))
            byc = {}
            for r, dm, mm in rows:
                byc.setdefault(core_of(r["label"]), []).append((r, dm, mm))
            kf = {c: sum(dm * mm for _, dm, mm in v) / sum(mm * mm for _, dm, mm in v) for c, v in byc.items()}
            for r, dm, mm in rows:
                k = kf[core_of(r["label"])]
                lines.append("%-3d %-26s %-22s %9.0f %7.0f %7.0f %8.3f %8.3f %7.3f %7.3f" % (
                    r["idx"], r["label"], r["rom"][:22], r["insns"], r["dmiss"], r["imiss"], dm, mm,
                    mm / dm, k * mm / dm))
            lines.append("")
            lines.append("per-core factor k (device ms = k * model ms), residuals of k*model:")
            allrel = []
            for c in sorted(byc):
                rel = [(kf[c] * mm - dm) / dm for _, dm, mm in byc[c]]
                rel0 = [(mm - dm) / dm for _, dm, mm in byc[c]]
                allrel += rel
                lines.append("  %-10s n=%2d k=%.3f  rms %.1f%% max %.1f%%   (unscaled model: rms %.1f%% max %.1f%%)" % (
                    c, len(rel), kf[c], 100 * math.sqrt(sum(x * x for x in rel) / len(rel)),
                    100 * max(abs(x) for x in rel), 100 * math.sqrt(sum(x * x for x in rel0) / len(rel0)),
                    100 * max(abs(x) for x in rel0)))
            lines.append("  all        n=%2d rms %.1f%% max %.1f%%" % (
                len(allrel), 100 * math.sqrt(sum(x * x for x in allrel) / len(allrel)),
                100 * max(abs(x) for x in allrel)))
            if len(rows) >= 4:
                co = solve3([((r["insns"], r["dmiss"], r["imiss"]), dm * a.mhz * 1000) for r, dm, _ in rows])
                rel = [((co[0] * r["insns"] + co[1] * r["dmiss"] + co[2] * r["imiss"]) / (a.mhz * 1000) - dm) / dm
                       for r, dm, _ in rows]
                lines.append("global refit (all rows): a=%.3f b=%.2f c=%.2f  rms %.1f%% max %.1f%%" % (
                    co[0], co[1], co[2], 100 * math.sqrt(sum(x * x for x in rel) / len(rel)),
                    100 * max(abs(x) for x in rel)))
                for c in sorted(byc):
                    rr = [x for x, (r, _, _) in zip(rel, rows) if core_of(r["label"]) == c]
                    lines.append("    %-10s rms %.1f%% max %.1f%% mean %+.1f%%" % (
                        c, 100 * math.sqrt(sum(x * x for x in rr) / len(rr)), 100 * max(abs(x) for x in rr),
                        100 * sum(rr) / len(rr)))
    lines.append("")
    lines.append("RESULT %s: %d job(s) differing from %s or failed" % ("PASS" if not bad else "FAIL", bad,
                                                                     devs[0][0] if devs else "-"))
    open(os.path.join(a.out, "report.txt"), "w").write("\n".join(lines) + "\n")
    print("\n".join(lines[-12:]))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
