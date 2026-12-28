#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Scenario 15 (docs/design.md §6.5 "Audio"): no stale audio at pause, save, load,
resume and quit.

On the SF2000 the pause menu replayed the last 0.25-0.5 s of game audio in
a loop (seen on the console).  The player had queued a short ramp
behind ~176 ms of lead and let the stream run dry; the 8192-frame DMA ring
(0.26 s) still held the last game audio for the engine to replay.  The
QEMU board model stops at the producer cursor, so it cannot loop; what it
can show is the precondition: what is left in the DMA ring.  The checks:

  play    during play, the part of the ring the engine has already played
          (outside consumer..producer) is silence, apart from at most
          FREE_LAG frames not yet zeroed (ALSA silence top-up, player
          sw_params): an underrun can only replay zeros;
  stop    once the pause menu is drawn (after the player's "audio stop"
          marker) the queued part of the ring holds at most FADE_MAX
          non-zero frames.  The snapshot lands after the 30-40 ms the
          fade plays (harness latency), so in practice it sees the hard
          stop's ring (cursors 0, all zero); what the stop writes into the
          ring (64 frames as they are, 256 faded, the rest zeroed) is
          checked by os/test/topup.py, and that it is heard as a fade
          by the capture below;
  menu    0.5 s into the pause menu the whole ring is zero, and again
          during Save State, after Load State and in the launcher after
          Quit Game;
  wav     the board model's audio capture (-audiodev wav; it records only
          while the amplifier is on and SND0 runs; QEMU 0004 keeps the DMA
          running, unrecorded, while it is off): one stop per pause
          that resumes, each a fade (the last 1 ms is quiet next to the
          50 ms before it) followed by under STOP_ZEROS_MAX of played zeros (the
          stream is stopped, not left running dry through the menu), and
          the audio after each resume ramps in (no step).  A stop shows
          as a run of exact zeros >= STOP_MIN_S (the music has none of
          0.5 ms or more); the engine plays ~20 ms of zeros after the
          fade, of which the capture keeps 10-30 ms (QEMU drops what its
          mixer still buffers when the amplifier goes off).  The quit is
          a pause like the others (the same stop when the menu opens;
          Quit Game then closes a stopped stream), but it is the end of
          the capture and may be cut anywhere in its fade, so it is only
          checked for not running dry (trailing zeros < 0.2 s) and for the
          ring in the launcher.

  limit   round 5: the player's peak limiter (-6 dBFS): in the three play
          rings at most LIM_OVER_MAX samples over 16384+64 (its 16-sample
          attack at a loud onset); without the limiter Gothicvania puts
          hundreds there;
  setup   round 5 (kernel 0011): the player plays the card's one set-up,
          Speaker B (the driver's `speaker`) at level 3, one mono stream
          at 44.1 kHz (lazy START: "start=0" is the prepare's rc); the
          driver's set-up (Speaker B's programme, T07 driven high) is live
          during play (mono DMA word
          0x0910xxxx, SYS+0x154 bit 14 clear, FADE step and volume 0x20,
          SYS+0x478 = 0x0119000e) and the player's "audio open" marker says
          so.  The ring counts are in frames (QEMU 0006's audio-dma
          "channels=").

Needs the real launcher, a player for snes9x2005 (FROG2000_PLAYER_DIR) and
the boot image under test (FROG2000_ASD).  The ROM is Gothicvania (homebrew;
title music).
Artefacts: $OUT/test/s15-audio/{audio.wav,rings.txt,ring-*.bin,wav.txt,...}
"""
import os
import re
import struct
import sys
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402
import menutick  # noqa: E402

FADE_MAX = 64 + 256 + 16      # guard + fade frames (+ one 16-byte unit)
FREE_LAG = 1536               # stale frames tolerated behind the consumer
STOP_MIN_S = 0.002            # exact-zero run that marks a stop in the capture
# Round 4: the zeros heard around a pause are the stop's (a few ms) plus,
# at the resume, the driver's 40 ms of start zeros and the player's prime to
# its queue target (176 ms: the same latency as during play, so sound and
# picture keep their offset), less the 30-60 ms before the driver switches
# the amplifier on.  A stream left running through the menu (>= 2 s here)
# still fails.
STOP_ZEROS_MAX = 0.176 + 0.040 + 0.040
# edge peak / rms of the music next to it: with the fade and the resume
# ramp 0.08-0.33 (30 stops in 10 runs, both images), without them 1.43-1.58
# (no fade) and 2.5-2.9 (no resume ramp)
EDGE_MAX = 0.6
M_DROP = r"frog2000: audio stop rc=(-?\d+)"
# Round 5: the player's peak limiter (FROG_LIM_T, -6 dBFS) holds the
# stream under 16384; only its 16-sample attack at a loud onset may pass
# it.  Gothicvania's title music peaks at ~19600 (S line peak=) and, with
# the limiter call removed, puts thousands of samples over it.
LIM_OVER = 16384 + 64
LIM_OVER_MAX = 48             # samples over LIM_OVER in the 3 play rings
# round 4: the opt-in set-up flag files are gone (the Sound picker and its
# choice file replace them; s16-soundpick covers the other configurations)
FLAG = ""
if os.environ.get("FROG2000_S15_AUDIO_FLAG"):
    raise SystemExit("s15: FROG2000_S15_AUDIO_FLAG is gone since round 4 (see s16-soundpick)")


def parse_dma(s):
    d = {}
    for k, v in re.findall(r"(\w+)=(\S+)", s or ""):
        d[k] = v
    return {"base": int(d.get("base", "0"), 16), "bytes": int(d.get("bytes", "0")),
            "producer": int(d.get("producer", "0")), "consumer": int(d.get("consumer", "0")),
            "queued": int(d.get("queued", "0")),
            # QEMU 0006: 2 under kernel 0009's stock profile (L = R), else 1
            "channels": max(1, int(d.get("channels", "1")))}


class Rings:
    def __init__(self, sc, m):
        self.sc, self.m, self.n = sc, m, 0
        self.log = open(os.path.join(sc.dir, "rings.txt"), "w")

    def snap(self, tag):
        """VM stopped: the SND0 cursors (board model) and the ring bytes."""
        m = self.m
        m.qmp("stop")
        try:
            dma = parse_dma(m.qom_get("audio-dma"))
            self.n += 1
            path = os.path.join(self.sc.dir, "ring-%02d-%s.bin" % (self.n, tag))
            if dma["bytes"]:
                m.qmp("pmemsave", {"val": dma["base"], "size": dma["bytes"], "filename": path})
        finally:
            m.qmp("cont")
        smp = []
        if dma["bytes"]:
            with open(path, "rb") as f:
                raw = f.read()
            smp = list(struct.unpack("<%dh" % (len(raw) // 2), raw))
        nb = dma["bytes"]
        q = min(dma["queued"], nb)
        queued_idx = set(((dma["consumer"] + i) % nb) // 2 for i in range(0, q, 2)) if nb else set()
        ch = dma["channels"]
        nz = [i for i, v in enumerate(smp) if v]
        nz_q = [i for i in nz if i in queued_idx]
        # non-zero frames in the queued part, counted from the consumer
        last_q = 0
        for i in nz_q:
            off = ((i * 2 - dma["consumer"]) % nb) // 2
            last_q = max(last_q, off // ch + 1)
        # counted in frames (a frame with any non-zero sample), so the
        # limits hold for the mono and the 2-channel layout alike
        nzf = len(set(i // ch for i in nz))
        nzf_q = len(set(i // ch for i in nz_q))
        r = dict(dma, tag=tag, nz=nzf, nz_queued=nzf_q, nz_free=nzf - nzf_q,
                 queued_extent=last_q, peak=max((abs(v) for v in smp), default=0),
                 over=sum(1 for v in smp if abs(v) > LIM_OVER))
        line = ("%-14s bytes=%d channels=%d consumer=%d producer=%d queued=%d nonzero=%d "
                "queued_nonzero=%d queued_extent=%d free_nonzero=%d peak=%d over=%d"
                % (tag, nb, ch, dma["consumer"], dma["producer"], dma["queued"], r["nz"],
                   r["nz_queued"], last_q, r["nz_free"], r["peak"], r["over"]))
        self.log.write(line + "\n")
        self.log.flush()
        self.sc.log("ring " + line)
        return r


SND0, SYS = 0x1880a000, 0x18800000


def hx(v):
    return "None" if v is None else "0x%08x" % v


def rd32(m, addr):
    out = m.hmp("xp /1wx 0x%x" % addr) or ""
    v = out.strip().split()[-1] if out.strip() else ""
    return int(v, 16) if v.startswith("0x") else None


def stock_state(m):
    """The registers kernel 0009's stock profile sets (read live)."""
    d = dict(re.findall(r"(\w+)=(\S+)", m.qom_get("audio-dma") or ""))
    return {"dma": rd32(m, SND0 + 0x34), "ctl50": rd32(m, SND0 + 0x50),
            "fade": rd32(m, SND0 + 0x90), "pll": rd32(m, SYS + 0x148),
            "sys154": rd32(m, SYS + 0x154), "channels": int(d.get("channels", "0")),
            "ctl04": rd32(m, SND0 + 0x04), "ctl08": rd32(m, SND0 + 0x08),
            "ctl0c": rd32(m, SND0 + 0x0c), "ctl214": rd32(m, SND0 + 0x214),
            "e2base": rd32(m, SND0 + 0x180), "base": rd32(m, SND0 + 0x30),
            "sys14c": rd32(m, SYS + 0x14c)}


def read_wav(path):
    w = wave.open(path)
    ch, rate, n = w.getnchannels(), w.getframerate(), w.getnframes()
    raw = w.readframes(n)
    w.close()
    v = struct.unpack("<%dh" % (len(raw) // 2), raw)
    mono = [v[i] for i in range(0, len(v), ch)] if ch > 1 else list(v)
    return mono, rate


def zero_runs(x, rate, min_s):
    runs, start = [], None
    for i, v in enumerate(x):
        if v == 0:
            if start is None:
                start = i
        elif start is not None:
            if i - start >= min_s * rate:
                runs.append((start, i))
            start = None
    if start is not None and len(x) - start >= min_s * rate:
        runs.append((start, len(x)))
    return runs


def rms(seg):
    return (sum(v * v for v in seg) / len(seg)) ** 0.5 if seg else 0.0


def body(sc):
    fails = []

    def check(cond, msg):
        # every check runs (so a run on an old build shows all of them);
        # the scenario fails at the end if any did
        if cond:
            sc.log("ok: " + msg)
        else:
            fails.append(msg)
            sc.log("FAILED: " + msg)

    C.need_real_launcher()
    C.need_players(["snes9x2005"])
    o = C.overlay("s15-players")
    C.put(o, "system/cores/frog2000-snes9x2005", src=C.player("snes9x2005"), mode=0o755)
    if FLAG:
        C.put(o, "system/frog2000-audio-" + FLAG, data="")
    img = C.image("s15-audio" + ("-" + FLAG if FLAG else ""), [C.sd_tree(), C.debug_overlay(), C.rom_overlay(["snes"]), o])
    wav = os.path.join(sc.dir, "audio.wav")
    # Kernel 0008's gate switches the amplifier off in silence; the board
    # model keeps SND0's DMA running then (QEMU 0004, audio-dma-amp-off, on by
    # default) but hands the backend nothing, so the capture still holds only
    # what the speaker plays.  The gate's 250 ms hold is longer than the 0.2 s
    # limits below, so a stream left running dry still shows here.
    m = sc.machine(img, C.ASD, audio_wav=wav, props={"audio-dma-amp-off": "on"})
    R = Rings(sc, m)
    C.boot_to_launcher(sc, m)
    C.wait_or_fail(m, C.M_SYSTEMS, 60)
    C.launch(sc, m, "snes", "gothicvania")
    C.first_frame(sc, m, "snes")
    m.gsleep(15.0)                                   # intro -> title music
    play = [R.snap("play-%d" % i) for i in range(3) if m.gsleep(0.37) or True]
    worst_free = max(r["nz_free"] for r in play)
    check(any(r["nz_queued"] > 1000 for r in play),
             "the game plays audio (queued non-zero frames %s)" % [r["nz_queued"] for r in play])
    over = [r["over"] for r in play]
    check(sum(over) <= LIM_OVER_MAX,
          "the player's limiter holds the stream under -6 dBFS (samples over %d in the "
          "play rings %s, at most %d: attacks)" % (LIM_OVER, over, LIM_OVER_MAX))
    check(worst_free <= FREE_LAG,
             "during play the ring behind the consumer is silence (stale frames %s <= %d)"
             % ([r["nz_free"] for r in play], FREE_LAG))
    # round 5 (kernel 0011, docs/design.md §6.5): the player plays the one fixed
    # set-up, Speaker B at level 3, one mono stream at 44.1 kHz; the
    # driver programs the original system's set-up for it (
    # mono DMA word 0x0910xxxx, SYS+0x154 bit 14 clear on rung 0, FADE step
    # and volume 0x20 at level 3, the 44.1 kHz M/N word at SYS+0x478)
    st = stock_state(m)
    st["mn"] = rd32(m, SYS + 0x478)
    sc.log("set-up during play: %s" % st)
    op = m.find(r"frog2000: audio open sound=(\S+) level=(\d) cfg=(\S+) rate=(\d+) floor=(\d) "
                r"sel=(-?\d+) start=(-?\d+) health=(\d)")
    check(op is not None and op.group(1) == "speakerb" and op.group(2) == "3" and
          op.group(3) == "fixed" and op.group(4) == "44100" and op.group(6) == "0" and
          op.group(7) == "0" and op.group(8) == "1",
          "the fixed set-up: Speaker B, level 3, 44.1 kHz, prepared, health read (%s)"
          % (op.text if op else "no audio open marker"))
    check(st["dma"] is not None and st["dma"] & 0x0fff0000 == 0x09100000 and
          st["channels"] == 1, "Speaker B: the mono DMA word 0x0910xxxx (%s, channels=%s)"
          % (hx(st["dma"]), st["channels"]))
    check(st["sys154"] is not None and not st["sys154"] & 0x4000,
          "Speaker B rung 0: SYS+0x154 bit 14 clear (%s)" % hx(st["sys154"]))
    check(st["fade"] is not None and (st["fade"] >> 8) & 0xff == 0x20 and
          (st["fade"] >> 16) & 0xff == 0x20,
          "level 3: FADE step 0x20 and volume byte 0x20 (%s)" % hx(st["fade"]))
    check(st["mn"] == 0x0119000e, "44.1 kHz: SYS+0x478 M/N 0x0119000e (%s)" % hx(st["mn"]))

    pauses = []   # (guest_us at the press, guest_us at resume)

    def do_pause(tag):
        g0 = m.guest_us()
        mark = m.mark()
        m.chord(["start", "select"], hold_ms=150)
        C.wait_or_fail(m, C.M_PAUSE_OPEN, C.STEP_TIMEOUT, since=mark)
        C.wait_or_fail(m, C.M_PAUSE_DRAWN, C.STEP_TIMEOUT, since=mark)
        drop = m.find(M_DROP, since=mark)
        at = R.snap("drop-" + tag)
        check(drop is not None and drop.group(1) == "0", "%s: the player dropped the stream (%s)"
              % (tag, drop.text if drop else "no drop marker"))
        # normally the hard stop has already happened (see the docstring)
        check(at["queued_extent"] <= FADE_MAX,
                 "%s: with the menu up at most %d frames of audio are left ahead of the consumer "
                 "(<= %d: 2 ms + an 8 ms fade; %s)" % (tag, at["queued_extent"], FADE_MAX,
                 "hard-stopped" if at["consumer"] == at["producer"] == 0 and at["nz"] == 0
                 else "in the fade"))
        m.gsleep(0.5)
        r = R.snap("menu-" + tag)
        check(r["nz"] == 0, "%s: 0.5 s into the pause menu the DMA ring is all zero (%d non-zero)"
                 % (tag, r["nz"]))
        return g0

    def do_resume(g0):
        C.resume(sc, m)
        pauses.append((g0, m.guest_us()))
        m.gsleep(1.5)
        r = R.snap("resumed")
        check(r["nz_queued"] > 1000, "audio plays again after the resume (%d queued non-zero frames)"
                 % r["nz_queued"])
        check(r["nz_free"] <= FREE_LAG, "after the resume the played part of the ring is silence "
                 "(%d stale frames)" % r["nz_free"])

    # 1. pause, wait, resume
    g = do_pause("p1")
    m.gsleep(1.5)
    do_resume(g)
    # 2. pause, Save State (the menu stays), B
    g = do_pause("save")
    mark = C.pause_select(sc, m, 0)
    C.wait_or_fail(m, C.M_SAVE, C.STEP_TIMEOUT, since=mark)
    r = R.snap("saving")
    check(r["nz"] == 0, "during Save State the ring is all zero (%d)" % r["nz"])
    C.resume(sc, m)
    pauses.append((g, m.guest_us()))
    m.gsleep(1.5)
    # 3. pause, Load State
    g = do_pause("load")
    mark = C.pause_select(sc, m, 1)
    C.wait_or_fail(m, C.M_LOAD, C.STEP_TIMEOUT, since=mark)
    C.wait_or_fail(m, C.M_PAUSE_RESUME, C.STEP_TIMEOUT, since=mark)
    pauses.append((g, m.guest_us()))
    m.gsleep(1.5)
    r = R.snap("loaded")
    check(r["nz_free"] <= FREE_LAG, "after Load State the played part of the ring is silence (%d)"
             % r["nz_free"])
    # 4. quit
    g = do_pause("quit")
    mark = C.pause_select(sc, m, 2)
    C.wait_or_fail(m, C.M_QUIT, C.STEP_TIMEOUT, since=mark)
    ex = C.wait_or_fail(m, C.M_EXIT, C.STEP_TIMEOUT, since=mark)
    C.wait_or_fail(m, C.M_GAMES, C.STEP_TIMEOUT, since=ex.line.idx)
    m.gsleep(1.0)
    r = R.snap("launcher")
    check(r["nz"] == 0, "back in the launcher the DMA ring is all zero (%d)" % r["nz"])
    m.gsleep(1.0)
    m.close()

    # ---- the capture ----
    # The board model writes to the capture only while the amplifier is on
    # and SND0 runs, so the capture is the audible audio back to back: each
    # stop shows as the fade, the zeros the engine played until the hard
    # stop, then the next start.  A pause that left the stream running
    # (the old player) shows as zeros for the whole menu.
    x, rate = read_wav(wav)
    rep = open(os.path.join(sc.dir, "wav.txt"), "w")
    # stops of the pauses that resumed: zero runs inside the capture
    runs = [r for r in zero_runs(x, rate, STOP_MIN_S) if 0 < r[0] and r[1] < len(x)]
    # the quit: the player exits and the board model closes the capture
    # with the amplifier, anywhere in the fade (0-17 ms of its zeros kept)
    trail = [r for r in zero_runs(x, rate, 0.0) if r[1] == len(x) and r[0] > 0]
    tail_s = (trail[0][1] - trail[0][0]) / float(rate) if trail else 0.0
    rep.write("rate=%d seconds=%.3f zero runs >= %.0f ms inside the capture: %s; trailing zeros "
              "%.1f ms\n" % (rate, len(x) / float(rate), 1000 * STOP_MIN_S,
                             ["%.3f-%.3f" % (a / rate, b / rate) for a, b in runs], 1000 * tail_s))
    sc.log("capture: %.2f s; zero runs >= %.0f ms: %s; trailing zeros %.1f ms"
           % (len(x) / float(rate), 1000 * STOP_MIN_S,
              ["%.3f+%.3f" % (a / rate, (b - a) / rate) for a, b in runs], 1000 * tail_s))
    # A pause in which the cursor moved has its menu ticks between zeros
    # (docs/design.md 5 "Menu tick"): zero runs with one tick between them are one
    # stop.  Any other sound between two stops makes a stop of its own.
    tpls = menutick.templates(sc.dir, rate)
    stops = []       # [zero runs of one pause]
    for r in runs + [t for t in trail if tail_s >= STOP_MIN_S]:
        if stops and 0 < r[0] - stops[-1][-1][1] <= 0.022 * rate and \
                menutick.which(x[stops[-1][-1][1]:r[0]], tpls)[1] > 0.98:
            stops[-1].append(r)
        else:
            stops.append([r])
    quit_stop = stops.pop() if stops and stops[-1][-1][1] == len(x) else []
    ticks = [len(p) - 1 for p in stops]
    rep.write("menu ticks: %s, at the quit %d\n" % (ticks, len(quit_stop) - 1))
    check(len(stops) == len(pauses), "one stop per resumed pause in the capture (%d for %d pauses)"
             % (len(stops), len(pauses)))
    # the cursor's moves: none to Save State, one to Load State, two to Quit
    check(ticks == [0, 0, 1] and len(quit_stop) == 3, "one menu tick per move of the cursor, no other "
             "sound (%s, at the quit %d)" % (ticks, len(quit_stop) - 1))
    check(tail_s < 0.2, "quit: the stream is stopped, not left running dry (%.0f ms of trailing "
             "zeros)" % (1000 * tail_s))
    for i, p in enumerate(stops):
        a, b = p[0][0], p[-1][1]
        before = x[max(0, a - int(0.05 * rate)):a]
        tail = x[max(0, a - int(0.001 * rate)):a]
        after = x[b:b + int(0.3 * rate)]
        head = x[b:b + max(1, int(0.00025 * rate))]
        end_ratio = max((abs(v) for v in tail), default=0) / max(1.0, rms(before))
        start_ratio = max((abs(v) for v in head), default=0) / max(1.0, rms(after))
        longest = max(d - c for c, d in p) / float(rate)
        # after a tick the engine runs on, 2 s at most, for the next one
        limit = STOP_ZEROS_MAX + (2.0 if len(p) > 1 else 0.0)
        rep.write("stop %d: zeros %.3f-%.3f s (%.1f ms), end peak/rms50 %.3f (rms %.0f), "
                  "next start (0.25 ms) peak/rms300 %.3f (rms %.0f)\n"
                  % (i + 1, a / rate, b / rate, 1000.0 * (b - a) / rate, end_ratio, rms(before),
                     start_ratio, rms(after)))
        check(longest < limit, "stop %d: the stream is stopped in the menu "
              "(%.0f ms of played zeros < %.0f ms, not the whole menu)"
              % (i + 1, 1000.0 * longest, 1000.0 * limit))
        check(rms(before) > 200 and end_ratio < EDGE_MAX, "stop %d: the audio fades out (last 1 ms peak "
                 "%.2f x the rms %.0f of the 50 ms before)" % (i + 1, end_ratio, rms(before)))
        check(rms(after) > 50 and start_ratio < EDGE_MAX, "stop %d: the resumed audio ramps in "
                 "(first 0.25 ms peak %.2f x the rms %.0f of the 300 ms after)"
                 % (i + 1, start_ratio, rms(after)))
    rep.close()
    if fails:
        raise C.Fail("%d check(s) failed, first: %s" % (len(fails), fails[0]))
    return "pauses=%d free_lag=%d" % (len(pauses), worst_free)


if __name__ == "__main__":
    C.Scenario("s15-audio" + ("-" + FLAG if FLAG else ""),
               "no stale audio at pause/save/load/resume/quit").run(body)
