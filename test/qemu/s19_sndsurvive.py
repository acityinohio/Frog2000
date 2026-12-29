#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""s19_sndsurvive (gates G2, G3, G4, T-EQUIV): the sound driver
(os/patches/0007) against the board model's SND0, plain and hostile.

The exerciser (bench/audiotest.c in place of the launcher) plays a signal
that carries its own position, the way the player feeds a game's audio
(1 channel, 44100 Hz, 16384-frame buffer, never-stop threshold, primed to
176 ms, one video frame of audio every 1/60 s).  The model's capture says
what the speaker got: every missing, repeated or foreign frame, with the
amplifier's state.

Groups (--only GROUP... or CASE...; default all):

  ftp     fail towards playing: things that are not faults must not cost
          a repair.  A timer starved for 50 and 100 ms (interrupts off)
          with a small and with the player's lead under each of the three
          underrun behaviours the hardware might have; consumer reads torn
          one in 7 and one in 50; a game at 90 % speed; a 2 s stall.
          Expected: reinit=0 rungup=0, the amplifier switched on once, no
          signal frame lost or repeated.
  plain   every configuration, each underrun behaviour: the signal arrives
          complete.
  fault   every configuration under every hostile variant: at most 200 ms
          of signal missing per fault (a stuck engine: 400 ms), nothing
          foreign with the amplifier on, at most one re-initialisation per
          second, the expected rung and state, the event in `health`, no
          EPIPE, no write blocked over 50 ms.
  last    the last rung: Classic under frozen-at-ms and garbage-start ends
          PASSIVE or NULL, never NULL while the consumer advances in the
          ring; all-dead: the game loop runs at speed, at most 3 retries,
          amplifier-on time 0.
  quiet   G4: open/prepare/close without START, DROP before START and in
          STARTING, a configuration switch: the start bits never set, the
          amplifier off (within 40 ms where it was on).
  regs    G3: after a start in Standard on the device's boot values the
          registers equal the stock firmware's steady state; the same
          after dirty predecessors; DAC byte 0 never written (the Earlier
          card excepted); a clean-boot Classic never writes T07.
  late    an engine that starts 100 ms to 1.2 s late plays (the last rung
          after watching 1 s), costs no rung and no later game's rung; a
          cursor that lags a wrap by 1 ms; a clock 5 % slow; every start
          out of the ring; a sticky freeze cured on its own rung across a
          pause (model variants vlag, vwrap, vrate, vstart).
  readout a readout that freezes while the engine plays on is repaired
          (each underrun behaviour, each card), never with stale ring
          audio heard; an odd start is never heard; a consumer that
          steps back or a readout that trails is not a played ring; a
          half-speed game is not a stuck engine; a consumer that turns
          odd is muted and repaired; an engine stopped with bit 16
          dropped is repaired, never refilled over (vrdstuck, vback,
          vrdlag, vodd, vdead16).
  r4      a clock 70 % slow never verified, a
          consumer turning odd 150 ms into every start re-initialised at
          most once a second, a readout in 128-unit steps verified, an
          interrupt storm capped (vrate, vodd, vquant, virqstorm); the
          Earlier card under the same clock and odd consumer plays on
          passive, never repaired.

The Earlier card is passive from its first start in every group (as the
earlier cards ran: unverified start, the amplifier on while the consumer
is in the ring, no repair, no rung, no null sink); its cases expect
state=passive and reinit=0 wherever the others expect a repair.
  equiv   T-EQUIV: the Earlier card's (and the GB300's) registers after
          probe, prepare, start, stop and close, and the set of registers
          it changes, are those of frog2k-linux's own sound driver, which
          those cards ran; Classic the same except the DAC word.  That
          driver is in the sync image (see s18_sndmodel), run with
          `sync_mode` 0.  Meant to differ: T07 is driven high from probe on
          (port T OUT/DIR bit 7), and DAC byte 0 is written with the value
          found at probe, where frog2k-linux's writes back what it reads.
  xrun    an application with the default stop threshold: EPIPE, PREPARE
          and START again work and stay clean.
  stop    the two things kept from the earlier cards, on the new ring: the
          soft stop (DROP while playing: about 2 ms as they are, 8 ms faded
          to zero with the amplifier on, then nothing) in speaker (the
          card's set-up) and classic, and the silence gate (every rung, a 3 s hold): a 700 ms silence keeps the amplifier on, a
          4 s one switches it off 3 s after the last loud frame has played
          and on again before the next one plays.

In every group: no clock or DAC register is written while the engine
runs, the producer never moves backwards (on the Earlier card at most once
per consumer jump: it adopts the consumer where it lands), no sample from
outside the ring.  On the fallback image (HZ 250, no high-resolution
timers) the noclear cases of the supervised configurations allow a second
re-initialisation and 60 ms missing.

Everything here is about the MODEL.  A pass says the driver does what
docs/design.md 6.5 says against the behaviours written into the model, not
that the console plays.

Needs: QEMU from tools/qemu-sf2000/build.sh, the boot image under test, the
exerciser; equiv also the sync image ($FROG2000_SND_SYNC_ASD, default
$OUT/os/test/snd-sync/bisrv.asd; os/build.sh --without-patch=0007
--extra-patch=test/qemu/snd_syncmode.patch --placeholder --name=snd-sync).
Without it the other groups run, and the scenario then says SKIP.
"""
import argparse
import os
import re

import numpy as np

import common as C
import sndcheck as S

SOUNDS = ["standard", "stereo", "speakerb", "classic", "earlier"]
RATE = 44100
# the fallback image: FROG2000_ASD under a "fallback" directory, or S19_FALLBACK=1
FALLBACK = os.environ.get("S19_FALLBACK",
                          "1" if "/fallback/" in os.path.abspath(C.ASD) else "0") == "1"


class Case:
    """One stream: open, prime, start, body, health, stop, close."""

    def __init__(self, name, body, sound="standard", variant="none", rate=RATE, ch=1,
                 prime=176, opts="16384 boundary", pre=(), **exp):
        self.name, self.body, self.sound, self.variant = name, list(body), sound, variant
        self.rate, self.ch, self.prime, self.opts, self.pre = rate, ch, prime, opts, list(pre)
        self.exp = exp

    def script(self):
        n = self.name
        # the driver fades the edges of a top-up, which rewrites the
        # signal these cases read frame by frame: off here (test latch
        # only), the fade has its own cases in s18_sndmodel
        return (["model none"] + self.pre + ["model " + self.variant, "sound " + self.sound, "soft 0"] +
                ["open %d %d %s" % (self.rate, self.ch, self.opts),
                 "prime %d" % self.prime, "mark %s.a" % n, "start"] + self.body +
                ["delay", "mark %s.b" % n, "health", "stat", "delay", "regs", "drop", "sleep 60", "mark %s.c" % n,
                 "close", "sleep 30", "mark %s.d" % n, "model none"])


def ev(cap, word, a, b):
    t0, t1 = cap.marks[a]["t"], cap.marks[b]["t"]
    return [(t, rest) for t, w, rest in cap.events if w == word and t0 <= t < t1]


class Result:
    def __init__(self, case, run):
        c = run.cap
        n = case.name
        self.case = case
        # the exerciser's lines of this case
        i0 = run.lines.index("mark %s.a" % n)
        i1 = run.lines.index("mark %s.d" % n)
        self.lines = run.lines[i0:i1]
        hl = [ln.split(" ", 1)[1] for ln in self.lines if ln.startswith("health[")]
        self.h = S.kv(" ".join(hl))
        self.st = S.kv([ln for ln in self.lines if ln.startswith("stat ")][-1])
        self.delays = [int(S.kv(ln)["ms"]) for ln in self.lines if ln.startswith("delay ")]
        # the delay the application was told just before mark b, in frames
        ib = self.lines.index("mark %s.b" % n)
        self.delay_b = (int(S.kv(self.lines[ib - 1])["frames"])
                        if ib and self.lines[ib - 1].startswith("delay ") else None)
        self.sig = c.signal(c.off(n + ".a"), c.off(n + ".b"))
        self.d = {k: c.dstat(n + ".a", n + ".c", k) for k in (
            "garbage", "esc", "esc_amp", "unpub_nz", "order", "starts", "resets", "und",
            "wr_dac0_run", "wr_dac0_stop", "wr_dac_run", "wr_clk_run", "wr_engcfg_run",
            "amp_unverified", "amp_edges", "amp_run_ms", "amp_stop_ms", "amp_idle_ms", "run_ms")}
        self.amp = [w for _, w in c.amp_edges(c.marks[n + ".a"]["t"], c.marks[n + ".b"]["t"])]
        self.dur_ms = (c.marks[n + ".b"]["t"] - c.marks[n + ".a"]["t"]) / 1000.0
        self.missing_ms = self.sig["skipped"] * 1000.0 / case.rate
        self.stats_c = c.marks[n + ".c"]["stats"]
        self.regs_b = c.marks[n + ".b"]["regs"]
        self.cap = c
        self.run = run

    def line(self):
        s, h = self.sig, self.h
        return ("%-22s %-8s %-28s rung=%s state=%s reinit=%s rungup=%s | data=%d skip=%.0fms rep=%d "
                "zero=%.0fms out=%.0fms garb=%d | und=%s resync=%s jump=%s torn=%s tu_max=%s late=%s "
                "last=%s | amp=%s wmax=%sus epipe=%s delay=%s") % (
            self.case.name, self.case.sound, self.case.variant, h.get("rung"), h.get("state"),
            h.get("reinit"), h.get("rungup"), s["data"], self.missing_ms, s["repeats"],
            s["zero_run_ms"], s["outage_ms"], s["garbage"], h.get("hw_und"), h.get("resync"),
            h.get("jump"), h.get("torn"), h.get("tu_max"), h.get("late_max"), h.get("last"),
            "".join("1" if x == "on" else "0" for x in self.amp), self.st.get("wmax_us"),
            self.st.get("epipe"), "/".join(str(x) for x in self.delays)) + (
                " derr=%.0fms" % self.delay_err if hasattr(self, "delay_err") else "")


def judge(r):
    """Failures of one case against its expectations (list of strings)."""
    e, h, s, d = r.case.exp, r.h, r.sig, r.d
    bad = []

    def want(cond, text):
        if not cond:
            bad.append(text)

    if "reinit" not in h or "state" not in h:
        # not this driver (a kernel without os/patches/0007 has no `health`)
        return ["the kernel under test has no snd_sf2000 `health` line (%r): not our sound driver" % (h,)]
    # always
    want(d["wr_clk_run"] == 0 and d["wr_dac_run"] == 0 and d["wr_dac0_run"] == 0 and d["wr_engcfg_run"] == 0,
         "a clock, DAC or engine set-up register written while the engine runs (%s)" % d)
    want(d["order"] <= e.get("order_max", 0), "the producer moved backwards %d times" % d["order"])
    # (the Earlier card starts unverified by design: the earlier cards did)
    want(d["amp_unverified"] == 0 or r.case.sound == "earlier", "amplifier switched on before a verified start")
    want(d["wr_dac0_run"] + d["wr_dac0_stop"] == 0 or r.case.sound == "earlier",
         "DAC byte 0 written")
    want(int(r.st.get("epipe", 0)) == e.get("epipe", 0), "EPIPE %s" % r.st.get("epipe"))
    want(int(r.st.get("err", 0)) == 0, "write errors %s" % r.st.get("err"))
    want(int(r.st.get("wmax_us", 0)) <= e.get("wmax_us", 50000), "a write blocked %s us" % r.st.get("wmax_us"))
    want(s["garbage"] <= e.get("garbage", 0), "%d foreign frames with the amplifier on" % s["garbage"])
    # the pointer is true: the delay the application is told is the number
    # of frames written and not yet rendered (the signal carries its index)
    if h.get("state") == "running" and r.delay_b is not None and s["last"] is not None and "signal" in r.st:
        # (known modulo the signal's period, 16000 frames: an error of a
        # whole period, 363 ms at 44.1 kHz, would not be seen)
        true = (int(r.st["signal"]) - 1 - s["last"]) % S.SIG_MOD
        err = ((r.delay_b - true + S.SIG_MOD // 2) % S.SIG_MOD - S.SIG_MOD // 2) * 1000.0 / r.case.rate
        r.delay_err = err
        want(abs(err) <= e.get("delay_err_ms", 25),
             "the delay reported (%d frames) is %.0f ms off the frames written and not rendered (%d)" % (
                 r.delay_b, err, true))
    want(d["esc_amp"] <= e.get("esc_amp", 0), "%d frames from outside the ring with the amplifier on" % d["esc_amp"])
    for k in ("reinit", "rungup", "rung", "state", "passive"):
        if k in e:
            v = e[k]
            got = h.get(k)
            ok = got in v if isinstance(v, (tuple, list)) else got == str(v)
            want(ok, "%s=%s, expected %s" % (k, got, v))
    if "reinit_max" in e:
        want(int(h["reinit"]) <= e["reinit_max"], "reinit=%s > %d" % (h["reinit"], e["reinit_max"]))
    if "reinit_min" in e:
        want(int(h["reinit"]) >= e["reinit_min"], "reinit=%s < %d" % (h["reinit"], e["reinit_min"]))
    # at most one re-initialisation of a stream that played per second; a
    # start that failed (amplifier off) is retried in widening windows
    # instead (60, 250, 1000 ms a rung: at most 3 a rung, the last chance
    # and the null sink's retries)
    sre = int(h.get("sreinit", 0))
    want(int(h["reinit"]) - sre <= r.dur_ms / 1000.0 + 1 or e.get("reinit_any"),
         "more than one re-initialisation per second (%d in %.1f s, besides %d after failed starts)" % (
             int(h["reinit"]) - sre, r.dur_ms / 1000.0, sre))
    want(sre <= 3 * (int(h["rungup"]) + 1) + 4, "%d re-initialisations after failed starts with %s rung changes" % (
        sre, h["rungup"]))
    if "missing_ms" in e:
        want(r.missing_ms <= e["missing_ms"], "%.0f ms of signal missing (limit %d)" % (r.missing_ms, e["missing_ms"]))
    if "outage_ms" in e:
        want(s["outage_ms"] <= e["outage_ms"] + 1.0, "%.0f ms without audible signal (limit %d)" % (
            s["outage_ms"], e["outage_ms"]))
    if "zero_run_ms" in e:
        want(s["zero_run_ms"] <= e["zero_run_ms"] + 1.0, "zero run %.0f ms (limit %d)" % (s["zero_run_ms"], e["zero_run_ms"]))
    if "repeats" in e:
        want(s["repeats"] <= e["repeats"], "%d repeats" % s["repeats"])
    if "data_min" in e:
        want(s["data"] >= e["data_min"], "only %d signal frames rendered (want %d)" % (s["data"], e["data_min"]))
    if "amp" in e:
        want("".join("1" if x == "on" else "0" for x in r.amp) == e["amp"],
             "amplifier edges %s, expected %s" % (r.amp, e["amp"]))
    if "amp_ms_max" in e:
        want(d["amp_run_ms"] + d["amp_stop_ms"] + d["amp_idle_ms"] <= e["amp_ms_max"],
             "amplifier on for %d ms" % (d["amp_run_ms"] + d["amp_stop_ms"] + d["amp_idle_ms"]))
    for k in ("hw_und", "resync", "jump", "torn", "esc", "stuck", "pub_bad", "rate_bad"):
        if k + "_min" in e:
            want(int(h[k]) >= e[k + "_min"], "%s=%s, expected at least %d" % (k, h[k], e[k + "_min"]))
        if k + "_max" in e:
            want(int(h[k]) <= e[k + "_max"], "%s=%s, expected at most %d" % (k, h[k], e[k + "_max"]))
    if "late_min" in e:
        # the supervisor measures its intervals: a starved timer is seen
        # as one long interval, not as a consumer that jumped
        want(int(h["late_max"]) >= e["late_min"], "late_max=%s ms, expected at least %d" % (h["late_max"], e["late_min"]))
    if "tu_max" in e:
        want(int(h["tu_max"]) <= e["tu_max"], "tu_max=%s ms (limit %d)" % (h["tu_max"], e["tu_max"]))
    if "last" in e:
        want(re.match(e["last"], h.get("last", "")), "last=%s, expected %s" % (h.get("last"), e["last"]))
    if "check" in e:
        msg = e["check"](r)
        want(not msg, msg)
    return bad


# ---- the cases ---------------------------------------------------------------

CLEAN = dict(reinit=0, rungup=0, rung=0, state="running", missing_ms=0, repeats=0, amp="1")
# the Earlier card, whatever the engine does: passive, never repaired, never
# a rung or a null sink, the game never held (the default write limit)
PASSIVE = dict(reinit=0, rungup=0, rung=0, state="passive", passive=0)


def ftp_cases():
    out = []
    for und in ("hold-drop", "hold-keep", "cycle"):
        for ms in (50, 100):
            # the player's lead: 176 ms queued, the ring never runs dry
            out.append(Case("spin%d-%s" % (ms, und), ["play 700"] + ["spin %d" % ms, "play 400"] * 4,
                            variant="underrun=" + und, zero_run_ms=0, jump_max=0, late_min=ms - 15, **CLEAN))
            # a small lead: the hardware reaches the producer while the
            # timer is starved
            out.append(Case("dry%d-%s" % (ms, und), ["play 700"] + ["spin %d" % ms, "play 400"] * 4,
                            variant="underrun=" + und, prime=45, zero_run_ms=ms + 60, **CLEAN))
    out.append(Case("torn7", ["play 4000"], variant="torn-read=7", zero_run_ms=0, torn_min=10, **CLEAN))
    out.append(Case("torn50", ["play 4000"], variant="torn-read=50", zero_run_ms=0, torn_min=2, **CLEAN))
    out.append(Case("slow90", ["play 6000 90"], zero_run_ms=40, tu_max=40, **CLEAN))
    # a 2 s stall, then the player's refill to its target
    out.append(Case("stall2s", ["play 1500", "delay", "stall 2000", "burst 176", "play 3000"], tu_max=40,
                    check=delay_back, **CLEAN))
    return out


def delay_back(r):
    """After a 2 s stall and a refill the delay is back within 15 ms of
    what it was (the zeros the driver played meanwhile do not pile up)."""
    if len(r.delays) < 2:
        return "no delay readings"
    if abs(r.delays[-1] - r.delays[0]) > 15:
        return "delay %d ms after the stall, %d ms before" % (r.delays[-1], r.delays[0])
    return None


def plain_cases():
    out = []
    for snd in SOUNDS:
        for und in ("hold-drop", "hold-keep", "cycle"):
            out.append(Case("plain-%s-%s" % (snd, und), ["play 3000"], sound=snd, variant="underrun=" + und,
                            zero_run_ms=0, data_min=120000,
                            **(dict(CLEAN, state="passive") if snd == "earlier" else CLEAN)))
    # what else an application may open
    out.append(Case("plain-2ch", ["play 2000"], ch=2, zero_run_ms=0, **CLEAN))
    out.append(Case("plain-stereo-2ch", ["play 2000"], sound="stereo", ch=2, zero_run_ms=0, **CLEAN))
    for rate in (22050, 32000, 48000):
        out.append(Case("plain-%d" % rate, ["play 2000"], rate=rate, zero_run_ms=0, **CLEAN))
        out.append(Case("plain-classic-%d" % rate, ["play 2000"], sound="classic", rate=rate, zero_run_ms=0,
                        **CLEAN))
    return out


def fault_cases(sounds=SOUNDS):
    """Every configuration under every hostile variant."""
    out = []
    for snd in sounds:
        ladder = snd in ("standard", "stereo", "speakerb")

        def add(tag, variant, body, prime=176, **exp):
            exp.setdefault("garbage", 0)
            if snd == "earlier":
                # passive: nothing is repaired, so what the fault leaves
                # plays (lost, repeated or ring frames) as on the earlier
                # cards; the amplifier is still off within one interval of
                # a consumer seen outside the ring
                # a consumer that jumps is adopted
                # where it lands: one backward producer move per jump; a
                # restart whose cursors survive must still play once the
                # stream is adopted (data_min: following only forward
                # jumps left it at 22063 of about 128000 frames)
                exp = dict(PASSIVE, garbage=10 ** 9, esc_amp=RATE * 12 // 1000,
                           wmax_us=exp.get("wmax_us", 50000))
                if variant.startswith("jump-at-ms"):
                    exp["order_max"] = 1
                if tag == "noclear":
                    exp["data_min"] = 100000
            elif FALLBACK and tag == "noclear":
                # the fallback image (HZ 250, no high-resolution timers):
                # the restart with surviving cursors takes a second
                # re-initialisation and about 52 ms
                exp.update(reinit_max=2, missing_ms=60)
            out.append(Case("%s-%s" % (tag, snd), body, sound=snd, variant=variant, prime=prime, **exp))

        # a consumer seen out of the ring mutes at once; "at once" is the
        # supervisor's interval (10 ms) plus a block
        tick = RATE * 12 // 1000

        soft = dict(reinit=0, rungup=0, rung=0, state="running", missing_ms=0, repeats=0, amp="1")
        # a start on a garbage consumer: once, twice in a row
        add("gstart1", "garbage-start=1", ["play 3000"], reinit=1, rungup=0, rung=0, state="running",
            missing_ms=200, outage_ms=0, amp="1")
        # (a rung is left after its third failed start: windows of 60,
        # 250 and 1000 ms)
        add("gstart2", "garbage-start=2", ["play 3000"], reinit=2, rungup=0, rung=0, state="running",
            missing_ms=400, outage_ms=0, amp="1")
        add("gstart3", "garbage-start=3", ["play 3000"], reinit=3, rungup=1 if ladder else 0,
            rung=1 if ladder else 0, state="running", missing_ms=400, outage_ms=0, amp="1")
        add("gstart1-linear", "garbage-start=1+escape=linear", ["play 3000"], reinit=1, rungup=0,
            state="running", missing_ms=200, amp="1")
        add("noirq", "no-irq", ["play 3000"], zero_run_ms=0, **soft)
        # the engine stops once, 1.5 s into the stream
        add("frozen", "frozen-at-ms=1500", ["play 2900"], reinit=1, rungup=0, rung=0, state="running",
            missing_ms=400, outage_ms=400, stuck_min=1, amp="101")
        # the cursors survive stop, +0x34 and the reset pulse
        add("noclear", "reset-noclear", ["play 700", "drop", "prepare", "prime 176", "start", "play 2500"],
            rungup=0, rung=0, state="running", missing_ms=0, reinit_max=1, repeats=1)
        add("pubdrop5", "pub-drop=5", ["play 3000"], pub_bad_min=5, zero_run_ms=0, **soft)
        add("bit16drop", "bit16-drop=300", ["play 3000"], hw_und_min=5, zero_run_ms=40, **soft)
        # the consumer jumps: forward inside what is queued (the skipped
        # frames are lost); 40 ms and 105 ms past the producer (these two
        # with a short queue: the ring holds 186 ms and with the player's
        # 176 ms in it there is no such room; what was queued is skipped);
        # out of the ring
        for kind, prime, exp in (
                ("in", 176, dict(soft, missing_ms=45, jump_min=1)),
                ("free", 45, dict(soft, missing_ms=150, resync_min=1, zero_run_ms=80)),
                # (105 ms past the producer is, in this ring, at most 40 ms
                # before what is queued: the consumer is back in it before
                # the fault is confirmed, or it is confirmed and repaired;
                # up to one interval of sound is heard twice)
                ("far", 5, dict(reinit_max=1, rungup=0, rung=0, state="running", missing_ms=200,
                                outage_ms=200, garbage=tick)),
                ("out", 176, dict(reinit=1, rungup=0, rung=0, state="running", missing_ms=200,
                                  outage_ms=200, esc_min=1, garbage=tick, esc_amp=tick, amp="101")),
                ("odd", 176, dict(reinit=1, rungup=0, rung=0, state="running", missing_ms=200,
                                  outage_ms=200, esc_min=1, garbage=tick, esc_amp=tick, amp="101"))):
            add("jump-" + kind, "jump-at-ms=1500+jump-kind=" + kind, ["play 2900"], prime=prime, **exp)
        if ladder:
            # the stock clock scheme does not clock: bit 14 is the next rung
            add("clkdead", "stockclk=dead", ["play 3000"], reinit=3, rungup=1, rung=1, state="running",
                missing_ms=400, outage_ms=0, amp="1")
            # ... or clocks 30 % slow: the classic clocks
            # (the game is held to the engine's 70 % until the rate is
            # found wrong, two 2 s windows: nothing is dropped)
            add("clkslow", "stockclk=slow30", ["play 7000"], rungup=1, rung=2, state="running",
                missing_ms=200, outage_ms=400, rate_bad_min=1, amp="101", wmax_us=70000)
        else:
            add("clkdead", "stockclk=dead", ["play 3000"], zero_run_ms=0, **soft)
            add("clkslow", "stockclk=slow30", ["play 3000"], zero_run_ms=0, **soft)
    return out


def stream(sound, ms=500, rate=RATE, variant=None):
    """Script lines of a whole stream played before the one under test."""
    return ((["model " + variant] if variant else []) +
            ["sound " + sound, "open %d 1 16384 boundary" % rate, "prime 176", "start",
             "play %d" % ms, "drop", "sleep 60", "close", "sleep 30"])


def last_cases():
    """The last rung, and the null sink."""
    out = []

    def null_ok(r):
        # a null sink: the engine is not consuming, the amplifier is off,
        # the game went on at speed
        st = r.cap.marks[r.case.name + ".b"]["stats"]
        if r.h.get("state") == "null" and (st["amp"] != "0" or st["armed"] != "0"):
            return "null sink with the engine armed or the amplifier on (%s/%s)" % (st["armed"], st["amp"])
        want = r.dur_ms * r.case.rate / 1000.0
        if int(r.st["frames"]) < 0.97 * want:
            return "the game was held: %s frames written in %.1f s" % (r.st["frames"], r.dur_ms / 1000.0)
        return None

    def starts(lim, after_ms):
        def f(r):
            n = r.case.name
            t0 = r.cap.marks[n + ".a"]["t"] + after_ms * 1000
            late = [t for t, _ in ev(r.cap, "start", n + ".a", n + ".b") if t >= t0]
            if len(late) > lim:
                return "%d engine starts later than %d ms into the stream (limit %d)" % (len(late), after_ms, lim)
            return null_ok(r)
        return f

    for snd in ("standard", "classic"):
        # nothing clocks, whatever is programmed: every rung (three start
        # windows each, 1.31 s), the 1 s watch and the last chance, then
        # the null sink at about 5.9 s; retries 2 s and 8 s later (and 32 s)
        out.append(Case("alldead-" + snd, ["play 12000"], sound=snd, variant="all-dead", state="null",
                        amp="", amp_ms_max=0, reinit_any=True, check=starts(3, 6000)))
    # the Earlier card: passive, as the earlier cards ran (the engine is
    # started once and never retried; the game goes on by the clock)
    out.append(Case("alldead-earlier", ["play 12000"], sound="earlier", variant="all-dead", check=null_ok,
                    garbage=10 ** 9, **PASSIVE))
    for snd in ("earlier",):
        out.append(Case("frozen-last-" + snd, ["play 6000"], sound=snd, variant="frozen-at-ms=700",
                        garbage=10 ** 9, check=null_ok, **PASSIVE))
        # every start on a garbage consumer: the first reading mutes, so
        # the amplifier is never switched on (amp="")
        out.append(Case("gstart-last-" + snd, ["play 5000"], sound=snd, variant="garbage-start=99",
                        garbage=10 ** 9, esc_amp=RATE * 12 // 1000, amp="", check=null_ok, **PASSIVE))
        out.append(Case("passive-" + snd, ["play 6000"], sound=snd, variant="pub-drop=1+underrun=cycle",
                        garbage=10 ** 9, check=null_ok, **PASSIVE))
    for snd in ("classic",):
        # the engine stops 0.7 s into every start: repairs, then the last
        # chance (clock family away and back), then the null sink
        out.append(Case("frozen-last-" + snd, ["play 6000"], sound=snd, variant="frozen-at-ms=700",
                        state=("null", "running", "starting", "repair"), reinit_any=True, check=null_ok))
        # every start on a garbage consumer
        out.append(Case("gstart-last-" + snd, ["play 5000"], sound=snd, variant="garbage-start=99",
                        state="null", amp="", amp_ms_max=0, reinit_any=True, check=null_ok))
        # the producer never arrives and the hardware runs round the ring:
        # advancing, in the ring, unrepairable: passive, as the earlier
        # cards ran (what plays then is the ring's, hence the allowance)
        out.append(Case("passive-" + snd, ["play 6000"], sound=snd, variant="pub-drop=1+underrun=cycle",
                        state="passive", passive=1, reinit_any=True, garbage=10 ** 9, check=null_ok))
    # the same from Standard: down the ladder first
    # (the freeze cure follows each stuck consumer and returns to the
    # family the stream played in: the stream plays between freezes; a
    # freeze every 0.7 s leaves the delay up to a lead off when the
    # stream ends just after a restart)
    out.append(Case("frozen-sticky-standard", ["play 6000"], variant="frozen-at-ms=700+frozen-sticky",
                    state=("running", "starting", "passive"), stuck_min=1, data_min=44100 * 3,
                    # 120, not 60: when the stream's end falls just behind a
                    # restart the lead is still being made up (105 ms seen, 1
                    # run in 3; a set-up of the tests, never the card's)
                    repeats=10, delay_err_ms=120, reinit_any=True, check=null_ok))
    out.append(Case("gstart-last-standard", ["play 5000"], variant="garbage-start=99", rung=2, state="null",
                    amp="", amp_ms_max=0, reinit_any=True, check=null_ok))
    return out


def xrun_cases():
    out = []
    for snd in ("standard", "classic"):
        # the default stop threshold: the queue runs out in the stall, the
        # next write gets EPIPE, the application prepares and starts again
        out.append(Case("xrun-" + snd, ["play 1000", "stall 600", "play 2000"], sound=snd, opts="16384",
                        epipe=1, reinit=0, rungup=0, state="running", garbage=0, amp="101"))
    return out


# How the original system has the registers while a game plays, in the model's register dump: the words of the
# Standard column.  FADE with level 6 (0xdb, stock's game volume).
STOCK_PLAYING = {
    "pll": "08182080", "gate": "00000400", "c470": "0021001a", "mn": "0119000e", "div": "30303006",
    "dac": "42000383", "c50": "f4048010", "c54": "80000000", "c58": "00110000", "fade": "dbdb2000",
    "c3c": "0000ffc0", "dma": "09100400", "c4c": "00000000", "c214": "00a8c802",
}
# words of the dump that differ between runs for other reasons
LIVE = ("base", "c08", "c0c", "c5c")


def t07(st):
    return st["t07"]


def regs_cases():
    """G3: conformance on boot values, and the same state after dirty
    predecessors."""
    out = []

    def conform(r):
        bad = ["%s=%s (stock %s)" % (k, r.regs_b.get(k), v) for k, v in STOCK_PLAYING.items()
               if r.regs_b.get(k) != v]
        st = r.cap.marks[r.case.name + ".b"]["stats"]
        if t07(st) != "gpio/out/low":
            bad.append("T07 %s (stock gpio/out/low)" % t07(st))
        if st["r07"] != "out/low" or st["amp"] != "1":      # the enable is active low
            bad.append("amplifier pin R07 %s amp=%s" % (st["r07"], st["amp"]))
        if st["dac0_written"] != "0":
            bad.append("DAC byte 0 written")
        return "; ".join(bad) or None

    def dirty0(r):
        msg = conform(r)
        if msg and msg != "DAC byte 0 written":
            # the Earlier card's DAC write cannot be undone: byte 0 excepted
            msg = "; ".join(x for x in msg.split("; ") if x != "DAC byte 0 written" and
                            not x.startswith("dac=")) or None
            if r.regs_b.get("dac", "")[:6] != STOCK_PLAYING["dac"][:6]:
                msg = (msg + "; " if msg else "") + "DAC bytes 1-3 %s" % r.regs_b.get("dac")
        elif msg:
            msg = None
        if r.h.get("dac0_dirty") != "1":
            msg = (msg + "; " if msg else "") + "dac0_dirty=%s after the Earlier card" % r.h.get("dac0_dirty")
        return msg

    std = dict(reinit=0, rungup=0, rung=0, state="running", missing_ms=0)
    out.append(Case("regs-clean", ["play 800"], pre=["level 6"], check=conform, amp="1", **std))
    out.append(Case("regs-after-classic", ["play 800"], pre=["level 6"] + stream("classic"), check=conform, **std))
    # registers of the table as another firmware could have left them
    # (stock's +0x4c upper half; the earlier cards' clock words, bit clock,
    # FADE step and SYS+0x154 bit 14; +0x54/+0x58/+0x3c at other values):
    # written by the test tool before the stream, all back at stock's
    foreign = ["poke 1880a04c 005a0000", "poke 1880a054 00000000", "poke 1880a058 00100000",
               "poke 1880a03c 0000ff40", "poke 1880a090 0c0cff01", "poke 1880a050 f4048000",
               "poke 18800154 00004000", "poke 18800478 011c000d", "poke 1880014c 30306006",
               "poke 18800148 0c000120"]
    out.append(Case("regs-after-foreign", ["play 800"], pre=["level 6"] + foreign, check=conform, **std))
    out.append(Case("regs-after-classic32", ["play 800"], pre=["level 6"] + stream("classic", rate=32000),
                    check=conform, **std))
    out.append(Case("regs-after-speakerb", ["play 800"], pre=["level 6"] + stream("speakerb"), check=conform,
                    **std))
    out.append(Case("regs-after-stereo", ["play 800"], pre=["level 6"] + stream("stereo"), check=conform, **std))
    # Standard on rung 1 (the stock clock scheme dead), then Standard
    out.append(Case("regs-after-rung1", ["play 800"],
                    pre=["level 6"] + stream("standard", 800, variant="stockclk=dead"), check=conform, **std))
    # Standard down the ladder to Classic (30 % slow), then Standard
    out.append(Case("regs-after-ladder", ["play 800"],
                    pre=["level 6"] + stream("standard", 6000, variant="stockclk=slow30"), check=conform, **std))
    out.append(Case("regs-after-earlier", ["play 800"], pre=["level 6"] + stream("earlier"), check=dirty0, **std))

    # a clean-boot Classic leaves T07 as the probe set it (output
    # high on every boot; the stream writes it no more), and
    # no configuration but the Earlier card writes DAC byte 0
    def t07_untouched(r):
        a = r.cap.marks[r.case.name + ".a"]["stats"]
        st = r.cap.marks[r.case.name + ".c"]["stats"]
        if st["t07_writes"] != a["t07_writes"] or t07(st) != "gpio/out/high":
            return "T07 written %s times in the stream (now %s)" % (
                int(st["t07_writes"]) - int(a["t07_writes"]), t07(st))
        return None
    out.append(Case("regs-classic-t07", ["play 800"], sound="classic", check=t07_untouched, reinit=0))

    def t07_high(r):
        st = r.cap.marks[r.case.name + ".b"]["stats"]
        return None if t07(st) == "gpio/out/high" else "T07 %s (Speaker B: gpio/out/high)" % t07(st)
    out.append(Case("regs-speakerb-t07", ["play 800"], sound="speakerb", check=t07_high, reinit=0))
    return out


C04, C50 = 0x1880a004, 0x1880a050


def quiet(sc, asd, only):
    """G4: the states in which nothing may sound."""
    bad = []
    script = ["qemu 1", "boot"]
    for snd in SOUNDS:
        o = "open %d 1 16384 boundary" % RATE
        script += ["model none", "sound " + snd, "mark q1-%s.a" % snd,
                   # open, hw_params, prepare, close: no START
                   o, "sleep 100", "prepare", "sleep 100", "close", "sleep 60", "mark q1-%s.b" % snd,
                   # primed (a resume), then DROP before START
                   o, "prime 176", "sleep 50", "drop", "sleep 60", "mark q2-%s.b" % snd,
                   # DROP while the start is being verified
                   "prepare", "prime 176", "start", "mark q3-%s.s" % snd, "drop", "sleep 60",
                   "mark q3-%s.b" % snd,
                   # playing, then DROP (pause; the sound picker's switch)
                   "prepare", "prime 176", "start", "play 600", "mark q4-%s.s" % snd, "drop", "sleep 60",
                   "mark q4-%s.b" % snd, "close", "sleep 40", "mark q4-%s.d" % snd]
    script += ["halt"]
    r = S.Run(os.path.join(sc.dir, "quiet"), script, asd, timeout=300.0).go()
    c = r.cap
    if c is None:
        raise C.Fail("quiet: no capture from the model")

    def t(mark):
        return c.marks[mark]["t"]

    def starts_in(a, b):
        return [(tt, a_) for tt, _sz, a_, v, _old, _run in c.writes
                if t(a) <= tt < t(b) and ((a_ == C04 and v & (1 << 16)) or (a_ == C50 and v & (1 << 29)))]

    def stopped_by(a, b):
        """ms after mark a at which the run bit was cleared (None: not)."""
        for tt, _sz, a_, v, old, _run in c.writes:
            if t(a) <= tt < t(b) and a_ == C50 and old & (1 << 29) and not v & (1 << 29):
                return (tt - t(a)) / 1000.0
        return None

    for snd in SOUNDS:
        q = lambda k: "q%s-%s.%s" % (k[0], snd, k[2])       # noqa: E731
        for name, a, b in (("no START", q("1.a"), q("1.b")), ("DROP before START", q("1.b"), q("2.b"))):
            n = len(starts_in(a, b))
            amp_ms = sum(c.dstat(a, b, k) for k in ("amp_run_ms", "amp_stop_ms", "amp_idle_ms"))
            ok = n == 0 and c.dstat(a, b, "starts") == 0 and c.dstat(a, b, "frames") == 0 and amp_ms == 0 \
                and c.dstat(a, b, "amp_edges") == 0
            sc.log("quiet %-8s %-18s start-bit writes=%d rendered=%d amp_ms=%d %s" % (
                snd, name, n, c.dstat(a, b, "frames"), amp_ms, "ok" if ok else "BAD"))
            if not ok:
                bad.append("quiet %s %s: start bits set or amplifier on" % (snd, name))
        # DROP in STARTING
        a, b = q("3.s"), q("3.b")
        ms = stopped_by(a, b)
        amp_ms = sum(c.dstat(a, b, k) for k in ("amp_run_ms", "amp_stop_ms", "amp_idle_ms"))
        st = c.marks[b]["stats"]
        ok = ms is not None and ms <= 40 and amp_ms == 0 and st["armed"] == "0" and st["amp"] == "0"
        sc.log("quiet %-8s DROP in STARTING   stopped after %s ms amp_ms=%d %s" % (
            snd, "%.1f" % ms if ms is not None else "never", amp_ms, "ok" if ok else "BAD"))
        if not ok:
            bad.append("quiet %s DROP in STARTING: engine not stopped within 40 ms or amplifier on" % snd)
        # DROP while playing
        a, b = q("4.s"), q("4.b")
        ms = stopped_by(a, b)
        off = [(tt - t(a)) / 1000.0 for tt, w in c.amp_edges(t(a), t(b)) if w == "off"]
        st = c.marks[b]["stats"]
        ok = ms is not None and ms <= 40 and off and off[0] <= 40 and st["armed"] == "0" and st["amp"] == "0"
        sc.log("quiet %-8s DROP while playing engine stopped after %s ms, amplifier off after %s ms %s" % (
            snd, "%.1f" % ms if ms is not None else "never", "%.1f" % off[0] if off else "never",
            "ok" if ok else "BAD"))
        if not ok:
            bad.append("quiet %s DROP while playing: engine or amplifier still on after 40 ms" % snd)
    st = r.stats
    for k in ("wr_clk_run", "wr_dac_run", "wr_dac0_run", "wr_engcfg_run", "garbage", "amp_unverified", "order"):
        if st.get(k) != "0":
            bad.append("quiet: %s=%s" % (k, st.get(k)))
    r.drop_capture()
    return bad, 4 * len(SOUNDS)


def stop(sc, asd, only):
    """The soft stop's fade and the amplifier gate, as the speaker gets them."""
    bad = []
    script = ["qemu 1", "boot", "model none"]
    o = "open %d 1 16384 boundary" % RATE
    # the card's one set-up is `speaker`; Standard and
    # Stereo drive T07 low, silent on the console and in the model, so the
    # audible fades are read on speaker and classic.  The silence gate runs
    # on every rung with a 3 s hold: a 700 ms stall keeps the amplifier
    # on, a 4 s one switches it off and on again.  soft 0 (test latch):
    # the top-up fade (s18 gm4, os/test/topup.py) would rewrite the
    # position signal read here
    fades = ["speaker", "classic"]
    for snd in fades:
        script += ["sound " + snd, o, "prime 176", "start", "play 600", "mark f-%s.s" % snd, "drop",
                   "sleep 60", "mark f-%s.b" % snd, "close", "sleep 40"]
    gates = [("speaker", 700), ("speaker", 4000), ("classic", 700), ("classic", 4000)]
    for snd, gap in gates:
        g = "g-%s-%d" % (snd, gap)
        script += ["sound " + snd, "soft 0", o, "prime 176", "start", "play 500", "mark %s.a" % g,
                   "stall %d" % gap, "mark %s.b" % g, "play 500", "mark %s.c" % g, "drop", "sleep 60",
                   "close", "sleep 40", "soft 1"]
    script += ["halt"]
    r = S.Run(os.path.join(sc.dir, "stop"), script, asd, timeout=300.0).go()
    c = r.cap
    if c is None:
        raise C.Fail("stop: no capture from the model")
    ms = RATE / 1000.0
    for snd in fades:
        a, b = c.off("f-%s.s" % snd), c.off("f-%s.b" % snd)
        why = []
        tail = c.sample[a:b].astype(np.int64)
        amp = (c.flags[a:b] & S.F_AMP) != 0
        pre = int(c.sample[a - 1]) if a else 0
        n1 = L = 0
        if not (S.SIG_BASE <= pre < S.SIG_BASE + S.SIG_MOD):
            why.append("no signal playing at the DROP (sample %d)" % pre)
        elif len(tail) > 40 * ms:
            why.append("%.0f ms rendered after the DROP (limit 40)" % (len(tail) / ms))
        else:
            orig = S.SIG_BASE + (pre - S.SIG_BASE + 1 + np.arange(len(tail))) % S.SIG_MOD
            same = np.nonzero(tail != orig)[0]
            n1 = int(same[0]) if len(same) else len(tail)
            nz = np.nonzero(tail)[0]
            last = int(nz[-1]) if len(nz) else -1
            L = last - n1 + 1
            if not 16 <= n1 <= 6 * ms:
                why.append("%d frames play on unchanged after the DROP (want 16 to %d)" % (n1, 6 * ms))
            if not 5 * ms <= L <= 10 * ms:
                why.append("the fade is %.1f ms long (want 5 to 10)" % (L / ms))
            else:
                g = tail[n1:last + 1] / orig[n1:last + 1]
                lin = 1.0 - (np.arange(L) + 1.0) / (L + 1.0)
                if g[0] < 0.9 or g[-1] > 0.02:
                    why.append("the fade goes from gain %.3f to %.3f (want >= 0.9 to <= 0.02)" % (g[0], g[-1]))
                if len(g) > 1 and float((g[1:] - g[:-1]).max()) > 0.002:
                    why.append("the gain rises inside the fade (by %.3f)" % float((g[1:] - g[:-1]).max()))
                if float(np.abs(g - lin).max()) > 0.02:
                    why.append("the fade is not linear (off by %.3f of full scale)" % float(np.abs(g - lin).max()))
                if not amp[:last + 1].all():
                    why.append("the amplifier is off during the fade")
        sc.log("stop  %-8s fade: %d frames unchanged, %.1f ms faded, %.1f ms rendered after the DROP %s" % (
            snd, n1, L / ms, len(tail) / ms, "ok" if not why else "BAD"))
        bad += ["fade %s: %s" % (snd, w) for w in why]
    for snd, gap in gates:
        ma, mb, mc = ("g-%s-%d.%s" % (snd, gap, k) for k in "abc")
        a, b, e = c.off(ma), c.off(mb), c.off(mc)
        edges = c.amp_edges(c.marks[ma]["t"], c.marks[mc]["t"])
        why = []
        s = c.sample[:e].astype(np.int64)
        sig = (s >= S.SIG_BASE) & (s < S.SIG_BASE + S.SIG_MOD)
        ampf = (c.flags[:e] & S.F_AMP) != 0
        t = c.times(0, e)
        before = np.nonzero(sig[:b])[0]
        after = np.nonzero(sig[b:])[0] + b
        whole = c.signal(c.off(ma) - int(300 * ms), e)
        if whole["skipped"] or whole["repeats"]:
            why.append("signal lost or repeated around the pause (%d skipped, %d repeats)" % (
                whole["skipped"], whole["repeats"]))
        if len(after) and not ampf[after].all():
            why.append("%d signal frames after the silence played with the amplifier off" % int((~ampf[after]).sum()))
        if gap > 3000:
            if [w for _t, w in edges] != ["off", "on"]:
                why.append("amplifier edges %s in the %d ms of silence and after (want off, on)"
                           % ([w for _t, w in edges], gap))
            elif len(before):
                hold = (edges[0][0] - t[before[-1]]) / 1000.0
                if not 2950 <= hold <= 3600:
                    why.append("the amplifier went off %.0f ms after the last loud frame played (want 3000)" % hold)
                sc.log("stop  %-8s gate: off %.0f ms after the last loud frame, on %.1f ms before the next one plays" % (
                    snd, hold, (t[after[0]] - edges[1][0]) / 1000.0 if len(after) else -1))
        else:
            if edges:
                why.append("the amplifier was switched in a %d ms silence (%s): the hold is 3 s"
                           % (gap, [w for _t, w in edges]))
            sc.log("stop  %-8s gate: none in %d ms (amplifier edges in the silence: %d)" % (snd, gap, len(edges)))
        if why:
            sc.log("  BAD gate %s %d: %s" % (snd, gap, "; ".join(why)))
        bad += ["gate %s %d: %s" % (snd, gap, w) for w in why]
    for k in ("wr_clk_run", "wr_dac_run", "wr_dac0_run", "wr_engcfg_run", "amp_unverified", "order"):
        if r.stats.get(k) != "0":
            bad.append("stop: %s=%s" % (k, r.stats.get(k)))
    r.drop_capture()
    return bad, len(fades) + len(gates)


# T-EQUIV: the words of the model's dump that the two drivers set
# differently by design: the ring (base, size, period) and live status.
EQ_SKIP = ("base", "c5c", "c08", "c0c")
# port T's OUT and DIR words: our driver sets T07 (bit 7) in them at probe
T07_REGS = {0x18800354, 0x18800358}


def equiv(sc, asd, only):
    """The Earlier card and Classic (and the GB300) against frog2k-linux's
    own driver: register state after probe, after prepare, while playing,
    after the stop, after close and after a second prepare."""
    if not os.path.isfile(S.SYNC_ASD):
        raise C.Skip("equiv not run: no image at %s, build it with: %s" % (S.SYNC_ASD, S.SYNC_BUILD))
    old = S.exerciser_asd(S.SYNC_ASD, C.scratch("sync-exerciser.asd"))
    bad = []

    def run(tag, image, select, board=None, rate=32000):
        o = "open %d 1 16384 boundary" % rate
        script = ["qemu 1", "boot", "mark p"] + select + [
            o, "mark o", "prime 176", "start", "play 1500", "mark b",
            "drop", "sleep 150", "mark c", "close", "sleep 60", "mark d",
            o, "mark O", "close", "sleep 60", "halt"]
        r = S.Run(os.path.join(sc.dir, "equiv-" + tag), script, image, board=board, timeout=180.0).go()
        if r.cap is None:
            raise C.Fail("equiv %s: no capture from the model" % tag)
        return r

    def compare(name, a, b, skip=(), t07_driven=True):
        n = 0
        for m in "pobcdO":
            ra, rb = a.cap.marks[m]["regs"], b.cap.marks[m]["regs"]
            sa, sb = a.cap.marks[m]["stats"], b.cap.marks[m]["stats"]
            for k in sorted(set(ra) | set(rb)):
                if k in EQ_SKIP or k in skip:
                    continue
                va, vb = ra.get(k), rb.get(k)
                if k == "dma" and va and vb:
                    va, vb = va[:4], vb[:4]         # the ring's size is this driver's
                if k == "fade" and va and vb and m in "ob":
                    va, vb = va[2:], vb[2:]         # the top byte ramps
                if k == "c50" and m == "o" and va and vb:
                    # the first prepare after power-on: frog2k-linux's
                    # leaves the run bit as the boot loader did (set, the
                    # engine idle without +0x04 bit 16) until its first
                    # stop; this one clears it in every prepare.  From
                    # the second stream on (O) the two agree.
                    va = "%08x" % (int(va, 16) & ~(1 << 29))
                    vb = "%08x" % (int(vb, 16) & ~(1 << 29))
                if k in ("tdir", "tout") and t07_driven and va and vb:
                    # T07 is driven high from probe on, on every set-up
                    # (docs/design.md §6.5); the other bits of port T as
                    # frog2k-linux's driver leaves them
                    va = "%08x" % (int(va, 16) & ~0x80)
                    vb = "%08x" % (int(vb, 16) & ~0x80)
                if k == "dac" and m == "O" and va and vb:
                    # byte 0 reads as 0 after its first write: frog2k-linux's
                    # second prepare writes that back, ours the probe's value
                    va, vb = va[:6], vb[:6]
                if va != vb:
                    n += 1
                    bad.append("equiv %s at %s: %s=%s, frog2k-linux %s" % (name, m, k, rb.get(k), ra.get(k)))
                    sc.log("  BAD equiv %s at %s: %s=%s, frog2k-linux %s" % (name, m, k, rb.get(k), ra.get(k)))
            if t07_driven and sb.get("t07") != "gpio/out/high":
                n += 1
                bad.append("equiv %s at %s: t07=%s, want gpio/out/high" % (name, m, sb.get("t07")))
                sc.log("  BAD equiv %s at %s: t07=%s, want gpio/out/high" % (name, m, sb.get("t07")))
            for k in (("r07", "amp") if t07_driven else ("t07", "r07", "amp")):
                if sa.get(k) != sb.get(k):
                    n += 1
                    bad.append("equiv %s at %s: %s=%s, frog2k-linux %s" % (name, m, k, sb.get(k), sa.get(k)))
                    sc.log("  BAD equiv %s at %s: %s=%s, frog2k-linux %s" % (name, m, k, sb.get(k), sa.get(k)))
        # registers this driver changes that the other one never did.  The
        # log's old value is the whole word around a byte or half word
        def changed(r):
            return {ad for _t, n, ad, v, was, _run in r.cap.writes
                    if v != (was >> 8 * (ad & 3)) & ((1 << 8 * n) - 1)}
        wa, wb = changed(a), changed(b)
        extra = sorted(wb - wa - set(skip_addr(skip)) - (T07_REGS if t07_driven else set()))
        for x in extra:
            n += 1
            bad.append("equiv %s: writes %08x, which frog2k-linux never changes" % (name, x))
            sc.log("  BAD equiv %s: writes %08x, which frog2k-linux never changes" % (name, x))
        sc.log("equiv %-8s 6 states and the set of registers changed compared with frog2k-linux: "
               "%d differences (frog2k-linux only: %s)" % (name, n, " ".join("%08x" % x for x in sorted(wa - wb)) or
                                                    "none"))

    def skip_addr(skip):
        return [0x1880b000 + i for i in range(4)] if "dac" in skip else []

    f2k = run("frog2k", old, ["par sync_mode 0"])
    for snd in ("earlier", "classic"):
        # 30 (0x1e) is frog2k-linux's FADE volume
        new = run(snd, asd, ["sound " + snd, "volume 30"])
        # Classic handles the DAC as Standard does (bytes 1-3 by byte,
        # standby at close, byte 0 never): the one word it differs in
        compare(snd, f2k, new, skip=("dac",) if snd == "classic" else ())
        if snd == "classic" and new.stats.get("dac0_written") != "0":
            bad.append("equiv classic: DAC byte 0 written")
        if snd == "earlier" and new.stats.get("dac0_written") != "1":
            bad.append("equiv earlier: DAC byte 0 not written (the earlier cards wrote it)")
        new.drop_capture()
    f2k.drop_capture()
    g3 = run("frog2k-gb300", old, ["par sync_mode 0"], board="gb300")
    gn = run("gb300", asd, [], board="gb300")
    compare("gb300", g3, gn, t07_driven=False)
    g3.drop_capture()
    gn.drop_capture()
    return bad, 3


def late_cases():
    """Hostile engines (model variants vlag, vrate,
    vstart, vwrap, vstall; none has a device record): an engine that starts
    late is not a dead one; a late start must not cost a rung or a later
    game's rung; the freeze cure returns to the family the freeze began in."""
    out = []

    def resumed(lim_skip_ms=0):
        def f(r):
            n = r.case.name
            sg = r.cap.signal(r.cap.off(n + ".s"), r.cap.off(n + ".b"))
            want = (r.cap.marks[n + ".b"]["t"] - r.cap.marks[n + ".s"]["t"]) * r.case.rate / 1e6
            if sg["data"] < 0.5 * want:
                return "after the pause: %d signal frames of about %.0f" % (sg["data"], want)
            if sg["skipped"] * 1000.0 / r.case.rate > lim_skip_ms + 200:
                return "after the pause: %.0f ms of signal skipped" % (sg["skipped"] * 1000.0 / r.case.rate)
            return None
        return f

    late = dict(state="running", rungup=0, rung=0, repeats=0, amp="1", outage_ms=0)
    # one boot: four late starts, then a healthy stream must still get rung 0
    out.append(Case("lag100", ["play 3000"], variant="vlag=100", reinit=1, missing_ms=0, **late))
    # (past the ring the clock counted, frames go by the clock: skipped)
    out.append(Case("lag600", ["play 4000"], variant="vlag=600", reinit=2, missing_ms=200, **late))
    out.append(Case("lag150-classic", ["play 3000"], sound="classic", variant="vlag=150", reinit=1,
                    missing_ms=0, **late))
    out.append(Case("lag150-earlier", ["play 3000"], sound="earlier", variant="vlag=150", missing_ms=0,
                    repeats=0, amp="1", outage_ms=0, **PASSIVE))
    out.append(Case("lag-after", ["play 2000"], **CLEAN))
    # later than every window of every rung: the last rung watches for 1 s
    # and goes passive (as the earlier cards ran); one write may wait for
    # the ring the clock counted while the engine was late, and what the
    # clock counted past the ring is skipped (fallback image: 159 ms)
    out.append(Case("lag1200", ["play 7000"], variant="vlag=1200", state="passive", passive=1,
                    reinit_any=True, missing_ms=400, wmax_us=150000, data_min=44100 * 2))
    # a cursor that reads as the ring size for 1 ms after each wrap: a wrap
    # not shown yet, never a mute
    out.append(Case("wrap1ms", ["play 4000"], variant="vwrap=1000", esc_max=0, **CLEAN))
    # every clock scheme 5 % slow: to Classic once, nothing blocked
    out.append(Case("rate-5", ["play 6000"], variant="vrate=-50", reinit=1, rungup=1, rung=2,
                    state="running", missing_ms=200, rate_bad_min=1))
    # every start out of the ring: the amplifier never on
    out.append(Case("start7f0", ["play 4000"], variant="vstart=0x7f0", state=("repair", "starting", "null"),
                    amp="", amp_ms_max=0, reinit_any=False))
    # every start out of the ring, wrapping into it 0.37 s later: still a
    # wrong start, not a late one (never verified, never heard)
    out.append(Case("startf000", ["play 4000"], variant="vstart=0xf000", state=("repair", "starting", "null"),
                    amp="", amp_ms_max=0, reinit_any=False))
    # a sticky freeze 1 s into every stream, a pause in between: cured on
    # the same rung each time (the pause's fade is the stop group's)
    out.append(Case("frozen-pause", ["play 2000", "mark frozen-pause.e", "drop", "sleep 400", "prepare",
                                     "prime 176", "start", "mark frozen-pause.s", "play 1500"],
                    variant="frozen-at-ms=1000+frozen-sticky", state="running", rungup=0, stuck_min=1,
                    garbage=10 ** 9, check=resumed()))
    return out


def readout_cases():
    """Hostile readouts (model variants vrdstuck, vback, vrdlag, vodd,
    vdead16 and an odd vstart; none has a device record, a frozen readout
    and odd cursors were seen only in sync mode [DEV]): a readout
    that freezes while the engine plays on is repaired whatever the engine
    does at the producer, and never plays stale ring content with the
    amplifier on; an odd start is never heard; a cursor that steps back is
    not taken as a played ring; a slow game is not taken as a stuck one."""
    out = []
    fixed = dict(state=("running", "repair", "starting"), reinit_min=1, stuck_min=1, rung=("0", "1", "2"), missing_ms=1500,
                 repeats=10, esc_max=0, data_min=44100 * 4)
    for snd, und in (("standard", "hold-drop"), ("standard", "hold-keep"), ("standard", "cycle"),
                     ("classic", "hold-drop")):
        name = "rdstuck-%s-%s" % (snd, und)
        out.append(Case(name, ["play 6000"], sound=snd, variant="vrdstuck=1500+underrun=" + und,
                        **dict(fixed, data_min=(44100 if snd == "standard" else 32000) * 4)))
    # every start odd: never verified, the amplifier never on
    for snd in ("standard", "classic"):
        out.append(Case("odd-" + snd, ["play 4000"], sound=snd, variant="vstart=1",
                        state=("repair", "starting", "null"), amp="", amp_ms_max=0, reinit_any=False))
    # a consumer that steps back 32 units every 500 ms: soft, the producer
    # never moved back over units not played.  A step back over the
    # producer (the ring nearly full) makes the engine itself skip the
    # queue and hold there, too soon for the clock to tell it from an
    # engine stopped in the queue: repaired as a stuck engine (one
    # re-initialisation, about 0.4 s missing)
    for snd in ("standard", "classic"):
        out.append(Case("back500" + ("" if snd == "standard" else "-" + snd), ["play 4000"], sound=snd,
                        variant="vback=500", reinit_max=1, rungup=0, rung=0, state="running",
                        missing_ms=450, repeats=10))
    # the same with a short queue (a game at 90 %): the step lands in free
    # space just behind the consumer, not a hardware that ran past the
    # producer (the producer must not be moved over the queue)
    out.append(Case("back500-slow", ["play 4000 90"], variant="vback=500", reinit=0, rungup=0, rung=0,
                    state="running", repeats=10, amp="1"))
    # a consumer that turns odd while playing: muted at once, repaired
    # before it leaves the ring (nothing from outside the ring heard)
    for snd in ("standard", "classic"):
        out.append(Case("oddrun-" + snd, ["play 1800"], sound=snd, variant="vodd=1000", reinit=1,
                        rungup=0, rung=0, state="running", missing_ms=300, amp="101"))
    # an engine that stops with bit 16 dropped and ignores every re-arm:
    # repaired (H2), not drained for ever
    out.append(Case("dead16", ["play 3000"], variant="vdead16=1000", reinit_min=1, stuck_min=1,
                    state=("running", "repair", "starting"), missing_ms=1500, repeats=10))
    # a readout 40 units behind the consumer
    out.append(Case("rdlag40", ["play 3000"], variant="vrdlag=40", **CLEAN))
    # a game at half speed, each engine behaviour at the producer
    for und in ("hold-drop", "hold-keep", "cycle"):
        out.append(Case("slow50-" + und, ["play 5000 50"], variant="underrun=" + und, reinit=0,
                        rungup=0, rung=0, state="running", repeats=0, tu_max=40))
    return out


def r4_cases():
    """Behaviours with no record from the console ([MODEL] only) that
    earlier versions of the tests let a broken driver pass.

    - a clock 70 % slow at every rung (vrate=-700): a start whose consumer
      moves at under half the rate is never verified, so the amplifier is
      not switched on in the first second (kills a start verification that
      takes any movement as a start);
    - a consumer that turns odd 150 ms into every start (vodd=150): each
      start is repaired, at most one re-initialisation of a playing stream
      a second (kills a repair without its one-second throttle);
    - a readout that moves in 128-unit steps (vquant=128, a bursty DMA
      readout): the start is still verified and the stream plays;
    - interrupt status latches that ignore write-1-to-clear (virqstorm):
      the handler disables the line after 1000 interrupts in 10 ms, the
      supervisor's timer carries on and the stream plays (irqoff=1)."""
    out = []

    def no_amp_before(ms):
        def f(r):
            n = r.case.name
            t0 = r.cap.marks[n + ".a"]["t"]
            on = [t for t, w in r.cap.amp_edges(t0, t0 + ms * 1000) if w == "on"]
            if on:
                return "the amplifier switched on %.0f ms after the start: a start at 30 %% of the rate verified" % (
                    (on[0] - t0) / 1000.0)
            return None
        return f

    def irq_off(r):
        if r.h.get("irqoff") != "1":
            return "irqoff=%s, expected 1 (the interrupt storm not capped)" % r.h.get("irqoff")
        return None

    out.append(Case("rate-70", ["play 3000"], variant="vrate=-700", state=("repair", "starting", "null", "passive"),
                    reinit_any=True, garbage=10 ** 9, check=no_amp_before(1000)))
    # (repeated hard faults may step down the ladder: any rung)
    out.append(Case("oddfast", ["play 4000"], variant="vodd=150", state=("running", "repair", "starting"),
                    rung=("0", "1", "2"), missing_ms=4000, repeats=10 ** 6, outage_ms=4000, esc_max=10 ** 6,
                    garbage=10 ** 9, esc_amp=10 ** 9))
    out.append(Case("quant128", ["play 3000"], variant="vquant=128", state="running", rungup=0, rung=0,
                    reinit=0, amp="1", repeats=10, missing_ms=100))
    out.append(Case("irqstorm", ["play 3000"], variant="virqstorm", state="running", rungup=0, rung=0,
                    reinit=0, amp="1", missing_ms=100, check=irq_off))
    # the Earlier card under what makes the supervised configurations
    # repair or go silent: it plays on, passive, amplifier on, never
    # repaired (fails while the driver supervises the Earlier card)
    out.append(Case("earlier-rate-70", ["play 3000"], sound="earlier", variant="vrate=-700", amp="1",
                    garbage=10 ** 9, **PASSIVE))
    out.append(Case("earlier-oddfast", ["play 3000"], sound="earlier", variant="vodd=150",
                    garbage=10 ** 9, esc_amp=10 ** 9, **PASSIVE))
    # a readout that freezes while the engine plays on: never repaired;
    # the game is not held (the pointer follows the clock when the
    # reading is not usable)
    out.append(Case("earlier-rdstuck", ["play 4000"], sound="earlier", variant="vrdstuck=1500+underrun=hold-drop",
                    garbage=10 ** 9, **PASSIVE))
    return out


GROUPS = {"ftp": (ftp_cases, 6), "plain": (plain_cases, 6), "fault": (fault_cases, 1),
          "last": (last_cases, 1), "xrun": (xrun_cases, 2), "regs": (regs_cases, 1),
          "late": (late_cases, 5), "readout": (readout_cases, 5), "r4": (r4_cases, 4)}
CUSTOM = {"quiet": quiet, "stop": stop, "equiv": equiv}


def run_group(sc, name, cases, asd, per_boot=6):
    bad = []
    for i in range(0, len(cases), per_boot):
        chunk = cases[i:i + per_boot]
        script = ["qemu 1", "boot"]
        for c in chunk:
            script += c.script()
        script += ["halt"]
        r = S.Run(os.path.join(sc.dir, "%s-%d" % (name, i // per_boot)), script, asd,
                  timeout=120.0 + 30.0 * len(chunk)).go()
        if r.cap is None:
            raise C.Fail("%s: no capture from the model" % name)
        for k, c in enumerate(chunk):
            res = Result(c, r)
            sc.log(res.line())
            for b in judge(res):
                bad.append("%s: %s" % (c.name, b))
                sc.log("  BAD %s: %s" % (c.name, b))
        r.drop_capture()
    return bad


def body(sc, args):
    if not S.has_model():
        raise C.Skip("QEMU without the sound model: build it with tools/qemu-sf2000/build.sh")
    if not os.path.isfile(S.TOOL):
        raise C.Skip("no exerciser at %s (bench/build.sh)" % S.TOOL)
    if not os.path.isfile(S.ASD):
        raise C.Skip("no boot image at %s" % S.ASD)
    asd = S.exerciser_asd(S.ASD, C.scratch("exerciser.asd"))
    bad, n = [], 0
    for g, (make, per_boot) in GROUPS.items():
        cases = make()
        if args.only:
            cases = [c for c in cases if g in args.only or c.name in args.only or
                     any(re.fullmatch(o, c.name) for o in args.only)]
        if not cases:
            continue
        if g == "late" and not S.has_variant("vlag"):
            # an older QEMU build: say so, do not pass
            bad.append("late: this QEMU's SND0 model has no vlag/vrate/vstart/vwrap variants "
                       "(rebuild with tools/qemu-sf2000/build.sh)")
            continue
        if g == "readout" and not S.has_variant("vrdstuck"):
            bad.append("readout: this QEMU's SND0 model has no vrdstuck/vback/vrdlag variants "
                       "(rebuild with tools/qemu-sf2000/build.sh)")
            continue
        n += len(cases)
        bad += run_group(sc, g, cases, asd, per_boot)
    for g, fn in CUSTOM.items():
        if args.only and g not in args.only:
            continue
        try:
            b, k = fn(sc, asd, args.only)
        except C.Skip as e:
            # a group that cannot run must not hide the others' findings
            if bad:
                sc.log("  NOT RUN %s: %s" % (g, e))
                sc.check(False, "%d cases, %d findings: %s (and %s not run: %s)" % (
                    n, len(bad), "; ".join(bad[:4]), g, e))
            raise C.Skip("%s (the %d other cases passed)" % (e, n))
        bad += b
        n += k
    sc.check(not bad, "%d cases, %d findings%s" % (n, len(bad), ": " + "; ".join(bad[:4]) if bad else ""))
    return "%d cases" % n


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", nargs="*")
    ap.add_argument("--name", default="s19")
    args = ap.parse_args()
    sc = C.Scenario(args.name, "sound driver survives the model's SND0, plain and hostile")
    sc.run(lambda s: body(s, args))


if __name__ == "__main__":
    main()
