#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""bench/test/standin.py: stand-in benchmark programs for the
frogbench-run qemu-user tests (bench/test/run.py).

frogbench-run (MIPS, under qemu-mipsel) runs every job with vfork +
execve; qemu-user hands the execve to the host, so the fixture's
/bench/bin/frogbench-* and /system/cores/frog2000-* files are small host
shell scripts that exec this program:

    standin.py headless|player ARGV0 [ARGS...]

It appends one JSON record per run to $STANDIN_LOG (argv, cwd, what it saw:
the ROM file, the framebuffer frames written by frogbench-run while it ran)
and prints frogbench-format lines whose values it also records, so the
test can check the summary table against them.  Behaviour, from
$STANDIN_CTL (a JSON object: ROM-basename substring -> action) or
$STANDIN_ACT (the default action):
    ok              print a normal result
    sleep:S         wait S seconds, then print a normal result
    exit:N          print a normal result, then exit N
    signal:N        print the first lines, then kill itself with signal N
    signal-once:N:F like signal:N when file F does not exist (and creates
                    it), else a normal result (a crash that a second run
                    does not repeat)
    badalloc        print the first lines and libstdc++'s "terminate called
                    after throwing an instance of 'std::bad_alloc'" (on
                    stderr), then kill itself with SIGABRT (a baseline
                    binary out of memory)
    noresult        print nothing, exit 0
    batt:FILE:RAW:S write RAW to FILE (the $FROG_HOST_BATT_FILE), then
                    wait S seconds and print a normal result
A player started with --live=N[,P] prints the real player's "live" and
"display" lines instead, and appends a line to $STANDIN_PLAYLOG (its
frog2000-log.txt); $STANDIN_LIVE_BAD=<ROM substring> makes that game's lines
report gaps, faults and Follow off.
Player stand-ins wait $STANDIN_PLAYER_WAIT seconds (default 1.3) before
they count the presented frames again.  With $STANDIN_SYSWRITE set, a
headless stand-in writes <rom>.sav into its --system= dir.
"""
import hashlib
import json
import os
import signal
import sys
import time


def fb_count():
    d = os.environ.get("FROG_HOST_FB_DIR")
    if not d or not os.path.isdir(d):
        return -1
    return sum(1 for n in os.listdir(d) if n.endswith(".ppm"))


def open_fds():
    """Every descriptor this process inherited, {fd: target}: frogbench-run
    must pass on nothing but 0, 1 and 2 (all its own fds are O_CLOEXEC)."""
    fds = {}
    for n in os.listdir("/proc/self/fd"):
        try:
            fds[n] = os.readlink("/proc/self/fd/" + n)
        except OSError:  # the directory listing's own descriptor
            pass
    return fds


def opt(args, name, default=None):
    for a in args:
        if a.startswith(name + "="):
            return a[len(name) + 1:]
    return default


def main():
    kind, argv0, args = sys.argv[1], sys.argv[2], sys.argv[3:]
    rec = {"kind": kind, "argv0": argv0, "args": args, "cwd": os.getcwd(),
           "fb_start": fb_count(), "t_start": time.time(), "mono_start": time.monotonic(),
           "fds": open_fds()}
    if kind == "player":
        rom = opt(args, "--rom")
        bench = opt(args, "--bench", "")
        live = opt(args, "--live")
        try:
            frames, warmup = (int(x) for x in bench.split(","))
        except ValueError:
            frames, warmup = -1, -1
    else:
        live = None
        rom = next((a for a in args if not a.startswith("-")), None)
        frames = int(opt(args, "--frames", "1200"))
        warmup = int(opt(args, "--warmup", "300"))
    rec["rom"] = rom
    data = b""
    if rom and os.path.isfile(rom):
        with open(rom, "rb") as f:
            data = f.read()
        rec["rom_exists"] = True
    else:
        rec["rom_exists"] = False
    rec["rom_size"] = len(data)
    rec["rom_sha"] = hashlib.sha256(data).hexdigest()
    # what is left in frogbench-run's RAM scratch while the job runs
    try:
        rec["cwd_files"] = sorted(os.listdir("."))
    except OSError:
        rec["cwd_files"] = None
    # and in the directory of the ROM it was given (zips: frogbench-run's
    # SD scratch, /mnt/sd/bench/tmp)
    try:
        rec["rom_dir_files"] = sorted(os.listdir(os.path.dirname(rom))) if rom else None
    except OSError:
        rec["rom_dir_files"] = None

    act = os.environ.get("STANDIN_ACT", "ok")
    ctl = os.environ.get("STANDIN_CTL")
    if ctl and rom:
        with open(ctl) as f:
            table = json.load(f)
        for k, v in table.items():
            if k in os.path.basename(rom) or k == kind:
                act = v
                break
    if act.startswith("signal-once:"):
        _, sig, flag = act.split(":", 2)
        if os.path.exists(flag):
            act = "ok"
        else:
            open(flag, "w").close()
            act = "signal:" + sig
    rec["act"] = act

    sysdir = opt(args, "--system") if kind == "headless" else None
    if sysdir:
        # what the job sees as its system (BIOS) dir; then write a file into
        # it, as the repository's frogbench lets gpSP do (save dir = system
        # dir), to show where such writes land
        try:
            rec["sysdir"] = sorted(os.listdir(sysdir))
        except OSError:
            rec["sysdir"] = None
        if os.environ.get("STANDIN_SYSWRITE") and rom:
            try:
                with open(os.path.join(sysdir, os.path.basename(rom) + ".sav"), "wb") as f:
                    f.write(b"\0" * 64)
            except OSError:
                pass
    if kind == "player":
        # a player job: frogbench-run must not draw while the player runs;
        # wait past one of its 1 s clock ticks, then count again
        time.sleep(float(os.environ.get("STANDIN_PLAYER_WAIT", "1.3")))
    if act.startswith("sleep:"):
        time.sleep(float(act.split(":")[1]))
    if act.startswith("batt:"):
        _, path, raw, secs = act.split(":")
        with open(path, "w") as f:
            f.write(raw + "\n")
        time.sleep(float(secs))
    rec["fb_end"] = fb_count()

    seed = hashlib.sha256((kind + argv0 + " ".join(args)).encode() + data).digest()
    mean = 1000 + int.from_bytes(seed[:2], "little") % 30000 + 0.5
    fps = 1e6 / mean
    pct = 100.0 * fps / 60.0
    vhash = seed[2:10].hex()
    ahash = seed[10:18].hex()
    lines = [
        "core=Standin %s" % kind,
        "rom=%s size=%d fps_target=60.000 geometry=256x224" % (rom, len(data)),
        "warmup=%d frames=%d audio_frames=0" % (warmup, frames),
        "hash=v2 video_hash=%s audio_hash=%s" % (vhash, ahash),
        "frame_us mean=%.1f p50=%.1f p90=%.1f p99=%.1f max=%.1f" % (mean, mean, mean, mean, mean),
        "uncapped_fps=%.2f realtime_pct=%.1f" % (fps, pct),
    ]
    if kind == "player":
        lines.append("player_split run_us=%.1f present_us=0.0 audio_us=0.0" % mean)
    if live:
        secs = int(live.split(",")[0])
        worse = os.environ.get("STANDIN_LIVE_BAD")
        worse = bool(worse and rom and worse in rom)
        n = secs * 60
        got = n * 9 // 10 if worse else n
        pct = 100.0 * got / n
        lines = lines[:2] + [
            "live fps=60.000 play_ms=%d paused_ms=0 frames=%d expected=%d notdrawn=0 late=0 xrun=0 "
            "dry=%d low=0 repairs=0 snd=ok gaps50=%d gaps=%s"
            % (secs * 1000, got, n, 2 * worse, 2 * worse, "1251034@77,51000@79" if worse else "-"),
            "display commits=%d waits=0 ran=smooth fb=- nulls=0 gap_us=17000@5 ge=%s ge_wait=100 "
            "ge_wraps=3 ge_subs=9 ge_irq=9/0 follow=%s dir=std" % (got, "3/1" if worse else "0/0",
                                                                    "engine" if worse else "-")]
        if "--tear-check" in args:
            lines[2:2] = ["tear step=%s trim=0 first=%d frames=9 pages=9 cut=%d follow=- up=9 way=2 strips=9/0/0/0" %
                          ("OFF 1 2 3 4 5 6 7 8 9 10 11 12 13 A B".split()[i], i, 9 * (i > 0)) for i in range(4 if worse else 16)]
        log = os.environ.get("STANDIN_PLAYLOG")
        if log and not act.startswith("signal"):
            with open(log, "a") as f:
                f.write("display req=auto of %s\n" % os.path.basename(rom))
    rec.update(mean="%.1f" % mean, pct="%.1f" % pct, vhash=vhash, ahash=ahash)
    if live:
        rec.update(mean=None, vhash="-", ahash="-")
    code = 0
    if act == "noresult":
        lines = []
    elif act.startswith("exit:"):
        code = int(act.split(":")[1])
    rec["code"] = code
    rec["t_end"] = time.time()
    rec["mono_end"] = time.monotonic()  # CLOCK_MONOTONIC, as frogbench-run's t_us
    log = os.environ.get("STANDIN_LOG")
    if log:
        with open(log, "a") as f:
            f.write(json.dumps(rec) + "\n")
    if act.startswith("signal:") or act == "badalloc":
        sys.stdout.write("\n".join(lines[:3]) + "\n")
        sys.stdout.flush()
        if act == "badalloc":
            sys.stderr.write("terminate called after throwing an instance of 'std::bad_alloc'\n"
                             "  what():  std::bad_alloc\n")
            sys.stderr.flush()
        os.kill(os.getpid(), signal.SIGABRT if act == "badalloc" else int(act.split(":")[1]))
        time.sleep(5)
    if lines:
        sys.stdout.write("\n".join(lines) + "\n")
    sys.stdout.flush()
    sys.exit(code)


if __name__ == "__main__":
    main()
