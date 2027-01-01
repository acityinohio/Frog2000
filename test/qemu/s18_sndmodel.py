#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""s18_sndmodel (gate G1): the board model's sound hardware (SND0) fails a
faulty sound driver the way the console did.

Sound work once passed in an ideal model of SND0 and failed on the console.
The model now follows the console's own log; this scenario is the check that
it has teeth.  It runs the exerciser (bench/audiotest.c in place of the
launcher) on two boot images: the image under test, and an image with an old
fault put back on purpose, the sync image:

    os/build.sh --without-patch=0007 \\
        --extra-patch=test/qemu/snd_syncmode.patch --placeholder --name=snd-sync

That is frog2k-linux's sound driver (without our driver, os/patches/0007)
with SND0+0x34 bit 24 clear, the hardware's A/V sync mode; `sync_mode` 0
sets the bit for one stream.  It must show the four signatures that the
console showed with that bit clear:

  first    the first stream in sync mode: the consumer starts out of the
           ring, the driver's pointer sticks (next to no frame is taken from
           the application), the speaker plays what is not the stream
  storm    a restart with the consumer carried inside the ring beyond the
           prefill: at least 50 prepare cycles per second (the console: 103)
  wrap     a clean 32 kHz 2-channel stream leaves the ring within 0.6 s
           of the +0x4c counter's 16-bit wrap at 8.19 s
  frozen   after a bit-24-set stream in which the counter ran hidden,
           every sync start is frozen: nothing advances, in each of three
           re-opens

and, as the control, the image under test plays 10 s in the same model
without any of it: no sample from outside the ring, no loss, one start.

--mutant rule5off runs the sync image with the model's sync rules switched
off (snd-variant sync-clean).  The signatures must then be absent and this
scenario FAIL.

Seven more gates ask about the speaker pin T07, the output ceiling (applied
offline by sndcheck.ceiling()) and the driver's programme.  They run on the
image under test, whose test latch lets the exerciser choose the four
set-ups that no card uses:

  gm1  the model's speaker follows T07: the set-ups that drive it low
       (standard, stereo) render the signal and are silent, those that drive
       it high (speaker, classic, earlier) play.  With the sync image, whose
       driver never touches T07 (sync_mode 0): undriven, it plays too
  gm2  the level ladder: the FADE bytes the driver programs for levels 3-6
       put a tune of -4.06 dBFS through the ceiling with a distortion that
       rises level by level
  gm3  the default: "speaker" (FADE 0x20, T07 driven high, nothing
       undriven) is audible; a 0 dBFS source through the player's
       limiter (lib/test/sndtest lim) never reaches the knee of the
       ceiling at that FADE, but for the limiter's 16-sample attack at a
       loud onset; without the limiter (safe=1) it does
  gm4  a 200 ms stall: every place where the speaker goes from signal to
       zeros or back is a ramp (the signal is never under 1000, so no step
       over 128 LSB means no cut); with safe=1 (no fades) the hard steps are
       there
  gm5  the silence gate: a 1.5 s stall keeps the amplifier on, a 4.5 s
       stall switches it off 2.95-3.6 s after the last signal frame played
       (the 10 ms tick), and every signal frame after it is audible (a
       shorter hold fails)
  gm6  quiet programme (the exerciser's "quiet": 16-143 LSB, about -47
       dBFS) for 5 s, longer than the gate's hold: the amplifier stays on
       and every quiet frame is audible (a gate that takes quiet music for
       silence, e.g. a level of 2000 LSB in place of 8, fails)
  gm7  the write sequence (docs/design.md §6.5): three streams at the
       default, the third after a 4 s sleep (a wake from DAC standby).
       Every SND/DAC/SYS/GPIO write the model logs, in order with the marks,
       and the register words at the marks from the first START on must be
       those in s18_writes.txt, recorded from the driver of os/patches/0007
       that was tried on the console.  The DMA ring's address is left out.
       A transient write the end state hides (e.g. 0x84 to DAC byte 2 at
       every wake) fails.  --record writes the file again: only for a
       driver whose sound was heard on a console

--mutant t07ideal runs gm1 with the model's T07 gate off (snd-variant
t07-ideal): standard plays and gm1 must FAIL.  --mutant noceil runs gm2
with the ceiling off (x*FADE/255 straight through): the ladder is flat and
gm2 must FAIL.

Everything here is about the model.  A pass does not say the console plays.

Needs: QEMU from tools/qemu-sf2000/build.sh; the image under test; the
exerciser; the sync image ($FROG2000_SND_SYNC_ASD, default
$OUT/os/test/snd-sync/bisrv.asd).  Without the sync image everything else
runs, and the scenario then says SKIP and the command above.
"""
import argparse
import os
import re
import subprocess

import numpy as np

import common as C
import sndcheck as S

HERE = os.path.dirname(os.path.abspath(__file__))
WRITES = os.path.join(HERE, "s18_writes.txt")
LIB = os.path.normpath(os.path.join(HERE, "../../lib"))

OPEN = ["qemu 1", "nonblock 1", "boot"]


def ev(cap, word, a=None, b=None):
    """Events `word` between two marks (None: from the start / to the end)."""
    t0 = cap.marks[a]["t"] if a else 0
    t1 = cap.marks[b]["t"] if b else 1 << 62
    return [(t, rest) for t, w, rest in cap.events if w == word and t0 <= t < t1]


def stat_line(r, n=-1):
    """The exerciser's n-th "stat" line as a dict."""
    return S.kv([ln for ln in r.lines if ln.startswith("stat ")][n])


def run(sc, name, asd, script, variant=None, timeout=300.0):
    r = S.Run(os.path.join(sc.dir, name), script, asd, variant=variant, timeout=timeout).go()
    if r.cap is None:
        raise C.Fail("%s: no capture from the model" % name)
    return r


def first(sc, asd, variant):
    """Device part 2: the first sync start."""
    r = run(sc, "first", asd, OPEN + [
        "open 32000 2 4096", "prime 64", "mark a", "start", "play 1500", "mark b",
        "delay", "stat", "drop", "close", "halt"], variant)
    c = r.cap
    st = [S.kv(x) for _, x in ev(c, "start", "a", "b")]
    cons = int(st[0]["cons"], 16) if st else -1
    esc = c.dstat("a", "b", "esc")
    taken = int(stat_line(r)["frames"])
    again = int(stat_line(r)["again"])
    sc.log("first: start cons=%04x sync=%s esc_frames=%d written=%d again=%d garbage_ms=%s" % (
        cons & 0xffff, st[0].get("sync") if st else "?", esc, taken, again,
        c.marks["b"]["stats"].get("garbage_ms")))
    # 1.5 s at 32 kHz = 48000 frames offered.  The pointer is stuck while
    # the consumer is out of the ring; an odd consumer crosses the ring's
    # numbers once on its way round 16 bits, which takes a buffer or two
    return {
        "first: the first sync start leaves the ring (consumer >= 0x800)": bool(st) and cons >= 0x800,
        "first: the speaker plays from outside the stream (esc frames > 16000)": esc > 16000,
        "first: the pointer is stuck (under a quarter of the stream taken, writes refused)":
            taken <= 12000 and again > 30,
    }


def storm(sc, asd, variant):
    """Device parts 14, 39-40: a carried consumer beyond the prefill."""
    v = "sync-seq=0000:0000:0000:0000" + ("+" + variant if variant else "")
    r = run(sc, "storm", asd, OPEN + [
        "model " + v,
        "open 32000 2 8192", "prime 64", "mark a", "start", "play 870", "mark b", "drop",
        "prepare", "prime 64", "mark c", "start", "play 1000", "mark d", "stat", "play 1500", "mark e",
        "stat", "drop", "close", "halt"])
    c = r.cap
    st = [(t, S.kv(x)) for t, x in ev(c, "start", "c", "d")]
    n = len(st)
    carried = int(st[0][1]["cons"], 16) if st else -1
    # cycles per second over the storm itself
    rate = 0.0
    if n > 2:
        rate = (n - 1) * 1e6 / max(1, st[-1][0] - st[0][0])
    later = len(ev(c, "start", "d", "e"))
    sc.log("storm: carried cons=%04x starts in 1 s=%d rate=%.0f/s later starts=%d epipe=%s" % (
        carried & 0xffff, n, rate, later, stat_line(r)["epipe"]))
    return {
        "storm: the restart carries the consumer beyond the prefill (0x200 < cons < 0x800)":
            0x200 < carried < 0x800,
        "storm: at least 50 prepare cycles per second (%d starts, %.0f/s)" % (n, rate):
            n >= 25 and rate >= 50,
    }


def wrap(sc, asd, variant):
    """The counter's 16-bit wrap: 0x10000 units of 16 bytes at 32 kHz
    2 channels = 8.192 s."""
    v = "sync-seq=0000:6120" + ("+" + variant if variant else "")
    r = run(sc, "wrap", asd, OPEN + [
        "model " + v,
        "open 32000 2 4096", "prime 64", "mark a", "start", "play 7900", "mark b", "stat",
        "play 900", "mark c", "stat", "drop", "close", "halt"])
    c = r.cap
    esc0 = c.dstat("a", "b", "esc")
    esc1 = c.dstat("b", "c", "esc")
    rel = ev(c, "reload", "a", "c")
    t0 = ev(c, "start", "a", "b")
    at = (rel[-1][0] - t0[0][0]) / 1e6 if rel and t0 else -1.0
    f0, f1 = int(stat_line(r, 0)["frames"]), int(stat_line(r, 1)["frames"])
    sc.log("wrap: esc before 7.9 s=%d, in the next 0.9 s=%d, reload at %.3f s, frames taken %d then %d" % (
        esc0, esc1, at, f0, f1 - f0))
    return {
        "wrap: clean for 7.9 s (no sample from outside the ring)": esc0 == 0 and f0 > 240000,
        "wrap: out of the ring within 0.6 s of 8.19 s (reload at %.3f s)" % at:
            8.19 <= at <= 8.79 and esc1 > 3000,
    }


def frozen(sc, asd, variant):
    """A bit-24-set stream with the counter running hidden (+0x4c upper half
    not zero, which this driver does not do by itself: poked), then sync
    starts."""
    script = OPEN + (["model " + variant] if variant else []) + [
        "par sync_mode 0", "open 32000 1 4096", "poke 1880a04c 00010000", "prime 64", "start", "play 500",
        "drop", "close", "par sync_mode 1", "mark a"]
    for i in range(3):
        script += ["open 32000 2 4096", "prime 64", "mark s%d" % i, "start", "play 500", "mark e%d" % i,
                   "stat", "drop", "close"]
    script += ["halt"]
    r = run(sc, "frozen", asd, script)
    c = r.cap
    out = {}
    fr = 0
    for i in range(3):
        a, b = "s%d" % i, "e%d" % i
        played = c.off(b) - c.off(a)
        z = len(ev(c, "freeze", a, b))
        fr += z
        sc.log("frozen: re-open %d: freeze events=%d frames rendered=%d" % (i, z, played))
        out["frozen: re-open %d does not advance (rendered %d frames)" % (i, played)] = z == 1 and played == 0
    return out


def control(sc, asd):
    """The kernel under test in the same model."""
    r = run(sc, "control", asd, ["qemu 1", "boot", "open 32000 2 16384 boundary", "prime 176", "mark a",
                                 "start", "play 10000", "mark b", "health", "stat", "drop", "close", "halt"])
    c = r.cap
    sig = c.signal(c.off("a"), c.off("b"))
    h = r.health()[-1]
    sc.log("control: %s" % " ".join("%s=%s" % (k, sig[k]) for k in (
        "data", "garbage", "foreign", "skipped", "repeats", "zero_run_ms", "outage_ms")))
    sc.log("control: health %s" % " ".join("%s=%s" % (k, h.get(k)) for k in (
        "cfg", "rung", "state", "starts", "reinit", "rungup")))
    sc.check(c.dstat("a", "b", "esc") == 0 and int(r.stats.get("garbage", "1")) == 0,
             "control: no sample from outside the ring, no garbage")
    sc.check(sig["skipped"] == 0 and sig["repeats"] == 0 and sig["foreign"] == 0 and sig["data"] > 300000,
             "control: 10 s of signal arrive complete and in order")
    sc.check(h.get("starts") == "1" and h.get("reinit") == "0" and h.get("rungup") == "0",
             "control: one start, no re-initialisation")
    sc.check(not ev(c, "reload") and not ev(c, "freeze"), "control: the model's sync rules never fire")


# ---- the speaker pin, the ceiling and the driver's programme ----

# set-up: does it play (it drives T07 high) or not (it drives T07 low)
CFGS = {"standard": False, "stereo": False, "speaker": True, "classic": True, "earlier": True}


def piece(c, a, b):
    """Signal, amplifier, undriven-T07 frames and FADE bytes in [a, b)."""
    sig = c.signal(a, b)
    f = c.flags[a:b]
    fade = c.fade[a:b]
    played = (c.sample[a:b] != 0) & ((f & S.F_AMP) != 0)
    return {"data": sig["data"], "audible": sig["audible"], "played": int(played.sum()),
            "float": int(((f & S.F_FLOAT) != 0).sum()),
            "fade": int(np.bincount(fade[played]).argmax()) if played.any() else int(np.bincount(fade).argmax())}


def gm1(sc, asd, sync, variant):
    """The five set-ups against the model's speaker pin, and T07 undriven."""
    script = ["qemu 1", "boot"]
    for cfg in CFGS:
        script += ["sound " + cfg, "open 44100 1 16384 boundary", "prime 100", "mark %s-a" % cfg,
                   "start", "play 700", "mark %s-b" % cfg, "drop", "close", "sleep 50"]
    c = run(sc, "gm1", asd, script + ["halt"], variant).cap
    out = {}

    def said(cfg, p):
        sc.log("gm1: %-8s data=%d audible=%d played=%d undriven=%d fade=0x%02x" % (
            cfg, p["data"], p["audible"], p["played"], p["float"], p["fade"]))
    for cfg, plays in CFGS.items():
        p = piece(c, c.off(cfg + "-a"), c.off(cfg + "-b"))
        said(cfg, p)
        if plays:
            out["gm1: %s plays (over 0.5 s audible, T07 driven)" % cfg] = p["audible"] > 22050 and p["float"] == 0
        else:
            out["gm1: %s is silent (no audible frame, signal rendered)" % cfg] = (
                p["played"] == 0 and p["data"] > 22050)
    if sync:
        c = run(sc, "gm1-undriven", sync, ["qemu 1", "boot", "par sync_mode 0", "open 44100 1 16384 boundary",
                                           "prime 100", "mark a", "start", "play 700", "mark b", "drop",
                                           "close", "halt"], variant).cap
        p = piece(c, c.off("a"), c.off("b"))
        said("undriven", p)
        out["gm1: a driver that never touches T07 plays (undriven)"] = p["audible"] > 22050 and p["float"] > 22050
    return out


TUNE_DBFS = -4.06   # peak of the tune the levels were compared with on the console


def gm2(sc, asd, noceil):
    """The driver's level ladder through the ceiling."""
    script = ["qemu 1", "boot", "sound speaker"]
    for lv in (3, 4, 5, 6):
        script += ["level %d" % lv, "open 44100 1 16384 boundary", "prime 100", "mark l%d-a" % lv,
                   "start", "play 500", "mark l%d-b" % lv, "drop", "close", "sleep 50"]
    r = run(sc, "gm2", asd, script + ["halt"])
    c = r.cap
    rate = 44100
    t = np.arange(rate // 2) / rate
    x = 10 ** (TUNE_DBFS / 20) * np.sin(2 * np.pi * 441 * t)
    th = {}
    for lv in (3, 4, 5, 6):
        fade = piece(c, c.off("l%d-a" % lv), c.off("l%d-b" % lv))["fade"]
        y = x * fade / 255.0 if noceil else S.ceiling(x, fade)
        th[lv] = S.thd(y, rate, 441)
        sc.log("gm2: level %d fade=0x%02x tune THD %.2f %% over-knee %d" % (
            lv, fade, th[lv] * 100, int(S.over_knee(x, fade).sum()) if not noceil else 0))
    return {
        "gm2: level 3 distorts the tune least (THD under 6 %)": th[3] < 0.06,
        "gm2: each level from 4 to 6 distorts more than the one below (x1.3 or more)":
            all(th[lv] >= 1.3 * th[lv - 1] for lv in (4, 5, 6)),
    }


def lim_tool(sc):
    """lib/test/sndtest built for the host (the limiter as a filter)."""
    exe = C.scratch("sndtest-lim")
    tmp = C.scratch("sndtest-lim.d")
    os.makedirs(os.path.join(tmp, "sd/system"), exist_ok=True)
    os.makedirs(os.path.join(tmp, "tmp"), exist_ok=True)
    src = os.path.join(LIB, "src")
    subprocess.run(["gcc", "-O1", "-std=c11", "-DFROG_HOST", '-DFROG_SD="%s/sd"' % tmp,
                    '-DFROG_TMP_DIR="%s/tmp"' % tmp, "-I" + os.path.join(LIB, "include"), "-I" + src,
                    os.path.join(LIB, "test/sndtest.c"), os.path.join(src, "frog_resample.c"), os.path.join(src, "frog_tone.c"),
                    os.path.join(src, "frog_snd.c"), os.path.join(src, "frog_log.c"),
                    os.path.join(src, "frog_soundpick_clip.c"), os.path.join(src, "frog_tick.c"),
                    "-lm", "-o", exe], check=True)
    return exe


def limited(exe, x):
    """x (int16 array) through the player's limiter, one frame of 735 at a time."""
    p = subprocess.run([exe, "lim", "735"], input=x.astype("<i2").tobytes(), stdout=subprocess.PIPE,
                       check=True)
    return np.frombuffer(p.stdout, dtype="<i2")


def gm3(sc, asd):
    """The kernel under test: Speaker B, audible; the limiter keeps a 0 dBFS
    source under the knee at its FADE."""
    r = run(sc, "gm3", asd, ["qemu 1", "boot", "open 44100 1 16384 boundary", "prime 176", "mark a",
                             "start", "play 1500", "mark b", "health", "drop", "close", "halt"])
    c = r.cap
    p = piece(c, c.off("a"), c.off("b"))
    h = r.health()[-1] if r.health() else {}
    sc.log("gm3: cfg=%s level=%s safe=%s audible=%d undriven=%d fade=0x%02x t07_low_events=%s" % (
        h.get("cfg"), h.get("level"), h.get("safe"), p["audible"], p["float"], p["fade"],
        r.stats.get("t07_low_events")))
    exe = lim_tool(sc)
    rate = 44100
    t = np.arange(rate * 3) / rate
    src = {"sine 0 dBFS": np.round(32767 * np.sin(2 * np.pi * 441 * t)),
           "square 0 dBFS": np.where(np.sin(2 * np.pi * 220 * t) >= 0, 32767, -32768),
           "bursts": np.round(32767 * np.sin(2 * np.pi * 300 * t) * ((t % 0.5) < 0.1))}
    out = {
        "gm3: the default is speaker at FADE 0x20, T07 driven (audible, nothing undriven)":
            h.get("cfg") == "speaker" and p["fade"] == 0x20 and p["audible"] > 50000 and p["float"] == 0,
        "gm3: T07 never driven low after it was high": r.stats.get("t07_low_events") == "0",
    }
    for name, x in src.items():
        x = np.clip(x, -32768, 32767).astype(np.int16)
        y = limited(exe, x)
        k = np.nonzero(S.over_knee(y / 32768.0, p["fade"]))[0]
        off = int(S.over_knee(x / 32768.0, p["fade"]).sum())
        # The limiter's attack (16 samples, sndtest t_lim) is the one
        # allowed excursion: a loud onset in the first chunk of a frame's
        # batch has no look-ahead.  Anywhere else: nothing over the knee.
        loud = np.abs(x.astype(np.int64)) > 16384
        onset = np.nonzero(loud[1:] & ~loud[:-1])[0] + 1
        onset = np.concatenate([[0] if loud[0] else [], onset]).astype(np.int64)
        near = all(((onset <= i) & (i < onset + 16)).any() for i in k)
        sc.log("gm3: %s: over-knee samples with the limiter %d (%s), without (safe=1) %d" % (
            name, len(k), "all in a 16-sample attack" if near else "OUTSIDE an attack", off))
        out["gm3: %s: limited, over the knee only inside a 16-sample attack; unlimited, over it" % name] = (
            len(k) <= 16 * max(1, len(onset)) and near and off > 0)
    return out


def zero_edges(c, a, b):
    """[(index, from, to)] where the speaker goes from zeros to signal or back."""
    s = c.sample[a:b].astype(np.int64)
    z = s == 0
    e = np.nonzero(z[1:] != z[:-1])[0]
    return [(int(i), int(s[i]), int(s[i + 1])) for i in e]


def gm4(sc, asd):
    """A 200 ms stall: faded gap edges by default, hard ones with safe=1."""
    out = {}
    for name, pre in (("default", []), ("safe", ["par safe 1"])):
        r = run(sc, "gm4-" + name, asd, ["qemu 1", "boot"] + pre + [
            "open 44100 1 16384 boundary", "prime 176", "mark a", "start", "play 1500", "stall 200",
            "play 1000", "sleep 100", "mark b", "health", "drop", "close", "halt"])
        c = r.cap
        e = zero_edges(c, c.off("a"), c.off("b"))
        h = r.health()[-1] if r.health() else {}
        # the first edge is the stream's own start (primed zeros, then
        # data: the exerciser's signal starts at 1000, not a gap edge)
        gap = e[1:]
        worst = max((abs(x - y) for _, x, y in gap), default=0)
        sc.log("gm4: %s: safe=%s soft=%s tu_fade=%s tu_hard=%s %d gap edges, largest step %d LSB" % (
            name, h.get("safe"), h.get("soft"), h.get("tu_fade"), h.get("tu_hard"), len(gap), worst))
        # The signal is never under 1000, so a cut steps 1000 or more; the
        # 4 ms ramp's first step is at most 17000/176 = 97 LSB.
        if name == "default":
            out["gm4: default: the stall leaves a gap (at least 2 edges)"] = len(gap) >= 2
            out["gm4: default: every gap edge is a ramp (no step over 128 LSB, tu_hard=0)"] = (
                len(gap) >= 2 and worst <= 128 and h.get("tu_hard") == "0")
        else:
            out["gm4: safe=1: the hard steps are there (1000 LSB or more)"] = worst >= 1000
    return out


GATE_HOLD_S = 3.0     # docs/design.md §6.5: the silence gate's hold (plus the queue)


def gm5(sc, asd):
    """The silence gate on the default set-up: a 1.5 s stall keeps the
    amplifier on; a 4.5 s stall switches it off no earlier than the hold
    (3 s) after the last signal frame played, and it is on again for every
    signal frame after the stall."""
    r = run(sc, "gm5", asd, ["qemu 1", "boot", "open 44100 1 16384 boundary", "prime 176",
                             "start", "play 800", "mark a", "stall 1500", "mark b", "play 800",
                             "mark c", "stall 4500", "mark d", "play 800", "mark e", "health",
                             "drop", "close", "halt"])
    c = r.cap
    h = r.health()[-1] if r.health() else {}
    out = {}

    def last_signal_t(a, b):
        """Time (us) the last signal frame in [a, b) played."""
        s = c.sample[a:b].astype(np.int64)
        idx = np.nonzero((s >= S.SIG_BASE) & (s < S.SIG_BASE + S.SIG_MOD))[0]
        return float(c.times(a, b)[idx[-1]]) if len(idx) else None

    short = [e for e in c.amp_edges(c.marks["a"]["t"], c.marks["b"]["t"]) if e[1] == "off"]
    t_last = last_signal_t(c.off("c") - 4410, c.off("d"))
    offs = [t for t, w in c.amp_edges(c.marks["c"]["t"], c.marks["d"]["t"]) if w == "off"]
    after = c.signal(c.off("d"), c.off("e"))
    held = (offs[0] - t_last) / 1e6 if offs and t_last is not None else None
    sc.log("gm5: gate=%s hold=%s; 1.5 s stall: %d off edges; 4.5 s stall: off %s s after the "
           "last signal frame; after it %d of %d signal frames audible" % (
               h.get("gate"), h.get("hold"), len(short), "%.2f" % held if held is not None else "-",
               after["audible"], after["data"]))
    out["gm5: a 1.5 s silence keeps the amplifier on (hold 3 s)"] = not short
    out["gm5: a 4.5 s silence switches it off, not before the 3 s hold"] = (
        held is not None and GATE_HOLD_S - 0.05 <= held <= GATE_HOLD_S + 0.6)
    out["gm5: every signal frame after the silence is audible"] = (
        after["data"] > 30000 and after["audible"] == after["data"])
    return out


QUIET_BASE, QUIET_MOD = 16, 128   # bench/audiotest.c "quiet"


def gm6(sc, asd):
    """Quiet programme, longer than the hold: the gate must not take it
    for silence."""
    r = run(sc, "gm6", asd, ["qemu 1", "boot", "open 44100 1 16384 boundary", "prime 176",
                             "start", "play 800", "mark a", "quiet 1", "play 5000", "mark b",
                             "quiet 0", "play 600", "mark c", "health", "drop", "close", "halt"])
    c = r.cap
    h = r.health()[-1] if r.health() else {}
    a, b = c.off("a"), c.off("c")
    s = c.sample[a:b].astype(np.int64)
    f = c.flags[a:b]
    q = (s >= QUIET_BASE) & (s < QUIET_BASE + QUIET_MOD) & ((f & (S.F_ESC | S.F_UNPUB)) == 0)
    amp = (f & S.F_AMP) != 0
    offs = [e for e in c.amp_edges(c.marks["a"]["t"], c.marks["c"]["t"]) if e[1] == "off"]
    after = c.signal(c.off("b"), c.off("c"))
    sc.log("gm6: gate=%s hold=%s; quiet frames rendered %d, audible %d; %d amplifier off edges; "
           "loud frames after it %d of %d audible" % (h.get("gate"), h.get("hold"), int(q.sum()),
                                                      int((q & amp).sum()), len(offs),
                                                      after["audible"], after["data"]))
    return {
        "gm6: 5 s of quiet programme (16-143 LSB) keeps the amplifier on": (
            h.get("gate") == "1" and not offs),
        "gm6: every quiet frame is audible (over 4.5 s of them)": (
            q.sum() > 44100 * 4.5 and (q & amp).sum() == q.sum()),
    }


T_PORT = (0x18800354, 0x18800358)    # GPIO port T OUT, DIR (T07 is bit 7)
RING_BASE = 0x1880a030               # SND0 ring base (where the kernel's buffer is)


def wseq_run(sc, name, asd, pre):
    """Three streams; the model's write log, in order with the marks."""
    script = ["qemu 1", "boot"] + pre
    for k in "abc":
        script += ["mark %sp" % k, "open 44100 1 16384 boundary", "prime 176", "mark %s0" % k,
                   "start", "play 1500", "play 500", "mark %s1" % k, "drop", "close",
                   "mark %sc" % k, "sleep 4000" if k == "b" else "sleep 50"]
    r = run(sc, name, asd, script + ["halt"])
    seq, where = [], None
    for t, w, rest in r.cap.events:
        if w == "mark":
            where = rest
            seq.append(("mark", rest))
        elif w in ("w1", "w2", "w4"):
            q = rest.split()
            a, v = int(q[0], 16), int(q[1], 16)
            seq.append((w, a, "BASE" if a == RING_BASE else v, where))
    return r, seq


def gm7(sc, asd, record):
    """The default's programme, write for write, against the recorded one."""
    r, seq = wseq_run(sc, "gm7", asd, [])
    probe = [e for e in seq if e[0] != "mark" and e[1] in T_PORT and e[3] is None]
    lines = []
    for e in seq:
        if e[0] != "mark":
            lines.append("%s %08x %s" % (e[0], e[1], e[2] if e[2] == "BASE" else "%08x" % e[2]))
            continue
        lines.append("mark " + e[1])
        if e[1][1:] != "p":
            g = r.cap.marks[e[1]]["regs"]
            lines.append("regs " + " ".join("%s=%s" % (k, g[k]) for k in sorted(g) if k != "base"))
    with open(os.path.join(sc.dir, "gm7.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    if record:
        with open(WRITES) as f:
            head = [ln for ln in f if ln.startswith("#")]
        with open(WRITES, "w") as f:
            f.write("".join(head) + "\n".join(lines) + "\n")
        sc.log("gm7: %d lines written to %s" % (len(lines), WRITES))
    with open(WRITES) as f:
        want = [ln.rstrip("\n") for ln in f if not ln.startswith("#")]
    first = next((i for i in range(max(len(want), len(lines)))
                  if want[i:i + 1] != lines[i:i + 1]), None)
    if first is not None:
        sc.log("gm7: first difference at entry %d: recorded %r, now %r (%s, gm7.txt)" % (
            first, (want[first:first + 1] or ["-"])[0], (lines[first:first + 1] or ["-"])[0], WRITES))
    sc.log("gm7: %d writes and the register words at %d marks compared" % (
        sum(ln.startswith("w") for ln in lines), sum(ln.startswith("regs") for ln in lines)))
    return {
        "gm7: writes and register words over three streams (one after standby) are the recorded ones": first is None,
        "gm7: the image under test sets T07 high at probe; T07 is never driven low": (
            any(e[1] == T_PORT[0] and e[2] & 0x80 for e in probe)
            and any(e[1] == T_PORT[1] and e[2] & 0x80 for e in probe)
            and r.stats.get("t07_low_events") == "0"),
    }


def programme(sc, args, new, sync):
    """gm1 to gm7."""
    if not S.has_variant("t07-ideal"):
        raise C.Skip("this QEMU's sound model has no speaker pin: rebuild it with tools/qemu-sf2000/build.sh")
    res = {}
    want = lambda n: not args.only or n in args.only  # noqa: E731
    if want("gm1") and args.mutant != "noceil":
        res.update(gm1(sc, new, sync, "t07-ideal" if args.mutant == "t07ideal" else None))
    if want("gm2") and args.mutant != "t07ideal":
        res.update(gm2(sc, new, args.mutant == "noceil"))
    if args.mutant:
        return res
    for name, fn in (("gm3", gm3), ("gm4", gm4), ("gm5", gm5), ("gm6", gm6)):
        if want(name):
            res.update(fn(sc, new))
    if want("gm7"):
        res.update(gm7(sc, new, args.record))
    return res


SIGNATURES = (first, storm, wrap, frozen)


def body(sc, args):
    if not S.has_model():
        raise C.Skip("QEMU without the sound model: build it with tools/qemu-sf2000/build.sh")
    if not os.path.isfile(S.TOOL):
        raise C.Skip("no exerciser at %s (bench/build.sh)" % S.TOOL)
    if not os.path.isfile(S.ASD):
        raise C.Skip("no boot image at %s" % S.ASD)
    have = os.path.isfile(S.SYNC_ASD)
    signs = [f for f in SIGNATURES if not args.only or f.__name__ in args.only]
    new = S.exerciser_asd(S.ASD, C.scratch("new-exerciser.asd"))
    sync = S.exerciser_asd(S.SYNC_ASD, C.scratch("sync-exerciser.asd")) if have else None
    n = 0
    if args.mutant != "rule5off":
        res = programme(sc, args, new, sync)
        bad = [k for k, v in res.items() if not v]
        for k, v in res.items():
            sc.log("%s: %s" % ("ok" if v else "FAILED", k))
        n = len(res)
        if res:
            sc.check(not bad, "%d of %d checks of gm1 to gm7 hold" % (n - len(bad), n))
        if args.mutant:
            return "%d checks" % n
        if not args.only or "control" in args.only:
            control(sc, new)
    if signs and not have:
        raise C.Skip("%s not run: no image at %s, build it with: %s (the rest passed)" % (
            ", ".join(f.__name__ for f in signs), S.SYNC_ASD, S.SYNC_BUILD))
    res = {}
    for part in signs:
        res.update(part(sc, sync, "sync-clean" if args.mutant == "rule5off" else None))
    bad = [k for k, v in res.items() if not v]
    for k, v in res.items():
        sc.log("%s: %s" % ("seen" if v else "ABSENT", k))
    if signs:
        sc.check(not bad, "a driver in sync mode shows the console's failures in the model (%d of %d signatures)" % (
            len(res) - len(bad), len(res)))
    return "%d signatures of the sync mode seen, %d other checks" % (len(res), n)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mutant", choices=["rule5off", "t07ideal", "noceil"])
    ap.add_argument("--only", nargs="*", help="first storm wrap frozen control gm1 to gm7")
    ap.add_argument("--record", action="store_true", help="gm7: write s18_writes.txt again")
    ap.add_argument("--name", default="s18")
    args = ap.parse_args()
    sc = C.Scenario(args.name + ("-" + args.mutant if args.mutant else ""),
                    "the sound model fails a faulty driver as the console did")
    sc.run(lambda s: body(s, args))


if __name__ == "__main__":
    main()
