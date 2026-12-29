#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""bench/test/adversarial.py: edge cases for frogbench-run (verifier).

    adversarial.py [TEST...]      (default: all)

Uses the fixture and helpers of run.py (same environment: OUT, BENCH_RUN,
BENCH_TEST_DIR, ...).  The "leaks" test also builds an x86-64 FROG_HOST
frogbench-run against $OUT/bench/fx/lib/host/libfrog.a and runs it under
valgrind (fd and heap tracking) when valgrind is installed; "stats" lynxs
the Frog2000 frogbench with an extra object that defines frogcore_stats.
"""
import os
import re
import shutil
import subprocess
import sys
import time
import zipfile

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run as R  # noqa: E402

ck = R.Checks()
SD, TMP, WD = R.SD, R.TMP, R.WD


def res_of(r, label):
    if not ck.ok(r.results is not None, "%s: results file" % label, (r.rc, r.new_results, r.stderr[-300:])):
        return None
    return r.results


def t_alias():
    """Real-world folder names: /ROMS root, aliases, case, AppleDouble, folder named like a ROM."""
    R.reset_fixture()
    os.rmdir(SD + "/rom")
    gs = R.rom_bytes("gs", 8192)
    R.wfile(SD + "/ROMS/Gameboy Advance/GOLDEN SEA.GBA", gs)
    R.wfile(SD + "/ROMS/Gameboy Advance/._Golden Sea.gba", b"\0\5\x16\7")
    os.makedirs(SD + "/ROMS/__MACOSX/Gameboy Advance")
    R.wfile(SD + "/ROMS/__MACOSX/Gameboy Advance/._GOLDEN SEA.GBA", b"junk")
    # a folder named like the ROM in the first SNES folder; the file is in the second
    os.makedirs(SD + "/ROMS/SNES/Star Fog.smc")
    R.wfile(SD + "/roms/super_nintendo/star fog.SMC", R.rom_bytes("sf"))
    R.wfile(SD + "/roms/Sega-Genesis/Grapes _N Gravel.gen", R.rom_bytes("gng"))
    R.wfile(SD + "/roms/GAME BOY COLOR/Shandra.gbc", R.rom_bytes("sh"))
    R.standin(SD + "/bench/bin/frogbench-a", "headless")
    for c in ("gpsp_multicore", "snes9x2005", "picodrive", "gambatte"):
        R.standin(SD + "/system/cores/frog2000-" + c, "player")
    job = SD + "/bench/alias.fbench"
    R.wfile(job, "\n".join([
        "#!hold=0",
        'frogbench-a "rom:gameboy advance/golden sea.gba"',
        'player:gpsp_multicore "rom:GBA/Golden Sea.gba" --frames=5 --warmup=1',
        'frogbench-a "rom:SNES/Star Fog.smc"',
        'player:snes9x2005 "rom:Super Nintendo/Star Fog.smc"',
        'player:picodrive "rom:Sega Genesis/Grapes _N Gravel.gen"',
        'player:gambatte "rom:Gameboy Color/shandra.GBC"',
        'frogbench-a "rom:Game_Boy-Color/Shandra.gbc"',
    ]) + "\n")
    r = R.run_bench("adv-alias", job, env={"STANDIN_PLAYER_WAIT": "0"})
    res = res_of(r, "alias")
    if not res:
        return
    st = [x["status"] for x in res["summary"]]
    ck.eq(st, ["ok"] * 7, "alias: every job resolved (/ROMS, aliases, case, second folder)")
    recs = [R.job_record(r, j) for j in res["jobs"]]
    g = SD + "/ROMS/Gameboy Advance/GOLDEN SEA.GBA"
    ck.ok(recs[0] and recs[0]["rom"] == g, "alias: headless gets the real file, not ._ AppleDouble",
          recs[0] and recs[0]["rom"])
    ck.ok(recs[1] and recs[1]["args"] == ["--system=gba", "--rom=" + g, "--key=GOLDEN SEA",
                                           "--name=GOLDEN SEA", "--bench=5,1"],
          "alias: player argv for GBA alias", recs[1] and recs[1]["args"])
    sf = SD + "/roms/super_nintendo/star fog.SMC"
    ck.ok(recs[2] and recs[2]["rom"] == sf, "alias: a folder named like the ROM is skipped; "
          "second SNES folder used", recs[2] and recs[2]["rom"])
    ck.ok(recs[3] and recs[3]["args"][:2] == ["--system=snes", "--rom=" + sf], "alias: player snes",
          recs[3] and recs[3]["args"])
    ck.ok(recs[4] and recs[4]["args"][0] == "--system=genesis", "alias: Sega-Genesis folder",
          recs[4] and recs[4]["args"])
    ck.ok(recs[5] and recs[5]["args"][0] == "--system=gbc", "alias: GAME BOY COLOR folder",
          recs[5] and recs[5]["args"])
    R.check_summary(ck, r, "alias")


def t_zip():
    """Several ROMs in one zip, truncated/garbage/empty zips, path traversal and odd entry names."""
    R.reset_fixture()
    a, b = R.rom_bytes("A", 5000), R.rom_bytes("B", 6000)
    R.mkzip(SD + "/rom/gbc/multi.zip", [("notes.txt", b"x"), ("Second/Game1.GBC", a), ("Game2.gbc", b)])
    full = SD + "/rom/gbc/trunc.zip"
    R.mkzip(full, [("T.gbc", R.rom_bytes("T", 30000))])
    data = open(full, "rb").read()
    open(full, "wb").write(data[: len(data) // 2])
    R.wfile(SD + "/rom/gbc/garbage.zip", os.urandom(3000))
    R.wfile(SD + "/rom/gbc/zero.zip", b"")
    R.mkzip(SD + "/rom/gba/maconly.zip", [("__MACOSX/._Game.gba", b"mac"), ("._Game.gba", b"dbl")])
    ev = R.rom_bytes("evil", 4000)
    R.mkzip(SD + "/rom/gb/evil.zip", [("../../../../evil.gb", ev)])
    R.mkzip(SD + "/rom/gb/dot.zip", [(".hidden.gb", ev)])
    longn = "L" * 300 + ".gb"
    R.mkzip(SD + "/rom/gb/longname.zip", [(longn, ev)])
    R.standin(SD + "/bench/bin/frogbench-a", "headless")
    lines = ["#!hold=0"] + ['frogbench-a "rom:%s"' % p for p in (
        "gbc/multi.zip", "gbc/trunc.zip", "gbc/garbage.zip", "gbc/zero.zip", "gba/maconly.zip",
        "gb/evil.zip", "gb/dot.zip", "gb/longname.zip")]
    job = SD + "/bench/zipx.fbench"
    R.wfile(job, "\n".join(lines) + "\n")
    r = R.run_bench("adv-zip", job)
    res = res_of(r, "zip")
    if not res:
        return
    j = res["jobs"]
    rec = R.job_record(r, j[0])
    ck.ok(rec and rec["rom"] == R.RUN_ZIP + "/Game1.GBC" and rec["rom_size"] == 5000,
          "zip: several ROMs: the first matching entry", rec and (rec["rom"], rec["rom_size"]))
    for k, what in ((1, "truncated"), (2, "garbage"), (3, "zero-byte"), (4, "only __MACOSX/._")):
        ck.ok(j[k]["skip"] and j[k]["skip"][0].startswith("SKIP zip error="),
              "zip: %s zip -> SKIP zip error" % what, j[k]["skip"] or j[k]["body"][:4])
    rec = R.job_record(r, j[5])
    ck.ok(rec and rec["rom"] == R.RUN_ZIP + "/evil.gb", "zip: '../' entry extracted inside /bench/tmp of the card",
          rec and rec["rom"])
    out = [os.path.join(d, "evil.gb") for d, _, files in os.walk(R.FX) if "evil.gb" in files]
    ck.ok(not out, "zip: nothing written outside /bench/tmp", out)
    rec = R.job_record(r, j[6])
    ck.ok(rec and rec["rom"] == R.RUN_ZIP + "/rom.gb", "zip: dot-name entry -> rom.gb", rec and rec["rom"])
    rec = R.job_record(r, j[7])
    ck.ok(rec and rec["rom_exists"] and rec["rom_size"] == 4000, "zip: 300-char entry name (no file system takes it) still runs, as rom.gb",
          rec and rec["rom"])
    R.check_summary(ck, r, "zip")
    for d, name in ((R.RUN_ZIP, "/bench/tmp"), (R.RUN_TMP, "/tmp/frogbench")):
        ck.eq(os.listdir(d) if os.path.isdir(d) else [], [], "zip: %s empty at end" % name)


def t_names():
    """UTF-8, quotes, brackets, 200-char names, a 1000-entry folder, long job name."""
    R.reset_fixture()
    names = ["Pokétan – Edição Azul (Brasil).gb", "Tony Duck's Pro Skater 2 [!] (USA, Europe).gb",
             "N" * 200 + ".gb", "Legend of Zebra, The (A) [b1].gb"]
    for n in names:
        R.wfile(SD + "/rom/gb/" + n, R.rom_bytes(n))
    for i in range(1000):
        R.wfile(SD + "/rom/nes/filler %04d.nes" % i, b"x")
    R.wfile(SD + "/rom/nes/zz target.nes", R.rom_bytes("t"))
    R.standin(SD + "/bench/bin/frogbench-a", "headless")
    R.standin(SD + "/system/cores/frog2000-gambatte", "player")
    lines = ["#!hold=0"]
    for n in names:
        lines += ['frogbench-a "rom:gb/%s"' % n, 'player:gambatte "rom:gb/%s" --frames=3 --warmup=1' % n]
    lines.append('frogbench-a "rom:NES/ZZ TARGET.NES"')
    jn = "My Benchmark Ünïcode " + "j" * 90
    job = SD + "/bench/%s.fbench" % jn
    R.wfile(job, "\n".join(lines) + "\n")
    r = R.run_bench("adv-names", job, env={"STANDIN_PLAYER_WAIT": "0"})
    res = res_of(r, "names")
    if not res:
        return
    ck.eq(r.new_results, [jn + "-001.txt"], "names: results file named after a long UTF-8 job name")
    ck.eq([x["status"] for x in res["summary"]], ["ok"] * 9, "names: all jobs ran")
    for i, n in enumerate(names):
        rec = R.job_record(r, res["jobs"][2 * i])
        ck.ok(rec and rec["rom"] == SD + "/rom/gb/" + n, "names: headless ROM %r" % n[:30],
              rec and rec["rom"])
        rec = R.job_record(r, res["jobs"][2 * i + 1])
        key = n[:-3]
        ck.ok(rec and rec["args"][2] == "--key=" + key and rec["args"][1] == "--rom=%s/rom/gb/%s" % (SD, n),
              "names: player --key/--rom exact for %r" % n[:30], rec and rec["args"][1:3])
        if rec:
            ck.info("names: --name for %r = %r" % (n[:30], rec["args"][3]))
    rec = R.job_record(r, res["jobs"][8])
    ck.ok(rec and rec["rom"] == SD + "/rom/nes/zz target.nes", "names: case-insensitive match in a "
          "1000-entry folder")
    R.check_summary(ck, r, "names")


def t_jobfile():
    """Job file at exactly 64 KiB, above 64 KiB, NUL bytes, odd directives."""
    R.reset_fixture()
    R.wfile(SD + "/rom/nes/a.nes", R.rom_bytes("a"))
    R.standin(SD + "/bench/bin/frogbench-a", "headless")
    head = "#!hold=0\nfrogbench-a rom:nes/a.nes --frames=1\n"
    pad = 65536 - len(head)
    body = head + ("#" + "c" * 98 + "\n") * (pad // 100)
    body += "#" * (65536 - len(body) - 1) + "\n"
    assert len(body) == 65536
    job = SD + "/bench/exact.fbench"
    R.wfile(job, body)
    r = R.run_bench("adv-exact64k", job)
    res = res_of(r, "jobfile")
    if res:
        ck.ok("longer than" not in res["text"], "jobfile: a file of exactly 64 KiB is not reported as "
              "cut", [l for l in res["text"].splitlines() if "longer" in l])
        ck.eq([x["status"] for x in res["summary"]], ["ok"], "jobfile: 64 KiB file runs its job")
    # above 64 KiB: whole lines only; the job after the cut is not run
    body2 = head + ("#" + "c" * 98 + "\n") * 700 + "frogbench-a rom:nes/a.nes --frames=2\n"
    job2 = SD + "/bench/big.fbench"
    R.wfile(job2, body2)
    r = R.run_bench("adv-big", job2)
    res = res_of(r, "jobfile big")
    if res:
        ck.ok("longer than 65536 bytes" in res["text"], "jobfile: >64 KiB file: warning logged")
        ck.eq(len(res["summary"]), 1, "jobfile: >64 KiB file: only jobs in the first 64 KiB run")
    # NUL byte and odd directives
    job3 = SD + "/bench/odd.fbench"
    R.wfile(job3, b"#!hold=0\n#!timeout=abc\n#!timeout=-5\n   \t  \nfrogbench-a rom:nes/a.nes\n"
            b"frogbench-a rom:nes/a.nes --x\x00 hidden\nfrogbench-a rom:nes/a.nes --frames=3")
    r = R.run_bench("adv-odd", job3)
    res = res_of(r, "jobfile odd")
    if res:
        ck.ok("# timeout=600 s" in res["text"], "jobfile: bad #!timeout values keep the default")
        ck.info("jobfile: jobs after a NUL byte: %d of 3 ran (%s)" % (
            len(res["summary"]), res["header"]))


def t_results():
    """Results numbering past 999, results path not a directory, usage errors."""
    R.reset_fixture()
    R.wfile(SD + "/rom/nes/a.nes", R.rom_bytes("a"))
    R.standin(SD + "/bench/bin/frogbench-a", "headless")
    job = SD + "/bench/n.fbench"
    R.wfile(job, "#!hold=0\nfrogbench-a rom:nes/a.nes\n")
    R.wfile(SD + "/bench/results/n-999.txt", "old")
    r = R.run_bench("adv-999", job)
    ck.eq(r.new_results, ["n-1000.txt"], "results: after n-999.txt comes n-1000.txt")
    r = R.run_bench("adv-1000", job)
    ck.eq(r.new_results, ["n-1001.txt"], "results: after n-1000.txt comes n-1001.txt")
    shutil.rmtree(SD + "/bench/results")
    R.wfile(SD + "/bench/results", "a file, not a folder")
    r = R.run_bench("adv-resfile", job)
    ck.eq(r.rc, 1, "results: results path is a file -> exit 1 (no crash)")
    os.unlink(SD + "/bench/results")
    r = R.run_bench("adv-nojob", SD + "/bench/none.fbench")
    ck.eq(r.rc, 1, "results: missing job file -> exit 1")
    p = subprocess.run([R.QEMU, "-cpu", "24Kc", R.RUN], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                       env={"FROG_HOST_DEBUG": "1"})
    ck.eq(p.returncode, 2, "results: no argument -> exit 2")


def t_buttons():
    """Buttons held across screen changes: B held from the start or across a
    player job does not stop the run; A held into the end screen does not leave it."""
    R.reset_fixture()
    for n in "ab":
        R.wfile(SD + "/rom/nes/%s.nes" % n, R.rom_bytes(n))
    R.standin(SD + "/bench/bin/frogbench-a", "headless")
    R.standin(SD + "/system/cores/frog2000-quicknes", "player")
    job = SD + "/bench/btn.fbench"
    R.wfile(job, "#!hold=0\nfrogbench-a rom:nes/a.nes\nplayer:quicknes rom:nes/a.nes\nfrogbench-a rom:nes/b.nes\n")
    ctl = R.wd_ctl("advbtn", {"a.nes": "sleep:1.5"})
    r = R.run_bench("adv-bheld", job, env={"STANDIN_CTL": ctl, "STANDIN_PLAYER_WAIT": "0",
                                           "FROG_HOST_PAD_SCRIPT": R.wd_pad("advb", "0 B\n")})
    res = res_of(r, "buttons")
    if res:
        ck.eq([x["status"] for x in res["summary"]], ["ok", "ok", "ok"],
              "buttons: B held from before the start never stops the run")
    # B pressed only while the player job runs (the player owns input), released before it ends
    ctl2 = R.wd_ctl("advbtn2", {"player": "sleep:3"})
    r = R.run_bench("adv-bplayer", job, env={"STANDIN_CTL": ctl2, "STANDIN_PLAYER_WAIT": "0",
                                             "FROG_HOST_PAD_SCRIPT": R.wd_pad("advb2", "@2600 B\n@3400 0\n")})
    res = res_of(r, "buttons player")
    if res:
        ck.info("buttons: B pressed and released during the player job: statuses %s (stop marks: %s)" % (
            [x["status"] for x in res["summary"]], [m for m in r.marks if "stop" in m]))
    # A held into the end screen: the hold must not end at once
    R.wfile(job, "#!hold=3\nfrogbench-a rom:nes/b.nes\n")
    r = R.run_bench("adv-aheld", job, env={"FROG_HOST_PAD_SCRIPT": R.wd_pad("adva", "0 A\n")})
    ck.ok(r.rc == 0 and r.secs >= 3, "buttons: A held since the start does not skip the end screen",
          "%.1f s" % r.secs)


def t_cutoff_edge():
    """CUTOFF threshold: filtered raw 172 is CUTOFF, 173 is not."""
    for raw, cut in ((172, True), (173, False)):
        R.reset_fixture()
        R.wfile(SD + "/rom/nes/a.nes", R.rom_bytes("a"))
        R.standin(SD + "/bench/bin/frogbench-a", "headless")
        job = SD + "/bench/c.fbench"
        R.wfile(job, "#!hold=0\nfrogbench-a rom:nes/a.nes\n")
        r = R.run_bench("adv-cut-%d" % raw, job, env={"FROG_HOST_BATT_RAW": str(raw),
                                                       "FROG_HOST_PAD_SCRIPT": R.wd_pad("cut%d" % raw, "@300 A\n@500 0\n")})
        ck.eq((r.rc, bool(r.new_results) is (not cut)), (0, True),
              "cutoff: raw %d -> %s" % (raw, "no results file" if cut else "runs"))


def t_player_fail():
    """Player that fails: exit 4 (hang), 127 (exec failure: not a valid program), killed."""
    R.reset_fixture()
    for n in "abc":
        R.wfile(SD + "/rom/snes/%s.sfc" % n, R.rom_bytes(n))
    R.standin(SD + "/system/cores/frog2000-snes9x2005", "player")
    job = SD + "/bench/pf.fbench"
    R.wfile(job, "#!hold=0\n#!timeout=3\nplayer:snes9x2005 rom:snes/a.sfc\nplayer:snes9x2005 rom:snes/b.sfc\n"
            "player:snes9x2005 rom:snes/c.sfc\n")
    ctl = R.wd_ctl("pf", {"a.sfc": "exit:4", "b.sfc": "signal:9", "c.sfc": "sleep:30"})
    r = R.run_bench("adv-pf", job, env={"STANDIN_CTL": ctl, "STANDIN_PLAYER_WAIT": "0"})
    res = res_of(r, "player fail")
    if res:
        ck.eq([x["status"] for x in res["summary"]], ["exit=4", "signal=9", "timeout"],
              "player fail: hang exit, signal, timeout")
        ck.ok(len([m for m in r.marks if "player done" in m]) == 3 and len(r.frames) >= 4,
              "player fail: screen reopened after every failed player job")
    R.wfile(SD + "/system/cores/frog2000-snes9x2005", b"\x7fELFgarbage", 0o755)
    R.wfile(job, "#!hold=0\nplayer:snes9x2005 rom:snes/a.sfc\n")
    r = R.run_bench("adv-pexec", job)
    res = res_of(r, "player execfail")
    if res:
        ck.eq([x["status"] for x in res["summary"]], ["exit=127"], "player fail: execve failure -> exit=127")


def t_leaks():
    """50 player + 50 headless jobs: frogbench-run's own descriptors (qemu: the
    parent's fd count seen by every job) and, with valgrind, heap and fds at exit."""
    R.reset_fixture()
    R.wfile(SD + "/rom/gb/a.gb", R.rom_bytes("a"))
    R.mkzip(SD + "/rom/gb/z.zip", [("z.gb", R.rom_bytes("z", 70000))])
    logf = os.path.join(WD, "adv-leak-ppid.txt")
    if os.path.exists(logf):
        os.unlink(logf)
    for path, kind in ((SD + "/bench/bin/frogbench-a", "headless"), (SD + "/system/cores/frog2000-gambatte", "player")):
        R.wfile(path, "#!/bin/sh\necho \"%s $(ls /proc/$PPID/fd | wc -l)\" >> %s\n"
                "exec python3 -I %s %s \"$0\" \"$@\"\n" % (kind, logf, R.STANDIN, kind), 0o755)
    lines = ["#!hold=0"]
    for i in range(50):
        lines += ["player:gambatte rom:gb/a.gb --frames=1 --warmup=1", "frogbench-a rom:gb/z.zip"]
    job = SD + "/bench/leak.fbench"
    R.wfile(job, "\n".join(lines) + "\n")
    r = R.run_bench("adv-leak", job, env={"STANDIN_PLAYER_WAIT": "0"}, timeout=1800)
    res = res_of(r, "leaks")
    if res:
        ck.eq(sum(1 for x in res["summary"] if x["status"] == "ok"), 100, "leaks: 100 jobs ok")
    counts = [l.split() for l in open(logf).read().splitlines()] if os.path.exists(logf) else []
    ck.ok(len(counts) == 100 and len({c[1] for c in counts if c[0] == "player"}) == 1 and
          len({c[1] for c in counts if c[0] == "headless"}) == 1,
          "leaks: frogbench-run's open fd count is the same at every job (qemu)",
          sorted({tuple(c) for c in counts})[:6])
    # x86-64 host build under valgrind
    if not shutil.which("valgrind"):
        ck.info("leaks: no valgrind")
        return
    hostlib = R.FX + "/lib/host"
    exe = WD + "/adv-host-frogbench-run"
    fl = open(hostlib + "/frog.cflags").read().split()
    p = subprocess.run(["gcc", "-O1", "-g", "-std=c11", "-Wall", "-Wextra"] + fl +
                       [R.BENCH + "/frogbench-run.c", hostlib + "/libfrog.a", "-lm", "-o", exe],
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    ck.ok(p.returncode == 0 and not p.stdout.strip(), "leaks: x86-64 host build, no warnings",
          p.stdout.decode()[-500:])
    if p.returncode:
        return
    if os.path.exists(logf):
        os.unlink(logf)
    vlog = WD + "/adv-valgrind.txt"
    env = dict(os.environ, FROG_HOST_DEBUG="1", STANDIN_PLAYER_WAIT="0", STANDIN_LOG=WD + "/adv-vg.jsonl",
               FROG_HOST_FB_DIR=WD + "/adv-vgfb", FROG_HOST_MARK_FILE=WD + "/adv-vg-marks")
    shutil.rmtree(WD + "/adv-vgfb", ignore_errors=True)
    os.makedirs(WD + "/adv-vgfb")
    p = subprocess.run(["valgrind", "--leak-check=full", "--show-leak-kinds=definite,indirect",
                        "--track-fds=yes", "--trace-children=no", "--error-exitcode=99",
                        "--log-file=" + vlog, exe, job], env=env, stdout=subprocess.PIPE,
                       stderr=subprocess.PIPE, timeout=1800)
    v = open(vlog).read()
    m = re.search(r"definitely lost: ([\d,]+) bytes", v)
    ck.ok(p.returncode == 0 and (m is None or m.group(1) == "0"), "leaks: valgrind: no errors, nothing "
          "definitely lost after 100 jobs", (p.returncode, m and m.group(1)))
    fdm = re.search(r"FILE DESCRIPTORS: (\d+) open", v)
    ck.info("leaks: valgrind fds at exit: %s; in-use at exit: %s" % (
        fdm and fdm.group(1), re.findall(r"in use at exit: [^\n]*", v)))
    # beyond 0-2: valgrind's log (inherited) and the debug-marker file that
    # frog_mark keeps open by design
    extra = [l for l in re.findall(r"Open file descriptor (\d+): (\S*)", v)
             if int(l[0]) > 2 and l[1] not in (vlog, env["FROG_HOST_MARK_FILE"])]
    ck.ok(fdm and not extra, "leaks: no descriptor open at exit beyond stdio, the marker file "
          "and valgrind's log", extra)


def t_stats():
    """frogcore_stats defined -> 'core_stats ...' line; absent -> no line."""
    X = FROG2000 + "/build/in/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-"
    d = WD + "/adv-stats"
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    with open(d + "/stats.c", "w") as f:
        f.write('const char *frogcore_stats(void) { return "flushes=7 blocks=42"; }\n')
    flags = ("-O2 -EL -march=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC").split()
    # bench/test/mutations.sh: a mutated copy
    src = os.environ.get("BENCH_FB_SRC", "")
    src = src if os.path.isfile(src) else R.BENCH + "/frogbench.c"
    lrinc = R.SCR + "/in/deps/libretro-common/include"
    subprocess.check_call([X + "gcc"] + flags + ["-c", d + "/stats.c", "-o", d + "/stats.o"])
    subprocess.check_call([X + "gcc"] + flags + ["-std=c11", "-I" + lrinc, "-I" + R.FROG2000 + "/lib/include",
                           '-DFROGBENCH_CORE_ID="quicknes"', "-c", src, "-o", d + "/fb.o"])
    # frog_oom_install(), as bench/link-frogbench.sh links it
    subprocess.check_call([X + "g++"] + flags + ["-std=c++17", "-c", R.FROG2000 + "/player/oom.cpp", "-o", d + "/oom.o"])
    rom = os.path.join(R.ROMS, "nes", "thwaite.nes")
    for tag, objs in (("with", [d + "/stats.o"]), ("without", [])):
        exe = d + "/fb-" + tag
        p = subprocess.run([X + "g++", "-static", "-no-pie", "-o", exe, d + "/fb.o", d + "/oom.o"] + objs +
                           [R.OUT + "/cores/quicknes.a", R.OUT + "/cores/lrc.a", R.OUT + "/lib/libfrog.a", "-lm"],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if not ck.ok(p.returncode == 0, "stats: link %s" % tag, p.stdout.decode()[-300:]):
            continue
        q = subprocess.run([R.QEMU, "-cpu", "24Kc", exe, rom, "--warmup=1", "--frames=5"],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        out = q.stdout.decode()
        has = [l for l in out.splitlines() if l.startswith("core_stats")]
        if tag == "with":
            ck.eq(has, ["core_stats flushes=7 blocks=42"], "stats: core_stats line printed")
        else:
            ck.eq(has, [], "stats: no core_stats line without frogcore_stats")


TESTS = [("alias", t_alias), ("zip", t_zip), ("names", t_names), ("jobfile", t_jobfile),
         ("results", t_results), ("buttons", t_buttons), ("cutoff", t_cutoff_edge),
         ("playerfail", t_player_fail), ("stats", t_stats), ("leaks", t_leaks)]


def main():
    want = sys.argv[1:]
    os.makedirs(WD, exist_ok=True)
    for name, fn in TESTS:
        if want and name not in want:
            continue
        print("== %s" % name)
        t0 = time.time()
        try:
            fn()
        except Exception as e:
            import traceback
            traceback.print_exc()
            ck.ok(False, "%s: raised %r" % (name, e))
        print("   (%.1f s)" % (time.time() - t0))
    print("adversarial: %d checks, %d failed" % (ck.n, len(ck.fails)))
    for f in ck.fails:
        print("FAILED: " + f)
    return 1 if ck.fails else 0


if __name__ == "__main__":
    sys.exit(main())
