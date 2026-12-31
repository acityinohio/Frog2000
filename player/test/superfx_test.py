#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""player/test/superfx_test.py [--src DIR] [--mutants]: the crash
latch of the Super FX translator (player/superfx.c) in the qemu player.

The latch belongs to the Super NES core before ours, cores/snes9x2005, and is only in a player that is
linked with it (player/build.sh snes ARCHIVE), so on no card.  Without that archive nothing is tested here
(exit 77; sh cores/snes9x2005/build.sh makes it).

Builds that qemu player with superfxfault.c (it breaks the
translator's code as it is written) and runs generated Super FX ROMs
(cores/snes9x2005/test/gsujitrom.py) and a plain SNES game:
  plain     no fault: the translator is granted its memory and active, no
            latch, one log line at the end
  self, ill, trap, sp, loop   the session ends in the crash handler or the
            watchdog; the latch and a log line are on the card; the next
            start of the game has the translator refused, runs to the end
            with the hashes of a run whose mapping fails (the interpreter),
            and logs that the latch is in force; also in bench mode
  frame     a crash outside the translator in a Super FX game: latch too
  other     a crash in a game without the Super FX: no latch
  states    an empty file counts, another version's does not
  stall     the handler never gets past its wait for the save writer: the
            latch is on the card all the same (it is written first)
  safe      L and R held at power-on: the translator is refused, nothing is
            written, and it is back after the next power-on
  cutoff    at the battery cut-off nothing is written
--mutants: twelve broken superfx.c / player.c copies, each must fail.
"""
import os
import re
import shutil
import subprocess
import sys

FROG2000 = os.environ.get("FROG2000", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import run as R

HERE = R.HERE
PLAYER = os.path.dirname(HERE)
CORE = "snes"
OLD = "snes9x2005"
ARCHIVE = R.OUT + "/cores/" + OLD + ".a"
TC = os.environ.get("TC", FROG2000 + "/build/in/toolchain/mipsel-unknown-linux-uclibc")
W = R.PD + "/test/superfx"
LATCH = "system/frog2000-superfx-off"
LOG = "system/frog2000-log.txt"
V = "v=" + re.search(r"^#define SUPERFX_LATCH_V (\d+)", open(PLAYER + "/superfx.h").read(), re.M).group(1)   # this version's latch
SAFE = ".run-frog2000-safe"   # the host's /run/frog2000-safe (superfx.c SAFE_PATH)
CUT = 170      # the injected ADC reading below the cut-off (run.py t_battery)

# the latch comes first in both handlers
CRASH = ("#ifdef FROG_SUPERFX\n	/* first: what follows waits for a child and touches the screen */\n"
         "	superfx_crash(%s, cutoff_now());\n#endif\n%s")
WAIT = "	(void)frog_ab_wait();\n"

MUTANTS = {
    "nolatch-file": ("superfx.c", "	(void)put_file(SUPERFX_LATCH, O_TRUNC,", "	if (0) (void)put_file(SUPERFX_LATCH, O_TRUNC,"),
    "ignored": ("superfx.c", "	if (latched) {\n		errno", "	if (0) {\n		errno"),
    "always": ("superfx.c", "	if (!granted || cutoff)", "	if (cutoff)"),
    "cutoff-write": ("superfx.c", "	if (!granted || cutoff)", "	(void)cutoff;\n	if (!granted)"),
    "nohang": ("player.c", "	superfx_crash(0, 0, cutoff_now());\n", ""),
    "late-hang": ("player.c", CRASH % ("0, 0", WAIT), WAIT + CRASH % ("0, 0", "")),
    "late-fault": ("player.c", CRASH % ("signal_number, (unsigned long)pc", ""), "	(void)frog_ab_wait();\n" +
                   CRASH % ("signal_number, (unsigned long)pc", "")),
    "nosafe": ("superfx.c", "	if (!latched && access(SAFE_PATH, F_OK) == 0)\n		latched = 2;\n", ""),
    "safe-sticks": ("superfx.c", "		latched = 2;\n", "		latched = 2, (void)close(open(SUPERFX_LATCH, O_CREAT | O_WRONLY, 0644));\n"),
    "noaltstack": ("superfx.c", "SA_SIGINFO | SA_ONSTACK", "SA_SIGINFO"),
    "notrap": ("superfx.c", "SIGSEGV, SIGTRAP, SIGFPE }", "SIGSEGV }"),
    "noversion": ("superfx.c", "	return !strncmp(buf, VERSION, i) &&", "	return i &&"),
}


def area():
    """GSU_JIT_CACHE, the size of the translator's code area: build.sh's, else that of the last patch that sets it."""
    core = os.path.join(PLAYER, "..", "cores", OLD)
    v = re.findall(r"-DGSU_JIT_CACHE=(\d+)", open(core + "/build.sh").read())
    for p in sorted(os.listdir(core + "/patches")) if not v else ():
        v += re.findall(r"^\+#define GSU_JIT_CACHE (\d+)", open(core + "/patches/" + p, errors="replace").read(), re.M)
    return v[-1]


def build(src, dest):
    os.makedirs(dest, exist_ok=True)
    o = dest + "/superfxfault.o"
    subprocess.run([TC + "/bin/mipsel-unknown-linux-uclibc-gcc", "-O2", "-march=mips32", "-mabi=32",
                    "-msoft-float", "-std=c11", "-Wall", "-Wextra", "-Werror", "-c", "-DAREA=" + area(),
                    HERE + "/superfxfault.c", "-o", o], check=True)
    env = dict(os.environ, OUT=R.OUT, PLAYER_OUT=dest, PLAYER_QEMU_ONLY="1", PLAYER_SRC=src,
               EXTRA_LDFLAGS="-Wl,--wrap=cacheflush,--wrap=frog_ab_wait " + o)
    p = subprocess.run(["sh", PLAYER + "/build.sh", CORE, ARCHIVE], env=env, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT)
    if p.returncode:
        sys.exit("superfx_test: build failed\n" + p.stdout.decode()[-2000:])
    return dest + "/qemu/frog2000-" + CORE


def rom(kind):
    p = "%s/%s.sfc" % (W, kind)
    if not os.path.exists(p):
        subprocess.run([sys.executable, "-B", os.path.join(PLAYER, "..", "cores", OLD, "test",
                        "gsujitrom.py"), kind, p], check=True, stdout=subprocess.DEVNULL)
    return p


def sd(path):
    p = R.SD + "/" + path
    return open(p, "rb").read().decode(errors="replace") if os.path.exists(p) else None


def put(path, text):
    p = R.SD + "/" + path
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "w") as f:
        f.write(text)


def play(name, r=None, stop=400, fault=None, keep=False, **env):
    e = {"FROG_HOST_HANG_S": "4" if fault == "loop" else "60"}
    if fault:
        e["SUPERFX_FAULT"] = fault
    e.update(env)
    return R.run_player(CORE, "superfx-" + name, rom=r or rom("alu"), stop=stop, env=e, keep_sd=keep)


def hashes(r):
    return [(f["vh"], f["ah"]) for f in r.frames]


def fresh():
    R.reset_fixture()
    os.makedirs(R.SD + "/system")


def tests(ck):
    fresh()
    p = play("plain", keep=True)
    lg = sd(LOG) or ""
    ck.ok(p.rc == 0 and sd(LATCH) is None, "plain: ends, no latch", (p.rc, p.stderr[-200:]))
    ck.ok(lg.count("superfx translator=granted latch=none core_stats gsujit") == 1 and
          "active=1" in lg and "selftest=ok" in lg, "plain: the translator ran and the log says so",
          [x for x in lg.splitlines() if "superfx" in x])
    want = hashes(p)
    for f, rc, why in (("self", 132, "sig04"), ("ill", 132, "sig04"), ("trap", 133, "sig05"),
                       ("sp", 132, "sig04"), ("loop", 4, "hang")):
        fresh()
        a = play(f, fault=f, keep=True)
        la = sd(LATCH) or ""
        ck.ok(a.rc == rc, "%s: exit %d through the handler" % (f, rc), a.rc)
        ck.ok(la.startswith(V + " why=%s pc=" % why), "%s: the latch is on the card" % f, la)
        ck.ok("superfx latch=set " + V + " why=" + why in (sd(LOG) or ""), "%s: and in the log" % f)
        b = play(f + "-next", fault=f, keep=True, FROG_HOST_HANG_S="60")
        lg = sd(LOG) or ""
        ck.ok(b.rc == 0 and hashes(b) == want and len(want) >= 400,
              "%s: the next start runs, same picture and sound" % f, (b.rc, len(b.frames), len(want)))
        ck.ok("superfx translator=refused latch=in-force (" + V + " why=" + why in lg and "active=0" in lg and
              "selftest=no-memory" in lg, "%s: on the interpreter, by the core's own word" % f,
              [x for x in lg.splitlines() if "superfx" in x])
        ck.ok(sd(LATCH) == la, "%s: the latch stays" % f)
    ck.ok(not R.marks_like(b, "player core allocations failed"),
          "the refused mapping is not reported as a failed allocation")
    # bench mode reads the latch and says so
    args = ["--system=snes", "--rom=" + rom("alu"), "--key=game", "--bench=200,20"]
    b = R.run_player(CORE, "superfx-bench", args=args, keep_sd=True)
    ck.ok(b.rc == 0 and "superfx latch=in-force\n" in b.stdout and "active=0" in b.stdout,
          "bench: the results say the latch is in force", b.stdout[-300:])
    if os.path.exists(R.SD + "/" + LATCH):
        os.unlink(R.SD + "/" + LATCH)
    c = R.run_player(CORE, "superfx-bench2", args=args, keep_sd=True)
    h = [[l for l in x.stdout.splitlines() if l.startswith("hash=v2")] for x in (b, c)]
    ck.ok(c.rc == 0 and "superfx latch=none\n" in c.stdout and "active=1" in c.stdout and h[0] and
          h[0] == h[1], "bench: without the file the translator is back, same hash", h)
    # a crash elsewhere
    fresh()
    a = play("frame", keep=True, FROG_HOST_FAULT_FRAME="30")
    ck.ok(a.rc == 139 and (sd(LATCH) or "").startswith(V + " why=sig11"),
          "frame: any crash of a Super FX game sets it", (a.rc, sd(LATCH)))
    fresh()
    a = play("other", r=R.CORES[CORE]["rom"], keep=True, FROG_HOST_FAULT_FRAME="30")
    ck.ok(a.rc == 139 and sd(LATCH) is None and "superfx" not in (sd(LOG) or ""),
          "other: a crash without the Super FX does not", (a.rc, sd(LATCH)))
    fresh()
    put(LATCH, "")
    a = play("empty", keep=True)
    ck.ok(a.rc == 0 and "translator=refused latch=in-force" in (sd(LOG) or ""), "states: an empty file counts")
    for v in (V[2:] + "1", str(int(V[2:]) - 1)):
        fresh()
        put(LATCH, "v=%s why=sig11 pc=0 code=0\n" % v)
        a = play("version" + v, keep=True)
        ck.ok(a.rc == 0 and "translator=granted latch=none" in (sd(LOG) or ""),
              "states: version %s's does not" % v)
    for f, why in (("ill", "sig04"), ("loop", "hang")):
        fresh()
        a = play("stall-" + f, fault=f, keep=True, SUPERFX_STALL="1")
        ck.ok(a.rc == 99 and (sd(LATCH) or "").startswith(V + " why=" + why),
              "stall: %s: the latch comes before the wait for the save writer" % f, (a.rc, sd(LATCH)))
    fresh()
    put(SAFE, "")
    a = play("safe", keep=True)
    lg = sd(LOG) or ""
    ck.ok(a.rc == 0 and hashes(a) == want and "superfx translator=refused latch=safe core_stats" in lg and
          "selftest=no-memory" in lg and sd(LATCH) is None,
          "safe: L+R at power-on: the interpreter, same picture and sound, no latch",
          (a.rc, sd(LATCH), [x for x in lg.splitlines() if "superfx" in x]))
    b = R.run_player(CORE, "superfx-safe-bench", args=args, keep_sd=True)
    ck.ok(b.rc == 0 and "superfx latch=safe\n" in b.stdout and "active=0" in b.stdout,
          "safe: the results say so", b.stdout[-300:])
    os.unlink(R.SD + "/" + SAFE)
    a = play("safe-next", keep=True)
    ck.ok(a.rc == 0 and "translator=granted latch=none" in (sd(LOG) or ""),
          "safe: after the next power-on the translator is back")
    fresh()
    a = play("cutoff", keep=True, FROG_HOST_FAULT_FRAME="200", **R.batt_env(CUT))
    ck.ok(a.rc == 139 and sd(LATCH) is None, "cutoff: nothing is written", (a.rc, sd(LATCH)))


def one(src, dest):
    R.PLAYER_OVERRIDE = build(src, dest)
    ck = R.Check()
    tests(ck)
    return ck


def main(argv):
    if not os.path.exists(ARCHIVE):
        print("superfx_test: SKIP, no %s (get it with: sh cores/%s/build.sh)" % (ARCHIVE, OLD))
        return 77
    os.makedirs(W, exist_ok=True)
    src = argv[argv.index("--src") + 1] if "--src" in argv else PLAYER
    ck = one(src, W + "/real")
    bad = [i for i in ck.items if not i[0]]
    for ok, what, detail in ck.items:
        print("%s %s%s" % ("ok  " if ok else "FAIL", what, "" if ok else "  [%s]" % (detail,)))
    print("superfx_test: %d checks, %d failed" % (len(ck.items), len(bad)))
    rc = 1 if bad else 0
    if "--mutants" in argv and not bad:
        for name, (f, old, new) in MUTANTS.items():
            d = W + "/mut-" + name
            shutil.rmtree(d, ignore_errors=True)
            shutil.copytree(PLAYER, d + "/src")
            s = open(d + "/src/" + f).read()
            if s.count(old) != 1:
                sys.exit("superfx_test: anchor of %s found %d times" % (name, s.count(old)))
            open(d + "/src/" + f, "w").write(s.replace(old, new))
            m = [i for i in one(d + "/src", d).items if not i[0]]
            print("%s %s: %s" % ("CAUGHT" if m else "MISSED", name, m[0][1] if m else "-"), flush=True)
            rc |= not m
            shutil.rmtree(d, ignore_errors=True)
    R.reset_fixture()
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
