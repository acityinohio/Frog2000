#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# audiocmp.py BASE.raw NEW.raw [--min-corr=0.99] [--rate=32000]
#   Audio gate for the Frog2000 PicoDrive build (docs/design.md §7.3): NEW (the mono
#   build, raw s16le L,R as pdtest --audio writes it) against BASE (the
#   stereo baseline at the same rate) downmixed to mono, (L+R)/2.
#   Prints: frames, whether NEW is exactly L==R (mono duplicated), Pearson
#   correlation over the whole run, the worst 1-second window (windows whose
#   base RMS is below 1% of full scale are reported but not gated: silence
#   correlates arbitrarily), RMS gain new/base, max |new-base|, and the
#   residual level in dB relative to the base.  Exit 0 iff the whole-run
#   correlation and every gated window reach --min-corr, L==R holds and
#   (correlation being blind to level) the RMS gain is within --max-gain-err
#   (default 0.05) of 1 when the base is not silent, and both runs produced
#   the same number of audio frames (a length mismatch is a timing or
#   sample-rate leak; it is reported, the overlap still measured, and FAILS).
import sys
import numpy as np


def load(path):
    a = np.fromfile(path, dtype='<i2')
    if a.size % 2:
        sys.exit(f"{path}: odd sample count")
    return a.reshape(-1, 2).astype(np.float64)


def corr(x, y):
    x = x - x.mean()
    y = y - y.mean()
    d = np.sqrt((x * x).sum() * (y * y).sum())
    return 1.0 if d == 0 else float((x * y).sum() / d)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    opts = dict(a[2:].split('=', 1) for a in sys.argv[1:] if a.startswith('--'))
    min_corr = float(opts.get('min-corr', 0.99))
    max_gain_err = float(opts.get('max-gain-err', 0.05))
    rate = int(opts.get('rate', 32000))
    if len(args) != 2:
        sys.exit(__doc__ if __doc__ else "usage: audiocmp.py BASE.raw NEW.raw")
    b, n = load(args[0]), load(args[1])
    same_len = b.shape == n.shape
    if not same_len:
        print(f"length mismatch base={b.shape[0]} new={n.shape[0]} (FAIL)")
        m = min(b.shape[0], n.shape[0])
        b, n = b[:m], n[:m]
    dup = bool(np.array_equal(n[:, 0], n[:, 1]))
    bm = (b[:, 0] + b[:, 1]) / 2.0
    nm = n[:, 0]
    c = corr(bm, nm)
    rb, rn = np.sqrt((bm ** 2).mean()), np.sqrt((nm ** 2).mean())
    diff = nm - bm
    resid_db = 20 * np.log10(max(np.sqrt((diff ** 2).mean()), 1e-9) / max(rb, 1e-9))
    worst, worst_at, ungated, nwin = 1.0, -1, 0, 0
    for s in range(0, bm.size - rate + 1, rate):
        wb, wn = bm[s:s + rate], nm[s:s + rate]
        nwin += 1
        if np.sqrt((wb ** 2).mean()) < 327.67:
            ungated += 1
            continue
        wc = corr(wb, wn)
        if wc < worst:
            worst, worst_at = wc, s // rate
    gain = rn / max(rb, 1e-9)
    gain_ok = rb < 327.67 or abs(gain - 1.0) <= max_gain_err
    ok = same_len and dup and c >= min_corr and worst >= min_corr and gain_ok
    print(f"frames={bm.size} mono_dup={'yes' if dup else 'NO'} corr={c:.6f} "
          f"worst_1s={worst:.6f}@{worst_at}s windows={nwin} quiet_ungated={ungated} "
          f"rms_base={rb:.1f} rms_new={rn:.1f} gain={gain:.4f}{'' if gain_ok else '(BAD)'} "
          f"maxdiff={np.abs(diff).max():.0f} resid={resid_db:.1f}dB "
          f"{'' if same_len else 'length=MISMATCH '}"
          f"{'PASS' if ok else 'FAIL'}")
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
