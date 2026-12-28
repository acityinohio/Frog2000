#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""fp_sysbench.py: run the jobs of a list with a shipped card's own binaries on the
SF2000 board model and compare the hashes with a device results file.

test/fingerprint.py runs every job of a list under qemu-user with
the qemu twins of the card's binaries (fast; the device's static-PIE
binaries do not start under qemu-user).  This script closes the gap for a
selection of jobs: the card's own bios/BISRV.ASD, bench/bin/*,
system/cores/* and the rest of its tree boot on the board model (QEMU
system, the real kernel, frogbench-run, NOMMU loader, GE), the jobs run
from the launcher's Benchmark entry exactly as on the device, and the
results file is pulled and compared, job by job, with --device.

    fp_sysbench.py --card DIR --roms DIR --rom-map MAP --fbench F --lines N,N,...
                   --device RESULTS [--name NAME] [--keep]

--card: the unpacked card zip (bios/BISRV.ASD, bench/, system/).  --roms and
--rom-map as for fingerprint.py; a job whose rom: ends in .zip gets a zip
made here with Info-ZIP's default settings (zip -q -X), the member named
after the ROM file, as the device card had.  --lines: line numbers of
--fbench to run (the "(line N)" of the device results).  The disk image
and the ROM overlay are deleted at the end unless --keep (they hold the
ROMs).  Run under the shared QEMU lock: flock test/qemu.
Artefacts: $OUT/test/<name>/{fp.fbench,results.txt,compare.txt}
"""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))

R_RES = re.compile(r"^# result job=(\d+) status=(\S+) mean_ms=(\S+) speed_pct=(\S+) "
                   r"video_hash=(\S+) audio_hash=(\S+) binary=(\S+) rom=(.*)$")
# rom:<folder> -> card folder (frogbench-run accepts any alias; use the card's)
FOLDER = {"snes": "snes", "gameboy advance": "gba", "sega genesis": "genesis", "nes": "nes",
          "gameboy": "gb", "gameboy color": "gbc",
          # the short aliases of bench/homebrew.fbench
          "gb": "gb", "gbc": "gbc", "gba": "gba", "genesis": "genesis", "sms": "sms", "gg": "gg", "pce": "pce"}


def results(path):
    out = {}
    for line in open(path, errors="replace"):
        m = R_RES.match(line.rstrip("\n"))
        if m:
            j, st, ms, sp, vh, ah, b, rom = m.groups()
            out[(b, rom.strip())] = dict(status=st, ms=ms, video=vh, audio=ah)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--card", required=True)
    ap.add_argument("--roms", required=True)
    ap.add_argument("--rom-map", required=True)
    ap.add_argument("--fbench", required=True)
    ap.add_argument("--lines", required=True)
    ap.add_argument("--device", required=True)
    ap.add_argument("--name", default="fp-sysbench")
    ap.add_argument("--keep", action="store_true")
    ap.add_argument("--timeout", type=float, default=7200)
    ap.add_argument("--frames", type=int, help="replace every job's --frames=N (e.g. 0 for the "
                    "warm-up-only twin of a --plugin run)")
    ap.add_argument("--plugin", help="TCG plugin spec (path,args) for the whole boot; its report "
                    "lands in qemu.log at exit (-d plugin), copied to plugin.txt")
    a = ap.parse_args()
    card = os.path.abspath(a.card)
    os.environ["FROG2000_SD_BASE"] = card
    os.environ["FROG2000_ASD"] = os.path.join(card, "bios", "BISRV.ASD")
    import common as C  # noqa: E402  (reads FROGOS_* at import)
    import frogqemu as fq  # noqa: E402

    want = [int(x) for x in a.lines.split(",")]
    src = open(a.fbench).read().splitlines()
    jobs = [src[n - 1] + "\n" for n in want]
    if a.frames is not None:
        jobs = [re.sub(r"--frames=\d+", "--frames=%d" % a.frames, j) for j in jobs]
    mp = {}
    for line in open(a.rom_map):
        if line.strip() and not line.startswith("#"):
            k, f, want_sha = line.rstrip("\n").split("\t")
            mp[k] = os.path.join(a.roms, f)
            if os.path.exists(mp[k]):
                h = hashlib.sha256(open(mp[k], "rb").read()).hexdigest()
                if want_sha and h != want_sha:
                    sys.exit("fp_sysbench: %s is not the ROM of the map (sha256 %s, map %s)"
                             % (mp[k], h[:16], want_sha[:16]))
    dev = results(a.device)

    def body(sc):
        ro = C.overlay("fp-roms")
        try:
            keys = sorted({re.search(r'"rom:([^"]+)"', j).group(1) for j in jobs})
            for k in keys:
                folder, name = k.split("/", 1)
                dst = os.path.join(ro, "rom", FOLDER[folder.lower()], name)
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                if name.endswith(".zip"):
                    # Info-ZIP defaults (deflate -6), no extra attributes; member = ROM file name
                    subprocess.run(["zip", "-q", "-X", "-j", dst, mp[k]], check=True)
                else:
                    shutil.copyfile(mp[k], dst)
            b = C.overlay("fp-bench")
            os.makedirs(os.path.join(b, "bench/results"), exist_ok=True)
            C.put(b, "bench/fp.fbench", data="# fingerprint selection\n#!timeout=900\n" + "".join(jobs))
            with open(os.path.join(sc.dir, "fp.fbench"), "w") as f:
                f.write("".join(jobs))
            img = C.image(a.name, [C.sd_tree(full=True), C.debug_overlay(), ro, b], size="1G")
            extra = ["-plugin", a.plugin, "-d", "guest_errors,unimp,plugin"] if a.plugin else None
            m = sc.machine(img, C.ASD, extra=extra)
            C.boot_to_launcher(sc, m)
            C.wait_or_fail(m, C.M_SYSTEMS, 120)
            C.goto_system(sc, m, r"bench\w*")
            mark = m.mark()
            m.press("a")
            C.wait_or_fail(m, r"frog2000: screen=bench", C.STEP_TIMEOUT, since=mark)
            # the bench list (job files by name): move to fp.fbench
            sel = None
            for _ in range(10):
                lm = C.last(m, r'frog2000: screen=bench sel=\d+ key="([^"]*)"')
                if lm and lm.group(1).lower().startswith("fp"):
                    sel = lm.group(1)
                    break
                mk = m.mark()
                m.press("down")
                C.wait_or_fail(m, r"frog2000: screen=bench", C.STEP_TIMEOUT, since=mk)
            sc.check(sel, "fp.fbench selected in the bench list")
            mark = m.mark()
            m.press("a")
            C.wait_or_fail(m, r"frog2000: launch bench", C.STEP_TIMEOUT, since=mark)
            t0 = time.monotonic()
            C.wait_or_fail(m, r"frog2000: screen=", a.timeout, since=mark + 1)
            sc.log("bench took %.0f s host time" % (time.monotonic() - t0))
            m.gsleep(1.0)
            m.close()
            if a.plugin:
                shutil.copyfile(os.path.join(sc.dir, "qemu.log"), os.path.join(sc.dir, "plugin.txt"))
            names = fq.ls(img, "/bench/results") or []
            got = sorted(n for n in names if n.lower().startswith("fp-"))
            sc.check(got, "results file written (%s)" % names)
            res = os.path.join(sc.dir, "results.txt")
            fq.pull(img, "/bench/results/" + got[-1], res)
        finally:
            if not a.keep:
                for p in [ro, C.scratch("img", a.name + ".img")]:
                    if os.path.isdir(p):
                        shutil.rmtree(p, ignore_errors=True)
                    elif os.path.exists(p):
                        os.unlink(p)
        q = results(res)
        lines, bad = [], 0
        for (lab, rom), r in sorted(q.items()):
            d = dev.get((lab, rom))
            eq = "n/a" if not d else "%s/%s" % ("=" if d["video"] == r["video"] else "DIFF",
                                               "=" if d["audio"] == r["audio"] else "DIFF")
            if (r["status"] != "ok" and a.frames != 0) or (eq != "=/=" and a.frames is None):
                bad += 1
            lines.append("%-26s %-50s %s %s %s  device %s ms, board-model guest %s ms" % (
                lab, rom[:50], r["status"], r["video"], r["audio"], d["ms"] if d else "-", r["ms"]))
            lines[-1] = eq.ljust(10) + lines[-1]
        with open(os.path.join(sc.dir, "compare.txt"), "w") as f:
            f.write("\n".join(lines) + "\n")
        sc.log("\n" + "\n".join(lines))
        sc.check(len(q) == len(jobs), "%d of %d jobs reported" % (len(q), len(jobs)))
        sc.check(bad == 0, "every job ok" + ("" if a.frames is not None else
                                             " with the device's video/audio hashes"))
        return "%d jobs, all equal to the device" % len(q)

    C.Scenario(a.name, "card binaries on the board model vs device hashes").run(body)


if __name__ == "__main__":
    main()
