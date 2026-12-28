#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
#
# statediff.py A.state B.state [--allow=CHUNK:OFF ...]
#   Compares two PicoDrive savestates (retro_serialize images: "PicoSEXT",
#   version, then chunks of id byte, s32le length, data; pico/state.c) and
#   prints every differing byte as "chunk ID +OFF A B".  Exit status 0 when
#   every difference is at an allowed chunk:offset, else 1 (2 when the
#   images do not parse or differ in layout).
#   gate.sh allows no difference (it runs this for diagnostics only).
#   --allow=7:6 would be Pico.m.dirtyPal (CHUNK_MISC = Pico.m, pico_int.h
#   struct PicoMisc offset 6), the renderer's palette-cache flag, which
#   upstream's own skipFrame leaves set after a skipped frame
#   (test/mutations/skipframe.patch).
import struct
import sys


def chunks(img):
    if img[:8] != b'PicoSEXT':
        raise ValueError('not a PicoDrive state')
    out, p = [], 12
    while p + 5 <= len(img):
        cid = img[p]
        ln = struct.unpack_from('<i', img, p + 1)[0]
        if cid == 0 and ln == 0:            # zero padding after the last chunk
            break
        if ln < 0 or p + 5 + ln > len(img):
            raise ValueError(f'bad chunk at {p}')
        out.append((cid, p + 5, ln))
        p += 5 + ln
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    allow = set()
    for a in sys.argv[1:]:
        if a.startswith('--allow='):
            c, o = a[8:].split(':')
            allow.add((int(c), int(o)))
    if len(args) != 2:
        print(__doc__ or 'usage: statediff.py A B [--allow=C:O]', file=sys.stderr)
        return 2
    a = open(args[0], 'rb').read()
    b = open(args[1], 'rb').read()
    try:
        ca, cb = chunks(a), chunks(b)
    except ValueError as e:
        print(f'statediff: {e}', file=sys.stderr)
        return 2
    if [(c, l) for c, _, l in ca] != [(c, l) for c, _, l in cb]:
        print('statediff: chunk layout differs', file=sys.stderr)
        return 2
    bad = n = 0
    for (cid, sa, ln), (_, sb, _) in zip(ca, cb):
        for i in range(ln):
            if a[sa + i] != b[sb + i]:
                n += 1
                ok = (cid, i) in allow
                bad += not ok
                if n <= 20:
                    print(f'chunk {cid} +{i} {a[sa + i]:#04x} {b[sb + i]:#04x}'
                          f'{"" if ok else " NOT-ALLOWED"}')
    print(f'differing_bytes={n} not_allowed={bad}')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
