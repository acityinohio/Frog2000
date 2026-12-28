#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""bench/test/qemu_powercut.py: the benchmark's results file across
power cuts, on the Frog2000 image under the QEMU sf2000 board (the real
kernel, vfat driver, launcher, frogbench-run, Frog2000 frogbench and player).

The SF2000 is switched off by its slide switch: no warning, no shutdown.
Each cut is QMP quit with no settle time (what the SD model has accepted
stays; nothing more is written), then the card image is checked offline.

  R. Reference run of pc.fbench (5 jobs: 4 Frog2000 headless jobs and, as
     job 3, a player job with its caption) to the end:
     /bench/results/pc-001.txt must pass check_results.py; screenshots of
     the caption and of the final screen.
  C1..Cn. From a copy of the card after R, the same run again, cut at a
     trigger marker plus a delay of guest time (during the caption, a
     headless job, the player job, right after a job's end, during the
     summary).  Then:
       - pc-001.txt (the earlier run) is byte-identical;
       - pc-002.txt has its header, and every job whose "bench job end"
         marker was seen before the cut is complete: its hash=v2, frame_us
         and realtime_pct lines, and its "# result job=N status=ok" line,
         with the reference run's hash for that job; no NUL bytes up to
         its last "# result" line;
       - fsck.vfat -n finds nothing but the dirty bit / free count.

Uses the QEMU harness library (test/qemu/frogqemu.py, read only).
Writes only under $OUT/bench/qemu-powercut/.
Output: "qemu_powercut: PASS|FAIL checks=<n> failures=<n>" (exit 0/1; 77
when the boot image or a binary is missing).
"""
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
FROG2000 = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(FROG2000, "test", "qemu"))
sys.path.insert(0, HERE)
import frogqemu as fq  # noqa: E402
import check_results  # noqa: E402

OUT = fq.OUT
D = os.path.join(OUT, "bench", "qemu-powercut")
LAUNCHER = os.path.join(OUT, "launcher", "frog2000-launcher")
PLAYER = os.path.join(OUT, "player", "frog2000-gambatte")
RUN = os.path.join(OUT, "bench", "device", "frogbench-run")
FB = os.path.join(OUT, "bench", "device", "frogbench-gambatte-frog2000")
ROMS = os.environ.get("FROG2000_TEST_ROMS", FROG2000 + "/build/roms")
ICOUNT = os.environ.get("FROG2000_ICOUNT", "shift=1,sleep=on,align=off")
W, F = 60, 600
NJOBS = 5
CAPTION_MS = 2000      # frogbench-run's default (CAPTION_MS)

# (name, trigger marker, guest seconds after it)
CUTS = [
    ("c1-after-job1-end", r"frog2000: bench job end n=1 ", 0.0),
    ("c2-in-job2", r"frog2000: bench job start n=2 ", 0.15),
    ("c3-in-job2-late", r"frog2000: bench job start n=2 ", 0.7),
    ("c4-in-caption", r"frog2000: bench caption n=3 ", 0.6),
    ("c5-in-player-job", r"frog2000: bench job start n=3 ", 0.4),
    ("c6-after-job4-end", r"frog2000: bench job end n=4 ", 0.0),
    ("c7-in-job5", r"frog2000: bench job start n=5 ", 0.5),
    ("c8-summary", r"frog2000: bench job end n=5 ", 0.0),
]

# A power cut leaves the volume dirty and FSInfo's free count stale:
# expected (the same rule as test/qemu/s06_durability.py).
BENIGN = re.compile(r"^(fsck\.fat|Checking|Performing|Dirty bit|Free cluster summary|"
                    r" ?Automatically removing dirty bit|Leaving filesystem unchanged|"
                    r"\S+: \d+ files, \d+/\d+ clusters|There are differences between boot sector and its backup\.|"
                    r"This is mostly harmless\. Differences: \(offset:original/backup\)|"
                    r"\s+65:01/00|\s+Not automatically fixing this\.|"
                    r"\s*(Auto-correcting|Update|Correct|wrong)|\s*$)", re.I)
RESULT_RE = re.compile(r"^# result job=(\d+) status=(\S+) mean_ms=\S+ speed_pct=\S+ "
                       r"video_hash=(\S+) audio_hash=(\S+) ")
HASH_RE = re.compile(r"^hash=v2 video_hash=([0-9a-f]{16}) audio_hash=([0-9a-f]{16})$")

checks = 0
fails = []


def ok(cond, msg):
    global checks
    checks += 1
    print(("  ok   " if cond else "  FAIL ") + msg, flush=True)
    if not cond:
        fails.append(msg)
    return cond


def put(root, rel, data=b"", src=None, mode=0o644):
    p = os.path.join(root, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    if src:
        shutil.copyfile(src, p)
    else:
        with open(p, "wb") as f:
            f.write(data if isinstance(data, bytes) else data.encode())
    os.chmod(p, mode)


def sd_tree(root):
    if os.path.isdir(root):
        shutil.rmtree(root)
    for d in ("bios", "save", "system/cores", "system/bios", "system/ui", "bench/results"):
        os.makedirs(os.path.join(root, d))
    put(root, "system/frog2000-debug", "frog2000: markers on\n")
    put(root, "system/cores/frog2000-gambatte", src=PLAYER, mode=0o755)
    put(root, "bench/bin/frogbench-run", src=RUN, mode=0o755)
    put(root, "bench/bin/frogbench-gambatte-frog2000", src=FB, mode=0o755)
    put(root, "rom/gb/tobu.gb", open(os.path.join(ROMS, "gb", "tobu.gb"), "rb").read())
    hl = "frogbench-gambatte-frog2000 rom:gb/tobu.gb --frog2000 --warmup=%d --frames=%d\n" % (W, F)
    put(root, "bench/pc.fbench",
        "# bench/test/qemu_powercut.py\n#!timeout=900\n#!hold=600\n" + hl + hl +
        "player:gambatte rom:gb/tobu.gb --warmup=%d --frames=%d\n" % (W, F) + hl + hl)


def boot_image():
    base = fq.FROG2000_ASD
    tmp = os.path.join(D, "asd-extract")
    shutil.rmtree(tmp, ignore_errors=True)
    subprocess.run(["python3", os.path.join(fq.TOOLS, "asdvariant.py"), "extract", base, tmp],
                   capture_output=True)
    p = os.path.join(tmp, "usr/bin/frog2000-launcher")
    same = os.path.isfile(p) and open(p, "rb").read() == open(LAUNCHER, "rb").read()
    shutil.rmtree(tmp, ignore_errors=True)
    if same:
        return base, "the OS stream's image carries this launcher"
    out = os.path.join(D, "launcher.asd")
    fq.asd_variant(base, out, puts=[("/usr/bin/frog2000-launcher", LAUNCHER)])
    return out, "variant of %s with this tree's launcher" % base


def press(m, name):
    m.press(name, 120)
    time.sleep(0.12)


def start_bench(m):
    """Boot to the launcher, go to Benchmark > pc and press A.  Returns the
    launch marker's line index."""
    m.start()
    m.wait(r"frog2000: init launcher t_ms=", 180)
    s = m.wait(r"frog2000: screen=systems sel=(\S+)", 60)
    if s.group(1) != "bench":
        mk = m.mark()
        press(m, "down")
        m.wait(r"frog2000: screen=systems sel=bench", 10, since=mk)
    mk = m.mark()
    press(m, "a")
    m.wait(r'frog2000: screen=bench sel=0 key="pc"', 10, since=mk)
    time.sleep(0.2)
    mk = m.mark()
    press(m, "a")
    ln = m.wait(r'frog2000: launch bench job="([^"]*)"', 20, since=mk)
    return ln.line.idx


def write_timeline(m, path):
    with open(path, "w") as f:
        for ln in m.lines:
            if not ln.text.startswith("sf2000: storage-progress"):
                f.write("%r\n" % ln)


def fsck_ok(img, d, tag):
    rc, out = fq.fsck(img, d)
    with open(os.path.join(d, "fsck.txt"), "w") as f:
        f.write(out)
    bad = [ln for ln in out.splitlines() if not BENIGN.match(ln)]
    ok(not bad, "%s: fsck.vfat -n finds nothing but the dirty bit / free count (rc=%d)%s"
       % (tag, rc, "" if not bad else "; unexpected: %s" % bad[:4]))


def job_sections(text):
    """job number -> its section's lines ("## job N/M" up to the next "## ")."""
    out, cur = {}, None
    for ln in text.split("\n"):
        m = re.match(r"^## job (\d+)/\d+ ", ln)
        if m:
            cur = int(m.group(1))
            out[cur] = []
            continue
        if ln.startswith("## "):
            cur = None
            continue
        if cur is not None:
            out[cur].append(ln)
    return out


def complete_job(lines):
    """(hash pair, '# result' status) when a section is complete, else None."""
    hs = [HASH_RE.match(x) for x in lines if x.startswith("hash=v2 ")]
    rs = [RESULT_RE.match(x) for x in lines if x.startswith("# result ")]
    if len(hs) != 1 or not hs[0] or len(rs) != 1 or not rs[0]:
        return None
    if not any(x.startswith("frame_us mean=") for x in lines) or \
            not any(re.match(r"^uncapped_fps=[0-9.]+ realtime_pct=", x) for x in lines):
        return None
    if rs[0].group(3, 4) != hs[0].groups():
        return None
    return hs[0].groups(), rs[0].group(2)


def reference(asd, img):
    run = os.path.join(D, "r-reference")
    os.makedirs(run)
    m = fq.Machine(run, img, asd, icount=ICOUNT)
    shots = {}
    try:
        li = start_bench(m)
        c = m.wait(r"frog2000: bench caption n=3 presents=\d+ hold_ms=(\d+)", 600, since=li)
        ok(c.group(1) == str(CAPTION_MS), "R: caption before the player job (job 3), hold %s ms" % c.group(1))
        m.gsleep(0.4)
        shots["caption"] = m.screendump("caption.png")
        js = m.wait(r"frog2000: bench job start n=3 kind=player fb=closed", 60, since=c.line.idx)
        if c.guest is not None and js.guest is not None:
            ok(js.guest - c.guest >= CAPTION_MS / 1000.0 - 0.05,
               "R: the player started %.2f s (kernel clock) after the caption (hold %d ms)"
               % (js.guest - c.guest, CAPTION_MS))
        dn = m.wait(r"frog2000: bench done jobs=(\d+) finished=(\d+)", 1800, since=li)
        ok(dn.group(1) == str(NJOBS) and dn.group(2) == "1", "R: %s" % dn.text)
        fin = m.wait(r'frog2000: bench screen final title="([^"]*)" counts="([^"]*)"', 30, since=dn.line.idx)
        ok(fin is not None and fin.group(1) == "All %d jobs done" % NJOBS and fin.group(2) == "%d ok" % NJOBS,
           "R: final screen %s" % (fin.text if fin else None))
        m.gsleep(0.5)
        shots["final"] = m.screendump("final.png")
    finally:
        write_timeline(m, os.path.join(run, "timeline.txt"))
        m.quit_nosync()
    ref = os.path.join(run, "pc-001.txt")
    names = fq.ls(img, "/bench/results") or []
    if not ok("pc-001.txt" in [n.lower() for n in names], "R: /bench/results/pc-001.txt (%s)" % names):
        return None, shots
    fq.pull(img, "/bench/results/pc-001.txt", ref)
    text = open(ref, errors="replace").read()
    for good, msg in check_results.check(text, jobs=NJOBS):
        ok(good, "R: check_results: " + msg)
    secs = job_sections(text)
    want = {}
    for n in range(1, NJOBS + 1):
        cj = complete_job(secs.get(n, []))
        ok(cj is not None and cj[1] == "ok", "R: job %d complete with '# result job=%d status=ok'" % (n, n))
        if cj:
            want[n] = cj[0]
    ok(len(set(want.values())) == 1, "R: the 5 jobs (headless and player) print one hash (%s)"
       % sorted(set(want.values())))
    tl = [l for l in secs.get(3, []) if l.startswith("# job time_s=")]
    tl2 = [l for l in secs.get(2, []) if l.startswith("# job time_s=")]
    if tl and tl2:
        ok(True, "R: job time_s: headless job 2 %s, player job 3 %s (the %d ms caption is before the timed "
           "window)" % (tl2[0].split("=")[1], tl[0].split("=")[1], CAPTION_MS))
    fsck_ok(img, run, "R")
    return (open(ref, "rb").read(), want), shots


def cut(asd, base_img, ref, name, trigger, delay):
    ref_bytes, want = ref
    run = os.path.join(D, name)
    os.makedirs(run)
    img = os.path.join(run, "sd.img")
    shutil.copyfile(base_img, img)
    m = fq.Machine(run, img, asd, icount=ICOUNT)
    seen_end = set()
    try:
        li = start_bench(m)
        t = m.wait(trigger, 600, since=li)
        waited = m.gsleep(delay) if delay else 0.0
        m.quit_nosync()
        for ln in m.find_all(r"frog2000: bench job end n=(\d+) ", since=li):
            seen_end.add(int(ln.group(1)))
        last = m.lines[-1] if m.lines else None
        print("  info %s: trigger %r at kernel %s; cut %.3f s of guest time later; last line before "
              "the cut: %r; job ends seen: %s" % (name, trigger, t.guest, waited,
                                                  last.text if last else None, sorted(seen_end)), flush=True)
    finally:
        write_timeline(m, os.path.join(run, "timeline.txt"))
        m.close()
    old = os.path.join(run, "pc-001.txt")
    fq.pull(img, "/bench/results/pc-001.txt", old)
    ok(open(old, "rb").read() == ref_bytes, "%s: the earlier results file pc-001.txt is unchanged" % name)
    names = [n.lower() for n in (fq.ls(img, "/bench/results") or [])]
    if "pc-002.txt" not in names:
        ok(not seen_end, "%s: no pc-002.txt, and no job had ended before the cut (%s)" % (name, names))
        fsck_ok(img, run, name)
        return
    new = os.path.join(run, "pc-002.txt")
    fq.pull(img, "/bench/results/pc-002.txt", new)
    raw = open(new, "rb").read()
    text = raw.decode(errors="replace")
    ok(text.startswith("# frogbench-run job=/mnt/sd/bench/pc.fbench "), "%s: pc-002.txt header" % name)
    secs = job_sections(text)
    survived = []
    for n in range(1, NJOBS + 1):
        cj = complete_job(secs.get(n, []))
        if cj:
            survived.append(n)
            ok(cj == (want.get(n), "ok"), "%s: job %d on the card is the reference result (%s)" % (name, n, cj))
        elif n in seen_end:
            ok(False, "%s: job %d ended before the cut ('bench job end' seen) but is not complete on the card"
               % (name, n))
    ok(set(seen_end) <= set(survived), "%s: every job that ended before the cut is on the card "
       "(ended %s, complete %s)" % (name, sorted(seen_end), survived))
    ok(survived == list(range(1, len(survived) + 1)), "%s: the complete jobs are a prefix 1..%d" % (name, len(survived)))
    lastres = max((i for i in range(len(raw)) if raw.startswith(b"# result job=", i)), default=-1)
    ok(b"\0" not in raw[:max(lastres, 0)], "%s: no NUL bytes up to the last '# result' line" % name)
    tail = text[text.rfind("# result job="):] if lastres >= 0 else text
    print("  info %s: pc-002.txt %d bytes, complete jobs %s, summary %s; after the last '# result': %r"
          % (name, len(raw), survived, "yes" if "## summary " in text else "no",
             tail.split("\n", 1)[1][:160] if "\n" in tail else ""), flush=True)
    fsck_ok(img, run, name)


def main():
    for p in (LAUNCHER, PLAYER, RUN, FB, os.path.join(ROMS, "gb", "tobu.gb")):
        if not os.path.isfile(p):
            print("qemu_powercut: SKIP missing %s (build launcher, player gambatte and bench first)" % p)
            sys.exit(77)
    if not os.path.isfile(fq.FROG2000_ASD):
        print("qemu_powercut: SKIP no Frog2000 boot image %s" % fq.FROG2000_ASD)
        sys.exit(77)
    shutil.rmtree(D, ignore_errors=True)
    os.makedirs(D)
    sd = os.path.join(D, "sd")
    sd_tree(sd)
    asd, why = boot_image()
    print("boot image: %s (%s)" % (asd, why), flush=True)
    img = fq.mkimg(os.path.join(D, "sd.img"), [sd], size="64M")
    try:
        ref, shots = reference(asd, img)
    except fq.QemuError as ex:
        ok(False, "harness (reference): %s: %s" % (type(ex).__name__, ex))
        ref, shots = None, {}
    print("  info screenshots: %s" % shots, flush=True)
    if ref:
        only = set(sys.argv[1:])
        for name, trig, delay in CUTS:
            if only and name not in only:
                continue
            try:
                cut(asd, img, ref, name, trig, delay)
            except fq.QemuError as ex:
                ok(False, "harness (%s): %s: %s" % (name, type(ex).__name__, ex))
            # the copy of the card is the big file: keep the pulled results
            for f in ("sd.img",):
                p = os.path.join(D, name, f)
                if os.path.exists(p):
                    os.unlink(p)
    print("qemu_powercut: %s checks=%d failures=%d" % ("PASS" if not fails else "FAIL", checks, len(fails)))
    for f in fails:
        print("  failed: " + f)
    sys.exit(0 if not fails else 1)


if __name__ == "__main__":
    main()
