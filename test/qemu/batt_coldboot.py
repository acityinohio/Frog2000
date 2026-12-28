#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Battery icon after a cold boot (seen on the console).

On the SF2000 the launcher's battery icon was red and empty right after
power-on at a full battery (true raw 204), later a white outline with no
bars; only a launcher restart fixed it.  The cause: frog_batt seeded its
filter from the first conversions after the ADC was enabled, which were
wrong.  This boots the board with the QEMU cold-start knob
(tools/qemu-sf2000/0002-battery-cold.patch):
    -M sf2000,battery-raw=<true>,battery-cold-raw=<cold>,battery-cold-reads=<n>
       [,battery-cold-ms=<ms>]
and screenshots the launcher's header icon (20x10 at 292,5) from its first
frame on, classifying each shot (frame colour, bars), plus the launcher's
"frog2000: batt ..." markers (every 10 s).

  batt_coldboot.py --name NAME [--asd ASD] [--launcher BIN] --true 204
                   --cold 170 --reads 8 [--ms 0] [--at 0,0.3,...]
                   --expect device|fixed|low=<level>
    --asd       boot image (default $FROG2000_ASD); --launcher puts BIN at
                /usr/bin/frog2000-launcher of a copy of it (asdvariant)
    --expect device   the device symptom: the first frame's icon is red
                      with no bars, later white with no bars
             fixed    every shot from the first frame on shows the true
                      value's bars in white (never red)
             recover=<s>  never red; the true value's bars in white in
                      every shot from +<s> s on
             late=<s>  the same, red allowed before +<s> s (wrong low values
                      steady for longer than the 5 s start-up)
             low=<L>[@<s>]  a really low battery: the level <L> (low,
                      critical, cutoff) is shown (red) by +<s> s (default 5:
                      a start-up at LOW or worse lasts 5 s from the
                      launcher start, about 3 s after the first frame)
                      after the first frame, never red before +1.5 s after
                      the launcher start (under a held splash that is
                      before the first frame), never level=cutoff when
                      <L> is not cutoff, and
                      no shot shows bars (white with bars would be a
                      fuller battery than the true one; "?" is allowed)
                      unless the cold value is plausible (150..230)
Every expectation but "device" also requires the launcher's first-frame
marker "hdr=<level>/<bars> batt=<level>/<bars>": the header it presented
shows the battery module's state at that present (the redraw after the
splash hold, which the screenshots, taken after the marker, cannot see).
SD card: $FROG2000_SD_BASE (e.g. the unzipped shipped card) + /rom/gb.
Artefacts: $OUT/test/<name>/ (shots, icons.txt, sheet.png, qemu.log).
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import common as C  # noqa: E402
import frogqemu as fq  # noqa: E402

ICON = (292, 5, 312, 15)
WARN = (240, 64, 48)       # FROG_C_WARN
TEXT = (240, 240, 240)     # FROG_C_TEXT
DIM = (144, 152, 168)      # FROG_C_DIM
FIRST_FRAME = r"frog2000: launcher first-frame t_ms=(\d+)"
FF_HDR = r"frog2000: launcher first-frame t_ms=\d+ hdr=(\S+)/(\d+) batt=(\S+)/(\d+)"


def near(p, q, tol=12):
    return all(abs(a - b) <= tol for a, b in zip(p, q))


def classify(path):
    """(frame colour, bars) of the header battery icon."""
    im = fq.load_rgb(path)
    edge = im.getpixel((ICON[0], ICON[1] + 4))     # left edge, mid height
    if near(edge, WARN):
        colour = "red"
    elif near(edge, TEXT):
        colour = "white"
    elif near(edge, DIM):
        colour = "unknown"
    else:
        colour = "?%02x%02x%02x" % edge
    bg = im.getpixel((ICON[0] + 16, ICON[1] + 1))  # inside the outline, above the bars
    bars = 0
    for i in range(4):
        p = im.getpixel((ICON[0] + 3 + 4 * i, ICON[1] + 5))
        if not near(p, bg, 6):
            bars += 1
    return colour, bars


def want_bars(raw):
    pts = [(183, 0), (186, 25), (190, 50), (194, 75), (200, 100)]
    if raw <= 183:
        return 0
    pct = 100
    for (r0, p0), (r1, p1) in zip(pts, pts[1:]):
        if raw <= r1:
            pct = p0 + (raw - r0) * (p1 - p0) // (r1 - r0)
            break
    return max(0, min(4, (pct + 24) // 25))


def body(sc, a):
    asd = a.asd or C.need_frog2000_asd()
    if a.launcher:
        asd = C.variant("launcher", puts=[("/usr/bin/frog2000-launcher", a.launcher)], base=asd)
    img = C.image(sc.name, [C.sd_tree(), C.debug_overlay(), C.rom_overlay(["gb"])])
    props = {"battery-raw": a.true, "battery-cold-raw": a.cold, "battery-cold-reads": a.reads}
    if a.ms:
        props["battery-cold-ms"] = a.ms
    m = sc.machine(img, asd, props=props)
    C.boot_to_launcher(sc, m)
    ff = C.wait_or_fail(m, FIRST_FRAME, 60)
    en = m.find(r"sf2000: battery adc enabled", since=0)
    sc.log("first frame: %s; %s" % (ff.text, en.text if en else "(no enable logged)"))
    at = [float(x) for x in a.at.split(",")]
    shots, rows, prev = [], [], 0.0
    for t in at:
        if t > prev:
            m.gsleep(t - prev)
            prev = t
        p = m.screendump("icon-%05.1fs.png" % t, freeze=True)
        colour, bars = classify(p)
        shots.append(p)
        rows.append((t, colour, bars))
        sc.log("t=+%5.1f s after the first frame: icon %s, %d bars" % (t, colour, bars))
    batt = m.find_all(C.M_BATT, since=0)
    with open(os.path.join(sc.dir, "icons.txt"), "w") as f:
        f.write("# guest seconds after the launcher's first frame, icon frame colour, bars\n")
        for t, colour, bars in rows:
            f.write("%6.1f %s %d\n" % (t, colour, bars))
        f.write("# launcher markers\n")
        for b in batt:
            f.write(b.text + "\n")
    fq.contact_sheet(shots, os.path.join(sc.dir, "sheet.png"), cols=4,
                     labels=["+%.1fs %s/%d" % r for r in rows])
    for b in batt:
        sc.log(b.text)
    wb = want_bars(a.true)
    if a.expect != "device":
        fh = m.find(FF_HDR, since=0)
        sc.log("first-frame marker: %s" % (fh.text if fh else None))
        sc.check(fh is not None and (fh.group(1), fh.group(2)) == (fh.group(3), fh.group(4)),
                 "the first presented header shows the battery's state at that present "
                 "(%s)" % (fh.text if fh else "no hdr= in the first-frame marker"))
        if a.expect == "fixed" and fh is not None:
            sc.check((fh.group(1), int(fh.group(2))) == ("ok", wb),
                     "the first presented header: ok/%d (%s)" % (wb, fh.text))
    if a.expect == "device":
        sc.check(rows[0][1] == "red" and rows[0][2] == 0,
                 "first frame: red, no bars (the device symptom) (%s/%d)" % rows[0][1:])
        later = [r for r in rows if r[1] == "white" and r[0] < 55]
        sc.check(bool(later) and all(r[2] == 0 for r in later),
                 "later (before the 60 s rise hold ends) a white outline, still no bars (%s)"
                 % later)
        return "device symptom reproduced: %s" % ", ".join("+%.1fs %s/%d" % r for r in rows)
    if a.expect == "fixed":
        bad = [r for r in rows if r[1] != "white" or r[2] != wb]
        sc.check(not bad, "every shot white with %d bars from the first frame on (bad: %s)"
                 % (wb, bad))
        lv = [b.group(5) for b in batt]
        sc.check(lv and all(x == "ok" for x in lv), "launcher markers level=ok (%s)" % lv)
        return "white/%d bars from the first frame on (%d shots, %d markers)" % (wb, len(rows),
                                                                                   len(batt))
    if a.expect.startswith(("recover=", "late=")):
        s0 = float(a.expect.split("=", 1)[1])
        red = [r for r in rows if r[1] == "red"]
        if a.expect.startswith("recover="):
            sc.check(not red, "never red (%s)" % red)
        bad = [r for r in rows if r[0] >= s0 and (r[1] != "white" or r[2] != wb)]
        sc.check(not bad, "white with %d bars from +%.1f s on (bad: %s)" % (wb, s0, bad))
        return "%s; white/%d from +%.1f s on (%s)" % (
            "never red" if not red else "red before +%.1f s" % s0, wb, s0,
            ", ".join("+%.1fs %s/%d" % r for r in rows))
    want = a.expect.split("=", 1)[1]
    by = 5.0
    if "@" in want:
        want, by = want.split("@")
        by = float(by)
    # The launcher measures from its start, also under the boot splash
    # (2 s hold, launcher/main.c splash_hold): "+1.5 s" counts from the
    # launcher start, so after a held splash the start-up is normally over
    # by the first frame and the window is empty.
    st = m.find(r"frog2000: launcher start t_ms=(\d+)", since=0)
    pre = 0.0
    if st:
        pre = max(0.0, (int(ff.group(1)) - int(st.group(1))) / 1000.0)
    sc.log("battery measured for %.2f s before the first frame" % pre)
    early = [r for r in rows if r[0] + pre < 1.5]
    if want != "cutoff":
        cut = [b.text for b in batt if b.group(5) == "cutoff"]
        sc.check(not cut, "the cold samples never latched as level=cutoff (%s)" % cut)
    # (an unconfirmed value at LOW or worse is shown as "?" during the
    # start-up: frog_batt.h "Start-up")
    sc.check(all(r[1] in ("white", "unknown") for r in early),
             "nothing latched from the first samples: white or \"?\" before +1.5 s (%s)"
             % early)
    if not ((a.reads or a.ms) and 150 <= a.cold <= 230):
        # (plausible wrong values, e.g. 215, look like a real battery until
        # they end: only the time by which the true level shows is checked)
        sc.check(all(r[2] <= wb for r in rows if r[1] == "white"),
                 "never more bars than the true value's %d (%s)" % (wb, rows))
    late = [r for r in rows if r[0] >= by]
    sc.check(late and all(r[1] == "red" and r[2] == 0 for r in late),
             "red, no bars from +%.1f s on (%s)" % (by, late))
    lv = [b.group(5) for b in batt if b.line.idx > ff.line.idx]
    sc.check(lv and lv[-1] == want, "launcher marker level=%s at the end (%s)" % (want, lv))
    return "low battery %d: not red during the start-up (white or \"?\"), then %s by +%.1f s (%s)" % (
        a.true, want, by, ", ".join("+%.1fs %s/%d" % r for r in rows))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--name", required=True)
    ap.add_argument("--asd")
    ap.add_argument("--launcher")
    ap.add_argument("--true", type=int, default=204)
    ap.add_argument("--cold", type=int, default=170)
    ap.add_argument("--reads", type=int, default=8)
    ap.add_argument("--ms", type=int, default=0)
    ap.add_argument("--at", default="0,0.3,1,2,3,5,10,20")
    ap.add_argument("--expect", required=True)
    a = ap.parse_args()
    C.Scenario(a.name, "battery icon after a cold boot").run(lambda sc: body(sc, a))
