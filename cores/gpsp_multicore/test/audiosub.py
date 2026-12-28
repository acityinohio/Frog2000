#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# test/audiosub.py OLD.raw NEW.raw
#   G9 audio check (patches/0007-frog2000-sound-ring.patch).  Both files are
#   gbadrv --audio-raw streams (s16le stereo frames).  Passes iff OLD is NEW
#   with some all-zero stereo frames deleted, i.e. NEW is OLD plus silence
#   inserted where the base produced nothing (the sample ring did not
#   advance while SOUNDCNT_X's master enable was off), and nothing else
#   changed: every non-zero frame of NEW is OLD's, in order, and every frame
#   of OLD is matched.  Also passes when OLD is empty and NEW is all zero.
#   Prints one line: "ok|BAD old=M new=N inserted=K runs=R nonzero=Z [where]"
#   (frames; runs = separate insertions; nonzero = non-zero frames of NEW).
#   Exit 0 iff ok.
import array
import sys


def frames(path):
    a = array.array('h')
    with open(path, 'rb') as f:
        a.frombytes(f.read())
    if sys.byteorder != 'little':
        a.byteswap()
    # one 32-bit word per stereo frame: compares a frame in one step
    w = array.array('I')
    w.frombytes(a.tobytes())
    return w


old = frames(sys.argv[1])
new = frames(sys.argv[2])
i = j = 0
inserted = runs = 0
last_ins = -2
bad = None
lo, ln = len(old), len(new)
while j < ln:
    if i < lo and old[i] == new[j]:
        i += 1
        j += 1
    elif new[j] == 0:
        # NEW has silence OLD lacks (greedy: a zero frame equal to OLD's
        # next frame is matched, not inserted; either choice is the same
        # stream)
        if last_ins != j - 1:
            runs += 1
        last_ins = j
        inserted += 1
        j += 1
    else:
        bad = 'mismatch at old frame %d new frame %d (old %s new %08x)' % (
            i, j, ('%08x' % old[i]) if i < lo else 'EOF', new[j])
        break
if bad is None and i != lo:
    bad = 'old frames %d.. not in new' % i
nz = sum(1 for x in new if x)
print('%s old=%d new=%d inserted=%d runs=%d nonzero=%d%s' % (
    'ok' if bad is None else 'BAD', lo, ln, inserted, runs, nz,
    '' if bad is None else ' ' + bad))
sys.exit(0 if bad is None else 1)
